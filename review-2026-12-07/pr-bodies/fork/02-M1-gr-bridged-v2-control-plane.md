# gr-bridged: v2 control plane (SUBMIT/REAP/STATUS/DRAIN over SEQPACKET) [M1]

Branch `feat/gr-bridged-v2-control-plane` @ `344eba6a`. Stacked on M7 (`feat/gr-bridged-error-taxonomy`).

## Summary

A single-owner engine behind a `SOCK_SEQPACKET` socket at `/run/gr-bridged/control.sock` (0660).

- **Verbs:** PING, SUBMIT, REAP, STATUS, DRAIN. Unknown verbs and malformed frames get an error reply, and the connection stays open.
- **Tickets:** u32, skipping 0 on wrap.
- **Explicit LOST:** a job that misses its deadline becomes LOST/TIMEOUT. Queued work cancelled by DRAIN or a FAULT becomes LOST/ABORTED. A REAP never returns "unknown" for a ticket it issued.
- **RAWMISS:** a flag for a completion found only by the raw fallback read.
- **Engine lock:** an `flock` on `/run/gr-bridged/engine.lock`, taken before any GPU node is opened. A second owner exits 75.
- **Hardware backend (`spine/`):** the certified `rmapi_probe74.c` is used verbatim. Its sha256 is checked at build. `spine/gr_park.patch` (5 hunks: include, fence, preflight lock, `GR_CODE_BIN`, park after PD1) turns it into a resident server that calls probe74's own `gp_entry_kernel()`/`write_qmd()`. **The park path is UNTESTED on hardware.**
- **Simulator backend (`daemon/grd_sim.c`):** implements the same engine interface on a virtual clock. All acceptance below runs on it.

## Spec vs code (where they disagree, tested code was followed)

S1 SEQPACKET (not the round61 datagram socket), S2 v1.1 C serve loop not in the bundle, S8 QMD slots 60..119 on a 4 KiB alloc, S9 REAP returns `{ticket, state, slot, payload, latency}` (no `out_words`). Details are in FINDINGS §5.

## Provenance & Clean-Room Parity

- Evidence category: `[ ] Static REA / disassembly` | `[x] Offline unit / oracle tests` | `[ ] QEMU EDU / --iommu` | `[ ] Physical silicon (specify GPU)`
- No new driver logic. The doorbell, window and QMD words are probe74's, used byte-for-byte (the window is compared against `W74_FULL` in the batch tests).

## Acceptance evidence

- `test_proto` (1049 checks), `test_engine` (170) and `test_server` (445, including a 200-cycle submit/reap soak over the socket). 0 failures.
- `soak_cli.sh`: `grd-sim` + `grctl soak`, no undeclared loss.
- Unknown verb and short frame: error reply, the connection survives, and the next request is served.
- A second daemon on the same lock exits 75 without opening anything.
- Log: `evidence/m1/make-test.log`.

## Not tested

The GR_PARK spine on TU104. Backlog acceptance "on hardware" is pending a window.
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
