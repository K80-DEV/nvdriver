#!/bin/sh
# SPDX-License-Identifier: MIT
# dstate_check.sh against fake /proc trees.
set -eu
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mk() { # pid comm state wchan [stack]
    mkdir -p "$T/$1"; echo "$2" > "$T/$1/comm"; echo "$1 ($2) $3 1 1" > "$T/$1/stat"; echo "$4" > "$T/$1/wchan"
    [ -n "${5:-}" ] && echo "$5" > "$T/$1/stack"; return 0
}
run() { PROC=$T SLEEP=true sh tools/dstate_check.sh 0; }
mk 10 bash S do_wait
mk 11 nvidia_rs_rt0 D nv_rs_runtime_park_wait
run | grep -q 'parked pid=11'; run | grep -q 'no wedge'
mk 12 nvidia_rs_rt1 D 0 '[<0>] nv_rs_runtime_park_wait+0x6c/0x200 [nvidia_rs]'
run | grep -q 'parked pid=12'
mk 13 'my proc' S do_wait          # comm with a space
run > /dev/null
mk 14 nvidia-smi D nv_open_wait      # the 2026-11-19 shape: user process stuck in the driver
if run > "$T/out"; then echo "FAIL: wedge not detected"; cat "$T/out"; exit 1; fi
grep -q 'wedged pid=14' "$T/out"
mk 15 nvidia_rs_rt2 D mutex_lock     # a runtime kthread NOT in its park is a suspect too
run > "$T/out" || true
grep -q 'wedged pid=15' "$T/out"
rm -rf "$T/14" "$T/15"
run | grep -q 'no wedge'
echo "test_dstate: PASS"
