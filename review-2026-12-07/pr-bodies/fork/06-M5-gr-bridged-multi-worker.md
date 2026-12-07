# gr-bridged: W logical workers on one channel + page-budget planner [M5]

Branch `feat/gr-bridged-multi-worker` @ `d1b48429`. Stacked on M4.

## Summary

- **W = 2 or 4 workers.** In this design a worker is a logical submitter, not its own channel (FINDINGS S12). Each worker has:
  - private QMD, completion and window sub-arenas;
  - its own FIFO.

  Groups form per worker and are published one per bell, round-robin, so the ring stays serialized under one lock.
- **Planner (`lib/gr_budget`, `tools/grbudget`).** It mirrors the driver's admission caps from upstream `kernel-open/nvidia/rmapi_node.c`, and refuses a configuration that would hit them before anything is opened:
  - sysmem: 256 MiB × live GPUs, or totalram/2 with runtime engines if larger;
  - total: ram − ram/8;
  - at most 128 channels per TSG;
  - CHIDs bounded by BAR0 0x2008.
- One TSG and channel per worker exists only as a planner model, labelled design-only, and has never run.

## Provenance & Clean-Room Parity

- Evidence category: `[ ] Static REA / disassembly` | `[x] Offline unit / oracle tests` | `[ ] QEMU EDU / --iommu` | `[ ] Physical silicon (specify GPU)`
- The caps are read from upstream `rmapi_node.c` (`nv_rs_rmapi_memory_max_pages`, `nv_rs_rmapi_total_max_pages`). No driver change.

## Acceptance evidence

- `test_workers`: 3153 checks over W∈{2,4} × K∈{1,2,4}:
  - results are byte-exact;
  - slots never alias across workers;
  - one group per bell;
  - with W=4 all queued, consecutive bells rotate across all four workers;
  - the planner and the engine configuration agree.
- `grbudget` on this host: spine sysmem 896 KiB against a 256 MiB cap.
- Logs: `evidence/m5/make-test.log`, `evidence/m5/grbudget-this-host.txt`.

## Not tested

Hardware. The r13 ring spec §5 lists multi-worker rules as untested on silicon.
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
