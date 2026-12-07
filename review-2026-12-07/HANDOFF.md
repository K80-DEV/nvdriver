# HANDOFF: PR-prep bundle review and backlog build-out (2026-12-07)

Author line on every commit: `Mara <Mara@K80.dev>`.

**Nothing has been pushed, opened or posted anywhere.** All branches are local, and they are delivered in `nvdriver-review-2026-12-07.bundle` (see "Getting the branches").

**No hardware was touched.** This sandbox has no GPU, no access to the host, and no `/dev/nvidia*`. Every hardware claim below is labelled **not run**.

## Deliverables in this directory

| Path | What |
|---|---|
| `FINDINGS.md` | Review of llama/, bar1/ and dynbar1/, bundle hygiene, and Job 2 spec-vs-code decisions S1–S14 |
| `pr-bodies/fork/` | One PR body per backlog branch (12 files, numbered in send order) |
| `pr-bodies/upstream-nvdriver/` | Sample PRs for upstream nvdriver/nvdriver: U1 codegen report, U2 gr-bridged contrib (RFC), U3 runtime-kthread docs, and a README with the send order |
| `pr-bodies/external/` | llama.cpp (HELD), geforce-bar1-resize v2 body, geforce-dynbar1-p2p (HOLD, issue comment draft instead) |
| `corrected-patches/` | `bar1-0001-tu104gl-quadro-report.v2.patch`; `kipbox-launcher-dstate.patch` (M6 launcher rule) |
| `evidence/` | Manifest verification, bar1 runs, M1–M12 test logs and artifacts |

Manifest: all `MANIFEST.sha256` entries verify (`evidence/manifest-verify.txt`). That proves integrity, not origin (R4).

## Branch → item map

All branches start from upstream `nvdriver/nvdriver` master `900e2cf1`, not from the fork's master (see "Fork vs upstream"). The gr-bridged branches are stacked in the order shown. Each branch contains the one before it.

| Item | Branch | Head | Builds on | PR body |
|---|---|---|---|---|
| M7 error taxonomy | `feat/gr-bridged-error-taxonomy` | `bf2c110c` | `900e2cf1` | `fork/01` |
| M1 v2 control plane | `feat/gr-bridged-v2-control-plane` | `344eba6a` | M7 | `fork/02` |
| M2 batched exec K≤4 | `feat/gr-bridged-batched-exec` | `ddf516c3` | M1 | `fork/03` |
| M3 poll grain | `feat/gr-bridged-poll-grain` | `95a000cf` | M2 | `fork/04` |
| M4 soak N>150 | `feat/gr-bridged-soak` | `02920888` | M3 | `fork/05` |
| M5 multi-worker W=2/4 | `feat/gr-bridged-multi-worker` | `d1b48429` | M4 | `fork/06` |
| M6 wedge root cause + restart | `feat/gr-bridged-restart-without-reboot` | `af947bf7` | M5 | `fork/07` |
| M12 packaging (+N1, N2, N5, N9) | `feat/gr-bridged-packaging` | `f0139897` | M6 | `fork/08` |
| M11 second-card design | `feat/second-card-scaling-design` | `0285288b` | M12 | `fork/09` |
| M8 dualcard-switch | `feat/dualcard-switch-patched-open` | `d2088d0b` | `900e2cf1` | `fork/10` |
| M9 libcuda cross-arch research | `feat/libcuda-xarch-peer-research` | `6123a1bf` | `900e2cf1` | `fork/11` |
| M10 codegen JSON regen | `feat/codegen-validation-regen` | `b6914fc3` | `900e2cf1` | `fork/12`, upstream U1 |
| upstream sample (M6 docs) | `feat/docs-runtime-park-state` | `c6b054cc` | `900e2cf1` | upstream U3 |

**Nice-to-haves.**

- Done, in M12: N1 (metrics), N2 (health verb + watchdog), N5 (warm-up knob) and N9 (systemd hardening).
- Not addressed:
  - N3, N4, N7 and N8 need llama/strata artifacts and measurements that are not in the bundle.
  - N6 belongs to the bar1 tooling repo, not this one.

## Test evidence per item

Everything here was run in this sandbox.

| Item | Result | Evidence |
|---|---|---|
| M7 | `test_taxonomy` 50 checks, 0 failures | `evidence/m7/` |
| M1 | `test_proto` 1049, `test_engine` 170, `test_server` 445 (incl. a 200-cycle socket soak), all 0 failures; `soak_cli` PASS | `evidence/m1/` |
| M2 | `test_batch` 5638 checks (window frames byte-exact vs probe74 `W74_FULL`); `accept_batch` PASS for K = 1, 2, 4 | `evidence/m2/` |
| M3 | `test_poll` 512 checks; poll bench p50 100.7 / 50.8 / 51.6 ms at 100 / 50 / 25 ms grain (sim job latency 37–57 ms); idle CPU 0.00% | `evidence/m3/` |
| M4 | `test_soak` 7509 checks (5000-dispatch soak on the virtual clock); `soak.sh` 4000 jobs PASS, RSS flat after the midpoint | `evidence/m4/` |
| M5 | `test_workers` 3153 checks; `grbudget` on this host | `evidence/m5/` |
| M6 | `test_dstate` PASS; `restart_cycle` 10/10 without reboot (simulator) | `evidence/m6/` |
| M12 | `test_install` PASS, `test_notify_daemon` PASS, whole suite clean under ASan/UBSan | `evidence/m12/` |
| M11 | two-instance `grbudget` scenarios; template unit parses (`systemd-analyze verify`); suite still green | `evidence/m11/` |
| M8 | `tests/run.sh` 8 cases PASS; both dry-run step tables | `evidence/m8/` |
| M9 | `tests/run.sh` 16 cases PASS (RM-control tap, decoder, guarded runner) | `evidence/m9/` |
| M10 | `make modules` with IBT forced on and off; `check_kernel_module.py` passed (stack 1016 B, 0 GOT, 0 mem*); gate tests 14 OK; archive tests 5 OK | `evidence/m10/` |
| bar1 v2 | upstream test-64 logic: 7/7 labels match; row inside the table with 14/14 columns. The v1 full upstream suite gave 100 pass and 6 skip of 106 | `evidence/bar1-v2/`, `evidence/bar1-upstream-tests-with-patch.log` |

### Not run, by item

These are the labelled untested claims.

- **M1–M5, M12:** the GR_PARK spine on TU104. Every acceptance run used the simulator backend. The hardware acceptance (soak N>150, K=2 batching, poll ≤25 ms, W=2/4) needs a window.
- **M2:** K=4 has never had a clean silicon run with private full-refresh windows. The default stays at K=2.
- **M6:** the 10× restart without reboot on the rig. It needs the guest module rebuilt from upstream ≥ `900e2cf1` (#513, #614) and the corrected launcher rule.
- **M8:** the scripted rehearsal in a maintenance window.
- **M9:**
  - `xarch_write_probe.cu` was not compiled (no CUDA toolchain here);
  - the libcuda patch PoC was not built (no 615 libcuda binary, and licence unresolved);
  - none of the runner phases ran on the host.
- **M10:** offline build only. No module was loaded.
- **M11:** design only.
- **bar1 v2:** the full upstream suite was not re-run on v2 (the suite refuses root, and the sandbox scratch path is closed to other users). v2 differs from v1 by two lines.

## External PRs

| Candidate | Verdict | Next step |
|---|---|---|
| llama.cpp `nvmlDevice_t = {}` | **HOLD** (L1: CUDA 13 CI builds `nullptr`; most likely a local header problem) | Run the four header-provenance checks in `pr-bodies/external/llama-nvml-value-init.BODY.md`. Expected outcome: drop the PR |
| geforce-bar1-resize Quadro row | **Send v2 after issue #7 is complete** (B1 and B2 fixed in v2) | Comment the report artifacts on #7, confirm the canonical repo (Q1), then open with the v2 body |
| geforce-dynbar1-p2p GA104+TU104 row | **HOLD; comment on the issue instead** (D1: unmentioned FAIL lines; D2: the topology cause) | Post the draft comment in `pr-bodies/external/dynbar1-HOLD.md` |

## Fork vs upstream

`K80-DEV/nvdriver` master is at `e51e0ac8` (2026-12-03). Against upstream `nvdriver/nvdriver` master `900e2cf1` (2026-12-07), it is **0 commits ahead and 176 behind**. The diff is 420 files, +270,576 / −10,514. The fork has no work of its own, so a sync is a fast-forward.

The missing commits are mostly `rmapi` (30), `fix` (17), `docs` (14), `uvm` (8) and `tools` (8, plus 6 `tools/vm`). The ones that matter for this campaign:

- **#513 (`6435d651`):** the rmmod refcount leak. Before it, the runtime kthread's IRQ lease pinned the module and `rmmod nvidia_rs` failed. This is half of the M6 root cause.
- **#614 (`59190a5d`):** the runtime kthread parks in `TASK_IDLE` (`I`) instead of `D`. This is the other half of M6: the kipbox launcher's D-state rule fires on every idle GPU without it.
- **#714 (`900e2cf1`):** it committed the stale codegen report that M10 regenerates.
- **The 615.71.09 / GSP series (#685, #692, #706, #711, #714 and others) and fixes #632, #739/#757 and #772.** They change how this tree handles GSP-RM 615 on GA10x/AD10x. They have not been evaluated against the TU104 bring-up.
- **#481:** MMIO poll timeouts and BAR0 bus loss are now reported instead of silently succeeding.
- **#497:** `uninstall.sh` unbinds the GPU before `rmmod`.

**Recommendation:**

1. Fast-forward the fork's master to upstream before opening any fork PR. Every branch here is based on `900e2cf1`, so a PR against the current fork master would carry 176 unrelated commits.
2. Rebuild the kipbox guest's `nvidia_rs.ko` from the synced tree before the next hardware window.

## Upstream sample PRs (nvdriver/nvdriver)

Drafted in `pr-bodies/upstream-nvdriver/`. Send order: U1, U3, then U2 only after an issue confirms that upstream wants it. Rebase each on the upstream master of the day and re-run its checks before sending.

## Hygiene notes for the operator

- **R2:** SWITCH-LOG records where a GitHub PAT was recovered from and where it is staged (no token value). Rotate that PAT, and keep SWITCH-LOG out of every repository. No file produced here contains those paths, internal IP addresses or the BMC address.
- **R4:** consider signing bundle manifests if bundles travel through third parties.

## Open questions

1. **Q1:** which geforce-bar1-resize repository is canonical, `noon-at-cgn` or `Cinderella-Man` (B8)?
2. **Q2:** do the dynbar1 maintainers want a row for a cross-architecture, cross-socket pair at all (D4, D6)? The comment on #2 asks them.
3. **Q3:** rotate the PAT whose custody chain is in the bundle (R2)?
4. **Q4:** sync K80-DEV/nvdriver master to upstream `900e2cf1` (fast-forward, 176 commits) before any fork PR?
5. **Q5:** the backlog's "S14 restore checklist" is not in the bundle. Does `dualcard-switch restore` (reconstructed from the 2026-12-05 SWITCH-LOG entry) match it?
6. **Q6 (M11):** sign-off on "one engine owner" becoming "one engine owner **per card**". Also: one guest for both cards, or one guest per card?
7. **Q7 (M9):** can one card move to a riser on the other card's socket? Is a locally applied libcuda patch acceptable at all (licence)?
8. **Q8 (M2):** keep `max_k` at 2 until a K=4 silicon run with private full-refresh windows?
9. **Q9:** the bundle says "certified v1.1 daemon files", but it holds the v1 wrapper. The v1.1 C serve loop (`rmapi_probe75.c`, ledger §89) is missing (S2). Should it be added to a later bundle, so the spine can be diffed against it?

## Getting the branches

The bundle holds every `feat/*` branch above, plus the session branch `claude/nvdriver-review-build-7p3poi`, which holds this directory. Nothing was pushed.

The bundle needs the fork's current master `e51e0ac8` as its base: any clone of K80-DEV/nvdriver has it. It carries the 176 upstream commits the branches build on.

```sh
git bundle verify nvdriver-review-2026-12-07.bundle
git fetch nvdriver-review-2026-12-07.bundle 'refs/heads/*:refs/remotes/review/*'
git log --oneline review/feat/gr-bridged-packaging -10
```

Before any push: get Katy's go, sync the fork (Q4), and rebase onto the then-current upstream master.
