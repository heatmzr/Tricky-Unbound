/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr
 *
 * Tricky Unbound: linking stream sections into the running world.
 * Step 1 only: when a course has been resolved, set aside one arena block for sections linked later
 * and log the numbers the link has to live with:
 *   - the course: patches, instances, models (cap 4,000), materials, material blocks, textures;
 *   - the .ltg grid: cells (gx x gy), cells with a TGroup, empty cells (a section can only be linked
 *     inside this grid; it never grows);
 *   - the renderer's texture table (cXBoxGraphicsMan [app+0x720]): pending and resident counts,
 *     room 1,200 per state;
 *   - the arena: the largest block it can give (found by allocate-and-free halving), and the block kept.
 * Step 2 (XBOX_S3LINK_FILE): link one SSX 3 section's ground into the running race
 *. The pack's .xbd already carries the section's patch records after its own, listed in no
 * cell, so the game filled their terrain buffer at load. Once the race has
 * run XBOX_S3LINK_AT seconds, between two images, the link builds a TGroup in the kept block for each
 * grid cell the section touches that the pack left empty, and points the grid at it: from then on that
 * ground is drawn and solid. With XBOX_S3LINK_SHARED=1 the cells the pack already fills get the section's
 * patches too: each node's patch slice becomes its old patches plus the new ones, in a new list in the kept
 * block, and the cell keeps its TGroup (changed in place, so nothing that holds the cell goes stale).
 *
 * XBOX_S3LINK=1 on (off: not even looked up; the game runs exactly as the original).
 * XBOX_S3LINK_KB=<n> size of the kept block (default 4096 KB; 0 = measure only, keep nothing).
 * XBOX_S3LINK_FILE=<section.s3lk> the section to link (ssx3link.py, version 2). Unset: no link.
 * XBOX_S3LINK_MODELS=0 links ground only (default: instances too, when the pack carries them last).
 * XBOX_S3LINK_AT=<s> seconds after the race starts (state 4) to link (default 20).
 * XBOX_S3LINK_CYCLE=<t1,t2,...> instead: link at t1, unlink at t2, link again at t3, ... (unlink puts every
 *   touched cell back as the pack had it and gives the kept block back).
 * XBOX_S3LINK_SWAP=<other.s3lk> with a cycle: from the third step on, the slots the first section used
 *   (its patch records and their vertex data) are rewritten with the other section's ground and that is
 *   linked instead: a fixed pool of patch slots reused in the same race. XBOX_S3LINK_WARP2=x,y,z: where
 *   rider 0 goes after the swap (test only).
 * XBOX_S3LINK_WARP=<x,y,z> TEST ONLY: at the same moment, put rider 0 there (cm, game frame) with the
 *   game's own placement (0x0344A0, snapped to the ground), then log its height and surface for 10 s.
 *   Without the file it shows what happens with no ground there.
 */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <wchar.h>
void d3d8_RequestScreenshot(const wchar_t *path);
#include "recomp/recomp_types.h"
#include "s3link.h"
#include "s3tex.h"
#ifdef _WIN32
#include <wchar.h>
void d3d8_RequestScreenshot(const wchar_t *path);
#endif
#include "s3fill.h"

void sub_0013A910(void);   /* cCourseResolve_Common::ResolveTGroupHeader(tgHdr, data): thiscall, ret 8; the last
                            * step of ResolveData_ 0x13A7F0 (the data header is resolved before it). Hooked here
                            * because World_LoadCourse's virtual call at 0x14304E does not reach 0x13A7F0 through
                            * the lookup (first test, 2026-12-31); the resolver calls this one through its vtable. */
void sub_00150D70(void);   /* arena alloc(name, size, flags): cdecl, 0 when full */
void sub_00150950(void);   /* arena free(p): cdecl */

#define NAME_TAG   0x001A2A40u   /* an allocation name the game already uses ("VertexBuffer") */
#define GAME_PTR   0x1E3C7Cu     /* the application; +0x720 = cXBoxGraphicsMan */
#define GM_PENDING 0x548u
#define GM_RESIDENT 0x9B4Cu

static int s_on = -1;
static uint32_t s_block, s_block_size;    /* guest address and size of the kept block */
static uint32_t s_tgroups, s_data;        /* the resolved course (for the later link steps) */

static void init(void)
{
    const char *e = getenv("XBOX_S3LINK");
    s_on = e && e[0] == '1';
    if (s_on) fprintf(stderr, "[S3LINK] on: course tables are measured and a block is kept at load\n");
}

static uint32_t arena_alloc(uint32_t size)
{
    uint32_t esp0 = g_esp, ebp0 = g_seh_ebp, eax0 = g_eax, ecx0 = g_ecx, p;
    PUSH32(g_esp, 0x40u); PUSH32(g_esp, size); PUSH32(g_esp, NAME_TAG); PUSH32(g_esp, 0);
    sub_00150D70();
    p = g_eax;
    g_esp = esp0; g_seh_ebp = ebp0; g_eax = eax0; g_ecx = ecx0;
    return p;
}

static void arena_free(uint32_t p)
{
    uint32_t esp0 = g_esp, ebp0 = g_seh_ebp, eax0 = g_eax, ecx0 = g_ecx;
    PUSH32(g_esp, p); PUSH32(g_esp, 0);
    sub_00150950();
    g_esp = esp0; g_seh_ebp = ebp0; g_eax = eax0; g_ecx = ecx0;
}

static uint32_t largest_block(void)
{
    uint32_t lo = 0, hi = 128u << 20;         /* bytes; the arena is 53 MB (up to 116 with OT_BIG_ARENA) */
    while (hi - lo > (64u << 10)) {           /* to 64 KB */
        uint32_t mid = lo + (hi - lo) / 2, p = arena_alloc(mid);
        if (p) { arena_free(p); lo = mid; } else hi = mid;
    }
    return lo;
}

static void report(uint32_t tg, uint32_t d, uint32_t result, int fe)
{
    uint32_t app = MEM32(GAME_PTR), gm = app ? MEM32(app + 0x720) : 0, big, want_kb = 4096;
    const char *k = getenv("XBOX_S3LINK_KB");
    if (k && k[0]) want_kb = (uint32_t)strtoul(k, NULL, 10);
    fprintf(stderr, "[S3LINK] %s resolved (result %u): patches %d, instances %d, models %d of 4000, materials %d, "
            "material blocks %d, splines %d, textures %d\n", fe ? "front end" : "course", result,
            (int)MEM32(d + 0x08), (int)MEM32(d + 0x14), (int)MEM32(d + 0x34), (int)MEM32(d + 0x1C),
            (int)MEM32(d + 0x20), (int)MEM32(d + 0x28), (int)MEM32(d + 0x3C));
    if (tg) {
        int gx = (int)MEM32(tg + 0x2C), gy = (int)MEM32(tg + 0x30), n = (int)MEM32(tg + 0x34), used = 0;
        uint32_t tab = MEM32(tg + 0x4C);          /* resolved: a pointer per cell, 0 for an empty cell */
        for (int i = 0; i < n && tab; i++) if (MEM32(tab + 4u * (uint32_t)i)) used++;
        fprintf(stderr, "[S3LINK] grid: %d x %d = %d cells of %.0f m, %d with a TGroup, %d empty; origin %.0f %.0f m\n",
                gx, gy, n, MEMF(tg + 0x28) / 100.0f, used, n - used, MEMF(tg + 4) / 100.0f, MEMF(tg + 8) / 100.0f);
    }
    if (gm) fprintf(stderr, "[S3LINK] texture table: %d pending, %d resident (room 1200 per state)\n",
                    (int)MEM32(gm + GM_PENDING), (int)MEM32(gm + GM_RESIDENT));
    big = largest_block();
    fprintf(stderr, "[S3LINK] arena: largest free block %u KB\n", big >> 10);
    /* One block per run, at the first race course. Step 1 does not go back to the front end; when a
     * later step does, the block must be given back before the course is torn down. */
    if (want_kb && !fe && !s_block) {
        uint32_t want = want_kb << 10;
        if (want > big) want = big & ~0xFFFu;
        s_block = want ? arena_alloc(want) : 0;
        s_block_size = s_block ? want : 0;
        fprintf(stderr, "[S3LINK] kept block: %u KB at 0x%08X%s\n", s_block_size >> 10, s_block,
                s_block ? "" : " (none: arena full)");
        if (s_block) memset((void *)XBOX_PTR(s_block), 0, s_block_size);
    }
}

void hook_s3link_0013A910(void);
void hook_s3link_0013A910(void)
{
    uint32_t tg = MEM32_STK(g_esp + 4), d = MEM32_STK(g_esp + 8);   /* [esp] = return slot pushed by the caller */
    static int n_resolved;
    if (s_on < 0) init();
    if (!s_on) { sub_0013A910(); return; }   /* switched off: the original, also if a direct call is ever routed here */
    int fe = n_resolved++ == 0;   /* the first course resolved at boot is the front end ("ssxfe"; test 2026-12-31:
                                   * 546 patches, 44 cells); its memory goes with it, so no block is kept there */
    sub_0013A910();
    if (!fe) s3tex_arm();          /* the texture pool is made at this course's Commit */
    s_tgroups = tg; s_data = d;
    {
        uint32_t eax0 = g_eax;
        report(tg, d, 0, fe);
        g_eax = eax0;
    }
    {   /* XBOX_S3LINK_TEXLOG=1: the renderer's pending textures at this point (gfx +0x548 count, +0x54C entries of
         * 0x20: w, h, k, fmt, memory, ?, name, levels), to see where the course .xsh files land */
        const char *tl = getenv("XBOX_S3LINK_TEXLOG");
        uint32_t app = MEM32(GAME_PTR), gm = app ? MEM32(app + 0x720) : 0, n = gm ? MEM32(gm + 0x548u) : 0, prev = 0xFFFFFFFFu;
        if (tl && tl[0] == '1' && !fe && gm) {
            fprintf(stderr, "[S3TEX] pending %u, resident %u at course resolve\n", n, MEM32(gm + 0x9B4Cu));
            for (uint32_t i = 0; i < n && i < 1200; i++) {
                uint32_t e = gm + 0x54Cu + 0x20u * i, nm = MEM32(e + 0x18u);
                char name[24] = "";
                if (nm >= 0x10000u && nm < 0x88000000u) { memcpy(name, (const void *)XBOX_PTR(nm), 23); name[23] = 0; for (int c = 0; c < 23 && name[c]; c++) if (name[c] < 32 || name[c] > 126) { name[c] = 0; break; } }
                if (i < 4 || i + 2 >= n || MEM32(e + 0xCu) != prev || i % 64 == 0)
                    fprintf(stderr, "[S3TEX] %4u: %ux%u fmt %u k %u levels %u mem %08X name '%s'\n", i, MEM32(e), MEM32(e + 4u),
                            MEM32(e + 0xCu), MEM32(e + 8u), MEM32(e + 0x1Cu), MEM32(e + 0x10u), name);
                prev = MEM32(e + 0xCu);
            }
        }
    }
}

/* Rider_ResetForStart (Rider vt+0x20): runs for each rider when the race is set up, after the riders'
 * models are loaded. The arena's largest free block is logged after each one, so the last line of a
 * race start is the room left once all the riders are in. Measure only. */
void sub_00034E80(void);
void sub_00048A50(void);    /* Computer_ResetThunk (vt 0x188D50 slot 8): computer riders reach 0x034E80 by a
                             * direct tail call from 0x048460, so they are measured here instead */
static int s_nplaced;
static void placed(void)
{
    if (s_on > 0 && s_nplaced < 64) {
        uint32_t eax0 = g_eax;
        fprintf(stderr, "[S3LINK] rider %d placed at start: arena largest free block %u KB\n", s_nplaced++, largest_block() >> 10);
        fflush(stderr);
        g_eax = eax0;
    }
}
void hook_s3link_00048A50(void);
void hook_s3link_00048A50(void) { sub_00048A50(); placed(); }
void hook_s3link_00034E80(void);
void hook_s3link_00034E80(void) { sub_00034E80(); placed(); }

/* ---- Step 2: link one section's ground ------------------------------------------------------- */

void sub_000AB610(void);
void sub_0004A5A0(void);   /* World_RunScript(name): cdecl */   /* InGameState render (vt+0x18), once per image, between race ticks */
void sub_000344A0(void);   /* Rider_PlaceAt(pos*, vel*, heading, height, airborne): thiscall R, ret 20
                            * (respawn-teleport.md "Recommended teleport") */
static recomp_func_t s_render_next;
static int s_render_resolving;

static const char *const k_tags[] = { "HEAD", "PTCH", "VBLK", "MODL", "MATB", "MATL", "INST", "IFLG", "NAME",
    "COLL", "SPLN", "SSEG", "SPFL", "SNAM", "TCLS", "TXCL", "LMCL", "CELL", "IDXS", "FIXS", "HIDE", "AIPG", "TXPK", "LMPK" };
enum { B_HEAD, B_PTCH, B_INST = 6, B_TXCL = 15, B_LMCL, B_CELL = 17, B_IDXS, B_FIXS, B_HIDE, B_AIPG, B_TXPK, B_LMPK, B_N };
static struct { uint32_t cnt, off, bytes; } s_b[B_N];
static uint8_t *s_lk;
static size_t s_lk_n;
static uint32_t s_used;                    /* bytes of the kept block taken by linked lists */
static void fill_check(uint32_t npatch, uint32_t pbase);
static uint32_t vb_base(void);
static void hide_floors(int hide);
static void link_paths(void);
static uint32_t s_r;
/* Hidden floors, by patch index: zeroing a floor's vertex data hides it only in the
 * coarse draw. Near the camera 0x0FF260 sends the patch down the re-tessellate path, and 0x0F8F10 builds it
 * again from the patch's own coefficients into a cache slot, so the floor came back as flat ground (a
 * lilac 133,133,155). So a hidden patch is also kept off the draw lists (hook on 0x0FF260). */
static uint8_t s_hidebits[10000u / 8u + 1u];
static void hide_bit(uint32_t i, int on) { if (i < 10000u) { if (on) s_hidebits[i >> 3] |= (uint8_t)(1u << (i & 7u)); else s_hidebits[i >> 3] &= (uint8_t)~(1u << (i & 7u)); } }
static int s_swapped;                       /* the slots now hold the swap section */
static uint32_t s_slot_n0 = 0xFFFFFFFFu, s_slot_n;   /* the patch slots the first section took */
#define MAX_LINKED 256
static struct { uint32_t cell, tgp; uint8_t *saved; } s_lc[MAX_LINKED];   /* saved: the merged cell's old header */
static int s_nlc;
static int s_linked_now;
static int s_link_done, s_warp_done, s_surf_dumped;
double g_s3link_t_link;
static double s_t4 = -1.0, s_warp_t;
static float s_warp[4];                    /* x, y, z cm, heading rad (optional) */
static int s_warp_on = -1;

static double now_s(void)
{
    struct timespec t;
    timespec_get(&t, TIME_UTC);
    return (double)t.tv_sec + t.tv_nsec * 1e-9;
}

static int load_section(const char *path)
{
    FILE *f = fopen(path, "rb");
    uint32_t nb, p = 16;
    if (!f) { fprintf(stderr, "[S3LINK] link: cannot open %s\n", path); return 0; }
    fseek(f, 0, SEEK_END); s_lk_n = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
    s_lk = (uint8_t *)malloc(s_lk_n);
    if (!s_lk || fread(s_lk, 1, s_lk_n, f) != s_lk_n) { fclose(f); fprintf(stderr, "[S3LINK] link: read failed\n"); return 0; }
    fclose(f);
    if (s_lk_n < 16 || memcmp(s_lk, "S3LK", 4) || *(uint32_t *)(s_lk + 4) != 2) {
        fprintf(stderr, "[S3LINK] link: %s is not an S3LK version 2 file\n", path); return 0;
    }
    nb = *(uint32_t *)(s_lk + 8);
    for (uint32_t k = 0; k < nb && p + 16 <= s_lk_n; k++) {
        uint32_t cnt = *(uint32_t *)(s_lk + p + 4), by = *(uint32_t *)(s_lk + p + 8);
        for (int t = 0; t < B_N; t++)
            if (!memcmp(s_lk + p, k_tags[t], 4)) { s_b[t].cnt = cnt; s_b[t].off = p + 16; s_b[t].bytes = by; }
        p += 16 + ((by + 15u) & ~15u);
    }
    if (p > s_lk_n || !s_b[B_HEAD].cnt || !s_b[B_PTCH].cnt || !s_b[B_CELL].cnt) {
        fprintf(stderr, "[S3LINK] link: %s is cut short or lacks HEAD/PTCH/CELL\n", path); return 0;
    }
    return 1;
}

static uint32_t take(uint32_t bytes)
{
    uint32_t p = s_used;
    bytes = (bytes + 15u) & ~15u;
    if (!s_block || s_used + bytes > s_block_size) return 0;
    s_used += bytes;
    return s_block + p;
}

/* What a cell list can hold here: kind 0 patches, kind 1 instances (cell count +0x24 + 2k, list +0x3C + 4k;
 * node count +0x24 + 2k, list +0x34 + 4k). The section's records are the course's last ones of each kind. */
#define NK 2
static struct { uint32_t base, n0, nrec, stride, lo, hi; } s_k[NK];
typedef struct { uint32_t cnt, first; } node_t;

static uint32_t rec(int k, uint32_t i) { return s_k[k].base + (s_k[k].n0 + i) * s_k[k].stride; }

static void grow(float lo[3], float hi[3], int k, uint32_t r)
{
    if (k == 1 && MEMF(r + 0x38u) < -1.0e6f) return;          /* a hidden helper: not part of the cell's box */
    for (int a = 0; a < 3; a++) {
        float l = MEMF(r + s_k[k].lo + 4u * (uint32_t)a), h = MEMF(r + s_k[k].hi + 4u * (uint32_t)a);
        if (l < lo[a]) lo[a] = l;
        if (h > hi[a]) hi[a] = h;
    }
}

static void put_box(uint32_t at, const float lo[3], const float hi[3])
{
    for (int a = 0; a < 3; a++) {
        MEMF(at + 4u * (uint32_t)a) = lo[a]; MEMF(at + 0xCu + 4u * (uint32_t)a) = hi[a];
        MEMF(at + 0x18u + 4u * (uint32_t)a) = 0.5f * (lo[a] + hi[a]);
    }
}

static uint32_t i16(uint32_t at) { return (uint32_t)(int32_t)(int16_t)MEM16(at); }

/* A cell the pack left empty: a new TGroup in the kept block, lists for both kinds. */
static int new_cell(uint32_t tab, uint32_t c, node_t nd[NK][16], const uint32_t run[NK], const uint32_t total[NK],
                    const uint32_t *idx, uint32_t gx, float org_x, float org_y, float cell, float node)
{
    uint32_t tgp, list[NK], cx = c % gx, cy = c / gx, sz = 0x514u;
    float clo[3] = { 1e30f, 1e30f, 1e30f }, chi[3] = { -1e30f, -1e30f, -1e30f };
    for (int k = 0; k < NK; k++) sz += 4u * total[k];
    tgp = s_nlc < MAX_LINKED ? take(sz) : 0;
    if (!tgp) { fprintf(stderr, "[S3LINK] link: kept block full at cell %u\n", c); return -1; }
    s_lc[s_nlc].cell = c; s_lc[s_nlc].tgp = tgp; s_lc[s_nlc].saved = 0; s_nlc++;
    memset((void *)XBOX_PTR(tgp), 0, 0x514u);
    list[0] = tgp + 0x514u;
    for (int k = 1; k < NK; k++) list[k] = list[k - 1] + 4u * total[k - 1];
    for (int k = 0; k < NK; k++)
        for (uint32_t m = 0; m < total[k]; m++) MEM32(list[k] + 4u * m) = rec(k, idx[run[k] + m]);
    for (int j = 0; j < 16; j++) {
        uint32_t no = tgp + 0x54u + 0x4Cu * (uint32_t)j, any = 0;
        float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
        for (int k = 0; k < NK; k++) {
            if (!nd[k][j].cnt) continue;
            any = 1;
            for (uint32_t m = 0; m < nd[k][j].cnt; m++) grow(lo, hi, k, MEM32(list[k] + 4u * (nd[k][j].first - run[k] + m)));
            MEM16(no + 0x24u + 2u * (uint32_t)k) = (uint16_t)nd[k][j].cnt;
            MEM32(no + 0x34u + 4u * (uint32_t)k) = list[k] + 4u * (nd[k][j].first - run[k]);
        }
        if (!any) {                                            /* empty node: its square at height 0, as the file has it */
            lo[0] = org_x + cx * cell + (j % 4) * node; lo[1] = org_y + cy * cell + (j / 4) * node; lo[2] = 0.0f;
            hi[0] = lo[0] + node; hi[1] = lo[1] + node; hi[2] = 0.0f;
            put_box(no, lo, hi);
            continue;
        }
        put_box(no, lo, hi);
        for (int a = 0; a < 3; a++) { if (lo[a] < clo[a]) clo[a] = lo[a]; if (hi[a] > chi[a]) chi[a] = hi[a]; }
    }
    put_box(tgp, clo, chi);
    for (int k = 0; k < NK; k++) {
        MEM16(tgp + 0x24u + 2u * (uint32_t)k) = (uint16_t)total[k];
        MEM32(tgp + 0x3Cu + 4u * (uint32_t)k) = total[k] ? list[k] : 0;
    }
    MEM32(tgp + 0x34u) = total[0] + total[1];                  /* all items */
    MEM32(tgp + 0x38u) = tgp + 0x54u;                          /* the nodes */
    MEM32(tab + 4u * c) = tgp;                                 /* last: the grid sees a whole TGroup */
    fprintf(stderr, "[S3LINK] linked cell %u (%u, %u): %u patches, %u instances, z %.0f..%.0f m\n", c, cx, cy,
            total[0], total[1], clo[2] / 100.0f, chi[2] / 100.0f);
    return 1;
}

/* A cell the pack already fills: each kind's node slices become old + new in a new list; the TGroup is
 * changed in place, after its old header is saved for the unlink. */
static int merge_cell(uint32_t tgp, uint32_t c, node_t nd[NK][16], const uint32_t run[NK], const uint32_t total[NK],
                      const uint32_t *idx)
{
    uint32_t old[NK], list[NK] = { 0, 0 };
    uint8_t *saved;
    float clo[3], chi[3];
    for (int k = 0; k < NK; k++) {
        uint32_t sum = 0;
        old[k] = i16(tgp + 0x24u + 2u * (uint32_t)k);
        for (int j = 0; j < 16; j++) sum += i16(tgp + 0x54u + 0x4Cu * (uint32_t)j + 0x24u + 2u * (uint32_t)k);
        if (sum != old[k] || old[k] + total[k] > 32767u) {
            fprintf(stderr, "[S3LINK] merge: cell %u kind %d: nodes hold %u, the cell %u (+%u); skipped\n", c, k, sum, old[k], total[k]);
            return 0;
        }
    }
    if (s_nlc >= MAX_LINKED || !(saved = (uint8_t *)malloc(0x514u))) return 0;
    for (int k = 0; k < NK; k++)
        if (total[k] && !(list[k] = take(4u * (old[k] + total[k])))) {
            free(saved); fprintf(stderr, "[S3LINK] merge: kept block full at cell %u\n", c); return 0;
        }
    memcpy(saved, (const void *)XBOX_PTR(tgp), 0x514u);
    s_lc[s_nlc].cell = c; s_lc[s_nlc].tgp = tgp; s_lc[s_nlc].saved = saved; s_nlc++;
    for (int a = 0; a < 3; a++) { clo[a] = MEMF(tgp + 4u * (uint32_t)a); chi[a] = MEMF(tgp + 0xCu + 4u * (uint32_t)a); }
    {   /* fill the new lists first; nothing the game reads changes yet */
        uint32_t at[NK] = { 0, 0 };
        for (int j = 0; j < 16; j++) {
            uint32_t no = tgp + 0x54u + 0x4Cu * (uint32_t)j;
            for (int k = 0; k < NK; k++) {
                uint32_t oc = i16(no + 0x24u + 2u * (uint32_t)k), ol = MEM32(no + 0x34u + 4u * (uint32_t)k);
                if (!total[k]) continue;
                for (uint32_t m = 0; m < oc; m++) MEM32(list[k] + 4u * at[k]++) = MEM32(ol + 4u * m);
                for (uint32_t m = 0; m < nd[k][j].cnt; m++) MEM32(list[k] + 4u * at[k]++) = rec(k, idx[nd[k][j].first + m]);
            }
        }
    }
    {
        uint32_t at[NK] = { 0, 0 };
        for (int j = 0; j < 16; j++) {
            uint32_t no = tgp + 0x54u + 0x4Cu * (uint32_t)j, any = 0, add = 0;
            float lo[3], hi[3];
            for (int q = 0; q < 8; q++) any |= MEM16(no + 0x24u + 2u * (uint32_t)q);
            if (any) for (int a = 0; a < 3; a++) { lo[a] = MEMF(no + 4u * (uint32_t)a); hi[a] = MEMF(no + 0xCu + 4u * (uint32_t)a); }
            else for (int a = 0; a < 3; a++) { lo[a] = 1e30f; hi[a] = -1e30f; }   /* an empty node: its file square goes */
            for (int k = 0; k < NK; k++) {
                uint32_t oc = i16(no + 0x24u + 2u * (uint32_t)k);
                if (!total[k]) continue;
                for (uint32_t m = 0; m < nd[k][j].cnt; m++) grow(lo, hi, k, rec(k, idx[nd[k][j].first + m]));
                if (oc + nd[k][j].cnt) MEM32(no + 0x34u + 4u * (uint32_t)k) = list[k] + 4u * at[k];
                MEM16(no + 0x24u + 2u * (uint32_t)k) = (uint16_t)(oc + nd[k][j].cnt);
                at[k] += oc + nd[k][j].cnt; add += nd[k][j].cnt;
            }
            if (add) {
                put_box(no, lo, hi);
                for (int a = 0; a < 3; a++) { if (lo[a] < clo[a]) clo[a] = lo[a]; if (hi[a] > chi[a]) chi[a] = hi[a]; }
            }
        }
    }
    put_box(tgp, clo, chi);
    for (int k = 0; k < NK; k++) {
        if (!total[k]) continue;
        MEM16(tgp + 0x24u + 2u * (uint32_t)k) = (uint16_t)(old[k] + total[k]);
        MEM32(tgp + 0x3Cu + 4u * (uint32_t)k) = list[k];
    }
    MEM32(tgp + 0x34u) = MEM32(tgp + 0x34u) + total[0] + total[1];
    fprintf(stderr, "[S3LINK] merged cell %u: patches %u + %u, instances %u + %u, z %.0f..%.0f m\n", c, old[0], total[0],
            old[1], total[1], clo[2] / 100.0f, chi[2] / 100.0f);
    return 1;
}

static void link_ground(void)
{
    const char *path = getenv(s_swapped ? "XBOX_S3LINK_SWAP" : "XBOX_S3LINK_FILE"), *sh = getenv("XBOX_S3LINK_SHARED"), *mo = getenv("XBOX_S3LINK_MODELS");
    int merge = sh && sh[0] == '1', models = !mo || mo[0] != '0';
    uint32_t d = s_data, tg = s_tgroups, tab, gx, gy, nk = 1;
    int new_cells = 0, merged_cells = 0, left_cells = 0;
    uint32_t sum[NK] = { 0, 0 };
    float org_x, org_y, cell, node;
    double t0 = now_s();
    if (!path || !path[0]) return;
    if (!d || !tg) { fprintf(stderr, "[S3LINK] link: no resolved course\n"); return; }
    if (!s_lk && !load_section(path)) return;
    if (s_linked_now) return;
    s_used = 0; s_nlc = 0;
    gx = MEM32(tg + 0x2C); gy = MEM32(tg + 0x30); tab = MEM32(tg + 0x4C);
    org_x = MEMF(tg + 4); org_y = MEMF(tg + 8); cell = MEMF(tg + 0x28); node = MEMF(tg + 0x40);
    {   /* HEAD: char[16], offset[3], origin[3], cell, gx, gy, node */
        const uint8_t *h = s_lk + s_b[B_HEAD].off;
        if (*(int32_t *)(h + 44) != (int32_t)gx || *(int32_t *)(h + 48) != (int32_t)gy || *(float *)(h + 40) != cell) {
            fprintf(stderr, "[S3LINK] link: the section's grid (%d x %d) is not the course's (%u x %u)\n",
                    *(int32_t *)(h + 44), *(int32_t *)(h + 48), gx, gy);
            return;
        }
    }
    /* patches: the course's last PTCH-count records, same coefficients (+0x50..+0x14F) */
    s_k[0].nrec = s_b[B_PTCH].cnt; s_k[0].stride = 0x2D0u; s_k[0].lo = 0x150u; s_k[0].hi = 0x15Cu;
    s_k[0].base = MEM32(d + 0x50);
    { static int checked; if (!checked) { checked = 1; fill_check(MEM32(d + 0x08), MEM32(d + 0x50)); } }
    if (s_swapped) {   /* rewrite the first section's slots: records first, then their vertex data */
        uint32_t vb = vb_base();
        double tw = now_s();
        const uint8_t *src = s_lk + s_b[B_PTCH].off;
        if (s_slot_n0 == 0xFFFFFFFFu || s_k[0].nrec > s_slot_n || !vb) {
            fprintf(stderr, "[S3LINK] swap: %u patches do not fit the %u slots (or no vertex buffer); nothing linked\n",
                    s_k[0].nrec, s_slot_n);
            return;
        }
        s_k[0].n0 = s_slot_n0;
        int own_tex = s3tex_section(s_r, s_lk + s_b[B_TXCL].off, s_b[B_TXCL].cnt, s_lk + s_b[B_LMCL].off, s_b[B_LMCL].cnt,
                                    s_b[B_TXPK].cnt ? (const int32_t *)(s_lk + s_b[B_TXPK].off) : 0,
                                    s_b[B_LMPK].cnt ? (const int32_t *)(s_lk + s_b[B_LMPK].off) : 0);
        for (uint32_t i = 0; i < s_k[0].nrec; i++) {
            uint32_t r = rec(0, i);
            uint8_t keep2[8];                  /* the slot's resolved texture/lightmap indices stay (B's) */
            uint32_t fl = MEM32(r + 0x2C8u) & 0x1C0u;
            memcpy(keep2, (const void *)XBOX_PTR(r + 0x1C0u), sizeof keep2);
            memcpy((void *)XBOX_PTR(r), src + i * 720u, 720u);          /* +0x00..+0x4F are C's own UV corners */
            memcpy((void *)XBOX_PTR(r + 0x1C0u), keep2, sizeof keep2);
            MEM32(r + 0x2C8u) = (MEM32(r + 0x2C8u) & ~0x1C0u) | fl;
            if (own_tex) s3tex_patch(r, src + i * 720u);   /* the section's own textures, from the pool */
            s3fill_patch(s_r, r, vb + (s_k[0].n0 + i) * 0x340u);
        }
        fprintf(stderr, "[S3LINK] swap: %u slots (records %u..%u) rewritten with %s's ground and refilled in %.1f ms\n",
                s_k[0].nrec, s_k[0].n0, s_k[0].n0 + s_k[0].nrec - 1, path, (now_s() - tw) * 1000.0);
        models = 0;
    } else {
    if (MEM32(d + 0x08) < s_k[0].nrec) { fprintf(stderr, "[S3LINK] link: the course has fewer patches than the section\n"); return; }
    s_k[0].n0 = MEM32(d + 0x08) - s_k[0].nrec;
    s_slot_n0 = s_k[0].n0; s_slot_n = s_k[0].nrec;
    {
        int bad = 0;
        for (uint32_t i = 0; i < s_k[0].nrec; i++)
            if (memcmp((const void *)XBOX_PTR(rec(0, i) + 0x50u), s_lk + s_b[B_PTCH].off + i * 720u + 0x50u, 0x100)) bad++;
        if (bad) {
            fprintf(stderr, "[S3LINK] link: %d of the section's %u patches are not the course's last records: the pack "
                    "was not made for this section; nothing linked\n", bad, s_k[0].nrec);
            return;
        }
    }
    }
    /* instances: the course's last INST-count records, same placement (+0x30..+0x3B), with a model */
    if (models && s_b[B_INST].cnt && MEM32(d + 0x14) >= s_b[B_INST].cnt) {
        int bad = 0, hidden = 0;
        s_k[1].nrec = s_b[B_INST].cnt; s_k[1].stride = 0x90u; s_k[1].lo = 0x4Cu; s_k[1].hi = 0x58u;
        s_k[1].base = MEM32(d + 0x5C); s_k[1].n0 = MEM32(d + 0x14) - s_k[1].nrec;
        for (uint32_t i = 0; i < s_k[1].nrec; i++) {
            uint32_t r = rec(1, i);
            if (!memcmp((const void *)XBOX_PTR(r + 0x30u), s_lk + s_b[B_INST].off + i * 0x90u + 0x30u, 8) &&
                MEMF(r + 0x38u) < -1.0e6f) { hidden++; continue; }   /* a helper the pack hides far below: same x, y */
            if (memcmp((const void *)XBOX_PTR(r + 0x30u), s_lk + s_b[B_INST].off + i * 0x90u + 0x30u, 12) ||
                MEM32(r + 0x40u) < 0x1000u) {
                if (bad < 3) fprintf(stderr, "[S3LINK] link: instance %u: course %.0f %.0f %.0f, section %.0f %.0f %.0f, model %08X\n", i,
                        MEMF(r + 0x30u), MEMF(r + 0x34u), MEMF(r + 0x38u), *(const float *)(s_lk + s_b[B_INST].off + i * 0x90u + 0x30u),
                        *(const float *)(s_lk + s_b[B_INST].off + i * 0x90u + 0x34u), *(const float *)(s_lk + s_b[B_INST].off + i * 0x90u + 0x38u),
                        MEM32(r + 0x40u));
                bad++;
            }
        }
        if (bad) fprintf(stderr, "[S3LINK] link: %d of the section's %u instances are not the course's last records: "
                         "ground only\n", bad, s_k[1].nrec);
        else { nk = 2; fprintf(stderr, "[S3LINK] link: instances %u..%u checked, %d hidden helpers kept out of the boxes\n",
                               s_k[1].n0, s_k[1].n0 + s_k[1].nrec - 1, hidden); }
    }
    const uint8_t *pc = s_lk + s_b[B_CELL].off;
    const uint32_t *idx = (const uint32_t *)(s_lk + s_b[B_IDXS].off);
    for (uint32_t k = 0; k < s_b[B_CELL].cnt; ) {
        uint32_t c = *(const uint32_t *)(pc + 16u * k), k1 = k, run[NK], total[NK] = { 0, 0 };
        node_t nd[NK][16];
        int ok = 1;
        memset(nd, 0, sizeof nd); run[0] = run[1] = 0xFFFFFFFFu;
        while (k1 < s_b[B_CELL].cnt && *(const uint32_t *)(pc + 16u * k1) == c) {
            uint8_t no = pc[16u * k1 + 4], kind = pc[16u * k1 + 5];
            uint16_t cnt = *(const uint16_t *)(pc + 16u * k1 + 6);
            uint32_t first = *(const uint32_t *)(pc + 16u * k1 + 8);
            if (kind < nk && no < 16) { nd[kind][no].cnt = cnt; nd[kind][no].first = first; total[kind] += cnt; if (first < run[kind]) run[kind] = first; }
            k1++;
        }
        k = k1;
        if (!total[0] && !total[1]) continue;                  /* rails only (not linked yet) */
        if (c >= gx * gy) { fprintf(stderr, "[S3LINK] link: cell %u outside the grid\n", c); continue; }
        for (uint32_t q = 0; q < nk; q++) {                    /* node lists: consecutive sub-runs of the cell's run */
            uint32_t at = run[q];
            if (!total[q]) continue;
            for (int j = 0; j < 16; j++) if (nd[q][j].cnt) { if (nd[q][j].first != at) ok = 0; at += nd[q][j].cnt; }
            if (run[q] + total[q] > s_b[B_IDXS].cnt) ok = 0;
            for (uint32_t m = 0; ok && m < total[q]; m++) if (idx[run[q] + m] >= s_k[q].nrec) ok = 0;
        }
        if (!ok) { fprintf(stderr, "[S3LINK] link: cell %u: lists out of order or out of range; skipped\n", c); continue; }
        if (MEM32(tab + 4u * c)) {                              /* the pack fills it */
            if (!merge) { left_cells++; continue; }
            if (merge_cell(MEM32(tab + 4u * c), c, nd, run, total, idx) > 0) {
                merged_cells++; sum[0] += total[0]; sum[1] += total[1];
            }
            continue;
        }
        int r = new_cell(tab, c, nd, run, total, idx, gx, org_x, org_y, cell, node);
        if (r < 0) break;
        new_cells++; sum[0] += total[0]; sum[1] += total[1];
    }
    fprintf(stderr, "[S3LINK] link done in %.1f ms: %d new cells, %d merged, %d shared left; %u patches (section records %u..%u), "
            "%u instances (records %u..%u); kept block used %u of %u KB\n",
            (now_s() - t0) * 1000.0, new_cells, merged_cells, left_cells, sum[0], s_k[0].n0, s_k[0].n0 + s_k[0].nrec - 1,
            sum[1], nk > 1 ? s_k[1].n0 : 0, nk > 1 ? s_k[1].n0 + s_k[1].nrec - 1 : 0, (s_used + 1023u) >> 10, s_block_size >> 10);
    hide_floors(1);
    { static int paths_done; if (!paths_done && !s_swapped) { paths_done = 1; link_paths(); } }
    fprintf(stderr, "[S3LINK] arena after the link: largest free block %u KB\n", largest_block() >> 10);
    fflush(stderr);
    s_linked_now = s_nlc > 0;
}

/* The section's added edge floors (HIDE: indices into PTCH) are solid but not drawn: the draw reads only a
 * patch's vertex data, collision only its coefficients, so their vertex data is zeroed (degenerate, no area)
 * while linked and refilled by the loader's own fill when the section goes. */
static void hide_floors(int hide)
{
    uint32_t vb = vb_base(), n = 0;
    const uint32_t *ix = (const uint32_t *)(s_lk + s_b[B_HIDE].off);
    if (!s_lk || !s_b[B_HIDE].cnt || !vb) return;
    for (uint32_t m = 0; m < s_b[B_HIDE].cnt; m++) {
        uint32_t i = ix[m], slot;
        if (i >= s_k[0].nrec) continue;
        slot = s_k[0].n0 + i;
        hide_bit(slot, hide);
        if (hide) memset((void *)XBOX_PTR(vb + slot * 0x340u), 0, 0x340u);
        else s3fill_patch(s_r, rec(0, i), vb + slot * 0x340u);
        n++;
    }
    fprintf(stderr, "[S3LINK] %u edge floors %s\n", n, hide ? "kept solid but not drawn" : "drawable again (refilled)");
}

/* The reverse: every cell back as the pack had it, newest first; the kept block is free again. */
static void unlink_ground(void)
{
    s3tex_unlink();
    int n_new = 0, n_merged = 0;
    uint32_t tab = s_tgroups ? MEM32(s_tgroups + 0x4C) : 0;
    if (!s_linked_now || !tab) return;
    hide_floors(0);
    for (int k = s_nlc - 1; k >= 0; k--) {
        if (s_lc[k].saved) {                                  /* header first, then the old lists it names are live again */
            memcpy((void *)XBOX_PTR(s_lc[k].tgp), s_lc[k].saved, 0x514u);
            free(s_lc[k].saved); s_lc[k].saved = 0; n_merged++;
        } else if (MEM32(tab + 4u * s_lc[k].cell) == s_lc[k].tgp) {
            MEM32(tab + 4u * s_lc[k].cell) = 0; n_new++;
        }
    }
    fprintf(stderr, "[S3LINK] unlinked: %d new cells emptied, %d merged cells put back; kept block %u KB given back\n",
            n_new, n_merged, (s_used + 1023u) >> 10);
    s_nlc = 0; s_used = 0; s_linked_now = 0;
    if (s_block) memset((void *)XBOX_PTR(s_block), 0, s_block_size);
    fflush(stderr);
}

static uint32_t race_rider0(uint32_t *state)
{
    uint32_t app = MEM32(GAME_PTR), lvl = app >= 0x1000u ? MEM32(app + 0x72Cu) : 0,
             race = lvl >= 0x1000u ? MEM32(lvl + 0x1Cu) : 0;
    *state = race >= 0x1000u ? MEM32(race + 0x1Cu) : 0;
    return race >= 0x1000u ? MEM32(race + 0xC4u) : 0;
}

static void warp(uint32_t r)
{
    uint32_t sv[7] = { g_eax, g_ecx, g_edx, g_ebx, g_esi, g_edi, g_seh_ebp };
    uint32_t esp0 = g_esp, buf = (g_esp - 0x40u) & ~0xFu;
    for (int a = 0; a < 3; a++) { MEMF(buf + 4u * (uint32_t)a) = s_warp[a]; MEMF(buf + 0x10u + 4u * (uint32_t)a) = 0.0f; }
    if (s_warp[3] != 0.0f) {                     /* a push along the heading, 15 m/s */
        MEMF(buf + 0x10u) = 1500.0f * cosf(s_warp[3]); MEMF(buf + 0x14u) = 1500.0f * sinf(s_warp[3]);
    }
    MEMF(buf + 0xCu) = 1.0f; MEMF(buf + 0x1Cu) = 0.0f;
    g_esp = buf;
    g_esp -= 4; MEM32(g_esp) = 0;                  /* airborne 0: snapped to the ground below */
    g_esp -= 4; MEMF(g_esp) = 100.0f;              /* 1 m above the ground hit */
    g_esp -= 4; MEMF(g_esp) = s_warp[3];           /* heading */
    g_esp -= 4; MEM32(g_esp) = buf + 0x10u;        /* velocity */
    g_esp -= 4; MEM32(g_esp) = buf;                /* position */
    g_esp -= 4; MEM32(g_esp) = 0;                  /* dummy return address */
    g_ecx = r;
    sub_000344A0();
    g_esp = esp0;
    g_eax = sv[0]; g_ecx = sv[1]; g_edx = sv[2]; g_ebx = sv[3]; g_esi = sv[4]; g_edi = sv[5]; g_seh_ebp = sv[6];
    MEM32(r + 0x3D4u) = 0xFFFFFFFFu; MEM32(r + 0x3F4u) = 0xFFFFFFFFu;   /* path / race-line node caches */
    fprintf(stderr, "[S3LINK] warp: rider 0 (%08X) placed at %.0f %.0f %.0f cm\n", r, s_warp[0], s_warp[1], s_warp[2]);
}

/* XBOX_S3LINK_WARPALL=1: every rider of the race to the warp point, 4 m apart across the heading. */
static void warp_all(uint32_t r)
{
    const char *wa = getenv("XBOX_S3LINK_WARPALL");
    if (wa && wa[0] == '1') {            /* all riders, 4 m apart across the heading */
        uint32_t app = MEM32(GAME_PTR), lvl = MEM32(app + 0x72Cu), race = MEM32(lvl + 0x1Cu),
                 nr = MEM32(race + 0x88u);
        float w0 = s_warp[0], w1 = s_warp[1];
        for (uint32_t j = 0; j < nr && j < 8; j++) {
            uint32_t rj = MEM32(race + 0xC4u + 4u * j);
            float off = 400.0f * ((float)j - 0.5f * (float)(nr - 1));
            if (rj < 0x1000u) continue;
            s_warp[0] = w0 - off * sinf(s_warp[3]); s_warp[1] = w1 + off * cosf(s_warp[3]);
            warp(rj);
        }
        s_warp[0] = w0; s_warp[1] = w1;
    } else warp(r);
}

static double s_go_t;           /* wall time at GO, 0 before it (race time for the logs) */
double s3link_race_time(void) { return s_go_t > 0.0 ? now_s() - s_go_t : -1.0; }
static void hook_s3link_render(void)
{
    static int resolved;
    uint32_t st, r;
    if (!resolved) {
        s_render_resolving = 1; s_render_next = recomp_lookup_manual(0x000AB610u); s_render_resolving = 0;
        resolved = 1;
    }
    r = race_rider0(&st);
    if (st == 4u) { if (s_go_t <= 0.0) s_go_t = now_s(); } else s_go_t = 0.0;
    {   /* XBOX_S3LINK_GOSCRIPT=<name>: run the course's named .xsf script once at GO (race state 4), through the
         * game's World_RunScript 0x04A5A0 (cdecl, name), as the game runs RaceMode on mode entry. For a pack
         * raced as course 7, which gets no EndCountdown: e.g. an "OpenGate" hides the start-gate doors. */
        static uint32_t prev_st, name_va;
        const char *gs = getenv("XBOX_S3LINK_GOSCRIPT");
        if (gs && gs[0] && st == 4u && prev_st != 4u && r) {
            if (!name_va) name_va = arena_alloc(32u);
            if (name_va) {
                uint32_t esp0 = g_esp, ebp0 = g_seh_ebp, eax0 = g_eax, ecx0 = g_ecx, edx0 = g_edx;
                memset((void *)XBOX_PTR(name_va), 0, 32u);
                strncpy((char *)XBOX_PTR(name_va), gs, 31u);
                PUSH32(g_esp, name_va); PUSH32(g_esp, 0u);
                sub_0004A5A0();
                g_esp = esp0; g_seh_ebp = ebp0; g_eax = eax0; g_ecx = ecx0; g_edx = edx0;
                fprintf(stderr, "[S3LINK] GO: script '%s' run\n", gs);
            }
        }
        prev_st = st;
    }
    {   /* XBOX_S3LINK_ZLOG=1: every rider's position (R+0x170) and physics mode in race states 1..4,
         * a line every 0.25 s up to 3 s after GO: does a rider's height change before GO? */
        const char *zl = getenv("XBOX_S3LINK_ZLOG");
        static double zlast, zgo;
        uint32_t app = MEM32(GAME_PTR), lvl = app ? MEM32(app + 0x72Cu) : 0, race = lvl ? MEM32(lvl + 0x1Cu) : 0;
        if (zl && zl[0] == '1' && race && st >= 1u && st <= 4u) {
            double t = now_s();
            if (st != 4u) zgo = 0.0; else if (zgo == 0.0) zgo = t;
            if ((st != 4u || t - zgo <= 3.0) && t - zlast >= 0.25) {
                uint32_t nr = MEM32(race + 0x88u);
                char b[700]; int o = 0;
                zlast = t;
                for (uint32_t j = 0; j < nr && j < 8u; j++) {
                    uint32_t R = MEM32(race + 0xC4u + 4u * j);
                    if (R) o += snprintf(b + o, sizeof b - (size_t)o, " | %u: %.0f %.0f %.0f m%u e%u", j, MEMF(R + 0x170u), MEMF(R + 0x174u),
                                         MEMF(R + 0x178u), MEM32(R + 0x454u), MEM32(R + 0x458u));
                }
                fprintf(stderr, "[ZLOG] state %u t %.2f%s\n", st, st == 4u ? t - zgo : -MEMF(race + 0x14u) / 120.0, b);
            }
        }
    }
    {   /* XBOX_S3LINK_TEXLOG=1: every 5 s in the race, the fog the shader
         * gets (gfx+0x15928 density, +0x15918 colour) and, for the ground patches within 80 m of rider 0, each
         * texture index (+0x1C0) in use: patch count, the handle from the course table (r+0x30), whether the index
         * is drawn at all (< r+0x9CA4), and the first 16 bytes of the texture's memory (flat DXT shows as repeats). */
        const char *tl = getenv("XBOX_S3LINK_TEXLOG");
        static double tlast;
        uint32_t app = MEM32(GAME_PTR), gm = app ? MEM32(app + 0x720u) : 0;
        if (tl && tl[0] == '1' && st == 4u && r && s_r && gm && now_s() - tlast >= 5.0) {
            uint32_t pb = MEM32(s_r + 0x9CC0u), np = MEM32(s_r + 0x2Cu), tab = MEM32(s_r + 0x30u), nd = MEM32(s_r + 0x9CA4u);
            float rx = MEMF(r + 0x170u), ry = MEMF(r + 0x174u);
            int idx[32], cnt[32], lmbad[32], n = 0, near = 0, other = 0;
            tlast = now_s();
            for (uint32_t i = 0; pb && i < np && i < 20000u; i++) {
                uint32_t q = pb + i * 720u;
                float cx = 0.5f * (MEMF(q + 0x150u) + MEMF(q + 0x15Cu)), cy = 0.5f * (MEMF(q + 0x154u) + MEMF(q + 0x160u));
                int t = SMEM16(q + 0x1C0u), l = SMEM16(q + 0x1C4u), k;
                if ((cx - rx) * (cx - rx) + (cy - ry) * (cy - ry) > 8000.0f * 8000.0f) continue;
                near++;
                for (k = 0; k < n && idx[k] != t; k++) ;
                if (k == n) { if (n == 32) { other++; continue; } idx[n] = t; cnt[n] = 0; lmbad[n] = 0; n++; }
                cnt[k]++;
                if (l < 0 || (uint32_t)l >= 1200u) lmbad[k]++;
            }
            fprintf(stderr, "[TEXLOG] t %.1f fog density %.3g colour %08X | renderer %d pending, %d resident | %d patches near rider 0 (%.0f %.0f), drawn indices < %u, %d in other indices\n",
                    s3link_race_time(), MEMF(gm + 0x15928u), MEM32(gm + 0x15918u), (int)MEM32(gm + GM_PENDING), (int)MEM32(gm + GM_RESIDENT), near, rx, ry, nd, other);
            for (int k = 0; k < n; k++) {
                uint32_t h = (tab && idx[k] >= 0) ? MEM32(tab + 4u * (uint32_t)idx[k]) : 0xFFFFFFFFu, mem = 0;
                char hex[40] = "-";
                if (h < 1200u && (mem = MEM32(gm + 0x54Cu + 0x20u * h + 0x10u)) != 0) {
                    const uint8_t *b = (const uint8_t *)XBOX_PTR(mem);
                    for (int j = 0; j < 16; j++) snprintf(hex + 2 * j, 3, "%02X", b[j]);
                }
                fprintf(stderr, "[TEXLOG]   tex %d x%d%s handle %d mem %08X %s%s\n", idx[k], cnt[k],
                        (idx[k] < 0 || (uint32_t)idx[k] >= nd) ? " NOT DRAWN" : "", (int)h, mem, hex,
                        lmbad[k] ? " (lightmap handle bad)" : "");
            }
        }
    }
    {   /* only the GO script asked for: nothing else of the link runs */
        const char *f = getenv("XBOX_S3LINK_FILE");
        if (!(f && f[0]) && !s_warp_on) { if (s_render_next) s_render_next(); else sub_000AB610(); return; }
    }
    if (st == 4 && r) {
        double t = now_s(), at = 20.0;
        const char *e = getenv("XBOX_S3LINK_AT");
        if (e && e[0]) at = atof(e);
        const char *cy = getenv("XBOX_S3LINK_CYCLE");
        static double times[16];
        static int ntimes = -1, next;
        if (ntimes < 0) {
            ntimes = 0;
            if (cy && cy[0]) {
                const char *q = cy;
                while (*q && ntimes < 16) { times[ntimes++] = atof(q); while (*q && *q != ',') q++; if (*q) q++; }
            } else times[ntimes++] = at;
        }
        if (s_t4 < 0) s_t4 = t;
        {   /* frame times: the longest image around the link (1 s before to 2 s after) and over the 3 s before the warp */
            static double prev, tl = -1.0, mx_link, mx_norm, sum_link;
            static int n_link, reported;
            extern double g_s3link_t_link;
            double dt = prev > 0.0 ? t - prev : 0.0;
            prev = t;
            if (g_s3link_t_link > 0.0) tl = g_s3link_t_link;
            if (s_warp_t <= 0.0 && t - s_t4 > 30.0 && dt > mx_norm) mx_norm = dt;
            if (tl > 0.0 && t >= tl - 1.0 && t <= tl + 2.0) { if (dt > mx_link) mx_link = dt; sum_link += dt; n_link++; }
            if (tl > 0.0 && t > tl + 2.0 && !reported) {
                reported = 1;
                fprintf(stderr, "[S3LINK] frame times: longest %.1f ms around the link (mean %.1f ms over %d images); "
                        "longest %.1f ms in the race before the warp\n", mx_link * 1000.0, n_link ? sum_link / n_link * 1000.0 : 0.0,
                        n_link, mx_norm * 1000.0);
            }
        }
        const char *ne = getenv("XBOX_S3LINK_NEAR");
        static float near_m = -1.0f, dmin;
        if (near_m < 0.0f) near_m = (ne && ne[0]) ? (float)atof(ne) : 0.0f;
        if (near_m > 0.0f) {                     /* link when rider 0 comes near: warp at AT, unlinked */
            static int warped, linked;
            const char *fp = getenv("XBOX_S3LINK_FILE");
            if (!warped && t - s_t4 >= at) {
                uint32_t eax0 = g_eax;
                warped = 1;
                if (s_warp_on) {
                    warp_all(r);
                    s_warp_done = 1; s_warp_t = t;
                }
                if (!s_lk && fp) load_section(fp);
                g_eax = eax0;
            }
            if (warped && s_lk) {
                const uint8_t *pt = s_lk + s_b[B_PTCH].off;
                float x = MEMF(r + 0x170u), y = MEMF(r + 0x174u);
                dmin = 1e30f;
                for (uint32_t i = 0; i < s_b[B_PTCH].cnt; i++) {
                    const float *bx = (const float *)(pt + i * 720u + 0x150u);
                    float dx = x < bx[0] ? bx[0] - x : x > bx[3] ? x - bx[3] : 0.0f;
                    float dy = y < bx[1] ? bx[1] - y : y > bx[4] ? y - bx[4] : 0.0f;
                    float dd = sqrtf(dx * dx + dy * dy);
                    if (dd < dmin) dmin = dd;
                }
                static int shot_after;
                static double t_over;
                const char *sd = getenv("XBOX_S3LINK_SHOTS");
                if (linked && !shot_after && dmin <= 0.0f && t_over <= 0.0) t_over = t;
                if (linked && !shot_after && t_over > 0.0 && t - t_over >= 0.5 && sd) {
                    wchar_t w[300]; swprintf(w, 300, L"%hs/after.png", sd); d3d8_RequestScreenshot(w); shot_after = 1;
                    fprintf(stderr, "[S3LINK] picture after the border: %s/after.png\n", sd);
                }
                static int shot_before;
                if (!linked && dmin < near_m * 100.0f && sd && !shot_before) {   /* this image without the section */
                    wchar_t w[300]; swprintf(w, 300, L"%hs/before.png", sd); d3d8_RequestScreenshot(w); shot_before = 1;
                    fprintf(stderr, "[S3LINK] picture before the border: %s/before.png\n", sd);
                } else if (!linked && dmin < near_m * 100.0f) {
                    uint32_t eax0 = g_eax;
                    linked = 1;
                    g_s3link_t_link = t;
                    fprintf(stderr, "[S3LINK] rider 0 is %.0f m from the section's ground, %.1f s after the warp: linking\n",
                            dmin / 100.0f, t - s_warp_t);
                    link_ground();
                    g_eax = eax0;
                }
            }
            next = ntimes;                       /* the timed steps are not used */
        }
        if (next < ntimes && t - s_t4 >= times[next]) {
            uint32_t eax0 = g_eax;
            const char *sw = getenv("XBOX_S3LINK_SWAP");
            if (next == 2 && sw && sw[0] && !s_swapped) {      /* the slots go to the other section */
                const char *w2 = getenv("XBOX_S3LINK_WARP2");
                free(s_lk); s_lk = 0; memset(s_b, 0, sizeof s_b);
                if (load_section(sw)) {
                    s_swapped = 1;
                    if (w2) sscanf(w2, "%f,%f,%f", &s_warp[0], &s_warp[1], &s_warp[2]);
                }
            }
            if (next % 2 == 0) link_ground(); else unlink_ground();
            next++;
            s_link_done = next >= ntimes;
            if (s_warp_on) { warp_all(r); s_warp_done = 1; s_warp_t = t; }
            g_eax = eax0;
        }
        if (s_warp_done && t - s_warp_t <= 40.0) {   /* resets of any rider (mode 4) after the warp */
            static uint32_t prevmode[8];
            static int nres[8];
            uint32_t app = MEM32(GAME_PTR), lvl = MEM32(app + 0x72Cu), race = MEM32(lvl + 0x1Cu), nr = MEM32(race + 0x88u);
            for (uint32_t j = 0; j < nr && j < 8; j++) {
                uint32_t rj = MEM32(race + 0xC4u + 4u * j), m = rj >= 0x1000u ? MEM32(rj + 0x454u) : 0;
                if (m == 4 && prevmode[j] != 4) {
                    nres[j]++;
                    fprintf(stderr, "[S3LINK] reset: rider %u at +%.1f s (%d so far), at %.0f %.0f %.0f cm, surface %d\n", j,
                            t - s_warp_t, nres[j], MEMF(rj + 0x170u), MEMF(rj + 0x174u), MEMF(rj + 0x178u), (int)MEM32(rj + 0x2BCu));
                }
                prevmode[j] = m;
            }
        }
        if (s_warp_done && t - s_warp_t <= 15.0) {
            static double last;
            if (t - last >= 0.5) {
                static float px, py, pz;
                float x = MEMF(r + 0x170u), y = MEMF(r + 0x174u), z = MEMF(r + 0x178u);
                float v = sqrtf((x - px) * (x - px) + (y - py) * (y - py) + (z - pz) * (z - pz)) / 100.0f / (float)(t - last + 1e-9);
                px = x; py = y; pz = z; last = t;
                fprintf(stderr, "[S3LINK] rider 0 +%.1f s: at %.0f %.0f %.0f cm, surface %d, mode %d, %.0f m/s, wedge %.2f, hung %.2f%s\n",
                        t - s_warp_t, x, y, z, (int)MEM32(r + 0x2BCu), (int)MEM32(r + 0x454u), v,
                        MEMF(r + 0x314u), MEMF(r + 0x330u), near_m > 0.0f ? (dmin <= 0.0f ? ", over the section" : "") : "");
#ifdef _WIN32
                {   /* XBOX_S3LINK_SHOTS=<prefix>: the game's own screenshots 1, 3 and 6 s after each warp */
                    const char *pre = getenv("XBOX_S3LINK_SHOTS");
                    static int nwarp_seen = -1, taken;
                    static double warp_seen;
                    if (warp_seen != s_warp_t) { warp_seen = s_warp_t; nwarp_seen++; taken = 0; }
                    if (pre && pre[0] && taken < 3 && t - s_warp_t >= (taken == 0 ? 1.0 : taken == 1 ? 3.0 : 6.0)) {
                        wchar_t path[260];
                        _snwprintf(path, 260, L"%hswarp%d_%+.0fs.png", pre, nwarp_seen, t - s_warp_t);
                        path[259] = 0;
                        d3d8_RequestScreenshot(path);
                        taken++;
                    }
                }
#endif
                if (!s_surf_dumped) {     /* the level's surface records (0x64 bytes each) at [lvl+0x24]: 1 and 4 */
                    uint32_t app = MEM32(GAME_PTR), lvl = MEM32(app + 0x72Cu), tb = MEM32(lvl + 0x24u);
                    s_surf_dumped = 1;
                    for (int k = 0; tb >= 0x1000u && k < 18; k++) {
                        char b[400]; int o = 0;
                        for (int w = 0; w < 25; w++) o += snprintf(b + o, sizeof b - (size_t)o, " %g", MEMF(tb + 0x64u * (uint32_t)k + 4u * (uint32_t)w));
                        fprintf(stderr, "[S3LINK] surface %d:%s\n", k, b);
                    }
                }
            }
        }
    }
    if (s_render_next) s_render_next(); else sub_000AB610();
}

/* ---- AI paths: the section's AI path group 0 (AIPG) joins the course's path set ------------------
 * Computer riders re-pick the nearest AI path from the whole set (Rider_SelectAIPath 0x032420) and
 * AI_CheckStuck 0x047C90 resets a rider > 10 m off its path, so a section's ground needs its paths.
 * The section's .aip block 0 goes through the game's own loader (PathSet_LoadAIPaths 0x0BF6C0) into a
 * scratch set; the course set (0x1E3F38: +0 count, +4 array of 0x40) gets a new array of both. The old
 * array stays (riders' +0x55B4 and the start lanes +0x14[] are moved over; any other holder still sees
 * the same objects). XBOX_S3LINK_PATHS=0 leaves the paths out. */
void sub_000BF6C0(void);   /* PathSet_LoadAIPaths(src): thiscall, ret 4 */
#define PATHSET 0x001E3F38u
static void link_paths(void)
{
    const char *e = getenv("XBOX_S3LINK_PATHS");
    const uint8_t *g, *a;
    uint32_t gb, nbl, q, buf, scr, n0, a0, n1, a1, na, moved = 0;
    if ((e && e[0] == '0') || !s_b[B_AIPG].cnt) return;
    g = s_lk + s_b[B_AIPG].off; gb = *(const uint32_t *)g; a = g + 16;
    if (!(buf = take(gb)) || !(scr = take(0x30u))) { fprintf(stderr, "[S3LINK] paths: no room\n"); return; }
    memcpy((void *)XBOX_PTR(buf), a, gb); memset((void *)XBOX_PTR(scr), 0, 0x30u);
    nbl = *(const uint32_t *)(a + 4); q = 8;
    for (uint32_t k = 0; k < nbl && q + 8 <= gb; k++) {
        uint32_t ty = *(const uint32_t *)(a + q), sz = *(const uint32_t *)(a + q + 4);
        if (ty == 0) {
            uint32_t esp0 = g_esp, ebp0 = g_seh_ebp, eax0 = g_eax, ecx0 = g_ecx;
            PUSH32(g_esp, buf + q + 8u); PUSH32(g_esp, 0);
            g_ecx = scr; sub_000BF6C0();
            g_esp = esp0; g_seh_ebp = ebp0; g_eax = eax0; g_ecx = ecx0;
            break;
        }
        q += 8u + sz;
    }
    n0 = MEM32(PATHSET); a0 = MEM32(PATHSET + 4u); n1 = MEM32(scr); a1 = MEM32(scr + 4u);
    if (!n1 || !a1 || !(na = take((n0 + n1) * 0x40u))) { fprintf(stderr, "[S3LINK] paths: section paths not loaded (%u)\n", n1); return; }
    memcpy((void *)XBOX_PTR(na), (const void *)XBOX_PTR(a0), n0 * 0x40u);
    memcpy((void *)XBOX_PTR(na + n0 * 0x40u), (const void *)XBOX_PTR(a1), n1 * 0x40u);
    MEM32(PATHSET) = n0 + n1; MEM32(PATHSET + 4u) = na;
    for (uint32_t k = 0; k < 6; k++) {
        uint32_t l = MEM32(PATHSET + 0x14u + 4u * k);
        if (l >= a0 && l < a0 + n0 * 0x40u) { MEM32(PATHSET + 0x14u + 4u * k) = na + (l - a0); moved++; }
    }
    {
        uint32_t app = MEM32(GAME_PTR), lvl = MEM32(app + 0x72Cu), race = MEM32(lvl + 0x1Cu), nr = MEM32(race + 0x88u);
        for (uint32_t j = 0; j < nr && j < 8; j++) {
            uint32_t rj = MEM32(race + 0xC4u + 4u * j), l = rj >= 0x1000u ? MEM32(rj + 0x55B4u) : 0;
            if (l >= a0 && l < a0 + n0 * 0x40u) { MEM32(rj + 0x55B4u) = na + (l - a0); moved++; }
        }
    }
    fprintf(stderr, "[S3LINK] paths: %u of the section's AI paths joined the course's %u (%u pointers moved, %u bytes)\n",
            n1, n0, moved, gb + 0x30u + (n0 + n1) * 0x40u);
}

/* ---- Patch slots: the course loader's vertex buffer, refilled one patch at a time ------------- */
void sub_000F7C90(void);   /* course terrain: create the vertex buffer and fill it (ctx, count, patches, lm table):
                            * thiscall on the render object r, ret 16 */
static uint32_t s_ctx;

void hook_s3link_000F7C90(void);
void hook_s3link_000F7C90(void)
{
    const char *ph = getenv("XBOX_S3LINK_PACKHIDE");
    s_r = g_ecx;
    s_ctx = MEM32(g_esp + 4u);
    sub_000F7C90();
    {
        const char *tl = getenv("XBOX_S3LINK_TEXLOG");
        if (tl && tl[0] == '1' && MEM32(s_r + 0x9CC0u)) {
            uint32_t t30 = MEM32(s_r + 0x30u), pb = MEM32(s_r + 0x9CC0u), np = MEM32(s_r + 0x2Cu);
            char b[300]; int o = 0;
            for (int i = 0; i < 16 && t30; i++) o += snprintf(b + o, sizeof b - (size_t)o, " %u", MEM32(t30 + 4u * (uint32_t)i));
            fprintf(stderr, "[S3TEX] r %08X: +0x30 table %08X:%s\n", s_r, t30, b);
            for (uint32_t i = 0; i < np && i < 4000; i += 500)
                fprintf(stderr, "[S3TEX] patch %u: 1C0 %d 1C2 %d 1C4 %d 1C6 %d flags %03X\n", i, (int)SMEM16(pb + i * 720u + 0x1C0u),
                        (int)SMEM16(pb + i * 720u + 0x1C2u), (int)SMEM16(pb + i * 720u + 0x1C4u), (int)SMEM16(pb + i * 720u + 0x1C6u),
                        MEM32(pb + i * 720u + 0x2C8u));
        }
    }
    if (ph && ph[0]) {        /* the pack's own added floors (floors.hide): solid, not drawn */
        FILE *f = fopen(ph, "rb");
        uint32_t hd[4], vb, n = 0, *ix;
        if (!f) { fprintf(stderr, "[S3LINK] pack floors: cannot open %s\n", ph); return; }
        if (fread(hd, 4, 4, f) != 4 || memcmp(hd, "HIDE", 4) || !(ix = (uint32_t *)malloc(4u * hd[1] + 4u)) ||
            fread(ix, 4, hd[1], f) != hd[1]) { fclose(f); fprintf(stderr, "[S3LINK] pack floors: %s unreadable\n", ph); return; }
        fclose(f);
        s_k[0].base = MEM32(s_r + 0x9CC0u);   /* this load's patches (the loader runs once per course load) */
        memset(s_hidebits, 0, sizeof s_hidebits);
        vb = vb_base();
        for (uint32_t m = 0; vb && m < hd[1]; m++)
            if (ix[m] < MEM32(s_r + 0x2Cu)) { memset((void *)XBOX_PTR(vb + ix[m] * 0x340u), 0, 0x340u); hide_bit(ix[m], 1); n++; }
        free(ix);
        fprintf(stderr, "[S3LINK] pack floors: %u of %u kept solid but not drawn\n", n, hd[1]);
    }
}

/* The terrain vertex buffer's data. r+0x38 is its slot in ctx's vertex buffer table; the data pointer is
 * one of the slot's words (0x18FE44 + 48 slot + 16 k, as shadowvb.c reads them) or the Xbox resource's Data.
 * The right one is the one where refilling patch 0 gives the loader's bytes back. */
static uint32_t vb_base(void)
{
    static uint32_t found, found_r, found_base;
    uint32_t cand[5], slot, tmp;
    if (found && found_r == s_r && found_base == s_k[0].base) return found;
    found = 0; found_r = s_r; found_base = s_k[0].base;
    if (!s_r || !s_ctx || !s_k[0].base) return 0;
    slot = MEM32(s_r + 0x38u);
    for (int k = 0; k < 3; k++) cand[k] = MEM32(s_ctx + 0x18FE44u + 48u * slot + 16u * (uint32_t)k) | 0x80000000u;  /* physical -> arena */
    cand[3] = MEM32(s_ctx + 0x854C0u + 48u * slot + 4u) | 0x80000000u;
    cand[4] = MEM32(s_ctx + 0x854C0u + 48u * slot + 4u);
    if (!(tmp = take(0x340u))) return 0;
    s3fill_patch(s_r, s_k[0].base, tmp);
    for (int k = 0; k < 5 && !found; k++)
        if (cand[k] >= 0x80000000u && cand[k] < 0x88000000u &&
            !memcmp((const void *)XBOX_PTR(tmp), (const void *)XBOX_PTR(cand[k]), 0x340u)) found = cand[k];
    if (!found) fprintf(stderr, "[S3LINK] vertex buffer not found: slot %u, words %08X %08X %08X, resource %08X\n",
                        slot, cand[0], cand[1], cand[2], cand[4]);
    s_used -= 0x340u;
    return found;
}

/* Fill a few of the course's own patches into scratch and compare with what the loader wrote. */
static void fill_check(uint32_t npatch, uint32_t pbase)
{
    uint32_t base = vb_base(), tmp = take(0x340u), same = 0, tried = 0;
    if (!base || !tmp) { fprintf(stderr, "[S3LINK] fill check: no vertex buffer (r %08X ctx %08X)\n", s_r, s_ctx); return; }
    for (uint32_t i = 0; i < npatch; i += npatch / 9u + 1u) {
        memset((void *)XBOX_PTR(tmp), 0xCD, 0x340u);
        s3fill_patch(s_r, pbase + i * 0x2D0u, tmp);
        tried++;
        if (!memcmp((const void *)XBOX_PTR(tmp), (const void *)XBOX_PTR(base + i * 0x340u), 0x340u)) same++;
        else if (tried - same <= 2) {
            uint32_t k = 0;
            while (k < 0x340u && MEM8(tmp + k) == MEM8(base + i * 0x340u + k)) k++;
            fprintf(stderr, "[S3LINK] fill check: patch %u differs from byte 0x%X\n", i, k);
        }
    }
    s_used -= 0x340u;                       /* scratch given back */
    fprintf(stderr, "[S3LINK] fill check: vertex buffer at %08X; %u of %u patches refilled byte for byte\n", base, same, tried);
}

void sub_000FF260(void);   /* TerrainPatch_AddToDrawLists(patch, lods*, ...): thiscall renderer, ret 16 */
void (*drawdist_lookup(unsigned int xbox_va))(void);
static void (*s_next_FF260)(void) = sub_000FF260;
static void hook_s3link_000FF260(void)
{
    uint32_t patch = MEM32(g_esp + 4u), pb = s_r ? MEM32(s_r + 0x9CC0u) : 0u;
    if (pb && patch >= pb && (patch - pb) % 720u == 0u) {
        uint32_t i = (patch - pb) / 720u;
        if (i < 10000u && (s_hidebits[i >> 3] & (1u << (i & 7u)))) {
            static int logged;
            if (!logged++) fprintf(stderr, "[S3LINK] hidden floors kept off the draw lists too (first: patch %u)\n", i);
            g_esp += 4u + 16u;          /* ret 16, nothing listed */
            return;
        }
    }
    s_next_FF260();
}
void (*s3link_lookup(unsigned int xbox_va))(void)
{
    if (s_on < 0) init();
    if (s_on && xbox_va == 0x0013A910u) return hook_s3link_0013A910;
    if (s_on && xbox_va == 0x00034E80u) return hook_s3link_00034E80;
    if (s_on && xbox_va == 0x00048A50u) return hook_s3link_00048A50;
    if (s_on && xbox_va == 0x000F7C90u) return hook_s3link_000F7C90;
    if (s_on && xbox_va == 0x000FF260u) {          /* XBOX_S3LINK_HIDEDRAW=0: the old way (vertex data only) */
        const char *hd = getenv("XBOX_S3LINK_HIDEDRAW");
        if (!(hd && hd[0] == '0')) {
            void (*dd)(void) = drawdist_lookup(0x000FF260u);   /* drawdist's node guard keeps working: chained */
            if (dd) s_next_FF260 = dd;
            return hook_s3link_000FF260;
        }
    }
    if (s_on && xbox_va == 0x000AB610u && !s_render_resolving) {
        const char *f = getenv("XBOX_S3LINK_FILE"), *w = getenv("XBOX_S3LINK_WARP");
        if (s_warp_on < 0)
            s_warp_on = w && sscanf(w, "%f,%f,%f,%f", &s_warp[0], &s_warp[1], &s_warp[2], &s_warp[3]) >= 3;
        const char *gs = getenv("XBOX_S3LINK_GOSCRIPT");
        const char *zl = getenv("XBOX_S3LINK_ZLOG"), *tl = getenv("XBOX_S3LINK_TEXLOG");
        if ((f && f[0]) || s_warp_on || (gs && gs[0]) || (zl && zl[0] == '1') || (tl && tl[0] == '1')) return hook_s3link_render;
    }
    return 0;
}
