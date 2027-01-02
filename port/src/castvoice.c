/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr
 *
 * castvoice.c -- the characters of a page speak with their own voices.
 *
 * A character stands in for one of the game's riders, so the game asks for
 * that rider's remarks. <folder>/voice.bin (made by the player from their own
 * copies) holds the character's line for each of them: "TUV2", count, 0,
 * count x {place in speech.big, bytes}, then the bytes. Each has the place and
 * the size of the remark it stands for, so the game's index stays right. Only
 * the list is kept in memory; a line is fetched from the file as the game reads
 * that place, and only while the character's look is on. Sound only.
 *
 * A rider says a signature line when picked in the rider select. Those are
 * short samples the menu reads once and keeps: two a rider, from one of two
 * files. <folder>/pick.bin holds the character's: "TUP2", lines, lines x
 * {place in speech.big, bytes}, the bytes. They all use the same few places,
 * the longest ones, so no line is cut. The places are noted as the game reads
 * them; castvoice_say puts a character's line there, only where the bytes
 * known to be there really are. Which line is said, and when, is written in
 * the move the rider makes when picked, as in the original (clips.afl).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "casts.h"
#include "castvoice.h"

#define V_MAX 24
static struct { FILE *f; uint32_t n, *at, *size, *src; int who; uint32_t rider; } s_v[V_MAX];
static int s_n, s_out = -1, s_said;
volatile uint32_t castvoice_reads[12];

#define P_LINES 4u                                  /* the first two in the one file, the others in the other */
static struct { uint8_t *own, *in, *mem; uint32_t at, size, got; } s_line[P_LINES];     /* the game's bytes, those there now, where */
static struct { int who; uint8_t *data, *line[P_LINES]; } s_p[V_MAX];
static int s_np;
static int s_want;                                  /* whose line */

int castvoice_pick(const char *folder, int who)
{
    char p[1200];
    uint32_t h[2], t[2u * P_LINES], i, all = 0;
    FILE *f;
    if (s_np >= V_MAX) return 0;
    snprintf(p, sizeof p, "%s/pick.bin", folder);
    if (!(f = fopen(p, "rb"))) return 0;
    if (fread(h, 1, 8, f) != 8 || memcmp(h, "TUP2", 4) || h[1] != P_LINES || fread(t, 8, P_LINES, f) != P_LINES) goto bad;
    for (i = 0; i < P_LINES; i++) {
        if (!t[2u * i + 1u] || t[2u * i + 1u] > 1u << 18 || (s_line[i].size && (s_line[i].at != t[2u * i] || s_line[i].size != t[2u * i + 1u]))) goto bad;
        all += t[2u * i + 1u];
    }
    if (!(s_p[s_np].data = (uint8_t *)malloc(all))) goto bad;
    if (fread(s_p[s_np].data, 1, all, f) != all) { free(s_p[s_np].data); goto bad; }
    for (i = 0, all = 0; i < P_LINES; i++) {
        s_p[s_np].line[i] = s_p[s_np].data + all; all += t[2u * i + 1u];
        if (!s_line[i].size) {
            if (!(s_line[i].own = (uint8_t *)malloc(t[2u * i + 1u]))) { free(s_p[s_np].data); goto bad; }
            s_line[i].in = s_line[i].own; s_line[i].at = t[2u * i]; s_line[i].size = t[2u * i + 1u];
        }
    }
    s_p[s_np++].who = who;
    fclose(f);
    return 1;
bad:
    printf("CastVoice: %s not used\n", p);
    fclose(f);
    return 0;
}

static void put_lines(void)
{
    uint32_t i, n = 0;
    int v;
    for (v = 0; v < s_np && s_p[v].who != s_want; v++) { }
    for (i = 0; i < P_LINES; i++) {
        uint8_t *to = v < s_np ? s_p[v].line[i] : s_line[i].own;
        if (!s_line[i].size || s_line[i].got != s_line[i].size || s_line[i].in == to || memcmp(s_line[i].mem, s_line[i].in, s_line[i].size)) continue;
        memcpy(s_line[i].mem, to, s_line[i].size);
        s_line[i].in = to; n |= 1u << i;
    }
    if (n && s_out > 0) { printf("CastVoice: signature lines %X are character %d's\n", n, v < s_np ? s_want : 0); fflush(stdout); }
}

void castvoice_say(int who) { s_want = who; put_lines(); }

static void pick_patch(uint32_t off, uint8_t *bytes, uint32_t count)
{
    uint32_t i;
    for (i = 0; i < P_LINES; i++) {
        uint32_t z = s_line[i].at + s_line[i].size, a = s_line[i].at > off ? s_line[i].at : off, e = z < off + count ? z : off + count;
        if (!s_line[i].size || a >= e) continue;
        if (a == s_line[i].at) { s_line[i].mem = bytes + (a - off); s_line[i].got = 0; s_line[i].in = s_line[i].own; }
        if (s_line[i].got != a - s_line[i].at || bytes + (a - off) != s_line[i].mem + s_line[i].got) continue;
        memcpy(s_line[i].own + s_line[i].got, bytes + (a - off), e - a);
        s_line[i].got += e - a;
        if (s_line[i].got == s_line[i].size) put_lines();
    }
}

int castvoice_has(int who)
{
    int i;
    for (i = 0; i < s_n; i++) if (s_v[i].who == who) return 1;
    return 0;
}

int castvoice_load(const char *folder, int who, uint32_t rider)
{
    char p[1200];
    uint32_t h[3], *t = NULL, i, pos;
    long end;
    FILE *f;
    if (s_n >= V_MAX || rider > 11u) return 0;
    snprintf(p, sizeof p, "%s/voice.bin", folder);
    if (!(f = fopen(p, "rb"))) return 0;
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "TUV2", 4) || !h[1] || h[1] > 20000u || !(t = (uint32_t *)malloc(h[1] * 20u)) || fread(t, 8, h[1], f) != h[1]) goto bad;
    s_v[s_n].at = t + 2u * h[1]; s_v[s_n].size = t + 3u * h[1]; s_v[s_n].src = t + 4u * h[1];
    for (i = 0, pos = 12u + 8u * h[1]; i < h[1]; i++) {
        uint32_t a = t[2u * i], n = t[2u * i + 1u];
        if (n > 1u << 20 || (i && a < s_v[s_n].at[i - 1u] + s_v[s_n].size[i - 1u])) goto bad;
        s_v[s_n].at[i] = a; s_v[s_n].size[i] = n; s_v[s_n].src[i] = pos; pos += n;
    }
    if (fseek(f, 0, SEEK_END) || (end = ftell(f)) < 0 || (uint32_t)end != pos) goto bad;
    s_v[s_n].f = f; s_v[s_n].n = h[1]; s_v[s_n].who = who; s_v[s_n].rider = rider; s_n++;
    return 1;
bad:
    printf("CastVoice: %s not used\n", p);
    free(t); fclose(f);
    return 0;
}

void castvoice_patch(uint32_t off, uint8_t *bytes, uint32_t count)
{
    int v;
    if (s_out < 0) { const char *e = getenv("XBOX_GUEST_VOICE_OUT"); s_out = e && *e; }
    if (s_out && off >= 258888064u && off < 280027008u) { printf("CastVoice: menu speech read at %u, %u bytes\n", off, count); fflush(stdout); }
    pick_patch(off, bytes, count);
    for (v = 0; v < s_n; v++) {
        uint32_t lo = 0, hi = s_v[v].n, i;
        if (casts_voice_of(s_v[v].rider) != s_v[v].who) continue;
        while (lo < hi) {                           /* the first place that ends after `off` */
            i = (lo + hi) / 2u;
            if (s_v[v].at[i] + s_v[v].size[i] <= off) lo = i + 1u; else hi = i;
        }
        for (; lo < s_v[v].n && s_v[v].at[lo] < off + count; lo++) {
            uint32_t at = s_v[v].at[lo], z = at + s_v[v].size[lo], a = at > off ? at : off, e = z < off + count ? z : off + count;
            if (fseek(s_v[v].f, (long)(s_v[v].src[lo] + (a - at)), SEEK_SET) || fread(bytes + (a - off), 1, e - a, s_v[v].f) != e - a) continue;
            if (a != at) continue;
            castvoice_reads[s_v[v].rider]++;
            if (s_said < 8 || s_out) { s_said++; printf("CastVoice: character %d on place %u, line %u of %u read\n", s_v[v].who, s_v[v].rider, lo + 1u, s_v[v].n); fflush(stdout); }
        }
    }
}
