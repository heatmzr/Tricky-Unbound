/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/* Host test of texforget.c: after a release no stage holds a freed header and no old address is left; textures that
 * are not the renderer's stay where they are. Build: gcc -I port/src port/tests/texforget_test.c -o texforget_test */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define RECOMP_TYPES_H          /* the real one needs the whole game */
static uint8_t mem[0x300000];
static uint32_t g_esp, g_ecx, g_seh_ebp;
#define MEM32(a) (*(uint32_t *)(void *)(mem + ((a) & 0x7FFFFFFFu)))
#define MEM16(a) (*(uint16_t *)(void *)(mem + ((a) & 0x7FFFFFFFu)))
#define PUSH32(sp, v) do { (sp) -= 4u; MEM32(sp) = (v); } while (0)
#include "../src/texforget.c"

#define GFX   0x20000u
#define DEV   0x50000u
#define BLOCK 0x200000u
#define OTHER 0x280000u         /* a header of somebody else */
#define STACK 0x100000u
static uint32_t s_block, s_n, s_bad, s_released;

void sub_001695C0(void)
{
    uint32_t stage = MEM32(g_esp + 4u), old = MEM32(DEV + 0xBA0u + 4u * stage);
    if (stage > 3u || MEM32(g_esp + 8u) || !old || s_released) s_bad++;
    MEM32(old) -= 0x80000u;
    MEM32(DEV + 0xBA0u + 4u * stage) = 0u;
    g_ecx = 0xBADu; g_seh_ebp = 0xBADu;
    g_esp += 12u;
}

void sub_000FA140(void)         /* as the title: needs its table whole, leaves the addresses */
{
    uint32_t i;
    if (g_ecx != GFX || g_seh_ebp != 0x1234u || MEM32(GFX + 0x9B4Cu) != s_n) s_bad++;
    for (i = 0; i < s_n; i++) {
        if (MEM32(GFX + 0x9B60u + 0x28u * i) != s_block + 0x14u * i) s_bad++;
        if (MEM32(s_block + 0x14u * i) != 0x40001u) s_bad++;     /* every reference of a stage given back */
    }
    MEM32(GFX + 0x9B4Cu) = 0u;
    s_released++;
    g_ecx = 0xBADu;
    g_esp += 4u;
}

int main(void)
{
    uint32_t seed = 1u, t, i, k, emptied = 0, kept = 0;
    void (*hook)(void) = texforget_lookup(0x000FA140u);
    if (!hook || texforget_lookup(0x000FA1B1u)) { puts("FAIL lookup"); return 1; }
#define RND(m) (((seed = seed * 1103515245u + 12345u) >> 16) % (m))
    MEM32(0x1776C0u) = DEV;
    for (t = 0; t < 20000u; t++) {
        uint32_t want[4];
        s_n = t % 50u ? RND(40u) : 1200u; s_block = BLOCK | (t & 1u ? 0x80000000u : 0u); s_released = 0;
        MEM32(GFX + 0x9B4Cu) = s_n;
        for (i = 0; i < s_n; i++) { MEM32(GFX + 0x9B60u + 0x28u * i) = s_block + 0x14u * i; MEM32(s_block + 0x14u * i) = 0x40001u; }
        MEM32(GFX + 0x9B60u + 0x28u * s_n) = 0x5A5A5A5Au;      /* one past the end: not ours to clear */
        MEM32(OTHER) = 0x40001u;
        for (k = 0; k < 4u; k++) {
            uint32_t kind = RND(3u), p = kind == 0u ? 0u : kind == 1u || !s_n ? OTHER : s_block + 0x14u * RND(s_n);
            MEM32(DEV + 0xBA0u + 4u * k) = p; MEM16(GFX + 0x20u + 2u * k) = (uint16_t)k;
            if (p) MEM32(p) += 0x80000u;
            want[k] = p == OTHER ? OTHER : 0u;
            if (p == OTHER) kept++; else if (p) emptied++;
        }
        g_esp = STACK; g_ecx = GFX; g_seh_ebp = 0x1234u;
        hook();
        if (g_esp != STACK + 4u || s_released != 1u) s_bad++;
        for (k = 0; k < 4u; k++) if (MEM32(DEV + 0xBA0u + 4u * k) != want[k]) s_bad++;
        for (i = 0; i < s_n; i++) if (MEM32(GFX + 0x9B60u + 0x28u * i)) s_bad++;
        if (MEM32(GFX + 0x9B60u + 0x28u * s_n) != 0x5A5A5A5Au) s_bad++;
    }
    printf("%s: %u releases, %u stages emptied, %u left alone, %u wrong\n", s_bad || !emptied || !kept ? "FAIL" : "PASS",
           t, emptied, kept, s_bad);
    return s_bad || !emptied || !kept;
}
