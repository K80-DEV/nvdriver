# Batched execution (M2)

The engine forms groups of up to `max_k` (1..4) queued jobs and publishes them arm-C style, following probe74 `CBATCH`. Each member gets:

1. **A completion slot.** It is zeroed first, so a previous job's payload can never read as done (FINDINGS S11). This is a deviation from probe74, which relied on unique payloads and a cleared page.
2. **A private QMD** at `VA_QMD + 256*slot`, written with probe74's `write_qmd`. Slots rotate through 60..119.
3. **A full-refresh 12-word window** at `VA_PB3 + win_first + (frame*max_k + m)*512`. The words are probe74 `W74_FULL` exactly; `tests/test_batch.c` compares them against the macro body for k=40..59.
4. **A GPFIFO entry** from probe74's `gp_entry_kernel(window, 12, priv=1)`, written clear-then-store at `PUT & 63`, followed by `PUT+1`.

After the last member, the engine rings **one doorbell** (`chid3` to window+0x90).

- **Rotation.** Windows alternate between `win_frames` (≥2) frames, so consecutive groups never rewrite the same window bytes. QMD slots wrap modulo 60 and completion slots modulo 512, which is the "arena-rotation wrap" in the constraints.
- **Watch.** All K members are polled every `poll_ms`. A member that lands after `watch_ms` but within `grace_ms` is DONE+RAWMISS. One that never lands is LOST/TIMEOUT, which escalates and puts the engine in FAULT.
- **QD error and fallback.** A short group (late member, missing member, or GP_GET delta not equal to members, the probe74 `GETDELTA` check) sets `fallback_left = 16`. The next 16 bells run at K=1, then K returns.
- **Default `max_k = 2`.** K=2 is the batch certified on silicon (probe74 `C-batchK2=20/20`). K=4 is exercised only offline and needs `--max-k=4` and operator approval on hardware.

Acceptance (offline): `make test`, which includes `test_batch` (3×50 cycles × K∈{1,2,4}, byte-exact, bells=50, `bell_k[K]=50`, GET delta = need, no aliasing) and `tools/accept_batch.sh` through the socket. The hardware run is `tools/accept_batch.sh 1 2` on the parked spine: **not run** (no rig in this session).
