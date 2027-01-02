/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/*
 * texforget -- when the game lets go of its textures, their old addresses go
 * with them (XBOX_FIX_TEXFORGET).
 *
 * 0x0FA140 frees the game's textures: the pixels, and the one block with all
 * their headers. It takes the texture off stage 0 first, but stages 1 to 3
 * keep theirs, and the header addresses stay in the renderer's table. The next
 * SetTexture (0x1695C0) on such a stage, or with a number the bounds check lets
 * through (see texfree.h), then changes two words of memory that may belong to
 * something else by now. Seen in a six-rider race with the arena full.
 * A latent defect of the original game, not of the port.
 *
 * XBOX_FIX_TEXFORGET=1 (default): stages that hold one of these textures are
 * emptied before the original runs, the way it does stage 0, and the addresses
 * are cleared after it. A number without a texture then gives no texture; the
 * title's own code passes 0 for that as well. The first 4 times a stage other
 * than 0 was still in use one "[MEM]" line is logged.
 * XBOX_FIX_TEXFORGET=0: the original code.
 */
#ifndef TEXFORGET_H
#define TEXFORGET_H

void (*texforget_lookup(unsigned int xbox_va))(void);

#endif
