# Packaging and service (M12, N1, N2, N5, N9)

```sh
make                       # library, grd-sim, grctl, grclassify, grbudget
make spine                 # gr-spine (verbatim probe74 + gr_park.patch), and the stock probe
make test                  # every offline test in this directory
sudo make install [CODE_BIN=/path/native_hello_sm70.bin] [SWITCH=/path/dualcard-switch]
sudo make verify           # manifest sha256, probe74 sha256, unit ExecStart, systemd-analyze
sudo make uninstall        # removes exactly the manifest's files; keeps /etc/default/gr-bridged
```

`DESTDIR`, `PREFIX` (default `/opt/gr-bridged`), `UNITDIR` and `DEFAULTSDIR` are honoured.

The deploy map follows ledger §89 (everything persistent under `/opt`, never tmpfs):

| Path | What |
|---|---|
| `/opt/gr-bridged/bin/` | `gr-spine`, `grd-sim`, `grctl`, `grclassify`, `grbudget`, optional `dualcard-switch` |
| `/opt/gr-bridged/tools/` | `soak.sh`, `accept_batch.sh`, `poll_bench.sh`, `dstate_check.sh`, `restart_cycle.sh` |
| `/opt/gr-bridged/spine/` | probe74 source + sha + patch, `native_hello_sm70.bin` (`CODE_BIN`) |
| `/opt/gr-bridged/MANIFEST.sha256` | what `install` wrote |
| `/etc/systemd/system/gr-bridged.service` | unit |
| `/etc/default/gr-bridged` | `GR_OPTS` and others; installed only if absent |

The patched spine reads its kernel code from `$GR_CODE_BIN`, defaulting to `/opt/gr-bridged/spine/native_hello_sm70.bin`. The stock probe74 hardcodes `/tmp/native_hello_sm70.bin`, which the hardened unit's private `/tmp` would hide; the `/tmp` wipe was a scar recorded in ledger §89. `install` does not run `systemctl daemon-reload`, `enable` or `start`: starting the service opens the GPU, and that is the operator's step (HANDOFF first, AGENTS.md §2 health checks).

## Unit (`systemd/gr-bridged.service`)

v1 used `Type=forking` with an ExecStart that never forked, and `WatchdogSec=0` (FINDINGS). v2 changes:

- **`Type=notify`.** `READY=1` is sent only once the spine has reached PD1, parked and finished the warm-up (`TimeoutStartSec=180`).
- **`WatchdogSec=60` (N2).** `WATCHDOG=1` is sent at half the period, and only while HEALTH is ok. An engine FAULT (TIMEOUT escalation) stops the pings, so systemd restarts the unit (`Restart=always`, `RestartSec=5` per the backlog). On SIGTERM a FAULTed daemon exits at once with status 4; a healthy one drains first.
- **`RestartPreventExitStatus=75`.** If another engine owner holds the lock, the unit does not restart-loop against it.
- **Hardening (N9):** `NoNewPrivileges`, `ProtectSystem=strict` with only `/run/gr-bridged` writable, `ProtectHome`, `PrivateTmp`, `ProtectKernel*`, `RestrictAddressFamilies=AF_UNIX`, a capability bounding set, `MemoryMax=256M`, `TasksMax=8`. Two settings are left off on purpose until checked on the rig, and the unit says why: `MemoryDenyWriteExecute` and `DevicePolicy=closed`. GPU-visible sysmem is charged to the driver's per-GPU budget, not to the cgroup.

## Telemetry and knobs

- **N1:** `grctl metrics` prints Prometheus text for a textfile collector: estate, job counters (submitted, completed, lost, rawmiss), faults by alert level, dispositions, latency p50/p99/max, queue gauges, short batches and unknown verbs. `grctl status` prints the same data as key=value.
- **N2:** the `HEALTH` verb (`grctl health` exits 1 when not ok) and the watchdog wiring above.
- **N5:** `--warmup=N` sets the number of throwaway dispatches before client jobs; default 3, 0 disables. `STATUS.warmup_done` reports progress.

## Evidence

`make test` runs `tests/test_install.sh`: install, verify, then a tampered file must fail verify, then a reinstall must keep `/etc/default`, then uninstall must leave only `/etc/default`. It also runs `tests/test_notify_daemon.py`: `READY=1` must precede any `WATCHDOG=1`; a healthy daemon pings about 11 times per second at `WATCHDOG_USEC=200ms`; in FAULT it pings 0 times; then it sends `STOPPING=1` and exits with status 4. Running the unit on the rig: **not done**.
