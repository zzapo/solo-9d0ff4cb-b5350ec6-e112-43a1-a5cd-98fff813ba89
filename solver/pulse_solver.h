// pulse_solver.h — C++ solving library for the pulse-calibration drive-table compiler.
//
// Fixture model (see task specification):
//   * Three lossless 50 ohm lines meet at a direct T junction.
//   * The two ends of the main through-line are matched (source side with the
//     matched generator, load side with a 50 ohm load), so no wave returns from
//     either main-line end.
//   * The third arm is the open-circuit test line. Its one-way delay is tau
//     integer beats; a wave launched into it returns to the junction after
//     q = 2*tau beats with open-end voltage reflection coefficient +1.
//   * Drive d[k] is the source-side incident wave at the junction (integer mV).
//   * Target / load y[k] is the outgoing wave from the junction toward the
//     matched load (mV).
//
// At the T junction the three equal Z0 ports give the wave scattering
//   V = (2/3) * (d + e)          (junction voltage; load port incident = 0)
//   u = V - e = (2/3) d - (1/3) e   (outgoing wave into the open stub)
//   e[k] = u[k - q]               (round-trip echo, periodic steady state)
//   y[k] = V[k]                   (outgoing wave toward the load)
//
// Eliminating u yields the steady-state relations used by the compiler:
//   (I + P) u = T            with P the q-beat cyclic delay operator and T=y
//   d = (3/2) T - P u
// which is equivalent to the forward map implemented by simulateLoad().
//
// The compiler searches the integer-mV drive table of one period that
// reproduces an integer-mV periodic target within LOAD_TOL_MV and has the
// smallest possible peak P = max |d[k]|, optionally bounded by a symmetric
// range R. Stateful compilation keeps the last accepted table as the active
// ("in-use") table; rejected requests never change it.

#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace pulse {

constexpr double LOAD_TOL_MV = 0.01;   // absolute load / peak acceptance tolerance
constexpr int MIN_DELAY = 1;
constexpr int MAX_DELAY = 32;
constexpr int MIN_PERIOD = 2;
constexpr int MAX_PERIOD = 256;

enum class Status {
    Ok,            // solution within range: table returned and set active
    OverRange,     // a minimum-peak table exists but its peak exceeds the range
    Unreachable,   // no drive (any range) can reproduce the target within tolerance
    Invalid        // bad request parameters
};

struct CompileRequest {
    int delay = 1;                       // branch one-way delay tau, beats [1,32]
    int period = 8;                      // period N, beats [2,256]
    std::vector<int> target;             // length N, integer mV
    int range_mv = 1000;                 // symmetric drive range +/- range_mv (>=0)
};

struct CompileResult {
    Status status = Status::Invalid;
    int peak_mv = 0;                     // minimum drive peak of the solution
    int required_peak_mv = 0;            // peak reported on OverRange (== peak_mv)
    std::vector<int> table;              // one-period integer drive table (Ok only)
    double max_load_error_mv = 0.0;      // max |L d - target| for the returned table
    bool applied = false;                // true iff the active table was replaced
    std::string message;
};

struct QueryResult {
    int delay = 0;
    std::vector<double> load_mv;         // new steady-state load waveform, length N
    double max_error_vs_target_mv = 0.0; // max |load - active target|
    bool mismatched = false;             // max error > LOAD_TOL_MV
    bool has_active = false;
    std::string message;
};

// Pure forward simulation: periodic steady-state load waveform for a periodic
// integer drive table under branch one-way delay tau. Values are mV.
// Throws std::invalid_argument on bad parameters / table length.
std::vector<double> simulateLoad(int tau, const std::vector<int>& drive);

// Same as simulateLoad but writes into a caller-owned buffer of length N.
void simulateLoadInto(int tau, const std::vector<int>& drive, double* out);

// Stateless compiler: find the minimum-peak integer drive table for target.
// Does not touch any active-table state.
CompileResult solve(const CompileRequest& req);

// Stateful compiler/service core: keeps the active in-use table and its target
// and delay. compile() applies the new table only when status == Ok.
class TableService {
public:
    TableService() = default;

    bool hasActive() const { return has_active_; }
    int activeDelay() const { return active_delay_; }
    const std::vector<int>& activeTable() const { return active_table_; }
    const std::vector<int>& activeTarget() const { return active_target_; }

    // Compile against the current state. On Ok the returned table becomes active.
    CompileResult compile(const CompileRequest& req);

    // Query the active table under a (possibly new) branch delay.
    QueryResult query(int new_delay) const;

    // Replace the active table directly (used by the bench/API to install a
    // known table with its target). Returns false on bad arguments.
    bool installActive(int delay, const std::vector<int>& table,
                       const std::vector<int>& target);

    void reset();

private:
    bool has_active_ = false;
    int active_delay_ = 0;
    std::vector<int> active_table_;
    std::vector<int> active_target_;
};

// Human-readable status name.
const char* statusName(Status s);

}  // namespace pulse
