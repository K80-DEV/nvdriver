/* SPDX-License-Identifier: MIT */
/* Offline simulator for struct gr_hw_view. It owns fake frames, consumes GPFIFO entries at
 * each doorbell, decodes and checks the 12-word window and the QMD it points at, and lands the
 * payload in the completion slot after a configurable latency. It verifies the daemon's
 * discipline (one bell per batch after the last push, no slot aliasing, no stale window) but
 * says nothing about GPU timing or hardware encodings: those are the spine's. */
#ifndef GR_SIM_H
#define GR_SIM_H
#include "gr_hw.h"

#include <stdint.h>

#define GR_SIM_PENDING_MAX 64u

struct gr_sim_fault {
    uint64_t drop_nth;   /* 1-based job ordinal whose completion never lands (0 = none) */
    uint64_t late_nth;   /* 1-based job ordinal that lands only after late_us */
    uint64_t late_us;
    uint64_t drop_every; /* drop every Nth job (0 = none) */
};

struct gr_sim_stats {
    uint64_t bells, empty_bells, entries, jobs, landed, dropped;
    uint64_t bad_window, bad_qmd, bad_entry, alias, max_batch;
    uint64_t bell_k[GR_K_MAX + 1]; /* bells by number of entries they released */
};

struct gr_sim {
    struct gr_hw_view view;
    uint8_t *mem; /* one allocation for all frames */
    uint32_t get;  /* consumer side of the ring */
    uint64_t now_us, lat_us, jitter_us;
    struct { uint64_t due_us; uint32_t slot; uint32_t pay; int used; } pend[GR_SIM_PENDING_MAX];
    struct gr_sim_fault fault;
    struct gr_sim_stats st;
    uint32_t rng;
};

/* Frame layout follows probe74 (VA 0x120000000 + n * 64 KiB). */
int gr_sim_init(struct gr_sim *s, uint64_t lat_us, uint64_t jitter_us);
void gr_sim_fini(struct gr_sim *s);
/* Land due completions (called through view.sync by the engine, or directly by tests). */
void gr_sim_advance(struct gr_sim *s, uint64_t now_us);
#endif
