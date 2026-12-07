# gr-bridged: packaging, Type=notify unit with health watchdog, metrics [M12 + N1/N2/N5/N9]

Branch `feat/gr-bridged-packaging` @ `f0139897`. Stacked on M6.

## Summary

- **Install targets.** `make install`, `make verify` and `make uninstall` take `DESTDIR`/`PREFIX` and write a sha256 manifest. Files go to `/opt/gr-bridged` per the deploy map. `/etc/default/gr-bridged` is configuration: it is installed only if absent and kept on uninstall.
- **Unit:**
  - `Type=notify`: READY is sent after PD1, park and warm-up.
  - `WatchdogSec=60`: pings are sent only while HEALTH is ok.
  - `Restart=always`, `RestartSec=5`.
  - `RestartPreventExitStatus=75`, so a held engine lock does not restart-loop.
  - Hardening (N9): `NoNewPrivileges`, `ProtectSystem=strict`, a capability bounding set, and more. The unit file explains each one left out.
- **Daemon:**
  - `sd_notify` without libsystemd;
  - `grctl health` (N2) and `grctl metrics`, Prometheus text with dispatches, faults by class and latency p95 (N1);
  - a warm-up count knob, default 3 (N5);
  - SIGTERM in FAULT exits promptly with rc 4.
- **Spine:** reads its kernel code from `GR_CODE_BIN` under `/opt` instead of `/tmp`.

## Provenance & Clean-Room Parity

- Evidence category: `[ ] Static REA / disassembly` | `[x] Offline unit / oracle tests` | `[ ] QEMU EDU / --iommu` | `[ ] Physical silicon (specify GPU)`

## Acceptance evidence

- `test_install.sh`: install into a DESTDIR, then `verify`. A tampered file is detected. Uninstall removes everything except `/etc/default`.
- `test_notify_daemon.py` (fake `NOTIFY_SOCKET`):
  - READY is sent once;
  - about 11 pings/s while healthy;
  - 0 pings in FAULT.
- The whole suite is clean under ASan/UBSan (`SOAK_RSS_CHECK=0`, since ASan grows RSS by design).
- Logs: `evidence/m12/make-test.log`, `evidence/m12/make-test-asan-ubsan.log`.

## Not tested

The unit has not run on the rig. `MemoryDenyWriteExecute` and `DevicePolicy=closed` are deliberately left off until they are tried there.
## Validation Checklist

This PR touches only `contrib/` (userspace C, shell and docs). Nothing under `src/` or `kernel-open/` changes, so the Rust and kernel-object gates do not apply.

- [x] `make -C contrib/gr-bridged test` (unit tests + scripted socket tests; see "Acceptance evidence")
- [ ] `cargo fmt` / `clippy` / `cargo test`: n/a, no Rust change
- [ ] `make modules` + `check_kernel_module.py`: n/a, no kernel change
- [ ] `audit-codegen` / `check_native_codegen.py`: n/a
- [ ] `test_gate_cases.py` / `test_kernel_archive.py`: n/a
- [ ] QEMU EDU guest tests: n/a, no kernel C/adapter/DMA/lifecycle change
- [x] No artificial NVIDIA software locks reintroduced; MIT clean-room only


🤖 Generated with [Claude Code](https://claude.com/claude-code)

https://claude.ai/code/session_01Fm7fgNxZcBFXC2uJ3Jea5X
