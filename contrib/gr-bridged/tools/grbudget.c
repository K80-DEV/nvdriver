// SPDX-License-Identifier: MIT
/* grbudget: print the M5 page budget for W workers on this host.
 *   grbudget [--workers=N] [--max-k=K] [--gpus=G] [--runtime-engines] [--chid-count=N]
 *            [--ram-bytes=B] [--other-sysmem=B] [--per-worker-channel]
 * RAM defaults to MemTotal from /proc/meminfo. Exit 0 when the plan fits. */
#include "../lib/gr_budget.h"
#include "../lib/gr_engine.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t memtotal(void)
{
    FILE *f = fopen("/proc/meminfo", "r");
    char k[64];
    unsigned long long v = 0;
    if (!f)
        return 0;
    while (fscanf(f, "%63s %llu kB\n", k, &v) == 2)
        if (!strcmp(k, "MemTotal:"))
            break;
    fclose(f);
    return (uint64_t)v * 1024;
}

int main(int argc, char **argv)
{
    struct gr_engine_cfg c;
    struct gr_budget_in in;
    struct gr_budget_out o;
    int i;
    gr_engine_cfg_defaults(&c);
    memset(&in, 0, sizeof in);
    in.totalram_bytes = memtotal();
    in.live_gpus = 1;
    in.workers = 1;
    in.max_k = c.max_k;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strncmp(a, "--workers=", 10)) in.workers = (uint32_t)strtoul(a + 10, 0, 0);
        else if (!strncmp(a, "--max-k=", 8)) in.max_k = (uint32_t)strtoul(a + 8, 0, 0);
        else if (!strncmp(a, "--gpus=", 7)) in.live_gpus = (uint32_t)strtoul(a + 7, 0, 0);
        else if (!strcmp(a, "--runtime-engines")) in.runtime_engines = 1;
        else if (!strncmp(a, "--chid-count=", 13)) in.chid_count = (uint32_t)strtoul(a + 13, 0, 0);
        else if (!strncmp(a, "--ram-bytes=", 12)) in.totalram_bytes = strtoull(a + 12, 0, 0);
        else if (!strncmp(a, "--other-sysmem=", 15)) in.other_sysmem_bytes = strtoull(a + 15, 0, 0);
        else if (!strcmp(a, "--per-worker-channel")) in.model = GR_MODEL_CHANNEL_PER_WORKER;
        else { fprintf(stderr, "grbudget: unknown option %s\n", a); return 2; }
    }
    in.win_frames = c.win_frames;
    in.win_stride = c.win_stride;
    in.qmd_count = c.qmd_count;
    in.comp_count = c.comp_count;
    in.win_first = c.win_first;
    in.pb_bytes = 0x10000;
    gr_budget_plan(&in, &o);
    printf("model=%s workers=%u max_k=%u ram=%llu sysmem=%llu sysmem_cap=%llu total_cap=%llu tsgs=%u channels=%u "
           "chid_count=%u window_bytes=%u qmd_per_worker=%u comp_per_worker=%u verdict=%s\n",
           in.model ? "channel-per-worker(design)" : "shared-channel", in.workers, in.max_k,
           (unsigned long long)in.totalram_bytes, (unsigned long long)o.sysmem_bytes,
           (unsigned long long)o.sysmem_cap, (unsigned long long)o.total_cap, o.tsgs, o.channels, in.chid_count,
           o.window_bytes, o.qmd_per_worker, o.comp_per_worker, o.why);
    return o.ok ? 0 : 1;
}
