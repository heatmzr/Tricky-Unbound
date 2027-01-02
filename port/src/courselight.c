/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr
 *
 * courselight -- a course pack's own light (Tricky Unbound). A pack served by
 * AltTracks may carry light.txt next to its data folder; after the game's fog
 * and light setup (0x0FD3E0, docs/re/notes/trackinfo-sky.md) its values replace
 * the course's model light:
 *
 *   dir x y z        light / shadow direction, game frame, z down (0x1C0AA0);
 *                    keep z clearly negative, |z| >= |x|, |y|, or shadows stretch
 *   colour r g b     light colour as the shader gets it, after the game's x2 (0x1C0AC0)
 *   fill f           shadow strength, 0.5..0.8 on the disc (0x1C0954, c5.w); test 2026-12-31:
 *                    it does not lift faces turned from the light
 *   fog r g b        fog colour 0..255, current and target (gfx+0x15918, +0x15930)
 *   ground r g b     the terrain's stage-2 colour constant 0..255 (the game: 153 153 178 on
 *                    SSX 3 packs, which tints clamped snow lilac); a Windows D3D11 override
 *   clear r g b      the frame's clear colour 0..255 (gfx+0x44, +0x48, +0x4C as 0..1 floats,
 *                    SceneRenderer_RenderFrame 0x1060B7; the fog colour replaces it only in heavy
 *                    weather). It shows wherever no sky is drawn: Untracked's dome only reaches
 *                    19.7 degrees up, so above that the frame shows this colour.
 *
 * Not a fill light, tested 2026-12-31 on the camp: 0x1C0954 above, c5.xyz (0x1C0948..50, game
 * 1, 1, 0.2) and c10 (0x1C0AB0, game 1, 0, -1, 0: constants the ground shader uses; setting it
 * turned the snow grey). Faces turned from the light keep their brightness under all three.
 *
 * Lines may be left out; '#' starts a comment. No light.txt, another course,
 * or XBOX_COURSE_LIGHT=0: the game's own values stay. The light is read again
 * whenever the served pack changes.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "recomp/recomp_types.h"
#include "alttracks.h"
#include "courselight.h"

#define LIGHT_DIR    0x1C0AA0u
#define LIGHT_COLOUR 0x1C0AC0u
#define LIGHT_FILL   0x1C0954u

static int s_off = -1;
static char s_root[1100];
static struct { int dir, colour, fill, fog, clr, grd; float d[3], c[3], f; unsigned fg[3], cl[3], gr[3]; } s_l;
static int s_logged;
/* The game's own values, taken before our first write and put back when the menus or a course
 * without a pack load. The game sets the light and fog again at each level, but the clear colour (gfx+0x44..)
 * only once: left alone, a pack's clear colour stayed in the menus and the border until a restart. */
static struct { int saved; uint32_t gfx; float dir[3], col[3], fill, clr[3]; uint32_t fog[2]; } s_game;
static void save_game(uint32_t gfx)
{
    if (s_game.saved) return;
    for (int i = 0; i < 3; i++) { s_game.dir[i] = MEMF(LIGHT_DIR + 4u * i); s_game.col[i] = MEMF(LIGHT_COLOUR + 4u * i); }
    s_game.fill = MEMF(LIGHT_FILL);
    s_game.gfx = gfx >= 0x10000u ? gfx : 0u;
    if (s_game.gfx) {
        for (int i = 0; i < 3; i++) s_game.clr[i] = MEMF(gfx + 0x44u + 4u * i);
        s_game.fog[0] = MEM32(gfx + 0x15918u); s_game.fog[1] = MEM32(gfx + 0x15930u);
    }
    s_game.saved = 1;
}
static void restore_game(void)
{
    if (!s_game.saved) return;
    for (int i = 0; i < 3; i++) { MEMF(LIGHT_DIR + 4u * i) = s_game.dir[i]; MEMF(LIGHT_COLOUR + 4u * i) = s_game.col[i]; }
    MEMF(LIGHT_FILL) = s_game.fill;
    if (s_game.gfx) {
        for (int i = 0; i < 3; i++) MEMF(s_game.gfx + 0x44u + 4u * i) = s_game.clr[i];
        MEM32(s_game.gfx + 0x15918u) = s_game.fog[0]; MEM32(s_game.gfx + 0x15930u) = s_game.fog[1];
    }
    s_game.saved = 0;
    fprintf(stderr, "[COURSELIGHT] the game's own light, fog and clear colour put back\n");
}
static volatile int s_menus;      /* the menus' stage was opened last, not a course */
void nv2a_set_terrain_k0(uint32_t argb) __attribute__((weak));     /* nv2a_pgraph_d3d11.c */
static void set_ground(uint32_t argb) { if (nv2a_set_terrain_k0) nv2a_set_terrain_k0(argb); }

static void load(const char *root)
{
    char file[1200], line[256];
    FILE *fp;
    memset(&s_l, 0, sizeof s_l);
    set_ground(0);
    snprintf(s_root, sizeof s_root, "%s", root);
    snprintf(file, sizeof file, "%s/light.txt", root);
    if (!(fp = fopen(file, "r"))) return;
    while (fgets(line, sizeof line, fp)) {
        char *h = strchr(line, '#');
        if (h) *h = 0;
        if (sscanf(line, " dir %f %f %f", &s_l.d[0], &s_l.d[1], &s_l.d[2]) == 3) s_l.dir = 1;
        else if (sscanf(line, " colour %f %f %f", &s_l.c[0], &s_l.c[1], &s_l.c[2]) == 3) s_l.colour = 1;
        else if (sscanf(line, " fill %f", &s_l.f) == 1) s_l.fill = 1;
        else if (sscanf(line, " fog %u %u %u", &s_l.fg[0], &s_l.fg[1], &s_l.fg[2]) == 3) s_l.fog = 1;
        else if (sscanf(line, " ground %u %u %u", &s_l.gr[0], &s_l.gr[1], &s_l.gr[2]) == 3) s_l.grd = 1;
        else if (sscanf(line, " clear %u %u %u", &s_l.cl[0], &s_l.cl[1], &s_l.cl[2]) == 3) s_l.clr = 1;
    }
    fclose(fp);
    if (s_l.grd) {
        set_ground(0xFF000000u | (s_l.gr[0] & 255u) << 16 | (s_l.gr[1] & 255u) << 8 | (s_l.gr[2] & 255u));
        fprintf(stderr, "[COURSELIGHT] ground %u %u %u (terrain stage-2 constant)\n", s_l.gr[0], s_l.gr[1], s_l.gr[2]);
    }
    fprintf(stderr, "[COURSELIGHT] %s: dir %s (%g, %g, %g), colour %s (%g, %g, %g), fill %s %g\n", file,
            s_l.dir ? "set" : "kept", s_l.d[0], s_l.d[1], s_l.d[2], s_l.colour ? "set" : "kept",
            s_l.c[0], s_l.c[1], s_l.c[2], s_l.fill ? "set" : "kept", s_l.f);
}

/* Seen before the game reads the file (alttracks.c): leaving a pack's course, the game opens the
 * menus' stage, and its light and clear colour must not stay behind them. The next course's own
 * archive ends it; the light file is then read again. */
void courselight_file(const char *path)
{
    size_t n = strlen(path), i, m = 0;
    char e[24];
    for (i = n; i && path[i - 1] != '\\' && path[i - 1] != '/'; i--) m++;
    if (m < 5 || m >= sizeof e || i < 7) return;
    for (size_t k = 0; k <= m; k++) { char c = path[i + k]; e[k] = c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
    if (strcmp(e + m - 4, ".big") || (path[i - 2] != 's' && path[i - 2] != 'S') || (path[i - 7] != 'm' && path[i - 7] != 'M')) return;      /* models\\*.big */
    if (strcmp(e, "ssxfe.big")) { s_menus = 0; return; }
    s_menus = 1;
    if (s_root[0]) { s_root[0] = 0; set_ground(0); }
    restore_game();
}

void courselight_apply(uint32_t gfx)
{
    const char *root;
    if (s_off < 0) {
        const char *e = getenv("XBOX_COURSE_LIGHT");
        s_off = e && !strcmp(e, "0");
    }
    if (s_off || s_menus) return;
    if (!(root = alttracks_served_root())) { if (s_root[0]) { s_root[0] = 0; set_ground(0); } restore_game(); return; }
    if (strcmp(root, s_root)) { load(root); s_logged = 0; }
    if (!s_logged++) {          /* the game's own values before ours: c5 (0x1C0948..54), c10, c11 */
        if (gfx >= 0x10000u) fprintf(stderr, "[COURSELIGHT] game clear colour %g %g %g\n",
                MEMF(gfx + 0x44u), MEMF(gfx + 0x48u), MEMF(gfx + 0x4Cu));
        fprintf(stderr, "[COURSELIGHT] game values: c5 %g %g %g %g, c11 %g %g %g %g\n",
                MEMF(0x1C0948u), MEMF(0x1C094Cu), MEMF(0x1C0950u), MEMF(0x1C0954u),
                MEMF(LIGHT_COLOUR), MEMF(LIGHT_COLOUR + 4u), MEMF(LIGHT_COLOUR + 8u), MEMF(LIGHT_COLOUR + 12u));
    }
    if (s_l.dir || s_l.colour || s_l.fill || s_l.clr || s_l.fog) save_game(gfx);
    if (s_l.dir) for (int i = 0; i < 3; i++) MEMF(LIGHT_DIR + 4u * i) = s_l.d[i];
    if (s_l.colour) for (int i = 0; i < 3; i++) MEMF(LIGHT_COLOUR + 4u * i) = s_l.c[i];
    if (s_l.fill) MEMF(LIGHT_FILL) = s_l.f;
    if (s_l.clr && gfx >= 0x10000u)
        for (int i = 0; i < 3; i++) MEMF(gfx + 0x44u + 4u * i) = (float)(s_l.cl[i] & 255u) / 255.0f;
    if (s_l.fog && gfx >= 0x10000u) {
        uint32_t argb = 0xFF000000u | (s_l.fg[0] & 255u) << 16 | (s_l.fg[1] & 255u) << 8 | (s_l.fg[2] & 255u);
        MEM32(gfx + 0x15918u) = argb; MEM32(gfx + 0x15930u) = argb;
    }
}
