#!/usr/bin/env bash
# p2p_guarded.sh: staged cross-arch peer-access test run that stops at the first sign of trouble.
#
# The phases run in order. A phase runs only if every earlier phase passed.
#   0 preflight     host idle, GPUs quiet, kernel untainted, OOB power control confirmed
#   1 topology      nvidia-smi topo -m and the -p2p r/w/n matrices (read-only)
#   2 caps          the probe in --caps-only mode under rmctl_tap.so, then the decoded RM answer
#   3 writes        xarch_write_probe: SM remote stores, then the CE push (writes only)
#   4 bandwidth     p2pBandwidthLatencyTest in its default (write) mode       [--with-bandwidth]
#   5 reads         simpleP2P and p2pBandwidthLatencyTest --p2p_read           [--allow-reads=OOB-READY]
#
# After every phase it checks health: the kernel taint must not gain the D bit, and no new
# Xid, AER or "fallen off the bus" lines may appear. On a failure or a timeout it stops and
# prints what to do. It never retries. It never resets a GPU, and it never unbinds or rebinds a GPU.
#
# Peer READS froze another operator's RTX 3090 box (field report, not reproduced here), which
# is why reads come last and need an explicit argument. timeout(1) cannot kill a task in D state:
# if a phase hangs in the driver, the way out is out-of-band power control, so preflight
# demands --oob-ready.
set -u

SMI=${SMI:-nvidia-smi}
PROBE=${PROBE:-./xarch_write_probe}
TAP=${TAP:-./rmctl_tap.so}
DECODE=${DECODE:-./decode_p2p_caps.py}
SIMPLEP2P=${SIMPLEP2P:-simpleP2P}
P2PBW=${P2PBW:-p2pBandwidthLatencyTest}
TAINT_FILE=${TAINT_FILE:-/proc/sys/kernel/tainted}
KLOG=${KLOG:-dmesg}
LOAD_FILE=${LOAD_FILE:-/proc/loadavg}
LOAD_MAX=${LOAD_MAX:-1.0}
ENGINE_MATCH=${ENGINE_MATCH:-strata --serve}
STEP_TIMEOUT=${STEP_TIMEOUT:-120}
SRC=${SRC:-0}
DST=${DST:-1}
OUT=${OUT:-./p2p-results/$(date -u +%Y%m%dT%H%M%SZ)}

oob=0 bw=0 reads=0
for a in "$@"; do
    case "$a" in
    --oob-ready) oob=1 ;;
    --with-bandwidth) bw=1 ;;
    --allow-reads=OOB-READY) reads=1 ;;
    --allow-reads*) echo "refusing: --allow-reads needs the literal value OOB-READY" >&2; exit 2 ;;
    -h|--help) sed -n '2,22p' "$0"; exit 0 ;;
    *) echo "unknown argument: $a" >&2; exit 2 ;;
    esac
done

mkdir -p "$OUT" || exit 2
LOG=$OUT/run.log
log() { printf '%s %s\n' "$(date -u +%H:%M:%SZ)" "$*" | tee -a "$LOG"; }

stop() {
    log "STOP: $*"
    log "Do not retry. Leave the GPUs alone and check: $TAINT_FILE, '$KLOG | tail', ps for D-state tasks."
    log "If a CUDA process is stuck in D state, it cannot be killed; recovery is the host's out-of-band power procedure."
    exit 1
}

klog_lines() { $KLOG 2>/dev/null | wc -l; }
taint_d() { local t; t=$(cat "$TAINT_FILE" 2>/dev/null || echo 0); echo $(( (t >> 7) & 1 )); }

BASE_KLOG=0 BASE_TAINT_D=0
health() {
    local phase=$1 new
    [ "$(taint_d)" = "$BASE_TAINT_D" ] || stop "kernel taint gained the D (die/oops) bit after phase $phase"
    new=$($KLOG 2>/dev/null | tail -n +$((BASE_KLOG + 1)) | grep -E 'NVRM: Xid|AER:.*(Uncorrected|Fatal)|fallen off the bus|RmInitAdapter failed' || true)
    if [ -n "$new" ]; then
        printf '%s\n' "$new" >> "$OUT/klog-new.txt"
        stop "new kernel GPU/PCIe error lines after phase $phase (see klog-new.txt)"
    fi
    log "health ok after phase $phase"
}

run() {  # run <phase> <name> <cmd...>: timeout, output to file, nonzero -> stop
    local phase=$1 name=$2 rc
    shift 2
    log "phase $phase: $name: $*"
    timeout --kill-after=10 "$STEP_TIMEOUT" "$@" > "$OUT/$name.txt" 2>&1
    rc=$?
    if [ $rc -eq 124 ] || [ $rc -eq 137 ]; then stop "$name timed out after ${STEP_TIMEOUT}s (possible hang)"; fi
    return $rc
}

# Phase 0: preflight
log "results in $OUT"
[ $oob -eq 1 ] || { log "refusing: confirm out-of-band power control is in hand (--oob-ready)"; exit 2; }
load=$(cut -d' ' -f1 "$LOAD_FILE")
awk -v l="$load" -v m="$LOAD_MAX" 'BEGIN{exit !(l <= m)}' || { log "refusing: load average $load > $LOAD_MAX (host not idle)"; exit 2; }
if pgrep -f "$ENGINE_MATCH" >/dev/null 2>&1; then log "refusing: engine process ('$ENGINE_MATCH') is running"; exit 2; fi
[ "$(taint_d)" = 0 ] || { log "refusing: kernel already has the D taint bit"; exit 2; }
apps=$(timeout 20 "$SMI" --query-compute-apps=pid --format=csv,noheader 2>&1) || { log "refusing: $SMI did not answer cleanly"; exit 2; }
[ -z "$apps" ] || { log "refusing: GPU compute processes present: $apps"; exit 2; }
BASE_KLOG=$(klog_lines)
BASE_TAINT_D=$(taint_d)
log "phase 0: preflight ok (load $load, no compute apps, taint clean, klog baseline $BASE_KLOG lines)"

# Phase 1: topology (read-only queries)
run 1 topo-m "$SMI" topo -m || stop "topo -m failed"
for m in r w n; do run 1 "topo-p2p-$m" "$SMI" topo -p2p "$m" || stop "topo -p2p $m failed"; done
health 1

# Phase 2: what does RM answer, and what does libcuda report?
run 2 caps env RMCTL_TAP_LOG="$OUT/rmctl-tap.log" LD_PRELOAD="$TAP" "$PROBE" --src "$SRC" --dst "$DST" --caps-only || stop "caps probe failed"
python3 "$DECODE" "$OUT/rmctl-tap.log" > "$OUT/caps-decoded.txt" 2>&1 || true
log "caps: $(grep canAccessPeer "$OUT/caps.txt")"
health 2

# Phase 3: writes only
run 3 writes-sm "$PROBE" --src "$SRC" --dst "$DST"
rc=$?
if [ $rc -eq 3 ]; then
    log "peer gate closed (canAccessPeer = 0): nothing beyond the caps query was attempted"
    health 3
    log "RESULT: GATE_CLOSED"
    exit 0
fi
[ $rc -eq 0 ] || stop "SM remote-store writes failed (rc $rc)"
health 3
run 3 writes-ce "$PROBE" --src "$SRC" --dst "$DST" --ce || stop "CE push writes failed"
health 3
run 3 writes-reverse "$PROBE" --src "$DST" --dst "$SRC" --ce || stop "reverse-direction writes failed"
health 3
log "writes-only: PASS both directions"

# Phase 4: bandwidth in write mode
if [ $bw -eq 1 ]; then
    run 4 p2pbw-write "$P2PBW" || stop "p2pBandwidthLatencyTest (write mode) failed"
    health 4
fi

# Phase 5: reads, last, explicit only
if [ $reads -eq 0 ]; then
    log "RESULT: WRITES_ONLY_PASS (reads not attempted; pass --allow-reads=OOB-READY to try them)"
    exit 0
fi
run 5 simpleP2P "$SIMPLEP2P" || stop "simpleP2P failed (it uses peer reads)"
health 5
run 5 p2pbw-read "$P2PBW" --p2p_read || stop "p2pBandwidthLatencyTest --p2p_read failed"
health 5
log "RESULT: READS_AND_WRITES_PASS"
