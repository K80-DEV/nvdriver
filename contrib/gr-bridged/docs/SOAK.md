# N>150 soak (M4)

`tools/soak.sh [-s SOCK] [-p DAEMON_PID] [--dmesg] TOTAL CHUNK K` runs continuous dispatches through a live daemon in chunks. Each job's payload is checked exactly; the in-flight group is fenced by the engine (`__sync_synchronize` + `sfence` on hardware, after every store group). After each chunk it records STATUS, the daemon's RSS and fd count, and, with `--dmesg`, the new kernel-log lines, which it classifies with `grclassify` (M7).

A run passes only if all of these hold:

- every job is DONE with its exact payload;
- `lost`, `short_batches` and `get_mismatch` do not move;
- the engine state stays `run`;
- the fd count is constant;
- RSS does not grow after the midpoint;
- the chunk p50 stays within one poll grain (+1 ms) of the first chunk;
- the kernel-log delta has no alert or escalate lines.

The RSS baseline is taken at the midpoint because the first pass through the 1,024-entry ticket table faults pages in once. Measured on grd-sim, that is +8 kB, flat after about 1,500 jobs.

## Evidence

- Offline, virtual clock (`test_soak`): 5,000 dispatches at K=2 with 30–70 ms random latency. All 5,000 were byte-exact, with 0 lost, short or GET mismatches. The ticket table and queue return to empty and GP_GET equals GP_PUT. QMD slots wrapped 83 times and completion slots 9 times, with 0 aliasing. The p50 of the last 500 jobs is within one grain of the first 500.
- Offline, real daemon (`tests/soak_drift.sh`): 4,000 dispatches through grd-sim in 10 chunks. RSS went from 1960 kB to 1968 kB at the midpoint and stayed at 1968 kB to the end; the fd count was 5 throughout. The kernel log is **not** checked offline.

## Hardware runbook (not run in this session)

```sh
pid=$(cat /run/gr-bridged/engine.lock)
sudo sh tools/soak.sh -p "$pid" --dmesg 400 50 2   # >= 200 dispatches; K=2 certified shape
```

Run it with `kernel.panic_on_oops=1` armed, a root shell held open, and HANDOFF updated first. "No wedge before teardown" is shown by estate staying `run` and HEALTH `ok=1` through the last chunk. The teardown wedge itself is M6.
