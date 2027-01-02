/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/* Host test of partloop.c: its answer against the title's own strip search (0x1006A0-0x1006D9), stopped after two
 * passes over the strips without a match. Build: gcc -I port/src port/tests/partloop_test.c -o partloop_test */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define RECOMP_TYPES_H          /* the real one needs the whole game */
static uint8_t mem[0x200000];
static uint32_t g_esp, g_ecx;
#define MEM32(a) (*(uint32_t *)(void *)(mem + (a)))
#define MEM16(a) (*(uint16_t *)(void *)(mem + (a)))
#include "../src/partloop.c"
static int s_drawn;
void sub_00100570(void) { s_drawn++; g_esp += 8u; }

#define GFX   0x20000u
#define PART  0x100000u
#define STRIP 0x110000u
#define OBJ   0x120000u
#define STACK 0x130000u

static int title_ends(int n)
{
    uint32_t p = STRIP, end = STRIP + 16u * (uint32_t)n, want = 0xCu;
    int k, idle;
    for (k = 0; k < n; k++, p += 16u) {
        if (p == end) { p = STRIP; want = 0xEu; }
        for (idle = 0; MEM32(GFX + (uint32_t)((int16_t)MEM16(p + 6u) * 0x28) + 0x9B5Cu) != want; idle++) {
            if (idle > 3 * n) return 0;
            p += 16u;
            if (p == end) { p = STRIP; want = 0xEu; }
        }
    }
    return 1;
}

int main(void)
{
    static const uint32_t fmts[6] = { 0xC, 0xC, 0xE, 6, 0xF, 0xDEADC0EDu };
    uint32_t seed = 1u, bad = 0, stuck = 0, i, t;
    void (*hook)(void) = partloop_lookup(0x00100570u);
    if (!hook || partloop_lookup(0x001005D1u)) { puts("FAIL lookup"); return 1; }
    MEM32(OBJ + 8u) = PART; MEM32(PART + 0x4Cu) = STRIP; MEM32(STACK + 4u) = GFX;
#define RND(m) ((seed = seed * 1103515245u + 12345u) >> 16) % (m)
    for (t = 0; t < 200000u; t++) {
        int n = (int)(RND(9u)) - 1, ends, before = s_drawn;
        uint32_t kinds = 1u + RND(6u);
        for (i = 0; i < 24u; i++) { uint32_t f = RND(kinds); MEM32(GFX + (i - 4u) * 0x28u + 0x9B5Cu) = fmts[f]; }
        for (i = 0; i < 8u; i++) MEM16(STRIP + 16u * i + 6u) = (uint16_t)((int)(RND(24u)) - 4);
        MEM16(PART + 0x180u) = (uint16_t)n;
        ends = title_ends(n);
        g_esp = STACK; g_ecx = OBJ;
        hook();
        if (!ends) stuck++;
        if ((s_drawn != before) != ends || g_esp != STACK + 8u) bad++;
    }
    printf("%s: %u parts, %u would never end, %u wrong\n", bad || !stuck ? "FAIL" : "PASS", t, stuck, bad);
    return bad || !stuck;
}
