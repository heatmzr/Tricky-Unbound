/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr
 *
 * guestrider.h -- a 13th name in the rider select (guestrider.c).
 */
#ifndef GUESTRIDER_H
#define GUESTRIDER_H

/* The hook for a front-end function, or 0. next = the hook another feature gives for the
 * same address (called for everything that is not ours), 0 = the game's own function. */
void (*guestrider_lookup(unsigned int xbox_va, void (*next)(void)))(void);

/* for casts.c: the game's functions, one figure of the select screen loaded again, the guest's own look on or off */
#include <stdint.h>
uint32_t guestrider_call(void (*fn)(void), uint32_t ecx, int n, const uint32_t *args);
uint32_t guestrider_vcall(uint32_t obj, uint32_t slot, int n, const uint32_t *args);
void guestrider_reload(uint32_t gamechar);
int guestrider_look(int want);
void guestrider_idles(uint32_t rider, int want);   /* the five moves of the select screen */
int guestrider_files_ok(void);
int guestrider_own_file(const char *name);          /* name is the guest's own body or head file */
int guestrider_add_size(const char *folder);
int guestrider_last_size(void);                     /* the number of the size added last */
int guestrider_add_boards(const char *folder);      /* its boards' shapes: how many */
void guestrider_board(int size, uint32_t look);     /* the board that character has now */

#endif
