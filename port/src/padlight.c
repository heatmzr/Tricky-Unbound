/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/*
 * padlight.c -- a controller's light follows its rider (padlight.h).
 *
 * The game is only read, with the fields of docs/re/notes/rider-state.md:
 *   race   = [[[0x1E3C7C] + 0x72C] + 0x1C]; +0x18 tick counter, +0x1C state
 *            (3 countdown, 4 race), +0x88 riders, +0xC4[] the riders
 *   rider  +0x1C boost meter 0..1, +0x24 Uber window (s), +0x56A8 TRICKY
 *            letters, +0x458 event state (19 the crash, 20 getting up:
 *            Rider_Crash 0x0349E0), +0x448 finish time (-1 racing), +0x140
 *            place (1st = 0, the race's sort 0x02F800), +0x494 descriptor
 *   desc   +0x50 character id, +0x7D the pad port (0xFF: the computer)
 * There is no pause state: a race tick counter that stops for 250 ms is a
 * pause (or another screen in front), and the light calms down.
 *
 * Built with PADLIGHT_NO_GAME (the tests): the colour logic only, and
 * padlight_for_player never has anything to send.
 */
#include "padlight.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef PADLIGHT_NO_GAME
#include "recomp/recomp_types.h"
#endif

#define SEND_GAP_MS     100u     /* at most 10 changes a second */
#define CHANGE_MIN      6        /* a channel must move this much to be sent */
#define CRASH_MS        600u     /* the dim red after a crash */
#define TRICKY_RAINBOW_MS 4000u  /* the colour cycle when TRICKY is spelled, then gold */
#define RAINBOW_PERIOD_MS 1500u  /* one turn of the colour wheel: no flashing */
#define UBER_PERIOD_MS  1600u    /* the slow pulse while an Uber can start */
#define GOLD_PERIOD_MS  2000u    /* TRICKY's gold shimmer */
#define PAUSE_MS        250u     /* race ticks stopped this long: paused */
#define CALM            0.35f    /* menus and pause */
/* "It's Tricky" plays: from a full boost meter (Rider_AddBoost 0x0329E0 opens the
 * 20 s Uber window at +0x24 and asks for the song, 0x1155B0 ends it with the
 * window) and while TRICKY is spelled. Two looks, 2 s each: the colour wheel
 * going round, then one colour drifting with a soft brightness wave. Both stay
 * under 3 dark-bright swings a second. */
#define SONG_PART_MS    2000u    /* each look this long, then the other */
#define SONG_SPIN_MS    1000u    /* one turn of the wheel: 2 dips a second (blue, red) */
#define SONG_WAVE_MS     700u    /* the brightness wave of the second look */
#define SONG_TINT_MS    3000u    /* how fast its colour drifts */

static const uint8_t k_gold[3]   = { 255, 180,   0 };
static const uint8_t k_silver[3] = { 190, 200, 225 };
static const uint8_t k_bronze[3] = { 205, 105,  35 };
static const uint8_t k_crash[3]  = {  90,   0,   0 };
static const uint8_t k_snow[3]   = { 200, 225, 255 };  /* custom riders, and before any race */

/* Each rider's colour, from their first outfit and board as the game shows
 * them. A first pass: tune by eye on a real pad (the light bar's diffuser
 * washes pale colours out, so these are kept strong). */
static const uint8_t k_rider[12][3] = {
    { 255,  90,   0 },  /*  0 Eddie: orange */
    { 255,  40, 160 },  /*  1 Kaori: pink */
    {  40, 200,  60 },  /*  2 Luther: green */
    {  30,  90, 255 },  /*  3 Mac: blue */
    { 230,  20,  20 },  /*  4 Moby: red */
    { 200,   0, 255 },  /*  5 Zoe: violet */
    {   0, 190, 255 },  /*  6 JP: sky blue */
    { 150, 220, 255 },  /*  7 Elise: ice */
    { 120, 255,   0 },  /*  8 Psymon: acid green */
    { 255, 200,   0 },  /*  9 Seeiah: yellow */
    {   0, 255, 180 },  /* 10 Brodi: turquoise */
    { 255,   0,  80 },  /* 11 Marisol: crimson */
};

void padlight_rider_colour(int char_id, uint8_t rgb[3])
{
    const uint8_t *c = char_id >= 0 && char_id < 12 ? k_rider[char_id] : k_snow;
    memcpy(rgb, c, 3);
}

static void scaled(const uint8_t c[3], float k, PadLightOut *o)
{
    if (k < 0.0f) k = 0.0f;
    if (k > 1.0f) k = 1.0f;
    o->r = (uint8_t)(c[0] * k + 0.5f);
    o->g = (uint8_t)(c[1] * k + 0.5f);
    o->b = (uint8_t)(c[2] * k + 0.5f);
}

/* 0..1 along a slow sine wave of the given period */
static float wave(uint32_t t, uint32_t period)
{
    return 0.5f + 0.5f * sinf(6.2831853f * (float)(t % period) / (float)period);
}

static void hue(float h, uint8_t rgb[3])
{
    float r, g, b, f;
    int i;
    h = h - floorf(h);
    i = (int)(h * 6.0f);
    f = h * 6.0f - (float)i;
    switch (i % 6) {
    case 0:  r = 1; g = f; b = 0; break;
    case 1:  r = 1 - f; g = 1; b = 0; break;
    case 2:  r = 0; g = 1; b = f; break;
    case 3:  r = 0; g = 1 - f; b = 1; break;
    case 4:  r = f; g = 0; b = 1; break;
    default: r = 1; g = 0; b = 1 - f; break;
    }
    rgb[0] = (uint8_t)(r * 255.0f); rgb[1] = (uint8_t)(g * 255.0f); rgb[2] = (uint8_t)(b * 255.0f);
}

static int s_song = -1;

int padlight_song(void)
{
    if (s_song < 0) {
        const char *e = getenv("OT_SONG_LIGHTS");
        s_song = !(e && *e == '0');
    }
    return s_song;
}

void padlight_song_set(int on) { s_song = on != 0; }

/* the song's light: which look by the time since the song began */
static void song_colour(uint32_t t, int mode, int players, PadLightOut *out)
{
    uint8_t c[3];
    if (t / SONG_PART_MS % 2u == 0u) {
        hue((float)(t % SONG_SPIN_MS) / (float)SONG_SPIN_MS, c);
        scaled(c, 1.0f, out);
    } else {
        hue((float)(t % SONG_TINT_MS) / (float)SONG_TINT_MS, c);
        scaled(c, 0.65f + 0.35f * wave(t, SONG_WAVE_MS), out);
    }
    if (mode >= 2 && players == 1)                /* the player lights fill up with each wave */
        out->lights = (int8_t)(t % SONG_WAVE_MS * 5u / SONG_WAVE_MS);
}

void padlight_colour(PadLight *st, const PadLightIn *in, int players, int mode, uint32_t now, PadLightOut *out)
{
    uint8_t base[3], c[3];
    int tricky = in->letters >= 6;
    padlight_rider_colour(in->char_id, base);
    out->lights = PADLIGHT_NUMBER;

    /* the moments a light reacts to, noted as they begin */
    if (in->racing && in->crashed && !st->was_crashed) st->crash_at = now ? now : 1;
    if (in->racing && tricky && !st->was_tricky) st->tricky_at = now ? now : 1;
    st->was_crashed = in->racing && in->crashed;
    st->was_tricky = in->racing && tricky;
    {
        int song = in->racing && !in->paused && !in->crashed && !in->finished && (in->uber > 0.0f || tricky);
        if (song && !st->was_song) st->song_at = now ? now : 1;
        st->was_song = song;
    }
    if (!in->racing) st->crash_at = st->tricky_at = st->song_at = 0;

    if (!in->racing || in->paused) {
        scaled(base, CALM, out);
        return;
    }
    if (mode >= 2 && players == 1) {          /* the meter on the player lights */
        if (tricky) out->lights = 4;
        else if (in->meter < 0.05f) out->lights = -1;
        else {
            int n = (int)(in->meter * 5.0f - 0.0001f);
            out->lights = (int8_t)(n < 0 ? 0 : n > 4 ? 4 : n);
        }
    }
    if (in->finished) {
        const uint8_t *m = NULL;
        if (in->racers > 1) m = in->place == 1 ? k_gold : in->place == 2 ? k_silver : in->place == 3 ? k_bronze : NULL;
        if (m) scaled(m, 1.0f, out);
        else scaled(base, 0.6f, out);
        if (out->lights != PADLIGHT_NUMBER) out->lights = PADLIGHT_NUMBER;
        return;
    }
    if (st->crash_at && now - st->crash_at < CRASH_MS) {
        scaled(k_crash, 1.0f, out);
        return;
    }
    if (st->was_song && padlight_song()) {
        song_colour(now - st->song_at, mode, players, out);
        return;
    }
    if (tricky) {
        uint32_t t = now - st->tricky_at;
        if (st->tricky_at && t < TRICKY_RAINBOW_MS) {
            hue((float)t / (float)RAINBOW_PERIOD_MS, c);
            scaled(c, 1.0f, out);
        } else {
            scaled(k_gold, 0.7f + 0.3f * wave(now, GOLD_PERIOD_MS), out);
        }
        return;
    }
    if (in->uber > 0.0f) {
        scaled(base, 0.45f + 0.55f * wave(now, UBER_PERIOD_MS), out);
        return;
    }
    scaled(base, 0.25f + 0.75f * in->meter, out);
}

int padlight_step(PadLight *st, const PadLightIn *in, int players, int mode, uint32_t now, PadLightOut *out)
{
    PadLightOut o;
    int changed;
    if (mode <= 0) return 0;
    padlight_colour(st, in, players, mode, now, &o);
    if (!st->have) changed = 1;
    else changed = abs(o.r - st->last.r) >= CHANGE_MIN || abs(o.g - st->last.g) >= CHANGE_MIN ||
                   abs(o.b - st->last.b) >= CHANGE_MIN || o.lights != st->last.lights ||
                   /* the last small steps to black or to full still arrive */
                   ((o.r != st->last.r || o.g != st->last.g || o.b != st->last.b) &&
                    (o.r + o.g + o.b == 0 || o.r == 255 || o.g == 255 || o.b == 255));
    if (!changed) return 0;
    if (st->have && now - st->sent_at < SEND_GAP_MS) return 0;
    st->have = 1;
    st->last = o;
    st->sent_at = now;
    *out = o;
    return 1;
}

int padlight_mode(void)
{
    static int mode = -1;
    if (mode < 0) {
        const char *e = getenv("OT_PAD_LIGHTS");
        mode = e && *e ? atoi(e) : 0;
        if (mode < 0 || mode > 2) mode = 0;
    }
    return mode;
}

static PadLight s_st[PADLIGHT_PLAYERS];
static int s_last_char[PADLIGHT_PLAYERS] = { -1, -1, -1, -1 };

void padlight_reset(int player)
{
    if (player >= 0 && player < PADLIGHT_PLAYERS) s_st[player].have = 0;
}

#ifdef PADLIGHT_NO_GAME

int padlight_for_player(int player, int players, uint32_t now_ms, PadLightOut *out)
{
    (void)player; (void)players; (void)now_ms; (void)out; (void)s_last_char;
    return 0;
}

int padlight_read(int player, uint32_t now_ms, PadLightIn *in)
{
    (void)player; (void)now_ms;
    memset(in, 0, sizeof *in);
    return 0;
}

#else

/* A read that can't fault: a pointer outside the Xbox's memory reads 0. */
static uint32_t rd32(uint32_t a)
{
    /* the game keeps its app structure in the 0x80000000 window (fps_cap.c has the same limits) */
    return (a >= 0x1000u && a < 0x08000000u - 4u) || (a >= 0x80000000u && a < 0x84000000u - 4u) ? MEM32(a) : 0u;
}
static float rdf(uint32_t a)
{
    uint32_t v = rd32(a);
    float f;
    memcpy(&f, &v, 4);
    return f == f ? f : 0.0f;               /* not a NaN */
}

/* The pause timer: each caller of read_rider keeps its own, as each gives
 * its own clock (SDL_GetTicks in the pad code, GetTickCount elsewhere). */
typedef struct { uint32_t last, at; } PadLightTick;

static int read_rider(int player, uint32_t now, PadLightIn *in, PadLightTick *pt)
{
    uint32_t app, lvl, race, st, n, j, r, d, me = 0, tick, ev;
    memset(in, 0, sizeof *in);
    in->char_id = s_last_char[player];
    if ((app = rd32(0x001E3C7Cu)) == 0 || (lvl = rd32(app + 0x72Cu)) == 0 || (race = rd32(lvl + 0x1Cu)) == 0)
        return 0;
    st = rd32(race + 0x1Cu);
    if (st != 3u && st != 4u && st != 5u) return 0;
    n = rd32(race + 0x88u);
    if (n > 8u) n = 8u;
    for (j = 0; j < n; j++) {
        if ((r = rd32(race + 0xC4u + 4u * j)) == 0 || (d = rd32(r + 0x494u)) == 0) continue;
        if ((rd32(d + 0x7Cu) >> 8 & 0xFFu) != 0xFFu) in->humans++;          /* desc+0x7D: a pad port, not the computer */
        if ((rd32(d + 0x7Cu) >> 8 & 0xFFu) == (uint32_t)player) me = r;
    }
    if (!me) return 0;
    d = rd32(me + 0x494u);
    in->racing = 1;
    in->char_id = (int)rd32(d + 0x50u);
    s_last_char[player] = in->char_id;
    in->meter = rdf(me + 0x1Cu);
    in->uber = rdf(me + 0x24u);
    in->letters = (int)rd32(me + 0x56A8u);
    ev = rd32(me + 0x458u);
    in->crashed = ev == 19u || ev == 20u;   /* the crash, then getting up */
    in->finished = (int32_t)rd32(me + 0x448u) >= 0;
    in->place = (int)rd32(me + 0x140u) + 1;  /* the game counts from 0 */
    in->racers = (int)n;
    if (in->meter < 0.0f) in->meter = 0.0f;
    if (in->meter > 1.0f) in->meter = 1.0f;
    /* paused: the race's tick counter has stood still for PAUSE_MS */
    tick = rd32(race + 0x18u);
    if (tick != pt->last || !pt->at) { pt->last = tick; pt->at = now ? now : 1; }
    in->paused = st == 4u && now - pt->at >= PAUSE_MS;
    return 1;
}

static PadLightTick s_tick;       /* padlight_for_player's callers: SDL_GetTicks */
static PadLightTick s_tick_read;  /* padlight_read's caller: its own clock */

int padlight_read(int player, uint32_t now_ms, PadLightIn *in)
{
    if (player < 0 || player >= PADLIGHT_PLAYERS) { memset(in, 0, sizeof *in); return 0; }
    return read_rider(player, now_ms, in, &s_tick_read);
}

int padlight_for_player(int player, int players, uint32_t now_ms, PadLightOut *out)
{
    PadLightIn in;
    int mode = padlight_mode();
    if (!mode || player < 0 || player >= PADLIGHT_PLAYERS) return 0;
    read_rider(player, now_ms, &in, &s_tick);
    /* the meter lights only when one person races and one pad is open: the
     * meter's lights are player numbers to SDL, and it would move a second
     * pad's number out of the way */
    if (in.racing && in.humans > players) players = in.humans;
    return padlight_step(&s_st[player], &in, players, mode, now_ms, out);
}

#endif
