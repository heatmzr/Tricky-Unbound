/* SPDX-License-Identifier: MIT
 *
 * d3d8_blacklog.h -- which shown images are black (fork, diagnostic; D3D11).
 *
 * XBOX_BLACK_LOG=1 (off by default). Nine rows of pixels of each image are
 * copied to a small staging texture and read some images later, without
 * waiting for the GPU:
 *   shown  the image the present sends to the window
 *   scene  the 3D at FRAME_END, before the post chain (split post only)
 * "[BLACK] begins" / "[BLACK] ends" name each run of black images, "[BLACK]
 * so far" their totals. A saved screenshot that is all black is read a second
 * time from the same image: another result means the first read was wrong,
 * not the image (blacklog_shot_black).
 *
 * Included by d3d8_device.c only.
 */
#ifndef D3D8_BLACKLOG_H
#define D3D8_BLACKLOG_H

#include <stdio.h>
#include <stdlib.h>

#define BLACKLOG_ROWS 9
#define BLACKLOG_RING 8

typedef struct {
    ID3D11Texture2D *stage[BLACKLOG_RING];
    unsigned img[BLACKLOG_RING];    /* image number, 0 = free */
    double   t[BLACKLOG_RING];
    int      early[BLACKLOG_RING];
    UINT w;
    DXGI_FORMAT fmt;
    unsigned head, tail;            /* next to write, next to read */
    int black;                      /* in a black run */
    unsigned run_img, run_n;
    double run_t;
    unsigned long long read, blacks, runs, full;
} blacklog_src;

static blacklog_src s_blacklog[2];  /* 0 shown, 1 scene */
static const char *const k_blacklog_name[2] = { "shown", "scene" };

static int blacklog_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("XBOX_BLACK_LOG");
        on = e && e[0] == '1';
        if (on) fprintf(stderr, "[BLACK] XBOX_BLACK_LOG=1: every shown image is checked\n");
    }
    return on;
}

static double blacklog_ms(void)
{
    LARGE_INTEGER q, f;
    QueryPerformanceCounter(&q);
    QueryPerformanceFrequency(&f);
    return (double)q.QuadPart * 1000.0 / (double)f.QuadPart;
}

static void blacklog_result(blacklog_src *b, int which, unsigned i, int mx)
{
    int black = mx < 8;
    b->read++;
    b->blacks += black;
    if (black && !b->black) {
        b->runs++;
        b->run_img = b->img[i]; b->run_t = b->t[i]; b->run_n = 0;
        fprintf(stderr, "[BLACK] begins: %s image %u t=%.1f, brightest %d%s\n", k_blacklog_name[which],
                b->img[i], b->t[i], mx, b->early[i] ? " (shown before its flip)" : "");
    } else if (!black && b->black) {
        fprintf(stderr, "[BLACK] ends: %s image %u t=%.1f, %u black images, %.0f ms\n", k_blacklog_name[which],
                b->img[i], b->t[i], b->run_n, b->t[i] - b->run_t);
    }
    b->black = black;
    if (black) b->run_n++;
    if (b->read % 300 == 0)
        fprintf(stderr, "[BLACK] so far: %s %llu images read, %llu black in %llu runs, %llu not read\n",
                k_blacklog_name[which], b->read, b->blacks, b->runs, b->full);
}

static void blacklog_drain(ID3D11DeviceContext *ctx, blacklog_src *b, int which)
{
    while (b->tail != b->head) {
        unsigned i = b->tail % BLACKLOG_RING, x, y;
        D3D11_MAPPED_SUBRESOURCE m;
        int mx = 0;
        if (FAILED(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)b->stage[i], 0, D3D11_MAP_READ,
                                           D3D11_MAP_FLAG_DO_NOT_WAIT, &m)))
            return;                 /* the GPU is not there yet */
        for (y = 0; y < BLACKLOG_ROWS; y++) {
            const BYTE *p = (const BYTE *)m.pData + (size_t)y * m.RowPitch;
            for (x = 0; x < b->w; x++, p += 4) {
                if (p[0] > mx) mx = p[0];
                if (p[1] > mx) mx = p[1];
                if (p[2] > mx) mx = p[2];
            }
        }
        ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)b->stage[i], 0);
        blacklog_result(b, which, i, mx);
        b->tail++;
    }
}

/* tex: one sample per pixel, 32 bits. */
static void blacklog_take(ID3D11Device *dev, ID3D11DeviceContext *ctx, int which,
                          ID3D11Texture2D *tex, unsigned img, int early)
{
    blacklog_src *b = &s_blacklog[which];
    D3D11_TEXTURE2D_DESC td;
    D3D11_BOX box;
    unsigned i, y;
    if (!dev || !ctx || !tex) return;
    blacklog_drain(ctx, b, which);
    ID3D11Texture2D_GetDesc(tex, &td);
    if (td.SampleDesc.Count != 1 || td.Height < BLACKLOG_ROWS) return;
    if (td.Width != b->w || td.Format != b->fmt) {
        for (i = 0; i < BLACKLOG_RING; i++)
            if (b->stage[i]) { ID3D11Texture2D_Release(b->stage[i]); b->stage[i] = NULL; }
        b->head = b->tail = 0;
        b->w = td.Width;
        b->fmt = td.Format;
    }
    if (b->head - b->tail >= BLACKLOG_RING) { b->full++; return; }
    i = b->head % BLACKLOG_RING;
    if (!b->stage[i]) {
        D3D11_TEXTURE2D_DESC sd = td;
        sd.Height = BLACKLOG_ROWS; sd.MipLevels = 1; sd.ArraySize = 1;
        sd.Usage = D3D11_USAGE_STAGING; sd.BindFlags = 0;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ; sd.MiscFlags = 0;
        if (FAILED(ID3D11Device_CreateTexture2D(dev, &sd, NULL, &b->stage[i]))) { b->stage[i] = NULL; return; }
    }
    box.left = 0; box.right = td.Width; box.front = 0; box.back = 1;
    for (y = 0; y < BLACKLOG_ROWS; y++) {
        box.top = td.Height * (y + 1) / (BLACKLOG_ROWS + 1);
        box.bottom = box.top + 1;
        ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)b->stage[i], 0, 0, y, 0,
                                                  (ID3D11Resource *)tex, 0, &box);
    }
    b->img[i] = img;
    b->t[i] = blacklog_ms();
    b->early[i] = early;
    b->head++;
}

/* A screenshot came out all black: the same image read once more. */
static void blacklog_shot_black(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *img,
                                unsigned no, int alpha_max)
{
    D3D11_TEXTURE2D_DESC td;
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Texture2D *st = NULL;
    HRESULT hr;
    UINT x, y;
    int mx = 0, al = 0;
    ID3D11Texture2D_GetDesc(img, &td);
    td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; td.MiscFlags = 0;
    hr = ID3D11Device_CreateTexture2D(dev, &td, NULL, &st);
    if (SUCCEEDED(hr)) {
        ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)st, (ID3D11Resource *)img);
        hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &m);
        if (SUCCEEDED(hr)) {
            for (y = 0; y < td.Height; y++) {
                const BYTE *p = (const BYTE *)m.pData + (size_t)y * m.RowPitch;
                for (x = 0; x < td.Width; x++, p += 4) {
                    if (p[0] > mx) mx = p[0];
                    if (p[1] > mx) mx = p[1];
                    if (p[2] > mx) mx = p[2];
                    if (p[3] > al) al = p[3];
                }
            }
            ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)st, 0);
        }
        ID3D11Texture2D_Release(st);
    }
    fprintf(stderr, "[BLACK] screenshot of image %u all black (alpha up to %d); read again: brightest %d, "
            "alpha up to %d, 0x%08lX; device 0x%08lX\n", no, alpha_max, mx, al, (unsigned long)hr,
            (unsigned long)ID3D11Device_GetDeviceRemovedReason(dev));
}

#endif
