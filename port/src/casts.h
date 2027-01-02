/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr
 *
 * casts.h -- pages of characters in the rider select (casts.c), called by guestrider.c.
 */
#ifndef CASTS_H
#define CASTS_H
#include <stdint.h>
#define CASTS_MAX 48                                /* characters on all pages together */
void casts_load(const char *folder);                /* <folder>/cast.txt; without it all of this stays off */
int casts_on(void);
void casts_build(uint32_t screen);                  /* the select screen was built */
void casts_update(uint32_t screen);                 /* its every frame */
void casts_resume(uint32_t screen);                 /* back on it from a later page */
void casts_selected(uint32_t screen, uint32_t item);
int casts_key(uint32_t list, uint32_t key);         /* 1: the button was ours */
int casts_voice_of(uint32_t rider);                  /* whose voice goes with that rider now; 0 = the game's (or the guest's) */
int casts_size_of(uint32_t rider);                   /* who is drawn for that rider now: their number in guestrider.c (0 the guest), -1 the game's own */
int casts_pick_of(uint32_t rider);                   /* the same for the rider select; the guest counts there too */
int casts_guest_on(uint32_t spot);                  /* somebody else stands on this spot */
void casts_model(uint32_t gamechar);                /* a figure of the menu was looked after by the game */
void casts_outfit(uint32_t gc);
void casts_board(uint32_t desc);                    /* a rider's description: which board they have */
#endif
