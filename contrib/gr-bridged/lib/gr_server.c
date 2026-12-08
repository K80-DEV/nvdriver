// SPDX-License-Identifier: MIT
#include "gr_server.h"

#include <errno.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

uint64_t gr_now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

int gr_server_listen(const char *path, unsigned mode)
{
    struct sockaddr_un a;
    int fd;
    if (strlen(path) >= sizeof a.sun_path) {
        errno = ENAMETOOLONG;
        return -1;
    }
    fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
        return -1;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    strcpy(a.sun_path, path);
    unlink(path); /* the engine lock, not the socket path, guarantees a single owner */
    if (bind(fd, (struct sockaddr *)&a, sizeof a) || chmod(path, mode) || listen(fd, 16)) {
        int err = errno;
        close(fd);
        errno = err;
        return -1;
    }
    return fd;
}

void gr_server_init(struct gr_server *s, int lfd, struct gr_engine *e, uint64_t (*now_us)(void))
{
    memset(s, 0, sizeof *s);
    s->lfd = lfd;
    s->e = e;
    s->now_us = now_us ? now_us : gr_now_us;
    s->next_id = 1;
}

static size_t reply(void *rep, const struct gr_hdr *h, int rc, const void *pl, uint16_t len)
{
    return gr_msg_encode(rep, (uint16_t)(h->verb | GR_V_REPLY), h->seq, (uint16_t)rc, pl, len);
}

size_t gr_server_handle(struct gr_server *s, uint32_t client, const void *req, size_t n, void *rep)
{
    struct gr_hdr h;
    const void *pl;
    uint16_t len;
    int rc = gr_msg_decode(req, n, &h, &pl, &len);
    uint64_t now = s->now_us();
    s->replies++;
    if (rc != GR_RC_OK) {
        struct gr_hdr z = {0};
        s->bad_msgs++;
        if (n >= sizeof h) /* echo what we can so the client can match the reply */
            memcpy(&z, req, sizeof z);
        z.verb &= (uint16_t)~GR_V_REPLY;
        return reply(rep, &z, rc, NULL, 0);
    }
    switch (h.verb) {
    case GR_V_SUBMIT: {
        struct gr_submit_req q;
        struct gr_submit_rep r = {0};
        if (len < sizeof q) {
            s->bad_msgs++;
            return reply(rep, &h, GR_RC_BAD_MSG, NULL, 0);
        }
        memcpy(&q, pl, sizeof q);
        rc = gr_engine_submit_w(s->e, client,
                                GR_SUBMIT_WORKER(q.flags) ? GR_SUBMIT_WORKER(q.flags) - 1u : GR_WORKER_AUTO, q.kind,
                                q.payload_ref, q.count, &r.first_ticket);
        if (rc == GR_RC_OK) {
            r.count = q.count;
            r.queued = s->e->q_len;
        }
        if (rc == GR_RC_BAD_MSG)
            s->bad_msgs++;
        return reply(rep, &h, rc, &r, sizeof r);
    }
    case GR_V_REAP: {
        struct gr_reap_req q;
        struct gr_reap_rep r;
        if (len < sizeof q) {
            s->bad_msgs++;
            return reply(rep, &h, GR_RC_BAD_MSG, NULL, 0);
        }
        memcpy(&q, pl, sizeof q);
        /* REAP reports the engine's last poll; it does not poll the hardware itself, so the
         * poll grain alone sets detection latency and clients cannot hammer the completion
         * frame by reaping in a tight loop (M3). */
        rc = gr_engine_reap(s->e, client, q.ticket, &r);
        return reply(rep, &h, rc, &r, sizeof r);
    }
    case GR_V_STATUS: {
        struct gr_status_rep r;
        gr_engine_status(s->e, now, &r);
        r.clients = s->ncl;
        r.unknown_verbs = s->unknown_verbs;
        r.bad_msgs = s->bad_msgs;
        return reply(rep, &h, GR_RC_OK, &r, sizeof r);
    }
    case GR_V_DRAIN: {
        struct gr_drain_req q = {0};
        struct gr_drain_rep r;
        if (len >= sizeof q)
            memcpy(&q, pl, sizeof q);
        gr_engine_drain(s->e, q.flags, &r);
        return reply(rep, &h, GR_RC_OK, &r, sizeof r);
    }
    case GR_V_HEALTH: {
        struct gr_health_rep r;
        gr_engine_health(s->e, now, &r);
        return reply(rep, &h, GR_RC_OK, &r, sizeof r);
    }
    default:
        s->unknown_verbs++;
        return reply(rep, &h, GR_RC_UNKNOWN_VERB, NULL, 0);
    }
}

static void drop_client(struct gr_server *s, unsigned i)
{
    gr_engine_drop_owner(s->e, s->cl[i].id);
    close(s->cl[i].fd);
    s->cl[i] = s->cl[--s->ncl];
}

int gr_server_step(struct gr_server *s, int max_wait_ms)
{
    struct pollfd p[GR_CLIENTS_MAX + 1];
    unsigned i, n = 0;
    int w = gr_engine_wait_ms(s->e, s->now_us()), r;
    if (max_wait_ms >= 0 && (w < 0 || w > max_wait_ms))
        w = max_wait_ms;
    p[n].fd = s->lfd;
    p[n++].events = POLLIN;
    for (i = 0; i < s->ncl; i++) {
        p[n].fd = s->cl[i].fd;
        p[n++].events = POLLIN;
    }
    r = poll(p, n, w);
    if (r < 0 && errno != EINTR)
        return -1;
    if (r > 0) {
        /* clients first, walking backwards so drop_client's swap does not skip anyone */
        for (i = s->ncl; i-- > 0;) {
            short re = p[i + 1].revents;
            unsigned char buf[GR_MSG_MAX], out[GR_MSG_MAX];
            ssize_t got;
            size_t rl;
            if (!re)
                continue;
            if (re & (POLLERR | POLLNVAL)) {
                drop_client(s, i);
                continue;
            }
            got = recv(s->cl[i].fd, buf, sizeof buf, MSG_TRUNC | MSG_DONTWAIT);
            if (got == 0 || (got < 0 && errno != EAGAIN && errno != EINTR)) {
                drop_client(s, i);
                continue;
            }
            if (got < 0)
                continue;
            if ((size_t)got > sizeof buf) /* oversize packet: reject, keep the connection */
                rl = gr_server_handle(s, s->cl[i].id, buf, 0, out);
            else
                rl = gr_server_handle(s, s->cl[i].id, buf, (size_t)got, out);
            if (rl && send(s->cl[i].fd, out, rl, MSG_NOSIGNAL | MSG_DONTWAIT) < 0 && errno != EAGAIN)
                drop_client(s, i);
        }
        if (p[0].revents & POLLIN) {
            int c = accept4(s->lfd, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
            if (c >= 0) {
                if (s->ncl == GR_CLIENTS_MAX) {
                    close(c);
                } else {
                    s->cl[s->ncl].fd = c;
                    s->cl[s->ncl].id = s->next_id++;
                    if (s->next_id == 0)
                        s->next_id = 1;
                    s->ncl++;
                }
            }
        }
    }
    gr_engine_tick(s->e, s->now_us());
    return 0;
}

void gr_server_close(struct gr_server *s)
{
    while (s->ncl)
        drop_client(s, s->ncl - 1);
    if (s->lfd >= 0)
        close(s->lfd);
    s->lfd = -1;
}
