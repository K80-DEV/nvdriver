// SPDX-License-Identifier: MIT
#include "gr_spine.h"

#include "../lib/gr_daemon.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_lockfd = -1;

const char *gr_spine_code_bin(void)
{
    const char *p = getenv("GR_CODE_BIN");
    return p && *p ? p : GR_CODE_BIN_DEFAULT;
}

int gr_park_requested(void)
{
    const char *p = getenv("GR_PARK");
    return p && !strcmp(p, "1");
}

int gr_spine_preflight(void)
{
    const char *lock = getenv("GR_LOCK");
    if (!gr_park_requested())
        return -2;
    g_lockfd = gr_daemon_lock(lock && *lock ? lock : GR_DEFAULT_LOCK);
    return g_lockfd < 0 ? -1 : g_lockfd;
}

/* Options come from the environment so the unit file stays the single source of truth:
 * GR_SOCK, GR_OPTS ("--max-k=2 --poll-ms=25 ..."). */
int gr_spine_park(const struct gr_spine_args *a)
{
    struct gr_daemon_opts o;
    struct gr_hw_view v;
    const char *sock = getenv("GR_SOCK"), *opts = getenv("GR_OPTS");
    char buf[512];
    if (g_lockfd < 0) {
        fprintf(stderr, "gr-spine: park without the engine lock; refusing\n");
        return -1;
    }
    gr_daemon_opts_defaults(&o);
    if (sock && *sock)
        o.sock = sock;
    if (opts && strlen(opts) < sizeof buf) {
        char *save = NULL, *tok;
        strcpy(buf, opts);
        for (tok = strtok_r(buf, " \t", &save); tok; tok = strtok_r(NULL, " \t", &save))
            if (gr_daemon_opt(&o, tok) <= 0) {
                fprintf(stderr, "gr-spine: bad GR_OPTS item %s\n", tok);
                return -1;
            }
    }
    memset(&v, 0, sizeof v);
    v.pb = a->pb3;
    v.va_pb = a->va_pb3;
    v.pb_bytes = 0x10000;
    v.ring = (volatile uint64_t *)a->ring3;
    v.ring_entries = 64;
    v.userd = a->userd3;
    v.gp_get_off = 0x88;
    v.gp_put_off = 0x8c;
    v.bell = (volatile uint32_t *)((volatile uint8_t *)a->win + 0x90);
    v.chid = a->chid3;
    v.qmd = (volatile uint8_t *)a->qmd;
    v.va_qmd = a->va_qmd;
    v.qmd_bytes = 120 * 256; /* slots 0..119: the extent probe74 wrote (FINDINGS S8) */
    v.comp = (volatile uint8_t *)a->comp9;
    v.va_comp = a->va_comp9;
    v.comp_bytes = 512 * 8;
    v.va_code = a->va_code;
    v.va_cst = a->va_cst;
    v.va_out = a->va_out;
    v.gr_class = 0xC5C0;
    v.gp_entry = a->gp_entry;
    v.write_qmd = a->write_qmd;
    v.fence = a->fence;
    fprintf(stderr, "gr-spine: PARK serving %s chid=%u (UNTESTED path)\n", o.sock, v.chid);
    return gr_daemon_run(&o, &v);
}
