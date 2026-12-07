# gr-bridged: park-aware D-state detector and 10x restart harness [M6]

Branch `feat/gr-bridged-restart-without-reboot` @ `af947bf7`. Stacked on M5.

## Summary

**Root cause** (from source, FINDINGS M6). The "wedge" seen when the daemon closes its fds is three things together:

1. The runtime kthread `nvidia_rs_rtN` parks by design. Before upstream #614 it parked in `TASK_UNINTERRUPTIBLE`, so it showed as `D`.
2. The kipbox launcher reboots on **any** `D`-state task whose name contains nvidia.
3. Before upstream #513 the module pinned itself through the runtime IRQ lease, so `rmmod` failed and the thread stayed parked.

**This PR:**

- `tools/dstate_check.sh`: exempts `nvidia_rs_rt*` parks. It flags a task only if it is still in `D` with an unchanged `wchan` after a grace period.
- `tools/restart_cycle.sh`: N verified daemon stop/start cycles, optionally with a module unload/reload cycle. It never reboots.
- `docs/M6-WEDGE.md`: the root-cause write-up and the operating procedure.
- The corrected launcher rule is in the review bundle: `corrected-patches/kipbox-launcher-dstate.patch`.

The guest module must also be rebuilt from upstream `900e2cf1` or later, which has both #513 and #614.

## Provenance & Clean-Room Parity

- Evidence category: `[x] Static REA / disassembly` (source reading of `gpu_owner.c`/`irq_adapter.c`) | `[x] Offline unit / oracle tests` | `[ ] QEMU EDU / --iommu` | `[ ] Physical silicon (specify GPU)`
- Root cause CONFIRMED in source. Attributing it to the observed incidents is SPECULATIVE until the rig run.

## Acceptance evidence

- `test_dstate.sh`: PASS. Against a fake `/proc`:
  - a runtime kthread parked in `D` is exempt, whether recognised by `wchan` or by stack;
  - a `comm` containing a space parses;
  - a user process stuck in the driver (the 2026-11-19 shape) is flagged;
  - a runtime kthread in `D` but **not** in its park (`mutex_lock`) is flagged;
  - after both are removed, the result is "no wedge".
- `restart_cycle.sh`: 10/10 cycles without reboot (grd-sim).
- Log: `evidence/m6/make-test.log`.

## Not tested

The backlog's "restart ×10 without reboot" **on the rig** is pending a hardware window. It needs the rebuilt guest module.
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
