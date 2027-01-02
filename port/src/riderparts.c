/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/* riderparts -- a rider whose head, body or board file was refused keeps only the parts it has. See riderparts.h. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "recomp/recomp_types.h"
#include "riderparts.h"

void sub_00108B80(void);    /* collect the texture names of a rider's parts (this = model, arg = name list), ret 4 */

#define MODEL_LODS  0x3D3Cu /* model: its detail levels ... */
#define MODEL_NLODS 0x3D40u /* ... and how many */
#define LOD_SIZE    0x5900u /* a detail level: +0 number of parts, +4 the parts */
#define PART_SIZE   0x58u
#define PART_DATA   0xCu    /* part: its model data, 0 = never filled in */

static int s_fix = -1;      /* XBOX_FIX_RIDERPARTS: 1 (default), 0 the original; -1 not read yet */
static int s_logged;

void hook_riderparts_00108B80(void);
void hook_riderparts_00108B80(void)
{
    uint32_t model = g_ecx, lods = MEM32(model + MODEL_LODS), i, missing = 0, all = 0;
    int32_t nlods = (int32_t)MEM32(model + MODEL_NLODS);
    if (s_fix < 0) {
        const char *e = getenv("XBOX_FIX_RIDERPARTS");
        s_fix = !(e && e[0] == '0');
        if (!s_fix) fprintf(stderr, "[MEM] XBOX_FIX_RIDERPARTS=0 (the original handling of missing rider parts)\n");
    }
    for (i = 0; s_fix && lods && nlods > 0 && i < (uint32_t)nlods; i++) {
        uint32_t lod = lods + i * LOD_SIZE, parts = MEM32(lod + 4u);
        int32_t n = (int32_t)MEM32(lod), had = n;
        /* parts fill the first free place, so the ones that never came are the last */
        while (n > 0 && (!parts || !MEM32(parts + (uint32_t)(n - 1) * PART_SIZE + PART_DATA))) n--;
        if (n != had) { MEM32(lod) = (uint32_t)n; missing += (uint32_t)(had - n); }
        if (had > 0) all += (uint32_t)had;
    }
    if (missing && s_logged < 8) {
        s_logged++;
        fprintf(stderr, "[MEM] rider model %08X: %u of %u parts have no model data (file refused, game arena full?); left out%s\n",
                model, missing, all, s_logged == 8 ? " -- not logged any more" : "");
    }
    sub_00108B80();
}

void (*riderparts_lookup(unsigned int xbox_va))(void)
{
    if (xbox_va == 0x00108B80u) return hook_riderparts_00108B80;
    return 0;
}
