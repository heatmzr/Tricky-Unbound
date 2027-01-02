/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/* partloop -- a rider part whose textures were never loaded is not drawn. See partloop.h. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "recomp/recomp_types.h"
#include "partloop.h"

void sub_00100570(void);    /* rider part object: draw (thiscall object, arg gfx, ret 4) */

#define OBJ_PART     8u         /* object: its part */
#define PART_STRIPS  0x4Cu      /* part: its strips, 16 bytes each ... */
#define PART_NSTRIPS 0x180u     /* ... and how many (int16) */
#define STRIP_TEX    6u         /* strip: its texture (int16) */
#define GFX_TEX_FMT  0x9B5Cu    /* renderer: the textures' formats, one every 0x28 bytes */
#define FMT_DXT1     0xCu
#define FMT_DXT3     0xEu

static int s_fix = -1;          /* XBOX_FIX_PARTLOOP: 1 (default), 0 the original; -1 not read yet */
static int s_logged;

/* Whether the draw's search for the next strip ends (the same reads as its own). */
static int search_ends(uint32_t gfx, uint32_t part)
{
    int32_t n = (int16_t)MEM16(part + PART_NSTRIPS), i, first = 0;
    uint32_t strips = MEM32(part + PART_STRIPS);
    for (i = 0; i < n; i++) {
        int32_t tex = (int16_t)MEM16(strips + (uint32_t)i * 16u + STRIP_TEX);
        uint32_t fmt = MEM32(gfx + (uint32_t)(tex * 0x28) + GFX_TEX_FMT);
        if (fmt == FMT_DXT3) return 1;
        if (fmt == FMT_DXT1) first++;
    }
    return first >= n;
}

static void hook_partloop_00100570(void)
{
    uint32_t gfx = MEM32(g_esp + 4u), part = MEM32(g_ecx + OBJ_PART);
    if (search_ends(gfx, part)) { sub_00100570(); return; }
    if (!s_logged) {
        s_logged = 1;
        fprintf(stderr, "[MEM] rider part %08X: its textures were not loaded; this rider part is not drawn -- logged once\n", part);
    }
    g_esp += 8u;                /* skipped: fake return address + 1 argument */
}

void (*partloop_lookup(unsigned int xbox_va))(void)
{
    if (xbox_va != 0x00100570u) return 0;
    if (s_fix < 0) {
        const char *e = getenv("XBOX_FIX_PARTLOOP");
        s_fix = !(e && e[0] == '0');
        if (!s_fix) fprintf(stderr, "[MEM] XBOX_FIX_PARTLOOP=0 (the original draw of rider parts)\n");
    }
    return s_fix ? hook_partloop_00100570 : 0;
}
