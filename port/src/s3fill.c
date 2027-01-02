/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr
 *
 * s3fill.c -- refills one patch slot of a course while racing (s3link.c).
 *
 * The filling is the course loader's own loop (0x0F7D40 to 0x0F8626). That is the game's code, so it is not here:
 * port/tools/fork/make_s3fill.py cuts it from your own translated game, into src/recomp/gen/s3fill_loop.inc. Only the
 * frame around it is in this file.
 */
#define RECOMP_GENERATED_CODE
#include "recomp/gen/recomp_funcs.h"
#include "s3fill.h"
#ifndef RECOMP_LOC
#define RECOMP_LOC(a) ((void)0)   /* no probes in this copy */
#endif

/* Fill the 0x340 bytes of vertex data at `out` for the resolved patch record `patch`, as the course
 * loader does at load. r: the course render object the loader ran with (its +0x9CD0 lightmap table). */
void s3fill_patch(uint32_t r, uint32_t patch, uint32_t out)
{
    uint32_t sv_eax = eax, sv_ebx = ebx, sv_ecx = ecx, sv_edx = edx, sv_esi = esi, sv_edi = edi, sv_esp = esp;
    uint32_t sv_seh = g_seh_ebp, ebp = g_seh_ebp;
    uint32_t _fsa = 0, _fsb = 0;
    int _flags = 0, _fpc = 0, _fpu_cmp = 0;
    #define fp_push(v) (_fp_stack[--_fp_top & 7] = (g_x87_st0 = (v)))
    #define fp_pop() (_fp_top++)
    #define fp_popp() (fp_pop())
    #define fp_top() _fp_stack[_fp_top & 7]
    #define fp_st1() _fp_stack[(_fp_top + 1) & 7]
    (void)_fsa; (void)_fsb; (void)_flags; (void)_fpc; (void)_fpu_cmp;
    esp = ((esp - 0x40u) & 0xFFFFFFF0u) - 0xE4u - 0xCu;   /* the loader's frame: aligned, 0xE4 locals, 3 saved registers */
    MEM32_STK(esp + 0x18) = out;                          /* the loop's output pointer */
    MEM32_STK(esp + 0x28) = 1;                            /* patches left */
    esi = patch;
    edi = r;

#include "recomp/gen/s3fill_loop.inc"

    /* loc_000F8626: the loop would step to the next patch here */
    eax = sv_eax; ebx = sv_ebx; ecx = sv_ecx; edx = sv_edx; esi = sv_esi; edi = sv_edi; esp = sv_esp;
    g_seh_ebp = sv_seh;
    #undef fp_push
    #undef fp_pop
    #undef fp_popp
    #undef fp_top
    #undef fp_st1
}
