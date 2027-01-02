/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/*
 * tapwin.c -- see tapwin.h. The window's touch messages are read by taking
 * the host window's procedure over once; everything else goes on to it.
 * Built with TAPWIN_NO_GAME (the tests): the gesture and the place only.
 */
#include "tapwin.h"
#include "aspect.h"

#include <math.h>
#include <string.h>

#define TAP_MS     600u     /* longer is not a tap (as on the phone) */
#define TAP_MOVE   0.035f   /* of the window's height */
#define SWIPE_MS   500u
#define SWIPE_MOVE 0.12f

int tapwin_finger(TapWin *s, int what, uint32_t id, float x, float y, int h, uint32_t now)
{
    float dx, dy;
    if (what == TW_CANCEL) { memset(s, 0, sizeof *s); return TW_NOTHING; }
    if (what == TW_DOWN) {
        if (s->fingers++) { s->spoilt = 1; return TW_NOTHING; }     /* two fingers: neither */
        s->spoilt = 0;
        s->id = id; s->t0 = now;
        s->x0 = s->x = x; s->y0 = s->y = y;
        return TW_NOTHING;
    }
    if (!s->fingers) return TW_NOTHING;
    if (id == s->id) { s->x = x; s->y = y; }
    if (what != TW_UP) return TW_NOTHING;
    if (--s->fingers || s->spoilt || id != s->id || h <= 0 || now - s->t0 > TAP_MS) return TW_NOTHING;
    dx = s->x - s->x0; dy = s->y - s->y0;
    if (fabsf(dx) <= TAP_MOVE * h && fabsf(dy) <= TAP_MOVE * h) return TW_TAP;
    if (now - s->t0 < SWIPE_MS && fabsf(dx) >= SWIPE_MOVE * h && fabsf(dx) >= 2.0f * fabsf(dy)) return dx < 0 ? TW_SWIPE_LEFT : TW_SWIPE_RIGHT;
    return TW_NOTHING;
}

int tapwin_place(float x, float y, int w, int h, double aspect, int menus, float size, float *u, float *v)
{
    float pw, ph, fw;
    if (w <= 0 || h <= 0) return TW_OUTSIDE;
    if (aspect < 1.0) aspect = (double)w / h;
    pw = (float)w; ph = (float)h;                       /* the picture, whole and centred */
    if (pw / ph > aspect) pw = (float)(ph * aspect); else ph = (float)(pw / aspect);
    x -= (w - pw) * 0.5f; y -= (h - ph) * 0.5f;
    if (x < 0 || y < 0 || x > pw || y > ph) return TW_OUTSIDE;
    fw = ph * (menus == ASPECT_MENUS_169 ? 16.0f / 9.0f : 4.0f / 3.0f);
    if (fw > pw) fw = pw;                               /* the menus' frame, full height, centred */
    *u = (x - (pw - fw) * 0.5f) / fw;
    *v = y / ph;
    if (menus == ASPECT_MENUS_WIDE && size > 0.1f) { *u = 0.5f + (*u - 0.5f) / size; *v = 0.5f + (*v - 0.5f) / size; }
    if (*v < 0 || *v > 1) return TW_OUTSIDE;
    if (*u >= 0 && *u <= 1) return TW_INSIDE;
    /* below the pictures (the menus' y 380 of 480, in their 0.90625 safe area) nothing steps */
    return menus != ASPECT_MENUS_WIDE || *v >= 0.764f ? TW_OUTSIDE : *u < 0 ? TW_LEFT_OF : TW_RIGHT_OF;
}

#if defined(_WIN32) && !defined(TAPWIN_NO_GAME)

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <windowsx.h>
#include <mmsystem.h>
#include <xinput.h>
#include <stdio.h>
#include <stdlib.h>

#include "controls.h"
#include "ot_racemenu.h"
#include "android/ot_tapmenu.h"

HWND d3d8_GetHostWindow(void);          /* xboxrecomp d3d8_device.c */
double d3d8_HostAspect(void);

static WNDPROC s_prev;
static TapWin s_f;                      /* the window's thread */
static SRWLOCK s_lock = SRWLOCK_INIT;   /* the gesture on its way to the game's thread */
static struct { int kind, w, h; float x, y; } s_new;

static LRESULT CALLBACK wnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_POINTERDOWN || msg == WM_POINTERUPDATE || msg == WM_POINTERUP || msg == WM_POINTERCAPTURECHANGED) {
        POINTER_INPUT_TYPE type = PT_POINTER;
        UINT32 id = GET_POINTERID_WPARAM(wp);
        if (GetPointerType(id, &type) && (type == PT_TOUCH || type == PT_PEN)) {
            POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            RECT rc = { 0, 0, 0, 0 };
            int what = msg == WM_POINTERDOWN ? TW_DOWN : msg == WM_POINTERUP ? TW_UP :
                       msg == WM_POINTERUPDATE ? TW_MOVE : TW_CANCEL, k;
            if (what == TW_MOVE && !IS_POINTER_INCONTACT_WPARAM(wp)) return 0;      /* a pen above the glass */
            ScreenToClient(h, &p);
            GetClientRect(h, &rc);
            k = tapwin_finger(&s_f, what, id, (float)p.x, (float)p.y, rc.bottom, GetTickCount());
            if (k != TW_NOTHING) {
                AcquireSRWLockExclusive(&s_lock);
                s_new.kind = k; s_new.w = rc.right; s_new.h = rc.bottom;
                s_new.x = (float)p.x; s_new.y = (float)p.y;
                ReleaseSRWLockExclusive(&s_lock);
            }
            return 0;                   /* no mouse click made of it */
        }
    }
    return CallWindowProcW(s_prev, h, msg, wp, lp);
}

static int on(void)
{
    static int v = -1;
    if (v < 0) {
        const char *e = getenv("OT_TAPMENU");
        v = e && *e && *e != '0';
    }
    return v;
}

/* Test only: OT_TAPWIN_TEST="640,360@20;L@25;R@28" -- a tap at that place of the window, or a swipe, so many
 * seconds after the first pad read. As if a finger had done it; the log also says how often the pad is read. */
static void test_taps(DWORD now, DWORD ticks, HWND h)
{
    static const char *e;
    static DWORD t0, last, reads, n0;
    static int init;
    const char *at;
    if (!init) { init = 1; e = getenv("OT_TAPWIN_TEST"); t0 = last = now; }
    if (!e) return;
    reads++;
    if (now - last >= 10000u) {
        fprintf(stderr, "[TAPWIN] in %u ms: %u pad reads, %u counted\n", (unsigned)(now - last), (unsigned)reads, (unsigned)(ticks - n0));
        fflush(stderr);
        last = now; reads = 0; n0 = ticks;
    }
    if (!*e || !(at = strchr(e, '@')) || now - t0 < (DWORD)(atof(at + 1) * 1000.0)) return;
    AcquireSRWLockExclusive(&s_lock);
    { RECT rc = { 0, 0, 0, 0 }; GetClientRect(h, &rc); s_new.w = rc.right; s_new.h = rc.bottom; }
    s_new.kind = *e == 'L' ? TW_SWIPE_LEFT : *e == 'R' ? TW_SWIPE_RIGHT : TW_TAP;
    if (s_new.kind == TW_TAP) sscanf(e, "%f,%f", &s_new.x, &s_new.y);
    fprintf(stderr, "[TAPWIN] test: %.*s in %d x %d\n", (int)strcspn(e, ";"), e, s_new.w, s_new.h); fflush(stderr);
    ReleaseSRWLockExclusive(&s_lock);
    e = strchr(e, ';');
    e = e ? e + 1 : "";
}

/* riding: a race under way with none of its own menus up */
static int riding(void)
{
    uint32_t app = otrm_ptr(0x1E3C7Cu), race = app ? otrm_ptr(otrm_ptr(app + 0x72Cu) + 0x1Cu) : 0, st;
    st = race ? otrm_rd(race + 0x1Cu) : 0;              /* 3 countdown, 4 race */
    return (st == 3u || st == 4u) && !ot_tapmenu_race_menu_up();
}

void tapwin_pad(ControlsPad *cp)
{
    static const struct { WORD x; int ctl; } an[] = {   /* Cross is A, by position */
        { XINPUT_GAMEPAD_A, CTL_A }, { XINPUT_GAMEPAD_B, CTL_B }, { XINPUT_GAMEPAD_X, CTL_X }, { XINPUT_GAMEPAD_Y, CTL_Y },
    };
    static DWORD s_frame_at, s_ticks;
    DWORD t;
    int menus;
    HWND h;
    WORD b;
    int i, kind;
    float x, y, u, v;
    int w, hh;
    if (!on()) return;
    if (!s_prev) {
        if (!(h = d3d8_GetHostWindow())) return;
        s_prev = (WNDPROC)GetWindowLongPtrW(h, GWLP_WNDPROC);
        SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)wnd_proc);
        fprintf(stderr, "[TAPWIN] the menus take taps\n"); fflush(stderr);
    }
    t = timeGetTime();                  /* once a tick, however often the pad is read in it */
    if (t - s_frame_at >= 5u) { s_frame_at = t; s_ticks++; ot_tapmenu_frame(); }
    test_taps(t, s_ticks, d3d8_GetHostWindow());
    AcquireSRWLockExclusive(&s_lock);
    kind = s_new.kind; x = s_new.x; y = s_new.y; w = s_new.w; hh = s_new.h;
    s_new.kind = TW_NOTHING;
    ReleaseSRWLockExclusive(&s_lock);
    menus = !riding() && !controls_suspended();
    for (i = 0, b = cp->buttons; i < 8; i++) if (cp->analog[i] >= 30) b = 1;
    if (!menus || b || abs(cp->lx) > 16000 || abs(cp->ly) > 16000) { ot_tapmenu_cancel(); return; }
    if (kind == TW_SWIPE_LEFT) ot_tapmenu_swipe(-1);
    else if (kind == TW_SWIPE_RIGHT) ot_tapmenu_swipe(1);
    else if (kind == TW_TAP) {
        int m = g_aspect_menus_wide ? ASPECT_MENUS_WIDE : g_aspect_menus43 ? ASPECT_MENUS_43 : ASPECT_MENUS_169;
        switch (tapwin_place(x, y, w, hh, d3d8_HostAspect(), m, g_aspect_menu_2d, &u, &v)) {
        case TW_INSIDE:   ot_tapmenu_tap(u * 640.0f, v * 480.0f, 640, 480); break;
        case TW_LEFT_OF:  ot_tapmenu_swipe(1); break;   /* the picture to the left comes in */
        case TW_RIGHT_OF: ot_tapmenu_swipe(-1); break;
        default: break;
        }
    }
    b = ot_tapmenu_pad(GetTickCount());
    cp->buttons |= b & 0x3Fu;           /* D-pad, Start, Back: the same bits */
    for (i = 0; i < 4; i++) if (b & an[i].x) cp->analog[an[i].ctl] = 255;
}

#elif !defined(TAPWIN_NO_GAME)
void tapwin_pad(struct ControlsPad *cp) { (void)cp; }
#endif
