// SPDX-License-Identifier: MIT
/* M7 acceptance: the classifier encodes the census table (r13-rc-census.md D) and the backlog's
 * alert split: 0x1b/0x1f not-alert; 0x56/0x5b/0x40/0x63 alert; TIMEOUT escalate. */
#include "../lib/gr_taxonomy.h"
#include "gr_test.h"

#include <string.h>

int main(void)
{
    struct gr_class c;

    /* backlog: not-alert */
    c = gr_classify_status(GR_OP_CONTROL, GR_CMD_EVICT_CTX, 0x1b);
    CHECK_EQ(c.alert, GR_ALERT_NONE); CHECK_EQ(c.disp, GR_DISP_EXPECTED);
    c = gr_classify_status(GR_OP_CONTROL, GR_CMD_CHANNEL_STOP, 0x1f);
    CHECK_EQ(c.alert, GR_ALERT_NONE); CHECK_EQ(c.disp, GR_DISP_EXPECTED);
    c = gr_classify_status(GR_OP_ALLOC, GR_CLASS_CHANNEL_TURING, 0x1f);
    CHECK_EQ(c.alert, GR_ALERT_NONE); CHECK_EQ(c.disp, GR_DISP_RETRY);
    c = gr_classify_status(GR_OP_ANY, 0, 0x1b);
    CHECK_EQ(c.alert, GR_ALERT_NONE);
    c = gr_classify_status(GR_OP_ANY, 0, 0x1f);
    CHECK_EQ(c.alert, GR_ALERT_NONE);

    /* backlog: alert; census disposition kept alongside */
    c = gr_classify_status(GR_OP_ALLOC, GR_CLASS_COPY_C3B5, 0x56);
    CHECK_EQ(c.alert, GR_ALERT_ALERT); CHECK_EQ(c.disp, GR_DISP_RETRY);
    c = gr_classify_status(GR_OP_CONTROL, GR_CMD_SET_TOKEN_NOTIF, 0x5b);
    CHECK_EQ(c.alert, GR_ALERT_ALERT); CHECK_EQ(c.disp, GR_DISP_RETRY);
    c = gr_classify_status(GR_OP_ALLOC, GR_CLASS_CHANNEL_TURING, 0x40);
    CHECK_EQ(c.alert, GR_ALERT_ALERT); CHECK_EQ(c.disp, GR_DISP_SESSION);
    c = gr_classify_status(GR_OP_MAP_MEM, 0, 0x63);
    CHECK_EQ(c.alert, GR_ALERT_ALERT); CHECK_EQ(c.disp, GR_DISP_SESSION);

    /* TIMEOUT escalates */
    c = gr_classify_status(GR_OP_DISPATCH, 0, GR_ST_TIMEOUT);
    CHECK_EQ(c.alert, GR_ALERT_ESCALATE); CHECK_EQ(c.disp, GR_DISP_WATCHDOG);

    /* success and unknowns */
    c = gr_classify_status(GR_OP_ALLOC, 0, 0);
    CHECK_EQ(c.alert, GR_ALERT_NONE); CHECK_EQ(c.disp, GR_DISP_OK);
    c = gr_classify_status(GR_OP_ALLOC, 0, 0x22);
    CHECK_EQ(c.alert, GR_ALERT_ALERT); CHECK_EQ(c.disp, GR_DISP_UNKNOWN);
    c = gr_classify_status(GR_OP_CONTROL, 0, GR_ST_UNTOUCHED);
    CHECK_EQ(c.disp, GR_DISP_SESSION);
    CHECK(c.why != NULL && strlen(c.why) > 0);

    /* kernel-log / spine.log lines, verbatim shapes from the census */
    c = gr_classify_line("rt RM_CONTROL cmd=0x2080012c status=0x1b", GR_PHASE_RUN);
    CHECK_EQ(c.alert, GR_ALERT_NONE); CHECK_EQ(c.disp, GR_DISP_EXPECTED);
    c = gr_classify_line("rt RM_ALLOC class=0xc46f status=0x40", GR_PHASE_RUN);
    CHECK_EQ(c.alert, GR_ALERT_ALERT); CHECK_EQ(c.disp, GR_DISP_SESSION);
    c = gr_classify_line("rt RM_ALLOC class=0xc3b5 status=0x56", GR_PHASE_RUN);
    CHECK_EQ(c.alert, GR_ALERT_ALERT); CHECK_EQ(c.disp, GR_DISP_RETRY);
    c = gr_classify_line("rt RM_CONTROL cmd=0xc36f010a status=0x5b", GR_PHASE_RUN);
    CHECK_EQ(c.alert, GR_ALERT_ALERT);
    c = gr_classify_line("NVRM: RC triggered 1 8 1f 120010000", GR_PHASE_TEARDOWN);
    CHECK_EQ(c.alert, GR_ALERT_NONE); CHECK_EQ(c.disp, GR_DISP_EXPECTED);
    c = gr_classify_line("NVRM: RC triggered 1 8 1f 120010000", GR_PHASE_RUN);
    CHECK_EQ(c.alert, GR_ALERT_ESCALATE);
    c = gr_classify_line("RC triggered 1 b 20 0", GR_PHASE_RUN);
    CHECK_EQ(c.alert, GR_ALERT_ALERT); CHECK_EQ(c.disp, GR_DISP_WATCHDOG);
    c = gr_classify_line("RC triggered 1 b 1f 0", GR_PHASE_RUN);
    CHECK_EQ(c.disp, GR_DISP_SESSION);
    c = gr_classify_line("RC triggered 1 a 45 0", GR_PHASE_RUN);
    CHECK_EQ(c.alert, GR_ALERT_ALERT); CHECK_EQ(c.disp, GR_DISP_WATCHDOG);
    c = gr_classify_line("RC triggered 1 a 99 0", GR_PHASE_RUN);
    CHECK_EQ(c.disp, GR_DISP_UNKNOWN);
    c = gr_classify_line("P55 GR BURST fail=1 finalGET3=2 sem3=0000 last=1f000000", GR_PHASE_RUN);
    CHECK_EQ(c.alert, GR_ALERT_ESCALATE);
    c = gr_classify_line("watch Timeout after 12000 ms", GR_PHASE_RUN);
    CHECK_EQ(c.alert, GR_ALERT_ESCALATE);
    c = gr_classify_line("P74 RESK41 ms=100.1 comp=55aa0001", GR_PHASE_RUN);
    CHECK_EQ(c.alert, GR_ALERT_NONE);
    c = gr_classify_line(NULL, GR_PHASE_RUN);
    CHECK_EQ(c.alert, GR_ALERT_NONE);

    /* tally */
    {
        struct gr_tally t;
        memset(&t, 0, sizeof t);
        gr_tally_add(&t, gr_classify_status(GR_OP_ANY, 0, 0x56));
        gr_tally_add(&t, gr_classify_status(GR_OP_DISPATCH, 0, GR_ST_TIMEOUT));
        gr_tally_add(&t, gr_classify_status(GR_OP_CONTROL, GR_CMD_EVICT_CTX, 0x1b));
        CHECK_EQ(t.alert, 1); CHECK_EQ(t.escalate, 1); CHECK_EQ(t.none, 1);
        CHECK_EQ(t.by_disp[GR_DISP_EXPECTED], 1);
    }
    CHECK(strcmp(gr_alert_name(GR_ALERT_ESCALATE), "escalate") == 0);
    CHECK(strcmp(gr_disp_name(GR_DISP_SESSION), "session") == 0);
    TEST_DONE("test_taxonomy");
}
