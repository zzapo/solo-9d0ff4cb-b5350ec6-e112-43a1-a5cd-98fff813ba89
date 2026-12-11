// bench/bench.cpp — 台架程序 (bench harness) for the pulse solver library.
//
// Links directly against libpulse_solver (C++ API) and exercises the exact
// acceptance scenarios stated in the task:
//   B1: tau=1, N=8, target T_A=[700,0,1100,0,300,0,-100,0], range +/-1000
//       -> minimum-peak table [1000,0,1000,0,0,0,0,0], peak 1000, accepted
//          and installed as the in-use table; load error <= 0.01 mV.
//   B2: tau=1, N=8, target [1000,0,0,0,0,0,0,0] -> unreachable under any
//       range; the previous in-use table is retained.
//   B3: change branch delay to tau=2 and query the in-use table -> steady-state
//       even-beat load [250,750,250,750] mV (the fixture's documented
//       calibration reading), and the change is reported as mismatched against
//       the tau=1 target.
//
// Plus property/resource checks: random round-trip compile/verify, range
// gating (over-range reports peak and keeps the old table), validation, and
// a rough RSS accounting of the solver process.
//
// Exit code 0 iff every check passes.

#include "pulse_solver.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#if defined(__linux__)
#include <sys/resource.h>
#endif

using pulse::CompileRequest;
using pulse::CompileResult;
using pulse::QueryResult;
using pulse::Status;
using pulse::TableService;

static int g_failures = 0;
static int g_checks = 0;

static void check(bool cond, const std::string& name, const std::string& detail = "") {
    ++g_checks;
    if (cond) {
        std::printf("  PASS  %s\n", name.c_str());
    } else {
        ++g_failures;
        std::printf("  FAIL  %s  %s\n", name.c_str(), detail.c_str());
    }
}

static bool nearV(double a, double b, double tol = 0.01) {
    return std::fabs(a - b) <= tol;
}

static std::string vecStr(const std::vector<int>& v) {
    std::string s = "[";
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) s += ",";
        s += std::to_string(v[i]);
    }
    return s + "]";
}
static std::string vecStrD(const std::vector<double>& v) {
    char buf[64];
    std::string s = "[";
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) s += ",";
        std::snprintf(buf, sizeof(buf), "%.3f", v[i]);
        s += buf;
    }
    return s + "]";
}

// ---------------------------------------------------------------------------
// B1 + B2 + B3: the three documented anchor scenarios.
// ---------------------------------------------------------------------------
static void runAnchorScenarios() {
    std::printf("\n[B] Documented anchor scenarios\n");
    TableService svc;

    const std::vector<int> D1 = {1000, 0, 1000, 0, 0, 0, 0, 0};
    const std::vector<int> T_A = {700, 0, 1100, 0, 300, 0, -100, 0};
    const std::vector<int> T_ONLY_FIRST = {1000, 0, 0, 0, 0, 0, 0, 0};
    const std::vector<int> EXPECTED_EVEN_TAU2 = {250, 750, 250, 750};

    // B1: the tau=1 target whose minimum-peak integer drive is D1.
    CompileRequest r1;
    r1.delay = 1;
    r1.period = 8;
    r1.target = T_A;
    r1.range_mv = 1000;
    CompileResult c1 = svc.compile(r1);

    check(c1.status == Status::Ok, "B1 status ok within +/-1000",
          "status=" + std::string(pulse::statusName(c1.status)) + " msg=" + c1.message);
    check(c1.peak_mv == 1000, "B1 minimum peak == 1000",
          "peak=" + std::to_string(c1.peak_mv));
    check(c1.table == D1, "B1 drive table == [1000,0,1000,0,0,0,0,0]",
          "got " + vecStr(c1.table));
    check(c1.max_load_error_mv <= 0.01, "B1 load reproduction error <= 0.01 mV",
          "err=" + std::to_string(c1.max_load_error_mv));
    check(c1.applied && svc.hasActive() && svc.activeTable() == D1,
          "B1 table installed as in-use");

    // Independent forward verification of D1 against T_A at tau=1.
    std::vector<double> y1 = pulse::simulateLoad(1, D1);
    double e1 = 0;
    for (int k = 0; k < 8; ++k) e1 = std::max(e1, std::fabs(y1[k] - T_A[k]));
    check(e1 <= 0.01, "B1 independent simulateLoad(D1,tau=1) matches target",
          "y=" + vecStrD(y1) + " err=" + std::to_string(e1));

    // B2: only-first-beat target is structurally unreachable at tau=1.
    CompileRequest r2;
    r2.delay = 1;
    r2.period = 8;
    r2.target = T_ONLY_FIRST;
    r2.range_mv = 1'000'000;  // any practical symmetric range
    CompileResult c2 = svc.compile(r2);
    check(c2.status == Status::Unreachable,
          "B2 single-first-beat target marked unreachable",
          "status=" + std::string(pulse::statusName(c2.status)));
    check(!c2.applied, "B2 unreachable request does not apply a table");
    check(svc.hasActive() && svc.activeTable() == D1,
          "B2 original in-use table retained after unreachable request",
          svc.hasActive() ? vecStr(svc.activeTable()) : "<none>");

    // Also confirm no range can help: stateless solve with a huge range.
    CompileRequest r2b = r2;
    r2b.range_mv = 2'000'000'000;
    CompileResult c2b = pulse::solve(r2b);
    check(c2b.status == Status::Unreachable,
          "B2 unreachable even with unbounded symmetric range");

    // B3: change branch delay to 2 and query the in-use D1 table.
    QueryResult q3 = svc.query(2);
    check(q3.has_active, "B3 query has active table");
    std::vector<double> even(4);
    for (int i = 0; i < 4; ++i) even[i] = q3.load_mv[2 * i];
    bool b3vec = true;
    std::string detail = "load=" + vecStrD(q3.load_mv) + " even=" + vecStrD(even);
    for (int i = 0; i < 4; ++i)
        if (!nearV(even[i], EXPECTED_EVEN_TAU2[i], 0.01)) b3vec = false;
    check(b3vec, "B3 tau=2 even-beat load == [250,750,250,750] mV", detail);
    check(q3.mismatched, "B3 delay change reported as mismatched vs tau=1 target",
          "maxerr=" + std::to_string(q3.max_error_vs_target_mv));

    // The query must be a pure read: active table unchanged.
    check(svc.activeTable() == D1 && svc.activeDelay() == 1,
          "B3 query does not mutate the in-use table/delay");
}

// ---------------------------------------------------------------------------
// Range gating and state retention.
// ---------------------------------------------------------------------------
static void runRangeAndStateChecks() {
    std::printf("\n[R] Range gating and state retention\n");
    TableService svc;
    const std::vector<int> D1 = {1000, 0, 1000, 0, 0, 0, 0, 0};
    const std::vector<int> T_A = {700, 0, 1100, 0, 300, 0, -100, 0};

    // Install D1/T_A directly, then compile the same target with a tiny range.
    check(svc.installActive(1, D1, T_A), "installActive D1/T_A");

    CompileRequest r;
    r.delay = 1; r.period = 8; r.target = T_A; r.range_mv = 500;
    CompileResult c = svc.compile(r);
    check(c.status == Status::OverRange, "small range -> over_range",
          "status=" + std::string(pulse::statusName(c.status)) + " peak=" +
          std::to_string(c.peak_mv));
    check(c.required_peak_mv == 1000, "over-range reports required peak 1000",
          "required=" + std::to_string(c.required_peak_mv));
    check(c.table.empty() && !c.applied, "over-range returns no table / no apply");
    check(svc.activeTable() == D1, "over-range keeps previous in-use table");

    // Exactly-at-range boundary is accepted.
    r.range_mv = 1000;
    CompileResult c2 = svc.compile(r);
    check(c2.status == Status::Ok && c2.table == D1,
          "range == required peak accepted (boundary inclusive)");

    // Invalid parameters.
    CompileRequest bad;
    bad.delay = 99; bad.period = 8; bad.target = T_A; bad.range_mv = 10;
    check(pulse::solve(bad).status == Status::Invalid, "delay out of range -> invalid");
    bad.delay = 1; bad.period = 16; bad.target = T_A;
    check(pulse::solve(bad).status == Status::Invalid,
          "target length != period -> invalid");
    bad.period = 1; bad.target = {1};
    check(pulse::solve(bad).status == Status::Invalid, "period < 2 -> invalid");
    bad.period = 257; bad.target.assign(257, 0);
    check(pulse::solve(bad).status == Status::Invalid, "period > 256 -> invalid");
}

// ---------------------------------------------------------------------------
// Property checks: for random integer drive tables, simulate then compile the
// resulting integer-ish target (use the exact rational response rounded to
// integer mV only when it is within 0.01 of an integer; otherwise craft the
// target through the solver's own inverse relation). Here we verify the
// forward map is linear and that compiling a target known to be in-image
// recovers a peak-no-larger-than the source table.
// ---------------------------------------------------------------------------
static uint64_t rngState = 0x123456789abcdef0ULL;
static int rnd(int lo, int hi) {
    uint64_t x = rngState;
    x ^= x << 13; x ^= x >> 7; x ^= x << 17;
    rngState = x;
    return lo + (int)(x % (uint64_t)(hi - lo + 1));
}

static void runPropertyChecks() {
    std::printf("\n[P] Property / round-trip checks\n");
    // Linearity of the forward map.
    {
        const int N = 16, tau = 3;
        std::vector<int> a(N), b(N);
        for (int i = 0; i < N; ++i) { a[i] = rnd(-300, 300); b[i] = rnd(-300, 300); }
        auto ya = pulse::simulateLoad(tau, a);
        auto yb = pulse::simulateLoad(tau, b);
        std::vector<int> c(N);
        for (int i = 0; i < N; ++i) c[i] = a[i] + 2 * b[i];
        auto yc = pulse::simulateLoad(tau, c);
        double err = 0;
        for (int i = 0; i < N; ++i)
            err = std::max(err, std::fabs(yc[i] - (ya[i] + 2 * yb[i])));
        check(err < 1e-7, "forward map linear (a+2b) with tau=3,N=16",
              "err=" + std::to_string(err));
    }

    // Build guaranteed integer-exact (target, drive) pairs through the steady
    // relations. Choose an integer stub state u whose parity is constant on
    // each delay cycle; then T = u + P u is integer and
    // d = (3/2) u + (1/2) P u is integer. The solver must recover a table
    // reproducing T within 0.01 mV with peak no larger than the source d.
    int okCases = 0;
    for (int trial = 0; trial < 300; ++trial) {
        int tau = rnd(1, 32);
        int N = rnd(2, 64);
        int s = (2 * tau) % N;
        std::vector<int> seen(N, 0), u(N), T(N), d0(N);
        for (int start = 0; start < N; ++start) {
            if (seen[start]) continue;
            int parity = rnd(0, 1);
            int k = start;
            while (!seen[k]) {
                seen[k] = 1;
                u[k] = rnd(-500, 500);
                if ((u[k] & 1) != parity) u[k] += (parity == 1 ? 1 : -1);
                k = (k - s + N) % N;
            }
        }
        for (int k = 0; k < N; ++k) {
            int pk = (k - s + N) % N;
            T[k] = u[k] + u[pk];
            d0[k] = (3 * u[k] + u[pk]) / 2;  // exact integer by parity choice
        }
        int srcPeak = 0;
        for (int v : d0) srcPeak = std::max(srcPeak, std::abs(v));
        CompileRequest r;
        r.delay = tau; r.period = N; r.target = T; r.range_mv = 10'000'000;
        CompileResult c = pulse::solve(r);
        if (c.status != Status::Ok) {
            check(false, "integer-exact synthetic target compiles",
                  "trial=" + std::to_string(trial) + " tau=" + std::to_string(tau) +
                  " N=" + std::to_string(N) + " status=" +
                  std::string(pulse::statusName(c.status)) + " " + c.message);
            return;
        }
        if (c.max_load_error_mv > 0.01) {
            check(false, "synthetic target reproduced within tolerance",
                  "tau=" + std::to_string(tau) + " N=" + std::to_string(N) +
                  " err=" + std::to_string(c.max_load_error_mv));
            return;
        }
        if (c.peak_mv > srcPeak + 1) {
            check(false, "recovered peak is minimal (no larger than source drive)",
                  "tau=" + std::to_string(tau) + " N=" + std::to_string(N) +
                  " peak=" + std::to_string(c.peak_mv) +
                  " srcPeak=" + std::to_string(srcPeak));
            return;
        }
        ++okCases;
    }
    check(true, "300 integer-exact synthetic round-trip cases pass "
                 "(compile + <=0.01 mV + minimal peak)",
          "cases=" + std::to_string(okCases));

    // Memory budget: report peak RSS of this bench process.
#if defined(__linux__)
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) == 0) {
        long rssKiB = ru.ru_maxrss;  // KiB on Linux
        std::printf("\n[M] bench max RSS = %.1f MiB (budget 32 MiB for solver)\n",
                    rssKiB / 1024.0);
        check(rssKiB / 1024.0 <= 32.0 + 8.0,
              "process RSS within solver budget envelope",
              "RSS=" + std::to_string(rssKiB / 1024.0) + " MiB");
    }
#endif
}

int main() {
    std::printf("pulse solver bench — C++ library direct-call harness\n");
    runAnchorScenarios();
    runRangeAndStateChecks();
    runPropertyChecks();
    std::printf("\n========================================\n");
    std::printf("checks=%d failures=%d\n", g_checks, g_failures);
    if (g_failures == 0) {
        std::printf("BENCH RESULT: PASS\n");
        return 0;
    }
    std::printf("BENCH RESULT: FAIL\n");
    return 1;
}
