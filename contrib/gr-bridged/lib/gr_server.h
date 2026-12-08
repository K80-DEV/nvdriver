/* SPDX-License-Identifier: MIT */
/* SEQPACKET control socket bound to one engine. Single-threaded: poll() on the listener and
 * clients, with the timeout taken from gr_engine_wait_ms(), so an idle daemon sleeps in poll(). */
#ifndef GR_SERVER_H
#define GR_SERVER_H
#include "gr_engine.h"

#include <stdint.h>

#define GR_CLIENTS_MAX 32u

struct gr_server {
    int lfd;
    struct { int fd; uint32_t id; } cl[GR_CLIENTS_MAX];
    unsigned ncl;
    uint32_t next_id;
    struct gr_engine *e;
    uint64_t (*now_us)(void);
    uint64_t unknown_verbs, bad_msgs, replies;
    int stop; /* set by a signal handler or the caller */
};

/* Create the socket (unlinking a stale one), chmod it to mode. Returns fd or -1 (errno set). */
int gr_server_listen(const char *path, unsigned mode);
void gr_server_init(struct gr_server *s, int lfd, struct gr_engine *e, uint64_t (*now_us)(void));
/* One iteration: wait (bounded by max_wait_ms when >= 0), serve requests, tick the engine. */
int gr_server_step(struct gr_server *s, int max_wait_ms);
/* Handle one request packet and build the reply; exposed for tests. Returns reply length. */
size_t gr_server_handle(struct gr_server *s, uint32_t client, const void *req, size_t n, void *rep);
void gr_server_close(struct gr_server *s);
uint64_t gr_now_us(void);
#endif
