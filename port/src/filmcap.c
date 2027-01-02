/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr
 *
 * filmcap.c -- a smooth film of a test run (Windows, tests only, off by default).
 *
 * XBOX_FILM=<file.mkv> with XBOX_FILM_FFMPEG=<ffmpeg.exe> and OT_XR=0 sends
 * every shown image to ffmpeg, at XBOX_FILM_FPS (60) pictures a second. A late
 * picture is counted twice, so the film keeps the clock's time. With
 * XBOX_AUDIO_WAV also set, <file.mkv>.txt lists twice a second "picture, bytes
 * of sound so far", to lay the two on each other exactly. The image goes
 * through a ring of copies, so the game does not wait for it; the packing is
 * done on a thread of its own. Unset: no hook is set, nothing runs.
 */
#if defined(_WIN32)
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void d3d8_SetPresentImageOverlay(int (*fn)(ID3D11Texture2D *img, ID3D11Texture2D **out, ID3D11ShaderResourceView **out_srv));

#define RING 4u
#define QUEUE 32u
static ID3D11Texture2D *s_ring[RING];
static unsigned s_times[RING], s_shown;             /* how many pictures of the film this copy is; 0 = none */
static uint8_t *s_q[QUEUE];
static unsigned s_qtimes[QUEUE], s_w, s_h, s_lost;
static volatile LONG s_put, s_got, s_off;
static HANDLE s_more, s_wav = INVALID_HANDLE_VALUE;
static LONGLONG s_t0, s_freq;
static unsigned s_film, s_fps = 60;
static FILE *s_list;

static DWORD WINAPI packer(LPVOID arg)
{
    const char *ff = getenv("XBOX_FILM_FFMPEG"), *out = getenv("XBOX_FILM");
    char cmd[2400];
    FILE *p;
    (void)arg;
    snprintf(cmd, sizeof cmd, "\"\"%s\" -y -hide_banner -loglevel error -f rawvideo -pix_fmt rgba -s %ux%u -r %u -i - -c:v libx264 -preset ultrafast -crf 12 "
             "-threads 2 -pix_fmt yuv420p -cluster_time_limit 1000 -flush_packets 1 \"%s\"\"", ff, s_w, s_h, s_fps, out);
    p = _popen(cmd, "wb");
    if (!p) { s_off = 1; fprintf(stderr, "Film: ffmpeg did not start\n"); return 0; }
    for (;;) {
        unsigned k, n;
        WaitForSingleObject(s_more, 1000);
        while (s_got != s_put) {
            k = (unsigned)s_got % QUEUE;
            for (n = s_qtimes[k]; n; n--)
                if (fwrite(s_q[k], 4u * s_w, s_h, p) != s_h) { s_off = 1; fprintf(stderr, "Film: ffmpeg stopped\n"); return 0; }
            InterlockedIncrement(&s_got);
        }
    }
}

static int start(ID3D11Texture2D *img, ID3D11Device *dev)
{
    D3D11_TEXTURE2D_DESC td;
    const char *w = getenv("XBOX_AUDIO_WAV"), *f = getenv("XBOX_FILM_FPS");
    char name[1200];
    LARGE_INTEGER t;
    unsigned k;
    ID3D11Texture2D_GetDesc(img, &td);
    if (td.Format != DXGI_FORMAT_R8G8B8A8_UNORM && td.Format != DXGI_FORMAT_R8G8B8A8_TYPELESS) {
        fprintf(stderr, "Film: image format %d not known\n", (int)td.Format);
        return 0;
    }
    s_w = td.Width; s_h = td.Height;
    td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; td.MiscFlags = 0;
    for (k = 0; k < RING; k++) if (FAILED(ID3D11Device_CreateTexture2D(dev, &td, NULL, &s_ring[k]))) return 0;
    for (k = 0; k < QUEUE; k++) if (!(s_q[k] = (uint8_t *)malloc((size_t)4u * s_w * s_h))) return 0;
    if (f && atoi(f) >= 10 && atoi(f) <= 120) s_fps = (unsigned)atoi(f);
    snprintf(name, sizeof name, "%s.txt", getenv("XBOX_FILM"));
    s_list = fopen(name, "w");
    if (w && *w) s_wav = CreateFileA(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    QueryPerformanceFrequency(&t); s_freq = t.QuadPart;
    QueryPerformanceCounter(&t); s_t0 = t.QuadPart;
    s_more = CreateEventA(NULL, FALSE, FALSE, NULL);
    CloseHandle(CreateThread(NULL, 0, packer, NULL, 0, NULL));
    fprintf(stderr, "Film: %ux%u at %u\n", s_w, s_h, s_fps);
    return 1;
}

static void take(ID3D11Texture2D *img)
{
    ID3D11Device *dev = NULL;
    ID3D11DeviceContext *c = NULL;
    D3D11_TEXTURE2D_DESC td;
    D3D11_MAPPED_SUBRESOURCE m;
    LARGE_INTEGER t, size;
    double behind;
    unsigned k, n, y;
    ID3D11Texture2D_GetDevice(img, &dev);
    if (!dev) return;
    if (!s_list && !start(img, dev)) { s_off = 1; ID3D11Device_Release(dev); return; }
    if (!s_list) { s_off = 1; ID3D11Device_Release(dev); return; }
    if (s_wav == INVALID_HANDLE_VALUE && getenv("XBOX_AUDIO_WAV"))   /* the sound may start after the picture */
        s_wav = CreateFileA(getenv("XBOX_AUDIO_WAV"), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    ID3D11Texture2D_GetDesc(img, &td);
    QueryPerformanceCounter(&t);
    /* one picture for each one shown, as long as the two clocks agree to within a picture or so */
    behind = (double)(t.QuadPart - s_t0) * s_fps / (double)s_freq - (double)s_film;
    n = behind < -0.75 ? 0u : behind > 1.75 ? (unsigned)(behind + 0.5) : 1u;
    if (n && td.Width == s_w && td.Height == s_h) {
        ID3D11Device_GetImmediateContext(dev, &c);
        k = s_shown % RING;
        if (s_times[k] && SUCCEEDED(ID3D11DeviceContext_Map(c, (ID3D11Resource *)s_ring[k], 0, D3D11_MAP_READ, 0, &m))) {
            if ((unsigned)(s_put - s_got) < QUEUE) {
                unsigned q = (unsigned)s_put % QUEUE;
                for (y = 0; y < s_h; y++) memcpy(s_q[q] + 4u * s_w * y, (const uint8_t *)m.pData + (size_t)y * m.RowPitch, 4u * s_w);
                s_qtimes[q] = s_times[k] + s_lost; s_lost = 0;
                InterlockedIncrement(&s_put);
                SetEvent(s_more);
            } else s_lost += s_times[k];            /* the packer is behind: the next picture stands for this one too */
            ID3D11DeviceContext_Unmap(c, (ID3D11Resource *)s_ring[k], 0);
        }
        ID3D11DeviceContext_CopyResource(c, (ID3D11Resource *)s_ring[k], (ID3D11Resource *)img);
        s_times[k] = n; s_shown++;
        if (s_film / (s_fps / 2u) != (s_film + n) / (s_fps / 2u)) {
            size.QuadPart = 0;
            if (s_wav != INVALID_HANDLE_VALUE) GetFileSizeEx(s_wav, &size);
            fprintf(s_list, "%u %lld %u\n", s_film, (long long)size.QuadPart, s_shown);
            fflush(s_list);
        }
        s_film += n;
        ID3D11DeviceContext_Release(c);
    }
    ID3D11Device_Release(dev);
}

void filmcap_mark(void) { if (s_list) { fprintf(s_list, "mark %u\n", s_film); fflush(s_list); } }

static int on_present(ID3D11Texture2D *img, ID3D11Texture2D **out, ID3D11ShaderResourceView **out_srv)
{
    (void)out; (void)out_srv;
    if (img && !s_off) take(img);
    return 0;                                       /* the image shown stays the game's */
}

__attribute__((constructor)) static void film_register(void)
{
    const char *f = getenv("XBOX_FILM"), *ff = getenv("XBOX_FILM_FFMPEG"), *xr = getenv("OT_XR");
    if (f && *f && ff && *ff && xr && xr[0] == '0') d3d8_SetPresentImageOverlay(on_present);     /* the PC headset uses the same place */
}
#else
void filmcap_mark(void);
void filmcap_mark(void) { }
#endif
