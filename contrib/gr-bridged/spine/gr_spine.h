/* SPDX-License-Identifier: MIT */
/* GR_PARK hook for the certified probe74 spine. UNTESTED ON HARDWARE: compiles and links here;
 * the park path has not been run on a GPU in this form (see docs/SPINE.md). */
#ifndef GR_SPINE_H
#define GR_SPINE_H
#include <stdint.h>

struct gr_spine_args {
    volatile uint32_t *pb3, *ring3, *userd3, *win, *qmd, *comp9;
    uint32_t chid3;
    uint64_t va_pb3, va_qmd, va_comp9, va_code, va_cst, va_out;
    int (*gp_entry)(uint64_t va, uint32_t dwords, int priv, uint64_t *out);
    void (*write_qmd)(uint32_t *w, uint64_t code, uint64_t cst, uint64_t out, uint64_t comp, uint32_t pay);
    void (*fence)(void);
};

/* Kernel code binary for the parked spine: $GR_CODE_BIN, else GR_CODE_BIN_DEFAULT. */
#define GR_CODE_BIN_DEFAULT "/opt/gr-bridged/spine/native_hello_sm70.bin"
const char *gr_spine_code_bin(void);
/* 1 when GR_PARK=1 is set in the environment (sudo -E keeps it; ledger section 89). */
int gr_park_requested(void);
/* Top of main(): when parking is requested, take the engine lock before any GPU node is
 * opened. Returns the lock fd, -2 when not parking, -1 when another owner holds the lock
 * (the caller exits 75 without touching the GPU). */
int gr_spine_preflight(void);
/* After the PD1 verdict: serve the v2 control plane on the live channel until DRAINED or
 * SIGTERM, then return so main() runs its normal free chain. */
int gr_spine_park(const struct gr_spine_args *a);
#endif
