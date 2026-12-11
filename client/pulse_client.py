#!/usr/bin/env python3
"""Thin Python client for the pulse table-compilation service.

Can be used as a library (PulseClient) or as a CLI:

    python3 -I client/pulse_client.py compile --delay 1 --period 8 \
        --target 700,0,1100,0,300,0,-100,0 --range 1000
    python3 -I client/pulse_client.py query --delay 2
    python3 -I client/pulse_client.py active
    python3 -I client/pulse_client.py health

The service itself is implemented in C++ (service/server.cpp) and links the
C++ solving library; this client only speaks the JSON HTTP API.
"""
import argparse
import json
import sys
import urllib.parse
import urllib.request


class PulseClient:
    def __init__(self, base_url="http://127.0.0.1:8080", timeout=60):
        self.base = base_url.rstrip("/")
        self.timeout = timeout

    def _call(self, method, path, payload=None):
        data = json.dumps(payload).encode() if payload is not None else None
        headers = {"Content-Type": "application/json"} if data is not None else {}
        req = urllib.request.Request(self.base + path, data=data, headers=headers,
                                     method=method)
        with urllib.request.urlopen(req, timeout=self.timeout) as r:
            return json.loads(r.read().decode())

    def health(self):
        return self._call("GET", "/healthz")

    def active(self):
        return self._call("GET", "/api/v1/active")

    def compile(self, delay, target, range_mv, period=None):
        payload = {"delay": delay, "target": list(target), "range_mv": range_mv}
        if period is not None:
            payload["period"] = period
        else:
            payload["period"] = len(target)
        return self._call("POST", "/api/v1/compile", payload)

    def query(self, delay):
        return self._call("POST", "/api/v1/query", {"delay": delay})

    def install(self, delay, table, target):
        return self._call("POST", "/api/v1/install",
                          {"delay": delay, "table": list(table),
                           "target": list(target)})

    # ---- table-guard verification API ----
    def guard_verify(self, delay, target, range_mv, verify_delays,
                     period=None, pause_before_last=False, abort_at_gear=0):
        payload = {
            "delay": delay,
            "target": list(target),
            "range_mv": range_mv,
            "period": period if period is not None else len(target),
            "verify_delays": list(verify_delays),
            "pause_before_last": bool(pause_before_last),
            "abort_at_gear": int(abort_at_gear),
        }
        return self._call("POST", "/api/v1/guard/verify", payload)

    def guard_status(self, job_id=""):
        path = "/api/v1/guard/status"
        if job_id:
            path += "?job_id=" + urllib.parse.quote(job_id)
        return self._call("GET", path)

    def guard_resume(self, job_id=""):
        return self._call("POST", "/api/v1/guard/resume", {"job_id": job_id})


def _parse_ints(s):
    return [int(x) for x in s.split(",") if x.strip() != ""]


def main(argv=None):
    ap = argparse.ArgumentParser(description="Pulse table compiler client")
    ap.add_argument("--base-url", default="http://127.0.0.1:8080")
    sub = ap.add_subparsers(dest="cmd", required=True)

    sub.add_parser("health")
    sub.add_parser("active")

    pc = sub.add_parser("compile")
    pc.add_argument("--delay", type=int, required=True)
    pc.add_argument("--period", type=int, default=None)
    pc.add_argument("--target", required=True, help="comma-separated integer mV")
    pc.add_argument("--range", type=int, required=True, help="symmetric +/- mV")

    q = sub.add_parser("query")
    q.add_argument("--delay", type=int, required=True)

    ins = sub.add_parser("install")
    ins.add_argument("--delay", type=int, required=True)
    ins.add_argument("--table", required=True)
    ins.add_argument("--target", required=True)

    gv = sub.add_parser("guard-verify",
                        help="start a detached table-guard verification")
    gv.add_argument("--delay", type=int, required=True)
    gv.add_argument("--period", type=int, default=None)
    gv.add_argument("--target", required=True, help="comma-separated integer mV")
    gv.add_argument("--range", type=int, required=True, help="symmetric +/- mV")
    gv.add_argument("--verify-delays", required=True,
                    help="1..8 comma-separated branch delays to verify")
    gv.add_argument("--pause-before-last", action="store_true")
    gv.add_argument("--abort-at-gear", type=int, default=0,
                    help="1-based gear that raises a real SIGABRT (0 = never)")

    gs = sub.add_parser("guard-status", help="query a guard verification job")
    gs.add_argument("--job-id", default="")

    gr = sub.add_parser("guard-resume", help="release a paused guard job")
    gr.add_argument("--job-id", default="")

    args = ap.parse_args(argv)
    cli = PulseClient(args.base_url)
    if args.cmd == "health":
        out = cli.health()
    elif args.cmd == "active":
        out = cli.active()
    elif args.cmd == "compile":
        out = cli.compile(args.delay, _parse_ints(args.target), args.range,
                          args.period)
    elif args.cmd == "query":
        out = cli.query(args.delay)
    elif args.cmd == "install":
        out = cli.install(args.delay, _parse_ints(args.table),
                          _parse_ints(args.target))
    elif args.cmd == "guard-verify":
        out = cli.guard_verify(
            args.delay, _parse_ints(args.target), args.range,
            _parse_ints(args.verify_delays), period=args.period,
            pause_before_last=args.pause_before_last,
            abort_at_gear=args.abort_at_gear)
    elif args.cmd == "guard-status":
        out = cli.guard_status(args.job_id)
    elif args.cmd == "guard-resume":
        out = cli.guard_resume(args.job_id)
    print(json.dumps(out, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
