#!/usr/bin/env python3
"""End-to-end HTTP checks for the pulse table-compilation service.

Runs against a live service (see scripts/run_e2e.sh or docker compose).
Uses only the Python standard library so it runs under `python3 -I`.

Verifies the three documented anchor scenarios plus range gating, state
retention, validation and a few general solver invariants.
"""
import argparse
import json
import sys
import urllib.error
import urllib.request

FAILURES = 0
CHECKS = 0


def check(cond, name, detail=""):
    global CHECKS, FAILURES
    CHECKS += 1
    if cond:
        print(f"  PASS  {name}")
    else:
        FAILURES += 1
        print(f"  FAIL  {name}  {detail}")


def call(base, method, path, payload=None, timeout=30):
    url = base.rstrip("/") + path
    data = None
    headers = {}
    if payload is not None:
        data = json.dumps(payload).encode()
        headers["Content-Type"] = "application/json"
    req = urllib.request.Request(url, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, json.loads(r.read().decode())
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read().decode())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--base-url", default="http://127.0.0.1:8080")
    args = ap.parse_args()
    base = args.base_url

    print(f"[e2e] target {base}")

    st, h = call(base, "GET", "/healthz")
    check(st == 200 and h.get("status") == "ok", "GET /healthz ok", str(h))

    st, a0 = call(base, "GET", "/api/v1/active")
    check(st == 200, "GET /api/v1/active reachable", str(a0))

    D1 = [1000, 0, 1000, 0, 0, 0, 0, 0]
    T_A = [700, 0, 1100, 0, 300, 0, -100, 0]
    T_FIRST = [1000, 0, 0, 0, 0, 0, 0, 0]
    TV_EVEN = [250, 750, 250, 750]

    # B1: the documented tau=1 scenario accepts D1 with +/-1000 mV.
    st, c1 = call(base, "POST", "/api/v1/compile",
                  {"delay": 1, "period": 8, "target": T_A, "range_mv": 1000})
    check(st == 200, "B1 compile HTTP 200", str(c1))
    check(c1.get("status") == "ok", "B1 status ok within +/-1000", str(c1))
    check(c1.get("peak_mv") == 1000, "B1 peak == 1000", str(c1))
    check(c1.get("table") == D1, "B1 table == [1000,0,1000,0,0,0,0,0]", str(c1.get("table")))
    check(abs(c1.get("max_load_error_mv", 1)) <= 0.01, "B1 load error <= 0.01 mV", str(c1))
    check(c1.get("applied") is True, "B1 table applied as in-use", str(c1))

    st, act = call(base, "GET", "/api/v1/active")
    check(act.get("has_active") and act.get("table") == D1 and act.get("delay") == 1,
          "active table is D1 at delay 1", str(act))

    # B2: only-first-beat target is unreachable; active table retained.
    st, c2 = call(base, "POST", "/api/v1/compile",
                  {"delay": 1, "period": 8, "target": T_FIRST, "range_mv": 1_000_000})
    check(c2.get("status") == "unreachable", "B2 single-first-beat target unreachable", str(c2))
    check(c2.get("applied") is False and "table" not in c2, "B2 no table applied", str(c2))
    st, act2 = call(base, "GET", "/api/v1/active")
    check(act2.get("table") == D1, "B2 original in-use table retained", str(act2))

    # B3: change branch delay to 2 and query the in-use table.
    st, q3 = call(base, "POST", "/api/v1/query", {"delay": 2})
    check(st == 200 and q3.get("status") == "ok", "B3 query ok", str(q3))
    load = q3.get("load_mv", [])
    even = [load[i] for i in (0, 2, 4, 6)] if len(load) == 8 else []
    check(len(even) == 4 and all(abs(a - b) <= 0.01 for a, b in zip(even, TV_EVEN)),
          "B3 tau=2 even-beat load == [250,750,250,750]", f"even={even}")
    check(q3.get("mismatched") is True, "B3 mismatch flagged vs tau=1 target", str(q3))

    # Query is a read-only operation.
    st, act3 = call(base, "GET", "/api/v1/active")
    check(act3.get("table") == D1 and act3.get("delay") == 1,
          "B3 query does not mutate active state", str(act3))

    # Range gating: the same target needs peak 1000; a +/-500 range is over range
    # and must not replace the active table.
    st, c4 = call(base, "POST", "/api/v1/compile",
                  {"delay": 1, "period": 8, "target": T_A, "range_mv": 500})
    check(c4.get("status") == "over_range" and c4.get("required_peak_mv") == 1000,
          "small range -> over_range with required peak 1000", str(c4))
    check("table" not in c4 and c4.get("applied") is False,
          "over-range reports peak only and applies nothing", str(c4))
    st, act4 = call(base, "GET", "/api/v1/active")
    check(act4.get("table") == D1, "over-range keeps previous table", str(act4))

    # Boundary range exactly equal to the peak is accepted.
    st, c5 = call(base, "POST", "/api/v1/compile",
                  {"delay": 1, "period": 8, "target": T_A, "range_mv": 1000})
    check(c5.get("status") == "ok" and c5.get("table") == D1,
          "range == peak boundary accepted", str(c5))

    # Validation errors.
    st, bad = call(base, "POST", "/api/v1/compile",
                   {"delay": 99, "period": 8, "target": T_A, "range_mv": 10})
    check(bad.get("status") == "invalid", "delay out of range invalid", str(bad))
    st, bad = call(base, "POST", "/api/v1/compile",
                   {"delay": 1, "period": 4, "target": [1, 2, 3], "range_mv": 10})
    check(bad.get("status") == "invalid", "target length mismatch invalid", str(bad))
    st, bad = call(base, "POST", "/api/v1/query", {})
    check(bad.get("status") == "invalid", "query without delay invalid", str(bad))

    # General round-trip through the HTTP API on a fresh target built from the
    # solver's integer-exact family (tau=3,N=12).
    tau, N, s = 3, 12, 6
    u = [0] * N
    for k in range(N):
        u[k] = (k * 37) % 500 - 250
    # force equal parity along each delay cycle
    seen = [False] * N
    for start in range(N):
        if seen[start]:
            continue
        parity = u[start] & 1
        k = start
        while not seen[k]:
            seen[k] = True
            if (u[k] & 1) != parity:
                u[k] += 1 if parity == 1 else -1
            k = (k - s) % N
    Tg = [u[k] + u[(k - s) % N] for k in range(N)]
    st, c6 = call(base, "POST", "/api/v1/compile",
                  {"delay": tau, "period": N, "target": Tg, "range_mv": 10_000_000})
    check(c6.get("status") == "ok" and c6.get("max_load_error_mv", 1) <= 0.01,
          f"general tau={tau},N={N} integer-exact target compiles", str(c6)[:300])
    if c6.get("status") == "ok":
        tbl = c6["table"]
        check(len(tbl) == N and all(isinstance(v, int) and abs(v) <= c6["peak_mv"]
                                     for v in tbl),
              "returned table length N, integer, within reported peak")

    print(f"\n[e2e] checks={CHECKS} failures={FAILURES}")
    return 1 if FAILURES else 0


if __name__ == "__main__":
    sys.exit(main())
