/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/*
 * padlight_test.c -- the pad light's colour logic (src/padlight.c) on the
 * PC, without a pad or the game: a rider's state in, the light out.
 *
 *   gcc -O1 -DPADLIGHT_NO_GAME -I port/src port/tests/padlight_test.c port/src/padlight.c -lm -o padlight_test
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "padlight.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static PadLightIn race(int ch, float meter)
{
    PadLightIn in;
    memset(&in, 0, sizeof in);
    in.racing = 1; in.char_id = ch; in.meter = meter; in.racers = 6;
    return in;
}
static int bright(PadLightOut o) { return o.r + o.g + o.b; }
/* how bright it looks (Rec. 601 weights), 0..255 */
static float looks(PadLightOut o) { return 0.299f * o.r + 0.587f * o.g + 0.114f * o.b; }

/* dark-bright swings in what is sent over `ms`: a fall of a quarter from the last
 * peak, then a rise of a quarter from that low, counts once */
static int swings(PadLight *st, PadLightIn *in, int mode, uint32_t from, uint32_t ms)
{
    PadLightOut o;
    float hi = -1.0f, lo = 1e9f;
    int n = 0, falling = 0;
    uint32_t t;
    for (t = 0; t < ms; t += 4) {
        float l;
        if (!padlight_step(st, in, 1, mode, from + t, &o)) continue;
        l = looks(o);
        if (!falling) {
            if (l > hi) hi = l;
            else if (l < 0.75f * hi) { falling = 1; lo = l; }
        } else {
            if (l < lo) lo = l;
            else if (l > lo / 0.75f) { n++; falling = 0; hi = l; }
        }
    }
    return n;
}

int main(void)
{
    PadLight st;
    PadLightIn in;
    PadLightOut o, prev;
    uint8_t c[3];
    uint32_t t;
    int i, sends, flips, was;

    padlight_song_set(0);                    /* first today's lights; the song's below */

    /* off: nothing is ever sent */
    memset(&st, 0, sizeof st);
    in = race(3, 0.5f);
    CHECK(!padlight_step(&st, &in, 1, 0, 1000, &o), "mode 0 sends nothing");

    /* every rider has a colour of their own; a custom rider gets snow white */
    for (i = 0; i < 12; i++) {
        int j;
        uint8_t a[3], b[3];
        padlight_rider_colour(i, a);
        CHECK(a[0] + a[1] + a[2] > 200, "rider %d too dark", i);
        for (j = i + 1; j < 12; j++) {
            padlight_rider_colour(j, b);
            CHECK(abs(a[0] - b[0]) + abs(a[1] - b[1]) + abs(a[2] - b[2]) >= 60, "riders %d and %d look alike", i, j);
        }
    }
    padlight_rider_colour(40, c);
    CHECK(c[0] == 200 && c[1] == 225 && c[2] == 255, "custom rider: snow white");

    /* the meter: brighter as it fills, in the rider's own colour */
    memset(&st, 0, sizeof st);
    in = race(3, 0.0f); padlight_colour(&st, &in, 1, 1, 1000, &o); prev = o;
    in = race(3, 1.0f); padlight_colour(&st, &in, 1, 1, 1000, &o);
    CHECK(bright(o) > 2 * bright(prev), "full meter brighter: %d vs %d", bright(o), bright(prev));
    CHECK(o.r == 30 && o.g == 90 && o.b == 255, "Mac full: his blue, got %d,%d,%d", o.r, o.g, o.b);
    CHECK(o.lights == PADLIGHT_NUMBER, "mode 1: player lights left alone");

    /* menus and pause: calm */
    in = race(3, 1.0f); in.racing = 0;
    padlight_colour(&st, &in, 1, 2, 1000, &o);
    CHECK(o.b == 89 && o.lights == PADLIGHT_NUMBER, "menu: calm blue, number shown, got b=%d lights=%d", o.b, o.lights);
    in = race(3, 1.0f); in.paused = 1;
    padlight_colour(&st, &in, 1, 2, 1000, &o);
    CHECK(o.b == 89, "paused: calm, got b=%d", o.b);

    /* mode 2, one player: the player lights fill with the meter */
    {
        static const float m[] = { 0.0f, 0.1f, 0.2f, 0.21f, 0.5f, 0.8f, 0.99f, 1.0f };
        static const int want[] = { -1, 0, 0, 1, 2, 3, 4, 4 };
        for (i = 0; i < 8; i++) {
            in = race(0, m[i]);
            padlight_colour(&st, &in, 1, 2, 1000, &o);
            CHECK(o.lights == want[i], "meter %.2f: lights %d, want %d", m[i], o.lights, want[i]);
        }
        in = race(0, 0.5f);
        padlight_colour(&st, &in, 2, 2, 1000, &o);
        CHECK(o.lights == PADLIGHT_NUMBER, "two players: their numbers stay, got %d", o.lights);
    }

    /* Uber ready: a slow pulse, never faster than one swing in 0.4 s */
    memset(&st, 0, sizeof st);
    in = race(1, 1.0f); in.uber = 15.0f;
    {
        int lo = 9999, hi = 0;
        for (t = 0; t < 1600; t += 20) {
            padlight_colour(&st, &in, 1, 1, 5000 + t, &o);
            if (bright(o) < lo) lo = bright(o);
            if (bright(o) > hi) hi = bright(o);
        }
        CHECK(hi - lo > 150, "Uber pulse visible: %d..%d", lo, hi);
    }

    /* a crash: a short dim red, then back to the rider's colour */
    memset(&st, 0, sizeof st);
    in = race(4, 0.5f);
    padlight_colour(&st, &in, 1, 1, 10000, &o);
    in.crashed = 1;
    padlight_colour(&st, &in, 1, 1, 10050, &o);
    CHECK(o.r == 90 && o.g == 0 && o.b == 0, "crash: dim red, got %d,%d,%d", o.r, o.g, o.b);
    padlight_colour(&st, &in, 1, 1, 10500, &o);
    CHECK(o.r == 90 && o.g == 0, "crash: still red at 450 ms");
    padlight_colour(&st, &in, 1, 1, 10700, &o);
    CHECK(!(o.r == 90 && o.g == 0 && o.b == 0), "crash: over after 600 ms even while still down");

    /* TRICKY: a colour cycle, then gold for the rest of the race */
    memset(&st, 0, sizeof st);
    in = race(9, 1.0f); in.letters = 5;
    padlight_colour(&st, &in, 1, 1, 20000, &o);
    in.letters = 6;
    {
        int distinct = 0;
        uint8_t seen[8][3];
        for (t = 0; t < 1500; t += 200) {
            int k, same = 0;
            padlight_colour(&st, &in, 1, 1, 20100 + t, &o);
            for (k = 0; k < distinct; k++)
                if (abs(seen[k][0] - o.r) + abs(seen[k][1] - o.g) + abs(seen[k][2] - o.b) < 60) same = 1;
            if (!same && distinct < 8) { seen[distinct][0] = o.r; seen[distinct][1] = o.g; seen[distinct][2] = o.b; distinct++; }
        }
        CHECK(distinct >= 5, "TRICKY: the colours go round, %d distinct", distinct);
    }
    padlight_colour(&st, &in, 1, 1, 25000, &o);
    CHECK(o.r > 150 && o.g > 100 && o.b == 0, "TRICKY later: gold, got %d,%d,%d", o.r, o.g, o.b);
    padlight_colour(&st, &in, 1, 2, 25000, &o);
    CHECK(o.lights == 4, "TRICKY: all five player lights");

    /* the finish: a medal colour by place, only in a race of several */
    memset(&st, 0, sizeof st);
    in = race(2, 0.3f); in.finished = 1;
    in.place = 1; padlight_colour(&st, &in, 1, 2, 30000, &o);
    CHECK(o.r == 255 && o.g == 180 && o.lights == PADLIGHT_NUMBER, "1st: gold, number back");
    in.place = 2; padlight_colour(&st, &in, 1, 1, 30000, &o);
    CHECK(o.r == 190 && o.b == 225, "2nd: silver");
    in.place = 3; padlight_colour(&st, &in, 1, 1, 30000, &o);
    CHECK(o.r == 205 && o.g == 105, "3rd: bronze");
    in.place = 4; padlight_colour(&st, &in, 1, 1, 30000, &o);
    CHECK(o.r == 24 && o.g == 120, "4th: Luther's green, softer, got %d,%d,%d", o.r, o.g, o.b);
    in.place = 1; in.racers = 1; padlight_colour(&st, &in, 1, 1, 30000, &o);
    CHECK(o.g == 120, "a free ride alone: no medal");

    /* the limits: at most 10 sends a second, only real changes, the first at once */
    memset(&st, 0, sizeof st);
    in = race(1, 1.0f); in.uber = 15.0f;
    sends = 0;
    for (t = 0; t < 10000; t += 4)          /* polled every 4 ms for 10 s */
        sends += padlight_step(&st, &in, 1, 1, 40000 + t, &o);
    CHECK(sends <= 101 && sends >= 30, "Uber pulse 10 s: %d sends", sends);
    memset(&st, 0, sizeof st);
    in = race(1, 0.5f);
    sends = 0;
    for (t = 0; t < 5000; t += 16) sends += padlight_step(&st, &in, 1, 1, 60000 + t, &o);
    CHECK(sends == 1, "steady: sent once, got %d", sends);
    in.meter = 0.505f; sends = padlight_step(&st, &in, 1, 1, 66000, &o);
    CHECK(sends == 0, "a tiny meter change: not sent");
    padlight_reset(0);                       /* (the game-side table; the test's own state:) */
    st.have = 0;
    CHECK(padlight_step(&st, &in, 1, 1, 66001, &o) == 1, "reset: sent at once");

    /* nothing flashes faster than 3 times a second: count dark/bright swings
     * over 10 s of TRICKY, the Uber pulse and a crash */
    {
        static const int cases = 3;
        for (i = 0; i < cases; i++) {
            memset(&st, 0, sizeof st);
            in = race(5, 1.0f);
            if (i == 0) { in.letters = 5; padlight_colour(&st, &in, 1, 1, 70000, &o); in.letters = 6; }
            if (i == 1) in.uber = 15.0f;
            flips = 0; was = -1;
            for (t = 0; t < 10000; t += 10) {
                int on;
                if (i == 2) in.crashed = (t % 2000) < 500;   /* a crash every 2 s */
                if (!padlight_step(&st, &in, 1, 1, 70010 + t, &o)) continue;
                on = bright(o) > 300;
                if (was >= 0 && on != was) flips++;
                was = on;
            }
            CHECK(flips <= 60, "case %d: %d swings in 10 s", i, flips);
        }
    }

    /* "It's Tricky": the light goes wild while the song plays (a full meter's
     * Uber window, or TRICKY), never more than 3 swings a second */
    padlight_song_set(1);
    {
        int distinct = 0, k, moved = 0, last = -9;
        uint8_t seen[64][3];
        memset(&st, 0, sizeof st);
        in = race(2, 1.0f); in.uber = 20.0f;
        for (t = 0; t < 1000; t += 50) {        /* the first look: the wheel goes round */
            padlight_colour(&st, &in, 1, 1, 80000 + t, &o);
            for (k = 0; k < distinct; k++)
                if (abs(seen[k][0] - o.r) + abs(seen[k][1] - o.g) + abs(seen[k][2] - o.b) < 60) break;
            if (k == distinct && distinct < 64) { seen[distinct][0] = o.r; seen[distinct][1] = o.g; seen[distinct][2] = o.b; distinct++; }
        }
        CHECK(distinct >= 6, "song: the wheel goes round, %d distinct colours in 1 s", distinct);
        {
            float a = 1e9f, b = 0.0f;               /* the second look swells and fades */
            for (t = 2000; t < 4000; t += 20) {
                padlight_colour(&st, &in, 1, 1, 80000 + t, &o);
                if (bright(o) < a) a = (float)bright(o);
                if (bright(o) > b) b = (float)bright(o);
            }
            CHECK(a < 0.8f * b, "song, second look: brightness moves, %.0f..%.0f", a, b);
        }
        for (t = 0; t < 2000; t += 50) {        /* mode 2: the player lights run */
            padlight_colour(&st, &in, 1, 2, 90000 + t, &o);
            if (o.lights != last) { moved++; last = o.lights; }
        }
        CHECK(moved >= 10, "song, mode 2: the player lights move, %d changes", moved);
        padlight_colour(&st, &in, 2, 2, 92000, &o);
        CHECK(o.lights == PADLIGHT_NUMBER, "song with two players: their numbers stay");
    }
    for (i = 0; i < 2; i++) {                    /* the Uber window, then TRICKY */
        memset(&st, 0, sizeof st);
        in = race(7, 1.0f);
        if (i == 0) in.uber = 20.0f; else in.letters = 6;
        flips = swings(&st, &in, 1, 100000, 10000);
        CHECK(flips < 30, "song %d: %d swings in 10 s (under 3 a second)", i, flips);
        flips = swings(&st, &in, 2, 120000, 10000);
        CHECK(flips < 30, "song %d, mode 2: %d swings in 10 s", i, flips);
    }
    {                                           /* not while paused, crashed or over the line */
        memset(&st, 0, sizeof st);
        in = race(4, 1.0f); in.uber = 20.0f; in.paused = 1;
        padlight_colour(&st, &in, 1, 1, 130000, &o);
        padlight_rider_colour(4, c);
        CHECK(o.r == (int)(c[0] * 0.35f + 0.5f) && o.g == (int)(c[1] * 0.35f + 0.5f), "song, paused: calm");
        in.paused = 0; in.crashed = 1;
        padlight_colour(&st, &in, 1, 1, 130100, &o);
        CHECK(o.r == 90 && o.g == 0 && o.b == 0, "song, crash: the dim red, got %d,%d,%d", o.r, o.g, o.b);
        in.crashed = 0; in.finished = 1; in.place = 1;
        padlight_colour(&st, &in, 1, 1, 131000, &o);
        CHECK(o.r == 255 && o.g == 180 && o.b == 0, "song, finished 1st: gold");
        in.finished = 0; in.uber = 0.0f; in.meter = 0.5f;
        padlight_colour(&st, &in, 1, 1, 132000, &o);
        CHECK(o.r == (int)(c[0] * 0.625f + 0.5f), "song over: the rider's colour by the meter");
    }
    padlight_song_set(0);

    /* the game side: nothing to send without the game (this build) */
    CHECK(!padlight_for_player(0, 1, 1000, &o), "no game: nothing sent");
    {
        PadLightIn rd;
        memset(&rd, 0x55, sizeof rd);
        CHECK(!padlight_read(0, 1000, &rd) && rd.char_id == 0 && !rd.racing, "no game: padlight_read reads nothing");
    }

    printf("%s: %d failure(s)\n", fails ? "FAILED" : "ok", fails);
    return fails ? 1 : 0;
}
