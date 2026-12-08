// SPDX-License-Identifier: MIT
#include "gr_sim.h"

#include <stdlib.h>
#include <string.h>

#define F64K 0x10000u
#define VA_BASE 0x120000000ull
#define SIM_QMD_MAGIC 0x51d0c0deu
/* Frame indices from probe74's VA map. */
enum { FR_PB3 = 6, FR_RING3 = 7, FR_USERD3 = 8, FR_CODE = 12, FR_CST = 13, FR_OUT = 14, FR_QMD = 15, FR_COMP9 = 18, FR_BELL = 19, FR_N = 20 };

/* Simulator encodings: chosen to differ from the hardware ones on purpose. */
static int sim_gp_entry(uint64_t va, uint32_t dwords, int priv, uint64_t *out)
{
    if ((va & 3) || !dwords || va >> 40 || dwords > 0xfff)
        return -1;
    *out = va | ((uint64_t)dwords << 40) | ((uint64_t)(priv ? 1 : 0) << 63);
    return 0;
}

static void sim_write_qmd(uint32_t *w, uint64_t code, uint64_t cst, uint64_t out, uint64_t comp, uint32_t pay)
{
    memset(w, 0, 256);
    w[0] = SIM_QMD_MAGIC;
    w[1] = (uint32_t)comp;
    w[2] = (uint32_t)(comp >> 32);
    w[3] = pay;
    w[4] = (uint32_t)code;
    w[5] = (uint32_t)cst;
    w[6] = (uint32_t)out;
}

static void sim_after_bell(void *ctx);
static void sim_sync(void *ctx, uint64_t now_us) { gr_sim_advance(ctx, now_us); }

int gr_sim_init(struct gr_sim *s, uint64_t lat_us, uint64_t jitter_us)
{
    struct gr_hw_view *v = &s->view;
    memset(s, 0, sizeof *s);
    s->mem = calloc(FR_N, F64K);
    if (!s->mem)
        return -1;
    s->lat_us = lat_us;
    s->jitter_us = jitter_us;
    s->rng = 0x9e3779b9u;
    v->pb = (volatile uint32_t *)(s->mem + FR_PB3 * F64K);
    v->va_pb = VA_BASE + FR_PB3 * (uint64_t)F64K;
    v->pb_bytes = F64K;
    v->ring = (volatile uint64_t *)(s->mem + FR_RING3 * F64K);
    v->ring_entries = 64;
    v->userd = (volatile uint32_t *)(s->mem + FR_USERD3 * F64K);
    v->gp_get_off = 0x88;
    v->gp_put_off = 0x8c;
    v->bell = (volatile uint32_t *)(s->mem + FR_BELL * F64K + 0x90);
    v->chid = 10;
    v->qmd = s->mem + FR_QMD * F64K;
    v->va_qmd = VA_BASE + FR_QMD * (uint64_t)F64K;
    v->qmd_bytes = F64K;
    v->comp = s->mem + FR_COMP9 * F64K;
    v->va_comp = VA_BASE + FR_COMP9 * (uint64_t)F64K;
    v->comp_bytes = 4096; /* 512 slots: probe74 indexes VA_COMP9 + 8 * (k & 511) */
    v->va_code = VA_BASE + FR_CODE * (uint64_t)F64K;
    v->va_cst = VA_BASE + FR_CST * (uint64_t)F64K;
    v->va_out = VA_BASE + FR_OUT * (uint64_t)F64K;
    v->gr_class = 0xC5C0;
    v->gp_entry = sim_gp_entry;
    v->write_qmd = sim_write_qmd;
    v->fence = NULL;
    v->after_bell = sim_after_bell;
    v->sync = sim_sync;
    v->ctx = s;
    return 0;
}

void gr_sim_fini(struct gr_sim *s)
{
    free(s->mem);
    s->mem = NULL;
}

static uint32_t rnd(struct gr_sim *s)
{
    s->rng ^= s->rng << 13;
    s->rng ^= s->rng >> 17;
    s->rng ^= s->rng << 5;
    return s->rng;
}

static int in_frame(uint64_t va, uint64_t base, uint64_t bytes, uint64_t need)
{
    return va >= base && va + need <= base + bytes;
}

/* Decode one GPFIFO entry the way the GPU would consume it; returns 0 and schedules the job. */
static int consume(struct gr_sim *s, uint64_t e, unsigned *jobs_in_bell)
{
    struct gr_hw_view *v = &s->view;
    uint64_t va = e & ((1ull << 40) - 1);
    uint32_t dw = (uint32_t)((e >> 40) & 0xfff);
    const uint32_t *w;
    uint64_t sa, qa;
    const uint32_t *q;
    uint32_t slot;
    unsigned i;
    s->st.entries++;
    if (dw != GR_WIN_WORDS || !in_frame(va, v->va_pb, v->pb_bytes, dw * 4ull)) {
        s->st.bad_entry++;
        return -1;
    }
    w = (const uint32_t *)((const uint8_t *)v->pb + (va - v->va_pb));
    sa = w[3] | ((uint64_t)w[4] << 32);
    qa = (uint64_t)w[9] << 8;
    if (w[0] != 0x20012000u || w[1] != v->gr_class || w[2] != 0x20050017u || w[6] != 0 ||
        w[7] != 0x01100001u || w[8] != 0x200120ADu || w[10] != 0x200120AFu || w[11] != 3u ||
        !in_frame(sa, v->va_comp, v->comp_bytes, 8) || ((sa - v->va_comp) & 7) ||
        !in_frame(qa, v->va_qmd, v->qmd_bytes, GR_QMD_BYTES)) {
        s->st.bad_window++;
        return -1;
    }
    q = (const uint32_t *)(v->qmd + (qa - v->va_qmd));
    if (q[0] != SIM_QMD_MAGIC || (q[1] | ((uint64_t)q[2] << 32)) != sa || q[3] != w[5]) {
        s->st.bad_qmd++; /* window and QMD disagree: a stale or aliased slot */
        return -1;
    }
    slot = (uint32_t)((sa - v->va_comp) / 8);
    for (i = 0; i < GR_SIM_PENDING_MAX; i++)
        if (s->pend[i].used && s->pend[i].slot == slot)
            s->st.alias++; /* two in-flight jobs share a completion slot */
    s->st.jobs++;
    (*jobs_in_bell)++;
    if ((s->fault.drop_nth && s->st.jobs == s->fault.drop_nth) ||
        (s->fault.drop_every && s->st.jobs % s->fault.drop_every == 0)) {
        s->st.dropped++;
        return 0;
    }
    for (i = 0; i < GR_SIM_PENDING_MAX; i++) {
        if (!s->pend[i].used) {
            uint64_t lat = s->lat_us + (s->jitter_us ? rnd(s) % (s->jitter_us + 1) : 0);
            if (s->fault.late_nth && s->st.jobs == s->fault.late_nth)
                lat = s->fault.late_us;
            s->pend[i].used = 1;
            s->pend[i].slot = slot;
            s->pend[i].pay = w[5];
            s->pend[i].due_us = s->now_us + lat;
            return 0;
        }
    }
    s->st.dropped++;
    return 0;
}

static void sim_after_bell(void *ctx)
{
    struct gr_sim *s = ctx;
    struct gr_hw_view *v = &s->view;
    uint32_t mask = v->ring_entries - 1;
    uint32_t put = v->userd[v->gp_put_off / 4] & mask;
    unsigned jobs = 0;
    s->st.bells++;
    if (*v->bell != v->chid)
        s->st.bad_entry++;
    if (s->get == put)
        s->st.empty_bells++;
    while (s->get != put) {
        consume(s, v->ring[s->get], &jobs);
        s->get = (s->get + 1) & mask;
    }
    v->userd[v->gp_get_off / 4] = s->get;
    if (jobs > s->st.max_batch)
        s->st.max_batch = jobs;
    s->st.bell_k[jobs <= GR_K_MAX ? jobs : 0]++;
}

void gr_sim_advance(struct gr_sim *s, uint64_t now_us)
{
    unsigned i;
    if (now_us > s->now_us)
        s->now_us = now_us;
    for (i = 0; i < GR_SIM_PENDING_MAX; i++) {
        if (s->pend[i].used && s->pend[i].due_us <= s->now_us) {
            *(volatile uint64_t *)(s->view.comp + 8ull * s->pend[i].slot) = s->pend[i].pay;
            s->pend[i].used = 0;
            s->st.landed++;
        }
    }
}
