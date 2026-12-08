// SPDX-License-Identifier: MIT
/* M1 acceptance over a real SEQPACKET socket: 200-cycle submit/reap soak, zero undeclared loss,
 * survives unknown verbs and malformed frames, explicit LOST, owner disconnect. */
#include "../lib/gr_client.h"
#include "../lib/gr_server.h"
#include "../lib/gr_sim.h"
#include "gr_test.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static struct gr_sim S;
static struct gr_engine E;
static struct gr_server SV;
static volatile int stop;
static char path[256];

static void *serve(void *arg)
{
    (void)arg;
    while (!stop)
        gr_server_step(&SV, 20);
    return NULL;
}

static pthread_t start(uint64_t lat_us, uint32_t watch_ms, uint32_t grace_ms)
{
    struct gr_engine_cfg c;
    pthread_t th;
    int lfd;
    gr_sim_init(&S, lat_us, lat_us / 2);
    gr_engine_cfg_defaults(&c);
    c.poll_ms = 1;
    c.watch_ms = watch_ms;
    c.grace_ms = grace_ms;
    c.warmup = 3;
    CHECK_EQ(gr_engine_init(&E, &c, &S.view, gr_now_us()), 0);
    lfd = gr_server_listen(path, 0660);
    CHECK(lfd >= 0);
    gr_server_init(&SV, lfd, &E, NULL);
    stop = 0;
    pthread_create(&th, NULL, serve, NULL);
    return th;
}

static void finish(pthread_t th)
{
    stop = 1;
    pthread_join(th, NULL);
    gr_server_close(&SV);
    unlink(path);
    gr_sim_fini(&S);
}

static int reap_wait(int fd, uint32_t t, struct gr_reap_rep *r)
{
    struct gr_reap_req q = {t, 0};
    struct timespec ts = {0, 200000};
    int i, rc = -1;
    for (i = 0; i < 20000; i++) {
        rc = gr_client_call(fd, GR_V_REAP, &q, sizeof q, r, sizeof *r, 2000);
        if (rc != GR_RC_OK || r->state == GR_T_DONE || r->state == GR_T_LOST)
            return rc;
        nanosleep(&ts, NULL);
    }
    return -1;
}

static int raw_rc(int fd, const void *buf, size_t n, uint16_t *verb)
{
    unsigned char rep[GR_MSG_MAX];
    struct gr_hdr h;
    long r = gr_client_raw(fd, buf, n, rep, sizeof rep, 2000);
    if (r < (long)sizeof h)
        return -1;
    memcpy(&h, rep, sizeof h);
    if (verb)
        *verb = h.verb;
    return h.rc;
}

int main(void)
{
    pthread_t th;
    int fd, fd2, i;
    unsigned long done = 0, lost = 0, other = 0;
    struct gr_status_rep st;
    struct gr_reap_rep r;
    unsigned char b[GR_MSG_MAX + 64];
    uint16_t verb;

    snprintf(path, sizeof path, "%s/grtest-%ld.sock", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (long)getpid());
    th = start(300, 2000, 1000);
    fd = gr_client_connect(path);
    CHECK(fd >= 0);

    /* unknown verbs: reply UNKNOWN_VERB, the connection keeps working */
    CHECK_EQ(gr_client_call(fd, 0x77, NULL, 0, NULL, 0, 2000), GR_RC_UNKNOWN_VERB);
    CHECK_EQ(gr_client_call(fd, 0, NULL, 0, NULL, 0, 2000), GR_RC_UNKNOWN_VERB);
    CHECK_EQ(gr_client_call(fd, 0x7fff, "abc", 3, NULL, 0, 2000), GR_RC_UNKNOWN_VERB);
    /* malformed frames: rejected with a reply, never a disconnect */
    CHECK_EQ(raw_rc(fd, "xyz", 3, NULL), GR_RC_BAD_MSG);
    {
        struct gr_submit_req q = {GR_KIND_PROBE, 1, 1, 0};
        size_t n = gr_msg_encode(b, GR_V_SUBMIT, 9, 0, &q, sizeof q);
        b[1] ^= 0xff;
        CHECK_EQ(raw_rc(fd, b, n, NULL), GR_RC_BAD_MSG); /* magic */
        b[1] ^= 0xff;
        b[4] = 1;
        CHECK_EQ(raw_rc(fd, b, n, &verb), GR_RC_BAD_VERSION);
        CHECK_EQ(verb, GR_V_SUBMIT | GR_V_REPLY);
        b[4] = GR_PROTO_VERSION;
        CHECK_EQ(raw_rc(fd, b, n - 4, NULL), GR_RC_BAD_MSG); /* length mismatch */
        n = gr_msg_encode(b, GR_V_SUBMIT, 10, 0, &q, 8);
        CHECK_EQ(raw_rc(fd, b, n, NULL), GR_RC_BAD_MSG); /* short SUBMIT payload */
        memset(b, 0x41, sizeof b);
        CHECK_EQ(raw_rc(fd, b, sizeof b, NULL), GR_RC_BAD_MSG); /* oversize, truncated by MSG_TRUNC */
        q.kind = 7;
        CHECK_EQ(gr_client_call(fd, GR_V_SUBMIT, &q, sizeof q, NULL, 0, 2000), GR_RC_BAD_KIND);
        q.kind = GR_KIND_PROBE;
        q.count = 0;
        CHECK_EQ(gr_client_call(fd, GR_V_SUBMIT, &q, sizeof q, NULL, 0, 2000), GR_RC_BAD_MSG);
    }
    CHECK_EQ(gr_client_call(fd, GR_V_STATUS, NULL, 0, &st, sizeof st, 2000), GR_RC_OK);
    CHECK_EQ(st.unknown_verbs, 3);
    CHECK(st.bad_msgs >= 6);

    /* 200-cycle submit/reap soak */
    for (i = 0; i < 200; i++) {
        struct gr_submit_req q = {GR_KIND_PROBE, 0x5a000001u ^ ((uint32_t)i << 4), 1, 0};
        struct gr_submit_rep sr;
        CHECK_EQ(gr_client_call(fd, GR_V_SUBMIT, &q, sizeof q, &sr, sizeof sr, 2000), GR_RC_OK);
        CHECK_EQ(reap_wait(fd, sr.first_ticket, &r), GR_RC_OK);
        if (r.state == GR_T_DONE && r.payload == (q.payload_ref | 1u))
            done++;
        else if (r.state == GR_T_LOST)
            lost++;
        else
            other++;
    }
    printf("soak200: done=%lu lost=%lu other=%lu\n", done, lost, other);
    CHECK_EQ(done, 200);
    CHECK_EQ(lost + other, 0);

    /* a second client cannot reap the first one's tickets; disconnect releases them */
    fd2 = gr_client_connect(path);
    {
        struct gr_submit_req q = {GR_KIND_PROBE, 0x77, 4, 0};
        struct gr_submit_rep sr;
        struct gr_reap_req rq;
        CHECK_EQ(gr_client_call(fd, GR_V_SUBMIT, &q, sizeof q, &sr, sizeof sr, 2000), GR_RC_OK);
        rq.ticket = sr.first_ticket;
        rq.flags = 0;
        CHECK_EQ(gr_client_call(fd2, GR_V_REAP, &rq, sizeof rq, &r, sizeof r, 2000), GR_RC_NO_TICKET);
        close(fd);
        usleep(200000);
        CHECK_EQ(gr_client_call(fd2, GR_V_STATUS, NULL, 0, &st, sizeof st, 2000), GR_RC_OK);
        CHECK_EQ(st.clients, 1);
        CHECK_EQ(st.unreaped, 0);
        CHECK_EQ(st.inflight + st.queued, 0);
    }
    close(fd2);
    finish(th);
    CHECK_EQ(S.st.alias + S.st.bad_window + S.st.bad_qmd + S.st.empty_bells, 0);

    /* explicit LOST over the socket */
    th = start(300, 30, 20);
    S.fault.drop_nth = 3 + 2; /* after warm-up, the second client job */
    fd = gr_client_connect(path);
    {
        struct gr_submit_req q = {GR_KIND_PROBE, 0x100, 3, 0};
        struct gr_submit_rep sr;
        CHECK_EQ(gr_client_call(fd, GR_V_SUBMIT, &q, sizeof q, &sr, sizeof sr, 2000), GR_RC_OK);
        CHECK_EQ(reap_wait(fd, sr.first_ticket, &r), GR_RC_OK);
        CHECK_EQ(r.state, GR_T_DONE);
        CHECK_EQ(reap_wait(fd, sr.first_ticket + 1, &r), GR_RC_OK);
        CHECK_EQ(r.state, GR_T_LOST);
        CHECK_EQ(r.status, GR_ST_TIMEOUT);
        CHECK_EQ(reap_wait(fd, sr.first_ticket + 2, &r), GR_RC_OK);
        CHECK_EQ(r.state, GR_T_LOST);
        CHECK_EQ(r.status, GR_ST_ABORTED);
        CHECK_EQ(gr_client_call(fd, GR_V_STATUS, NULL, 0, &st, sizeof st, 2000), GR_RC_OK);
        CHECK_EQ(st.estate, GR_E_FAULT);
        CHECK_EQ(st.lost, 2);
        CHECK_EQ(st.alert_escalate, 1);
        CHECK_EQ(gr_client_call(fd, GR_V_SUBMIT, &q, sizeof q, &sr, sizeof sr, 2000), GR_RC_FAULT);
        {
            struct gr_health_rep h;
            CHECK_EQ(gr_client_call(fd, GR_V_HEALTH, NULL, 0, &h, sizeof h, 2000), GR_RC_OK);
            CHECK_EQ(h.ok, 0);
        }
    }
    close(fd);
    finish(th);
    TEST_DONE("test_server");
}
