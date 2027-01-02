/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/*
 * XBOX_BIG_ARENA: a guest RAM window of 128 MB that the
 * GPU can see, instead of the console's 64 MB, so the title's one memory
 * arena can be larger than its hard-coded 53.1 MB.
 *
 * The title gives the GPU (and the audio unit) `addr & 0x03FFFFFF` and forms
 * uncached aliases as `0x80000000 | (addr & 0x03FFFFFF)`. That is only right
 * while nothing it allocates sits above 64 MB. With the switch on:
 *   - its 6 address masks (generated code) use XBOX_RAM_MASK = 0x07FFFFFF,
 *     through xbox_gpu_mask(), which also logs any value a 64 MB mask would
 *     have changed (the proof that the widening matters, site by site);
 *   - the port's alias folds (0x80000000.., 0xF0000000..) cover 128 MB;
 *   - the kernel block (kernel data, TIB pool, stack) moves from 0x041xxxxx
 *     to 0x081xxxxx, above the new line, and guest RAM grows to 160 MB;
 *   - the title's arena request (0x0B298C) asks for XBOX_ARENA_MB (default
 *     100) instead of 53.1 MB.
 * Off (the default) every value below is the old constant: the build is
 * the old game. Windows only: the compact layout of the other hosts folds
 * modulo a fixed 140 MB.
 */
#ifndef XBOX_BIG_ARENA_H
#define XBOX_BIG_ARENA_H

#include <stdint.h>

#ifndef XBOX_BIG_ARENA
#define XBOX_BIG_ARENA 0
#endif

#if XBOX_BIG_ARENA && !defined(_WIN32)
#error "XBOX_BIG_ARENA is Windows-only for now (the compact layout folds modulo 140 MB)"
#endif

#if XBOX_BIG_ARENA
#define XBOX_RAM_MASK        0x07FFFFFFu  /* the title's GPU/APU address mask */
#define XBOX_RAM_SPAN        0x08000000u  /* size of each RAM alias window    */
#define XBOX_RAM_ALIAS_HI    0xF8000000u  /* (va & this) picks the window     */
#define XBOX_HIGH_BLOCK_UP   0x04000000   /* kernel block 0x041.. -> 0x081..  */
#define XBOX_BIG_TOTAL_RAM   (160 * 1024 * 1024)
#define XBOX_PTR_LIMIT       0x0A000000u  /* sanity bound for guest pointers */
#else
#define XBOX_RAM_MASK        0x03FFFFFFu
#define XBOX_RAM_SPAN        0x04000000u
#define XBOX_RAM_ALIAS_HI    0xFC000000u
#define XBOX_HIGH_BLOCK_UP   0  /* int, as the old constants were */
#define XBOX_PTR_LIMIT       0x08000000u
#endif

#ifdef __cplusplus
extern "C" {
#endif

#if XBOX_BIG_ARENA
/* Defined in xbox_memory_layout.c. */
void     xbox_gpu_mask_note(uint32_t v, int site);
uint32_t xbox_big_arena_request(uint32_t retail_size);

/* The title's `v & 0x03FFFFFF`, widened. `site` is the guest address of the
 * mask instruction's function, for the log. */
static inline uint32_t xbox_gpu_mask(uint32_t v, int site)
{
    if (__builtin_expect((v & 0x04000000u) != 0, 0)) xbox_gpu_mask_note(v, site);
    return v & XBOX_RAM_MASK;
}
#define XBOX_ARENA_REQUEST(retail) xbox_big_arena_request(retail)
#else
#define xbox_gpu_mask(v, site)     ((uint32_t)(v) & 0x03FFFFFFu)
#define XBOX_ARENA_REQUEST(retail) (retail)
#endif

#ifdef __cplusplus
}
#endif

#endif /* XBOX_BIG_ARENA_H */
