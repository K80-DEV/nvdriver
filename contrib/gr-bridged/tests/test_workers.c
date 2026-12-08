// SPDX-License-Identifier: MIT
/* M5 (offline): W=2 and W=4 workers on one channel. Byte-exact completions, private and
 * disjoint sub-arenas, serialized ring (one group per bell, one bell in flight), round-robin
 * fairness, and budgets respected (planner and engine config agree). */
#include "../lib/gr_budget.h"
#include "../lib/gr_engine.h"
#include "../lib/gr_sim.h"
#include "gr_test.h"

#include <stdio.h>
#include <string.h>

static struct gr_sim S;
static struct gr_engine E;

static void run(uint64_t *now)
{
    unsigned i;
    for (i = 0; i < 1000000; i++) {
        int w = gr_engine_wait_ms(&E, *now);
        if (w < 0)
            return;
        *now += (uint64_t)w * 1000 + 1;
        gr_engine_tick(&E, *now);
    }
}

int main(void)
{
    static const uint32_t Ws[2] = {2, 4};
    unsigned wi_, k;
    for (wi_ = 0; wi_ < 2; wi_++) {
        uint32_t W = Ws[wi_];
        for (k = 1; k <= 4; k *= 2) {
            struct gr_engine_cfg c;
            struct gr_budget_in bi;
            struct gr_budget_out bo;
            uint64_t now = 1000000;
            uint32_t first[8][50], w, j, i, exact = 0;
            struct gr_reap_rep r;
            uint32_t seen_q[8][2], seen_c[8][2];
            gr_sim_init(&S, 4000, 3000);
            gr_engine_cfg_defaults(&c);
            c.workers = W;
            c.max_k = k;
            c.warmup = 3;
            c.poll_ms = 2;
            /* the planner and the engine must agree on what fits */
            memset(&bi, 0, sizeof bi);
            bi.totalram_bytes = 8ull << 30;
            bi.live_gpus = 1;
            bi.workers = W;
            bi.max_k = k;
            bi.win_frames = c.win_frames;
            bi.win_stride = c.win_stride;
            bi.qmd_count = c.qmd_count;
            bi.comp_count = c.comp_count;
            bi.win_first = c.win_first;
            bi.pb_bytes = S.view.pb_bytes;
            bi.chid_count = 4096;
            gr_budget_plan(&bi, &bo);
            CHECK(bo.ok);
            CHECK(bo.sysmem_bytes <= bo.sysmem_cap);
            CHECK_EQ(bo.channels, 1);
            CHECK(gr_engine_cfg_check(&c, &S.view) == NULL);
            CHECK_EQ(gr_engine_init(&E, &c, &S.view, now), 0);
            /* each worker submits 50 groups of k, interleaved */
            for (j = 0; j < 50; j++)
                for (w = 0; w < W; w++)
                    CHECK_EQ(gr_engine_submit_w(&E, 1, w, GR_KIND_PROBE, (w << 24) | (j << 8) | (k << 4), k,
                                                &first[w][j]), GR_RC_OK);
            run(&now);
            for (w = 0; w < W; w++) {
                seen_q[w][0] = seen_c[w][0] = 0xffffffffu;
                seen_q[w][1] = seen_c[w][1] = 0;
                for (j = 0; j < 50; j++)
                    for (i = 0; i < k; i++) {
                        uint32_t pay = ((w << 24) | (j << 8) | (k << 4)) | 1u;
                        CHECK_EQ(gr_engine_reap(&E, 1, first[w][j] + i, &r), GR_RC_OK);
                        if (r.state == GR_T_DONE && r.payload == pay)
                            exact++;
                        if (r.qmd_slot < seen_q[w][0]) seen_q[w][0] = r.qmd_slot;
                        if (r.qmd_slot > seen_q[w][1]) seen_q[w][1] = r.qmd_slot;
                        if (r.comp_slot < seen_c[w][0]) seen_c[w][0] = r.comp_slot;
                        if (r.comp_slot > seen_c[w][1]) seen_c[w][1] = r.comp_slot;
                    }
                CHECK_EQ(E.w[w].completed, 50 * k + (w == 0 ? 3 : 0)); /* warm-up rides worker 0 */
                CHECK_EQ(E.w[w].bells, w == 0 ? 50 + 3 : 50); /* warm-up rides worker 0 */
            }
            /* private sub-arenas: slot ranges of different workers never overlap */
            for (w = 1; w < W; w++) {
                CHECK(seen_q[w][0] > seen_q[w - 1][1]);
                CHECK(seen_c[w][0] > seen_c[w - 1][1]);
                CHECK(E.w[w].win_first >= E.w[w - 1].win_first + c.win_frames * k * c.win_stride);
            }
            printf("W=%u K=%u: exact=%u/%u bells=%llu max_batch=%llu alias=%llu sysmem=%llu/%llu window_bytes=%u\n", W,
                   k, exact, W * 50 * k, (unsigned long long)S.st.bells, (unsigned long long)S.st.max_batch,
                   (unsigned long long)S.st.alias, (unsigned long long)bo.sysmem_bytes,
                   (unsigned long long)bo.sysmem_cap, bo.window_bytes);
            CHECK_EQ(exact, W * 50 * k);
            CHECK_EQ(S.st.bells, W * 50 + 3);       /* serialized: one group per bell */
            CHECK(S.st.max_batch <= k);              /* a group never mixes workers beyond K */
            CHECK_EQ(S.st.alias + S.st.bad_window + S.st.bad_qmd + S.st.empty_bells, 0);
            gr_sim_fini(&S);
        }
    }
    /* round-robin fairness: with W=4 all queued, consecutive bells rotate workers */
    {
        struct gr_engine_cfg c;
        uint64_t now = 1000000;
        uint32_t f, w, order[8], n = 0;
        gr_sim_init(&S, 1000, 0);
        gr_engine_cfg_defaults(&c);
        c.workers = 4;
        c.warmup = 0;
        c.max_k = 1;
        CHECK_EQ(gr_engine_init(&E, &c, &S.view, now), 0);
        for (w = 0; w < 4; w++)
            CHECK_EQ(gr_engine_submit_w(&E, 1, w, GR_KIND_PROBE, w, 2, &f), GR_RC_OK);
        while (n < 8 && now < 10000000) {
            uint64_t b0 = E.batches;
            gr_engine_tick(&E, now);
            if (E.batches != b0)
                order[n++] = E.b.worker;
            now += 10000;
        }
        CHECK_EQ(n, 8);
        for (w = 0; w < 8; w++)
            CHECK_EQ(order[w], w % 4);
        CHECK_EQ(gr_engine_submit_w(&E, 1, 4, GR_KIND_PROBE, 0, 1, &f), GR_RC_BAD_MSG);
        gr_sim_fini(&S);
    }
    /* budgets: rules fire */
    {
        struct gr_budget_in bi;
        struct gr_budget_out bo;
        memset(&bi, 0, sizeof bi);
        bi.totalram_bytes = 64ull << 20; /* tiny host */
        bi.live_gpus = 1;
        bi.workers = 4;
        bi.max_k = 4;
        bi.win_frames = 2;
        bi.win_stride = 512;
        bi.qmd_count = 60;
        bi.comp_count = 512;
        bi.win_first = 1024;
        bi.pb_bytes = 0x10000;
        gr_budget_plan(&bi, &bo);
        CHECK(bo.ok); /* 896 KiB fits 256 MiB; total cap 56 MiB */
        CHECK_EQ(bo.sysmem_bytes, 14 * 0x10000);
        CHECK_EQ(bo.total_cap, (64ull << 20) - (8ull << 20));
        bi.file_bytes = 60ull << 20;
        gr_budget_plan(&bi, &bo);
        CHECK(!bo.ok && strstr(bo.why, "ram - ram/8"));
        bi.file_bytes = 0;
        bi.other_sysmem_bytes = 256ull << 20;
        gr_budget_plan(&bi, &bo);
        CHECK(!bo.ok && strstr(bo.why, "sysmem"));
        bi.runtime_engines = 1;
        bi.totalram_bytes = 4ull << 30; /* totalram/2 = 2 GiB > 256 MiB lifts the cap */
        gr_budget_plan(&bi, &bo);
        CHECK(bo.ok);
        CHECK_EQ(bo.sysmem_cap, 2ull << 30);
        bi.other_sysmem_bytes = 0;
        bi.workers = 8;
        gr_budget_plan(&bi, &bo);
        CHECK(!bo.ok && strstr(bo.why, "QMD")); /* 60/8 = 7 < K*frames = 8 */
        bi.workers = 4;
        bi.model = GR_MODEL_CHANNEL_PER_WORKER;
        bi.chid_count = 8;
        bi.chids_in_use = 6;
        gr_budget_plan(&bi, &bo);
        CHECK(!bo.ok && strstr(bo.why, "CHID"));
        bi.chids_in_use = 0;
        gr_budget_plan(&bi, &bo);
        CHECK(bo.ok);
        CHECK_EQ(bo.sysmem_bytes, (14 + 3 * 3) * 0x10000);
        bi.workers = 200;
        bi.chid_count = 0;
        gr_budget_plan(&bi, &bo);
        CHECK(!bo.ok && strstr(bo.why, "128"));
    }
    TEST_DONE("test_workers");
}
