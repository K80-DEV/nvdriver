# contrib: gr-bridged, a resident GR compute bridge on nvidia_rs.ko (RFC, series of 9)

> Open an issue first: "Would upstream take a userspace contrib that drives GR compute through the RM API node?" Send this only if the answer is yes, as 9 stacked PRs, M7+M1 first.

## Summary

`contrib/gr-bridged/` is a userspace daemon. It owns one GR compute channel on `nvidia_rs.ko`, through `/dev/nvidia-rs-rmapi-*`, and serves jobs to local clients over a `SOCK_SEQPACKET` socket.

- **Protocol:** SUBMIT/REAP/STATUS/DRAIN with u32 tickets and explicit LOST.
- **Engine:** batched dispatch with up to K jobs per doorbell, a configurable completion-poll grain, logical multi-worker submission and a page-budget planner.
- **Tooling:** a soak harness, a park-aware D-state detector, and packaging (`Type=notify` unit, watchdog, Prometheus metrics, hardening).

**Hardware backend.** It is a verbatim copy of a downstream bring-up probe (`spine/rmapi_probe74.c`, sha-pinned) plus a 5-hunk patch that parks it as a server. All acceptance testing runs on an in-tree simulator with the same engine interface.

| # | Branch | Item |
|---|---|---|
| 1 | `feat/gr-bridged-error-taxonomy` | RM status taxonomy (alert level + disposition) |
| 2 | `feat/gr-bridged-v2-control-plane` | socket protocol, engine, simulator, spine |
| 3 | `feat/gr-bridged-batched-exec` | K≤4 per bell, K=1 fallback |
| 4 | `feat/gr-bridged-poll-grain` | completion poll grain |
| 5 | `feat/gr-bridged-soak` | soak driver, drift checks |
| 6 | `feat/gr-bridged-multi-worker` | logical workers, budget planner |
| 7 | `feat/gr-bridged-restart-without-reboot` | park-aware D-state detector, restart harness |
| 8 | `feat/gr-bridged-packaging` | install/verify/uninstall, unit, metrics |
| 9 | `feat/second-card-scaling-design` | design note, one instance per card |

## Provenance & Clean-Room Parity

- Evidence category: `[ ] Static REA / disassembly` | `[x] Offline unit / oracle tests` | `[ ] QEMU EDU / --iommu` | `[ ] Physical silicon (specify GPU)`
- No change under `src/` or `kernel-open/`, and no new driver logic. The doorbell, GPFIFO window and QMD words are those of the probe, byte-for-byte, as previously run on TU104 under `nvidia_rs.ko`. That earlier run is downstream evidence, **not re-run for this PR**. The parked server path itself has **not** run on silicon.
- The budget planner mirrors `nv_rs_rmapi_memory_max_pages()` / `nv_rs_rmapi_total_max_pages()` from `kernel-open/nvidia/rmapi_node.c`, so a configuration is refused before it reaches the driver's own admission checks.

## Validation Checklist

- [x] `make -C contrib/gr-bridged test` (all 0 failures):
  - checks: taxonomy 50, proto 1049, engine 170, server 445, batch 5638, poll 512, soak 7509, workers 3153, notify 11;
  - scripted runs, all PASS: `accept_batch`, `soak_cli`, `soak` 4000 dispatches, `test_dstate`, `restart_cycle` 10/10, `test_notify_daemon`, `test_install`;
  - the whole suite is also clean under ASan/UBSan.
- [ ] `cargo fmt` / `clippy` / `cargo test`: n/a, no Rust change
- [ ] `make modules` + `check_kernel_module.py`: n/a, no kernel change
- [ ] `audit-codegen` / `check_native_codegen.py`: n/a
- [ ] `test_gate_cases.py` / `test_kernel_archive.py`: n/a
- [ ] QEMU EDU guest tests: n/a
- [x] No artificial NVIDIA software locks reintroduced; MIT clean-room only

## Questions for maintainers

1. Is `contrib/` the right home, or should this live out of tree and depend on a tagged `nvidia_rs.ko`?
2. The spine is a copy of a downstream probe that opens the RM API node directly. Would upstream rather see it rewritten against a stable userspace API, if one is planned?

🤖 Generated with [Claude Code](https://claude.com/claude-code)

https://claude.ai/code/session_01Fm7fgNxZcBFXC2uJ3Jea5X
