# gr-bridged: second-card scaling design note [M11]

Branch `feat/second-card-scaling-design` @ `0285288b`. Stacked on M12.

## Summary

Design only: `docs/SCALING.md` plus a draft template unit, `docs/examples/gr-bridged@.service`, which is not installed. It covers:

- **Card selection:** by `GR_CARD=<bdf>`. The proposed spine hunk is not applied and needs re-certification on the one-card rig.
- **Per-card instances:** a per-card lock, socket and unit.
- **Shared budgets:** the module-wide sysmem and total caps are shared, so each instance passes the others' sysmem via `--other-sysmem`.
- **BAR preflight:** per-card BAR0/BAR1 aperture checks that exit 78 (config) without a restart loop.
- **Isolation:** a failure-isolation table. Two instances require upstream #513/#614 and the corrected launcher rule.
- **Sign-off needed:** the "one engine owner" invariant becomes one owner per card.

## Provenance & Clean-Room Parity

- Evidence category: `[ ] Static REA / disassembly` | `[x] Offline unit / oracle tests` (planner and unit parse only) | `[ ] QEMU EDU / --iommu` | `[ ] Physical silicon (specify GPU)`
- No two-card run. No claim is made about a second card.

## Acceptance evidence

- `grbudget` two-instance scenarios: `evidence/m11/grbudget-two-instances.txt`.
- `systemd-analyze verify` of the template: it parses. The only complaint is the uninstalled `ExecStart`, the same as for the shipped unit (`evidence/m11/systemd-analyze-verify.txt`).
- The full suite still passes with `SCALING.md` added to the install list (`evidence/m11/make-test.log`).

## Not tested

Everything in the design's §7 test plan.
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
