# The GR_PARK spine (hardware backend)

`spine/rmapi_probe74.c` is the certified probe74 source, byte for byte (`sha256 3ddd2333…`, checked on every build). `spine/gr_park.patch` adds `#ifdef GR_PARK_SPINE` hunks, and nothing else changes:

1. **Preflight, at the top of `main()`:** with `GR_PARK=1`, take the engine lock before the control node or any GPU node is opened. If another owner holds it, exit 75.
2. **Fence helper:** `__sync_synchronize(); sfence();`, the pair probe74 uses after every store group.
3. **Kernel code path:** `gr_spine_code_bin()` (`$GR_CODE_BIN`, default `/opt/gr-bridged/spine/native_hello_sm70.bin`) instead of the hardcoded `/tmp/native_hello_sm70.bin`, following the /opt-not-/tmp deploy rule in ledger §89 (added in the packaging branch).
4. **Park, after the round-68 ARMS verdict:** only when the verdict is PD1 (all 60 arms landed), hand the live channel-3 mappings to `gr_spine_park()`. That runs the v2 engine and socket until DRAINED or SIGTERM, then returns into probe74's normal free chain. Any other verdict prints `PARK refused` and tears down as before.

The engine writes through `gp_entry_kernel()` and `write_qmd()` from probe74 itself, passed as function pointers. The window words are probe74's `W74_FULL` words. No hardware encoding is re-derived in `lib/`.

The memory handed over matches probe74's VA map (base `0x120000000`, 64 KiB frames):

| View field | probe74 | Note |
|---|---|---|
| `pb` | `mpb3` / `VA_PB3` (frame 6) | windows at `1024 + 512*m` (+ rotation frames) |
| `ring` | `mring3` (frame 7) | 64 entries, `& 63` |
| `userd` | `mud3` | GP_GET `0x88`, GP_PUT `0x8c` |
| `bell` | `mwin + 0x90` | value `chid3` |
| `qmd` | `mqmd` / `VA_QMD` (frame 15) | slots 60..119 only: the alloc is 4 KiB and probe74 wrote up to slot 119 (FINDINGS S8) |
| `comp` | `mcomp9` / `VA_COMP9` (frame 18) | 512 slots of 8 bytes |

**Status: UNTESTED ON HARDWARE.** `make spine` builds `gr-spine` and also builds the unpatched probe to show the hook is inert. Nothing here has run on a GPU. The v1.1 park that the ledger certified (§89) was `rmapi_probe75.c`, which is not in the review bundle; this hook was rewritten against probe74 from the round-69 design. Before first use on the rig: run the probe unparked once (expect PD1), then `GR_PARK=1`, then `grctl status`, then `grctl soak 10`, then `grctl drain`, then SIGTERM. Today the teardown that follows is expected to wedge (M6).
