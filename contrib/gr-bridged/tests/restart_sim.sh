#!/bin/sh
# SPDX-License-Identifier: MIT
# M6 harness self-test: 10 restart cycles of grd-sim. Exercises the cycle logic, the engine
# lock release/re-take and socket re-creation. Kernel-log and module checks are off (KLOG=0,
# no --module-cycle); the D-state check runs against this container's real /proc.
set -eu
B=${1:-build}
D=$(mktemp -d); trap 'rm -rf "$D"' EXIT
SOCK=$D/c.sock GRCTL=$B/grctl GRCLASSIFY=$B/grclassify KLOG=0 SETTLE=0 \
    sh tools/restart_cycle.sh -n 10 -j 20 -- "$B/grd-sim" --socket="$D/c.sock" --lock="$D/l" --poll-ms=2 \
    --sim-latency-us=2000 2>"$D/err" || { cat "$D/err"; exit 1; }
