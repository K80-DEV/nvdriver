# contrib/dualcard-switch: real patched-open and restore [M8]

Branch `feat/dualcard-switch-patched-open` @ `d2088d0b`, on upstream `900e2cf1`. Independent of the gr-bridged stack.

**Prerequisite:** sync the fork's master to `900e2cf1` first (the fork is 176 commits behind).

## Summary

Replaces the v0.1 stubs with step-tabled `patched-open` and `restore` modes (see `contrib/dualcard-switch/README.md`).

- Every step is logged to the switch log and aborts on failure.
- `plan` / `--dry-run` prints the step table and executes nothing.
- `patched-open`:
  - refuses while the engine is alive, unless `--with-strata-stop` is given;
  - verifies that `modinfo` reports the patched version before any service is touched;
  - stops the throne unit and persistenced;
  - unbinds both cards and unloads the stock stack;
  - runs the tree's load script;
  - binds both cards to `nvidia` through `driver_override`;
  - runs the health gate.
- `restore` encodes the end-of-window restore as practised on 2026-12-05:
  - rollback `--yes`;
  - prod card to nvidia, lab card to `vfio-pci`;
  - unmask and start persistenced;
  - `enable --now` the throne unit;
  - wait for the engine process;
  - health gate.
- The health gate checks:
  - `nvidia-smi` answers within a timeout with the expected `driver_version`;
  - each card is on its expected driver;
  - the kernel taint has no new D bit;
  - no new Xid, uncorrected/fatal AER, `RmInitAdapter failed` or "fallen off the bus" lines.
- **Never:** a GPU reset, sysfs `remove`, or `setpci`.
- New files:
  - `SWITCH-LOG.template.md`: it says explicitly that credentials and their storage locations are never recorded (review finding R2);
  - `dualcard-switch.conf.example`.

## Provenance & Clean-Room Parity

- Evidence category: `[ ] Static REA / disassembly` | `[x] Offline unit / oracle tests` | `[ ] QEMU EDU / --iommu` | `[ ] Physical silicon (specify GPU)`
- Operations tooling only. No driver logic.

## Validation Checklist

- [x] `bash contrib/dualcard-switch/tests/run.sh`: PASS, 8 cases (PATH stubs plus a fake sysfs that binds and unbinds like the kernel):
  - dry-run tables execute nothing;
  - refusal while the engine is alive;
  - exact command order for both modes;
  - a lab card that never binds stops the run at step 9;
  - an Xid line after load fails the gate;
  - a wrong patched version stops before any service is touched;
  - no secret-shaped strings in the log.
- [ ] Rust / kernel-module / codegen / QEMU gates: n/a, no change under `src/` or `kernel-open/`
- [x] No artificial NVIDIA software locks reintroduced; MIT clean-room only

## Acceptance evidence

`evidence/m8/tests.log` and `evidence/m8/dry-run-tables.txt` (both step tables).

## Not tested

The backlog's scripted rehearsal in a maintenance window. It needs the host and an approved window.

Open question: the backlog's "S14 restore checklist" is not in the review bundle. `restore` is reconstructed from the switch-log entry that closed the 12-05 window. Confirm that it matches S14.

🤖 Generated with [Claude Code](https://claude.com/claude-code)

https://claude.ai/code/session_01Fm7fgNxZcBFXC2uJ3Jea5X
