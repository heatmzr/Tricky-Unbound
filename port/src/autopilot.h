/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr */
#ifndef AUTOPILOT_H
#define AUTOPILOT_H
/* XBOX_AUTOPILOT=1 (test only): player 1's commands come from the game's AI. 0 = not hooked. */
void (*autopilot_lookup(unsigned int xbox_va))(void);
#endif
