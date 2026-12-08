# gr-bridged v2 control protocol

Transport: `AF_UNIX`, `SOCK_SEQPACKET`, default `/run/gr-bridged/control.sock`, mode `0660`.
SEQPACKET keeps message boundaries, so one packet is one request, and each request gets one reply in request order. The v1.1 ledger (§89) already required SEQPACKET-only clients; the v1 wrapper's `SOCK_STREAM` is retired (FINDINGS S1).

Every packet starts with `struct gr_hdr` (16 bytes): `magic "GRB2"`, `version 2`, `verb`, `seq` (echoed), `rc`, `len`. A reply's verb is `verb | 0x8000`. Integers are host-endian because the socket never leaves the host. The maximum packet size is 512 bytes.

| Verb | Request | Reply payload |
|---|---|---|
| `SUBMIT` (1) | `{kind, payload_ref, count, flags}` | `{first_ticket, count, queued}` |
| `REAP` (2) | `{ticket, flags}` | `{ticket, state, comp_va, comp_slot, qmd_slot, payload, latency_us, status, flags}` |
| `STATUS` (3) | none | engine state, counters, taxonomy tally, latency p50/p99/max (N1) |
| `DRAIN` (4) | `{flags}` (`FORCE` = queued jobs become LOST now) | `{estate, queued, inflight, dropped}` |
| `HEALTH` (5) | none | `{ok, estate, since_progress_ms, escalations}` (N2) |

## Rules

- **Tickets** are u32, issued monotonically from 1, and skip 0 on wrap. A ticket stays reapable until the reap that reports DONE or LOST. Only the submitting connection can reap it; any other connection gets `NO_TICKET`. When a client disconnects, its finished tickets are freed and its in-flight tickets are freed when they finish. The table holds 1024 live tickets; a full table answers `BUSY`. `SUBMIT` with `count > 1` is all-or-nothing.
- **LOST is explicit.** A ticket ends as `DONE` or `LOST`, never silently gone:
  - `LOST/TIMEOUT` (`0x7fff0001`): the completion slot did not show the payload within `watch_ms + grace_ms`.
  - `LOST/ABORTED` (`0x7fff0002`): never dispatched, because of a forced DRAIN or an engine FAULT.

  A TIMEOUT escalates (M7), and the engine moves to `FAULT`. In FAULT it stops dispatching, keeps answering STATUS/REAP/HEALTH, and HEALTH reports `ok=0`.
- **RAWMISS:** a completion first seen after `watch_ms` but inside the grace window is `DONE` with flag `RAWMISS`. It is counted, not lost.
- **Unknown verbs** get `UNKNOWN_VERB`, and the connection stays open. **Malformed frames** get a reply rather than a disconnect: short packets, bad magic, a length mismatch, oversize packets (detected with `MSG_TRUNC`) or a short payload get `BAD_MSG`; a wrong version gets `BAD_VERSION`.
- **Kinds:** only `GR_KIND_PROBE` (1) exists. The parked spine has one resident kernel, the certified probe kernel, which writes `payload_ref | 1` to the job's completion slot. The backlog's `payload_ref` is therefore a value here, not a buffer reference. Buffer-carrying kinds need new resident code and are out of scope (FINDINGS S13).
- **Single owner:** the daemon takes `flock(LOCK_EX|LOCK_NB)` on `/run/gr-bridged/engine.lock` before it opens any GPU node. A second instance exits with status 75 and never touches the GPU.

## Client

`grctl [-s SOCK] submit|reap|wait|status|health|drain [--force]|raw VERB|soak N [K]`. Every command prints `key=value` lines.
