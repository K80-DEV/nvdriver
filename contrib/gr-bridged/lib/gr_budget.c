// SPDX-License-Identifier: MIT
#include "gr_budget.h"

#include <string.h>

void gr_budget_plan(const struct gr_budget_in *in, struct gr_budget_out *o)
{
    uint64_t ram = in->totalram_bytes, gpus = in->live_gpus ? in->live_gpus : 1;
    uint32_t w = in->workers ? in->workers : 1, per = in->max_k * in->win_frames;
    memset(o, 0, sizeof *o);
    o->sysmem_cap = gpus * GR_SYSMEM_PER_GPU;
    if (in->runtime_engines && ram / 2 > o->sysmem_cap)
        o->sysmem_cap = ram / 2;
    o->total_cap = ram - ram / 8;
    o->tsgs = 1;
    o->channels = 1;
    o->sysmem_bytes = GR_SPINE_SYSMEM_FRAMES * GR_FRAME;
    if (in->model == GR_MODEL_CHANNEL_PER_WORKER) {
        /* each extra worker: own TSG + channel + pb/ring/sem sysmem frames (probe74 sm3 shape) */
        o->tsgs = w;
        o->channels = w;
        o->sysmem_bytes += (uint64_t)(w - 1) * 3 * GR_FRAME;
    }
    o->chids_needed = o->channels;
    o->window_bytes = w * in->win_frames * in->max_k * in->win_stride;
    o->qmd_per_worker = in->qmd_count / w;
    o->comp_per_worker = in->comp_count / w;
    o->why = "ok";
    if (in->win_stride < 256)
        o->why = "window stride below the 256-byte floor";
    else if (in->win_frames < 2)
        o->why = "fewer than 2 rotation frames per worker";
    else if (in->model == GR_MODEL_SHARED_CHANNEL &&
             (uint64_t)in->win_first + o->window_bytes > in->pb_bytes)
        o->why = "window arenas exceed the pushbuffer frame";
    else if (in->model == GR_MODEL_SHARED_CHANNEL && o->qmd_per_worker < per)
        o->why = "QMD slots per worker below max_k * win_frames";
    else if (in->model == GR_MODEL_SHARED_CHANNEL && o->comp_per_worker < per)
        o->why = "completion slots per worker below max_k * win_frames";
    else if (o->sysmem_bytes + in->other_sysmem_bytes > o->sysmem_cap)
        o->why = "sysmem above the per-GPU budget";
    else if (o->sysmem_bytes + in->other_sysmem_bytes + in->file_bytes > o->total_cap)
        o->why = "file total above ram - ram/8";
    else if (o->channels > GR_TSG_CHANNELS_MAX)
        o->why = "more than 128 channels in one TSG";
    else if (in->chid_count && o->chids_needed + in->chids_in_use > in->chid_count)
        o->why = "not enough CHIDs (BAR0 0x2008)";
    o->ok = !strcmp(o->why, "ok");
}
