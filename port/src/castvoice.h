/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr
 *
 * castvoice.h -- the characters' own voices (castvoice.c).
 */
#ifndef CASTVOICE_H
#define CASTVOICE_H
#include <stdint.h>
int castvoice_load(const char *folder, int who, uint32_t rider);    /* <folder>/voice.bin; who = the character's number, 1 if there is one */
void castvoice_patch(uint32_t off, uint8_t *bytes, uint32_t count); /* this part of speech.big was read */
int castvoice_has(int who);
int castvoice_pick(const char *folder, int who);    /* <folder>/pick.bin, for the rider select */
void castvoice_say(int who);                        /* this character speaks the next signature line, 0: the riders do */
extern volatile uint32_t castvoice_reads[12];                       /* lines of their own read so far, per rider's place */
#endif
