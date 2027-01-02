/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr
 *
 * Tricky Unbound: the texture pool for stream sections (with s3link.c).
 *
 * The renderer (cXBoxGraphicsMan [app+0x720]) only draws textures that were created before the state's
 * Commit (vt+0xA0, 0x0F9F20). So the pool is a set of placeholder textures in the
 * section texture classes (TCLS), created just before the course's Commit. A section that links takes
 * free placeholders of its classes and refills their pixels:
 *   - DXT1/DXT3: every mip level copied straight into the texture's memory (DXT is not swizzled);
 *   - lightmaps (8888, one level): through the game's Upload (vt+0xB4, 0x0FA570), which swizzles.
 * The terrain draw (0x0F8F10) binds stage 0 = [r+0x30][patch+0x1C0] (a course texture index to a
 * handle) and stage 1 = patch+0x1C4 as a handle. So the r+0x30 table gets spare entries for the pool's
 * textures, and a section's +0x1C0 / +0x1C4 point at its slots (or, for textures the pack already holds,
 * TXPK, at the pack's own entry). The PC renderer keys its cache on a sampled hash of the pixels, so a
 * refilled slot shows its new pixels without further work. Device renderers: not checked yet.
 *
 * XBOX_S3TEX=0 leaves textures as before (a swapped section borrows the slot's old ones).
 * XBOX_S3TEX_POOL=<class>:<count>,...  counts per class index (0..10, the TCLS order), else the defaults.
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "recomp/recomp_types.h"
#include "s3tex.h"

void sub_000F9F20(void);   /* GfxMan_CommitTextures: thiscall gm */
void sub_000FA1D0(void);   /* GfxMan_CreateFromShape(shape, name, flag): thiscall gm, ret 12 -> handle */
void sub_000FA570(void);   /* GfxMan_UploadTexture(handle, shape): thiscall gm, ret 8 */
void sub_00150D70(void);   /* arena alloc(name, size, flags): cdecl */

#define GAME_PTR 0x1E3C7Cu
#define NCLASS   11
#define MAXSLOT  512

/* The section texture classes (ssx3link TCLS, same order): type, size, levels. */
static const struct { uint8_t type; uint16_t size; uint8_t levels; uint16_t defcount; } k_cls[NCLASS] = {
    { 0x60,  32, 4, 24 }, { 0x60,  64, 4, 48 }, { 0x60, 128, 4, 64 }, { 0x60, 256, 4, 8 },
    { 0x61,  32, 4,  8 }, { 0x61,  64, 4, 16 }, { 0x61, 128, 4, 16 }, { 0x61, 256, 4, 2 },
    { 0x7D,  32, 1, 24 }, { 0x7D,  64, 1, 72 }, { 0x7D, 128, 1,  0 },
};
static struct { uint8_t cls, used; int16_t tab; uint32_t handle, mem, bytes; } s_slot[MAXSLOT];
static int s_nslot, s_armed, s_on = -1;
static uint32_t s_stage;                  /* guest scratch for a shape: header + the biggest class */
static uint32_t s_r_ext, s_tab_n0;        /* the render object whose r+0x30 table was extended, its old count */
static int16_t s_tx[1024];                /* the linked section: TXCL item -> value for patch +0x1C0 */
static int16_t s_lm[256];                 /*                     LMCL item -> handle for patch +0x1C4 */
static uint32_t s_ntx, s_nlm;

static uint32_t entry_bytes(int c)        /* shape header + every level */
{
    uint32_t s = k_cls[c].size, b = 0;
    for (int l = 0; l < k_cls[c].levels; l++, s >>= 1) {
        uint32_t bw = (s + 3u) / 4u;
        b += k_cls[c].type == 0x7D ? s * s * 4u : bw * bw * (k_cls[c].type == 0x60 ? 8u : 16u);
    }
    return b + 16u;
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

static int on(void)
{
    if (s_on < 0) { const char *e = getenv("XBOX_S3TEX"); s_on = !(e && e[0] == '0'); }
    return s_on;
}

void s3tex_arm(void) { if (on()) s_armed = 1; }

/* Placeholders, just before the course's Commit: created as pending entries, so they get handles in
 * the resident table the Commit builds. */
static void make_pool(uint32_t gm)
{
    int count[NCLASS];
    const char *e = getenv("XBOX_S3TEX_POOL");
    uint32_t total = 0, made = 0, name;
    for (int c = 0; c < NCLASS; c++) count[c] = k_cls[c].defcount;
    while (e && *e) {
        int c, n;
        if (sscanf(e, "%d:%d", &c, &n) == 2 && c >= 0 && c < NCLASS && n >= 0) count[c] = n;
        e = strchr(e, ','); if (e) e++;
    }
    s_nslot = 0; s_r_ext = 0;
    if (!s_stage && !(s_stage = arena_alloc(entry_bytes(10) + 64u))) { fprintf(stderr, "[S3TEX] no room for the stage\n"); return; }
    name = s_stage + entry_bytes(10) + 16u;
    memcpy((void *)XBOX_PTR(name), "s3tx", 5);
    for (int c = 0; c < NCLASS; c++) {
        uint32_t eb = entry_bytes(c);
        memset((void *)XBOX_PTR(s_stage), 0, eb);
        MEM32(s_stage) = k_cls[c].type;
        MEM16(s_stage + 4u) = k_cls[c].size; MEM16(s_stage + 6u) = k_cls[c].size;
        MEM32(s_stage + 0xCu) = (uint32_t)(k_cls[c].levels - 1) << 28;
        for (int k = 0; k < count[c] && s_nslot < MAXSLOT; k++) {
            uint32_t esp0 = g_esp, ebp0 = g_seh_ebp, eax0 = g_eax, ecx0 = g_ecx, h;
            PUSH32(g_esp, 0); PUSH32(g_esp, name); PUSH32(g_esp, s_stage); PUSH32(g_esp, 0);
            g_ecx = gm; sub_000FA1D0();
            h = g_eax;
            g_esp = esp0; g_seh_ebp = ebp0; g_eax = eax0; g_ecx = ecx0;
            if (h >= 1200u) break;
            s_slot[s_nslot].cls = (uint8_t)c; s_slot[s_nslot].used = 0; s_slot[s_nslot].tab = -1;
            s_slot[s_nslot].handle = h; s_slot[s_nslot].mem = MEM32(gm + 0x54Cu + 0x20u * h + 0x10u);
            s_slot[s_nslot].bytes = eb - 16u;
            s_nslot++; made++; total += eb - 16u;
        }
    }
    fprintf(stderr, "[S3TEX] pool: %u placeholder textures, %u KB, handles %u..%u\n", made, (total + 1023u) >> 10,
            s_nslot ? s_slot[0].handle : 0, s_nslot ? s_slot[s_nslot - 1].handle : 0);
}

static void hook_commit(void)
{
    uint32_t gm = g_ecx;
    if (s_armed) { s_armed = 0; make_pool(gm); g_ecx = gm; }
    sub_000F9F20();
}

/* The course texture table at r+0x30 gets the pool's textures as extra entries (once per course). */
static int extend_table(uint32_t r)
{
    uint32_t pb = MEM32(r + 0x9CC0u), np = MEM32(r + 0x2Cu), old = MEM32(r + 0x30u), nt = 0, ntex = 0, t;
    if (s_r_ext == r && MEM32(r + 0x30u) && s_tab_n0) return 1;
    for (uint32_t i = 0; i < np; i++) { int v = SMEM16(pb + i * 720u + 0x1C0u); if (v >= 0 && (uint32_t)v + 1u > nt) nt = (uint32_t)v + 1u; }
    for (int s = 0; s < s_nslot; s++) if (k_cls[s_slot[s].cls].type != 0x7D) ntex++;
    if (!old || !nt || !(t = arena_alloc((nt + ntex) * 4u))) { fprintf(stderr, "[S3TEX] texture table not extended\n"); return 0; }
    memcpy((void *)XBOX_PTR(t), (const void *)XBOX_PTR(old), nt * 4u);
    ntex = 0;
    for (int s = 0; s < s_nslot; s++)
        if (k_cls[s_slot[s].cls].type != 0x7D) { s_slot[s].tab = (int16_t)(nt + ntex); MEM32(t + 4u * (nt + ntex)) = s_slot[s].handle; ntex++; }
    MEM32(r + 0x30u) = t; s_r_ext = r; s_tab_n0 = nt;
    {   /* The terrain draw (0x0F8F10) walks its per-texture patch buckets (0x0F88B0, 256 per list) only for
         * indices below r+0x9CA4, which the course setup (0x0F86xx) counts from the course's own textures.
         * Patches on a pool entry above it would never be drawn (the backdrop shows through), so the count
         * grows with the table. The setup zeroes all 256 bucket heads, so the new ones start empty. */
        uint32_t was = MEM32(r + 0x9CA4u), want = nt + ntex;
        if (want > 256u) want = 256u;
        if (was < want) MEM32(r + 0x9CA4u) = want;
        fprintf(stderr, "[S3TEX] texture table: %u course entries + %u pool entries; drawn textures %u -> %u\n",
                nt, ntex, was, MEM32(r + 0x9CA4u));
    }
    return 1;
}

static int take(int cls)
{
    for (int s = 0; s < s_nslot; s++) if (!s_slot[s].used && s_slot[s].cls == cls) { s_slot[s].used = 1; return s; }
    return -1;
}

static void fill(int s, const uint8_t *shape, uint32_t eb)
{
    uint32_t n = eb > 16u ? eb - 16u : 0u;
    if (n > s_slot[s].bytes) n = s_slot[s].bytes;
    uint32_t app = MEM32(GAME_PTR), gm = MEM32(app + 0x720u);
    if (k_cls[s_slot[s].cls].type != 0x7D) {               /* DXT: all levels, as stored */
        memcpy((void *)XBOX_PTR(s_slot[s].mem), shape + 16, n);
        return;
    }
    memcpy((void *)XBOX_PTR(s_stage), shape, n + 16u);   /* 8888: the game swizzles it in */
    {
        uint32_t esp0 = g_esp, ebp0 = g_seh_ebp, eax0 = g_eax, ecx0 = g_ecx;
        PUSH32(g_esp, s_stage); PUSH32(g_esp, s_slot[s].handle); PUSH32(g_esp, 0);
        g_ecx = gm; sub_000FA570();
        g_esp = esp0; g_seh_ebp = ebp0; g_eax = eax0; g_ecx = ecx0;
    }
}

static int s_live;                  /* a section's slots are in use (from s3tex_section to s3tex_unlink) */
static int16_t s_fallback = -1;     /* for a texture without a slot: a slot this section did fill, else course index 0 */
static uint8_t s_txcls[1024];
static void log_fog(const char *what)
{
    uint32_t app = MEM32(GAME_PTR), gm = app ? MEM32(app + 0x720u) : 0;
    fprintf(stderr, "[S3TEX] t %.1f %s | fog density %.3g colour %08X\n", s3link_race_time(), what,
            gm ? MEMF(gm + 0x15928u) : 0.0f, gm ? MEM32(gm + 0x15918u) : 0u);
}
void s3tex_unlink(void)
{
    if (!s_live) return;
    for (int s = 0; s < s_nslot; s++) s_slot[s].used = 0;
    s_live = 0; s_fallback = -1;
    log_fog("section out: its pool slots are free again");
}
int s3tex_section(uint32_t r, const uint8_t *txcl, uint32_t ntx, const uint8_t *lmcl, uint32_t nlm,
                  const int32_t *txpk, const int32_t *lmpk)
{
    uint32_t p, kb = 0, inpack = 0, miss = 0;
    if (!on() || !s_nslot) return 0;
    if (!extend_table(r)) return 0;
    if (!s_live) for (int s = 0; s < s_nslot; s++) s_slot[s].used = 0;   /* slots go back only when the last section went */
    else fprintf(stderr, "[S3TEX] t %.1f a section links while another is live: its slots are kept\n", s3link_race_time());
    s_fallback = -1;
    s_ntx = ntx < 1024 ? ntx : 1024; s_nlm = nlm < 256 ? nlm : 256;
    for (uint32_t i = 0, p = 0; i < s_ntx; i++) {
        uint16_t cls = *(const uint16_t *)(txcl + p + 4);
        uint32_t eb = *(const uint32_t *)(txcl + p + 8);
        int s;
        s_txcls[i] = (uint8_t)(cls < 255 ? cls : 255);
        if (txpk && txpk[i] >= 0) { s_tx[i] = (int16_t)txpk[i]; inpack++; }
        else if (cls < NCLASS && (s = take(cls)) >= 0) {
            fill(s, txcl + p + 16, eb); s_tx[i] = s_slot[s].tab; kb += eb;
            if (s_fallback < 0) s_fallback = s_slot[s].tab;
            {   /* XBOX_S3TEX_DUMP=<dir>: the slot's memory after the fill, as the game will read it */
                const char *dd = getenv("XBOX_S3TEX_DUMP");
                if (dd && dd[0] && i < 24u) {
                    char fn[512]; FILE *fo;
                    snprintf(fn, sizeof fn, "%s/item%02u_cls%u_h%u_tab%d.bin", dd, i, cls, s_slot[s].handle, s_slot[s].tab);
                    if ((fo = fopen(fn, "wb"))) { fwrite((const void *)XBOX_PTR(s_slot[s].mem), 1, s_slot[s].bytes, fo); fclose(fo); }
                    fprintf(stderr, "[S3TEX] item %u uid %u cls %u -> slot %d handle %u tab %d mem %08X bytes %u src %02X%02X%02X%02X\n",
                            i, *(const uint32_t *)(txcl + p), cls, s, s_slot[s].handle, s_slot[s].tab, s_slot[s].mem, s_slot[s].bytes,
                            txcl[p + 32], txcl[p + 33], txcl[p + 34], txcl[p + 35]);
                }
            }
        }
        else { s_tx[i] = -1; miss++; fprintf(stderr, "[S3TEX] miss: section texture %u class %u has no free slot\n", i, cls); }
        p += 16u + ((eb + 15u) & ~15u);
    }
    for (uint32_t j = 0, p = 0; j < s_nlm; j++) {
        uint16_t cls = *(const uint16_t *)(lmcl + p + 4);
        uint32_t eb = *(const uint32_t *)(lmcl + p + 8);
        int s;
        (void)lmpk;                                        /* pack lightmaps: their handles aren't kept; copied too */
        if (cls < NCLASS && (s = take(cls)) >= 0) { fill(s, lmcl + p + 16, eb); s_lm[j] = (int16_t)s_slot[s].handle; kb += eb; }
        else { s_lm[j] = -1; miss++; }
        p += 16u + ((eb + 15u) & ~15u);
    }
    (void)p;
    s_live = 1;
    log_fog("section in");
    fprintf(stderr, "[S3TEX] section: %u textures (%u from the pack), %u lightmaps, %u KB into the pool, %u without a slot\n",
            s_ntx, inpack, s_nlm, (kb + 1023u) >> 10, miss);
    return 1;
}

/* One patch of the linked section: its own +0x1C0 / +0x1C4 are section-local item indices (FIXS kinds 5 / 6). */
void s3tex_patch(uint32_t rec, const uint8_t *src)
{
    int16_t t = *(const int16_t *)(src + 0x1C0), l = *(const int16_t *)(src + 0x1C4);
    if (t >= 0 && (uint32_t)t < s_ntx && s_tx[t] >= 0) MEM16(rec + 0x1C0u) = (uint16_t)s_tx[t];
    else if (t >= 0 && (uint32_t)t < s_ntx) {   /* no slot: never the raw section index, which would name another course texture */
        static int nmiss;
        int16_t fb = s_fallback >= 0 ? s_fallback : 0;
        MEM16(rec + 0x1C0u) = (uint16_t)fb;
        if (nmiss < 200) { nmiss++; fprintf(stderr, "[S3TEX] t %.1f patch %08X: texture %d (class %u) has no slot, drawn with table entry %d\n",
                                            s3link_race_time(), rec, t, s_txcls[t], fb); }
    }
    {
        static int n; const char *dd = getenv("XBOX_S3TEX_DUMP");
        if (dd && dd[0] && n < 12) { n++; fprintf(stderr, "[S3TEX] patch %08X: item %d -> tab %d, lm %d -> %d\n", rec, t, t >= 0 && (uint32_t)t < s_ntx ? s_tx[t] : -2, l, l >= 0 && (uint32_t)l < s_nlm ? s_lm[l] : -2); }
    }
    if (l >= 0 && (uint32_t)l < s_nlm && s_lm[l] >= 0) MEM16(rec + 0x1C4u) = (uint16_t)s_lm[l];
}

void (*s3tex_lookup(unsigned int xbox_va))(void)
{
    if (xbox_va == 0x000F9F20u && on()) return hook_commit;
    return 0;
}
