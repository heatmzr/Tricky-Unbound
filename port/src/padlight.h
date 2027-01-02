/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/*
 * padlight.h -- a controller's light follows its rider (DualSense, and a
 * DualShock 4's light bar): the rider's own colour, brighter as the boost
 * meter fills; a slow pulse while an Uber can start; a colour cycle when
 * TRICKY is spelled; a short dim red on a crash; gold, silver or bronze at
 * the finish. Menus and pause: the rider's colour, calm.
 *
 * Lights only: nothing here reads or changes input, and the game is only
 * read. Off unless OT_PAD_LIGHTS is set, and off means today's lights:
 *   OT_PAD_LIGHTS=1  the light bar follows the rider
 *   OT_PAD_LIGHTS=2  also the five player lights fill up like the meter,
 *                    while one player plays (with two or more they keep
 *                    showing the player's number)
 *
 * While "It's Tricky" plays (a full meter opens the Uber window, or TRICKY
 * is spelled) the light goes wild instead: the colour wheel and a drifting
 * colour that swells, 2 s each. OT_SONG_LIGHTS=0 keeps the calm pulse and
 * the TRICKY colour cycle there.
 *
 * Gentle on purpose: a change is sent at most 10 times a second and only
 * when the colour really changes; nothing swings between dark and bright
 * more than 3 times a second. So it can't crowd out the pad's input or rumble.
 *
 * Who calls it: the code that owns each platform's pads, once per pad and
 * poll (pad_sdl.c's pad thread on the PC, ot_phone.c on Android). It sends
 * what padlight_for_player says, when it returns 1.
 */
#ifndef OT_PADLIGHT_H
#define OT_PADLIGHT_H

#include <stdint.h>

#define PADLIGHT_PLAYERS 4

/* Player lights: PADLIGHT_NUMBER = show the player's number as usual,
 * -1 all off, 0..4 = 1..5 lights lit (the same patterns as the player
 * numbers 1..5 on a DualSense). */
#define PADLIGHT_NUMBER (-2)

typedef struct {
    uint8_t r, g, b;
    int8_t  lights;
} PadLightOut;

/* 0 off (today's lights), 1 light bar, 2 light bar and meter lights. Read once. */
int padlight_mode(void);

/* Player 0..3's light now. 1: send *out to that player's pad; 0: nothing
 * to send (no change, too soon, or off). players = how many pads the
 * caller sees; in a race, the riders people drive if more (an Xbox pad on
 * XInput beside a DualSense). The meter lights show only when both are 1:
 * SDL keeps one pad per player number, so meter patterns on one pad would
 * move another pad's number. Reads the game; safe from any thread. */
int padlight_for_player(int player, int players, uint32_t now_ms, PadLightOut *out);

/* A pad came or went for this player: its next light is sent at once. */
void padlight_reset(int player);

/* ── The part without the game, for the tests ──────────────────────── */

typedef struct {
    int   racing;       /* a race or a free ride under way (race state 3 / 4) */
    int   paused;       /* paused or behind another screen */
    int   char_id;      /* 0..11 the cast; anything else a custom rider */
    float meter;        /* boost meter 0..1 */
    float uber;         /* seconds left to start an Uber (0: can't) */
    int   letters;      /* TRICKY letters 0..6 */
    int   crashed;      /* crashing now */
    int   finished;     /* over the line */
    int   place;        /* 1st = 1, 0 unknown */
    int   racers;       /* riders in the race (1: a free ride, no medal) */
    int   humans;       /* riders a person drives (0: not known) */
} PadLightIn;

typedef struct {
    int      have;          /* sent at least once */
    PadLightOut last;
    uint32_t sent_at;
    int      was_crashed, was_tricky, was_song;
    uint32_t crash_at, tricky_at, song_at;
} PadLight;

/* What the light is for in (no rate limit): the step below and the tests. */
void padlight_colour(PadLight *st, const PadLightIn *in, int players, int mode, uint32_t now_ms, PadLightOut *out);

/* The rider as the game has it now, for a light this file doesn't own (a
 * PC handheld's stick lights): 1 in a race or free ride, 0 otherwise, when
 * *in still carries the last rider's char_id (menus: the calm rider colour).
 * Then padlight_step(&own, in, 1, mode, now_ms, &out) with the caller's own
 * PadLight. Keeps its own pause timer, separate from padlight_for_player's:
 * call it from one thread with one clock. Doesn't look at OT_PAD_LIGHTS. */
int padlight_read(int player, uint32_t now_ms, PadLightIn *in);

/* What a device's lights can do, for the "Controller lights" setting (the
 * same bits as lightcaps.h): a light of any colour, a row of player lights. */
#define PADLIGHT_CAP_COLOUR 1u
#define PADLIGHT_CAP_ROW    2u

#ifdef __ANDROID__
/* Phone and TV (ot_phone.c): what each counted controller's lights can do,
 * by player 0..3 (0: none, or no pad). Returns how many have any. */
int padlight_device_caps(unsigned caps[PADLIGHT_PLAYERS]);
#endif

/* The song's lights: 1 unless OT_SONG_LIGHTS=0 (read once); _set for the tests. */
int padlight_song(void);
void padlight_song_set(int on);

/* padlight_colour, then the limits: 1 when *out is to be sent. */
int padlight_step(PadLight *st, const PadLightIn *in, int players, int mode, uint32_t now_ms, PadLightOut *out);

/* The rider's own colour (custom riders: a neutral snow white). */
void padlight_rider_colour(int char_id, uint8_t rgb[3]);

#endif /* OT_PADLIGHT_H */
