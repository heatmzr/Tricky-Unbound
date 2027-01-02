/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr
 *
 * packgate: a gate start for course packs that ask for it (gatestart.txt; XBOX_PACK_GATESTART=0/1 overrides).
 *
 * A course pack races in the Untracked slot (course 7). PreRaceState_Update 0x02EEC0 (at 0x02F150) and
 * 0x02F2FC (at 0x02F3BB) call 0x032760 (rider start setup, thiscall, one argument) for every rider with
 * a "gate start" flag: 1 for the gate courses, 0 for course 7, whose riders do Untracked's helicopter
 * drop instead (event 1 while waiting, then a get-up, physics mode 6 / event 18, at GO). On a pack with
 * a start gate that reads as riders sunk into the snow. With the switch on, and only while a pack is
 * the served mountain (alttracks_served_root) and that pack asks for it (gatestart.txt in its folder),
 * the flag is set to 1, as on the gate courses, before the race only.
 * The disc's own Untracked is never changed.
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "recomp/recomp_types.h"
#include "alttracks.h"
#include "packgate.h"

void sub_00032760(void);
void sub_0002D440(void);   /* StartRaceState_OnExit: course 7 plays "NoCountdown" and skips the countdown */
void sub_0002D490(void);   /* CountdownState_Update: plays "EndCountdown" at GO, except on course 7 */
void sub_0002EA50(void);   /* CountdownState_OnEnter: course 7 gives every rider 0x034160(0) = behaviour 17 (drop),
                             * no "StartCountdown" script and no 2.5 s timer; gate courses give 0x034160(1) = 8 (gate) */


/* Off unless the pack asks: a file "gatestart.txt" in the pack's served folder turns it on for that pack.
 * XBOX_PACK_GATESTART=0 turns it off everywhere, =1 on for every pack (tests). */
static int on(const char *root)
{
    static char last[1100];
    static int v;
    const char *e = getenv("XBOX_PACK_GATESTART");
    if (e && e[0] == '0') return 0;
    if (e && e[0] == '1') return 1;
    if (!root) return 0;
    if (strcmp(last, root) != 0) {
        char fn[1200]; FILE *f;
        snprintf(last, sizeof last, "%s", root);
        snprintf(fn, sizeof fn, "%s/gatestart.txt", root);
        v = (f = fopen(fn, "rb")) != NULL;
        if (f) fclose(f);
        fprintf(stderr, "[PACKGATE] %s: %s\n", root, v ? "gate start (gatestart.txt)" : "the pack's own start");
    }
    return v;
}

static int gate_pack(void)
{
    const char *root = alttracks_served_root();
    return root && on(root);
}

/* The course-7 tests in these two states, as on a gate course: the course id reads 0 during the call. */
static void as_gate_course(void (*fn)(void), const char *what)
{
    static int logged[3];
    uint32_t c = MEM32(0x001DEC90u);
    int k = fn == sub_0002D440 ? 0 : fn == sub_0002D490 ? 1 : 2;
    MEM32(0x001DEC90u) = 0u;
    fn();
    MEM32(0x001DEC90u) = c;
    if (!logged[k]) { logged[k] = 1; fprintf(stderr, "[PACKGATE] %s as on a gate course\n", what); }
}

void hook_packgate_0002D440(void)
{
    if (gate_pack()) as_gate_course(sub_0002D440, "start: countdown kept"); else sub_0002D440();
}

void hook_packgate_0002EA50(void)
{
    if (gate_pack()) as_gate_course(sub_0002EA50, "countdown start: gate stance, StartCountdown, 2.5 s"); else sub_0002EA50();
}

void hook_packgate_0002D490(void)
{
    if (gate_pack()) as_gate_course(sub_0002D490, "countdown: EndCountdown at GO"); else sub_0002D490();
}

/* Called directly by the game (fix_manual_hook_calls.py routes the direct calls here), so the switch is
 * read inside: with it off the call goes straight on, unchanged. */
void hook_packgate_00032760(void)
{
    static int logged;
    const char *root = alttracks_served_root();
    if (!on(root)) root = NULL;
    uint32_t app = MEM32(0x1E3C7Cu), lvl = app ? MEM32(app + 0x72Cu) : 0, race = lvl ? MEM32(lvl + 0x1Cu) : 0;
    uint32_t st = race ? MEM32(race + 0x1Cu) : 99u;
    /* Only before the race (states 0..2): 0x0342A0 also calls it, always with 0, and a rider reset
     * during the race must stay as it is. */
    {
        static int n;
        if (n < 7) { n++; fprintf(stderr, "[PACKGATE] call: rider %08X, gate %u, race state %u, pack %s\n", g_ecx,
                                    MEM8(g_esp + 4u), st, root ? root : "(none or not asking)"); }
    }
    /* The flag is a bool pushed as a whole register: only its low byte counts (the rest is left over). */
    if (root && st <= 2u && MEM8(g_esp + 4u) == 0u) {
        MEM8(g_esp + 4u) = 1u;
        if (!logged) { logged = 1; fprintf(stderr, "[PACKGATE] gate start for the pack's riders\n"); }
    }
    sub_00032760();
}

void (*packgate_lookup(unsigned int xbox_va))(void)
{
    if (xbox_va == 0x00032760u) return hook_packgate_00032760;
    if (xbox_va == 0x0002D440u) return hook_packgate_0002D440;
    if (xbox_va == 0x0002D490u) return hook_packgate_0002D490;
    if (xbox_va == 0x0002EA50u) return hook_packgate_0002EA50;
    return 0;
}
