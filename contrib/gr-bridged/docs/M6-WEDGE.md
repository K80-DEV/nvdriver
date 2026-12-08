# M6: the wedge at fd close, and restart without reboot

## Root cause (from source; evidence categories kept separate)

Each step below carries its evidence category.

1. **[A] The runtime kthread parks after the last client closes.** Each GPU's `nvidia_rs_rtN` kthread waits in `nv_rs_runtime_park_wait()` (`kernel-open/nvidia/gpu_owner.c`) until a stop, GR-reset or HSHUB request arrives. Closing fds does not stop it; module removal does. The r13 lifecycle notes reached the same conclusion: the park "IS the runtime kthread sitting in its designed sleep-park", and there is no deadlock in that chain.
2. **[A] Before upstream `59190a5d` (#614, 2026-12-05) that park was a `D` state.** It used `wait_event_timeout()`, which sleeps in `TASK_UNINTERRUPTIBLE`. #614 switched to `wait_event_idle_timeout()` (`TASK_IDLE`), which `ps` shows as `I`. K80-DEV/nvdriver `master` still has the old call at `gpu_owner.c:566`.
3. **[A] Before upstream `6435d651` (#513, 2026-12-04) `rmmod nvidia_rs` failed.** The runtime worker's IRQ open pinned `THIS_MODULE` (#491/#528), so the module could not be unloaded to stop the parked kthread. K80-DEV master predates this as well (it is 176 commits behind upstream).
4. **[T, campaign logs] The kipbox launcher reboots on any `D`-state `nvidia` task** (`kipbox-tu104-rmapi-probe74.sh`, the `awk '$1 ~ /D/ && $2 ~ /nvidia/'` block). The designed park matches that pattern, so every clean teardown looked like a wedge, and the VM rebooted itself.

**Verdict.** The close-then-restart "wedge" is the launcher misreading a designed park (steps 1, 2 and 4), on a driver that also could not unload (step 3). The mechanism is **confirmed in source**. Its attribution to each historical incident is **speculative**: no stack of the parked task was captured in those runs.

## Fix in this branch

- `tools/dstate_check.sh` is a park-aware detector. A `D` task whose comm is `nvidia_rs_rtN` and whose wchan or stack is `nv_rs_runtime_park_wait` is reported as `parked`, not a wedge. Any other `D` task is a suspect: it counts as `wedged` only if it is still in `D` with the same wchan after the grace period (default 30 s). The script is read-only. `tests/test_dstate.sh` covers parks via wchan and via stack, a comm containing a space, the 2026-11-19 shape (a user process stuck in the driver), and a runtime kthread that is *not* in its park.
- The kipbox launcher patch, `corrected-patches/kipbox-launcher-dstate.patch` in the review bundle, replaces the `ps | awk` rule with `dstate_check.sh`.
- `tools/restart_cycle.sh` is the 10× harness. Each cycle runs: start the daemon, reach `run`, soak J jobs, DRAIN, SIGTERM, confirm a clean exit, optionally `rmmod`+`insmod`, settle, run the D-state check, check taint, and classify the kernel-log delta. It stops at the first failure and never reboots or resets anything.

## Supported restart-without-reboot paths

| Path | Needs | Status |
|---|---|---|
| **A. Re-open with the module resident**: the daemon exits, the kthread stays parked, and the next daemon start opens the GPU node again and runs the spine bring-up from scratch | nothing new; the park shows `D` before #614 (exempted by `dstate_check.sh`) or `I` from #614 on | **pending hardware**: no evidence yet that a second client bring-up succeeds next to a parked runtime owner |
| **B. Module cycle**: daemon exits, then `rmmod nvidia_rs`, then `insmod` | upstream ≥ `6435d651` (#513) in the guest's `nvidia_rs.ko` | **pending hardware**; with K80-DEV master's module `rmmod` is expected to fail (step 3) |

## Acceptance (10× restarts)

- **Offline [guest-free simulation]:** `tests/restart_sim.sh` ran 10/10 cycles of grd-sim. Each cycle started in about 107 ms, soaked 20/0/0, drained, exited with 0 and showed a clean D-state check. This tests the harness and the daemon's lock and socket lifecycle, **not** the driver.
- **Hardware: NOT RUN.** No rig in this session. The runbook below is the explicit next step, so the M6 result today is **"root cause established, restart path designed, hardware evidence pending"** rather than a pass.

```sh
# kipbox VM212 guest, nvidia_rs.ko rebuilt from upstream >= 900e2cf1; root shell held open
sudo GR_PARK=1 sh tools/restart_cycle.sh -n 10 -j 20 -- /opt/gr-bridged/bin/gr-spine        # path A
sudo GR_PARK=1 sh tools/restart_cycle.sh -n 10 -j 20 --module-cycle /path/nvidia_rs.ko -- /opt/gr-bridged/bin/gr-spine   # path B
```

If path A fails at cycle 2 (a second bring-up refused), that is the labelled negative result for A, and path B becomes the supported path. If B fails with `rmmod refused`, the module predates #513.
