// SPDX-License-Identifier: MIT
/* M3 (offline, virtual clock): detection latency is bounded by true latency + one poll grain,
 * the number of polls per job is about latency / grain, and an idle engine asks to sleep
 * indefinitely (no busy-spin), including when the ring is full. */
#include "../lib/gr_engine.h"
#include "../lib/gr_sim.h"
#include "gr_test.h"

#include <stdio.h>

static struct gr_sim S;
static struct gr_engine E;

int main(void)
{
    static const uint32_t grains[] = {100, 50, 25, 10};
    unsigned gi, j;
    for (gi = 0; gi < 4; gi++) {
        struct gr_engine_cfg c;
        uint64_t now = 1000000, lat_us = 37000; /* deliberately not a multiple of any grain */
        uint32_t first, maxdet = 0, mindet = 0xffffffffu;
        struct gr_reap_rep r;
        gr_sim_init(&S, lat_us, 0);
        gr_engine_cfg_defaults(&c);
        c.max_k = 1;
        c.warmup = 0;
        c.poll_ms = grains[gi];
        CHECK_EQ(gr_engine_init(&E, &c, &S.view, now), 0);
        CHECK_EQ(gr_engine_wait_ms(&E, now), -1); /* idle before any work */
        for (j = 0; j < 20; j++) {
            unsigned steps = 0;
            CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 0x100 + (j << 4), 1, &first), GR_RC_OK);
            for (;;) {
                int w = gr_engine_wait_ms(&E, now);
                if (w < 0)
                    break;
                CHECK(w == 0 || w <= (int)c.poll_ms); /* sleeps at most one grain, never 1-ms spins */
                now += (uint64_t)w * 1000;
                gr_engine_tick(&E, now);
                steps++;
                if (steps > 10000)
                    break;
            }
            CHECK_EQ(gr_engine_reap(&E, 1, first, &r), GR_RC_OK);
            CHECK_EQ(r.state, GR_T_DONE);
            if (r.latency_us > maxdet) maxdet = r.latency_us;
            if (r.latency_us < mindet) mindet = r.latency_us;
            now += 3333; /* clients arrive off-grid */
        }
        printf("poll_ms=%u true_lat_ms=%.1f detected_ms min=%.1f max=%.1f polls/job=%.1f\n", c.poll_ms,
               lat_us / 1000.0, mindet / 1000.0, maxdet / 1000.0, (double)E.polls / 20.0);
        CHECK(mindet >= lat_us);
        CHECK(maxdet <= lat_us + c.poll_ms * 1000u);
        CHECK(E.polls <= 20u * (lat_us / (c.poll_ms * 1000u) + 2u));
        CHECK_EQ(gr_engine_wait_ms(&E, now), -1); /* idle again */
        gr_sim_fini(&S);
    }
    /* requests between polls (the server ticks after every packet) do not add reads */
    {
        struct gr_engine_cfg c;
        uint64_t now = 1000000, polls0;
        uint32_t first;
        unsigned i;
        gr_sim_init(&S, 80000, 0);
        gr_engine_cfg_defaults(&c);
        c.max_k = 1;
        c.warmup = 0;
        c.poll_ms = 25;
        CHECK_EQ(gr_engine_init(&E, &c, &S.view, now), 0);
        CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 0x10, 1, &first), GR_RC_OK);
        gr_engine_tick(&E, now); /* bell */
        polls0 = E.polls;
        for (i = 0; i < 1000; i++)
            gr_engine_tick(&E, now + 20 * i); /* 1000 ticks inside the first 20 ms */
        CHECK_EQ(E.polls, polls0);
        gr_engine_tick(&E, now + 25000);
        CHECK_EQ(E.polls, polls0 + 1);
        gr_sim_fini(&S);
    }
    /* full ring with work queued: back off by one grain instead of spinning */
    {
        struct gr_engine_cfg c;
        uint64_t now = 1000000;
        uint32_t first;
        gr_sim_init(&S, 1000, 0);
        gr_engine_cfg_defaults(&c);
        c.max_k = 1;
        c.warmup = 0;
        CHECK_EQ(gr_engine_init(&E, &c, &S.view, now), 0);
        S.view.userd[S.view.gp_put_off / 4] = (gr_hw_get(&S.view) + 63) & 63; /* stalled consumer */
        CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 0x10, 1, &first), GR_RC_OK);
        gr_engine_tick(&E, now);
        CHECK_EQ(E.b.n, 0);
        CHECK_EQ(gr_engine_wait_ms(&E, now), (int)c.poll_ms);
        gr_sim_fini(&S);
    }
    TEST_DONE("test_poll");
}
