/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/*
 * riderparts -- a rider whose head, body or board model could not be loaded
 * keeps only the parts it has (XBOX_FIX_RIDERPARTS).
 *
 * A rider is put together by 0x106E20 from three model files: body, head and
 * board. For each of the 4 detail levels it first makes room for every part
 * the rider's tables name (0x109A30), then adds them one by one (0x10A250).
 * When a file's memory is refused, its parts are never added, but they stay in
 * the count, with model data at address 0. Next, 0x108B80 collects the
 * parts' texture names: for a missing part it reads how many there are at
 * address 0x17A, and the names through an address never set. The list in the
 * rider (+0x4644) has room for 60 names and no check. With other refused data
 * at address 0, a six-rider race was seen with 2554 names: written over the
 * rest of the rider's record and past its end, after some 13 seconds of
 * searching that list. The rider never reached the start, and the game froze.
 * A latent defect of the original game, not of the port; it needs the arena
 * to be full.
 *
 * XBOX_FIX_RIDERPARTS=1 (default): before the names are collected, parts
 * without model data are taken off the count. The rider then appears without
 * them (without a head, for example). A rider with all its parts goes through
 * the original code untouched. The first 8 times one "[MEM]" line is logged.
 * XBOX_FIX_RIDERPARTS=0: the original code.
 */
#ifndef RIDERPARTS_H
#define RIDERPARTS_H

void (*riderparts_lookup(unsigned int xbox_va))(void);

#endif
