/* SPDX-License-Identifier: MIT */
/* Single-owner dispatch engine: FIFO queue -> batches -> arm-C publish -> poll -> tickets.
 * One batch in flight per channel (the shape certified on silicon). Time is passed in by the
 * caller (microseconds, monotonic) so tests can run on a virtual clock. */
#ifndef GR_ENGINE_H
#define GR_ENGINE_H
#include "gr_hw.h"
#include "gr_proto.h"
#include "gr_taxonomy.h"
#include "gr_tickets.h"

#include <stdint.h>

#define GR_QUEUE_CAP 1024u   /* per worker */
#define GR_WORKERS_MAX 8u
#define GR_LAT_RING 1024u
/* Poll grain (M3): default 50 ms, target <= 25 ms on hardware. Each poll is a handful of
 * uncached 8-byte reads, so the grain costs wake-ups, not bus traffic; an idle engine does
 * not poll at all (gr_engine_wait_ms() returns -1 and the server sleeps in poll()). */
#define GR_POLL_MS_DEFAULT 50u
#define GR_POLL_MS_MIN 1u
#define GR_POLL_MS_MAX 1000u

struct gr_engine_cfg {
    uint32_t max_k;     /* members per bell, 1..4 */
    uint32_t poll_ms;   /* completion poll grain while a batch is in flight */
    uint32_t watch_ms;  /* normal detection window after the bell */
    uint32_t grace_ms;  /* extra window; completions seen here are flagged RAWMISS */
    uint32_t warmup;    /* throwaway K=1 dispatches before client jobs (N5) */
    uint32_t qmd_first, qmd_count;   /* QMD slots the engine may rotate through */
    uint32_t comp_first, comp_count; /* completion slots */
    uint32_t win_first, win_stride;  /* window arena in the pushbuffer frame */
    uint32_t win_frames;             /* arena rotation depth (>= 2) */
    uint32_t fallback_batches;       /* after a K>1 batch misses, run this many at K=1 */
    uint32_t workers;                /* M5: logical submitters with private sub-arenas, 1..8 */
};

/* One worker = a private slice of the QMD slots, completion slots and window arena, plus its
 * own FIFO. All workers share the one channel; groups are formed from one worker at a time
 * and published one group per bell, round-robin, so ring discipline stays serial. */
struct gr_worker {
    uint32_t q[GR_QUEUE_CAP];
    uint32_t head, len;
    uint32_t qmd_first, qmd_count, comp_first, comp_count, win_first;
    uint32_t qmd_next, comp_next, win_next;
    uint64_t submitted, completed, bells;
};

void gr_engine_cfg_defaults(struct gr_engine_cfg *c);
/* Returns NULL when the configuration is valid, else a static reason. */
const char *gr_engine_cfg_check(const struct gr_engine_cfg *c, const struct gr_hw_view *v);

struct gr_engine {
    struct gr_engine_cfg cfg;
    const struct gr_hw_view *v;
    struct gr_tickets tickets;
    struct gr_worker w[GR_WORKERS_MAX];
    uint32_t q_len; /* all workers */
    uint32_t rr;    /* next worker to consider */
    struct {
        unsigned n;
        uint32_t id[GR_K_MAX];
        int fin[GR_K_MAX];
        uint64_t t_bell_us, t_last_poll_us;
        uint32_t get_pre;
        uint32_t worker;
        int qd_err; /* a member was late (RAWMISS) or missing: queue-depth error */
    } b;
    uint32_t estate;
    uint32_t warm_left, fallback_left;
    int publish_stalled; /* last start_batch could not publish (ring full): back off, do not spin */
    uint64_t ticks, polls;
    uint64_t t_start_us, t_progress_us;
    struct gr_tally tally;
    uint64_t submitted, completed, lost, rawmiss, batches, bells, short_batches, get_mismatch;
    uint32_t lat[GR_LAT_RING];
    uint32_t lat_n;
    uint32_t lat_max;
};

int gr_engine_init(struct gr_engine *e, const struct gr_engine_cfg *cfg, const struct gr_hw_view *v, uint64_t now_us);
/* Queue count jobs on worker `worker` (0..workers-1; GR_WORKER_AUTO = owner % workers).
 * On GR_RC_OK *first is the first ticket. All-or-nothing. */
#define GR_WORKER_AUTO 0xffffffffu
int gr_engine_submit_w(struct gr_engine *e, uint32_t owner, uint32_t worker, uint32_t kind, uint32_t payload,
                       uint32_t count, uint32_t *first);
int gr_engine_submit(struct gr_engine *e, uint32_t owner, uint32_t kind, uint32_t payload, uint32_t count, uint32_t *first);
/* GR_RC_OK with rep filled; DONE/LOST tickets are released by the reap that reports them.
 * Only the submitting client may reap a ticket; anyone else gets GR_RC_NO_TICKET. */
int gr_engine_reap(struct gr_engine *e, uint32_t owner, uint32_t ticket, struct gr_reap_rep *rep);
void gr_engine_drain(struct gr_engine *e, uint32_t flags, struct gr_drain_rep *rep);
void gr_engine_status(const struct gr_engine *e, uint64_t now_us, struct gr_status_rep *rep);
void gr_engine_health(const struct gr_engine *e, uint64_t now_us, struct gr_health_rep *rep);
void gr_engine_drop_owner(struct gr_engine *e, uint32_t owner);
/* Advance: poll the in-flight batch, finish it, start the next. Returns 1 if anything changed. */
int gr_engine_tick(struct gr_engine *e, uint64_t now_us);
/* How long the caller may sleep (ms): -1 = until a request arrives, 0 = call tick again now. */
int gr_engine_wait_ms(const struct gr_engine *e, uint64_t now_us);
#endif
