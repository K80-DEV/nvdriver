#!/bin/sh
# SPDX-License-Identifier: MIT
# M1 scripted acceptance against the real binaries: grd-sim + grctl.
#   200-cycle submit/reap soak, unknown verb survival, second-owner refusal, SIGTERM drain.
set -eu
B=${1:-build}
D=$(mktemp -d)
trap 'kill $PID 2>/dev/null || true; rm -rf "$D"' EXIT
SOCK=$D/control.sock
LOCK=$D/engine.lock
"$B/grd-sim" --socket="$SOCK" --lock="$LOCK" --max-k=4 --poll-ms=1 --sim-latency-us=500 2>"$D/grd.log" &
PID=$!
i=0
while [ ! -S "$SOCK" ]; do i=$((i + 1)); [ $i -lt 200 ] || { cat "$D/grd.log"; exit 1; }; sleep 0.05; done
"$B/grctl" -s "$SOCK" raw 0x99 | grep -q 'rc=unknown-verb'
"$B/grctl" -s "$SOCK" soak 200 1 | tee "$D/soak.out"
grep -q 'done=200 lost_declared=0 undeclared=0' "$D/soak.out"
"$B/grctl" -s "$SOCK" soak 50 4 | tee "$D/soak4.out" # M2: K=4 batches through the socket
grep -q 'k=4 done=200 lost_declared=0 undeclared=0' "$D/soak4.out"
GRCTL="$B/grctl" sh tools/accept_batch.sh -s "$SOCK" 1 2 4 | tail -1
"$B/grctl" -s "$SOCK" raw 0x1234 | grep -q 'rc=unknown-verb'
"$B/grctl" -s "$SOCK" status > "$D/status.out"
grep -q 'estate=run' "$D/status.out"
grep -q 'unknown_verbs=2' "$D/status.out"
grep -q 'completed=1453' "$D/status.out" # 200 + 50x4 + 3x50x(1+2+4) + 3 warm-up
grep -q 'max_k=4' "$D/status.out"
if "$B/grd-sim" --socket="$D/other.sock" --lock="$LOCK" 2>"$D/second.log"; then
    echo "FAIL: second engine owner was allowed"; exit 1
fi
grep -q 'refusing a second owner' "$D/second.log"
# M5: budget planner verdicts on this host
"$B/grbudget" --workers=2 --max-k=2 | grep -q 'verdict=ok'
"$B/grbudget" --workers=4 --max-k=2 | grep -q 'verdict=ok'
if "$B/grbudget" --workers=8 --max-k=4 > /dev/null; then echo "FAIL: W=8 K=4 should not fit 60 QMD slots"; exit 1; fi
kill -TERM $PID
wait $PID
grep -q 'exit estate=drained' "$D/grd.log"
grep -q 'bad_window=0 bad_qmd=0 alias=0' "$D/grd.log"
cat "$D/status.out"
echo "soak_cli: PASS"
