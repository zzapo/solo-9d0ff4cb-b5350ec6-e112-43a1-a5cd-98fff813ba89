#!/usr/bin/env bash
# One-command local verification:
#   1. build the C++ library, bench, service and unit tests
#   2. run the C++ unit tests and the direct-library bench (all anchors)
#   3. start the HTTP service on PORT (default 18080)
#   4. run the Python stdlib end-to-end API checks
#   5. stop the service
set -euo pipefail
cd "$(dirname "$0")/.."

PORT="${PORT:-18080}"
BASE="http://127.0.0.1:${PORT}"

echo "==> make all"
make all

echo "==> C++ unit tests"
./tests/test_solver

echo "==> bench (direct C++ library calls)"
./bench/pulse_bench

echo "==> start service on ${BASE}"
PORT="$PORT" ./service/pulse_service >"/tmp/pulse-service-${PORT}.log" 2>&1 &
SVC_PID=$!
trap 'kill "$SVC_PID" 2>/dev/null || true' EXIT

for i in $(seq 1 50); do
  if curl -fsS "${BASE}/healthz" >/dev/null 2>&1; then break; fi
  sleep 0.2
done
curl -fsS "${BASE}/healthz" | grep -q '"status":"ok"'

echo "==> Python end-to-end API tests"
python3 -I tests/test_api.py --base-url "${BASE}"

echo "==> Python table-guard verification API tests"
python3 -I tests/test_guard_api.py --base-url "${BASE}"

echo "==> ALL CHECKS PASSED"
