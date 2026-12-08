#!/bin/sh
# SPDX-License-Identifier: MIT
# M3 acceptance driver: detection-latency histogram at several poll grains, plus daemon CPU
# while busy and while idle. Default target: grd-sim (offline). On the rig, point GRD at the
# spine launcher instead and set SIMARGS="" (one grain per daemon start; the spine takes
# GR_OPTS=--poll-ms=N); hardware numbers are only valid from that run.
#   usage: poll_bench.sh BUILD_DIR [JOBS] [IDLE_S]
set -eu
B=${1:-build}
JOBS=${2:-100}
IDLE=${3:-5}
SIMARGS=${SIMARGS:---sim-latency-us=37000 --sim-jitter-us=20000}
HZ=$(getconf CLK_TCK)
cpu_ticks() { awk '{print $14 + $15}' "/proc/$1/stat"; }
D=$(mktemp -d)
trap 'kill $PID 2>/dev/null || true; rm -rf "$D"' EXIT
printf '%-8s %-6s %-10s %-10s %-10s %-12s %-12s %s\n' poll_ms jobs p50_ms p99_ms max_ms busy_cpu_pct idle_cpu_pct hist
for P in 100 50 25; do
    S=$D/c$P.sock
    # shellcheck disable=SC2086
    "$B/grd-sim" --socket="$S" --lock="$D/l$P" --max-k=1 --poll-ms="$P" --warmup=0 $SIMARGS 2>"$D/g$P.log" &
    PID=$!
    while [ ! -S "$S" ]; do sleep 0.02; done
    t0=$(date +%s%N); c0=$(cpu_ticks $PID)
    out=$("$B/grctl" -s "$S" soak "$JOBS" 1)
    t1=$(date +%s%N); c1=$(cpu_ticks $PID)
    sleep "$IDLE"
    c2=$(cpu_ticks $PID)
    st=$("$B/grctl" -s "$S" status)
    kill -TERM $PID; wait $PID || true
    v() { echo "$st" | tr ' ' '\n' | sed -n "s/^$1=//p"; }
    busy=$(awk -v c=$((c1 - c0)) -v hz="$HZ" -v ns=$((t1 - t0)) 'BEGIN{printf "%.2f", 100*c/hz/(ns/1e9)}')
    idle=$(awk -v c=$((c2 - c1)) -v hz="$HZ" -v s="$IDLE" 'BEGIN{printf "%.2f", 100*c/hz/s}')
    hist=$(echo "$out" | sed -n 's/^hist_ms //p')
    printf '%-8s %-6s %-10s %-10s %-10s %-12s %-12s %s\n' "$P" "$JOBS" \
        "$(awk -v x="$(v lat_p50_us)" 'BEGIN{printf "%.1f", x/1000}')" \
        "$(awk -v x="$(v lat_p99_us)" 'BEGIN{printf "%.1f", x/1000}')" \
        "$(awk -v x="$(v lat_max_us)" 'BEGIN{printf "%.1f", x/1000}')" "$busy" "$idle" "$hist"
    awk -v i="$idle" 'BEGIN{exit !(i < 5.0)}' || { echo "FAIL: idle CPU ${idle}% >= 5%"; exit 1; }
done
