/* SPDX-License-Identifier: MIT */
/* gr-bridged error taxonomy (backlog M7).
 *
 * Two axes per observation:
 *  - alert level (backlog FUNCTIONALITY-BACKLOG.md "Watch" line): what the daemon logs/raises;
 *  - disposition (r13-rc-census.md section D): what the daemon does about it.
 * The two sources disagree for 0x56 and 0x5b (backlog: alert; census: retry-safe). Both are
 * returned so neither is lost; FINDINGS.md S7 records the disagreement.
 */
#ifndef GR_TAXONOMY_H
#define GR_TAXONOMY_H
#include <stdint.h>

enum gr_op {
    GR_OP_ANY = 0,
    GR_OP_ALLOC,    /* NVRM_ALLOC (nvos64); `what` = class */
    GR_OP_CONTROL,  /* NVRM_CTRL (nvos54);  `what` = cmd */
    GR_OP_MAP_DMA,  /* NVRM_MAP_DMA (nvos46) */
    GR_OP_MAP_MEM,  /* NVRM_MAP_MEM (nvos33) */
    GR_OP_DISPATCH, /* a submitted job; status GR_ST_TIMEOUT when its completion never landed */
};

enum gr_alert { GR_ALERT_NONE = 0, GR_ALERT_ALERT, GR_ALERT_ESCALATE };

enum gr_disp {
    GR_DISP_OK = 0,
    GR_DISP_EXPECTED, /* normal inside the STOP+EVICT bracket; never logged as a problem */
    GR_DISP_RETRY,    /* retry-safe: redo (with the corrected form where the census names one) */
    GR_DISP_SESSION,  /* fatal for this client session: DRAIN, freeze STATUS, hold for operator */
    GR_DISP_WATCHDOG, /* machine-level: mark state, let the supervisor act */
    GR_DISP_UNKNOWN,  /* never seen in the campaign corpus: treat as alert, do not guess */
};

enum gr_phase { GR_PHASE_RUN = 0, GR_PHASE_TEARDOWN };

/* Synthetic statuses that are not RM codes. */
#define GR_ST_TIMEOUT 0x7fff0001u   /* completion missing after watch + grace */
#define GR_ST_IOCTL_FAIL 0xffffffffu /* ioctl() itself failed (probe convention do_alloc/do_free) */
#define GR_ST_UNTOUCHED 0xddddddddu  /* status word never written back (census rc=-1 errno=22 case) */
#define GR_ST_ABORTED 0x7fff0002u   /* never dispatched: forced DRAIN or engine FAULT */

/* RM codes seen in the campaign (r13-rc-census.md sections A/B). */
#define GR_RM_NOT_READY 0x1bu
#define GR_RM_REFUSED 0x1fu
#define GR_RM_INVALID_STATE 0x40u
#define GR_RM_NOT_SUPPORTED 0x56u
#define GR_RM_OUT_OF_RANGE 0x5bu
#define GR_RM_STATE_IN_USE 0x63u

/* Commands and classes the census attributes codes to. */
#define GR_CMD_CHANNEL_STOP 0xa06f0112u
#define GR_CMD_EVICT_CTX 0x2080012cu
#define GR_CMD_SET_TOKEN_NOTIF 0xc36f010au
#define GR_CLASS_CHANNEL_TURING 0xc46fu
#define GR_CLASS_COPY_C3B5 0xc3b5u

struct gr_class {
    enum gr_alert alert;
    enum gr_disp disp;
    const char *why; /* static string: evidence-only meaning, never NULL */
};

struct gr_class gr_classify_status(enum gr_op op, uint32_t what, uint32_t status);
/* Kernel-log / probe-output line classifier (dmesg sampler, spine.log). */
struct gr_class gr_classify_line(const char *line, enum gr_phase phase);

const char *gr_alert_name(enum gr_alert a);
const char *gr_disp_name(enum gr_disp d);

/* Running per-class counters for STATUS (nice-to-have N1). */
struct gr_tally {
    uint64_t none, alert, escalate;
    uint64_t by_disp[GR_DISP_UNKNOWN + 1];
};
void gr_tally_add(struct gr_tally *t, struct gr_class c);
#endif
