/* SPDX-License-Identifier: MIT */
/* The memory the parked spine hands to the engine, and the arm-C publish sequence.
 *
 * Hardware encodings (GPFIFO entry, QMD bitfields) are NOT re-derived here: the spine passes
 * the certified probe74 functions gp_entry_kernel() and write_qmd() as function pointers, so
 * the daemon writes exactly the words the certified probe wrote. The simulator passes its own
 * (deliberately different) encoders and checks the method-window words, ordering and slot use.
 */
#ifndef GR_HW_H
#define GR_HW_H
#include <stdint.h>

#define GR_WIN_WORDS 12u        /* full-refresh window: SET_OBJECT, SEM, QMD launch */
#define GR_WIN_FLOOR 256u       /* proven minimum window stride (bytes) */
#define GR_WIN_STRIDE_TESTED 512u /* stride probe74 arm C used */
#define GR_QMD_BYTES 256u
#define GR_COMP_BYTES 8u
#define GR_K_MAX 4u

struct gr_hw_view {
    volatile uint32_t *pb;  /* pushbuffer frame holding the private windows (probe74 PB3) */
    uint64_t va_pb;
    uint32_t pb_bytes;
    volatile uint64_t *ring; /* GPFIFO ring (probe74 RING3) */
    uint32_t ring_entries;   /* 64: GP_PUT/GET are masked & (ring_entries - 1) */
    volatile uint32_t *userd; /* USERD (probe74 mud3) */
    uint32_t gp_get_off, gp_put_off; /* 0x88, 0x8c */
    volatile uint32_t *bell; /* doorbell word: window mapping + 0x90 */
    uint32_t chid;
    volatile uint8_t *qmd; /* QMD frame (probe74 frame 15) */
    uint64_t va_qmd;
    uint32_t qmd_bytes;
    volatile uint8_t *comp; /* completion frame (probe74 COMP9, frame 18) */
    uint64_t va_comp;
    uint32_t comp_bytes;
    uint64_t va_code, va_cst, va_out;
    uint32_t gr_class; /* compute class bound by SET_OBJECT (0xC5C0) */
    int (*gp_entry)(uint64_t va, uint32_t dwords, int priv, uint64_t *out);
    void (*write_qmd)(uint32_t *w, uint64_t code, uint64_t cst, uint64_t out, uint64_t comp, uint32_t pay);
    void (*fence)(void);                       /* __sync_synchronize + sfence on x86 */
    void (*after_bell)(void *ctx);             /* simulator hook; NULL on hardware */
    void (*sync)(void *ctx, uint64_t now_us);  /* simulator hook; NULL on hardware */
    void *ctx;
};

struct gr_member {
    uint32_t win_off;   /* byte offset of this member's window in pb */
    uint32_t qmd_slot;  /* 256-byte slot in the QMD frame */
    uint32_t comp_slot; /* 8-byte slot in the completion frame */
    uint32_t payload;
};

/* Ring entries free for new pushes ((GET - PUT - 1) mod ring). */
uint32_t gr_hw_ring_free(const struct gr_hw_view *v);
/* Checks every member fits its frame and no two members share a window, QMD or comp slot. */
int gr_hw_check_members(const struct gr_hw_view *v, const struct gr_member *m, unsigned n);
/* Write the 12-word full-refresh window for one member (probe74 W74_FULL, word for word). */
void gr_hw_write_window(const struct gr_hw_view *v, const struct gr_member *m);
/* arm-C publish: per member clear comp slot, QMD, window, ring entry (clear-then-write), PUT+1;
 * then exactly one doorbell after the last push. Returns 0, or -1 if the ring lacks space or a
 * member is invalid (nothing written in that case). */
int gr_hw_publish(const struct gr_hw_view *v, const struct gr_member *m, unsigned n);
uint64_t gr_hw_comp_va(const struct gr_hw_view *v, uint32_t slot);
uint64_t gr_hw_read_comp(const struct gr_hw_view *v, uint32_t slot);
uint32_t gr_hw_get(const struct gr_hw_view *v);
uint32_t gr_hw_put(const struct gr_hw_view *v);
#endif
