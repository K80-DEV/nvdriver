# gr-bridged: parameterised completion poll grain (default 50 ms) [M3]

Branch `feat/gr-bridged-poll-grain` @ `95a000cf`. Stacked on M2.

## Summary

`--poll-ms=N` (1..1000, default 50; the hardware target is ≤25). While a group is in flight, the engine reads every unfinished member's completion slot once per grain, measured from the bell.

- With nothing in flight, the daemon sleeps in `poll()`. There is no idle polling.
- REAP reports the engine's last poll and never reads hardware itself.
- A full ring backs off by one grain instead of spinning.

## Provenance & Clean-Room Parity

- Evidence category: `[ ] Static REA / disassembly` | `[x] Offline unit / oracle tests` | `[ ] QEMU EDU / --iommu` | `[ ] Physical silicon (specify GPU)`

## Acceptance evidence

`test_poll` (512 checks) proves:

- detection ≤ true latency + one grain;
- the number of polls per job ≈ latency / grain;
- zero completion-frame reads while idle.

`tools/poll_bench.sh` (simulator: job latency 37–57 ms, not a hardware latency):

| grain | p50 | p99 | busy CPU | idle CPU |
|---|---|---|---|---|
| 100 ms | 100.7 ms | 101.4 ms | 1.25% | 0.00% |
| 50 ms | 50.8 ms | 101.9 ms | 1.17% | 0.00% |
| 25 ms | 51.6 ms | 78.0 ms | 1.31% | 0.00% |

At 25 ms the p50 is bounded by the simulated job latency, not by the grain. Most of the busy CPU is spent serving the client's 5 ms reap loop. Idle CPU is far below the backlog's 5% limit.

Log: `evidence/m3/poll_bench-sim.txt`.

## Not tested

Hardware latency at a 25 ms grain. probe74 only bounds it from above (`RESK ms=100.1` at 100 ms).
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
