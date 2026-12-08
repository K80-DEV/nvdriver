#!/bin/bash
# SPDX-License-Identifier: MIT
# Offline rehearsal of dualcard-switch v0.2: PATH stubs for every system command, a fake sysfs
# whose driver_override/drivers_probe/unbind behave like the kernel's, a fake taint file.
# Nothing on the host is touched. Cases: dry-run tables, refusal while the engine is alive,
# patched-open happy path (exact command order), health-gate failure stops the sequence,
# restore happy path, and no secret-shaped strings in the switch log.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
SW=$HERE/../dualcard-switch
fail() { echo "FAIL: $*"; exit 1; }

setup() {
    T=$(mktemp -d)
    mkdir -p "$T/bin" "$T/sys/bus/pci/drivers/nvidia" "$T/sys/bus/pci/drivers/vfio-pci" "$T/state" "$T/tree/kernel-open"
    for d in 0000:04:00.0 0000:83:00.0; do mkdir -p "$T/sys/bus/pci/devices/$d"; done
    ln -s "$T/sys/bus/pci/drivers/nvidia" "$T/sys/bus/pci/devices/0000:04:00.0/driver"
    ln -s "$T/sys/bus/pci/drivers/vfio-pci" "$T/sys/bus/pci/devices/0000:83:00.0/driver"
    echo 4096 > "$T/taint"; : > "$T/calls"; : > "$T/dmesg"
    echo 595.104.02 > "$T/state/loaded"; echo active > "$T/state/strata"; echo 1 > "$T/state/engine"
    echo "nvidia.ko" > "$T/tree/kernel-open/nvidia.ko"
    # --- stubs: each records its argv; state lives in $T/state ---
    stub() { printf '#!/bin/bash\nT=%q\necho "%s $*" >> "$T/calls"\n%s\n' "$T" "$1" "$2" > "$T/bin/$1"; chmod +x "$T/bin/$1"; }
    stub systemctl 'case "$1 ${2:-}" in
        "stop strata-throne.service") echo inactive > $T/state/strata; echo 0 > $T/state/engine ;;
        "enable --now") echo active > $T/state/strata; echo 1 > $T/state/engine ;;
        "is-active "*) cat $T/state/strata ;; esac; exit 0'
    stub pgrep '[ "$(cat $T/state/engine)" = 1 ] && { echo 4641; exit 0; }; exit 1'
    stub lsmod '[ -s $T/state/loaded ] && printf "nvidia_drm 1 0\nnvidia_modeset 1 0\nnvidia 1 0\n"; printf "vfio_pci 1 0\n"'
    stub rmmod '[ "$1" = nvidia ] && : > $T/state/loaded; exit 0'
    stub modinfo 'echo "${MODINFO_VERSION:-615.71.09}"'
    stub lspci 'echo "lspci $*"'
    stub dmesg 'cat $T/dmesg'
    stub nproc 'echo 4'
    stub sleep 'exit 0'
    stub timeout 'shift; exec "$@"'
    stub id 'echo 0'
    stub nvidia-smi 'v=$(cat $T/state/loaded); [ -n "$v" ] || exit 9
        for d in 0000:04:00.0 0000:83:00.0; do
          [ "$(basename "$(readlink $T/sys/bus/pci/devices/$d/driver 2>/dev/null)")" = nvidia ] && echo "${d#0000:}, $v"
        done; [ -n "${SMI_DROP_LAB:-}" ] && exit 0; exit 0'
    printf '#!/bin/bash\necho "p2p-load $*" >> %q/calls\necho 615.71.09 > %q/state/loaded\n' "$T" "$T" > "$T/tree/p2p-load.sh"
    printf '#!/bin/bash\necho "p2p-rollback $*" >> %q/calls\necho 595.104.02 > %q/state/loaded\n' "$T" "$T" > "$T/tree/p2p-rollback.sh"
    chmod +x "$T/tree/"*.sh
    # sysfs hook: emulate unbind / driver_override / drivers_probe
    cat > "$T/bin/sysfs-hook" <<HOOK
#!/bin/bash
echo "sysfs \$1=\$2" | sed "s|$T/sys|/sys|" >> "$T/calls"
case "\$1" in
  */driver/unbind) rm -f "$T/sys/bus/pci/devices/\$2/driver" ;;
  */driver_override) echo "\$2" > "\$1" ;;
  */drivers_probe) drv=\$(cat "$T/sys/bus/pci/devices/\$2/driver_override")
     if [ "\$drv" = nvidia ] && [ -n "\${SMI_DROP_LAB:-}" ] && [ "\$2" = 0000:83:00.0 ]; then exit 0; fi
     ln -sfn "$T/sys/bus/pci/drivers/\$drv" "$T/sys/bus/pci/devices/\$2/driver" ;;
esac
HOOK
    chmod +x "$T/bin/sysfs-hook"
    cat > "$T/conf" <<CONF
BDIR=$T/var
LOG=$T/var/SWITCH-LOG.md
P2P_TREE=$T/tree
P2P_LOAD=$T/tree/p2p-load.sh
P2P_ROLLBACK=$T/tree/p2p-rollback.sh
CONF
    export PATH="$T/bin:$PATH" DCS_CONF=$T/conf SYSFS=$T/sys TAINT_FILE=$T/taint DCS_SYSFS_HOOK=$T/bin/sysfs-hook
}
calls() { grep -vE '^(pgrep|lsmod|lspci|nproc|sleep|timeout|id|modinfo|dmesg|systemctl is-active)' "$T/calls" | sed "s|$T|T|g"; }

# 1. dry-run tables change nothing
setup
"$SW" plan patched-open --with-strata-stop > "$T/plan1"
grep -q '| 10 | health gate (615.71.09, both cards)' "$T/plan1" || { cat "$T/plan1"; fail "plan table"; }
"$SW" --dry-run restore > "$T/plan2"
grep -q '|  8 | health gate (595.104.02, prod card)' "$T/plan2" || { cat "$T/plan2"; fail "restore table"; }
[ -z "$(calls)" ] || { calls; fail "dry run executed something"; }
[ ! -e "$T/var/SWITCH-LOG.md" ] || fail "dry run wrote the log"

# 2. engine alive without --with-strata-stop: refuse before touching anything
if "$SW" patched-open > "$T/out" 2>&1; then fail "no refusal"; fi
grep -q 'REFUSE: strata engine alive' "$T/out" || fail "refusal message"
[ -z "$(calls | grep -v '^nvidia-smi --query-gpu=pci.bus_id,name')" ] || { calls; fail "mutated before refusing"; }

# 3. patched-open happy path, exact order
: > "$T/calls"
"$SW" patched-open --with-strata-stop > "$T/out" 2>&1 || { cat "$T/out"; fail "patched-open"; }
calls > "$T/seq"
cat > "$T/want" <<'W'
systemctl stop strata-throne.service
systemctl stop nvidia-persistenced.service
sysfs /sys/bus/pci/devices/0000:83:00.0/driver/unbind=0000:83:00.0
sysfs /sys/bus/pci/devices/0000:04:00.0/driver/unbind=0000:04:00.0
rmmod nvidia_drm
rmmod nvidia_modeset
rmmod nvidia
p2p-load 
sysfs /sys/bus/pci/devices/0000:04:00.0/driver_override=nvidia
sysfs /sys/bus/pci/drivers_probe=0000:04:00.0
sysfs /sys/bus/pci/devices/0000:83:00.0/driver_override=nvidia
sysfs /sys/bus/pci/drivers_probe=0000:83:00.0
nvidia-smi --query-gpu=pci.bus_id,driver_version --format=csv,noheader
W
grep -v '^nvidia-smi --query-gpu=pci.bus_id,name' "$T/seq" | diff -u "$T/want" - || fail "patched-open sequence"
grep -q 'patched-open complete' "$T/var/SWITCH-LOG.md" || fail "log"
grep -q 'lab  0000:83:00.0 -> nvidia' "$T/out" || fail "final status"

# 4. restore happy path
: > "$T/calls"
"$SW" restore > "$T/out" 2>&1 || { cat "$T/out"; fail "restore"; }
calls | grep -v '^nvidia-smi --query-gpu=pci.bus_id,name' > "$T/seq"
cat > "$T/want" <<'W'
systemctl stop strata-throne.service
p2p-rollback --yes
sysfs /sys/bus/pci/devices/0000:04:00.0/driver_override=nvidia
sysfs /sys/bus/pci/drivers_probe=0000:04:00.0
sysfs /sys/bus/pci/devices/0000:83:00.0/driver/unbind=0000:83:00.0
sysfs /sys/bus/pci/devices/0000:83:00.0/driver_override=vfio-pci
sysfs /sys/bus/pci/drivers_probe=0000:83:00.0
systemctl unmask nvidia-persistenced.service
systemctl start nvidia-persistenced.service
systemctl enable --now strata-throne.service
nvidia-smi --query-gpu=pci.bus_id,driver_version --format=csv,noheader
W
diff -u "$T/want" "$T/seq" || fail "restore sequence"
grep -q 'restore complete' "$T/var/SWITCH-LOG.md" || fail "restore log"

# 5. health gate failure stops the sequence: lab card does not come up on nvidia
setup
: > "$T/calls"
if SMI_DROP_LAB=1 "$SW" patched-open --with-strata-stop > "$T/out" 2>&1; then fail "gate passed with lab card missing"; fi
grep -q "step 9 'bind lab card to nvidia' failed" "$T/out" || { cat "$T/out"; fail "gate message"; }
grep -q 'FAIL: step 9' "$T/var/SWITCH-LOG.md" || fail "failure not logged"
# 6. an Xid line after the baseline fails the gate
setup
echo "NVRM: Xid (PCI:0000:83:00): 79, GPU has fallen off the bus." > "$T/dmesg.new"
cat > "$T/tree/p2p-load.sh" <<L
#!/bin/bash
echo "p2p-load" >> $T/calls; echo 615.71.09 > $T/state/loaded; cat $T/dmesg.new >> $T/dmesg
L
if "$SW" patched-open --with-strata-stop > "$T/out" 2>&1; then fail "gate ignored Xid"; fi
grep -q 'GPU has fallen off' "$T/out" || fail "Xid not shown"
# 7. wrong patched version refuses before stopping anything
setup
: > "$T/calls"
if MODINFO_VERSION=615.00.00 "$SW" patched-open --with-strata-stop > "$T/out" 2>&1; then fail "version not checked"; fi
calls | grep -q 'systemctl stop' && fail "stopped services despite wrong module version"
# 8. no secret-shaped strings ever reach the log
! grep -qiE 'ghp_|github_pat_|token|secret|password|/\.secrets' "$T/var/SWITCH-LOG.md" || fail "secret-shaped string in log"
echo "dualcard-switch tests: PASS (8 cases)"
