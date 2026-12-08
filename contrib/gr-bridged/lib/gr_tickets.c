// SPDX-License-Identifier: MIT
#include "gr_tickets.h"

#include "gr_proto.h"

#include <string.h>

void gr_tickets_init(struct gr_tickets *tt)
{
    memset(tt, 0, sizeof *tt);
    tt->next = 1;
}

struct gr_ticket *gr_ticket_issue(struct gr_tickets *tt, uint32_t owner, uint32_t payload)
{
    uint32_t id = tt->next;
    struct gr_ticket *t = &tt->t[id % GR_TICKETS_CAP];
    if (t->id != 0)
        return NULL;
    tt->next = id + 1;
    if (tt->next == 0)
        tt->next = 1;
    memset(t, 0, sizeof *t);
    t->id = id;
    t->state = GR_T_QUEUED;
    t->owner = owner;
    t->payload = payload | 1u;
    tt->live++;
    return t;
}

struct gr_ticket *gr_ticket_find(struct gr_tickets *tt, uint32_t id)
{
    struct gr_ticket *t;
    if (id == 0)
        return NULL;
    t = &tt->t[id % GR_TICKETS_CAP];
    return t->id == id ? t : NULL;
}

void gr_ticket_release(struct gr_tickets *tt, struct gr_ticket *t)
{
    if (t->id) {
        t->id = 0;
        t->state = GR_T_FREE;
        tt->live--;
    }
}

void gr_tickets_drop_owner(struct gr_tickets *tt, uint32_t owner)
{
    uint32_t i;
    if (!owner)
        return;
    for (i = 0; i < GR_TICKETS_CAP; i++) {
        struct gr_ticket *t = &tt->t[i];
        if (!t->id || t->owner != owner)
            continue;
        if (t->state == GR_T_DONE || t->state == GR_T_LOST)
            gr_ticket_release(tt, t);
        else
            t->owner = 0;
    }
}
