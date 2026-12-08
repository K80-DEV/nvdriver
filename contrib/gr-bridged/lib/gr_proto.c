// SPDX-License-Identifier: MIT
#include "gr_proto.h"

#include <string.h>

size_t gr_msg_encode(void *buf, uint16_t verb, uint32_t seq, uint16_t rc, const void *pl, uint16_t len)
{
    struct gr_hdr h = {GR_PROTO_MAGIC, GR_PROTO_VERSION, verb, seq, rc, len};
    if (sizeof h + (size_t)len > GR_MSG_MAX)
        return 0;
    memcpy(buf, &h, sizeof h);
    if (len)
        memcpy((char *)buf + sizeof h, pl, len);
    return sizeof h + len;
}

int gr_msg_decode(const void *buf, size_t n, struct gr_hdr *hdr, const void **pl, uint16_t *len)
{
    if (n < sizeof *hdr)
        return GR_RC_BAD_MSG;
    memcpy(hdr, buf, sizeof *hdr);
    if (hdr->magic != GR_PROTO_MAGIC)
        return GR_RC_BAD_MSG;
    if (hdr->version != GR_PROTO_VERSION)
        return GR_RC_BAD_VERSION;
    if ((size_t)hdr->len != n - sizeof *hdr)
        return GR_RC_BAD_MSG;
    *pl = (const char *)buf + sizeof *hdr;
    *len = hdr->len;
    return GR_RC_OK;
}

const char *gr_rc_name(int rc)
{
    static const char *n[] = {"ok", "unknown-verb", "bad-msg", "bad-version", "busy", "draining", "no-ticket", "fault", "bad-kind"};
    return (rc >= 0 && rc < (int)(sizeof n / sizeof n[0])) ? n[rc] : "?";
}

const char *gr_tstate_name(uint32_t s)
{
    static const char *n[] = {"free", "queued", "inflight", "done", "lost"};
    return s < sizeof n / sizeof n[0] ? n[s] : "?";
}

const char *gr_estate_name(uint32_t s)
{
    static const char *n[] = {"starting", "run", "draining", "drained", "fault"};
    return s < sizeof n / sizeof n[0] ? n[s] : "?";
}
