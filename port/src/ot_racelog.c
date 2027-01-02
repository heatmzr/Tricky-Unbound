/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/* Race log and repeatable races: a developer tool for Tricky Unbound, for comparing two
 * builds or two runs of the same race. Not for players.
 *
 * Build: off unless chosen at build time, cmake -DOT_RACELOG_TOOL=ON. Without it this file is
 * only an empty ot_racelog_lookup(): no hook, nothing read or written.
 * Run (only in such a build; all unset = no hook, the game as always):
 *   OT_RACELOG=1            every rider's position, speed, finish time and score once a second
 *                           of race time on stderr ("[RACELOG] t=<tick> ...").
 *   OT_RACELOG_FINE=<n>     with OT_RACELOG: also every tick below n, to 0.0001 ("[RACEFINE]").
 *   OT_RACELOG_DUMP=<pfx>   with OT_RACELOG_FINE >= 260 and a replay: each rider's first 0x5800
 *                           bytes every tick below 260 to <pfx>-<rec|play>-<time>.bin.
 *   OT_RACE_SEED=<n>        fixed race seeds, at the two places netplay syncs them.
 *   OT_REPLAY=rec:<file>    record a race: <file> (command words), <file>.pad (raw pad buffers),
 *                           <file>.paddev (pad state and race tick at the countdown), and with
 *                           OT_RACE_SEED also <file>.rng and <file>.roster.
 *   OT_REPLAY=play:<file>   play it back. With OT_RACE_SEED, the same course and the same build,
 *                           the riders follow the recorded race to within a centimetre.
 * Recordings hold values read from the game's memory: keep them out of the repository.
 *
 * Rules while it is on:
 *   - Nothing counts. Every progress write of the race (record tables, best times, medals,
 *     unlocks) is undone when the race ends (EndRaceState_OnEnter 0x02D890): the progress block
 *     is put back as it was when the level loaded, and the new-record and unlock lists are
 *     emptied, so nothing reaches a save. This holds for OT_RACELOG=1 alone too.
 *   - One player only. With more than one human rider in the roster, or with netplay on, it
 *     switches itself off for the rest of the session before the race loads.
 *
 * How it repeats a race (the things that differed between two runs with the same inputs):
 *   ticks count from the first countdown tick, not the intro (load time varies); the two race
 *   generators (0x1FAD70, 0x1FAD88) and the roster are pinned where netplay pins them; raw pad
 *   buffers are replayed through cPS2Device::ConvertToBxFormat 0x0A9350 (the rider code reads
 *   the stick from the pad, not only from the command word); the pad devices' state and the
 *   race tick are set at the countdown (RaceMan 0x02F800 updates places and AI catch-up on
 *   every 6th race tick); the race render 0x0AB610 puts both generators back after each image.
 *
 * Offsets (netplay/np_net.c):
 *   race = [[0x1E3C7C]+0x72C]+0x1C; race+0x18 tick, +0x1C state (3 countdown, 4 racing),
 *   +0x88 rider count, +0xC4[] rider pointers.
 *   Rider: +0x170 pos, +0x180 vel (cm/s), +0x448 finish time (cs, -1 racing), +0x5710 score.
 * Hooks are found through recomp_lookup_manual, so only indirect calls reach them. */
#include <stdint.h>
#include "ot_racelog.h"

#ifndef OT_RACELOG_TOOL
void (*ot_racelog_lookup(uint32_t xbox_va))(void)
{
    (void)xbox_va;
    return 0;
}
#else
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "recomp/recomp_types.h"
#include "netplay/np_net.h"

extern void sub_0005BEB0(void);
extern void sub_000AC9B0(void);
extern void sub_0002E040(void);

static int s_init, s_log, s_seed_on, s_rec, s_play;
/* 1 once it has switched itself off (more than one player, or netplay): every hook then only
 * calls the original */
static int s_off;
/* OT_RACELOG_FINE=<n>: also log every tick below n, positions and speeds to 0.0001, and the
 * renders since the last line (img=); for finding where two runs first part. */
static uint32_t s_fine;
/* OT_RACELOG_DUMP=<file prefix>: with a replay, every rider's first 0x5800 bytes each tick below
 * 260 go to <prefix>-<rec|play>-<time>.bin (tick, rider, address, bytes), to find the first field
 * where two runs part. */
#define DUMP_SZ 0x5800u
static FILE *s_dump_f;
static unsigned s_rend_since;
static uint32_t s_seed;
static uint32_t s_last_tick = 0xFFFFFFFFu;
/* With a replay, ticks count from the first countdown tick (state 3): the intro before it
 * runs a different number of ticks from run to run (load time), so race ticks would not line
 * up. 0xFFFFFFFF = no countdown yet in this race; nothing is recorded, replayed or logged. */
static uint32_t s_k3 = 0xFFFFFFFFu;
/* Pad snapshots (<file>.pad): the rider code reads the stick and some buttons straight from the
 * pad (Input_GetAnalog 0x0A87E0), not from the command word, so the command word alone does not
 * repeat a race. Each tick cPadCache::GetInputs 0x0A8F30 hands every pad its saved raw buffer
 * through vt+0x28, cPS2Device::ConvertToBxFormat 0x0A9350 (thiscall pad, (buf), 0x16 bytes:
 * packet number + XINPUT_GAMEPAD). From the countdown on each call's buffer is recorded, and in
 * playback the recorded one is written over it first. 0x0A8F30 itself is called
 * directly by the main loop, so a hook there is never reached. */
#define PAD_MAX 4096u
static FILE *s_pad_f;
static char s_pad_path[1024];
static uint8_t *s_pad_buf;        /* playback: s_pad_n slots of s_pad_sz bytes */
static uint32_t s_pad_sz, s_pad_n, s_pops, s_pad_used, s_pad_short;
static int s_pad_on;              /* counting pops: set at the countdown */
static void pad_load(void);
/* The pad devices' own input state (+4..+0x30: connected, previous and current buttons +8/+0xC,
 * the six analog values +0x10..+0x24; cPS2Device::ConvertToBxFormat writes them) at the first
 * countdown tick: the first replayed buffer is compared with it for presses (<file>.paddev). */
#define PD_N 4u
#define PD_LO 4u
#define PD_HI 0x30u
static char s_pd_path[1024];
static uint8_t s_pd[PD_N][PD_HI];
static int s_pd_have, s_pd_done;
/* The race tick at the countdown (race+0x18) is saved too, as a last line "K3 <n>", and set again
 * in playback: RaceMan 0x02F800 (places and AI catch-up targets) runs on every 6th race tick, and
 * the countdown starts on a different race tick each run (load time), so without it each run
 * updates the AI on a different beat. */
static uint32_t s_pd_k3;
static int s_pd_k3_have;
static void pd_pin(uint32_t race)
{
    uint32_t app = MEM32(0x001E3C7Cu), c, d, i, k;
    if (app < 0x1000u || (c = MEM32(app + 0x28u)) < 0x1000u || MEM32(c + 0x14u) < PD_N) return;
    if (s_rec) {
        FILE *f = fopen(s_pd_path, "w");
        for (i = 0; i < PD_N; i++) {
            d = MEM32(c + 0x18u + 4u * i);
            if (f) for (k = PD_LO; k < PD_HI; k++) fprintf(f, "%02X%s", d >= 0x1000u ? MEM8(d + k) : 0u, k + 1u < PD_HI ? "" : "\n");
        }
        if (f) { fprintf(f, "K3 %u\n", MEM32(race + 0x18u)); fclose(f); }
        fprintf(stderr, "[REPLAY] pad devices saved, countdown race tick %u\n", MEM32(race + 0x18u));
    } else if (s_play && s_pd_have) {
        for (i = 0; i < PD_N; i++) {
            d = MEM32(c + 0x18u + 4u * i);
            if (d >= 0x1000u) for (k = PD_LO; k < PD_HI; k++) MEM8(d + k) = s_pd[i][k];
        }
        fprintf(stderr, "[REPLAY] pad devices restored\n");
        if (s_pd_k3_have) {
            fprintf(stderr, "[REPLAY] race tick %u set to recorded %u\n", MEM32(race + 0x18u), s_pd_k3);
            MEM32(race + 0x18u) = s_pd_k3;
            if (s_k3 != 0xFFFFFFFFu) s_k3 = s_pd_k3;
        }
    }
}
static void pd_load(void)
{
    FILE *f = fopen(s_pd_path, "r");
    unsigned i, k, v;
    if (!f) return;
    for (i = 0; i < PD_N; i++) for (k = PD_LO; k < PD_HI; k++) { if (fscanf(f, "%2x", &v) != 1) { fclose(f); return; } s_pd[i][k] = (uint8_t)v; }
    s_pd_have = 1;
    if (fscanf(f, " K3 %u", &v) == 1) { s_pd_k3 = v; s_pd_k3_have = 1; }
    fclose(f);
}
static int rl_tick(uint32_t race, uint32_t *k)
{
    uint32_t t = MEM32(race + 0x18u);
    if (!(s_rec || s_play)) { *k = t; return 1; }
    if (s_k3 == 0xFFFFFFFFu) {
        if (MEM32(race + 0x1Cu) != 3u) return 0;
        s_k3 = t;
        s_pops = 0; s_pad_on = 1;
        fprintf(stderr, "[REPLAY] countdown at race tick %u: replay tick 0\n", t);
    }
    if (t < s_k3) return 0;
    *k = t - s_k3;
    return 1;
}
static FILE *s_rec_f;

#define RP_TICKS 200000u
#define RP_SLOTS 8u
static uint32_t *s_play_cmd;     /* [tick * RP_SLOTS + slot] */
static uint8_t *s_play_have;
static unsigned s_played, s_missing;

/* RNG pin points: 0 = roster, 1 = first countdown tick */
static char s_rng_path[1024];
static uint32_t s_rng[2][12];
static int s_rng_have[2], s_rng_done1;

static void rng_pin(int pt)
{
    unsigned i;
    if (s_rec) {
        FILE *f = fopen(s_rng_path, pt ? "a" : "w");
        if (f) {
            fprintf(f, "%d", pt);
            for (i = 0; i < 12; i++) fprintf(f, " %08X", MEM32((i < 6 ? 0x001FAD70u : 0x001FAD88u) + 4u * (i % 6)));
            fprintf(f, "\n"); fclose(f);
        }
        fprintf(stderr, "[REPLAY] rng %d saved\n", pt);
    } else if (s_play && s_rng_have[pt]) {
        for (i = 0; i < 12; i++) MEM32((i < 6 ? 0x001FAD70u : 0x001FAD88u) + 4u * (i % 6)) = s_rng[pt][i];
        fprintf(stderr, "[REPLAY] rng %d restored\n", pt);
    }
}

#define RS_VA 0x001DE900u
#define RS_N_VA 0x001DE8FCu
#define RS_STRIDE 0x98u
#define RS_MAX 8u
static char s_roster_path[1024];

static void roster_pin(void)
{
    unsigned i, n = MEM32(RS_N_VA);
    if (s_rec) {
        FILE *f = fopen(s_roster_path, "w");
        if (n > RS_MAX) n = RS_MAX;
        if (f) {
            fprintf(f, "%u %08X %08X\n", n, MEM32(0x001DECACu), MEM32(0x001DECA4u));
            for (i = 0; i < n * RS_STRIDE; i++) fprintf(f, "%02X%s", MEM8(RS_VA + i), (i + 1) % RS_STRIDE ? "" : "\n");
            fclose(f);
        }
        fprintf(stderr, "[REPLAY] roster saved: %u riders, characters", n);
        for (i = 0; i < n; i++) fprintf(stderr, " %u", MEM32(RS_VA + i * RS_STRIDE + 0x50u));
        fprintf(stderr, "\n");
    } else if (s_play) {
        FILE *f = fopen(s_roster_path, "r");
        unsigned m, d1, d2, b;
        if (!f) { fprintf(stderr, "[REPLAY] no %s: roster not pinned\n", s_roster_path); return; }
        if (fscanf(f, "%u %x %x", &m, &d1, &d2) == 3 && m <= RS_MAX) {
            for (i = 0; i < m * RS_STRIDE; i++) { if (fscanf(f, "%2x", &b) != 1) break; MEM8(RS_VA + i) = (uint8_t)b; }
            if (i == m * RS_STRIDE) {
                MEM32(RS_N_VA) = m; MEM32(0x001DECACu) = d1; MEM32(0x001DECA4u) = d2;
                fprintf(stderr, "[REPLAY] roster restored: %u riders, characters", m);
                for (i = 0; i < m; i++) fprintf(stderr, " %u", MEM32(RS_VA + i * RS_STRIDE + 0x50u));
                fprintf(stderr, "\n");
            } else fprintf(stderr, "[REPLAY] %s is short: roster partly written\n", s_roster_path);
        }
        fclose(f);
    }
}

static void rng_load(void)
{
    FILE *f = fopen(s_rng_path, "r");
    int pt; unsigned i;
    if (!f) { fprintf(stderr, "[REPLAY] no %s: RNG not pinned\n", s_rng_path); return; }
    while (fscanf(f, "%d", &pt) == 1 && pt >= 0 && pt < 2) {
        for (i = 0; i < 12; i++) if (fscanf(f, "%x", &s_rng[pt][i]) != 1) break;
        if (i == 12) s_rng_have[pt] = 1;
    }
    fclose(f);
}

static uint32_t rl_race(void)
{
    uint32_t app = MEM32(0x001E3C7Cu), lvl;
    if (app < 0x1000u || (lvl = MEM32(app + 0x72Cu)) < 0x1000u) return 0;
    return MEM32(lvl + 0x1Cu);
}

static void rl_log(void)
{
    uint32_t race = rl_race(), tick, n, j;
    char line[1024];
    int o;
    if (race < 0x1000u) return;
    if (!rl_tick(race, &tick)) return;
    if (tick == s_last_tick) return;
    if (tick < s_fine) {
        s_last_tick = tick;
        n = MEM32(race + 0x88u);
        o = snprintf(line, sizeof line, "[RACEFINE] t=%u st=%u img=%u", tick, MEM32(race + 0x1Cu), s_rend_since);
        s_rend_since = 0;
        for (j = 0; j < n && j < 8u && o < (int)sizeof line - 120; j++) {
            uint32_t r = MEM32(race + 0xC4u + 4u * j);
            if (r < 0x1000u) continue;
            o += snprintf(line + o, sizeof line - (size_t)o, " | r%u %.4f %.4f %.4f %.4f %.4f %.4f", j,
                          MEMF(r + 0x170u), MEMF(r + 0x174u), MEMF(r + 0x178u),
                          MEMF(r + 0x180u), MEMF(r + 0x184u), MEMF(r + 0x188u));
        }
        fprintf(stderr, "%s\n", line);
        if (s_dump_f && tick < 260u) {
            static uint8_t buf[DUMP_SZ];
            for (j = 0; j < n && j < 8u; j++) {
                uint32_t r = MEM32(race + 0xC4u + 4u * j), h[3], i;
                if (r < 0x1000u) continue;
                h[0] = tick; h[1] = j; h[2] = r;
                for (i = 0; i < DUMP_SZ; i++) buf[i] = MEM8(r + i);
                fwrite(h, 4, 3, s_dump_f); fwrite(buf, 1, DUMP_SZ, s_dump_f);
            }
            if (tick == 259u) { fclose(s_dump_f); s_dump_f = NULL; }
        }
        if (tick % 60u != 0u) return;
        s_last_tick = 0xFFFFFFFFu;
    }
    if (tick % 60u != 0u) return;
    s_last_tick = tick;
    n = MEM32(race + 0x88u);
    o = snprintf(line, sizeof line, "[RACELOG] t=%u st=%u", tick, MEM32(race + 0x1Cu));
    for (j = 0; j < n && j < 8u && o < (int)sizeof line - 96; j++) {
        uint32_t r = MEM32(race + 0xC4u + 4u * j);
        float vx, vy, vz;
        if (r < 0x1000u) continue;
        vx = MEMF(r + 0x180u); vy = MEMF(r + 0x184u); vz = MEMF(r + 0x188u);
        o += snprintf(line + o, sizeof line - (size_t)o, " | r%u %.1f %.1f %.1f v%.1f f%d s%d", j,
                      MEMF(r + 0x170u), MEMF(r + 0x174u), MEMF(r + 0x178u),
                      sqrtf(vx * vx + vy * vy + vz * vz),
                      (int)(int32_t)MEM32(r + 0x448u), (int)(int32_t)MEM32(r + 0x5710u));
    }
    fprintf(stderr, "%s\n", line);
}

/* the rider's slot in the race list, or -1 */
static int rl_slot(uint32_t race, uint32_t rider)
{
    uint32_t n = MEM32(race + 0x88u), j;
    for (j = 0; j < n && j < RP_SLOTS; j++)
        if (MEM32(race + 0xC4u + 4u * j) == rider) return (int)j;
    return -1;
}

static void rp_load(const char *path)
{
    FILE *f = fopen(path, "r");
    unsigned k, j, c, n = 0;
    if (!f) { fprintf(stderr, "[REPLAY] cannot read %s: off\n", path); s_play = 0; return; }
    s_play_cmd = (uint32_t *)calloc((size_t)RP_TICKS * RP_SLOTS, sizeof *s_play_cmd);
    s_play_have = (uint8_t *)calloc((size_t)RP_TICKS * RP_SLOTS, 1);
    if (!s_play_cmd || !s_play_have) { fclose(f); s_play = 0; return; }
    while (fscanf(f, "%u %u %x", &k, &j, &c) == 3)
        if (k < RP_TICKS && j < RP_SLOTS) { s_play_cmd[k * RP_SLOTS + j] = c; s_play_have[k * RP_SLOTS + j] = 1; n++; }
    fclose(f);
    fprintf(stderr, "[REPLAY] play %s: %u commands\n", path, n);
}

static void rl_init(void)
{
    const char *e;
    s_init = 1;
    e = getenv("OT_RACELOG");
    s_log = e && e[0] == '1';
    e = getenv("OT_RACELOG_FINE");
    s_fine = s_log && e ? (uint32_t)strtoul(e, NULL, 0) : 0u;
    if (s_fine) fprintf(stderr, "[RACELOG] fine log below tick %u\n", s_fine);
    e = getenv("OT_RACELOG_DUMP");
    if (e && *e && s_fine >= 260u) {
        char pth[1100];
        const char *m = getenv("OT_REPLAY");
        snprintf(pth, sizeof pth, "%s-%s-%lu.bin", e, m && !strncmp(m, "rec:", 4) ? "rec" : "play", (unsigned long)time(NULL));
        s_dump_f = fopen(pth, "wb");
        fprintf(stderr, "[RACELOG] rider dump %s%s\n", pth, s_dump_f ? "" : ": cannot write");
    }
    e = getenv("OT_RACE_SEED");
    if (e && *e) { s_seed_on = 1; s_seed = (uint32_t)strtoul(e, NULL, 0); }
    e = getenv("OT_REPLAY");
    if (e && !strncmp(e, "rec:", 4)) {
        s_rec_f = fopen(e + 4, "w");
        s_rec = s_rec_f != NULL;
        snprintf(s_rng_path, sizeof s_rng_path, "%s.rng", e + 4);
        snprintf(s_roster_path, sizeof s_roster_path, "%s.roster", e + 4);
        snprintf(s_pad_path, sizeof s_pad_path, "%s.pad", e + 4);
        snprintf(s_pd_path, sizeof s_pd_path, "%s.paddev", e + 4);
        s_pad_f = s_rec ? fopen(s_pad_path, "wb") : NULL;
        if (s_rec && !s_pad_f) fprintf(stderr, "[REPLAY] cannot write %s: no pad snapshots\n", s_pad_path);
        fprintf(stderr, "[REPLAY] record %s%s\n", e + 4, s_rec ? "" : ": cannot write, off");
    } else if (e && !strncmp(e, "play:", 5)) {
        s_play = 1;
        rp_load(e + 5);
        snprintf(s_rng_path, sizeof s_rng_path, "%s.rng", e + 5);
        snprintf(s_roster_path, sizeof s_roster_path, "%s.roster", e + 5);
        snprintf(s_pad_path, sizeof s_pad_path, "%s.pad", e + 5);
        snprintf(s_pd_path, sizeof s_pd_path, "%s.paddev", e + 5);
        rng_load();
        pad_load();
        pd_load();
    }
    if (s_log) fprintf(stderr, "[RACELOG] on\n");
    if (s_seed_on) fprintf(stderr, "[RACELOG] fixed race seed 0x%08X\n", s_seed);
}

/* The race log and the test autopilot both hook 0x05BEB0, and the lookup hands out only the
 * first (this one), so the autopilot's was never installed. Chain to it when it is on. */
void (*autopilot_lookup(unsigned int xbox_va))(void);
static void (*s_next5BEB0)(void) = sub_0005BEB0;

static void hook_5BEB0(void)
{
    uint32_t rider = g_ecx, pcmd = MEM32(g_esp + 4u), sv_eax, sv_ecx, sv_edx;
    if (s_off) { s_next5BEB0(); return; }
    if ((s_rec || s_play) && !s_pd_done) {
        uint32_t race = rl_race();
        if (race >= 0x1000u && MEM32(race + 0x1Cu) == 3u) { s_pd_done = 1; pd_pin(race); }
    }
    if ((s_rec || s_play) && s_seed_on && !s_rng_done1) {
        uint32_t race = rl_race();
        if (race >= 0x1000u && MEM32(race + 0x1Cu) == 3u) { s_rng_done1 = 1; rng_pin(1); }
    }
    s_next5BEB0();    /* the autopilot's hook when it is on, else the original */
    sv_eax = g_eax; sv_ecx = g_ecx; sv_edx = g_edx;
    if (s_rec || s_play) {
        uint32_t race = rl_race();
        int j = race >= 0x1000u ? rl_slot(race, rider) : -1;
        if (j >= 0 && pcmd >= 0x1000u) {
            uint32_t k;
            if (!rl_tick(race, &k)) j = -1;
        }
        if (j >= 0 && pcmd >= 0x1000u) {
            uint32_t k = MEM32(race + 0x18u) - s_k3;
            if (s_rec) { fprintf(s_rec_f, "%u %d %08X\n", k, j, MEM32(pcmd)); if (k % 60u == 0u) fflush(s_rec_f); }
            if (s_play && k < RP_TICKS) {
                if (s_play_have[k * RP_SLOTS + (uint32_t)j]) { MEM32(pcmd) = s_play_cmd[k * RP_SLOTS + (uint32_t)j]; s_played++; }
                else s_missing++;
                if (k > 0 && k % 1800u == 0u && j == 0)
                    fprintf(stderr, "[REPLAY] tick %u: %u replayed, %u not in the file\n", k, s_played, s_missing);
            }
        }
    }
    if (s_log) rl_log();
    g_eax = sv_eax; g_ecx = sv_ecx; g_edx = sv_edx;
}

/* The race render 0x0AB610 (InGameState vt+0x18) runs once per image, after however many
 * 1/60 s ticks were due (loop-camera.md 1.1), and what it runs (effects, Audio_Update) draws
 * from the same two generators as the race. With a replay the generators are put back after
 * each render, so the race draws the same numbers however often the PC draws.
 * Changes only what the picture and sounds draw at random. Chained like hud_anchor.c. */
extern void sub_000AB610(void);
static recomp_func_t s_rend_next;
static int s_rend_resolving, s_rend_resolved;
static unsigned s_rend_n, s_rend_drew;

static void hook_AB610(void)
{
    uint32_t sv[12];
    unsigned i;
    int drew = 0;
    if (s_off) { if (s_rend_next) s_rend_next(); else sub_000AB610(); return; }
    for (i = 0; i < 12; i++) sv[i] = MEM32((i < 6 ? 0x001FAD70u : 0x001FAD88u) + 4u * (i % 6));
    if (s_rend_next) s_rend_next(); else sub_000AB610();
    for (i = 0; i < 12; i++) {
        uint32_t a = (i < 6 ? 0x001FAD70u : 0x001FAD88u) + 4u * (i % 6);
        if (MEM32(a) != sv[i]) { drew = 1; MEM32(a) = sv[i]; }
    }
    s_rend_n++; s_rend_since++; s_rend_drew += (unsigned)drew;
    if (s_rend_n % 3600u == 0u)
        fprintf(stderr, "[REPLAY] renders %u, %u drew race random numbers (put back)\n", s_rend_n, s_rend_drew);
}

static void pad_load(void)
{
    FILE *f = fopen(s_pad_path, "rb");
    uint32_t h[2];
    long len;
    if (!f) { fprintf(stderr, "[REPLAY] no %s: live pad\n", s_pad_path); return; }
    fseek(f, 0, SEEK_END); len = ftell(f); fseek(f, 0, SEEK_SET);
    if (fread(h, 4, 2, f) == 2 && h[0] == 0x44415052u && h[1] > 0u && h[1] <= PAD_MAX && len > 8) {
        s_pad_sz = h[1];
        s_pad_n = (uint32_t)((len - 8) / (long)s_pad_sz);
        s_pad_buf = (uint8_t *)malloc((size_t)s_pad_n * s_pad_sz);
        if (s_pad_buf) s_pad_n = (uint32_t)fread(s_pad_buf, s_pad_sz, s_pad_n, f);
        else s_pad_n = 0;
    }
    fclose(f);
    fprintf(stderr, "[REPLAY] pad %s: %u slots of %u bytes\n", s_pad_path, s_pad_n, s_pad_sz);
}

extern void sub_000A9350(void);
static void hook_A9350(void)       /* cPS2Device::ConvertToBxFormat: before the original */
{
    uint32_t buf = MEM32(g_esp + 4u), i, sz = 0x16u;
    if (!s_off && s_pad_on && buf >= 0x1000u) {
        if (s_rec && s_pad_f) {
            if (ftell(s_pad_f) == 0) { uint32_t h[2] = { 0x44415052u, sz }; fwrite(h, 4, 2, s_pad_f); }
            for (i = 0; i < sz; i++) fputc(MEM8(buf + i), s_pad_f);
        } else if (s_play && s_pad_buf) {
            if (s_pops < s_pad_n && sz == s_pad_sz) {
                const uint8_t *b = s_pad_buf + (size_t)s_pops * s_pad_sz;
                for (i = 0; i < sz; i++) MEM8(buf + i) = b[i];
                s_pad_used++;
            } else s_pad_short++;
            if (s_pops > 0u && s_pops % 14400u == 0u)
                fprintf(stderr, "[REPLAY] pad call %u: %u replayed, %u past the file\n", s_pops, s_pad_used, s_pad_short);
        }
        s_pops++;
    }
    sub_000A9350();
}

/* Progress block (the save: record tables, best times, medals, unlocks), 0x1DBF54..+0x29A8,
 * saved by MCMenu_SaveGame 0x0E5990. Kept as it was when the level loaded and put back when the
 * race ends, so nothing this tool touched counts as a player's time or record. */
#define PB_VA 0x001DBF54u
#define PB_SZ 0x29A8u
static uint8_t s_pb[PB_SZ];
static int s_pb_have;

/* Human riders in the roster: setup +0x7D is the pad port, -1 for a computer rider. */
static unsigned rl_humans(void)
{
    unsigned i, n = MEM32(RS_N_VA), h = 0;
    if (n > RS_MAX) n = RS_MAX;
    for (i = 0; i < n; i++) if (SMEM8(RS_VA + i * RS_STRIDE + 0x7Du) >= 0) h++;
    return h;
}

static void rl_switch_off(const char *why)
{
    s_off = 1;
    s_log = s_rec = s_play = s_seed_on = 0;
    s_pad_on = 0;
    if (s_rec_f) { fclose(s_rec_f); s_rec_f = NULL; }
    if (s_pad_f) { fclose(s_pad_f); s_pad_f = NULL; }
    if (s_dump_f) { fclose(s_dump_f); s_dump_f = NULL; }
    fprintf(stderr, "[RACELOG] %s: off for the rest of this session\n", why);
}

static void hook_AC9B0(void)       /* InGameState_LoadLevel: before the original */
{
    uint32_t i;
    if (!s_off) {
        if (np_net_mode() != 0) rl_switch_off("netplay is on");
        else if (rl_humans() > 1u) rl_switch_off("more than one player");
    }
    if (!s_off) {
        for (i = 0; i < PB_SZ; i++) s_pb[i] = MEM8(PB_VA + i);
        s_pb_have = 1;
        if (s_seed_on) {
            MEM32(0x001DEC9Cu) = s_seed ^ 0x5A5A5A5Au;
            if (s_rec || s_play) roster_pin();
        }
    }
    sub_000AC9B0();
}

/* EndRaceState_OnEnter (vt 0x19A4A8 slot 0, reached only by indirect calls): after the original,
 * which writes the race's results through Progress_RecordRaceResult 0x06C9A0, the progress
 * block goes back to its copy from the level load, the five new-record entries 0x1DBEF8..0x1DBF47
 * to -1 (none: no name entry), and the unlock list (count [0x1E147C], flag 0x1DF3EC) is emptied. */
extern void sub_0002D890(void);
static void hook_2D890(void)
{
    uint32_t i, sv_eax, changed = 0;
    sub_0002D890();
    sv_eax = g_eax;
    if (!s_off && s_pb_have) {
        for (i = 0; i < PB_SZ; i++) { changed += MEM8(PB_VA + i) != s_pb[i]; MEM8(PB_VA + i) = s_pb[i]; }
        for (i = 0; i < 0x50u; i++) MEM8(0x001DBEF8u + i) = 0xFFu;
        MEM32(0x001E147Cu) = 0;
        MEM8(0x001DF3ECu) = 0;
        fprintf(stderr, "[RACELOG] race over: progress put back (%u bytes had changed), no record or unlock kept\n", changed);
    }
    g_eax = sv_eax;
}

static void hook_2E040(void)       /* Race_ResetPlayerRoster: before the original */
{
    if (s_off) { sub_0002E040(); return; }
    MEM32(0x001DEC98u) = s_seed;
    if (s_rec_f) fflush(s_rec_f);
    if (s_rec || s_play) { rng_pin(0); s_rng_done1 = 0; s_k3 = 0xFFFFFFFFu; s_last_tick = 0xFFFFFFFFu; s_pad_on = 0; s_pd_done = 0; if (s_pad_f) fflush(s_pad_f); }
    sub_0002E040();
}

void (*ot_racelog_lookup(uint32_t xbox_va))(void)
{
    if (!s_init) rl_init();
    if (xbox_va == 0x0005BEB0u && (s_log || s_rec || s_play)) {
        void (*ap)(void) = autopilot_lookup(0x0005BEB0u);
        if (ap) { s_next5BEB0 = ap; fprintf(stderr, "[RACELOG] 0x05BEB0 chained to the autopilot\n"); }
        return hook_5BEB0;
    }
    if (xbox_va == 0x000A9350u && (s_rec || s_play)) return hook_A9350;
    if (xbox_va == 0x000AB610u && (s_rec || s_play) && !s_rend_resolving) {
        /* the next hook is found here, while the hook before (hud_anchor) is resolving and
         * so returns none: resolving later from hook_AB610 would find hud_anchor again */
        if (!s_rend_resolved) {
            s_rend_resolving = 1;
            s_rend_next = recomp_lookup_manual(0x000AB610u);
            s_rend_resolving = 0;
            s_rend_resolved = 1;
        }
        return hook_AB610;
    }
    if (xbox_va == 0x000AC9B0u && (s_log || s_rec || s_play || s_seed_on)) return hook_AC9B0;
    if (xbox_va == 0x0002D890u && (s_log || s_rec || s_play || s_seed_on)) return hook_2D890;
    if (s_seed_on && xbox_va == 0x0002E040u) return hook_2E040;
    return 0;
}
#endif /* OT_RACELOG_TOOL */
