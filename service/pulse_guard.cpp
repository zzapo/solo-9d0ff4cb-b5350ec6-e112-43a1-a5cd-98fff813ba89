// pulse_guard.cpp — Linux ELF launcher and detached table-guard verifier.
//
// Two roles in one tiny dependency-free binary:
//
//   * Launcher role (`pulse_guard --launch <spec>`): the HTTP service forks
//     and execs this ELF. The launcher forks the actual verifier (re-execing
//     itself as `pulse_guard --worker <spec>`), prints the verifier PID on
//     stdout and exits 0 immediately. The verifier is reparented away from
//     the service (to the service acting as pidns sub-reaper, or to PID 1),
//     so the service never blocks on it and no zombie survives: the service
//     reaps the launcher, and reaps the verifier once it finishes.
//
//   * Worker role (`--worker <spec-file>`): runs the multi-gear load
//     verification against the compiled candidate table. Per gear it
//     simulates the periodic steady-state load at the requested branch delay
//     with the solver library and compares it with the compile target within
//     0.01 mV. It may pause before the final gear (resumed by the marker
//     file) or raise a real SIGABRT on a configured gear. Progress and the
//     final verdict are flushed atomically to a status file the service
//     polls. The worker never touches the service's in-use table.
//
// Exit codes (worker): 0 = every gear passed; 2 = load mismatch on a gear;
// 3 = spec/runtime error. A configured abort gear terminates with SIGABRT
// (signal 6) instead.

#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "pulse_solver.h"

namespace {

std::map<std::string, std::string> parseSpec(const std::string& path) {
    std::map<std::string, std::string> kv;
    std::ifstream f(path);
    if (!f) return kv;
    std::string line;
    while (std::getline(f, line)) {
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        kv[line.substr(0, eq)] = line.substr(eq + 1);
    }
    return kv;
}

std::vector<int> splitInts(const std::string& s) {
    std::vector<int> out;
    std::string tok;
    std::istringstream is(s);
    while (std::getline(is, tok, ',')) {
        if (tok.empty()) continue;
        out.push_back(std::atoi(tok.c_str()));
    }
    return out;
}

std::string joinDoubles(const std::vector<double>& v) {
    char buf[64];
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) s += ",";
        std::snprintf(buf, sizeof(buf), "%.9f", v[i]);
        s += buf;
    }
    return s;
}

std::string selfPath() {
    char buf[4096];
    ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) return "";
    buf[n] = '\0';
    return std::string(buf);
}

struct WorkerGear {
    int delay = 0;
    std::string state = "pending";
    double max_error = 0.0;
    std::vector<double> load;
};

struct StatusWriter {
    std::string path;
    std::string state;
    int exit_code = -1;
    int term_signal = 0;
    std::vector<WorkerGear>* gears = nullptr;

    void flush() const {
        std::ostringstream o;
        o << "state=" << state << "\n";
        o << "pid=" << ::getpid() << "\n";
        o << "orphan_ppid=" << ::getppid() << "\n";
        o << "exit_code=" << exit_code << "\n";
        o << "term_signal=" << term_signal << "\n";
        if (gears) {
            for (size_t i = 0; i < gears->size(); ++i) {
                const WorkerGear& g = (*gears)[i];
                o << "gear." << i << ".delay=" << g.delay << "\n";
                o << "gear." << i << ".state=" << g.state << "\n";
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%.9f", g.max_error);
                o << "gear." << i << ".max_error_mv=" << buf << "\n";
                o << "gear." << i << ".load_mv=" << joinDoubles(g.load) << "\n";
            }
        }
        std::string tmp = path + ".tmp";
        {
            std::ofstream f(tmp, std::ios::trunc);
            f << o.str();
        }
        std::rename(tmp.c_str(), path.c_str());
    }
};

bool fileExists(const std::string& p) {
    struct stat st;
    return ::stat(p.c_str(), &st) == 0;
}

int runWorker(const std::string& spec_path) {
    auto kv = parseSpec(spec_path);
    if (kv.empty()) {
        std::fprintf(stderr, "pulse_guard: cannot read spec %s\n",
                     spec_path.c_str());
        return 3;
    }
    auto get = [&](const std::string& k) -> std::string {
        auto it = kv.find(k);
        return it == kv.end() ? std::string() : it->second;
    };

    int period = std::atoi(get("period").c_str());
    bool pause_before_last = get("pause_before_last") == "1";
    int abort_at_gear = std::atoi(get("abort_at_gear").c_str());
    std::string status_path = get("status_path");
    std::string resume_path = get("resume_path");
    std::vector<int> target = splitInts(get("target"));
    std::vector<int> candidate = splitInts(get("candidate"));
    std::vector<int> gear_delays = splitInts(get("gears"));

    if (status_path.empty() || target.empty() || candidate.empty() ||
        gear_delays.empty() || (int)candidate.size() != period ||
        (int)target.size() != period) {
        if (!status_path.empty()) {
            std::ofstream f(status_path, std::ios::trunc);
            f << "state=error\nexit_code=3\norphan_ppid=" << ::getppid()
              << "\nmessage=bad spec\n";
        }
        return 3;
    }

    std::vector<WorkerGear> gears;
    for (int d : gear_delays) {
        WorkerGear g;
        g.delay = d;
        gears.push_back(g);
    }

    StatusWriter sw;
    sw.path = status_path;
    sw.gears = &gears;
    sw.state = "running";
    sw.exit_code = 0;
    sw.flush();

    for (size_t i = 0; i < gears.size(); ++i) {
        WorkerGear& g = gears[i];

        if (pause_before_last && i + 1 == gears.size()) {
            g.state = "paused";
            sw.state = "paused";
            sw.flush();
            // Wait for the service to post the resume marker.
            while (!fileExists(resume_path)) {
                struct timespec ts;
                ts.tv_sec = 0;
                ts.tv_nsec = 50 * 1000 * 1000;  // 50 ms
                nanosleep(&ts, nullptr);
            }
            g.state = "running";
            sw.state = "running";
            sw.flush();
        }

        if (abort_at_gear > 0 && abort_at_gear == (int)(i + 1)) {
            // Real crash: unblocked default-disposition SIGABRT (signal 6).
            // Disable core dumps so the deliberate crash leaves no artifacts.
            g.state = "aborting";
            sw.state = "aborted";
            sw.term_signal = SIGABRT;
            sw.flush();
#ifdef PR_SET_DUMPABLE
            prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
#endif
            ::sigset_t empty;
            sigemptyset(&empty);
            ::sigprocmask(SIG_SETMASK, &empty, nullptr);
            ::signal(SIGABRT, SIG_DFL);
            ::raise(SIGABRT);
            // Fallback if the signal was somehow caught.
            ::abort();
            for (;;) ::_exit(134);
        }

        g.state = "running";
        sw.state = "running";
        sw.flush();

        std::vector<double> load;
        try {
            load = pulse::simulateLoad(g.delay, candidate);
        } catch (const std::exception& e) {
            g.state = "fail";
            sw.state = "error";
            sw.exit_code = 3;
            sw.flush();
            std::ofstream ef(status_path, std::ios::app);
            ef << "message=" << e.what() << "\n";
            return 3;
        }
        g.load = load;
        double max_err = 0.0;
        for (int k = 0; k < period; ++k) {
            double e = load[(size_t)k] - (double)target[(size_t)k];
            if (e < 0) e = -e;
            if (e > max_err) max_err = e;
        }
        g.max_error = max_err;

        if (max_err > pulse::LOAD_TOL_MV + 1e-9) {
            g.state = "fail";
            sw.state = "failed";
            sw.exit_code = 2;
            sw.flush();
            return 2;
        }
        g.state = "pass";
        sw.state = (i + 1 == gears.size()) ? "passed" : "running";
        sw.flush();
    }

    sw.state = "passed";
    sw.exit_code = 0;
    sw.flush();
    return 0;
}

int runLauncher(const std::string& spec) {
    // Launcher role of the ELF: fork the detached worker (re-execing this same
    // binary in --worker mode), print its PID on stdout, then exit 0 at once.
    // The service reads the PID and reaps this launcher; the worker is
    // reparented to the service (its pidns sub-reaper) or to PID 1.
    std::string exe = selfPath();
    if (exe.empty()) exe = "pulse_guard";

    pid_t worker = ::fork();
    if (worker < 0) {
        std::printf("fork");
        std::fflush(stdout);
        std::fprintf(stderr, "pulse_guard: fork: %s\n", std::strerror(errno));
        return 111;
    }
    if (worker == 0) {
        // Detached verifier: own session, standard streams on /dev/null.
        ::setsid();
        int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            ::dup2(devnull, STDIN_FILENO);
            ::dup2(devnull, STDOUT_FILENO);
            ::dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) ::close(devnull);
        }
        ::execl(exe.c_str(), exe.c_str(), "--worker", spec.c_str(),
                (char*)nullptr);
        ::_exit(112);
    }
    std::printf("%d", (int)worker);
    std::fflush(stdout);
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc >= 3 && std::strcmp(argv[1], "--worker") == 0) {
        return runWorker(argv[2]);
    }
    if (argc >= 3 && std::strcmp(argv[1], "--launch") == 0) {
        return runLauncher(argv[2]);
    }
    std::fprintf(stderr,
                 "pulse_guard: internal table-guard launcher/worker. "
                 "Usage: pulse_guard --launch|--worker <spec-file>\n");
    return 3;
}
