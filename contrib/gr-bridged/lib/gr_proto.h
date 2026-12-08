/* SPDX-License-Identifier: MIT */
/* gr-bridged v2 control plane wire format (backlog M1).
 *
 * Transport: AF_UNIX SOCK_SEQPACKET, default /run/gr-bridged/control.sock (0660). One request
 * per packet, one reply per request, replies in request order. Every message starts with
 * struct gr_hdr; integers are host-endian (the socket never leaves the host).
 *
 * Compatibility rules:
 *  - an unknown verb gets a GR_RC_UNKNOWN_VERB reply and the connection stays open;
 *  - a reply's payload may grow in later minor versions: clients read at most what they know;
 *  - a request with a short payload gets GR_RC_BAD_MSG, never a crash or a disconnect.
 */
#ifndef GR_PROTO_H
#define GR_PROTO_H
#include <stddef.h>
#include <stdint.h>

#define GR_PROTO_MAGIC 0x32425247u /* "GRB2" */
#define GR_PROTO_VERSION 2u
#define GR_MSG_MAX 512u
#define GR_DEFAULT_SOCK "/run/gr-bridged/control.sock"

enum gr_verb {
    GR_V_SUBMIT = 1,
    GR_V_REAP = 2,
    GR_V_STATUS = 3,
    GR_V_DRAIN = 4,
    GR_V_HEALTH = 5, /* nice-to-have N2 */
};
#define GR_V_REPLY 0x8000u

enum gr_rc {
    GR_RC_OK = 0,
    GR_RC_UNKNOWN_VERB = 1,
    GR_RC_BAD_MSG = 2,
    GR_RC_BAD_VERSION = 3,
    GR_RC_BUSY = 4,      /* ticket table or queue full: retry later */
    GR_RC_DRAINING = 5,  /* DRAIN requested: no new SUBMIT */
    GR_RC_NO_TICKET = 6, /* never issued, already reaped, or issued by a previous daemon */
    GR_RC_FAULT = 7,     /* engine stopped on an escalation; operator must look */
    GR_RC_BAD_KIND = 8,
};

struct gr_hdr {
    uint32_t magic;
    uint16_t version;
    uint16_t verb; /* request verb, or verb | GR_V_REPLY */
    uint32_t seq;  /* client cookie, echoed */
    uint16_t rc;   /* enum gr_rc in replies, 0 in requests */
    uint16_t len;  /* payload bytes after the header */
};

/* Job kinds. The spine has exactly one compute kernel resident (the certified probe kernel that
 * writes its payload word to the job's completion slot); new kinds need new resident code. */
enum gr_kind { GR_KIND_PROBE = 1 };
#define GR_SUBMIT_MAX_COUNT 64u

struct gr_submit_req {
    uint32_t kind;        /* enum gr_kind; anything else -> GR_RC_BAD_KIND */
    uint32_t payload_ref; /* GR_KIND_PROBE: payload word the kernel writes; bit 0 forced to 1 */
    uint32_t count;       /* 1..GR_SUBMIT_MAX_COUNT jobs, tickets first..first+count-1 */
    uint32_t flags;       /* bits 0..7: worker + 1 (0 = automatic: client id % workers) */
};
#define GR_SUBMIT_WORKER(flags) ((flags) & 0xffu)
struct gr_submit_rep {
    uint32_t first_ticket; /* never 0; tickets are consecutive mod 2^32, skipping 0 */
    uint32_t count;
    uint32_t queued; /* queue depth after this submit */
};

enum gr_tstate {
    GR_T_FREE = 0,
    GR_T_QUEUED = 1,
    GR_T_INFLIGHT = 2,
    GR_T_DONE = 3,
    GR_T_LOST = 4, /* completion never landed within watch + grace, or dropped by a forced DRAIN */
};

struct gr_reap_req {
    uint32_t ticket;
    uint32_t flags; /* reserved, 0 */
};
struct gr_reap_rep {
    uint32_t ticket;
    uint32_t state;      /* enum gr_tstate; QUEUED/INFLIGHT mean "not yet", ticket kept */
    uint64_t comp_va;    /* completion slot VA the job wrote (0 if never dispatched) */
    uint32_t comp_slot;  /* slot index in the completion frame */
    uint32_t qmd_slot;
    uint32_t payload;    /* value read back from the completion slot */
    uint32_t latency_us; /* bell -> detection */
    uint32_t status;     /* 0, or the taxonomy status for LOST (GR_ST_TIMEOUT, ...) */
    uint32_t flags;      /* GR_REAP_F_* */
};
#define GR_REAP_F_RAWMISS 1u /* landed, but only seen by the final raw read after grace */
#define GR_REAP_F_WARMUP 2u

enum gr_estate { GR_E_STARTING = 0, GR_E_RUN, GR_E_DRAINING, GR_E_DRAINED, GR_E_FAULT };

struct gr_status_rep {
    uint32_t estate; /* enum gr_estate */
    uint32_t max_k, poll_ms, workers;
    uint32_t queued, inflight, unreaped, clients;
    uint64_t submitted, completed, lost, rawmiss, batches, bells;
    uint64_t unknown_verbs, bad_msgs;
    uint64_t alert_none, alert_alert, alert_escalate;
    uint64_t disp[6];
    uint32_t lat_p50_us, lat_p99_us, lat_max_us, warmup_done;
    uint64_t uptime_ms;
    /* appended in M2 */
    uint64_t short_batches; /* groups with a late, missing or GET-delta-mismatched member */
    uint64_t get_mismatch;  /* groups whose GP_GET advanced by != members (probe74 GETDELTA) */
    uint32_t fallback_left; /* bells still forced to K=1 after a short group */
    uint32_t pad0;
    /* appended in M5 */
    uint64_t worker_completed[8];
};

struct gr_drain_req {
    uint32_t flags; /* GR_DRAIN_F_FORCE: queued (not dispatched) tickets become LOST now */
};
#define GR_DRAIN_F_FORCE 1u
struct gr_drain_rep {
    uint32_t estate;
    uint32_t queued, inflight, dropped;
};

struct gr_health_rep {
    uint32_t ok;               /* 1 when estate is RUN/DRAINING/DRAINED and progress is recent */
    uint32_t estate;
    uint64_t since_progress_ms; /* time since the last completion or idle tick */
    uint64_t escalations;
};

/* Encode a message into buf (>= GR_MSG_MAX). Returns total length, or 0 if it does not fit. */
size_t gr_msg_encode(void *buf, uint16_t verb, uint32_t seq, uint16_t rc, const void *pl, uint16_t len);
/* Validate a received packet. Returns GR_RC_OK and fills hdr, pl and len, or a GR_RC_* error. */
int gr_msg_decode(const void *buf, size_t n, struct gr_hdr *hdr, const void **pl, uint16_t *len);
const char *gr_rc_name(int rc);
const char *gr_tstate_name(uint32_t s);
const char *gr_estate_name(uint32_t s);
#endif
