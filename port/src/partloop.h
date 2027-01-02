/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/*
 * partloop -- a rider part whose textures were never loaded is not drawn,
 * instead of the game searching it for ever (XBOX_FIX_PARTLOOP).
 *
 * A rider part has [part+0x180] strips of 16 bytes at [part+0x4C]; the int16
 * at +6 is a strip's texture. Its draw (0x100570, loop at 0x1006A0) takes the
 * strips with a DXT1 texture (format 0xC) first, then, from the start again,
 * those with a DXT3 one (0xE), until it has drawn as many as there are. The
 * search for the next strip has no other end: when some strip has neither
 * format and none has 0xE, it never comes back and the game stands still.
 *
 * With every texture loaded this cannot happen. It does when the game's
 * memory arena is full at a race load: a rider's texture file is refused
 * ("FILE_loadpack - unable to unpack"), the port goes on past the title's
 * error stop (0x0B2809), and the strips keep numbers of textures that do not
 * exist. Seen with six riders on courses much larger than the title's own.
 * A latent defect of the original game, not of the port.
 *
 * XBOX_FIX_PARTLOOP=1 (default): such a part is left out of the picture, as
 * shadowvb.h does with a part whose vertex buffers were refused. A part whose
 * search ends is drawn by the original code, untouched. One "[MEM]" line is
 * logged the first time. XBOX_FIX_PARTLOOP=0: the original code.
 *
 * It does not give the race the memory it lacks. The other stop of the same
 * shortage (a texture header freed into the wrong heap) is texfree.h's.
 */
#ifndef PARTLOOP_H
#define PARTLOOP_H

void (*partloop_lookup(unsigned int xbox_va))(void);

#endif
