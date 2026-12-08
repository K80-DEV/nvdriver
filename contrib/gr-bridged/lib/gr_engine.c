// SPDX-License-Identifier: MIT
#include "gr_engine.h"

#include <stdlib.h>
#include <string.h>

#define WARM_PAYLOAD 0x57a00001u

void gr_engine_cfg_defaults(struct gr_engine_cfg *c)
{
    memset(c, 0, sizeof *c);
    c->max_k = 2; /* K=2 is the silicon-certified batch (probe74 arm C, 20/20); K=4 is offline-only */
    c->poll_ms = GR_POLL_MS_DEFAULT;
    c->watch_ms = 12000; /* probe74: 120 passes x 100 ms */
    c->grace_ms = 8000;  /* probe70 grace */
    c->warmup = 3;
    c->qmd_first = 60;   /* probe74 arm C used slots 60..119; 0..59 belong to the earlier arms */
    c->qmd_count = 60;   /* slots 60..119: the extent probe74 wrote (4 KiB alloc, FINDINGS S8) */
    c->comp_first = 0;
    c->comp_count = 512; /* VA_COMP9 + 8 * (k & 511) */
    c->win_first = 1024; /* VA_PB3 + 1024 + 512 * mm */
    c->win_stride = GR_WIN_STRIDE_TESTED;
    c->win_frames = 2;
    c->fallback_batches = 16;
}

const char *gr_engine_cfg_check(const struct gr_engine_cfg *c, const struct gr_hw_view *v)
{
    uint64_t arena;
    if (c->max_k < 1 || c->max_k > GR_K_MAX)
        return "max_k must be 1..4";
    if (c->poll_ms < GR_POLL_MS_MIN || c->poll_ms > GR_POLL_MS_MAX)
        return "poll_ms must be 1..1000";
    if (c->watch_ms < c->poll_ms)
        return "watch_ms below poll_ms";
    if (c->win_stride < GR_WIN_FLOOR || c->win_stride % 4)
        return "window stride below the 256-byte floor";
    if (c->win_frames < 2)
        return "need >= 2 rotation frames";
    arena = (uint64_t)c->win_frames * c->max_k * c->win_stride;
    if (c->win_first % 4 || c->win_first + arena > v->pb_bytes)
        return "window arena does not fit the pushbuffer frame";
    if (c->qmd_count < (uint64_t)c->max_k * c->win_frames ||
        (uint64_t)(c->qmd_first + c->qmd_count) * GR_QMD_BYTES > v->qmd_bytes)
        return "QMD slot range invalid";
    if (c->comp_count < (uint64_t)c->max_k * c->win_frames ||
        (uint64_t)(c->comp_first + c->comp_count) * GR_COMP_BYTES > v->comp_bytes)
        return "completion slot range invalid";
    if (v->ring_entries < 2 || (v->ring_entries & (v->ring_entries - 1)) || v->ring_entries <= c->max_k)
        return "ring size invalid";
    return NULL;
}

int gr_engine_init(struct gr_engine *e, const struct gr_engine_cfg *cfg, const struct gr_hw_view *v, uint64_t now_us)
{
    memset(e, 0, sizeof *e);
    if (gr_engine_cfg_check(cfg, v))
        return -1;
    e->cfg = *cfg;
    e->v = v;
    gr_tickets_init(&e->tickets);
    e->warm_left = cfg->warmup;
    e->estate = cfg->warmup ? GR_E_STARTING : GR_E_RUN;
    e->t_start_us = e->t_progress_us = now_us;
    return 0;
}

static int q_push(struct gr_engine *e, uint32_t id)
{
    if (e->q_len == GR_QUEUE_CAP)
        return -1;
    e->q[(e->q_head + e->q_len) % GR_QUEUE_CAP] = id;
    e->q_len++;
    return 0;
}

static uint32_t q_pop(struct gr_engine *e)
{
    uint32_t id = e->q[e->q_head];
    e->q_head = (e->q_head + 1) % GR_QUEUE_CAP;
    e->q_len--;
    return id;
}

int gr_engine_submit(struct gr_engine *e, uint32_t owner, uint32_t kind, uint32_t payload, uint32_t count, uint32_t *first)
{
    uint32_t i;
    if (kind != GR_KIND_PROBE)
        return GR_RC_BAD_KIND;
    if (count < 1 || count > GR_SUBMIT_MAX_COUNT)
        return GR_RC_BAD_MSG;
    if (e->estate == GR_E_FAULT)
        return GR_RC_FAULT;
    if (e->estate == GR_E_DRAINING || e->estate == GR_E_DRAINED)
        return GR_RC_DRAINING;
    if (e->q_len + count > GR_QUEUE_CAP || e->tickets.live + count > GR_TICKETS_CAP)
        return GR_RC_BUSY;
    /* all-or-nothing: make sure every slot the batch of tickets lands in is free */
    for (i = 0; i < count; i++) {
        uint32_t id = e->tickets.next + i;
        if (id < e->tickets.next) /* wrapped past 0: ids skip 0 */
            id++;
        if (e->tickets.t[id % GR_TICKETS_CAP].id != 0)
            return GR_RC_BUSY;
    }
    for (i = 0; i < count; i++) {
        struct gr_ticket *t = gr_ticket_issue(&e->tickets, owner, payload);
        if (!t || q_push(e, t->id))
            return GR_RC_BUSY; /* unreachable after the checks above */
        if (i == 0)
            *first = t->id;
        e->submitted++;
    }
    return GR_RC_OK;
}

static void fill_rep(const struct gr_ticket *t, struct gr_reap_rep *rep)
{
    memset(rep, 0, sizeof *rep);
    rep->ticket = t->id;
    rep->state = t->state;
    rep->comp_va = t->comp_va;
    rep->comp_slot = t->comp_slot;
    rep->qmd_slot = t->qmd_slot;
    rep->payload = t->got;
    rep->status = t->status;
    rep->flags = t->flags;
    if (t->state == GR_T_DONE && t->t_done_us >= t->t_bell_us) {
        uint64_t l = t->t_done_us - t->t_bell_us;
        rep->latency_us = l > 0xffffffffu ? 0xffffffffu : (uint32_t)l;
    }
}

int gr_engine_reap(struct gr_engine *e, uint32_t owner, uint32_t ticket, struct gr_reap_rep *rep)
{
    struct gr_ticket *t = gr_ticket_find(&e->tickets, ticket);
    if (!t || t->owner == 0 || t->owner != owner) {
        memset(rep, 0, sizeof *rep);
        rep->ticket = ticket;
        return GR_RC_NO_TICKET;
    }
    fill_rep(t, rep);
    if (t->state == GR_T_DONE || t->state == GR_T_LOST)
        gr_ticket_release(&e->tickets, t);
    return GR_RC_OK;
}

static void mark_lost(struct gr_engine *e, struct gr_ticket *t, uint32_t status)
{
    t->state = GR_T_LOST;
    t->status = status;
    e->lost++;
    gr_tally_add(&e->tally, gr_classify_status(GR_OP_DISPATCH, 0, status));
    if (t->owner == 0)
        gr_ticket_release(&e->tickets, t);
}

static void abort_queue(struct gr_engine *e)
{
    while (e->q_len) {
        struct gr_ticket *t = gr_ticket_find(&e->tickets, q_pop(e));
        if (t)
            mark_lost(e, t, GR_ST_ABORTED);
    }
}

void gr_engine_drain(struct gr_engine *e, uint32_t flags, struct gr_drain_rep *rep)
{
    uint32_t dropped = e->q_len;
    if (e->estate != GR_E_FAULT && e->estate != GR_E_DRAINED)
        e->estate = GR_E_DRAINING;
    if (flags & GR_DRAIN_F_FORCE)
        abort_queue(e);
    else
        dropped = 0;
    if (e->estate == GR_E_DRAINING && e->q_len == 0 && e->b.n == 0 && e->warm_left == 0)
        e->estate = GR_E_DRAINED;
    rep->estate = e->estate;
    rep->queued = e->q_len;
    rep->inflight = e->b.n;
    rep->dropped = dropped;
}

void gr_engine_drop_owner(struct gr_engine *e, uint32_t owner)
{
    gr_tickets_drop_owner(&e->tickets, owner);
}

static int cmp_u32(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

void gr_engine_status(const struct gr_engine *e, uint64_t now_us, struct gr_status_rep *r)
{
    uint32_t i, n = e->lat_n < GR_LAT_RING ? e->lat_n : GR_LAT_RING, unreaped = 0;
    memset(r, 0, sizeof *r);
    r->estate = e->estate;
    r->max_k = e->cfg.max_k;
    r->poll_ms = e->cfg.poll_ms;
    r->workers = 1;
    r->queued = e->q_len;
    r->inflight = e->b.n;
    for (i = 0; i < GR_TICKETS_CAP; i++)
        if (e->tickets.t[i].id && e->tickets.t[i].owner &&
            (e->tickets.t[i].state == GR_T_DONE || e->tickets.t[i].state == GR_T_LOST))
            unreaped++;
    r->unreaped = unreaped;
    r->submitted = e->submitted;
    r->completed = e->completed;
    r->lost = e->lost;
    r->rawmiss = e->rawmiss;
    r->batches = e->batches;
    r->bells = e->bells;
    r->alert_none = e->tally.none;
    r->alert_alert = e->tally.alert;
    r->alert_escalate = e->tally.escalate;
    for (i = 0; i <= GR_DISP_UNKNOWN; i++)
        r->disp[i] = e->tally.by_disp[i];
    if (n) {
        /* fixed scratch: the engine is single-owner and single-threaded, and a heap buffer
         * that grows with the sample count shows up as RSS drift in the M4 soak */
        static uint32_t sorted[GR_LAT_RING];
        memcpy(sorted, e->lat, n * sizeof sorted[0]);
        qsort(sorted, n, sizeof sorted[0], cmp_u32);
        r->lat_p50_us = sorted[(n - 1) / 2];
        r->lat_p99_us = sorted[(uint64_t)(n - 1) * 99 / 100];
    }
    r->lat_max_us = e->lat_max;
    r->warmup_done = e->cfg.warmup - e->warm_left;
    r->uptime_ms = (now_us - e->t_start_us) / 1000;
    r->short_batches = e->short_batches;
    r->get_mismatch = e->get_mismatch;
    r->fallback_left = e->fallback_left;
}

void gr_engine_health(const struct gr_engine *e, uint64_t now_us, struct gr_health_rep *r)
{
    uint64_t limit_us = ((uint64_t)e->cfg.watch_ms + e->cfg.grace_ms) * 1000 + 1000000;
    memset(r, 0, sizeof *r);
    r->estate = e->estate;
    r->since_progress_ms = (now_us - e->t_progress_us) / 1000;
    r->escalations = e->tally.escalate;
    r->ok = e->estate != GR_E_FAULT && (e->b.n == 0 || now_us - e->t_progress_us <= limit_us);
}

static void record_latency(struct gr_engine *e, uint32_t us)
{
    e->lat[e->lat_n % GR_LAT_RING] = us;
    e->lat_n++;
    if (us > e->lat_max)
        e->lat_max = us;
}

static void finish_member(struct gr_engine *e, struct gr_ticket *t, uint64_t now_us, int late)
{
    t->state = GR_T_DONE;
    t->got = t->payload;
    t->t_done_us = now_us;
    if (late) {
        t->flags |= GR_REAP_F_RAWMISS;
        e->rawmiss++;
    }
    e->completed++;
    e->t_progress_us = now_us;
    record_latency(e, (uint32_t)(now_us - t->t_bell_us > 0xffffffffu ? 0xffffffffu : now_us - t->t_bell_us));
    gr_tally_add(&e->tally, gr_classify_status(GR_OP_DISPATCH, 0, 0));
    if (t->owner == 0)
        gr_ticket_release(&e->tickets, t);
}

/* Poll every unfinished member. Returns the number still outstanding. */
static unsigned poll_batch(struct gr_engine *e, uint64_t now_us, int late)
{
    unsigned i, left = 0;
    if (e->v->sync)
        e->v->sync(e->v->ctx, now_us);
    __sync_synchronize();
    for (i = 0; i < e->b.n; i++) {
        struct gr_ticket *t;
        if (e->b.fin[i])
            continue;
        t = gr_ticket_find(&e->tickets, e->b.id[i]);
        if (!t || t->state != GR_T_INFLIGHT) { /* released while in flight (cannot happen) */
            e->b.fin[i] = 1;
            continue;
        }
        if (gr_hw_read_comp(e->v, t->comp_slot) == (uint64_t)t->payload) {
            e->b.fin[i] = 1;
            finish_member(e, t, now_us, late);
            if (late)
                e->b.qd_err = 1;
        } else {
            left++;
        }
    }
    e->b.t_last_poll_us = now_us;
    e->polls++;
    return left;
}

static void end_batch(struct gr_engine *e, unsigned missing)
{
    uint32_t get_delta = (gr_hw_get(e->v) - e->b.get_pre) & (e->v->ring_entries - 1);
    if (get_delta != e->b.n)
        e->get_mismatch++; /* probe74 GETDELTA == need */
    if (missing || get_delta != e->b.n || e->b.qd_err) {
        e->short_batches++;
        if (e->b.n > 1)
            e->fallback_left = e->cfg.fallback_batches;
    }
    e->b.n = 0;
}

static unsigned batch_size(const struct gr_engine *e)
{
    unsigned k = e->cfg.max_k;
    if (e->fallback_left)
        k = 1;
    if (k > e->q_len)
        k = e->q_len;
    return k;
}

static int start_batch(struct gr_engine *e, uint64_t now_us)
{
    struct gr_member m[GR_K_MAX];
    struct gr_ticket *t[GR_K_MAX];
    unsigned n, i;
    uint32_t frame;
    if (e->warm_left) {
        /* warm-up: internal K=1 throwaway dispatches before any client job (N5) */
        t[0] = gr_ticket_issue(&e->tickets, 0, WARM_PAYLOAD ^ (e->warm_left << 8));
        if (!t[0])
            return 0;
        t[0]->flags |= GR_REAP_F_WARMUP;
        n = 1;
    } else {
        n = batch_size(e);
        if (!n)
            return 0;
        for (i = 0; i < n; i++)
            t[i] = gr_ticket_find(&e->tickets, e->q[(e->q_head + i) % GR_QUEUE_CAP]);
    }
    if (gr_hw_ring_free(e->v) < n) {
        e->publish_stalled = 1;
        goto undo;
    }
    frame = e->win_next % e->cfg.win_frames;
    for (i = 0; i < n; i++) {
        m[i].win_off = e->cfg.win_first + (frame * e->cfg.max_k + i) * e->cfg.win_stride;
        m[i].qmd_slot = e->cfg.qmd_first + (e->qmd_next + i) % e->cfg.qmd_count;
        m[i].comp_slot = e->cfg.comp_first + (e->comp_next + i) % e->cfg.comp_count;
        m[i].payload = t[i]->payload;
    }
    if (e->v->sync)
        e->v->sync(e->v->ctx, now_us);
    e->b.get_pre = gr_hw_get(e->v);
    if (gr_hw_publish(e->v, m, n)) {
        e->publish_stalled = 1;
        goto undo;
    }
    e->publish_stalled = 0;
    e->win_next++;
    e->qmd_next = (e->qmd_next + n) % e->cfg.qmd_count;
    e->comp_next = (e->comp_next + n) % e->cfg.comp_count;
    if (e->warm_left)
        e->warm_left--;
    else
        for (i = 0; i < n; i++)
            q_pop(e);
    if (e->fallback_left && n == 1)
        e->fallback_left--;
    for (i = 0; i < n; i++) {
        t[i]->state = GR_T_INFLIGHT;
        t[i]->comp_slot = m[i].comp_slot;
        t[i]->qmd_slot = m[i].qmd_slot;
        t[i]->comp_va = gr_hw_comp_va(e->v, m[i].comp_slot);
        t[i]->t_bell_us = now_us;
        e->b.id[i] = t[i]->id;
        e->b.fin[i] = 0;
    }
    e->b.n = n;
    e->b.qd_err = 0;
    e->b.t_bell_us = e->b.t_last_poll_us = now_us;
    e->batches++;
    e->bells++;
    return 1;
undo:
    if (e->warm_left)
        gr_ticket_release(&e->tickets, t[0]);
    return 0;
}

int gr_engine_tick(struct gr_engine *e, uint64_t now_us)
{
    int changed = 0;
    e->ticks++;
    if (e->b.n) {
        uint64_t since = now_us - e->b.t_bell_us;
        uint64_t watch = (uint64_t)e->cfg.watch_ms * 1000, grace = (uint64_t)e->cfg.grace_ms * 1000;
        uint64_t grain = (uint64_t)e->cfg.poll_ms * 1000;
        unsigned left;
        /* the grain is a promise: requests arriving between polls do not trigger extra reads */
        if (now_us - e->b.t_last_poll_us < grain && since < watch + grace)
            goto dispatch;
        left = poll_batch(e, now_us, since > watch);
        if (left == 0) {
            end_batch(e, 0);
            changed = 1;
        } else if (since >= watch + grace) {
            unsigned i;
            /* RAWMISS: one last raw read of every slot before declaring LOST */
            left = poll_batch(e, now_us, 1);
            for (i = 0; i < e->b.n; i++) {
                struct gr_ticket *t;
                if (e->b.fin[i])
                    continue;
                t = gr_ticket_find(&e->tickets, e->b.id[i]);
                if (t)
                    mark_lost(e, t, GR_ST_TIMEOUT);
            }
            end_batch(e, left);
            if (left) {
                e->estate = GR_E_FAULT; /* TIMEOUT escalates: stop dispatching, keep serving STATUS */
                abort_queue(e);
                e->warm_left = 0;
            }
            changed = 1;
        }
    }
dispatch:
    if (!e->b.n && e->estate != GR_E_FAULT && e->estate != GR_E_DRAINED)
        changed |= start_batch(e, now_us);
    if (e->estate == GR_E_STARTING && e->warm_left == 0 && e->b.n == 0) {
        e->estate = GR_E_RUN;
        changed = 1;
    }
    if (e->estate == GR_E_DRAINING && e->q_len == 0 && e->b.n == 0 && e->warm_left == 0) {
        e->estate = GR_E_DRAINED;
        changed = 1;
    }
    if (!e->b.n && e->q_len == 0)
        e->t_progress_us = now_us;
    return changed;
}

int gr_engine_wait_ms(const struct gr_engine *e, uint64_t now_us)
{
    uint64_t due, poll = (uint64_t)e->cfg.poll_ms * 1000;
    if (e->b.n) {
        due = e->b.t_last_poll_us + poll;
        return due <= now_us ? 0 : (int)((due - now_us + 999) / 1000);
    }
    if (e->estate == GR_E_FAULT || e->estate == GR_E_DRAINED)
        return -1;
    if (e->q_len || e->warm_left)
        return e->publish_stalled ? (int)e->cfg.poll_ms : 0; /* never spin on a full ring */
    return -1;
}
