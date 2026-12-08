// SPDX-License-Identifier: MIT
/* grctl: command-line client for the gr-bridged v2 control socket. Output is key=value. */
#include "../lib/gr_client.h"
#include "../lib/gr_taxonomy.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int T = 30000;

static void usage(void)
{
    fprintf(stderr,
            "usage: grctl [-s SOCK] [-t TIMEOUT_MS] CMD\n"
            "  submit [COUNT [PAYLOAD]]   queue COUNT probe jobs, print first ticket\n"
            "  reap TICKET                one non-blocking reap\n"
            "  wait TICKET                reap until DONE/LOST (timeout -t)\n"
            "  status | health | metrics  (metrics: Prometheus text, N1)\n"
            "  drain [--force]\n"
            "  raw VERB                   send an empty request with an arbitrary verb\n"
            "  soak N [K]                 N cycles: submit K, reap all; exit 0 iff no undeclared loss\n");
}

static void print_reap(const struct gr_reap_rep *r)
{
    printf("ticket=%u state=%s payload=0x%08x comp_va=0x%llx comp_slot=%u qmd_slot=%u latency_us=%u status=0x%x flags=0x%x\n",
           r->ticket, gr_tstate_name(r->state), r->payload, (unsigned long long)r->comp_va, r->comp_slot,
           r->qmd_slot, r->latency_us, r->status, r->flags);
}

static void print_status(const struct gr_status_rep *s)
{
    static const char *d[] = {"ok", "expected", "retry", "session", "watchdog", "unknown"};
    int i;
    printf("estate=%s max_k=%u poll_ms=%u workers=%u queued=%u inflight=%u unreaped=%u clients=%u\n",
           gr_estate_name(s->estate), s->max_k, s->poll_ms, s->workers, s->queued, s->inflight, s->unreaped,
           s->clients);
    printf("submitted=%llu completed=%llu lost=%llu rawmiss=%llu batches=%llu bells=%llu\n",
           (unsigned long long)s->submitted, (unsigned long long)s->completed, (unsigned long long)s->lost,
           (unsigned long long)s->rawmiss, (unsigned long long)s->batches, (unsigned long long)s->bells);
    printf("unknown_verbs=%llu bad_msgs=%llu alert_none=%llu alert_alert=%llu alert_escalate=%llu\n",
           (unsigned long long)s->unknown_verbs, (unsigned long long)s->bad_msgs, (unsigned long long)s->alert_none,
           (unsigned long long)s->alert_alert, (unsigned long long)s->alert_escalate);
    for (i = 0; i < 6; i++)
        printf("%sdisp_%s=%llu", i ? " " : "", d[i], (unsigned long long)s->disp[i]);
    printf("\nlat_p50_us=%u lat_p99_us=%u lat_max_us=%u warmup_done=%u uptime_ms=%llu\n", s->lat_p50_us,
           s->lat_p99_us, s->lat_max_us, s->warmup_done, (unsigned long long)s->uptime_ms);
    printf("short_batches=%llu get_mismatch=%llu fallback_left=%u\n", (unsigned long long)s->short_batches,
           (unsigned long long)s->get_mismatch, s->fallback_left);
    for (i = 0; i < (int)s->workers && i < 8; i++)
        printf("%sworker%d_completed=%llu", i ? " " : "", i, (unsigned long long)s->worker_completed[i]);
    printf("\n");
}

static int reap_wait(int fd, uint32_t t, struct gr_reap_rep *r)
{
    struct gr_reap_req q = {t, 0};
    struct timespec ts = {0, 5 * 1000 * 1000};
    int waited = 0, rc;
    for (;;) {
        rc = gr_client_call(fd, GR_V_REAP, &q, sizeof q, r, sizeof *r, T);
        if (rc != GR_RC_OK || r->state == GR_T_DONE || r->state == GR_T_LOST)
            return rc;
        if (waited >= T)
            return -1;
        nanosleep(&ts, NULL);
        waited += 5;
    }
}

/* latency histogram buckets (ms upper bounds) for M3 */
static const unsigned hist_ms[] = {5, 10, 25, 50, 100, 200, 0xffffffffu};
#define NHIST (sizeof hist_ms / sizeof hist_ms[0])

static int soak(int fd, unsigned long n, unsigned k)
{
    unsigned long c, done = 0, lost = 0, bad = 0, hist[NHIST] = {0};
    unsigned j;
    for (c = 0; c < n; c++) {
        struct gr_submit_req q = {GR_KIND_PROBE, (uint32_t)(0x5a000001u ^ (c << 4)), k, 0};
        struct gr_submit_rep sr;
        unsigned i;
        int rc = gr_client_call(fd, GR_V_SUBMIT, &q, sizeof q, &sr, sizeof sr, T);
        if (rc != GR_RC_OK) {
            printf("cycle=%lu submit rc=%s\n", c, gr_rc_name(rc));
            return 1;
        }
        for (i = 0; i < k; i++) {
            struct gr_reap_rep r;
            uint32_t t = sr.first_ticket + i;
            if (t < sr.first_ticket)
                t++; /* skipped 0 on wrap */
            rc = reap_wait(fd, t, &r);
            if (rc != GR_RC_OK) {
                printf("cycle=%lu ticket=%u reap rc=%d\n", c, t, rc);
                return 1;
            }
            if (r.state == GR_T_DONE && r.payload == (q.payload_ref | 1u)) {
                done++;
                for (j = 0; j < NHIST; j++)
                    if (r.latency_us / 1000 < hist_ms[j]) {
                        hist[j]++;
                        break;
                    }
            }
            else if (r.state == GR_T_LOST)
                lost++, print_reap(&r);
            else
                bad++, print_reap(&r);
        }
    }
    printf("soak cycles=%lu k=%u done=%lu lost_declared=%lu undeclared=%lu\n", n, k, done, lost, bad);
    printf("hist_ms");
    for (j = 0; j < NHIST; j++)
        if (hist_ms[j] == 0xffffffffu)
            printf(" >=%u:%lu", hist_ms[j - 1], hist[j]);
        else
            printf(" <%u:%lu", hist_ms[j], hist[j]);
    printf("\n");
    return bad ? 1 : 0;
}

int main(int argc, char **argv)
{
    const char *sock = GR_DEFAULT_SOCK;
    int fd, rc, o;
    while ((o = getopt(argc, argv, "s:t:h")) != -1) {
        if (o == 's')
            sock = optarg;
        else if (o == 't')
            T = atoi(optarg);
        else {
            usage();
            return o == 'h' ? 0 : 2;
        }
    }
    if (optind >= argc) {
        usage();
        return 2;
    }
    fd = gr_client_connect(sock);
    if (fd < 0) {
        perror(sock);
        return 1;
    }
    argv += optind;
    argc -= optind;
    if (!strcmp(argv[0], "submit")) {
        struct gr_submit_req q = {GR_KIND_PROBE, argc > 2 ? (uint32_t)strtoul(argv[2], 0, 0) : 0x5a5a0001u,
                                  argc > 1 ? (uint32_t)strtoul(argv[1], 0, 0) : 1u, 0};
        struct gr_submit_rep r;
        rc = gr_client_call(fd, GR_V_SUBMIT, &q, sizeof q, &r, sizeof r, T);
        printf("rc=%s first_ticket=%u count=%u queued=%u\n", gr_rc_name(rc), r.first_ticket, r.count, r.queued);
    } else if (!strcmp(argv[0], "reap") || !strcmp(argv[0], "wait")) {
        struct gr_reap_rep r;
        struct gr_reap_req q = {argc > 1 ? (uint32_t)strtoul(argv[1], 0, 0) : 0, 0};
        rc = argv[0][0] == 'w' ? reap_wait(fd, q.ticket, &r)
                               : gr_client_call(fd, GR_V_REAP, &q, sizeof q, &r, sizeof r, T);
        printf("rc=%s ", gr_rc_name(rc));
        print_reap(&r);
    } else if (!strcmp(argv[0], "status")) {
        struct gr_status_rep s;
        rc = gr_client_call(fd, GR_V_STATUS, NULL, 0, &s, sizeof s, T);
        if (rc == GR_RC_OK)
            print_status(&s);
    } else if (!strcmp(argv[0], "metrics")) {
        /* N1: Prometheus text exposition (for a node_exporter textfile collector) */
        static const char *d[] = {"ok", "expected", "retry", "session", "watchdog", "unknown"};
        struct gr_status_rep s;
        int i;
        rc = gr_client_call(fd, GR_V_STATUS, NULL, 0, &s, sizeof s, T);
        if (rc == GR_RC_OK) {
            printf("# TYPE gr_bridged_state gauge\ngr_bridged_state{estate=\"%s\"} 1\n", gr_estate_name(s.estate));
            printf("# TYPE gr_bridged_jobs_total counter\n");
            printf("gr_bridged_jobs_total{result=\"submitted\"} %llu\n", (unsigned long long)s.submitted);
            printf("gr_bridged_jobs_total{result=\"completed\"} %llu\n", (unsigned long long)s.completed);
            printf("gr_bridged_jobs_total{result=\"lost\"} %llu\n", (unsigned long long)s.lost);
            printf("gr_bridged_jobs_total{result=\"rawmiss\"} %llu\n", (unsigned long long)s.rawmiss);
            printf("# TYPE gr_bridged_bells_total counter\ngr_bridged_bells_total %llu\n", (unsigned long long)s.bells);
            printf("# TYPE gr_bridged_faults_total counter\n");
            printf("gr_bridged_faults_total{level=\"alert\"} %llu\n", (unsigned long long)s.alert_alert);
            printf("gr_bridged_faults_total{level=\"escalate\"} %llu\n", (unsigned long long)s.alert_escalate);
            for (i = 0; i < 6; i++)
                printf("gr_bridged_disposition_total{disp=\"%s\"} %llu\n", d[i], (unsigned long long)s.disp[i]);
            printf("# TYPE gr_bridged_latency_us gauge\n");
            printf("gr_bridged_latency_us{q=\"0.5\"} %u\ngr_bridged_latency_us{q=\"0.99\"} %u\n", s.lat_p50_us,
                   s.lat_p99_us);
            printf("gr_bridged_latency_us{q=\"1\"} %u\n", s.lat_max_us);
            printf("# TYPE gr_bridged_queue gauge\ngr_bridged_queue{state=\"queued\"} %u\n", s.queued);
            printf("gr_bridged_queue{state=\"inflight\"} %u\ngr_bridged_queue{state=\"unreaped\"} %u\n", s.inflight,
                   s.unreaped);
            printf("gr_bridged_short_batches_total %llu\ngr_bridged_unknown_verbs_total %llu\n",
                   (unsigned long long)s.short_batches, (unsigned long long)s.unknown_verbs);
        }
    } else if (!strcmp(argv[0], "health")) {
        struct gr_health_rep h;
        rc = gr_client_call(fd, GR_V_HEALTH, NULL, 0, &h, sizeof h, T);
        printf("rc=%s ok=%u estate=%s since_progress_ms=%llu escalations=%llu\n", gr_rc_name(rc), h.ok,
               gr_estate_name(h.estate), (unsigned long long)h.since_progress_ms, (unsigned long long)h.escalations);
        if (rc == GR_RC_OK && !h.ok)
            rc = 1;
    } else if (!strcmp(argv[0], "drain")) {
        struct gr_drain_req q = {argc > 1 && !strcmp(argv[1], "--force") ? GR_DRAIN_F_FORCE : 0u};
        struct gr_drain_rep r;
        rc = gr_client_call(fd, GR_V_DRAIN, &q, sizeof q, &r, sizeof r, T);
        printf("rc=%s estate=%s queued=%u inflight=%u dropped=%u\n", gr_rc_name(rc), gr_estate_name(r.estate),
               r.queued, r.inflight, r.dropped);
    } else if (!strcmp(argv[0], "raw") && argc > 1) {
        rc = gr_client_call(fd, (uint16_t)strtoul(argv[1], 0, 0), NULL, 0, NULL, 0, T);
        printf("rc=%s\n", rc < 0 ? "transport-error" : gr_rc_name(rc));
        rc = rc < 0 ? 1 : 0;
    } else if (!strcmp(argv[0], "soak") && argc > 1) {
        rc = soak(fd, strtoul(argv[1], 0, 0), argc > 2 ? (unsigned)strtoul(argv[2], 0, 0) : 1u);
    } else {
        usage();
        rc = 2;
    }
    close(fd);
    return rc < 0 ? 1 : rc;
}
