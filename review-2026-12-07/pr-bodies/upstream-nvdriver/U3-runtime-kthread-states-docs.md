# docs: runtime kthread park states for external watchdogs

## Summary

Adds `docs/RUNTIME_KTHREAD_STATES.md` and indexes it from the `AGENTS.md` docs map. The page explains:

- how a parked `nvidia_rs_rtN` shows in `ps` before and after #614: `D`, counted in load average, versus `I`/`TASK_IDLE`;
- why `rmmod nvidia_rs` failed with "in use" before #513 (#491, #528);
- how a watchdog should tell a wedge from a park: not by "any D-state task named nvidia". Instead: a task in `D`, not `nvidia_rs_rt*`, with an unchanged `wchan`/stack over a grace period. Collect stacks, and never auto-reboot (AGENTS.md §2).

Motivation: a downstream launcher rebooted its VM whenever a `D`-state nvidia task appeared. On a pre-#614 module, every idle GPU triggered that.

## Provenance & Clean-Room Parity

- Evidence category: `[x] Static REA / disassembly` (source reading: `kernel-open/nvidia/gpu_owner.c` `nv_rs_runtime_park_wait()` and `kthread_create(... "nvidia_rs_rt%d" ...)`; `irq_adapter.c` `pin_module = !nv_rs_is_runtime_kthread()`; commits `59190a5d`, `6435d651`) | `[ ] Offline unit / oracle tests` | `[ ] QEMU EDU / --iommu` | `[ ] Physical silicon (specify GPU)`
- Docs only. It describes code, not a measurement.

## Validation Checklist

- [ ] `cargo fmt` / `clippy` / `cargo test`: n/a, docs only
- [ ] `make modules` + `check_kernel_module.py`: n/a, docs only
- [ ] `audit-codegen` / `check_native_codegen.py`: n/a
- [ ] `test_gate_cases.py` / `test_kernel_archive.py`: n/a
- [ ] QEMU EDU guest tests: n/a
- [x] No artificial NVIDIA software locks reintroduced; MIT clean-room only

🤖 Generated with [Claude Code](https://claude.com/claude-code)

https://claude.ai/code/session_01Fm7fgNxZcBFXC2uJ3Jea5X
