#!/usr/bin/env bash
# Offline tests for contrib/xarch-peer-research. No GPU, no CUDA, no driver.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/.." && pwd)
T=$(mktemp -d)
trap 'pkill -f "fake-engine-$$" 2>/dev/null; rm -rf "$T"' EXIT
n=0
fail() { echo "FAIL: $*"; exit 1; }
ok() { n=$((n + 1)); echo "ok $n - $*"; }

# --- rmctl_tap.so + decoder ---------------------------------------------------------------
cc -O2 -Wall -Wextra -Werror -shared -fPIC -o "$T/rmctl_tap.so" "$ROOT/rmctl_tap.c" -ldl || fail "build tap"
cc -O2 -Wall -Wextra -Werror -o "$T/fake_rmctl" "$HERE/fake_rmctl.c" || fail "build fake"
RMCTL_TAP_LOG="$T/tap.log" LD_PRELOAD="$T/rmctl_tap.so" "$T/fake_rmctl" > "$T/fake.out" || fail "fake run"
grep -q 'expected -1' "$T/fake.out" || fail "fake output"
[ "$(grep -c '^RMCTL' "$T/tap.log")" = 2 ] || fail "tap should log exactly the two P2P-caps controls: $(cat "$T/tap.log")"
grep -q 'cmd=0x12b .*size=8348 ret=-1 errno=25' "$T/tap.log" || fail "V2 record"
grep -q 'cmd=0x13a .*size=1352' "$T/tap.log" || fail "matrix record"
ok "tap logs 0x12b/0x13a only, passes ENOTTY through, ignores other cmds and ioctl types"
RMCTL_TAP_CMDS=all RMCTL_TAP_LOG="$T/tap-all.log" LD_PRELOAD="$T/rmctl_tap.so" "$T/fake_rmctl" > /dev/null
[ "$(grep -c '^RMCTL' "$T/tap-all.log")" = 3 ] || fail "RMCTL_TAP_CMDS=all should log 3"
ok "RMCTL_TAP_CMDS=all logs every RM control (and still not other ioctl types)"
python3 "$ROOT/decode_p2p_caps.py" "$T/tap.log" > "$T/dec.txt" || fail "decode"
grep -q 'p2pCaps (+0x84): 0x47 (READ|WRITE|PCI|BAR1)' "$T/dec.txt" || fail "decode caps: $(cat "$T/dec.txt")"
grep -q 'status\[NVLINK\] (+0x92) = 5 NOT_SUPPORTED' "$T/dec.txt" || fail "decode status"
grep -q 'gpu 0x400 -> 0x8300: caps 0x00 (none)' "$T/dec.txt" || fail "decode matrix pair"
grep -q 'gpu 0x400 -> 0x400: caps 0x67' "$T/dec.txt" || fail "decode matrix self"
grep -q 'p2pCapsStatus raw (+840, 64 B, layout unconfirmed): 00 03' "$T/dec.txt" || fail "matrix status raw"
ok "decoder: V2 caps/status, matrix per-pair caps, raw status dump"
echo 'RMCTL pid=1 fd=3 hClient=0x1 hObject=0x1 cmd=0x12b flags=0x0 size=9000 ret=0 errno=0 status=0x0' > "$T/odd.log"
python3 "$ROOT/decode_p2p_caps.py" "$T/odd.log" | grep -q 'WARNING: size 9000 != 580 layout 8348' || fail "size warning"
ok "decoder warns when paramsSize differs from the 580 layout"

# --- p2p_guarded.sh with stubs ------------------------------------------------------------
B=$T/bin; mkdir -p "$B"
cat > "$B/nvidia-smi" <<'S'
#!/bin/sh
echo "nvidia-smi $*" >> "$CALLS"
case "$*" in *query-compute-apps*) [ -n "${STUB_APPS:-}" ] && echo "$STUB_APPS"; exit 0 ;; esac
echo "stub topo $*"
S
cat > "$B/probe" <<'S'
#!/bin/sh
echo "probe $*" >> "$CALLS"
case "$*" in *--caps-only*) echo "canAccessPeer 0->1 = ${STUB_CAP:-1}, 1->0 = ${STUB_CAP:-1}"; exit 0 ;; esac
case "${STUB_PROBE:-pass}" in
gate) echo "GATE_CLOSED"; exit 3 ;;
hang) sleep 30 ;;
xid) echo "NVRM: Xid (PCI:0000:83:00): 79, GPU has fallen off the bus." >> "$KLOGFILE"; echo PASS; exit 0 ;;
bad) echo "FAIL"; exit 1 ;;
esac
echo "PASS (writes only)"
S
cat > "$B/simpleP2P" <<'S'
#!/bin/sh
echo "simpleP2P $*" >> "$CALLS"; echo "Test passed"
S
cat > "$B/p2pbw" <<'S'
#!/bin/sh
echo "p2pbw $*" >> "$CALLS"; echo "bw ok"
S
cat > "$B/klog" <<'S'
#!/bin/sh
cat "$KLOGFILE"
S
chmod +x "$B"/*
G() {  # G <case> [args...]: run harness in a clean case dir; sets rc, CALLS, OUTD
    local c=$1; shift
    OUTD=$T/$c; mkdir -p "$OUTD"
    export CALLS=$OUTD/calls KLOGFILE=$OUTD/klog
    : > "$CALLS"; printf 'boot line\n' > "$KLOGFILE"
    printf '%s\n' "${TAINT:-0}" > "$OUTD/taint"
    printf '%s 0.1 0.1 1/100 1\n' "${LOAD:-0.05}" > "$OUTD/loadavg"
    (cd "$ROOT" && SMI="$B/nvidia-smi" PROBE="$B/probe" TAP="$T/rmctl_tap.so" SIMPLEP2P="$B/simpleP2P" \
        P2PBW="$B/p2pbw" KLOG="$B/klog" TAINT_FILE="$OUTD/taint" LOAD_FILE="$OUTD/loadavg" \
        ENGINE_MATCH="fake-engine-$$" STEP_TIMEOUT="${STEP_TIMEOUT:-5}" OUT="$OUTD/res" \
        bash ./p2p_guarded.sh "$@") > "$OUTD/stdout" 2>&1
    rc=$?
}
called() { grep -q -e "$1" "$CALLS"; }

G noob; [ $rc = 2 ] && grep -q 'oob-ready' "$OUTD/stdout" && [ ! -s "$CALLS" ] || fail "no --oob-ready must refuse before touching anything"
ok "refuses without --oob-ready; no command run"
LOAD=3.5 G busy --oob-ready; [ $rc = 2 ] && grep -q 'not idle' "$OUTD/stdout" && [ ! -s "$CALLS" ] || fail "busy host"
ok "refuses when the host is not idle"
TAINT=128 G tainted --oob-ready; [ $rc = 2 ] && grep -q 'D taint' "$OUTD/stdout" || fail "tainted"
ok "refuses when the kernel already has the D taint bit"
bash -c "exec -a fake-engine-$$ sleep 30" & sleep 0.2
G engine --oob-ready; [ $rc = 2 ] && grep -q 'engine process' "$OUTD/stdout" || fail "engine alive: $(cat "$OUTD/stdout")"
pkill -f "fake-engine-$$"
ok "refuses while the engine process runs"
STUB_APPS=4242 G apps --oob-ready; [ $rc = 2 ] && grep -q 'compute processes present: 4242' "$OUTD/stdout" || fail "apps"
ok "refuses while GPU compute processes exist"
G badreads --oob-ready --allow-reads=yes; [ $rc = 2 ] && [ ! -s "$CALLS" ] || fail "reads flag value"
ok "--allow-reads needs the literal OOB-READY"
STUB_CAP=0 STUB_PROBE=gate G gate --oob-ready
[ $rc = 0 ] && grep -q 'RESULT: GATE_CLOSED' "$OUTD/stdout" && ! called '--ce' && ! called simpleP2P || fail "gate closed: $(cat "$OUTD/stdout")"
called 'topo -p2p r' && called 'topo -p2p w' && called 'topo -p2p n' && [ -f "$OUTD/res/caps-decoded.txt" ] || fail "topo/caps artifacts"
ok "gate closed today: topology + caps recorded, no peer traffic attempted"
G writes --oob-ready
[ $rc = 0 ] && grep -q 'RESULT: WRITES_ONLY_PASS' "$OUTD/stdout" && ! called simpleP2P && ! called p2pbw || fail "writes only"
[ "$(grep -c '^probe' "$CALLS")" = 4 ] && called 'probe --src 1 --dst 0 --ce' || fail "writes phases"
ok "default run: writes only (SM, CE push, reverse), never simpleP2P or reads"
G full --oob-ready --with-bandwidth --allow-reads=OOB-READY
[ $rc = 0 ] && grep -q 'READS_AND_WRITES_PASS' "$OUTD/stdout" || fail "full run"
order=$(grep -oE '^(probe|p2pbw|simpleP2P)' "$CALLS" | uniq | tr '\n' ' ')
[ "$order" = "probe p2pbw simpleP2P p2pbw " ] || fail "phase order: $order"
grep -q 'p2pbw --p2p_read' "$CALLS" && [ "$(sed -n '/^p2pbw/{p;q}' "$CALLS")" = "p2pbw " ] || fail "bw write mode first"
ok "explicit full run: writes, then write-mode bandwidth, then reads last"
STUB_PROBE=xid G xid --oob-ready --allow-reads=OOB-READY
[ $rc = 1 ] && grep -q 'STOP: new kernel GPU/PCIe error lines after phase 3' "$OUTD/stdout" && ! called simpleP2P && ! called '--ce' || fail "xid stop: $(cat "$OUTD/stdout")"
grep -q 'fallen off the bus' "$OUTD/res/klog-new.txt" || fail "klog-new"
ok "a new Xid after the first write phase stops everything, reads never run"
STUB_PROBE=bad G bad --oob-ready; [ $rc = 1 ] && grep -q 'SM remote-store writes failed' "$OUTD/stdout" || fail "mismatch"
ok "write data mismatch stops the run"
STEP_TIMEOUT=1 STUB_PROBE=hang G hang --oob-ready
[ $rc = 1 ] && grep -q 'timed out after 1s' "$OUTD/stdout" && grep -q 'Do not retry' "$OUTD/stdout" || fail "hang: $(cat "$OUTD/stdout")"
ok "a hung phase stops with the no-retry message"
echo "xarch-peer-research tests: PASS ($n cases)"
