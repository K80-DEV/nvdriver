# gr-bridged: arm-C batched execution (K<=4, one bell, K=1 fallback) [M2]

Branch `feat/gr-bridged-batched-exec` @ `ddf516c3`. Stacked on M1.

## Summary

Up to `max_k` jobs form a group. For each member, the engine:

1. publishes the QMD into its own slot;
2. writes a full-refresh window (the 12 `W74_FULL` words) into its own 256 B-aligned window frame;
3. pushes a GPFIFO entry.

It then rings **one** doorbell after the last push.

- Windows rotate over at least 2 frames per worker. QMD and completion slots wrap without aliasing.
- The watch polls **all K** members and grants a grace period. RAWMISS is the fallback.
- A late or missing member, or a GP_GET delta that does not equal K, drops the engine to K=1 for 16 bells.
- **Default `max_k=2`:** that is the only batch shape certified on silicon (probe74 arm C, 20/20). K=4 is accepted behind `--max-k=4` and is marked experimental (FINDINGS S6).

## Provenance & Clean-Room Parity

- Evidence category: `[ ] Static REA / disassembly` | `[x] Offline unit / oracle tests` | `[ ] QEMU EDU / --iommu` | `[ ] Physical silicon (specify GPU)`
- The window words are compared byte-for-byte with probe74's `W74_FULL`. The bell-after-last-push ordering follows probe74 arm C (`rmapi_probe74.c:1266-1297`).

## Acceptance evidence

- `test_batch`: 5638 checks, 0 failures. It covers 3×50 cycles × K∈{1,2,4}, plus:
  - one bell per group;
  - disjoint slots;
  - the fallback taken on an injected miss;
  - the window frames byte-exact.
- `tools/accept_batch.sh` through the socket: PASS for K = 1, 2 and 4.
- Log: `evidence/m2/make-test.log`.

## Not tested

Hardware. K=4 has never had a clean silicon run with private full-refresh windows (§83-§86 used other shapes).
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
