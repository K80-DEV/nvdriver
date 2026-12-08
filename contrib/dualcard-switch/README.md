# dualcard-switch v0.2

`dualcard-switch` is the driver-state switcher for a two-card host: one production card, one lab card. It switches between the stock packaged NVIDIA driver and a patched module tree. Backlog item M8 replaces the v0.1 stubs with a real `patched-open` and its mirror, `restore`.

```sh
dualcard-switch status
dualcard-switch plan patched-open --with-strata-stop   # step table, changes nothing
dualcard-switch plan restore
sudo dualcard-switch patched-open --with-strata-stop
sudo dualcard-switch restore
```

**`patched-open`** takes a snapshot, then runs these steps:

1. Refuse while the engine is alive, unless `--with-strata-stop` is given.
2. Build the patched modules if needed, and verify that `modinfo` reports `PATCHED_VERSION`; record the `.ko` sha256s.
3. Stop the throne unit and wait for the engine to exit.
4. Stop persistenced.
5. Unbind both cards.
6. Unload the stock `nvidia*` stack.
7. Run the tree's load script, which applies the per-device options.
8. Bind both cards to `nvidia` through `driver_override` and `drivers_probe`.
9. Health gate.

**`restore`** follows the restore checklist as practised on 2026-12-05 at the end of the window:

1. Stop the throne unit.
2. Run the tree's rollback script (`--yes`).
3. Bind the prod card to nvidia and the lab card to `LAB_RESTORE_DRIVER`.
4. Unmask and start persistenced.
5. `enable --now` the throne unit.
6. Wait for the engine process.
7. Health gate.

**Health gate.** `nvidia-smi` must answer within `SMI_TIMEOUT` and list the expected cards with the expected `driver_version`. The lab card must be on the expected driver. The kernel taint must not gain the D (oops/die) bit. No `NVRM: Xid`, uncorrected or fatal AER, `RmInitAdapter failed` or "fallen off the bus" line may appear since the gate's baseline.

**Failures.** Every step aborts on failure and logs `FAIL` to the switch log; nothing is retried or rolled back automatically. The operator decides whether to run `restore`.

**Safety.** The tool never resets a GPU: no sysfs `reset`/`remove`, no `setpci`. It only changes bindings through `driver_override`. Commands that talk to the driver run under `timeout`.

**Tests.** `bash tests/run.sh` is an offline rehearsal with PATH stubs and a fake sysfs that behaves like the kernel's bind/unbind:

- dry-run tables execute nothing;
- refusal while the engine is alive;
- exact command order for both modes;
- a lab card that never binds stops the sequence at step 9;
- an Xid line after load fails the gate;
- a wrong patched version stops before any service is touched;
- no secret-shaped strings in the log.

**Not done:** the scripted rehearsal in a maintenance window (backlog acceptance, second half). It needs the host and an approved window.

**Open question:** the backlog refers to an "S14 restore checklist" that is not in the review bundle. The sequence above is reconstructed from the SWITCH-LOG entry that closed the 2026-12-05 window. Confirm it matches S14.
