#!/bin/sh
# SPDX-License-Identifier: MIT
# M4 soak driver: >= 200 continuous dispatches through a running daemon, sampled in chunks.
# Per chunk: STATUS counters, daemon RSS and fd count, and the kernel-log delta classified by
# grclassify. Pass criteria (all must hold):
#   - every job DONE with its exact payload; lost, short_batches, get_mismatch stay 0;
#   - no drift: daemon RSS and fd count equal after the first chunk; chunk p50 latency within
#     one poll grain of the first chunk;
#   - kernel-log delta: zero new lines that grclassify rates alert or escalate (with --dmesg);
#   - estate stays run (no wedge before teardown).
# SOAK_RSS_CHECK=0 disables the RSS rule (sanitizer builds: ASan's quarantine grows RSS by
# design; LeakSanitizer reports real leaks at exit instead).
#   usage: soak.sh [-s SOCK] [-p DAEMON_PID] [--dmesg] TOTAL CHUNK K
set -eu
SOCK=/run/gr-bridged/control.sock; DPID=; DMESG=0
while [ $# -gt 3 ]; do
    case $1 in -s) SOCK=$2; shift 2 ;; -p) DPID=$2; shift 2 ;; --dmesg) DMESG=1; shift ;; *) break ;; esac
done
TOTAL=$1 CHUNK=$2 K=$3
GRCTL=${GRCTL:-grctl}; GRCLASSIFY=${GRCLASSIFY:-grclassify}
[ "$TOTAL" -ge 200 ] || echo "note: TOTAL=$TOTAL is below the M4 floor of 200"
klog() { dmesg 2>/dev/null || journalctl -k -q --no-pager -o cat 2>/dev/null; }
if [ "$DMESG" = 1 ]; then
    klog > /dev/null 2>&1 && [ -n "$(klog | head -1)" ] || { echo "FAIL: --dmesg but the kernel log is not readable"; exit 1; }
    base=$(klog | wc -l)
fi
val() { echo "$1" | tr ' ' '\n' | sed -n "s/^$2=//p"; }
mem() { [ -n "$DPID" ] && sed -n 's/^VmRSS:[[:space:]]*\([0-9]*\).*/\1/p' "/proc/$DPID/status" || echo -; }
fds() { [ -n "$DPID" ] && ls "/proc/$DPID/fd" | wc -l || echo -; }
done_n=0; chunk=0; rss0=; rss_first=; fd0=; p50_0=; rc=0
s0=$($GRCTL -s "$SOCK" status)
poll=$(val "$s0" poll_ms)
printf '%-6s %-7s %-8s %-8s %-6s %-5s %-6s %-8s %s\n' chunk jobs p50_us p99_us lost short rss_kb fds klog_delta
while [ $done_n -lt "$TOTAL" ]; do
    chunk=$((chunk + 1))
    out=$($GRCTL -s "$SOCK" soak $((CHUNK / K)) "$K")
    jobs=$(( (CHUNK / K) * K ))
    case $out in *"done=$jobs lost_declared=0 undeclared=0"*) ;; *) echo "$out"; echo "FAIL chunk $chunk"; rc=1 ;; esac
    done_n=$((done_n + jobs))
    st=$($GRCTL -s "$SOCK" status)
    kd=-
    if [ "$DMESG" = 1 ]; then
        now=$(klog | wc -l); kd=$((now - base))
        if [ $kd -gt 0 ] && ! klog | tail -n "$kd" | $GRCLASSIFY > /dev/null; then
            klog | tail -n "$kd" | $GRCLASSIFY; echo "FAIL: kernel log alert in chunk $chunk"; rc=1
        fi
        base=$now
    fi
    r=$(mem); f=$(fds); p50=$(val "$st" lat_p50_us)
    printf '%-6s %-7s %-8s %-8s %-6s %-5s %-6s %-8s %s\n' "$chunk" "$done_n" "$p50" "$(val "$st" lat_p99_us)" \
        "$(val "$st" lost)" "$(val "$st" short_batches)" "$r" "$f" "$kd"
    [ "$(val "$st" estate)" = run ] || { echo "FAIL: estate $(val "$st" estate)"; rc=1; }
    [ "$(val "$st" lost)" = "$(val "$s0" lost)" ] || rc=1
    [ "$(val "$st" short_batches)" = "$(val "$s0" short_batches)" ] || rc=1
    [ "$(val "$st" get_mismatch)" = "$(val "$s0" get_mismatch)" ] || rc=1
    # RSS baseline at the half-way chunk: the first ~1 ticket-table cycle (1024 tickets) faults
    # pages in for the first time (measured: +8 kB, flat after ~1500 jobs); growth after the
    # midpoint is drift. fds must never change.
    if [ $chunk = 1 ]; then rss_first=$r; fd0=$f; p50_0=$p50; else
        [ "$f" = "$fd0" ] || { echo "drift: fds $fd0 -> $f"; rc=1; }
        if [ -z "$rss0" ] && [ $((done_n * 2)) -ge "$TOTAL" ]; then rss0=$r
        elif [ "${SOAK_RSS_CHECK:-1}" = 1 ] && [ -n "$rss0" ] && [ "$r" != - ] && [ "$r" -gt "$rss0" ]; then echo "drift: rss $rss0 -> $r kB after midpoint"; rc=1; fi
        d=$((p50 - p50_0)); [ ${d#-} -le $((poll * 1000 + 1000)) ] || { echo "drift: p50 $p50_0 -> $p50 us"; rc=1; }
    fi
    [ $rc = 0 ] || break
done
[ $rc = 0 ] && echo "soak: PASS jobs=$done_n k=$K chunks=$chunk rss_kb first=${rss_first:-} mid=${rss0:-} last=${r:-}" || echo "soak: FAIL"
exit $rc
