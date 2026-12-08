# Multi-worker concurrency (M5)

`--workers=W` (1..8). A worker is a **logical submitter** with private sub-arenas on the one parked channel. The engine splits the arenas evenly:

- QMD slots: 60 / W each;
- completion slots: 512 / W each;
- window arena: `win_frames * max_k * 512` bytes each, consecutive in PB3.

Each worker has its own FIFO. The scheduler forms each group from a single worker and publishes one group per bell, choosing workers round-robin, with one group in flight on the channel at a time. Ring discipline is therefore exactly the serialized single-owner discipline that silicon certified. Workers add isolation and fairness, not parallelism on the GPU. `SUBMIT.flags` bits 0..7 pick a worker (`worker + 1`); 0 means `client id % W`.

This is FINDINGS S12. The backlog says "W workers on one channel", while the r13 ring spec §5 says multi-worker rules are untested and pools were private per channel. The implementation follows the tested single-channel shape. The channel-per-worker model exists only in the planner, as a design.

## Budgets (`lib/gr_budget.c`, `grbudget`)

The caps are taken from the replacement driver's own admission code (upstream `kernel-open/nvidia/rmapi_node.c`):

- sysmem: `live_gpus × 256 MiB`, lifted to `totalram/2` when runtime engines are on and that is larger;
- per-file total: `ram − ram/8`;
- 128 channels per TSG;
- CHIDs: bounded by BAR0 `0x2008`, which the caller passes in (`--chid-count`). The daemon cannot read BAR0.

The spine's own sysmem footprint is 14 × 64 KiB = 896 KiB (probe74's 14 class-0x3e objects). The shared-channel model adds none per worker. The planner refuses a configuration before anything is opened when:

- windows overflow PB3;
- a worker gets fewer than `max_k × win_frames` QMD or completion slots, for example W=8 at K=4;
- sysmem, the file total, channels or CHIDs exceed their caps.

## Evidence (offline, `test_workers`)

W ∈ {2, 4} × K ∈ {1, 2, 4}, 50 groups per worker:

- all completions byte-exact (100–800 per case);
- bells = 50·W + 3 warm-up, so the ring stays serialized;
- slot ranges of different workers are disjoint, with 0 aliasing;
- round-robin order 0,1,2,3,0,1,2,3;
- sysmem 896 KiB against a 256 MiB cap.

Hardware: not run. On the rig, start with `GR_OPTS="--workers=2"`, then run `accept_batch.sh` from two `grctl` clients at once.
