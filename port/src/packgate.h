/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr
 *
 * packgate: a gate start for course packs (XBOX_PACK_GATESTART=1, off by default).
 */
#ifndef PACKGATE_H
#define PACKGATE_H
void (*packgate_lookup(unsigned int xbox_va))(void);
#endif
