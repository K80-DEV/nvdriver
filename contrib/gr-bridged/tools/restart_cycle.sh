#!/bin/sh
# SPDX-License-Identifier: MIT
# M6 restart-without-reboot harness: N daemon restart cycles, each verified, stopping at the
# first failure. It never reboots, resets or rebinds anything; a failure prints what to
# capture and exits (AGENTS.md section 2 / incident rules apply on the rig).
#
# One cycle:
#   start daemon -> socket up, estate run (PD1 + warm-up) -> soak J jobs -> DRAIN -> SIGTERM
#   -> daemon exited -> [--module-cycle: rmmod nvidia_rs; insmod $KO] -> settle
#   -> dstate_check (parks allowed, wedges fatal) -> kernel taint unchanged
#   -> kernel-log delta classified (alert/escalate fatal; teardown RC 1f/MMU expected)
#
#   usage: restart_cycle.sh [-n N] [-j JOBS] [--module-cycle KO] -- DAEMON_CMD...
#   env:   SOCK (default /run/gr-bridged/control.sock), GRCTL, GRCLASSIFY, DSTATE, SETTLE
set -eu
N=10 J=10 KO= SOCK=${SOCK:-/run/gr-bridged/control.sock}
GRCTL=${GRCTL:-grctl}; GRCLASSIFY=${GRCLASSIFY:-grclassify}; DSTATE=${DSTATE:-tools/dstate_check.sh}
SETTLE=${SETTLE:-3}; KLOG=${KLOG:-1}
while [ $# -gt 0 ]; do
    case $1 in
    -n) N=$2; shift 2 ;; -j) J=$2; shift 2 ;; --module-cycle) KO=$2; shift 2 ;; --) shift; break ;;
    *) echo "usage: $0 [-n N] [-j JOBS] [--module-cycle KO] -- DAEMON_CMD..."; exit 2 ;;
    esac
done
[ $# -gt 0 ] || { echo "missing DAEMON_CMD"; exit 2; }
klog() { [ "$KLOG" = 1 ] && { dmesg 2>/dev/null || journalctl -k -q --no-pager -o cat 2>/dev/null; } || true; }
fail() { echo "CYCLE $i FAIL: $*"; echo "capture before anything else: ps -eo stat,pid,comm,wchan; dmesg | tail -200;"
         echo "  sudo sh tools/emergency_reboot.sh --capture (do not reboot unless the user decides to)"; exit 1; }
taint0=$(cat /proc/sys/kernel/tainted); kbase=$(klog | wc -l)
printf '%-5s %-8s %-7s %-6s %-9s %-7s %s\n' cycle start_ms soak drain exit_rc dstate klog
i=0
while [ $i -lt "$N" ]; do
    i=$((i + 1))
    t0=$(date +%s%N)
    "$@" &
    DP=$!
    k=0; until "$GRCTL" -s "$SOCK" status 2>/dev/null | grep -q 'estate=run'; do
        k=$((k + 1)); [ $k -lt 1200 ] || { kill -TERM $DP 2>/dev/null; fail "daemon not in run after 120 s"; }
        kill -0 $DP 2>/dev/null || fail "daemon exited during start"
        sleep 0.1
    done
    up=$(( ($(date +%s%N) - t0) / 1000000 ))
    s=$("$GRCTL" -s "$SOCK" soak "$J" 1 | sed -n 's/^soak .*done=\([0-9]*\) lost_declared=\([0-9]*\) undeclared=\([0-9]*\).*/\1\/\2\/\3/p')
    [ "$s" = "$J/0/0" ] || { kill -TERM $DP; fail "soak $s"; }
    d=$("$GRCTL" -s "$SOCK" drain | sed -n 's/.*estate=\([a-z]*\).*/\1/p')
    kill -TERM $DP
    set +e; wait $DP; rc=$?; set -e
    [ $rc = 0 ] || fail "daemon exit rc=$rc"
    if [ -n "$KO" ]; then
        sudo rmmod nvidia_rs || fail "rmmod refused (module still pinned? needs upstream 6435d651 / #513)"
        sudo insmod "$KO" || fail "insmod $KO"
    fi
    sleep "$SETTLE"
    ds=$(sh "$DSTATE" 10 2>&1) || { echo "$ds"; fail "D-state wedge"; }
    case $ds in *parked*) dsv=parked ;; *) dsv=clean ;; esac
    [ "$(cat /proc/sys/kernel/tainted)" = "$taint0" ] || fail "taint changed $taint0 -> $(cat /proc/sys/kernel/tainted)"
    kd=0
    if [ "$KLOG" = 1 ]; then
        now=$(klog | wc -l); kd=$((now - kbase))
        if [ $kd -gt 0 ] && ! klog | tail -n "$kd" | "$GRCLASSIFY" --teardown > /dev/null; then
            klog | tail -n "$kd" | "$GRCLASSIFY" --teardown; fail "kernel log alert"
        fi
        kbase=$now
    fi
    printf '%-5s %-8s %-7s %-6s %-9s %-7s %s\n' "$i" "$up" "$s" "$d" "$rc" "$dsv" "+$kd"
done
echo "restart_cycle: PASS $N/$N cycles without reboot${KO:+ (module cycled each time)}"
