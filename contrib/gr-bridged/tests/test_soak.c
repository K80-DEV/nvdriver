// SPDX-License-Identifier: MIT
/* M4 (offline, virtual clock): 5000 continuous dispatches at K=2 with random latency. No
 * cumulative drift: every job lands byte-exact, the ticket table and queue return to empty,
 * slot ranges wrap many times without aliasing, and detection latency of the last 500 jobs
 * matches the first 500 within one grain. */
#include "../lib/gr_engine.h"
#include "../lib/gr_sim.h"
#include "gr_test.h"

#include <stdio.h>
#include <stdlib.h>

static struct gr_sim S;
static struct gr_engine E;

static int cmpu(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

int main(void)
{
    enum { N = 5000, W = 500 };
    static uint32_t lat[N];
    struct gr_engine_cfg c;
    uint64_t now = 1000000;
    uint32_t i, first, exact = 0;
    struct gr_reap_rep r;
    gr_sim_init(&S, 30000, 40000);
    gr_engine_cfg_defaults(&c);
    c.warmup = 3;
    c.poll_ms = 25;
    CHECK_EQ(gr_engine_init(&E, &c, &S.view, now), 0);
    for (i = 0; i < N; i += 2) {
        uint32_t pay = 0x6d000001u ^ (i << 3), j;
        CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, pay, 2, &first), GR_RC_OK);
        for (;;) {
            int w = gr_engine_wait_ms(&E, now);
            if (w < 0)
                break;
            now += (uint64_t)w * 1000 + 1;
            gr_engine_tick(&E, now);
        }
        for (j = 0; j < 2; j++) {
            CHECK_EQ(gr_engine_reap(&E, 1, first + j, &r), GR_RC_OK);
            if (r.state == GR_T_DONE && r.payload == (pay | 1u))
                exact++;
            lat[i + j] = r.latency_us;
        }
        now += 777;
    }
    qsort(lat, W, sizeof lat[0], cmpu);
    qsort(lat + N - W, W, sizeof lat[0], cmpu);
    printf("soak5000: exact=%u lost=%llu p50 first=%u last=%u us bells=%llu qmd_wraps=%llu comp_wraps=%llu\n", exact,
           (unsigned long long)E.lost, lat[W / 2], lat[N - W + W / 2], (unsigned long long)S.st.bells,
           (unsigned long long)(E.batches * 2 / c.qmd_count), (unsigned long long)(E.batches * 2 / c.comp_count));
    CHECK_EQ(exact, N);
    CHECK_EQ(E.lost + E.short_batches + E.get_mismatch + E.rawmiss, 0);
    CHECK_EQ(E.tickets.live, 0);
    CHECK_EQ(E.q_len, 0);
    CHECK_EQ(E.estate, GR_E_RUN);
    CHECK_EQ(S.st.alias + S.st.bad_window + S.st.bad_qmd + S.st.bad_entry + S.st.empty_bells, 0);
    CHECK_EQ(gr_hw_get(&S.view), gr_hw_put(&S.view));
    CHECK((lat[W / 2] > lat[N - W + W / 2] ? lat[W / 2] - lat[N - W + W / 2] : lat[N - W + W / 2] - lat[W / 2]) <=
          c.poll_ms * 1000u + 1000u); /* detection is quantised to the grain; +1 ms tick slack */
    gr_sim_fini(&S);
    TEST_DONE("test_soak");
}
