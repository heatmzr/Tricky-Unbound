/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/*
 * sticklights.h -- the lights a PC handheld has in its own controller (rings
 * around the sticks) follow the rider, with the colours of padlight.c.
 *
 * Through Windows' Dynamic Lighting (LampArray, Windows 11), so it is not
 * tied to one maker. Only arrays of the kind "game controller" are opened:
 * a lit keyboard or mouse is never touched.
 *
 * Follows the one "Controller lights" setting (OT_PAD_LIGHTS, lightcaps.h).
 * With the meter chosen, the lamps fill up from left to right as the boost
 * meter does. OT_STICK_LIGHTS=0 leaves these lights alone whatever the
 * setting says. Off (the default) means nothing is looked for or
 * opened. Only while the game's window is in front: the lights are given
 * back to the system when it loses focus and when the game ends.
 * Lights only: input is not read and the game is only read.
 */
#ifndef OT_STICKLIGHTS_H
#define OT_STICKLIGHTS_H

#include <stdint.h>
#include "padlight.h"

/* Starts the lights' own thread if the switch is on. Call once; does
 * nothing on systems other than Windows. Only once the game's memory is
 * mapped (it is read at once); stop before that is given back. */
void sticklights_start(void);
void sticklights_stop(void);

/* ── The part without Windows, for the tests ───────────────────────── */

typedef struct {
    int  (*open)(void *ctx);                /* 1: a controller's lights found and opened */
    int  (*available)(void *ctx);           /* 1: Windows lets us set them now, 0 not now, -1 gone */
    int  (*lamps)(void *ctx);               /* how many lamps it has */
    int  (*set)(void *ctx, const uint8_t (*rgb)[3], int n);    /* a colour per lamp; 0: failed */
    void (*close)(void *ctx);               /* hands them back */
    void *ctx;
} StickLightsDev;

typedef struct {
    int      open, avail, tried;
    uint32_t tried_at;
    PadLight light;
    int      song;                          /* the song's lights are on */
    uint32_t song_at;
} StickLights;

/* 1 (default): the lights go wild while "It's Tricky" plays. 0: OT_SONG_LIGHTS=0. */
extern int sticklights_song;

#define STICKLIGHTS_LAMPS 16                /* more lamps than this: the rest keep the last one's colour */
#define STICKLIGHTS_RETRY_MS 5000u          /* between looks for a controller with lights */

/* One look, a few times a second. want = the setting (lightcaps.h: 0 off,
 * 1 colour, 2 colour and meter), front = the game's window is in front, in = player 1's state. */
void sticklights_step(StickLights *s, const StickLightsDev *d, int want, int front,
                      const PadLightIn *in, uint32_t now_ms);

#endif
