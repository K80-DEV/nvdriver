/* SPDX-License-Identifier: MIT */
/* Page-budget planner for M5. The caps mirror the replacement driver's own admission rules
 * (upstream kernel-open/nvidia/rmapi_node.c, nv_rs_rmapi_memory_max_pages() and
 * nv_rs_rmapi_total_max_pages()):
 *   sysmem cap  = live_gpus * 256 MiB, or totalram/2 when runtime engines are on and larger;
 *   total cap   = ram - ram/8 for everything one file holds (allocations + pinned pages);
 *   channels    <= 128 per TSG (MAX_GROUP_CHANNELS); CHIDs bounded by BAR0 0x2008.
 * The planner is advisory: the driver enforces the caps; this refuses a configuration that
 * would hit them before the daemon opens anything. */
#ifndef GR_BUDGET_H
#define GR_BUDGET_H
#include <stdint.h>

#define GR_FRAME 0x10000ull
#define GR_SYSMEM_PER_GPU (256ull << 20)
#define GR_TSG_CHANNELS_MAX 128u
/* probe74 allocates 14 class-0x3e sysmem objects of 64 KiB (sm, sm2, sm3, hmthdS, sm4, comp9). */
#define GR_SPINE_SYSMEM_FRAMES 14u

enum gr_worker_model {
    GR_MODEL_SHARED_CHANNEL = 0, /* tested shape: W logical workers, one channel (default) */
    GR_MODEL_CHANNEL_PER_WORKER, /* design only: one TSG+channel per worker; never run */
};

struct gr_budget_in {
    uint64_t totalram_bytes;
    uint32_t live_gpus;
    int runtime_engines;
    uint64_t other_sysmem_bytes; /* other clients' sysmem on the same budget, if known */
    uint64_t file_bytes;         /* pinned user pages the daemon's file would also hold */
    uint32_t chid_count;         /* from BAR0 0x2008 (0 = unknown: CHID check skipped) */
    uint32_t chids_in_use;       /* channels other clients already hold, if known */
    uint32_t workers, max_k, win_frames, win_stride;
    uint32_t qmd_count, comp_count, win_first, pb_bytes;
    enum gr_worker_model model;
};

struct gr_budget_out {
    uint64_t sysmem_bytes, sysmem_cap, total_cap;
    uint32_t channels, tsgs, chids_needed;
    uint32_t window_bytes, qmd_per_worker, comp_per_worker;
    int ok;
    const char *why; /* first failed rule, or "ok" */
};

void gr_budget_plan(const struct gr_budget_in *in, struct gr_budget_out *out);
#endif
