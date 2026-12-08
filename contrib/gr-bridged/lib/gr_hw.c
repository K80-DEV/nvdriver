// SPDX-License-Identifier: MIT
#include "gr_hw.h"

/* probe74 W74_FULL words, copied verbatim (rmapi_probe74.c, "round-68" block). The names are
 * only labels for the method offsets the headers encode (0x000, host 0x05c x5, 0x2b4, 0x2bc);
 * the values are the certified ones, not re-derived. */
#define M_SET_OBJECT 0x20012000u   /* 1 dword @0x000 */
#define M_SEM_ADDR 0x20050017u     /* 5 dwords @0x05c: addr lo/hi, payload lo/hi, execute */
#define M_SEM_EXEC 0x01100001u
#define M_SEND_PCAS_A 0x200120ADu  /* 1 dword @0x2b4: QMD address >> 8 */
#define M_SEND_PCAS_B 0x200120AFu  /* 1 dword @0x2bc */
#define M_PCAS_LAUNCH 3u

static void fence(const struct gr_hw_view *v)
{
    if (v->fence)
        v->fence();
    else
        __sync_synchronize();
}

uint32_t gr_hw_get(const struct gr_hw_view *v) { return v->userd[v->gp_get_off / 4]; }
uint32_t gr_hw_put(const struct gr_hw_view *v) { return v->userd[v->gp_put_off / 4]; }

uint32_t gr_hw_ring_free(const struct gr_hw_view *v)
{
    uint32_t mask = v->ring_entries - 1;
    return (gr_hw_get(v) - gr_hw_put(v) - 1u) & mask;
}

uint64_t gr_hw_comp_va(const struct gr_hw_view *v, uint32_t slot)
{
    return v->va_comp + (uint64_t)GR_COMP_BYTES * slot;
}

uint64_t gr_hw_read_comp(const struct gr_hw_view *v, uint32_t slot)
{
    return *(volatile uint64_t *)(v->comp + (uint64_t)GR_COMP_BYTES * slot);
}

int gr_hw_check_members(const struct gr_hw_view *v, const struct gr_member *m, unsigned n)
{
    unsigned i, j;
    if (n == 0 || n > GR_K_MAX)
        return -1;
    for (i = 0; i < n; i++) {
        if (m[i].win_off % 4 || (uint64_t)m[i].win_off + GR_WIN_FLOOR > v->pb_bytes)
            return -1;
        if ((uint64_t)(m[i].qmd_slot + 1) * GR_QMD_BYTES > v->qmd_bytes)
            return -1;
        if ((uint64_t)(m[i].comp_slot + 1) * GR_COMP_BYTES > v->comp_bytes)
            return -1;
        for (j = 0; j < i; j++) {
            uint32_t a = m[i].win_off, b = m[j].win_off;
            if ((a > b ? a - b : b - a) < GR_WIN_FLOOR)
                return -1;
            if (m[i].qmd_slot == m[j].qmd_slot || m[i].comp_slot == m[j].comp_slot)
                return -1;
        }
    }
    return 0;
}

void gr_hw_write_window(const struct gr_hw_view *v, const struct gr_member *m)
{
    volatile uint32_t *w = (volatile uint32_t *)((volatile uint8_t *)v->pb + m->win_off);
    uint64_t sa = gr_hw_comp_va(v, m->comp_slot);
    uint64_t qa = v->va_qmd + (uint64_t)GR_QMD_BYTES * m->qmd_slot;
    w[0] = M_SET_OBJECT;
    w[1] = v->gr_class;
    w[2] = M_SEM_ADDR;
    w[3] = (uint32_t)(sa & 0xffffffffu);
    w[4] = (uint32_t)(sa >> 32);
    w[5] = m->payload;
    w[6] = 0;
    w[7] = M_SEM_EXEC;
    w[8] = M_SEND_PCAS_A;
    w[9] = (uint32_t)(qa >> 8);
    w[10] = M_SEND_PCAS_B;
    w[11] = M_PCAS_LAUNCH;
}

int gr_hw_publish(const struct gr_hw_view *v, const struct gr_member *m, unsigned n)
{
    unsigned i;
    uint32_t mask = v->ring_entries - 1;
    uint64_t ek[GR_K_MAX];
    if (gr_hw_check_members(v, m, n) || gr_hw_ring_free(v) < n)
        return -1;
    for (i = 0; i < n; i++)
        if (v->gp_entry(v->va_pb + m[i].win_off, GR_WIN_WORDS, 1, &ek[i]))
            return -1;
    for (i = 0; i < n; i++) {
        volatile uint8_t *q = v->qmd + (uint64_t)GR_QMD_BYTES * m[i].qmd_slot;
        uint32_t put;
        /* the slot may hold a previous job's payload: clear it so a stale value never reads as done */
        *(volatile uint64_t *)(v->comp + (uint64_t)GR_COMP_BYTES * m[i].comp_slot) = 0;
        fence(v);
        v->write_qmd((uint32_t *)(uintptr_t)q, v->va_code, v->va_cst, v->va_out,
                     gr_hw_comp_va(v, m[i].comp_slot), m[i].payload);
        fence(v);
        gr_hw_write_window(v, &m[i]);
        fence(v);
        put = gr_hw_put(v);
        v->ring[put & mask] = 0;
        fence(v);
        v->ring[put & mask] = ek[i];
        fence(v);
        v->userd[v->gp_put_off / 4] = (put + 1) & mask;
        fence(v);
    }
    *v->bell = v->chid;
    fence(v);
    if (v->after_bell)
        v->after_bell(v->ctx);
    return 0;
}
