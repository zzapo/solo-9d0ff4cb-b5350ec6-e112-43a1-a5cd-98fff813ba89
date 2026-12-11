// guard_manager.cpp — table-guard verification manager implementation.
#include "guard_manager.h"

#include "http_util.h"

#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace pulseguard {

namespace {

std::string readSmallFile(const std::string& path) {
    std::ifstream f(path);
    if (!f) return "";
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool writeSmallFile(const std::string& path, const std::string& content) {
    std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::trunc);
        if (!f) return false;
        f << content;
        if (!f) return false;
    }
    return std::rename(tmp.c_str(), path.c_str()) == 0;
}

std::string joinInts(const std::vector<int>& v) {
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) s += ",";
        s += std::to_string(v[i]);
    }
    return s;
}

std::vector<double> splitDoubles(const std::string& s) {
    std::vector<double> out;
    std::string tok;
    std::istringstream is(s);
    while (std::getline(is, tok, ',')) {
        if (tok.empty()) continue;
        out.push_back(std::strtod(tok.c_str(), nullptr));
    }
    return out;
}

std::string selfDir() {
    char buf[4096];
    ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return "";
    buf[n] = '\0';
    std::string p(buf);
    size_t slash = p.find_last_of('/');
    return slash == std::string::npos ? std::string(".") : p.substr(0, slash);
}

volatile sig_atomic_t g_sigchld_pending = 0;
void sigchldHandler(int) { g_sigchld_pending = 1; }

}  // namespace

GuardManager::GuardManager(pulse::TableService* service, std::mutex* table_mu)
    : service_(service), table_mu_(table_mu) {
    // Adopt orphaned descendants so the detached verifier can never become a
    // re-parented-to-init zombie outside our control.
    ::prctl(PR_SET_CHILD_SUBREAPER, 1, 0, 0, 0);

    struct sigaction sa;
    std::memset(&sa, 0, sizeof(sa));
    sa.sa_handler = sigchldHandler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;  // no SA_RESTART: interrupt accept() so the server polls
    ::sigaction(SIGCHLD, &sa, nullptr);

    if (const char* env = std::getenv("PULSE_GUARD_RUNDIR")) {
        runtime_dir_ = env;
    } else {
        runtime_dir_ = "/tmp/pulse-guard";
    }
    ::mkdir(runtime_dir_.c_str(), 0700);
    resolveLauncher();
}

void GuardManager::resolveLauncher() {
    if (const char* env = std::getenv("PULSE_GUARD_BIN")) {
        launcher_path_ = env;
        return;
    }
    std::string dir = selfDir();
    std::vector<std::string> candidates = {
        dir + "/pulse_guard", "./service/pulse_guard", "/app/pulse_guard"};
    for (const auto& c : candidates) {
        struct stat st;
        if (::stat(c.c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
            launcher_path_ = c;
            return;
        }
    }
    launcher_path_ = dir.empty() ? "pulse_guard" : dir + "/pulse_guard";
}

std::string GuardManager::makeJobId() const {
    auto now = std::chrono::system_clock::now().time_since_epoch();
    long long ts =
        std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
    std::ostringstream os;
    os << "gv-" << ts << "-" << job_seq_;
    return os.str();
}

int GuardManager::currentGeneration() {
    std::lock_guard<std::mutex> lk(mu_);
    return generation_;
}

void GuardManager::bumpGeneration() {
    std::lock_guard<std::mutex> lk(mu_);
    ++generation_;
}

bool GuardManager::hasActiveJob() const {
    for (const auto& j : jobs_) {
        if (j.launched && !j.verifier_reaped) return true;
    }
    return false;
}

void GuardManager::trimJobHistory() {
    // Keep at most 16 finalized jobs; unlink the on-disk spec/status files of
    // the evicted entries so the runtime directory cannot grow unbounded.
    while (jobs_.size() > 16) {
        const GuardJob& old = jobs_.front();
        if (old.launched && !old.verifier_reaped) break;  // never drop live work
        ::unlink(old.spec_path.c_str());
        ::unlink(old.status_path.c_str());
        ::unlink(old.resume_path.c_str());
        jobs_.erase(jobs_.begin());
    }
}

GuardJob* GuardManager::findJob(const std::string& id) {
    if (id.empty()) return jobs_.empty() ? nullptr : &jobs_.back();
    for (auto& j : jobs_)
        if (j.id == id) return &j;
    return nullptr;
}

const GuardJob* GuardManager::findJob(const std::string& id) const {
    if (id.empty()) return jobs_.empty() ? nullptr : &jobs_.back();
    for (const auto& j : jobs_)
        if (j.id == id) return &j;
    return nullptr;
}

// ---- process spawning -------------------------------------------------------

bool GuardManager::spawnVerifier(GuardJob& job, int& http_status,
                                 std::string& error) {
    if (launcher_path_.empty()) {
        error = "guard launcher ELF not found";
        http_status = 500;
        return false;
    }
    job.spec_path = runtime_dir_ + "/" + job.id + ".spec";
    job.status_path = runtime_dir_ + "/" + job.id + ".status";
    job.resume_path = runtime_dir_ + "/" + job.id + ".resume";
    ::unlink(job.status_path.c_str());
    ::unlink(job.resume_path.c_str());

    std::string gear_csv;
    for (size_t i = 0; i < job.gears.size(); ++i) {
        if (i) gear_csv += ",";
        gear_csv += std::to_string(job.gears[i].delay);
    }
    std::ostringstream spec;
    spec << "delay=" << job.request.delay << "\n"
         << "period=" << job.request.period << "\n"
         << "range_mv=" << job.request.range_mv << "\n"
         << "target=" << joinInts(job.request.target) << "\n"
         << "candidate=" << joinInts(job.candidate_table) << "\n"
         << "gears=" << gear_csv << "\n"
         << "pause_before_last=" << (job.pause_before_last ? 1 : 0) << "\n"
         << "abort_at_gear=" << job.abort_at_gear << "\n"
         << "status_path=" << job.status_path << "\n"
         << "resume_path=" << job.resume_path << "\n";
    if (!writeSmallFile(job.spec_path, spec.str())) {
        error = "cannot write verification spec file";
        http_status = 500;
        return false;
    }

    int pipefd[2];
    if (::pipe(pipefd) != 0) {
        error = std::string("pipe failed: ") + std::strerror(errno);
        http_status = 500;
        return false;
    }

    // Block SIGCHLD across the fork so the launcher cannot be reaped before
    // the bookkeeping below is installed.
    sigset_t block, oldmask;
    sigemptyset(&block);
    sigaddset(&block, SIGCHLD);
    ::sigprocmask(SIG_BLOCK, &block, &oldmask);

    // The service performs exactly one fork+exec of the Linux ELF launcher.
    // The launcher itself forks the detached verifier, publishes its PID on
    // the pipe and exits 0 immediately.
    pid_t launcher = ::fork();
    if (launcher < 0) {
        ::sigprocmask(SIG_SETMASK, &oldmask, nullptr);
        ::close(pipefd[0]);
        ::close(pipefd[1]);
        error = std::string("fork failed: ") + std::strerror(errno);
        http_status = 500;
        return false;
    }

    if (launcher == 0) {
        // Child: become the ELF launcher with stdout on the report pipe.
        ::close(pipefd[0]);
        ::dup2(pipefd[1], STDOUT_FILENO);
        if (pipefd[1] != STDOUT_FILENO) ::close(pipefd[1]);
        ::execl(launcher_path_.c_str(), launcher_path_.c_str(),
                "--launch", job.spec_path.c_str(), (char*)nullptr);
        ::_exit(112);
    }

    // Parent service: collect the verifier PID the launcher prints.
    ::close(pipefd[1]);
    char pidbuf[32];
    std::string pidstr;
    ssize_t n;
    while ((n = ::read(pipefd[0], pidbuf, sizeof(pidbuf) - 1)) > 0) {
        pidstr.append(pidbuf, (size_t)n);
        if (pidstr.size() >= sizeof(pidbuf) - 1) break;
    }
    ::close(pipefd[0]);
    ::sigprocmask(SIG_SETMASK, &oldmask, nullptr);

    job.launcher_pid = (int)launcher;
    if (pidstr == "fork") {
        // The launcher ELF could not fork the verifier: no worker exists.
        http_status = 500;
        job.verifier_pid = -1;
        job.launched = true;
        job.spawn_failed = true;
        job.state = STATE_ERROR;
        job.message = "launcher ELF failed to fork the detached verifier";
        for (;;) {
            int status = 0;
            pid_t pid = ::waitpid(-1, &status, WNOHANG);
            if (pid <= 0) break;
            if (pid == job.launcher_pid) {
                job.launcher_reaped = true;
                job.launcher_exit_code =
                    WIFEXITED(status) ? WEXITSTATUS(status) : -1;
            }
        }
        return false;
    }
    if (!pidstr.empty()) job.verifier_pid = std::atoi(pidstr.c_str());
    job.launched = true;

    // Reap any already-finished child right away (non-blocking). Caller holds
    // mu_; this only performs waitpid bookkeeping, no state finalization.
    for (;;) {
        int status = 0;
        pid_t pid = ::waitpid(-1, &status, WNOHANG);
        if (pid <= 0) break;
        if (pid == job.launcher_pid) {
            job.launcher_reaped = true;
            job.launcher_exit_code =
                WIFEXITED(status) ? WEXITSTATUS(status) : -1;
        }
        if (pid == job.verifier_pid) {
            job.verifier_reaped = true;
            if (WIFEXITED(status)) {
                job.exit_code = WEXITSTATUS(status);
                job.term_signal = 0;
            } else if (WIFSIGNALED(status)) {
                job.term_signal = WTERMSIG(status);
                job.exit_code = -1;
            }
        }
    }
    return true;
}

// ---- status file parsing ----------------------------------------------------

void GuardManager::refreshFromStatusFile(GuardJob& job) const {
    std::string content = readSmallFile(job.status_path);
    if (content.empty()) return;
    std::istringstream is(content);
    std::string line;
    while (std::getline(is, line)) {
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string val = line.substr(eq + 1);
        if (key == "state") {
            // The worker reports its own running/passed/failed state here.
            // Once the service has finalized the job, its verdict is
            // authoritative and must not be clobbered by the worker's line.
            if (!job.finalized) job.state = val;
        } else if (key == "service_state") {
            // Service-authored terminal verdict appended after finalization.
            job.state = val;
        } else if (key == "orphan_ppid") {
            job.orphan_ppid = std::atoi(val.c_str());
        } else if (key == "exit_code") {
            // A worker killed by a signal leaves a stale exit_code line;
            // waitpid's -1 (set after reaping) takes precedence.
            if (job.term_signal == 0) job.exit_code = std::atoi(val.c_str());
        } else if (key == "term_signal") {
            int sig = std::atoi(val.c_str());
            if (sig > 0) {
                job.term_signal = sig;
                job.exit_code = -1;
            }
        } else if (key.rfind("gear.", 0) == 0) {
            size_t dot2 = key.find('.', 5);
            if (dot2 == std::string::npos) continue;
            int idx = std::atoi(key.substr(5, dot2 - 5).c_str());
            std::string field = key.substr(dot2 + 1);
            if (idx < 0 || idx >= (int)job.gears.size()) continue;
            GearState& g = job.gears[(size_t)idx];
            if (field == "state")
                g.state = val;
            else if (field == "max_error_mv")
                g.max_error_mv = std::strtod(val.c_str(), nullptr);
            else if (field == "load_mv")
                g.load_mv = splitDoubles(val);
            else if (field == "delay")
                g.delay = std::atoi(val.c_str());
        }
    }
}

// ---- polling / reaping / finalization --------------------------------------

void GuardManager::poll() {
    std::lock_guard<std::mutex> lk(mu_);

    // Non-blocking reaping of every child (launcher and detached verifier).
    for (;;) {
        int status = 0;
        pid_t pid = ::waitpid(-1, &status, WNOHANG);
        if (pid <= 0) break;
        for (auto& j : jobs_) {
            if (pid == j.launcher_pid && !j.launcher_reaped) {
                j.launcher_reaped = true;
                j.launcher_exit_code =
                    WIFEXITED(status) ? WEXITSTATUS(status) : -1;
            }
            if (pid == j.verifier_pid && !j.verifier_reaped) {
                j.verifier_reaped = true;
                // Signal termination leaves no exit code; reset any value the
                // worker may have written before raising the signal.
                j.exit_code = -1;
                if (WIFEXITED(status)) {
                    j.exit_code = WEXITSTATUS(status);
                    j.term_signal = 0;
                } else if (WIFSIGNALED(status)) {
                    j.term_signal = WTERMSIG(status);
                }
            }
        }
    }

    for (auto& job : jobs_) {
        if (!job.launched) continue;
        refreshFromStatusFile(job);
        bool terminal = job.state == STATE_PASSED ||
                        job.state == STATE_FAILED ||
                        job.state == STATE_ABORTED ||
                        job.state == STATE_ERROR ||
                        job.state == STATE_STALE;
        if (!terminal && job.verifier_reaped) {
            // Verifier vanished without writing a final report.
            if (job.term_signal != 0)
                job.state = STATE_ABORTED;
            else
                job.state = STATE_ERROR;
            if (job.message.empty())
                job.message =
                    "verifier process ended without a final report; "
                    "current table retained";
            terminal = true;
        }
        if (terminal) finalize(job);
    }
    g_sigchld_pending = 0;
}

void GuardManager::finalize(GuardJob& job) {
    if (job.finalized) return;
    bool all_pass = true;
    for (const auto& g : job.gears)
        all_pass = all_pass && g.state == "pass";
    job.all_gears_pass = all_pass;
    bool clean_exit = job.term_signal == 0 && job.exit_code == 0;
    bool generation_ok = generation_ == job.generation_at_start;

    if (all_pass && clean_exit && generation_ok) {
        std::lock_guard<std::mutex> tlk(*table_mu_);
        if (generation_ != job.generation_at_start) {
            // Lost the race against a concurrent swap while acquiring the lock.
            job.stale = true;
            job.applied = false;
            job.state = STATE_STALE;
            job.message =
                "a different table was installed during verification; result "
                "marked stale, current table retained";
        } else if (service_->installActive(job.request.delay,
                                           job.candidate_table,
                                           job.request.target)) {
            job.applied = true;
            job.state = STATE_PASSED;
            job.message =
                "all gears within 0.01 mV and verifier exit 0; candidate "
                "table installed as in-use";
            ++generation_;
        } else {
            job.applied = false;
            job.state = STATE_ERROR;
            job.message =
                "candidate failed final installation; current table retained";
        }
    } else if (!generation_ok) {
        // A different table was installed while the verifier ran. A verifier
        // that itself failed/crashed keeps that verdict; a clean run becomes
        // "stale" and must not overwrite the newer table.
        job.stale = true;
        job.applied = false;
        if (job.state != STATE_ABORTED && job.state != STATE_FAILED &&
            job.state != STATE_ERROR) {
            job.state = STATE_STALE;
        }
        job.message =
            "a different table was installed during verification; result "
            "marked stale, current table retained";
    } else {
        job.applied = false;
        if (job.state != STATE_ABORTED && job.state != STATE_ERROR)
            job.state = STATE_FAILED;
        if (job.message.empty()) {
            if (job.term_signal != 0)
                job.message =
                    "verifier terminated by signal " +
                    std::to_string(job.term_signal) +
                    "; current table retained";
            else
                job.message =
                    "verifier exit code " + std::to_string(job.exit_code) +
                    "; current table retained";
        }
    }

    std::string note = "service_state=" + job.state + "\n"
                       "applied=" + (job.applied ? "1\n" : "0\n") +
                       "stale=" + (job.stale ? "1\n" : "0\n");
    std::string tail = readSmallFile(job.status_path);
    writeSmallFile(job.status_path, tail + note);
    job.finalized = true;
}

// ---- public API -------------------------------------------------------------

std::string GuardManager::startVerification(
    const pulse::CompileRequest& req, const std::vector<int>& verify_delays,
    bool pause_before_last, int abort_at_gear, int& http_status) {
    http_status = 200;

    // Stateless compile: the in-use table is never touched by a guard request.
    pulse::CompileResult compiled = pulse::solve(req);
    if (compiled.status != pulse::Status::Ok) {
        // Over-range / unreachable / invalid: no sample is started, the
        // current table stays exactly as it was.
        std::ostringstream o;
        o << "{\"status\":\"" << pulse::statusName(compiled.status)
          << "\",\"spawned\":false,\"applied\":false,\"peak_mv\":"
          << compiled.peak_mv << ",\"required_peak_mv\":"
          << compiled.required_peak_mv << ",\"message\":\""
          << httputil::jsonEscape(compiled.message) << "\"}";
        return o.str();
    }

    GuardJob job;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (hasActiveJob()) {
            http_status = 409;
            return std::string(
                "{\"status\":\"invalid\",\"spawned\":false,\"applied\":false,"
                "\"message\":\"a verification is already in flight; query its "
                "status or wait for completion\"}");
        }
        ++job_seq_;
        job.id = makeJobId();
        // Capture the table generation before spawning: only a successful swap
        // after this point can make the run stale.
        job.generation_at_start = generation_;
    }    job.request = req;
    job.candidate_table = compiled.table;
    job.peak_mv = compiled.peak_mv;
    job.pause_before_last = pause_before_last;
    job.abort_at_gear = abort_at_gear;
    job.state = STATE_STARTING;
    for (int d : verify_delays) {
        GearState g;
        g.delay = d;
        job.gears.push_back(g);
    }

    std::lock_guard<std::mutex> lk(mu_);
    if (hasActiveJob()) {
        http_status = 409;
        return std::string(
            "{\"status\":\"invalid\",\"spawned\":false,\"applied\":false,"
            "\"message\":\"a verification is already in flight\"}");
    }
    // All earlier jobs have been finalized by now; re-read the generation so
    // only a swap happening *during this run* can mark it stale.
    job.generation_at_start = generation_;
    std::string err;
    if (!spawnVerifier(job, http_status, err)) {
        job.spawn_failed = true;
        job.state = STATE_ERROR;
        job.message = err;
        jobs_.push_back(std::move(job));
        trimJobHistory();
        return std::string(
                   "{\"status\":\"error\",\"spawned\":false,\"applied\":false,"
                   "\"message\":\"") +
               httputil::jsonEscape(err) + "\"}";
    }
    jobs_.push_back(std::move(job));
    trimJobHistory();
    const GuardJob& ref = jobs_.back();
    std::ostringstream o;
    o << "{\"status\":\"accepted\",\"job_id\":\"" << ref.id
      << "\",\"spawned\":true,\"applied\":false,\"state\":\"" << ref.state
      << "\",\"launcher_pid\":" << ref.launcher_pid
      << ",\"verifier_pid\":"
      << (ref.verifier_pid > 0 ? ref.verifier_pid : 0)
      << ",\"peak_mv\":" << ref.peak_mv << ",\"period\":"
      << ref.candidate_table.size() << ",\"candidate_table\":"
      << httputil::intArrayJson(ref.candidate_table)
      << ",\"gears\":" << ref.gears.size()
      << ",\"message\":\"detached verifier launched; in-use table unchanged\"}";
    return o.str();
}

std::string GuardManager::resume(const std::string& id, int& http_status) {
    poll();
    std::lock_guard<std::mutex> lk(mu_);
    GuardJob* job = findJob(id);
    if (!job) {
        http_status = 404;
        return "{\"status\":\"invalid\",\"message\":\"unknown verification job\"}";
    }
    if (job->state != STATE_PAUSED) {
        http_status = 409;
        return std::string("{\"status\":\"invalid\",\"job_id\":\"") + job->id +
               "\",\"state\":\"" + job->state +
               "\",\"message\":\"job is not paused before its final gear\"}";
    }
    if (!writeSmallFile(job->resume_path, "resume\n")) {
        http_status = 500;
        return "{\"status\":\"error\",\"message\":\"cannot write resume marker\"}";
    }
    return std::string("{\"status\":\"ok\",\"job_id\":\"") + job->id +
           "\",\"message\":\"resume marker posted; final gear proceeds\"}";
}

std::string GuardManager::status(const std::string& id, int& http_status) const {
    const_cast<GuardManager*>(this)->poll();
    std::lock_guard<std::mutex> lk(mu_);
    const GuardJob* job = findJob(id);
    if (!job) {
        http_status = 404;
        return "{\"status\":\"invalid\",\"message\":\"no verification job yet\"}";
    }
    return jobToJson(*job);
}

std::string GuardManager::jobToJson(const GuardJob& job) {
    std::ostringstream o;
    o << "{";
    o << "\"job_id\":\"" << job.id << "\",";
    o << "\"status\":\"" << job.state << "\",";
    o << "\"state\":\"" << job.state << "\",";
    o << "\"spawned\":" << (job.launched ? "true" : "false") << ",";
    o << "\"applied\":" << (job.applied ? "true" : "false") << ",";
    o << "\"stale\":" << (job.stale ? "true" : "false") << ",";
    o << "\"launcher_pid\":" << job.launcher_pid << ",";
    o << "\"verifier_pid\":" << job.verifier_pid << ",";
    o << "\"orphan_parent_pid\":" << job.orphan_ppid << ",";
    o << "\"launcher_exit_code\":" << job.launcher_exit_code << ",";
    o << "\"exit_code\":" << job.exit_code << ",";
    o << "\"term_signal\":" << job.term_signal << ",";
    o << "\"launcher_reaped\":"
      << (job.launcher_reaped ? "true" : "false") << ",";
    o << "\"verifier_reaped\":"
      << (job.verifier_reaped ? "true" : "false") << ",";
    o << "\"all_gears_pass\":" << (job.all_gears_pass ? "true" : "false")
      << ",";
    o << "\"generation_at_start\":" << job.generation_at_start << ",";
    o << "\"pause_before_last\":"
      << (job.pause_before_last ? "true" : "false") << ",";
    o << "\"abort_at_gear\":" << job.abort_at_gear << ",";
    o << "\"peak_mv\":" << job.peak_mv << ",";
    o << "\"period\":" << job.candidate_table.size() << ",";
    o << "\"candidate_table\":"
      << httputil::intArrayJson(job.candidate_table) << ",";
    o << "\"message\":\"" << httputil::jsonEscape(job.message) << "\",";
    o << "\"gears\":[";
    for (size_t i = 0; i < job.gears.size(); ++i) {
        const GearState& g = job.gears[i];
        if (i) o << ",";
        o << "{\"index\":" << i << ",\"delay\":" << g.delay
          << ",\"state\":\"" << g.state << "\""
          << ",\"max_error_mv\":" << std::fixed << std::setprecision(9)
          << g.max_error_mv
          << ",\"load_mv\":" << httputil::doubleArrayJson(g.load_mv) << "}";
    }
    o << "]}";
    return o.str();
}

}  // namespace pulseguard
