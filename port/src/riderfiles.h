/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr
 *
 * riderfiles.h -- custom rider models/textures from a folder; see riderfiles.c. */
#ifndef RIDERFILES_H
#define RIDERFILES_H
/* Reads XBOX_RIDER_FILES (<folder>, or 1 = <game folder>\riders); unset hooks nothing. */
void riderfiles_init(void);
/* Rider files from <root>/data/char from the next file open on; "" = the disc (customlook.c). */
void riderfiles_set_root(const char *root);
/* A second folder, for rider files the first has not (guestrider.c); second_ok: its archives are the ones served. */
void riderfiles_set_second(const char *root);
int riderfiles_second_ok(void);
/* The second folder's mdlxbx.big is made by fn (malloc'd, its size in *out_size; NULL: the file as it is). casts.c */
#include <stdint.h>
void riderfiles_set_models(void *(*fn)(uint32_t *out_size));
#endif
