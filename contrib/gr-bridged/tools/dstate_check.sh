#!/bin/sh
# SPDX-License-Identifier: MIT
# Park-aware D-state detector (M6). Replaces "any D-state *nvidia* task = wedged".
#
# A task in D is classified:
#   parked  - comm nvidia_rs_rtN and its wchan or kernel stack is nv_rs_runtime_park_wait:
#             the runtime kthread's designed sleep (pre-#614 drivers park in D; from #614 on
#             the same park shows as I and never reaches this script);
#   transient - any other D task that leaves D, or changes wchan, within GRACE seconds;
#   wedged  - any other D task still in D with the same wchan after GRACE seconds.
# Exit: 0 no wedge (parks and transients are reported, not fatal); 1 wedged; 2 usage.
# Read-only: never signals, resets, or reboots anything.
#   usage: dstate_check.sh [GRACE_S]        (PROC=/proc overridable for tests)
set -eu
GRACE=${1:-30}
PROC=${PROC:-/proc}
SLEEP=${SLEEP:-sleep}
dtasks() {
    for d in "$PROC"/[0-9]*; do
        [ -r "$d/stat" ] || continue
        # field 3 of stat is the state; comm may contain spaces, so strip through ") "
        st=$(sed 's/^.*) //' "$d/stat" | cut -d' ' -f1)
        [ "$st" = D ] && echo "${d##*/}"
    done
    return 0
}
is_park() {
    comm=$(cat "$PROC/$1/comm" 2>/dev/null || true)
    case $comm in nvidia_rs_rt[0-9]*) ;; *) return 1 ;; esac
    grep -q 'nv_rs_runtime_park_wait' "$PROC/$1/wchan" 2>/dev/null && return 0
    grep -q 'nv_rs_runtime_park_wait' "$PROC/$1/stack" 2>/dev/null && return 0
    return 1
}
suspects=
for p in $(dtasks); do
    if is_park "$p"; then
        echo "parked pid=$p comm=$(cat "$PROC/$p/comm") (designed runtime park, not a wedge)"
    else
        suspects="$suspects $p:$(cat "$PROC/$p/wchan" 2>/dev/null || echo ?)"
    fi
done
[ -z "$suspects" ] && { echo "dstate: no wedge"; exit 0; }
$SLEEP "$GRACE"
wedged=0
for s in $suspects; do
    p=${s%%:*} w0=${s#*:}
    [ -r "$PROC/$p/stat" ] || { echo "transient pid=$p (exited)"; continue; }
    st=$(sed 's/^.*) //' "$PROC/$p/stat" | cut -d' ' -f1)
    w1=$(cat "$PROC/$p/wchan" 2>/dev/null || echo ?)
    if [ "$st" = D ] && [ "$w1" = "$w0" ]; then
        echo "wedged pid=$p comm=$(cat "$PROC/$p/comm" 2>/dev/null) wchan=$w1 (D for >= ${GRACE}s)"
        wedged=1
    else
        echo "transient pid=$p state=$st wchan=$w0->$w1"
    fi
done
[ $wedged = 0 ] && echo "dstate: no wedge" || echo "dstate: WEDGED (stop GPU work; see AGENTS.md section 2)"
exit $wedged
