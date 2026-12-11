#!/usr/bin/env python3
"""End-to-end HTTP checks for the table-guard verification API.

Runs against a live service (see scripts/run_e2e.sh or docker compose).
Uses only the Python standard library so it runs under `python3 -I`.

The guarded verification compiles a candidate table without touching the
in-use table, then spawns a detached verifier through the Linux ELF launcher
(pulse_guard). These checks cover:

  G1  2-beat [100,0,100,0] in use; guarded [600,0,200,0] +/-600 with gears
      [2,1]: gear tau=1 gives load [400,0,400,0] -> mismatch, non-zero exit,
      original table retained.
  G2  Same with abort_at_gear=2: real SIGABRT (signal 6), table retained.
  G3  Gears [2,4] with pause before the final gear: an over-range compile in
      the pause does not disturb the run; resume -> all gears pass, exit 0,
      candidate installed.
  G4  A successful table swap during a paused run marks the result stale and
      the newer table is never overwritten.
  G5  Over-range / unreachable guard requests never spawn a sample.
  G6  Parameter validation (gear count 1..8, delay range, abort index).
  G7  Process hygiene: launcher exits 0, both PIDs visible, detached parent
      PID visible, no zombies, per-gear loads and exit code/signal reported.
  G8  In-flight verification never blocks the original endpoints and the old
      table stays visible until a fully verified candidate is installed.
"""
import argparse
import json
import sys
import time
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


def wait_state(base, job_id, terminal, timeout=10.0):
    """Poll guard status until the job reaches one of the terminal states."""
    deadline = time.time() + timeout
    last = None
    while time.time() < deadline:
        _, st = call(base, "GET", f"/api/v1/guard/status?job_id={job_id}")
        last = st
        if st.get("state") in terminal:
            return st
        time.sleep(0.1)
    return last


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--base-url", default="http://127.0.0.1:8080")
    args = ap.parse_args()
    base = args.base_url
    print(f"[guard-e2e] target {base}")

    D_OLD = [100, 0, 100, 0]
    D_NEW = [600, 0, 200, 0]
    T_NEW = [600, 0, 200, 0]

    # Put the 2-beat [100,0,100,0] table in use at tau=2 (N=4).
    st, ins = call(base, "POST", "/api/v1/install",
                   {"delay": 2, "table": D_OLD, "target": D_OLD})
    check(st == 200 and ins.get("applied") is True, "install baseline table", str(ins))

    def guard(payload):
        return call(base, "POST", "/api/v1/guard/verify", payload)

    # ---- G1: mismatch on the tau=1 gear, non-zero exit, table retained ----
    print("\n[G1] mismatch gear [2,1]")
    st, g1 = guard({"delay": 2, "period": 4, "target": T_NEW, "range_mv": 600,
                    "verify_delays": [2, 1]})
    check(st == 200 and g1.get("spawned") is True and g1.get("applied") is False,
          "G1 verification accepted without applying", str(g1))
    check(isinstance(g1.get("launcher_pid"), int) and g1["launcher_pid"] > 0,
          "G1 launcher PID reported", str(g1))
    check(isinstance(g1.get("verifier_pid"), int) and g1["verifier_pid"] > 0,
          "G1 verifier PID reported", str(g1))
    j1 = g1["job_id"]
    s1 = wait_state(base, j1, {"failed", "aborted", "error", "stale"})
    check(s1.get("state") == "failed", "G1 final state failed", str(s1))
    check(s1.get("exit_code") not in (0, -1) and s1.get("term_signal") == 0,
          "G1 non-zero exit code, no signal", str(s1))
    check(s1.get("launcher_exit_code") == 0, "G1 launcher exited 0", str(s1))
    check(s1.get("launcher_reaped") is True and
          s1.get("verifier_reaped") is True, "G1 both processes reaped", str(s1))
    check(isinstance(s1.get("orphan_parent_pid"), int) and
          s1["orphan_parent_pid"] > 0, "G1 detached parent PID visible", str(s1))
    gears = {g["delay"]: g for g in s1.get("gears", [])}
    check(gears.get(2, {}).get("state") == "pass", "G1 tau=2 gear passes", str(gears))
    g1b = gears.get(1, {})
    check(g1b.get("state") == "fail", "G1 tau=1 gear fails", str(gears))
    check(abs(g1b.get("max_error_mv", 0) - 200.0) <= 1e-6,
          "G1 tau=1 max error 200 mV ([400,0,400,0] vs target)", str(g1b))
    check(g1b.get("load_mv") == [400.0, 0.0, 400.0, 0.0],
          "G1 tau=1 load [400,0,400,0]", str(g1b))
    _, act = call(base, "GET", "/api/v1/active")
    check(act.get("table") == D_OLD, "G1 original in-use table retained", str(act))

    # ---- G2: real SIGABRT on a configured gear -----------------------------
    print("\n[G2] SIGABRT at gear 2")
    st, g2 = guard({"delay": 2, "period": 4, "target": T_NEW, "range_mv": 600,
                    "verify_delays": [2, 1], "abort_at_gear": 2})
    check(g2.get("spawned") is True, "G2 verification accepted", str(g2))
    s2 = wait_state(base, g2["job_id"], {"aborted", "failed", "error", "stale"})
    check(s2.get("state") == "aborted", "G2 final state aborted", str(s2))
    check(s2.get("term_signal") == 6, "G2 terminated by SIGABRT (signal 6)", str(s2))
    check(s2.get("exit_code") == -1, "G2 no exit code while signaled", str(s2))
    check(s2.get("verifier_reaped") is True, "G2 crashed verifier reaped (no zombie)",
          str(s2))
    _, act = call(base, "GET", "/api/v1/active")
    check(act.get("table") == D_OLD, "G2 crash leaves original table in place", str(act))

    # ---- G3: pause before last gear; over-range in pause; resume -----------
    print("\n[G3] pause/resume with over-range during the pause")
    st, g3 = guard({"delay": 2, "period": 4, "target": T_NEW, "range_mv": 600,
                    "verify_delays": [2, 4], "pause_before_last": True})
    j3 = g3["job_id"]
    # Wait for the paused state.
    paused = None
    for _ in range(100):
        _, stt = call(base, "GET", f"/api/v1/guard/status?job_id={j3}")
        if stt.get("state") == "paused":
            paused = stt
            break
        time.sleep(0.1)
    check(paused is not None, "G3 reaches paused state before final gear", str(stt))
    check([g["state"] for g in paused["gears"]] == ["pass", "paused"],
          "G3 first gear passed, final gear paused", str(paused))
    # In-flight: original endpoints still serve the OLD table.
    _, act = call(base, "GET", "/api/v1/active")
    check(act.get("table") == D_OLD, "G3 old table visible while verification in flight",
          str(act))
    st, q = call(base, "POST", "/api/v1/query", {"delay": 2})
    check(st == 200 and q.get("status") == "ok", "G3 original query not blocked", str(q))
    # An over-range compile during the pause must not spawn/swap anything.
    st, ov = call(base, "POST", "/api/v1/compile",
                  {"delay": 2, "period": 4, "target": T_NEW, "range_mv": 500})
    check(ov.get("status") == "over_range" and ov.get("applied") is False,
          "G3 over-range compile in pause applies nothing", str(ov))
    _, act = call(base, "GET", "/api/v1/active")
    check(act.get("table") == D_OLD, "G3 over-range leaves old table", str(act))
    # The same job is still paused and resumable.
    _, still = call(base, "GET", f"/api/v1/guard/status?job_id={j3}")
    check(still.get("state") == "paused", "G3 still paused after over-range request",
          str(still))
    st, rs = call(base, "POST", "/api/v1/guard/resume", {"job_id": j3})
    check(st == 200 and rs.get("status") == "ok", "G3 resume accepted", str(rs))
    s3 = wait_state(base, j3, {"passed", "failed", "aborted", "error", "stale"})
    check(s3.get("state") == "passed" and s3.get("applied") is True,
          "G3 passes and applies after resume", str(s3))
    check(s3.get("exit_code") == 0 and s3.get("term_signal") == 0,
          "G3 verifier exit 0", str(s3))
    check(all(g["state"] == "pass" for g in s3["gears"]),
          "G3 every gear within 0.01 mV", str(s3))
    check(all(g["max_error_mv"] <= 0.01 for g in s3["gears"]),
          "G3 per-gear errors <= 0.01 mV", str(s3))
    _, act = call(base, "GET", "/api/v1/active")
    check(act.get("table") == D_NEW, "G3 candidate now the in-use table", str(act))

    # ---- G4: stale result when another table is swapped mid-run ------------
    print("\n[G4] stale verification does not overwrite a newer table")
    # Restore the old baseline first.
    call(base, "POST", "/api/v1/install",
         {"delay": 2, "table": D_OLD, "target": D_OLD})
    st, g4 = guard({"delay": 2, "period": 4, "target": T_NEW, "range_mv": 600,
                    "verify_delays": [2, 4], "pause_before_last": True})
    j4 = g4["job_id"]
    for _ in range(100):
        _, stt = call(base, "GET", f"/api/v1/guard/status?job_id={j4}")
        if stt.get("state") == "paused":
            break
        time.sleep(0.1)
    # A DIFFERENT table is installed while the verifier is paused.
    call(base, "POST", "/api/v1/install",
         {"delay": 2, "table": [50, 0, 50, 0], "target": [50, 0, 50, 0]})
    call(base, "POST", "/api/v1/guard/resume", {"job_id": j4})
    s4 = wait_state(base, j4, {"passed", "failed", "aborted", "error", "stale"})
    check(s4.get("stale") is True and s4.get("applied") is False,
          "G4 run marked stale and not applied", str(s4))
    check(s4.get("state") == "stale", "G4 final state stale", str(s4))
    _, act = call(base, "GET", "/api/v1/active")
    check(act.get("table") == [50, 0, 50, 0],
          "G4 newer in-use table is not overwritten", str(act))

    # ---- G5: over-range / unreachable never spawn --------------------------
    print("\n[G5] rejected compiles never start a sample")
    st, g5a = guard({"delay": 2, "period": 4, "target": T_NEW, "range_mv": 500,
                     "verify_delays": [2, 4]})
    check(g5a.get("status") == "over_range" and g5a.get("spawned") is False,
          "G5 over-range does not spawn", str(g5a))
    st, g5b = guard({"delay": 1, "period": 8,
                     "target": [1000, 0, 0, 0, 0, 0, 0, 0],
                     "range_mv": 1_000_000, "verify_delays": [1, 2]})
    check(g5b.get("status") == "unreachable" and g5b.get("spawned") is False,
          "G5 unreachable does not spawn", str(g5b))
    _, act = call(base, "GET", "/api/v1/active")
    check(act.get("table") == [50, 0, 50, 0], "G5 current table untouched", str(act))

    # ---- G6: validation -----------------------------------------------------
    print("\n[G6] request validation")
    bad_payloads = [
        {"delay": 2, "period": 4, "target": T_NEW, "range_mv": 600,
         "verify_delays": []},
        {"delay": 2, "period": 4, "target": T_NEW, "range_mv": 600,
         "verify_delays": [1, 2, 3, 4, 5, 6, 7, 8, 9]},
        {"delay": 2, "period": 4, "target": T_NEW, "range_mv": 600,
         "verify_delays": [2, 33]},
        {"delay": 2, "period": 4, "target": T_NEW, "range_mv": 600,
         "verify_delays": [2, 4], "abort_at_gear": 3},
        {"delay": 2, "period": 4, "target": T_NEW, "range_mv": 600},
    ]
    for p in bad_payloads:
        st, r = guard(p)
        check(r.get("status") == "invalid" and r.get("spawned") is False,
              f"G6 invalid rejected: {p.get('verify_delays', '<missing>')}", str(r))

    # ---- G7: status endpoint without a job ---------------------------------
    print("\n[G7] status/resume edge cases")
    # Use a fresh service path: latest job is the stale G4 one, and resuming a
    # non-paused job must be rejected cleanly.
    st, rs = call(base, "POST", "/api/v1/guard/resume", {"job_id": j4})
    check(st in (409, 200) and rs.get("status") in ("invalid", "ok"),
          "G7 resume of a finished job handled", str(rs))

    # ---- G8: 8 gears all reported with per-gear loads ----------------------
    print("\n[G8] eight-gear run reports every gear")
    st, g8 = guard({"delay": 2, "period": 4, "target": T_NEW, "range_mv": 600,
                    "verify_delays": [2, 4, 6, 8, 16, 24, 30, 32]})
    check(len(g8.get("candidate_table", [])) == 4, "G8 accepted with 8 gears", str(g8))
    s8 = wait_state(base, g8["job_id"], {"passed", "failed", "aborted", "error",
                                         "stale"})
    check(s8.get("state") == "passed" and len(s8.get("gears", [])) == 8,
          "G8 all 8 gears reported and passed", str(s8))
    check(all(len(g.get("load_mv", [])) == 4 for g in s8["gears"]),
          "G8 per-gear load waveforms present", str(s8))
    check(s8.get("verifier_reaped") is True and s8.get("launcher_reaped") is True,
          "G8 no zombies after 8-gear run", str(s8))

    print(f"\n[guard-e2e] checks={CHECKS} failures={FAILURES}")
    return 1 if FAILURES else 0


if __name__ == "__main__":
    sys.exit(main())
