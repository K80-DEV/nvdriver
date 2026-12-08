# Completion poll grain (M3)

`--poll-ms=N` (1..1000, default 50; the hardware target is ≤25). While a group is in flight, the engine reads every unfinished member's completion slot once per grain, measured from the bell. Three rules keep the grain honest:

1. **No idle polling.** With nothing in flight and nothing queued, `gr_engine_wait_ms()` returns -1 and the daemon sleeps in `poll()` until a request arrives, waking at most once a minute.
2. **No extra reads.** The server ticks the engine after every packet, but a tick within one grain of the last poll does not read the completion frame. REAP reports the engine's last poll and never reads hardware itself, so a client reaping in a tight loop changes nothing on the bus.
3. **No spin on a full ring.** If a group cannot be published because GP_GET has not advanced, the engine backs off by one grain instead of returning 0.

Detection latency is `true latency` rounded up to the next grain after the bell (`test_poll`: detected ≤ true + grain, polls per job ≈ latency / grain).

## Evidence (simulator, `tools/poll_bench.sh build 100 5`)

The simulated job latency is 37–57 ms (37 ms plus up to 20 ms of jitter). This is **not** a hardware latency; probe74 only bounds it from above (`RESK ms=100.1` at a 100 ms grain).

See `evidence/m3/poll_bench-sim.txt` in the review bundle. At grains of 100, 50 and 25 ms, detection p50 was 100.7, 50.8 and 51.6 ms. Daemon CPU while busy was about 1.2%, most of it from serving the client's 5 ms reap loop. **Daemon CPU while idle was 0.00% over 5 s**, against a backlog limit of 5%.

Hardware: not run. On the rig: `GR_OPTS=--poll-ms=25`, then `poll_bench.sh` pointed at the spine, one grain per daemon start.
