# gr-bridged: soak driver, kernel-log classifier, drift checks [M4]

Branch `feat/gr-bridged-soak` @ `02920888`. Stacked on M3.

## Summary

`tools/soak.sh` runs at least 200 continuous dispatches (the backlog asks for N>150) in chunks. It fails on any of these:

- a lost or short completion, or a GET mismatch;
- a change of engine state;
- a change in the daemon's open fds;
- RSS growth after the midpoint;
- p50 drift beyond one grain + 1 ms;
- with `--dmesg`, any alert or escalate line, classified by `grclassify` (M7).

STATUS percentiles now use a fixed scratch buffer, so the daemon's heap no longer grows with the sample count.

## Provenance & Clean-Room Parity

- Evidence category: `[ ] Static REA / disassembly` | `[x] Offline unit / oracle tests` | `[ ] QEMU EDU / --iommu` | `[ ] Physical silicon (specify GPU)`

## Acceptance evidence

- `test_soak`: 7509 checks, including a 5000-dispatch soak on the virtual clock.
- `soak.sh` against `grd-sim`: PASS, 4000 jobs, K=2, 10 chunks. RSS was 2008 kB at the first chunk and 2016 kB at both the midpoint and the end. The first-chunk growth is ticket-table pages faulting in on first touch; RSS is flat after about 1500 jobs.
- `soak_drift.sh`:
  - `grclassify` is checked on the census line shapes: an RC 0x1f teardown line is not an alert, and `GR BURST fail=1` escalates;
  - a 4000-dispatch `soak.sh` run then goes through the full drift checks.
  - The kernel-log criterion (`--dmesg`) is hardware-only and is not exercised here.
- Log: `evidence/m4/make-test.log`.

## Not tested

The hardware run (runbook in `docs/SOAK.md`).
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
