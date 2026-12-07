# gr-bridged: error taxonomy (alert level + census disposition) [M7]

Branch `feat/gr-bridged-error-taxonomy` @ `bf2c110c`, on upstream `900e2cf1`. First of the stacked gr-bridged series (M7 → M1 → M2 → M3 → M4 → M5 → M6 → M12 → M11).

**Prerequisite:** K80-DEV/nvdriver master is 176 commits behind upstream and lacks #513/#614. Sync the fork's master to `900e2cf1` before opening this PR. Otherwise the diff carries 176 upstream commits.

## Summary

Adds `contrib/gr-bridged/lib/gr_taxonomy.[ch]` and a kernel-log line classifier, `tools/grclassify`. It classifies RM status codes and daemon outcomes on two independent axes:

- **alert level** (backlog M7):
  - 0x1b and 0x1f are not alerts;
  - 0x56, 0x5b, 0x40 and 0x63 are alerts;
  - TIMEOUT escalates.
- **disposition** (r13 RC census): RETRY, STOP-normal or REFUSED, keyed on (operation, code). For example, 0x1f on a channel STOP is a normal refusal, while 0x1f on ALLOC c46f is the refused form.

The backlog and the census disagree on 0x56/0x5b: alert vs RETRY. Both answers are returned instead of one overriding the other (FINDINGS S7). Daemon-side statuses `GR_ST_LOST_TIMEOUT` and `GR_ST_ABORTED` (0x7fff0002) live outside the RM code space.

## Provenance & Clean-Room Parity

- Evidence category: `[ ] Static REA / disassembly` | `[x] Offline unit / oracle tests` | `[ ] QEMU EDU / --iommu` | `[ ] Physical silicon (specify GPU)`
- The codes and their meanings come from the campaign's recorded census (`r13-rc-census.md`, observed `[O]` on TU104 under nvidia_rs). No driver logic changes, and no RM code is newly derived here.

## Acceptance evidence

- `test_taxonomy`: 50 checks, 0 failures. Every backlog row and every census row is pinned. Unknown codes are `unknown/STOP`, never silently `ok`.
- `grclassify` (the line classifier) is exercised on the census line shapes by `tests/soak_drift.sh` in the M4 branch of this stack.
- Log: `evidence/m7/make-test.log` in the review bundle.

## Not tested

Nothing ran on hardware. The classifier has not been run against a live kernel log.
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
