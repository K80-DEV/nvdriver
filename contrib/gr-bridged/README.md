# gr-bridged (contrib)

gr-bridged is a resident GR compute bridge for `nvidia_rs.ko`. It is userspace only and does not change the driver.

The **spine** is the certified `rmapi_probe74.c`, kept verbatim and sha-checked, plus a small `GR_PARK` patch. It brings up a compute channel on a Turing GPU through the RM API nodes, validates it (the PD1 arms), and then parks. While parked, the **engine** serves jobs over a SEQPACKET control socket. The engine is a single-owner dispatch loop with arm-C batching, tickets, explicit LOST and a census-based error taxonomy.

| Doc | Item |
|---|---|
| [docs/PROTOCOL.md](docs/PROTOCOL.md) | v2 control plane: SUBMIT / REAP / STATUS / DRAIN / HEALTH (M1, N2) |
| [docs/SPINE.md](docs/SPINE.md) | the GR_PARK hook on probe74 (hardware backend, **untested on hardware**) |
| [docs/BATCHING.md](docs/BATCHING.md) | arm-C batches, K≤4, one bell, K=1 fallback (M2) |
| [docs/POLL.md](docs/POLL.md) | completion poll grain (M3) |
| [docs/SOAK.md](docs/SOAK.md) | N>150 soak (M4) |
| [docs/WORKERS.md](docs/WORKERS.md) | W logical workers, page budgets (M5) |
| [docs/M6-WEDGE.md](docs/M6-WEDGE.md) | the wedge at fd close: root cause, restart-without-reboot harness (M6) |
| `lib/gr_taxonomy.[ch]` | error taxonomy (M7) |
| [docs/PACKAGING.md](docs/PACKAGING.md) | install/verify/uninstall, systemd unit, telemetry, hardening (M12, N1, N5, N9) |

`make test` runs every offline test against the simulator (`lib/gr_sim.c`). The simulator checks the daemon's discipline (window words, slot use, one bell per batch), but it says nothing about GPU timing or hardware encodings. Every hardware claim in these docs is labelled run or not run. In this tree, none has been run.

Safety: this code opens GPU nodes only through `gr-spine` on the rig. The rules in the top-level `AGENTS.md` §2 apply to every hardware step: health checks first, a `timeout` on every command, no resets, no reboots by an agent.
