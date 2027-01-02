/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/* Race log and repeatable races, a developer tool (ot_racelog.c). Built only with
 * cmake -DOT_RACELOG_TOOL=ON, and then on only with OT_RACELOG, OT_RACE_SEED or OT_REPLAY set.
 * Otherwise ot_racelog_lookup() hands out no hook and the game is the original. */
#ifndef OT_RACELOG_H
#define OT_RACELOG_H
#include <stdint.h>
void (*ot_racelog_lookup(uint32_t xbox_va))(void);
#endif
