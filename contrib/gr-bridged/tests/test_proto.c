// SPDX-License-Identifier: MIT
#include "../lib/gr_proto.h"
#include "../lib/gr_tickets.h"
#include "gr_test.h"

#include <string.h>

int main(void)
{
    unsigned char b[GR_MSG_MAX + 8];
    struct gr_hdr h;
    const void *pl;
    uint16_t len;
    struct gr_submit_req q = {GR_KIND_PROBE, 0x1234, 2, 0}, q2;
    size_t n = gr_msg_encode(b, GR_V_SUBMIT, 77, 0, &q, sizeof q);
    static struct gr_tickets tt;
    struct gr_ticket *t, *t1, *t2;
    unsigned i;

    CHECK_EQ(n, sizeof h + sizeof q);
    CHECK_EQ(gr_msg_decode(b, n, &h, &pl, &len), GR_RC_OK);
    CHECK_EQ(h.verb, GR_V_SUBMIT); CHECK_EQ(h.seq, 77); CHECK_EQ(len, sizeof q);
    memcpy(&q2, pl, sizeof q2);
    CHECK_EQ(q2.payload_ref, 0x1234); CHECK_EQ(q2.count, 2);
    CHECK_EQ(gr_msg_decode(b, 3, &h, &pl, &len), GR_RC_BAD_MSG);       /* short */
    CHECK_EQ(gr_msg_decode(b, n - 1, &h, &pl, &len), GR_RC_BAD_MSG);   /* len mismatch */
    CHECK_EQ(gr_msg_decode(b, n + 1, &h, &pl, &len), GR_RC_BAD_MSG);
    b[0] ^= 1;
    CHECK_EQ(gr_msg_decode(b, n, &h, &pl, &len), GR_RC_BAD_MSG);       /* magic */
    b[0] ^= 1;
    b[4] = 9;
    CHECK_EQ(gr_msg_decode(b, n, &h, &pl, &len), GR_RC_BAD_VERSION);
    CHECK_EQ(gr_msg_encode(b, 1, 1, 0, b, GR_MSG_MAX), 0);               /* oversize refused */
    CHECK(strcmp(gr_rc_name(GR_RC_UNKNOWN_VERB), "unknown-verb") == 0);
    CHECK(strcmp(gr_rc_name(99), "?") == 0);
    CHECK(strcmp(gr_tstate_name(GR_T_LOST), "lost") == 0);

    /* tickets: monotone, never 0, wrap skips 0, occupied slot -> NULL (BUSY) */
    gr_tickets_init(&tt);
    t = gr_ticket_issue(&tt, 1, 0x10);
    CHECK(t && t->id == 1 && t->payload == 0x11 && t->state == GR_T_QUEUED);
    tt.next = 0xffffffffu;
    t1 = gr_ticket_issue(&tt, 1, 2);
    t2 = gr_ticket_issue(&tt, 1, 2);
    CHECK(t1 && t1->id == 0xffffffffu);
    CHECK(t2 == NULL); /* next is 1 and ticket 1 is still live */
    gr_ticket_release(&tt, t);
    t2 = gr_ticket_issue(&tt, 1, 2);
    CHECK(t2 && t2->id == 1);
    CHECK(gr_ticket_find(&tt, 0) == NULL);
    CHECK(gr_ticket_find(&tt, 1 + GR_TICKETS_CAP) == NULL);
    gr_tickets_init(&tt);
    for (i = 0; i < GR_TICKETS_CAP; i++)
        CHECK(gr_ticket_issue(&tt, 1 + (i & 1), 0) != NULL);
    CHECK(gr_ticket_issue(&tt, 1, 0) == NULL);
    CHECK_EQ(tt.live, GR_TICKETS_CAP);
    for (i = 0; i < GR_TICKETS_CAP; i += 2)
        tt.t[(i + 1) % GR_TICKETS_CAP].state = GR_T_DONE;
    gr_tickets_drop_owner(&tt, 1); /* owner 1 holds odd ids: DONE ones released */
    CHECK_EQ(tt.live, GR_TICKETS_CAP / 2);
    TEST_DONE("test_proto");
}
