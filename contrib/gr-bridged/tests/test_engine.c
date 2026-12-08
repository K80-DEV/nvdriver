// SPDX-License-Identifier: MIT
/* Engine on the simulator with a virtual clock: warm-up, submit/reap, explicit LOST, RAWMISS,
 * DRAIN, ticket wrap, BUSY, owner scoping, idle sleep. */
#include "../lib/gr_engine.h"
#include "../lib/gr_sim.h"
#include "gr_test.h"

#include <stdlib.h>
#include <string.h>

static struct gr_sim S;
static struct gr_engine E;
static uint64_t now;

static void setup(uint32_t warmup, uint64_t lat_us)
{
    struct gr_engine_cfg c;
    gr_sim_fini(&S);
    gr_sim_init(&S, lat_us, 0);
    gr_engine_cfg_defaults(&c);
    c.warmup = warmup;
    c.max_k = 1; /* M1 semantics; batching is covered by test_batch */
    c.poll_ms = 10;
    c.watch_ms = 200;
    c.grace_ms = 100;
    now = 1000000;
    CHECK_EQ(gr_engine_init(&E, &c, &S.view, now), 0);
}

/* Drive the engine like the server loop does, on virtual time. */
static void run(unsigned max_steps)
{
    unsigned i;
    for (i = 0; i < max_steps; i++) {
        int w = gr_engine_wait_ms(&E, now);
        if (w < 0)
            return;
        now += (uint64_t)(w ? w : 0) * 1000 + 1;
        gr_engine_tick(&E, now);
    }
}

static void check_sim_clean(void)
{
    CHECK_EQ(S.st.bad_window, 0);
    CHECK_EQ(S.st.bad_qmd, 0);
    CHECK_EQ(S.st.bad_entry, 0);
    CHECK_EQ(S.st.alias, 0);
    CHECK_EQ(S.st.empty_bells, 0);
}

int main(void)
{
    uint32_t first, i;
    struct gr_reap_rep r;
    struct gr_status_rep st;
    struct gr_drain_rep d;
    struct gr_health_rep h;
    struct gr_engine_cfg c;

    /* config validation */
    gr_sim_init(&S, 1000, 0);
    gr_engine_cfg_defaults(&c);
    CHECK(gr_engine_cfg_check(&c, &S.view) == NULL);
    {   /* defaults must also fit the spine's view (QMD slots 0..119 only) */
        struct gr_hw_view sv = S.view;
        sv.qmd_bytes = 120 * 256;
        CHECK(gr_engine_cfg_check(&c, &sv) == NULL);
        c.qmd_count = 61;
        CHECK(gr_engine_cfg_check(&c, &sv) != NULL);
        c.qmd_count = 60;
    }
    c.win_stride = 128;
    CHECK(gr_engine_cfg_check(&c, &S.view) != NULL); /* below 256-byte floor */
    gr_engine_cfg_defaults(&c);
    c.win_frames = 1;
    CHECK(gr_engine_cfg_check(&c, &S.view) != NULL); /* rotation needs >= 2 frames */
    gr_engine_cfg_defaults(&c);
    c.qmd_count = 400;
    CHECK(gr_engine_cfg_check(&c, &S.view) != NULL); /* past the QMD mapping */

    /* warm-up: 3 internal K=1 dispatches before RUN, invisible to clients */
    setup(3, 2000);
    CHECK_EQ(E.estate, GR_E_STARTING);
    CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 0x1000, 2, &first), GR_RC_OK); /* queued behind warm-up */
    run(10000);
    CHECK_EQ(E.estate, GR_E_RUN);
    CHECK_EQ(S.st.jobs, 5);
    gr_engine_status(&E, now, &st);
    CHECK_EQ(st.warmup_done, 3);
    CHECK_EQ(st.completed, 5);
    CHECK_EQ(first, 1); /* client tickets 1..2; warm-up took 3..5 internally */
    CHECK_EQ(gr_engine_reap(&E, 1, 3, &r), GR_RC_NO_TICKET);
    for (i = 0; i < 2; i++) {
        CHECK_EQ(gr_engine_reap(&E, 1, first + i, &r), GR_RC_OK);
        CHECK_EQ(r.state, GR_T_DONE);
        CHECK_EQ(r.payload, 0x1001);
        CHECK(r.comp_va >= S.view.va_comp && r.comp_va < S.view.va_comp + S.view.comp_bytes);
        CHECK(r.latency_us >= 2000 && r.latency_us <= 2000 + 10000 + 10);
        CHECK_EQ(r.flags & GR_REAP_F_RAWMISS, 0);
    }
    CHECK_EQ(gr_engine_reap(&E, 1, first, &r), GR_RC_NO_TICKET); /* released by the first reap */
    CHECK_EQ(gr_engine_wait_ms(&E, now), -1);                    /* idle: sleep until a request */
    CHECK_EQ(S.st.bells, E.batches);
    check_sim_clean();

    /* owner scoping and unknown kind */
    CHECK_EQ(gr_engine_submit(&E, 2, GR_KIND_PROBE, 0x2000, 1, &first), GR_RC_OK);
    run(1000);
    CHECK_EQ(gr_engine_reap(&E, 3, first, &r), GR_RC_NO_TICKET);
    CHECK_EQ(gr_engine_reap(&E, 2, first, &r), GR_RC_OK);
    CHECK_EQ(gr_engine_submit(&E, 2, 99, 0, 1, &first), GR_RC_BAD_KIND);
    CHECK_EQ(gr_engine_submit(&E, 2, GR_KIND_PROBE, 0, 0, &first), GR_RC_BAD_MSG);
    CHECK_EQ(gr_engine_submit(&E, 2, GR_KIND_PROBE, 0, GR_SUBMIT_MAX_COUNT + 1, &first), GR_RC_BAD_MSG);

    /* RAWMISS: a completion seen only after watch, inside grace, is DONE and flagged */
    S.fault.late_nth = S.st.jobs + 1;
    S.fault.late_us = 250000; /* watch 200 ms < 250 ms < watch + grace 300 ms */
    CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 0x3000, 1, &first), GR_RC_OK);
    run(1000);
    CHECK_EQ(gr_engine_reap(&E, 1, first, &r), GR_RC_OK);
    CHECK_EQ(r.state, GR_T_DONE);
    CHECK(r.flags & GR_REAP_F_RAWMISS);
    CHECK_EQ(E.rawmiss, 1);
    CHECK_EQ(E.estate, GR_E_RUN);

    /* explicit LOST: dropped completion -> LOST/TIMEOUT, engine FAULT, queue aborted */
    S.fault.drop_nth = S.st.jobs + 1;
    CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 0x4000, 3, &first), GR_RC_OK);
    run(1000);
    CHECK_EQ(E.estate, GR_E_FAULT);
    CHECK_EQ(gr_engine_reap(&E, 1, first, &r), GR_RC_OK);
    CHECK_EQ(r.state, GR_T_LOST);
    CHECK_EQ(r.status, GR_ST_TIMEOUT);
    for (i = 1; i < 3; i++) {
        CHECK_EQ(gr_engine_reap(&E, 1, first + i, &r), GR_RC_OK);
        CHECK_EQ(r.state, GR_T_LOST);
        CHECK_EQ(r.status, GR_ST_ABORTED);
        CHECK_EQ(r.comp_va, 0);
    }
    CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 1, 1, &first), GR_RC_FAULT);
    gr_engine_health(&E, now, &h);
    CHECK_EQ(h.ok, 0);
    CHECK_EQ(h.escalations, 1);
    CHECK_EQ(E.tally.escalate, 1);
    CHECK_EQ(E.lost, 3);
    check_sim_clean();

    /* DRAIN: graceful finishes queued work; forced drops it as LOST/ABORTED */
    setup(0, 1000);
    CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 0x5000, 4, &first), GR_RC_OK);
    gr_engine_drain(&E, 0, &d);
    CHECK_EQ(d.estate, GR_E_DRAINING);
    CHECK_EQ(d.dropped, 0);
    CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 1, 1, &i), GR_RC_DRAINING);
    run(1000);
    CHECK_EQ(E.estate, GR_E_DRAINED);
    CHECK_EQ(E.completed, 4);
    setup(0, 1000);
    CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 0x6000, 4, &first), GR_RC_OK);
    gr_engine_tick(&E, now); /* first job is now in flight */
    gr_engine_drain(&E, GR_DRAIN_F_FORCE, &d);
    CHECK_EQ(d.dropped, 3);
    CHECK_EQ(d.inflight, 1);
    run(1000);
    CHECK_EQ(E.estate, GR_E_DRAINED);
    CHECK_EQ(gr_engine_reap(&E, 1, first, &r), GR_RC_OK);
    CHECK_EQ(r.state, GR_T_DONE);
    CHECK_EQ(gr_engine_reap(&E, 1, first + 1, &r), GR_RC_OK);
    CHECK_EQ(r.state, GR_T_LOST);

    /* ticket wrap skips 0 */
    setup(0, 1000);
    E.tickets.next = 0xfffffffeu;
    CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 0x7000, 3, &first), GR_RC_OK);
    CHECK_EQ(first, 0xfffffffeu);
    run(1000);
    CHECK_EQ(gr_engine_reap(&E, 1, 0xfffffffeu, &r), GR_RC_OK);
    CHECK_EQ(gr_engine_reap(&E, 1, 0xffffffffu, &r), GR_RC_OK);
    CHECK_EQ(gr_engine_reap(&E, 1, 0, &r), GR_RC_NO_TICKET);
    CHECK_EQ(gr_engine_reap(&E, 1, 1, &r), GR_RC_OK);
    CHECK_EQ(r.state, GR_T_DONE);

    /* BUSY: unreaped tickets fill the table; reaping frees it */
    setup(0, 100);
    for (i = 0; i < GR_TICKETS_CAP / 16; i++)
        CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, i, 16, &first), GR_RC_OK);
    CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 1, 1, &first), GR_RC_BUSY);
    run(100000);
    CHECK_EQ(E.completed, GR_TICKETS_CAP);
    CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 1, 1, &first), GR_RC_BUSY);
    gr_engine_drop_owner(&E, 1); /* client went away: its finished tickets are released */
    CHECK_EQ(E.tickets.live, 0);
    CHECK_EQ(gr_engine_submit(&E, 1, GR_KIND_PROBE, 1, 1, &first), GR_RC_OK);
    check_sim_clean();
    /* slot rotation wrapped many times without aliasing */
    CHECK(E.batches > E.cfg.qmd_count * 2);

    gr_sim_fini(&S);
    TEST_DONE("test_engine");
}
