// SPDX-License-Identifier: MIT
#include "gr_daemon.h"

#include "gr_notify.h"
#include "gr_server.h"

#include <grp.h>

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

static volatile sig_atomic_t g_term;
static void on_term(int sig) { (void)sig; g_term = 1; }

void gr_daemon_opts_defaults(struct gr_daemon_opts *o)
{
    memset(o, 0, sizeof *o);
    o->sock = GR_DEFAULT_SOCK;
    o->lock = GR_DEFAULT_LOCK;
    o->mode = 0660;
    o->drain_timeout_ms = 45000;
    gr_engine_cfg_defaults(&o->cfg);
}

static int num(const char *s, unsigned long max, uint32_t *out)
{
    char *end;
    unsigned long v;
    errno = 0;
    v = strtoul(s, &end, 0);
    if (errno || end == s || *end || v > max)
        return -1;
    *out = (uint32_t)v;
    return 1;
}

int gr_daemon_opt(struct gr_daemon_opts *o, const char *a)
{
    static const struct { const char *k; size_t off; } u32s[] = {
        {"--max-k=", offsetof(struct gr_engine_cfg, max_k)},
        {"--poll-ms=", offsetof(struct gr_engine_cfg, poll_ms)},
        {"--watch-ms=", offsetof(struct gr_engine_cfg, watch_ms)},
        {"--grace-ms=", offsetof(struct gr_engine_cfg, grace_ms)},
        {"--warmup=", offsetof(struct gr_engine_cfg, warmup)},
        {"--win-frames=", offsetof(struct gr_engine_cfg, win_frames)},
        {"--workers=", offsetof(struct gr_engine_cfg, workers)},
    };
    size_t i;
    uint32_t v;
    for (i = 0; i < sizeof u32s / sizeof u32s[0]; i++) {
        size_t l = strlen(u32s[i].k);
        if (!strncmp(a, u32s[i].k, l))
            return num(a + l, 0xffffffffu, (uint32_t *)((char *)&o->cfg + u32s[i].off));
    }
    if (!strncmp(a, "--socket=", 9)) {
        o->sock = a + 9;
        return 1;
    }
    if (!strncmp(a, "--group=", 8)) {
        o->group = a + 8;
        return 1;
    }
    if (!strncmp(a, "--lock=", 7)) {
        o->lock = a + 7;
        return 1;
    }
    if (!strncmp(a, "--mode=", 7)) {
        if (num(a + 7, 0777, &v) < 0)
            return -1;
        o->mode = v;
        return 1;
    }
    if (!strncmp(a, "--drain-timeout-ms=", 19)) {
        if (num(a + 19, 3600000, &v) < 0)
            return -1;
        o->drain_timeout_ms = v;
        return 1;
    }
    return 0;
}

int gr_daemon_lock(const char *path)
{
    char pid[32];
    int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0644), n;
    if (fd < 0) {
        fprintf(stderr, "gr-bridged: open lock %s: %s\n", path, strerror(errno));
        return -1;
    }
    if (flock(fd, LOCK_EX | LOCK_NB)) {
        char held[32] = {0};
        ssize_t r = pread(fd, held, sizeof held - 1, 0);
        if (r > 0 && held[r - 1] == '\n')
            held[r - 1] = 0;
        fprintf(stderr, "gr-bridged: engine lock %s held by pid %s: refusing a second owner\n", path,
                r > 0 ? held : "?");
        close(fd);
        return -1;
    }
    n = snprintf(pid, sizeof pid, "%ld\n", (long)getpid());
    if (ftruncate(fd, 0) || pwrite(fd, pid, (size_t)n, 0) != n)
        fprintf(stderr, "gr-bridged: could not record pid in %s (lock still held)\n", path);
    return fd;
}

int gr_daemon_run(const struct gr_daemon_opts *o, const struct gr_hw_view *v)
{
    struct gr_engine *e = calloc(1, sizeof *e);
    struct gr_server s;
    struct sigaction sa;
    const char *why;
    uint64_t term_at = 0, wd_us = gr_watchdog_usec(), wd_last = 0;
    int lfd, rc = 0, ready = 0, idle_ms = 60000;
    if (!e)
        return 1;
    why = gr_engine_cfg_check(&o->cfg, v);
    if (why || gr_engine_init(e, &o->cfg, v, gr_now_us())) {
        fprintf(stderr, "gr-bridged: bad engine config: %s\n", why ? why : "?");
        free(e);
        return 2;
    }
    lfd = gr_server_listen(o->sock, o->mode);
    if (lfd < 0) {
        fprintf(stderr, "gr-bridged: listen %s: %s\n", o->sock, strerror(errno));
        free(e);
        return 1;
    }
    if (o->group && *o->group) {
        struct group *g = getgrnam(o->group);
        if (!g || chown(o->sock, (uid_t)-1, g->gr_gid)) {
            fprintf(stderr, "gr-bridged: socket group %s: %s\n", o->group, g ? strerror(errno) : "no such group");
            close(lfd);
            free(e);
            return 1;
        }
    }
    if (wd_us) {
        /* N2: ping at half the watchdog period, and only while HEALTH is ok */
        idle_ms = (int)(wd_us / 2000);
        if (idle_ms < 1)
            idle_ms = 1;
    }
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_term;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    gr_server_init(&s, lfd, e, NULL);
    fprintf(stderr, "gr-bridged: serving %s max_k=%u poll_ms=%u warmup=%u workers=%u\n", o->sock, o->cfg.max_k,
            o->cfg.poll_ms, o->cfg.warmup, o->cfg.workers);
    for (;;) {
        if (g_term && !term_at) {
            struct gr_drain_rep d;
            gr_engine_drain(e, 0, &d);
            term_at = gr_now_us();
            fprintf(stderr, "gr-bridged: SIGTERM: draining queued=%u inflight=%u\n", d.queued, d.inflight);
        }
        /* idle: one wake-up per minute at most (signals interrupt poll() anyway) */
        if (gr_server_step(&s, term_at ? 100 : idle_ms) < 0) {
            rc = 1;
            break;
        }
        if (!ready && e->estate != GR_E_STARTING) {
            char st[160];
            ready = 1;
            snprintf(st, sizeof st, "READY=1\nSTATUS=%s max_k=%u poll_ms=%u workers=%u", gr_estate_name(e->estate),
                     o->cfg.max_k, o->cfg.poll_ms, o->cfg.workers);
            gr_notify(st);
        }
        if (wd_us && ready) {
            uint64_t now = gr_now_us();
            struct gr_health_rep h;
            gr_engine_health(e, now, &h);
            if (h.ok && now - wd_last >= wd_us / 2) {
                gr_notify("WATCHDOG=1");
                wd_last = now;
            }
        }
        if (e->estate == GR_E_DRAINED && term_at)
            break;
        if (e->estate == GR_E_FAULT && term_at && e->b.n == 0) {
            /* nothing can complete any more (queue already LOST/ABORTED): exit now, non-zero */
            rc = 4;
            break;
        }
        if (term_at && gr_now_us() - term_at > (uint64_t)o->drain_timeout_ms * 1000) {
            fprintf(stderr, "gr-bridged: drain timeout, exiting with work in flight\n");
            rc = 3;
            break;
        }
    }
    gr_notify("STOPPING=1");
    fprintf(stderr, "gr-bridged: exit estate=%s submitted=%llu completed=%llu lost=%llu\n",
            gr_estate_name(e->estate), (unsigned long long)e->submitted, (unsigned long long)e->completed,
            (unsigned long long)e->lost);
    gr_server_close(&s);
    unlink(o->sock);
    free(e);
    return rc;
}
