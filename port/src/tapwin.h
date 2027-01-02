/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/*
 * tapwin.h -- tap the menus on a Windows PC with a touchscreen, with the
 * phone's menu code (android/ot_tapmenu.c). Menus only: no race buttons.
 *
 * Off unless OT_TAPMENU is set (1, or "all" for the untested screens too);
 * off means the window is not touched and no input is added. Fingers and
 * pens only: the mouse does nothing here. A tap becomes presses on player
 * 1's pad, and using the pad or the keyboard drops them.
 */
#ifndef OT_TAPWIN_H
#define OT_TAPWIN_H

#include <stdint.h>

struct ControlsPad;
/* Adds a tap's presses to player 1's pad, after the bindings. Once per read
 * of the pad, on the game's thread (xapi_input_hle.c). */
void tapwin_pad(struct ControlsPad *cp);

/* ── The part without a window, for the tests ──────────────────────── */

enum { TW_DOWN, TW_MOVE, TW_UP, TW_CANCEL };                /* what a finger did */
enum { TW_NOTHING, TW_TAP, TW_SWIPE_LEFT, TW_SWIPE_RIGHT }; /* what it comes to */
typedef struct { int fingers, spoilt; uint32_t id, t0; float x0, y0, x, y; } TapWin;
int tapwin_finger(TapWin *s, int what, uint32_t id, float x, float y, int h, uint32_t now_ms);

/* Where a place in the window (w x h) is in the menus' own 4:3 picture,
 * 0..1 each way. aspect: the picture's shape; menus: ASPECT_MENUS_* (aspect.h);
 * size: the wide menus' 2D size (1 = whole). TW_LEFT_OF / TW_RIGHT_OF: beside
 * it, where wide menus only have the carousel's other pictures. */
enum { TW_OUTSIDE, TW_INSIDE, TW_LEFT_OF, TW_RIGHT_OF };
int tapwin_place(float x, float y, int w, int h, double aspect, int menus, float size, float *u, float *v);

#endif
