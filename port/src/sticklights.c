/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/*
 * sticklights.c -- see sticklights.h.
 *
 * Windows.Devices.Lights is called through its COM interfaces, declared here
 * by slot number (from Windows' own metadata): the compiler's headers don't
 * have them. combase.dll is loaded at run time, so an older Windows only
 * means no lights.
 *
 * Built with STICKLIGHTS_NO_DEVICE (the tests): the logic only.
 */
#include "sticklights.h"
#include "lightcaps.h"

/* padlight.h and lightcaps.h name the same bits */
_Static_assert(LIGHTCAP_COLOUR == PADLIGHT_CAP_COLOUR && LIGHTCAP_ROW == PADLIGHT_CAP_ROW, "light feature bits differ");

#include <math.h>
#include <string.h>

#define RAINBOW_MS 4000u     /* as long as padlight.c's colour cycle for TRICKY */
#define CRASH_MS   600u      /* as long as padlight.c's red */

static uint8_t dimmed(uint8_t c, float k)
{
    float v = (float)c * k + 0.5f;
    return (uint8_t)(v > 255.0f ? 255.0f : v);
}

/* The same strong colour, part of the way round the colour wheel (0..1). */
static void turn_hue(const uint8_t in[3], float by, uint8_t out[3])
{
    float r = in[0] / 255.0f, g = in[1] / 255.0f, b = in[2] / 255.0f, h, f;
    int i;
    if (r >= g && r >= b) h = g >= b ? g : 6.0f - b;        /* one channel is 1 and one is 0 here */
    else if (g >= b) h = r >= b ? 2.0f - r : 2.0f + b;
    else h = g >= r ? 4.0f - g : 4.0f + r;
    h += by * 6.0f;
    while (h >= 6.0f) h -= 6.0f;
    i = (int)h; f = h - (float)i;
    r = i == 0 || i == 5 ? 1.0f : i == 1 ? 1.0f - f : i == 4 ? f : 0.0f;
    g = i == 1 || i == 2 ? 1.0f : i == 0 ? f : i == 3 ? 1.0f - f : 0.0f;
    b = i == 3 || i == 4 ? 1.0f : i == 2 ? f : i == 5 ? 1.0f - f : 0.0f;
    out[0] = (uint8_t)(r * 255.0f); out[1] = (uint8_t)(g * 255.0f); out[2] = (uint8_t)(b * 255.0f);
}

/* "It's Tricky": the game starts it when the boost meter gets full (Rider_AddBoost 0x0329E0 sets
 * the Uber window, rider +0x24, to 20 s and asks for the music, 0x115870) and ends it when the
 * window closes (0x1155B0). With TRICKY spelled the window stays open. So the window is the song. */
int sticklights_song = 1;

#define SONG_PART_MS  2000u  /* the two patterns take turns */
#define SONG_SPIN_MS  700u   /* one turn of the colours round a ring */
#define SONG_RUN_MS   500u   /* the bright spot, once along all lamps */
#define SONG_TINT_MS  3000u  /* its colour, once round the wheel */

/* Movement and colour, never on and off: no lamp flashes more than 3 times a second
 * (sticklights_test.c counts them). */
static void song_colours(uint32_t t, int n, uint8_t rgb[][3])
{
    static const uint8_t red[3] = { 255, 0, 0 };
    int i, half = n > 1 ? n / 2 : 1;
    for (i = 0; i < n; i++) {
        if (t / SONG_PART_MS % 2u == 0u) {          /* the two rings turn against each other */
            float h = (float)(t % SONG_SPIN_MS) / (float)SONG_SPIN_MS;
            if (i >= half) h = 1.0f - h;
            h += 0.5f * (float)(i % half) / (float)half + (i >= half ? 0.25f : 0.0f);
            turn_hue(red, h, rgb[i]);
        } else {                                    /* a bright spot runs across them */
            float w = (float)(t % SONG_RUN_MS) / (float)SONG_RUN_MS - (float)i / (float)n;
            float k = 0.65f + 0.35f * cosf(6.2831853f * w);
            turn_hue(red, (float)(t % SONG_TINT_MS) / (float)SONG_TINT_MS + 0.12f * (float)i, rgb[i]);
            rgb[i][0] = dimmed(rgb[i][0], k); rgb[i][1] = dimmed(rgb[i][1], k); rgb[i][2] = dimmed(rgb[i][2], k);
        }
    }
}

void sticklights_step(StickLights *s, const StickLightsDev *d, int want, int front,
                      const PadLightIn *in, uint32_t now)
{
    PadLightOut o;
    uint8_t rgb[STICKLIGHTS_LAMPS][3];
    int a, i, n, lit;
    float on, rest;
    if (want <= 0 || !front) {
        if (s->open) d->close(d->ctx);
        memset(s, 0, sizeof *s);            /* back in front: looked for at once */
        return;
    }
    if (!s->open) {
        if (s->tried && now - s->tried_at < STICKLIGHTS_RETRY_MS) return;
        s->tried = 1;
        s->tried_at = now;
        if (!d->open(d->ctx)) return;
        s->open = 1;
        s->avail = 0;
    }
    a = d->available(d->ctx);
    if (a < 0) goto lost;
    if (a && !s->avail) s->light.have = 0;  /* just given to us: the colour goes out at once */
    s->avail = a;
    if (!a) return;
    n = d->lamps(d->ctx);
    if (n < 1) goto lost;
    if (n > STICKLIGHTS_LAMPS) n = STICKLIGHTS_LAMPS;
    want = light_effective(want, LIGHTCAP_COLOUR | (n > 1 ? LIGHTCAP_ZONES : 0u));
    if (sticklights_song && in->racing && !in->paused && !in->finished && !in->crashed &&
        (in->uber > 0.0f || in->letters >= 6)) {
        if (!s->song) { s->song = 1; s->song_at = now; }
        song_colours(now - s->song_at, n, rgb);
        if (!d->set(d->ctx, (const uint8_t (*)[3])rgb, n)) goto lost;
        return;
    }
    if (s->song) { s->song = 0; s->light.have = 0; }    /* over: the rider's colour at once */
    if (!padlight_step(&s->light, in, 1, want, now, &o)) return;
    /* o.lights: -1..4 is the meter in five steps; anything else, and the crash, an Uber
     * or TRICKY, all lamps alike. The colour comes as 0.25 + 0.75 x meter of the rider's:
     * the lamps the meter has reached show the full colour, the rest a quarter. */
    lit = o.lights == PADLIGHT_NUMBER ? n : ((o.lights + 1) * n + 4) / 5;
    if (o.lights == PADLIGHT_NUMBER || in->letters >= 6 || in->uber > 0.0f ||
        (s->light.crash_at && now - s->light.crash_at < CRASH_MS)) { on = rest = 1.0f; }
    else { on = 1.0f / (0.25f + 0.75f * in->meter); rest = 0.25f * on; }
    for (i = 0; i < n; i++) {
        float k = i < lit ? on : rest;
        rgb[i][0] = dimmed(o.r, k); rgb[i][1] = dimmed(o.g, k); rgb[i][2] = dimmed(o.b, k);
    }
    if (in->racing && !in->paused && !in->finished && !in->crashed && in->letters >= 6 &&
        s->light.tricky_at && now - s->light.tricky_at < RAINBOW_MS) {
        const uint8_t c[3] = { o.r, o.g, o.b };
        for (i = 0; i < n; i++) turn_hue(c, (float)i / (float)n, rgb[i]);     /* TRICKY: the whole rainbow at once */
    }
    if (!d->set(d->ctx, (const uint8_t (*)[3])rgb, n)) goto lost;
    return;
lost:
    d->close(d->ctx);
    s->open = s->avail = 0;
    s->tried_at = now;
}

#if !defined(_WIN32) || defined(STICKLIGHTS_NO_DEVICE)

void sticklights_start(void) { }
void sticklights_stop(void) { }

#else

#define COBJMACROS
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

#define LOG(...) do { fprintf(stderr, "[LIGHTS] " __VA_ARGS__); fputc('\n', stderr); fflush(stderr); } while (0)

typedef void *HStr;
typedef struct { uint8_t a, r, g, b; } UiColor;             /* Windows.UI.Color */
typedef struct Obj { void **v; } Obj;

static const GUID k_async   = { 0x00000036, 0x0000, 0x0000, { 0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46 } };  /* IAsyncInfo */
static const GUID k_devinfo = { 0xC17F100E, 0x3A46, 0x4A78, { 0x80,0x13,0x76,0x9D,0xC9,0xB9,0x73,0x90 } };  /* IDeviceInformationStatics */
static const GUID k_lamps   = { 0x7BB8C98D, 0x5FC1, 0x452D, { 0xBB,0x1F,0x4A,0xD4,0x10,0xD3,0x98,0xFF } };  /* ILampArrayStatics */
static const GUID k_array2  = { 0x050C181F, 0x60A8, 0x4711, { 0xA1,0xAF,0x1B,0x1B,0x4C,0x65,0x8E,0xA2 } };  /* ILampArray2 */

enum { KIND_GAME_CONTROLLER = 3 };

#define CALL(o, slot, ...) ((HRESULT (STDMETHODCALLTYPE *) __VA_ARGS__)(o)->v[slot])
static void drop(Obj **o)
{
    if (*o) ((ULONG (STDMETHODCALLTYPE *)(Obj *))(*o)->v[2])(*o);
    *o = NULL;
}

static HRESULT (WINAPI *p_init)(int);
static HRESULT (WINAPI *p_factory)(HStr, const GUID *, void **);
static HRESULT (WINAPI *p_str)(const wchar_t *, UINT32, HStr *);
static HRESULT (WINAPI *p_strfree)(HStr);

static struct { Obj *array, *array2; int count, order[STICKLIGHTS_LAMPS]; } L;

static Obj *factory(const wchar_t *cls, const GUID *iid)
{
    HStr h = NULL;
    Obj *f = NULL;
    if (FAILED(p_str(cls, (UINT32)wcslen(cls), &h))) return NULL;
    if (FAILED(p_factory(h, iid, (void **)&f))) f = NULL;
    p_strfree(h);
    return f;
}

/* Waits for a WinRT operation (at most 3 s) and takes its result. */
static Obj *result_of(Obj *op)
{
    Obj *info = NULL, *res = NULL;
    int st = 0, i;
    if (!op) return NULL;
    if (SUCCEEDED(CALL(op, 0, (Obj *, const GUID *, void **))(op, &k_async, (void **)&info)) && info) {
        for (i = 0; i < 150; i++) {                         /* 0 started, 1 completed */
            if (FAILED(CALL(info, 7, (Obj *, int *))(info, &st)) || st != 0) break;
            Sleep(20);
        }
        if (st == 0) CALL(info, 9, (Obj *))(info);          /* Cancel */
        if (st == 1 && FAILED(CALL(op, 8, (Obj *, Obj **))(op, &res))) res = NULL;
        drop(&info);
    }
    drop(&op);
    return res;
}

static void dev_close(void *ctx)
{
    (void)ctx;
    if (L.array) LOG("the lights are handed back");
    drop(&L.array2);
    drop(&L.array);
}

typedef struct { float x, y, z; } Vec3;

/* The lamps from left to right, by where the device says they are. */
static void sort_lamps(void)
{
    float x[STICKLIGHTS_LAMPS];
    int i, j;
    for (i = 0; i < L.count; i++) {
        Obj *info = NULL;
        Vec3 p = { 0, 0, 0 };
        if (SUCCEEDED(CALL(L.array, 20, (Obj *, int, Obj **))(L.array, i, &info)) && info)
            CALL(info, 8, (Obj *, Vec3 *))(info, &p);
        drop(&info);
        for (j = i; j > 0 && x[j - 1] > p.x; j--) { x[j] = x[j - 1]; L.order[j] = L.order[j - 1]; }
        x[j] = p.x;
        L.order[j] = i;
    }
}

static int dev_open(void *ctx)
{
    Obj *st = factory(L"Windows.Devices.Lights.LampArray", &k_lamps);
    Obj *di = factory(L"Windows.Devices.Enumeration.DeviceInformation", &k_devinfo);
    Obj *op = NULL, *list = NULL;
    HStr sel = NULL;
    UINT32 n = 0, i;
    (void)ctx;
    if (st && di && SUCCEEDED(CALL(st, 6, (Obj *, HStr *))(st, &sel)) &&
        SUCCEEDED(CALL(di, 10, (Obj *, HStr, Obj **))(di, sel, &op)))
        list = result_of(op);
    if (list) CALL(list, 7, (Obj *, UINT32 *))(list, &n);
    for (i = 0; i < n && !L.array; i++) {
        Obj *d = NULL, *a = NULL;
        HStr id = NULL;
        int kind = 0, count = 0;
        op = NULL;
        if (FAILED(CALL(list, 6, (Obj *, UINT32, Obj **))(list, i, &d)) || !d) continue;
        if (SUCCEEDED(CALL(d, 6, (Obj *, HStr *))(d, &id)) &&
            SUCCEEDED(CALL(st, 7, (Obj *, HStr, Obj **))(st, id, &op)))
            a = result_of(op);
        p_strfree(id);
        drop(&d);
        if (!a) continue;
        CALL(a, 10, (Obj *, int *))(a, &kind);
        CALL(a, 11, (Obj *, int *))(a, &count);
        if (kind == KIND_GAME_CONTROLLER && count > 0 &&
            SUCCEEDED(CALL(a, 0, (Obj *, const GUID *, void **))(a, &k_array2, (void **)&L.array2)) && L.array2) {
            LOG("a controller with %d lights", count);
            L.array = a;
            L.count = count > STICKLIGHTS_LAMPS ? STICKLIGHTS_LAMPS : count;
            sort_lamps();
        } else drop(&a);
    }
    p_strfree(sel);
    drop(&list);
    drop(&di);
    drop(&st);
    return L.array != NULL;
}

static int dev_available(void *ctx)
{
    unsigned char c = 0, a = 0;                             /* WinRT's boolean is one byte */
    static int last = -1;
    (void)ctx;
    if (FAILED(CALL(L.array, 18, (Obj *, unsigned char *))(L.array, &c)) || !c) return -1;
    if (FAILED(CALL(L.array2, 6, (Obj *, unsigned char *))(L.array2, &a))) return -1;
    if (!!a != last) { last = !!a; LOG("%s", a ? "Windows gives us the lights" : "the lights are another program's for now"); }
    return !!a;
}

#ifndef STICKLIGHTS_PROBE
static int dev_lamps(void *ctx) { (void)ctx; return L.count; }

static int dev_set(void *ctx, const uint8_t (*rgb)[3], int n)
{
    UiColor c[STICKLIGHTS_LAMPS];
    int i;
    (void)ctx;
    for (i = 0; i < n; i++) { c[i].a = 255; c[i].r = rgb[i][0]; c[i].g = rgb[i][1]; c[i].b = rgb[i][2]; }
    return SUCCEEDED(CALL(L.array, 26, (Obj *, UINT32, const UiColor *, UINT32, const int *))(L.array, (UINT32)n, c, (UINT32)n, L.order));
}

#endif

static int load_winrt(void)
{
    HMODULE m = LoadLibraryExW(L"combase.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m) return 0;
    p_init = (void *)GetProcAddress(m, "RoInitialize");
    p_factory = (void *)GetProcAddress(m, "RoGetActivationFactory");
    p_str = (void *)GetProcAddress(m, "WindowsCreateString");
    p_strfree = (void *)GetProcAddress(m, "WindowsDeleteString");
    return p_init && p_factory && p_str && p_strfree && SUCCEEDED(p_init(1));   /* 1: multithreaded */
}

#ifdef STICKLIGHTS_PROBE
/* Reads only: which lights would be opened. Sets no colour. */
int main(void)
{
    int ok = load_winrt(), found = ok && dev_open(NULL);
    printf("winrt %d, controller lights %d, available %d\n", ok, found, found ? dev_available(NULL) : 0);
    dev_close(NULL);
    return ok ? 0 : 1;
}
void sticklights_start(void) { }
void sticklights_stop(void) { }
#else

/* Test only: OT_STICK_LIGHTS=log -- four lamps that only write their colours to the log. */
static int log_yes(void *ctx) { (void)ctx; return 1; }
static int log_lamps(void *ctx) { (void)ctx; return 4; }
static void log_close(void *ctx) { (void)ctx; }
static int log_set(void *ctx, const uint8_t (*c)[3], int n)
{
    (void)ctx; (void)n;
    LOG("%lu: %02x%02x%02x %02x%02x%02x %02x%02x%02x %02x%02x%02x", (unsigned long)GetTickCount(), c[0][0], c[0][1], c[0][2],
        c[1][0], c[1][1], c[1][2], c[2][0], c[2][1], c[2][2], c[3][0], c[3][1], c[3][2]);
    return 1;
}

static volatile LONG s_stop;

static DWORD WINAPI lights_thread(LPVOID arg)
{
    static const StickLightsDev real = { dev_open, dev_available, dev_lamps, dev_set, dev_close, NULL }, stand_in = { log_yes, log_yes, log_lamps, log_set, log_close, NULL };
    const StickLightsDev *dev = arg ? &stand_in : &real;
    StickLights s;
    int song = 0;
    memset(&s, 0, sizeof s);
    if (!arg && !load_winrt()) { LOG("no Dynamic Lighting on this Windows"); return 0; }
    while (!s_stop) {
        PadLightIn in;
        DWORD pid = 0, now = GetTickCount();
        int front;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        front = arg || pid == GetCurrentProcessId();
        padlight_read(0, now, &in);
        sticklights_step(&s, dev, padlight_mode(), front, &in, now);
        if (s.song != song) { song = s.song; LOG("%s", song ? "It's Tricky: the lights go wild" : "back to the rider's colour"); }
        Sleep(s.open ? 50 : 250);
    }
    if (s.open) dev->close(dev->ctx);
    return 0;
}

static HANDLE s_thread;

void sticklights_start(void)
{
    const char *e = getenv("OT_STICK_LIGHTS");
    if (padlight_mode() <= 0 || (e && *e == '0')) return;
    e = getenv("OT_SONG_LIGHTS");
    sticklights_song = !(e && *e == '0');
    e = getenv("OT_STICK_LIGHTS");
    s_thread = CreateThread(NULL, 0, lights_thread, e && !strcmp(e, "log") ? (LPVOID)1 : NULL, 0, NULL);
    if (s_thread) SetThreadPriority(s_thread, THREAD_PRIORITY_BELOW_NORMAL);
}

void sticklights_stop(void)
{
    if (!s_thread) return;
    InterlockedExchange(&s_stop, 1);
    WaitForSingleObject(s_thread, 1000);
    CloseHandle(s_thread);
    s_thread = NULL;
}
#endif
#endif
