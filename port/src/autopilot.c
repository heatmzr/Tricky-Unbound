/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr
 *
 * Tricky Unbound, test only: the computer riders' own brain rides player 1's rider.
 * Player 1 keeps the camera, the HUD, the chosen rider and board; only the command word that the
 * pad would give comes from the game's AI instead.
 *
 * How: the AI code (AI_BuildCommand 0x048AB0 and everything it calls) reaches its rider through
 * the base-class offset table at B+0x30 (vbtable 0x188EB0 = {0, 0x890}: R = B + 0x30 + 0x890).
 * A copy of a computer rider's AI block B (0x8C0 bytes) gets its own table whose offset leads to
 * player 1's rider instead, is reset with AI_Init 0x0483C0, and is asked for a command each tick
 * in place of the pad (Player_Command 0x05BEB0). The rubber-band speed factor the AI writes on
 * its rider (R+0x15C, 0x0317D0) is put back, so the player's speed rules stay the original's.
 * AI_CheckStuck's reset bit comes with the command, so a stuck test rider is put back.
 *
 * Switches (off = exactly the original; never with netplay):
 *   XBOX_AUTOPILOT=1        take over player 1 when the race runs (race state 4, after GO)
 *   XBOX_AUTOPILOT_AT=<s>   seconds after GO to take over (default 0)
 * Log: "[AUTOPILOT]" lines every 5 s with the AI path, distance to go and finish time.
 */
#include <stdio.h>
#include <math.h>
#include <wchar.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "recomp/recomp_types.h"
#include "autopilot.h"

extern int g_np_net_on;
void sub_0005BEB0(void);   /* Player_Command(cmd*): thiscall rider, ret 4 */
void sub_00048AB0(void);   /* AI_BuildCommand(cmd*): thiscall on the rider part (B + 0x8C0), ret 4 */
void sub_000483C0(void);   /* AI_Init: thiscall B */
void sub_00150D70(void);   /* arena alloc(name, size, flags): cdecl */

#define GAME_PTR  0x1E3C7Cu
#define PATHSET   0x1E3F38u
#define B_SIZE    0x8C0u

static int s_on = -1;
static float s_at;
static uint32_t s_fake, s_vbt, s_rider, s_race;
static double s_t4 = -1.0, s_tlog;
static int s_finished, s_slot;

static double now_s(void)
{
    struct timespec t;
    timespec_get(&t, TIME_UTC);
    return (double)t.tv_sec + t.tv_nsec * 1e-9;
}

static uint32_t arena_alloc(uint32_t size)
{
    uint32_t esp0 = g_esp, ebp0 = g_seh_ebp, eax0 = g_eax, ecx0 = g_ecx, p;
    PUSH32(g_esp, 0x40u); PUSH32(g_esp, size); PUSH32(g_esp, 0x1BA000u); PUSH32(g_esp, 0);
    sub_00150D70();
    p = g_eax;
    g_esp = esp0; g_seh_ebp = ebp0; g_eax = eax0; g_ecx = ecx0;
    return p;
}

/* A computer rider of this race to copy the AI block from: its rider part's vtable is 0x188D50. */
static uint32_t donor_block(uint32_t race)
{
    uint32_t nr = MEM32(race + 0x88u);
    for (uint32_t j = 0; j < nr && j < 8; j++) {
        uint32_t r = MEM32(race + 0xC4u + 4u * j);
        if (r >= 0x1000u && MEM32(r) == 0x188D50u && MEM32(r - B_SIZE + 0x30u) == 0x188EB0u) return r - B_SIZE;
    }
    return 0;
}

/* Build (once per race) the AI block that rides player 1's rider. */
static int make_brain(uint32_t race, uint32_t rider)
{
    uint32_t donor = donor_block(race), esp0, ebp0, eax0, ecx0;
    if (!donor) { fprintf(stderr, "[AUTOPILOT] no computer rider in this race to copy the AI from\n"); return 0; }
    if (!s_fake && !(s_fake = arena_alloc(B_SIZE + 0x6000u))) { fprintf(stderr, "[AUTOPILOT] no room\n"); return 0; }
    if (!s_vbt && !(s_vbt = arena_alloc(16u))) { fprintf(stderr, "[AUTOPILOT] no room\n"); return 0; }
    memset((void *)XBOX_PTR(s_fake), 0, B_SIZE + 0x6000u);   /* room past B in case a call treats B+0x8C0 as a rider */
    memcpy((void *)XBOX_PTR(s_fake), (const void *)XBOX_PTR(donor), B_SIZE);
    MEM32(s_vbt) = MEM32(0x188EB0u);
    MEM32(s_vbt + 4u) = rider - (s_fake + 0x30u);            /* R = B + 0x30 + offset: player 1's rider */
    MEM32(s_fake + 0x30u) = s_vbt;
    esp0 = g_esp; ebp0 = g_seh_ebp; eax0 = g_eax; ecx0 = g_ecx;
    PUSH32(g_esp, 0); g_ecx = s_fake; sub_000483C0();
    g_esp = esp0; g_seh_ebp = ebp0; g_eax = eax0; g_ecx = ecx0;
    s_rider = rider; s_race = race; s_finished = 0;
    fprintf(stderr, "[AUTOPILOT] player 1's rider %08X (race slot %d) now rides on the AI (block copied from %08X)\n", rider, s_slot, donor);
    return 1;
}

static void log_state(double t, const char *why)
{
    uint32_t r = s_rider, p = MEM32(r + 0x55B4u), a = MEM32(PATHSET + 4u), n = MEM32(PATHSET);
    int idx = (p >= a && p < a + n * 0x40u) ? (int)((p - a) / 0x40u) : -1;
    int fin = (int)MEM32(r + 0x448u);
    fprintf(stderr, "[AUTOPILOT] %s +%.0f s: AI path %d, %.0f m to go, at %.0f %.0f %.0f m, state %u, finish %s%.2f s\n",
            why, t, idx, MEMF(r + 0x3A4u) / 100.0f, MEMF(r + 0x170u) / 100.0f, MEMF(r + 0x174u) / 100.0f,
            MEMF(r + 0x178u) / 100.0f, MEM32(r + 0x458u), fin < 0 ? "none " : "", fin < 0 ? 0.0 : fin / 100.0);
}

/* XBOX_AUTOPILOT_ANIMLOG=1: every rider's animation layers (anim player R+0x4514, ids at +8, 0x300 = none),
 * event state R+0x458 and speed |R+0x180| from 1 s before GO (countdown race+0x14 >= -120, 1/120 s units)
 * to 2 s after; a line when a rider's anims or event state change, and every 0.25 s. */
#ifdef _WIN32
void d3d8_RequestScreenshot(const wchar_t *path);   /* PNG, end of next frame */
int d3d8_ScreenshotPending(void);
#endif

static void anim_log(uint32_t race, double t)
{
    static int on = -1;
    static uint32_t prev[8][4];
    static double last;
    uint32_t st = MEM32(race + 0x1Cu), nr = MEM32(race + 0x88u);
    double go;
    int tick;
    if (on < 0) { const char *e = getenv("XBOX_AUTOPILOT_ANIMLOG"); on = e && e[0] == '1'; }
    if (!on) return;
    if (st == 3u) { float c = MEMF(race + 0x14u); go = c / 120.0; }
    else if (st == 4u) { go = s_t4 < 0.0 ? 0.0 : t - s_t4; if (go > 4.0) return; }
    else return;
    tick = go - last >= 0.25 || go < last;
    if (tick) last = go;
#ifdef _WIN32
    {   /* XBOX_AUTOPILOT_SHOTS=<path prefix>: the game's own screenshots every 0.25 s from 2.5 s before GO
         * (countdown start) to 4 s after, named by the time from GO */
        const char *pre = getenv("XBOX_AUTOPILOT_SHOTS");
        static double shot_last = -99.0;
        if (go < shot_last) shot_last = go - 1.0;             /* the countdown starts after a GO+0 tick */
        if (pre && pre[0] && go - shot_last >= 0.25 && !d3d8_ScreenshotPending()) {
            wchar_t path[260];
            shot_last = go;
            _snwprintf(path, 260, L"%hsgo%+06.2f.png", pre, go);
            path[259] = 0;
            d3d8_RequestScreenshot(path);
        }
    }
#endif
    for (uint32_t j = 0; j < nr && j < 8; j++) {
        uint32_t r = MEM32(race + 0xC4u + 4u * j), a0, a1, a2, ev;
        float vx, vy, vz;
        if (!r) continue;
        a0 = MEM32(r + 0x451Cu); a1 = MEM32(r + 0x4520u); a2 = MEM32(r + 0x4524u); ev = MEM32(r + 0x458u);
        if (!tick && a0 == prev[j][0] && a1 == prev[j][1] && a2 == prev[j][2] && ev == prev[j][3]) continue;
        prev[j][0] = a0; prev[j][1] = a1; prev[j][2] = a2; prev[j][3] = ev;
        vx = MEMF(r + 0x180u); vy = MEMF(r + 0x184u); vz = MEMF(r + 0x188u);
        fprintf(stderr, "[ANIM] GO%+.3f s slot %u%s: anims %X %X %X, event %u, speed %.0f cm/s\n", go, j,
                MEM32(r) == 0x188D50u ? " AI" : " player", a0, a1, a2, ev, sqrt(vx * vx + vy * vy + vz * vz));
    }
}

static void hook_5BEB0(void)
{
    uint32_t rider = g_ecx, pcmd = MEM32(g_esp + 4u), esp0 = g_esp;
    uint32_t app = MEM32(GAME_PTR), lvl = app ? MEM32(app + 0x72Cu) : 0, race = lvl ? MEM32(lvl + 0x1Cu) : 0;
    double t = now_s();
    sub_0005BEB0();                                        /* the pad as always (its own state stays right) */
    {   /* player 1: the first rider the pad command runs for (one local player; netplay is excluded) */
        static uint32_t first;
        uint32_t nr = race ? MEM32(race + 0x88u) : 0, j;
        for (j = 0; j < nr && j < 8 && MEM32(race + 0xC4u + 4u * j) != rider; j++) {}
        if (j >= nr || j >= 8) return;
        if (!first || s_race != race) first = rider;
        if (rider != first) return;
        s_slot = (int)j;
    }
    anim_log(race, t);
    if (MEM32(race + 0x1Cu) != 4u) { s_t4 = -1.0; return; }
    if (s_t4 < 0.0) s_t4 = t;
    if (t - s_t4 < s_at) return;
    if ((s_race != race || s_rider != rider) && !make_brain(race, rider)) { s_at = 1e9f; return; }
    {
        uint32_t esp1 = g_esp, ebp0 = g_seh_ebp, eax0 = g_eax, ecx0 = g_ecx, edx0 = g_edx;
        uint32_t speed = MEM32(rider + 0x15Cu);
        uint32_t human = MEM32(rider + 0x44Cu);            /* the player/computer field the AI think overwrites */
        PUSH32(g_esp, pcmd); PUSH32(g_esp, 0);
        g_ecx = s_fake + B_SIZE;
        sub_00048AB0();
        g_esp = esp1; g_seh_ebp = ebp0; g_eax = eax0; g_ecx = ecx0; g_edx = edx0;
        MEM32(rider + 0x15Cu) = speed;                     /* the player's rubber band stays the original's */
        MEM32(rider + 0x44Cu) = human;                     /* player 1 stays a player for tools and the HUD (camps) */
    }
    (void)esp0;
    /* once a second while player 1 is steered, so a checker can reject a ride without it */
    if (t - s_tlog >= 1.0) { s_tlog = t; log_state(t - s_t4, "riding, steered"); }
    if (!s_finished && (int)MEM32(rider + 0x448u) >= 0) { s_finished = 1; log_state(t - s_t4, "FINISHED"); }
}

void (*autopilot_lookup(unsigned int xbox_va))(void)
{
    if (s_on < 0) {
        const char *e = getenv("XBOX_AUTOPILOT"), *a = getenv("XBOX_AUTOPILOT_AT");
        s_on = e && e[0] == '1';
        s_at = a ? (float)atof(a) : 0.0f;
        if (s_on) fprintf(stderr, "[AUTOPILOT] on: player 1 rides on the AI %.0f s after GO (test only)\n", s_at);
    }
    if (!s_on || g_np_net_on) return 0;
    if (xbox_va == 0x0005BEB0u) return hook_5BEB0;
    return 0;
}
