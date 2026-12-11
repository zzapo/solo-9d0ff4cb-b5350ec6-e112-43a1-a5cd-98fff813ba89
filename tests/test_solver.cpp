// tests/test_solver.cpp — focused unit tests for the C++ solver API.
// The broader acceptance suite lives in bench/bench.cpp; this file is the
// `make unit` target and uses a tiny assert-style harness (no framework).
#include "pulse_solver.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace pulse;

static int failures = 0;
static void expect(bool cond, const std::string& name) {
    std::printf("%s  %s\n", cond ? "PASS" : "FAIL", name.c_str());
    if (!cond) ++failures;
}

int main() {
    // Periodic steady-state sanity: N=4, tau=1 -> round-trip shift s=2 pairs
    // beats (0,2); a single 1000 mV pulse at beat 0 settles to the balanced
    // T-junction steady waveform [500,0,500,0].
    {
        std::vector<int> d = {1000, 0, 0, 0};
        auto y = simulateLoad(1, d);
        expect(y.size() == 4, "simulateLoad returns one period");
        bool ok = std::fabs(y[0] - 500.0) < 1e-9 && std::fabs(y[2] - 500.0) < 1e-9 &&
                  std::fabs(y[1]) < 1e-9 && std::fabs(y[3]) < 1e-9;
        expect(ok, "periodic T-junction response is [500,0,500,0]");
    }

    // The documented tau=1 anchor target has D1 as its exact min-peak drive.
    {
        CompileRequest r;
        r.delay = 1; r.period = 8;
        r.target = {700, 0, 1100, 0, 300, 0, -100, 0};
        r.range_mv = 1000;
        CompileResult c = solve(r);
        expect(c.status == Status::Ok, "anchor target compiles ok");
        expect(c.peak_mv == 1000, "anchor peak 1000");
        expect(c.table == std::vector<int>{1000, 0, 1000, 0, 0, 0, 0, 0},
               "anchor table D1");
        expect(c.max_load_error_mv <= 0.01, "anchor error within tolerance");
    }

    // Structural unreachability of the single-first-beat target at tau=1.
    {
        CompileRequest r;
        r.delay = 1; r.period = 8;
        r.target = {1000, 0, 0, 0, 0, 0, 0, 0};
        r.range_mv = 1'000'000'000;
        expect(solve(r).status == Status::Unreachable,
               "single first beat target unreachable at tau=1,N=8");
    }

    // Range gate without state mutation.
    {
        TableService svc;
        std::vector<int> D1 = {1000, 0, 1000, 0, 0, 0, 0, 0};
        std::vector<int> TA = {700, 0, 1100, 0, 300, 0, -100, 0};
        expect(svc.installActive(1, D1, TA), "install active");
        CompileRequest r;
        r.delay = 1; r.period = 8; r.target = TA; r.range_mv = 100;
        CompileResult c = svc.compile(r);
        expect(c.status == Status::OverRange && c.required_peak_mv == 1000,
               "over-range reports required peak");
        expect(svc.activeTable() == D1, "active table retained");
    }

    // Boundary delays and periods are accepted by validation.
    {
        CompileRequest r;
        r.delay = 32; r.period = 2; r.target = {0, 0}; r.range_mv = 1000;
        expect(solve(r).status != Status::Invalid, "tau=32,N=2 accepted");
        r.delay = 1; r.period = 256; r.target.assign(256, 0);
        expect(solve(r).status == Status::Ok && solve(r).peak_mv == 0,
               "tau=1,N=256 zero target -> zero table");
        r.delay = 0;
        expect(solve(r).status == Status::Invalid, "tau=0 invalid");
        r.delay = 33;
        expect(solve(r).status == Status::Invalid, "tau=33 invalid");
    }

    // Query profile for the documented delay change.
    {
        TableService svc;
        std::vector<int> D1 = {1000, 0, 1000, 0, 0, 0, 0, 0};
        std::vector<int> TA = {700, 0, 1100, 0, 300, 0, -100, 0};
        svc.installActive(1, D1, TA);
        QueryResult q = svc.query(2);
        expect(q.mismatched, "tau=2 query flagged mismatched");
        expect(std::fabs(q.load_mv[0] - 250) < 0.01 &&
               std::fabs(q.load_mv[2] - 750) < 0.01 &&
               std::fabs(q.load_mv[4] - 250) < 0.01 &&
               std::fabs(q.load_mv[6] - 750) < 0.01,
               "tau=2 even load [250,750,250,750]");
    }

    std::printf("\nunit failures=%d\n", failures);
    return failures ? 1 : 0;
}
