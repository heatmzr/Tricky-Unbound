/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/* texforget -- the addresses of freed textures are not kept. See texforget.h. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "recomp/recomp_types.h"
#include "texforget.h"

void sub_000FA140(void);    /* renderer: free all textures (thiscall renderer, no arguments) */
void sub_001695C0(void);    /* graphics library: SetTexture(stage, header), ret 8 */

#define DEVICE       0x001776C0u /* the graphics library's device ... */
#define DEV_TEXTURE  0xBA0u     /* ... and the header each of its 4 stages holds */
#define GFX_STAGE    0x20u      /* renderer: the texture number each stage has (int16), -1 none */
#define GFX_COUNT    0x9B4Cu    /* renderer: how many textures ... */
#define GFX_HEADER   0x9B60u    /* ... and their headers' addresses, one every 0x28 bytes */
#define HEADER_SIZE  0x14u      /* the headers are one block */
#define STAGES       4u
#define NO_ALIAS     0x7FFFFFFFu
#define MAX_TEXTURES 1200       /* the room for textures being loaded, 0x54C to 0x9B4C, 0x20 bytes each */

static int s_fix = -1;          /* XBOX_FIX_TEXFORGET: 1 (default), 0 the original; -1 not read yet */
static int s_logged;

void hook_texforget_000FA140(void);
void hook_texforget_000FA140(void)
{
    uint32_t gfx = g_ecx, ebp0 = g_seh_ebp, dev, first, k, held = 0;
    int32_t n = (int32_t)MEM32(gfx + GFX_COUNT), i;
    if (s_fix < 0) {
        const char *e = getenv("XBOX_FIX_TEXFORGET");
        s_fix = !(e && e[0] == '0');
        if (!s_fix) fprintf(stderr, "[MEM] XBOX_FIX_TEXFORGET=0 (the original release of textures)\n");
    }
    if (!s_fix || n <= 0 || n > MAX_TEXTURES) { sub_000FA140(); return; }
    first = MEM32(gfx + GFX_HEADER) & NO_ALIAS;
    dev = MEM32(DEVICE);
    for (k = 0; dev && k < STAGES; k++) {
        uint32_t p = MEM32(dev + DEV_TEXTURE + 4u * k);
        if (!p || (p & NO_ALIAS) - first >= (uint32_t)n * HEADER_SIZE) continue;
        held |= 1u << k;
        PUSH32(g_esp, 0u); PUSH32(g_esp, k); PUSH32(g_esp, 0u);     /* no texture, stage, fake return address */
        g_seh_ebp = ebp0;
        sub_001695C0();
        MEM16(gfx + GFX_STAGE + 2u * k) = 0xFFFFu;
    }
    if ((held & ~1u) && s_logged < 4) {
        s_logged++;
        fprintf(stderr, "[MEM] %d textures let go, stages still in use: %s%s%s-- emptied%s\n", (int)n,
                held & 2u ? "1 " : "", held & 4u ? "2 " : "", held & 8u ? "3 " : "",
                s_logged == 4 ? " (not logged any more)" : "");
    }
    g_ecx = gfx; g_seh_ebp = ebp0;
    sub_000FA140();
    for (i = 0; i < n; i++) MEM32(gfx + GFX_HEADER + 0x28u * (uint32_t)i) = 0u;
    {   /* the silent half, logged for the first releases */
        static int s_cleared_logged;
        if (s_cleared_logged < 6) {
            s_cleared_logged++;
            fprintf(stderr, "[MEM] %d texture addresses cleared%s\n", (int)n, s_cleared_logged == 6 ? " (not logged any more)" : "");
        }
    }
}

void (*texforget_lookup(unsigned int xbox_va))(void)
{
    if (xbox_va == 0x000FA140u) return hook_texforget_000FA140;
    return 0;
}
