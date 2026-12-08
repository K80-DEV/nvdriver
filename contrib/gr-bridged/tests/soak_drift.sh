#!/bin/sh
# SPDX-License-Identifier: MIT
# M4 offline: tools/soak.sh against grd-sim, 4000 dispatches in 10 chunks at K=2, RSS/fd drift
# tracked. The kernel-log check is a hardware-only criterion (--dmesg) and is not exercised here.
# Also checks grclassify on the census line shapes.
set -eu
B=${1:-build}
D=$(mktemp -d)
trap 'kill $PID 2>/dev/null || true; rm -rf "$D"' EXIT
printf 'NVRM: RC triggered 1 8 1f 120010000\nok line\n' | "$B/grclassify" --teardown > "$D/c1"
grep -q 'none=2 alert=0 escalate=0 expected=1' "$D/c1"
if printf 'GR BURST fail=1\n' | "$B/grclassify" > /dev/null; then echo "FAIL: escalate not flagged"; exit 1; fi
"$B/grd-sim" --socket="$D/s" --lock="$D/l" --poll-ms=2 --sim-latency-us=3000 --sim-jitter-us=3000 2>"$D/g.log" &
PID=$!
while [ ! -S "$D/s" ]; do sleep 0.02; done
GRCTL="$B/grctl" GRCLASSIFY="$B/grclassify" sh tools/soak.sh -s "$D/s" -p $PID 4000 400 2
kill -TERM $PID; wait $PID
