/* SPDX-License-Identifier: MIT */
/* Daemon frame shared by the simulator binary (grd-sim) and the hardware spine (GR_PARK). */
#ifndef GR_DAEMON_H
#define GR_DAEMON_H
#include "gr_engine.h"

#define GR_DEFAULT_LOCK "/run/gr-bridged/engine.lock"

struct gr_daemon_opts {
    const char *sock;
    const char *lock;
    unsigned mode;
    unsigned drain_timeout_ms; /* SIGTERM: wait this long for in-flight work */
    const char *group;         /* socket group (chgrp after bind), NULL = keep */
    struct gr_engine_cfg cfg;
};

void gr_daemon_opts_defaults(struct gr_daemon_opts *o);
/* Parse one "--key=value" option into o. Returns 1 if consumed, 0 if unknown, -1 if bad value. */
int gr_daemon_opt(struct gr_daemon_opts *o, const char *arg);
/* Take the single-owner engine lock (flock, non-blocking) and write our pid into it.
 * Returns the held fd, or -1 with a message on stderr if another owner holds it. Call this
 * before opening any GPU node: one engine owner per GPU, never two. */
int gr_daemon_lock(const char *path);
/* Serve until SIGTERM/SIGINT (then DRAIN) or until the engine reaches DRAINED. */
int gr_daemon_run(const struct gr_daemon_opts *o, const struct gr_hw_view *v);
#endif
