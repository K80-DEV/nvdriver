#!/bin/sh
# SPDX-License-Identifier: MIT
# M2 acceptance driver: 3 x 50 batched cycles for each K, byte-exact completions (grctl soak
# checks every payload), then STATUS must show no short group and no GET-delta mismatch.
# Works against grd-sim or the parked spine. The daemon's --max-k must be >= the largest K.
# On hardware K=4 is experimental (only K=2 is silicon-certified): run it only with
# operator approval, and log the result in HANDOFF before and after.
#   usage: accept_batch.sh [-s SOCK] [K ...]      (default K list: 1 2)
set -eu
SOCK=/run/gr-bridged/control.sock
[ "${1:-}" = "-s" ] && { SOCK=$2; shift 2; }
KS=${*:-1 2}
GRCTL=${GRCTL:-grctl}
before=$($GRCTL -s "$SOCK" status)
for k in $KS; do
    for rep in 1 2 3; do
        out=$($GRCTL -s "$SOCK" soak 50 "$k")
        echo "K=$k rep=$rep $out"
        case $out in *"done=$((50 * k)) lost_declared=0 undeclared=0"*) ;; *) echo "FAIL K=$k rep=$rep"; exit 1 ;; esac
    done
done
after=$($GRCTL -s "$SOCK" status)
echo "$after"
val() { echo "$1" | tr ' ' '\n' | sed -n "s/^$2=//p"; }
for f in short_batches get_mismatch lost; do
    if [ "$(val "$before" $f)" != "$(val "$after" $f)" ]; then
        echo "FAIL: $f moved: $(val "$before" $f) -> $(val "$after" $f)"; exit 1
    fi
done
echo "accept_batch: PASS ($KS)"
