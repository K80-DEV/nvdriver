// SPDX-License-Identifier: MIT
/* M2 acceptance (offline): arm-C batching K in {1,2,4}, 3 x 50 cycles each, byte-exact
 * completions, one bell per batch after the last push, per-group GET delta == need, no slot
 * aliasing across slot-range wrap, K=1 fallback on a short group, and window words identical
 * to probe74's W74_FULL for the arm-C members it ran. */
#include "../lib/gr_engine.h"
#include "../lib/gr_sim.h"
#include "gr_test.h"

#include <string.h>

static struct gr_sim S;
static struct gr_engine E;
static uint64_t now;

static void setup(uint32_t k, uint32_t warmup)
{
    struct gr_engine_cfg c;
    gr_sim_fini(&S);
    gr_sim_init(&S, 3000, 2000);
    gr_engine_cfg_defaults(&c);
    c.max_k = k;
    c.warmup = warmup;
    c.poll_ms = 5;
    c.watch_ms = 200;
    c.grace_ms = 100;
    now = 5000000;
    CHECK_EQ(gr_engine_init(&E, &c, &S.view, now), 0);
}

static void run(void)
{
    unsigned i;
    for (i = 0; i < 100000; i++) {
        int w = gr_engine_wait_ms(&E, now);
        if (w < 0)
            return;
        now += (uint64_t)w * 1000 + 1;
        gr_engine_tick(&E, now);
    }
}

/* probe74 rmapi_probe74.c, round-68 block: W74_FULL, verbatim except for the base pointer. */
static void w74_full(uint32_t *mpb3, uint64_t base, uint32_t pkk, int kk, uint64_t VA_COMP9, uint64_t VA_QMD)
{
    volatile uint32_t *bpP = (volatile uint32_t *)((uint8_t *)mpb3 + (base));
    bpP[0] = 0x20012000u; bpP[1] = 0xC5C0u; bpP[2] = 0x20050017u;
    { uint64_t sa = VA_COMP9 + 8ull * (uint64_t)((kk)&511); bpP[3] = (uint32_t)(sa & 0xffffffffull); bpP[4] = (uint32_t)((sa >> 32) & 0xffffffffull); }
    bpP[5] = (pkk); bpP[6] = 0u; bpP[7] = 0x01100001u;
    bpP[8] = 0x200120ADu; bpP[9] = (uint32_t)((VA_QMD + 256ull * (60 + (kk))) >> 8);
    bpP[10] = 0x200120AFu; bpP[11] = 3u;
}

static uint64_t gp_va[16];
static uint32_t gp_dw[16];
static int gp_priv[16], gp_n;
static int rec_gp(uint64_t va, uint32_t dwords, int priv, uint64_t *out)
{
    if (gp_n < 16) {
        gp_va[gp_n] = va;
        gp_dw[gp_n] = dwords;
        gp_priv[gp_n] = priv;
    }
    gp_n++;
    *out = va | ((uint64_t)dwords << 40) | ((uint64_t)(priv ? 1 : 0) << 63);
    return 0;
}

int main(void)
{
    static const uint32_t ks[3] = {1, 2, 4};
    unsigned ki, rep, cyc, i;
    uint32_t first;
    struct gr_reap_rep r;

    /* 1. window words: identical to probe74 for every arm-C member it ran (k = 40..59, G = 2) */
    {
        static uint32_t ref[0x10000 / 4];
        int k;
        gr_sim_init(&S, 1000, 0);
        for (k = 40; k < 60; k++) {
            int mm = (k - 40) & 1;
            uint32_t pk = (0x12345678u ^ 0x66000000u ^ ((uint32_t)k * 0x00C33007u)) | 1u;
            struct gr_member m = {1024u + 512u * (uint32_t)mm, 60u + (uint32_t)k, (uint32_t)k & 511u, pk};
            memset(ref, 0, sizeof ref);
            w74_full(ref, 1024 + (size_t)mm * 512, pk, k, S.view.va_comp, S.view.va_qmd);
            gr_hw_write_window(&S.view, &m);
            CHECK(memcmp((const void *)((const uint8_t *)S.view.pb + m.win_off), (const uint8_t *)ref + m.win_off,
                         GR_WIN_WORDS * 4) == 0);
        }
    }

    /* 2. publish: one bell after the last push, entries point at each window, ring-full refuses */
    {
        struct gr_member m[4];
        uint32_t put0;
        S.view.gp_entry = rec_gp;
        for (i = 0; i < 4; i++) {
            m[i].win_off = 1024 + 512 * i;
            m[i].qmd_slot = 60 + i;
            m[i].comp_slot = i;
            m[i].payload = 0x1001 + 2 * i;
        }
        put0 = gr_hw_put(&S.view);
        gp_n = 0;
        CHECK_EQ(gr_hw_publish(&S.view, m, 4), 0);
        CHECK_EQ(S.st.bells, 1);
        CHECK_EQ(S.st.bell_k[4], 1);
        CHECK_EQ(gr_hw_put(&S.view), (put0 + 4) & 63);
        CHECK_EQ(gp_n, 4);
        for (i = 0; i < 4; i++) {
            CHECK_EQ(gp_va[i], S.view.va_pb + 1024 + 512 * i);
            CHECK_EQ(gp_dw[i], 12);
            CHECK_EQ(gp_priv[i], 1);
        }
        /* duplicate slot or window closer than the 256-byte floor: refused, nothing written */
        m[1].comp_slot = m[0].comp_slot;
        CHECK_EQ(gr_hw_publish(&S.view, m, 2), -1);
        m[1].comp_slot = 1;
        m[1].win_off = m[0].win_off + 128;
        CHECK_EQ(gr_hw_publish(&S.view, m, 2), -1);
        m[1].win_off = 1024 + 512;
        CHECK_EQ(gr_hw_publish(&S.view, m, 5), -1);
        CHECK_EQ(S.st.bells, 1);
        /* ring nearly full (consumer stalled): refused before any write */
        S.view.userd[S.view.gp_put_off / 4] = (gr_hw_get(&S.view) + 62) & 63;
        CHECK_EQ(gr_hw_ring_free(&S.view), 1);
        put0 = gr_hw_put(&S.view);
        CHECK_EQ(gr_hw_publish(&S.view, m, 2), -1);
        CHECK_EQ(gr_hw_put(&S.view), put0);
        S.view.gp_entry = NULL;
    }

    /* 3. acceptance: 3 x 50 batched cycles x K in {1,2,4} */
    for (ki = 0; ki < 3; ki++) {
        uint32_t k = ks[ki];
        for (rep = 0; rep < 3; rep++) {
            unsigned long exact = 0;
            setup(k, 0);
            for (cyc = 0; cyc < 50; cyc++) {
                uint32_t pay = 0x40000001u ^ (k << 24) ^ (rep << 20) ^ (cyc << 8);
                CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, pay, k, &first), GR_RC_OK);
                run();
                for (i = 0; i < k; i++) {
                    CHECK_EQ(gr_engine_reap(&E, 1, first + i, &r), GR_RC_OK);
                    if (r.state == GR_T_DONE && r.payload == (pay | 1u) &&
                        gr_hw_read_comp(&S.view, r.comp_slot) == (uint64_t)(pay | 1u))
                        exact++;
                }
            }
            printf("K=%u rep=%u: exact=%lu/%u bells=%llu bell_k[K]=%llu get_mismatch=%llu short=%llu alias=%llu\n",
                   k, rep, exact, 50 * k, (unsigned long long)S.st.bells, (unsigned long long)S.st.bell_k[k],
                   (unsigned long long)E.get_mismatch, (unsigned long long)E.short_batches,
                   (unsigned long long)S.st.alias);
            CHECK_EQ(exact, 50 * k);
            CHECK_EQ(S.st.bells, 50);        /* one bell per batch */
            CHECK_EQ(S.st.bell_k[k], 50);    /* every bell released exactly K entries */
            CHECK_EQ(E.get_mismatch, 0);     /* per-group GET delta == need */
            CHECK_EQ(E.short_batches, 0);
            CHECK_EQ(S.st.alias + S.st.bad_window + S.st.bad_qmd + S.st.bad_entry + S.st.empty_bells, 0);
        }
    }

    /* 4. a queue deeper than K is cut into K-sized bells; the tail is a smaller bell */
    setup(4, 0);
    CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 0x10, 10, &first), GR_RC_OK);
    run();
    CHECK_EQ(S.st.bells, 3);
    CHECK_EQ(S.st.bell_k[4], 2);
    CHECK_EQ(S.st.bell_k[2], 1);

    /* 5. slot ranges wrap many times (QMD 60 slots, comp 512) with K=3 without aliasing */
    {
        struct gr_engine_cfg c;
        gr_sim_fini(&S);
        gr_sim_init(&S, 1000, 500);
        gr_engine_cfg_defaults(&c);
        c.max_k = 3;
        c.warmup = 0;
        c.poll_ms = 1;
        CHECK_EQ(gr_engine_init(&E, &c, &S.view, now), 0);
        for (cyc = 0; cyc < 400; cyc++) {
            CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, cyc << 4, 3, &first), GR_RC_OK);
            run();
            for (i = 0; i < 3; i++) {
                CHECK_EQ(gr_engine_reap(&E, 1, first + i, &r), GR_RC_OK);
                CHECK_EQ(r.state, GR_T_DONE);
                CHECK(r.qmd_slot >= 60 && r.qmd_slot < 120);
            }
        }
        CHECK_EQ(S.st.alias + S.st.bad_qmd + S.st.bad_window, 0);
        CHECK_EQ(E.completed, 1200);
    }

    /* 6. QD error: a late member in a K=2 group (RAWMISS) drops the engine to K=1 for
     *    fallback_batches bells, then K returns */
    setup(2, 0);
    S.fault.late_nth = 2;
    S.fault.late_us = 250000;
    CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 0x20, 2, &first), GR_RC_OK);
    run();
    CHECK_EQ(E.rawmiss, 1);
    CHECK_EQ(E.fallback_left, E.cfg.fallback_batches);
    CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 0x30, 2 * 16, &first), GR_RC_OK);
    run();
    CHECK_EQ(S.st.bell_k[1], 16); /* 16 fallback bells at K=1 ... */
    CHECK_EQ(S.st.bell_k[2], 1 + 8); /* ... then K=2 again for the rest */
    CHECK_EQ(E.fallback_left, 0);
    CHECK_EQ(E.estate, GR_E_RUN);

    /* 7. window arena rotation: consecutive bells never reuse the same window bytes */
    setup(2, 0);
    {
        uint32_t last_off = 0xffffffffu;
        for (cyc = 0; cyc < 6; cyc++) {
            uint32_t frame = E.w[0].win_next % E.cfg.win_frames;
            uint32_t off = E.cfg.win_first + frame * E.cfg.max_k * E.cfg.win_stride;
            CHECK(off != last_off);
            last_off = off;
            CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 0x40 + (cyc << 4), 2, &first), GR_RC_OK);
            run();
        }
        CHECK_EQ(E.w[0].win_next, 6);
    }
    gr_sim_fini(&S);
    TEST_DONE("test_batch");
}
