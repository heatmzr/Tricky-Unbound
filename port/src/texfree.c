/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/* texfree -- a texture header of the game arena is not freed into the graphics library's heap. See texfree.h. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "recomp/recomp_types.h"
#include "texfree.h"

void sub_0016ADC0(void);    /* graphics library: free a resource (header), ret 4 */

#define ARENA       0x00203BE0u /* the game arena's control block ... */
#define ARENA_START 8u          /* ... its first ... */
#define ARENA_END   0xCu        /* ... and last block */
#define NO_ALIAS    0x7FFFFFFFu /* arena blocks are used through the 0x80000000 mirror as well */

static int s_fix = -1;          /* XBOX_FIX_TEXFREE: 1 (default), 0 the original; -1 not read yet */
static int s_logged;

static int in_arena(uint32_t p)
{
    uint32_t h = MEM32(ARENA);
    p &= NO_ALIAS;
    return h && p >= (MEM32(h + ARENA_START) & NO_ALIAS) && p < (MEM32(h + ARENA_END) & NO_ALIAS);
}

void hook_texfree_0016ADC0(void);
void hook_texfree_0016ADC0(void)
{
    uint32_t p = MEM32(g_esp + 4u);
    if (s_fix < 0) {
        const char *e = getenv("XBOX_FIX_TEXFREE");
        s_fix = !(e && e[0] == '0');
        if (!s_fix) fprintf(stderr, "[MEM] XBOX_FIX_TEXFREE=0 (the original freeing of graphics resources)\n");
    }
    if (!s_fix || !in_arena(p)) { sub_0016ADC0(); return; }
    if (s_logged < 8) {
        s_logged++;
        fprintf(stderr, "[MEM] graphics header %08X is game arena memory: not freed (%08X %08X %08X %08X %08X)%s\n", p,
                MEM32(p), MEM32(p + 4u), MEM32(p + 8u), MEM32(p + 12u), MEM32(p + 16u),
                s_logged == 8 ? " -- not logged any more" : "");
    }
    g_esp += 8u;                /* skipped: fake return address + 1 argument */
}

void (*texfree_lookup(unsigned int xbox_va))(void)
{
    if (xbox_va == 0x0016ADC0u) return hook_texfree_0016ADC0;
    return 0;
}
