/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/* Host test of texfree.c: arena headers are left alone, all others reach the original.
 * Build: gcc -I port/src port/tests/texfree_test.c -o texfree_test */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define RECOMP_TYPES_H          /* the real one needs the whole game */
static uint8_t mem[0x300000];
static uint32_t g_esp;
#define MEM32(a) (*(uint32_t *)(void *)(mem + ((a) & 0x7FFFFFFFu)))
#include "../src/texfree.c"
static uint32_t s_freed, s_nfreed;
void sub_0016ADC0(void) { s_freed = MEM32(g_esp + 4u); s_nfreed++; g_esp += 8u; }

#define START 0x210000u
#define END   0x2A0000u
#define STACK 0x100000u

int main(void)
{
    static const uint32_t edge[] = { 0, 4, START - 4, START, START + 4, END - 4, END, END + 4 };
    uint32_t seed = 1u, bad = 0, kept = 0, t;
    void (*hook)(void) = texfree_lookup(0x0016ADC0u);
    if (!hook || texfree_lookup(0x0016ADA0u)) { puts("FAIL lookup"); return 1; }
    for (t = 0; t < 200000u; t++) {
        uint32_t p, before = s_nfreed, mirror = t & 1u ? 0x80000000u : 0u, inside;
        int ready = t >= 1000u;   /* before the arena exists everything goes to the original */
        MEM32(0x203BE0u) = ready ? (START + 0x10u) | (t & 2u ? 0x80000000u : 0u) : 0u;
        MEM32(START + 0x18u) = START | (t & 4u ? 0x80000000u : 0u);
        MEM32(START + 0x1Cu) = END | (t & 4u ? 0x80000000u : 0u);
        seed = seed * 1103515245u + 12345u;
        p = t % 16u < 8u ? edge[t % 8u] : ((seed >> 8) % 0x2FFF00u) & ~3u;
        inside = ready && p >= START && p < END;
        g_esp = STACK; MEM32(STACK + 4u) = p | mirror;
        hook();
        if (inside) kept++;
        if ((s_nfreed == before) != !!inside || g_esp != STACK + 8u || (!inside && s_freed != (p | mirror))) bad++;
    }
    printf("%s: %u headers, %u of the arena left alone, %u wrong\n", bad || !kept ? "FAIL" : "PASS", t, kept, bad);
    return bad || !kept;
}
