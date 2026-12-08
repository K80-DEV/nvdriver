#!/bin/sh
# SPDX-License-Identifier: MIT
# M12: install -> verify -> tamper -> verify fails -> reinstall keeps /etc/default -> uninstall
# leaves nothing but /etc/default. All under a throwaway DESTDIR.
set -eu
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
echo dummy-code > "$T/code.bin"
printf '#!/bin/sh\necho switch\n' > "$T/switch"
make -s install DESTDIR="$T/root" CODE_BIN="$T/code.bin" SWITCH="$T/switch" > /dev/null
make -s verify DESTDIR="$T/root" > "$T/v1"
grep -q 'verify: OK' "$T/v1"
test -x "$T/root/opt/gr-bridged/bin/gr-spine"
test -x "$T/root/opt/gr-bridged/bin/dualcard-switch"
test -f "$T/root/etc/systemd/system/gr-bridged.service"
echo 'GR_OPTS="--max-k=1"' > "$T/root/etc/default/gr-bridged"
echo tamper >> "$T/root/opt/gr-bridged/tools/soak.sh"
if make -s verify DESTDIR="$T/root" > /dev/null 2>&1; then echo "FAIL: tamper not detected"; exit 1; fi
make -s install DESTDIR="$T/root" > /dev/null
make -s verify DESTDIR="$T/root" | grep -q 'WARNING no spine code binary' && { echo "FAIL: code bin lost"; exit 1; } || true
grep -q 'max-k=1' "$T/root/etc/default/gr-bridged" || { echo "FAIL: config overwritten"; exit 1; }
make -s uninstall DESTDIR="$T/root" > /dev/null
left=$(cd "$T/root" && find . -type f | sort)
[ "$left" = "./etc/default/gr-bridged" ] || { echo "FAIL: left behind:"; echo "$left"; exit 1; }
test ! -e "$T/root/opt/gr-bridged"
if command -v systemd-analyze > /dev/null; then
    systemd-analyze verify --man=no "$PWD/systemd/gr-bridged.service" 2>&1 | grep -v 'Command .* is not executable\|ConditionPath\|No such file' || true
fi
echo "test_install: PASS"
