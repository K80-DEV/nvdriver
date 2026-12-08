/* SPDX-License-Identifier: MIT */
/* u32 ticket table. Tickets are issued monotonically from 1, skip 0 on wrap, and index a
 * fixed table by ticket % cap; a slot still holding an unreaped ticket makes the next issue
 * fail with BUSY instead of silently overwriting it. A ticket's record lives until it is
 * reaped (DONE/LOST) or its owner disconnects. */
#ifndef GR_TICKETS_H
#define GR_TICKETS_H
#include <stdint.h>

#define GR_TICKETS_CAP 1024u

struct gr_ticket {
    uint32_t id; /* 0 when the slot is free */
    uint32_t state; /* enum gr_tstate */
    uint32_t owner; /* client id; 0 = internal (warm-up) or orphaned */
    uint32_t payload;
    uint32_t got;    /* value read back */
    uint32_t status; /* taxonomy status when LOST */
    uint32_t flags;  /* GR_REAP_F_* */
    uint32_t worker;
    uint64_t comp_va;
    uint32_t comp_slot; /* index in the completion frame */
    uint32_t qmd_slot;
    uint64_t t_bell_us, t_done_us;
};

struct gr_tickets {
    struct gr_ticket t[GR_TICKETS_CAP];
    uint32_t next;
    uint32_t live;
};

void gr_tickets_init(struct gr_tickets *tt);
/* Returns the new ticket, or NULL when its slot is still occupied (caller answers BUSY). */
struct gr_ticket *gr_ticket_issue(struct gr_tickets *tt, uint32_t owner, uint32_t payload);
struct gr_ticket *gr_ticket_find(struct gr_tickets *tt, uint32_t id);
void gr_ticket_release(struct gr_tickets *tt, struct gr_ticket *t);
/* Owner went away: release finished tickets, orphan the rest (released when they finish). */
void gr_tickets_drop_owner(struct gr_tickets *tt, uint32_t owner);
#endif
