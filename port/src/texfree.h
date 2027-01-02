/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/*
 * texfree -- a texture header of the game's memory arena is never "freed" into
 * the graphics library's own heap (XBOX_FIX_TEXFREE).
 *
 * The graphics library frees a resource (0x16ADC0) once nothing refers to it,
 * and gives its header back to its own heap. The game's texture headers do not
 * come from there: they are one block of the game arena, 20 bytes each
 * (0x0F9F20, "D3DTextures"), and their count is meant never to reach zero.
 * When the game lets go of its textures (0x0FA140) it frees that block and
 * sets the number of textures to 0, but leaves the old header addresses in its
 * table, and its bounds check (0x0FA9E0, 0x1005D1, 0x0FFDC0) lets the number
 * one past the end through, and turns larger ones into 0. SetTexture
 * (0x1695C0) can so hold a header whose memory has another owner by now. If
 * the first word there reads as "no reference left" (a zero does, once
 * SetTexture has added and taken off its own), the address goes into the
 * heap's free list, and a later walk of that list (0x155832) never ends: the
 * game stands still. Seen in a six-rider race with the arena full.
 * A latent defect of the original game, not of the port.
 *
 * XBOX_FIX_TEXFREE=1 (default): a header that lies inside the arena is left
 * alone; no such address can belong to that heap. Everything else is freed by
 * the original code, untouched. The first 8 times one "[MEM]" line is logged.
 * XBOX_FIX_TEXFREE=0: the original code.
 */
#ifndef TEXFREE_H
#define TEXFREE_H

void (*texfree_lookup(unsigned int xbox_va))(void);

#endif
