/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr
 * courselight -- a course pack's own light (light.txt); see courselight.c. */
#ifndef COURSELIGHT_H
#define COURSELIGHT_H
#include <stdint.h>
void courselight_apply(uint32_t gfx);   /* after the game's fog and light setup (0x0FD3E0) */
void courselight_file(const char *path);   /* every file the game opens, while a pack is on */
#endif
