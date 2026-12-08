// SPDX-License-Identifier: MIT
/* gr-bridged error taxonomy. Every rule cites the census row it encodes
 * (r13-rc-census.md section D, campaign ev-s28..ev-s80). Codes the census never saw are
 * GR_DISP_UNKNOWN + alert: the daemon must not invent a meaning for them. */
#include "gr_taxonomy.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static struct gr_class mk(enum gr_alert a, enum gr_disp d, const char *why)
{
    struct gr_class c = {a, d, why};
    return c;
}

struct gr_class gr_classify_status(enum gr_op op, uint32_t what, uint32_t status)
{
    switch (status) {
    case 0:
        return mk(GR_ALERT_NONE, GR_DISP_OK, "success");
    case GR_RM_NOT_READY:
        /* census D: every STOP+EVICT bracket probe52..68 answered EVICT with 0x1b + chid echo */
        if (op == GR_OP_CONTROL && what == GR_CMD_EVICT_CTX)
            return mk(GR_ALERT_NONE, GR_DISP_EXPECTED, "EVICT_CTX NOT_READY inside STOP+EVICT bracket (normal)");
        return mk(GR_ALERT_NONE, GR_DISP_RETRY, "NOT_READY outside the EVICT bracket (backlog: not-alert; census: unseen here)");
    case GR_RM_REFUSED:
        /* census A/D: 12x STOP status=1f (normal); ALLOC c46f 0x1f = +0x1c VASpace form rejected */
        if (op == GR_OP_CONTROL && what == GR_CMD_CHANNEL_STOP)
            return mk(GR_ALERT_NONE, GR_DISP_EXPECTED, "CHANNEL_STOP refused 0x1f inside bracket (normal)");
        if (op == GR_OP_ALLOC && what == GR_CLASS_CHANNEL_TURING)
            return mk(GR_ALERT_NONE, GR_DISP_RETRY, "channel ALLOC c46f refused 0x1f: retry with the corrected +0x1c form");
        return mk(GR_ALERT_NONE, GR_DISP_RETRY, "0x1f refusal (backlog: not-alert)");
    case GR_RM_INVALID_STATE:
        /* census D: probe21/22 group-parented channel refused under vas=0 and index-3 forms */
        return mk(GR_ALERT_ALERT, GR_DISP_SESSION, "INVALID_STATE 0x40: switch to the accepted construction shape");
    case GR_RM_NOT_SUPPORTED:
        /* census D: probe16 copy class 0xC3B5 refused; disposition RETRY with another class id */
        if (op == GR_OP_ALLOC && what == GR_CLASS_COPY_C3B5)
            return mk(GR_ALERT_ALERT, GR_DISP_RETRY, "NOT_SUPPORTED 0x56 on copy class c3b5: retry with an accepted class");
        return mk(GR_ALERT_ALERT, GR_DISP_RETRY, "NOT_SUPPORTED 0x56 (backlog: alert; census: retry-safe)");
    case GR_RM_OUT_OF_RANGE:
        /* census D: SET_TOKEN_NOTIF idx=1 OUT_OF_RANGE: retry once then drop the feature */
        return mk(GR_ALERT_ALERT, GR_DISP_RETRY, "OUT_OF_RANGE 0x5b: retry once, then drop the feature");
    case GR_RM_STATE_IN_USE:
        /* census D: probe24b second USERD map into a shared descriptor fd */
        return mk(GR_ALERT_ALERT, GR_DISP_SESSION, "STATE_IN_USE 0x63: never share descriptor fds across maps");
    case GR_ST_TIMEOUT:
        /* backlog Watch: any TIMEOUT post-certification is escalation (census: zero in corpus) */
        return mk(GR_ALERT_ESCALATE, GR_DISP_WATCHDOG, "TIMEOUT: completion missing after watch + grace");
    case GR_ST_ABORTED:
        /* daemon-side: the job was dropped before its bell, nothing reached the GPU */
        return mk(GR_ALERT_ALERT, GR_DISP_SESSION, "aborted before dispatch (forced DRAIN or engine FAULT)");
    case GR_ST_IOCTL_FAIL:
    case GR_ST_UNTOUCHED:
        /* census D: rc=-1 errno=22 status=dddddddd = wrong fd routing, not transient */
        return mk(GR_ALERT_ALERT, GR_DISP_SESSION, "ioctl rejected / status untouched: wrong fd routing");
    default:
        return mk(GR_ALERT_ALERT, GR_DISP_UNKNOWN, "status never seen in the campaign corpus");
    }
}

static const char *find_ci(const char *hay, const char *needle)
{
    size_t n = strlen(needle);
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < n && hay[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i]))
            i++;
        if (i == n)
            return hay;
    }
    return NULL;
}

/* "key=0xHEX" or "key=HEX" -> value; returns 0 when absent. */
static int field_hex(const char *line, const char *key, uint32_t *out)
{
    const char *p = strstr(line, key);
    char *end;
    if (!p)
        return 0;
    p += strlen(key);
    unsigned long v = strtoul(p, &end, 16);
    if (end == p)
        return 0;
    *out = (uint32_t)v;
    return 1;
}

struct gr_class gr_classify_line(const char *line, enum gr_phase phase)
{
    const char *p;
    if (!line)
        return mk(GR_ALERT_NONE, GR_DISP_OK, "empty");
    if (find_ci(line, "timeout"))
        return mk(GR_ALERT_ESCALATE, GR_DISP_WATCHDOG, "TIMEOUT string (zero in certified corpus)");
    if ((p = strstr(line, "RC triggered")) != NULL) {
        unsigned long a, chid, type;
        unsigned long long addr;
        char *e1, *e2, *e3, *e4;
        p += strlen("RC triggered");
        a = strtoul(p, &e1, 16);
        chid = strtoul(e1, &e2, 16);
        type = strtoul(e2, &e3, 16);
        addr = strtoull(e3, &e4, 16);
        (void)a;
        (void)chid;
        if (e1 == p || e2 == e1 || e3 == e2)
            return mk(GR_ALERT_ALERT, GR_DISP_UNKNOWN, "unparsed RC line");
        if (type == 0x20)
            return mk(GR_ALERT_ALERT, GR_DISP_WATCHDOG, "PBDMA_ERROR-class RC (census RC 1 b/8 20 0)");
        if (type == 0x1f && e4 != e3 && addr != 0) {
            if (phase == GR_PHASE_TEARDOWN)
                return mk(GR_ALERT_NONE, GR_DISP_EXPECTED, "teardown FIFO_MMU_FAULT at ring VA (census RC 1 8 1f)");
            return mk(GR_ALERT_ESCALATE, GR_DISP_WATCHDOG, "ring-VA FIFO_MMU_FAULT mid-run (must never appear)");
        }
        if (type == 0x1f)
            return mk(GR_ALERT_ALERT, GR_DISP_SESSION, "FIFO_MMU_FAULT at address 0: schedule word without QMD");
        if (type == 0x45)
            return mk(GR_ALERT_ALERT, GR_DISP_WATCHDOG, "type 0x45 RC (census watch item, not cause-attributed)");
        return mk(GR_ALERT_ALERT, GR_DISP_UNKNOWN, "RC type never seen in the campaign corpus");
    }
    if (strstr(line, "MMU fault queued")) {
        if (phase == GR_PHASE_TEARDOWN)
            return mk(GR_ALERT_NONE, GR_DISP_EXPECTED, "MMU fault queued at teardown (pairs with RC 1f)");
        return mk(GR_ALERT_ALERT, GR_DISP_WATCHDOG, "MMU fault queued mid-run");
    }
    if (strstr(line, "GR BURST fail=1"))
        return mk(GR_ALERT_ESCALATE, GR_DISP_WATCHDOG, "extinct one-shot/stall family reappeared");
    if (strstr(line, "Xid"))
        return mk(GR_ALERT_ALERT, GR_DISP_UNKNOWN, "Xid line");
    {
        uint32_t st = 0, what = 0;
        if (field_hex(line, "status=", &st) && st != 0) {
            enum gr_op op = GR_OP_ANY;
            if (field_hex(line, "cmd=", &what))
                op = GR_OP_CONTROL;
            else if (field_hex(line, "class=", &what))
                op = GR_OP_ALLOC;
            return gr_classify_status(op, what, st);
        }
    }
    return mk(GR_ALERT_NONE, GR_DISP_OK, "no signal");
}

const char *gr_alert_name(enum gr_alert a)
{
    switch (a) {
    case GR_ALERT_NONE: return "none";
    case GR_ALERT_ALERT: return "alert";
    case GR_ALERT_ESCALATE: return "escalate";
    }
    return "?";
}

const char *gr_disp_name(enum gr_disp d)
{
    switch (d) {
    case GR_DISP_OK: return "ok";
    case GR_DISP_EXPECTED: return "expected";
    case GR_DISP_RETRY: return "retry";
    case GR_DISP_SESSION: return "session";
    case GR_DISP_WATCHDOG: return "watchdog";
    case GR_DISP_UNKNOWN: return "unknown";
    }
    return "?";
}

void gr_tally_add(struct gr_tally *t, struct gr_class c)
{
    if (c.alert == GR_ALERT_ESCALATE)
        t->escalate++;
    else if (c.alert == GR_ALERT_ALERT)
        t->alert++;
    else
        t->none++;
    t->by_disp[c.disp]++;
}
