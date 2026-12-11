// guard_manager.h — table-guard verification manager.
//
// A guarded verification compiles a candidate drive table (statelessly, so the
// in-use table is never touched at request time) and, when the candidate fits
// the requested range, spawns a detached background verifier through the
// Linux ELF launcher (service/pulse_guard). The launcher forks the actual
// verifier and exits 0 immediately; the verifier is reparented off the service
// and reports per-delay load checks through a status file. The service adopts
// it as a sub-reaper, so nothing ever stays a zombie.
//
// The candidate replaces the in-use table only once the whole run finishes with
// every gear within 0.01 mV, exit code 0 and no successful table swap in the
// meantime (otherwise the run is "stale" and is discarded).
#pragma once

#include <mutex>
#include <string>
#include <vector>

#include "pulse_solver.h"

namespace pulseguard {

struct GearState {
    int delay = 0;
    std::string state = "pending";       // pending|paused|running|pass|fail|skipped
    double max_error_mv = 0.0;
    std::vector<double> load_mv;
};

struct GuardJob {
    std::string id;
    std::string state = "starting";      // see STATE_* below
    bool pause_before_last = false;
    int abort_at_gear = 0;               // 0 = never raise SIGABRT
    bool launched = false;
    bool spawn_failed = false;
    std::string spawn_error;

    // Compile parameters of the guarded request.
    pulse::CompileRequest request;
    std::vector<int> candidate_table;
    int peak_mv = 0;

    // Process bookkeeping.
    int launcher_pid = -1;               // ELF launcher PID (exits 0 at once)
    int verifier_pid = -1;               // detached verifier PID
    int orphan_ppid = -1;                // verifier's parent PID after detach
    int launcher_exit_code = -1;         // -1 while in flight
    int exit_code = -1;                  // verifier WEXITSTATUS while in flight
    int term_signal = 0;                 // verifier WTERMSIG (e.g. 6 = SIGABRT)
    bool launcher_reaped = false;
    bool verifier_reaped = false;

    // Outcome.
    bool all_gears_pass = false;
    bool stale = false;                  // a successful swap happened mid-run
    bool applied = false;                // candidate installed at completion
    bool finalized = false;              // terminal bookkeeping done once
    std::string message;

    int generation_at_start = 0;         // table generation captured at spawn
    std::vector<GearState> gears;

    std::string spec_path;
    std::string status_path;
    std::string resume_path;
};

// State names.
constexpr const char* STATE_STARTING = "starting";
constexpr const char* STATE_RUNNING = "running";
constexpr const char* STATE_PAUSED = "paused";
constexpr const char* STATE_PASSED = "passed";
constexpr const char* STATE_FAILED = "failed";
constexpr const char* STATE_ABORTED = "aborted";
constexpr const char* STATE_STALE = "stale";
constexpr const char* STATE_ERROR = "error";

class GuardManager {
public:
    // table_mu guards the shared TableService; the manager has its own mutex.
    GuardManager(pulse::TableService* service, std::mutex* table_mu);

    // Locate the launcher ELF. Honors PULSE_GUARD_BIN, then searches the
    // directory of the running executable and ./service relative to CWD.
    void resolveLauncher();
    const std::string& launcherPath() const { return launcher_path_; }

    // Compile the request statelessly and, on an in-range solution, start the
    // detached verifier. Returns the HTTP response body and sets http_status.
    // Over-range / unreachable / invalid requests never spawn a sample and
    // never touch the in-use table.
    std::string startVerification(const pulse::CompileRequest& req,
                                  const std::vector<int>& verify_delays,
                                  bool pause_before_last, int abort_at_gear,
                                  int& http_status);

    // Refresh detached children (non-blocking waitpid), update job states,
    // apply candidates of finished good runs when not stale.
    void poll();

    // Release a paused verifier. id empty = the latest job.
    std::string resume(const std::string& id, int& http_status);

    // Status of one job (id empty = latest) as the JSON response body.
    std::string status(const std::string& id, int& http_status) const;

    // Table generation bumped on every successful in-use table swap; used to
    // detect stale verification runs.
    int currentGeneration();
    void bumpGeneration();

    static std::string jobToJson(const GuardJob& job);

private:
    GuardJob* findJob(const std::string& id);
    const GuardJob* findJob(const std::string& id) const;
    bool hasActiveJob() const;
    void trimJobHistory();
    bool spawnVerifier(GuardJob& job, int& http_status, std::string& error);
    void refreshFromStatusFile(GuardJob& job) const;
    void finalize(GuardJob& job);
    std::string makeJobId() const;

    pulse::TableService* service_;
    std::mutex* table_mu_;
    mutable std::mutex mu_;
    std::vector<GuardJob> jobs_;          // newest at the back
    std::string runtime_dir_;
    std::string launcher_path_;
    int generation_ = 0;
    uint64_t job_seq_ = 0;
};

}  // namespace pulseguard
