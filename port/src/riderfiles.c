/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr
 *
 * riderfiles.c -- custom rider models and textures from a folder (riderfiles.h).
 *
 * Off by default, and then nothing is hooked. With XBOX_RIDER_FILES=<folder>
 * (or =1 for <game folder>\riders), a rider file the game opens from its
 * data\char\ tree, e.g.
 *
 *     data\char\mdlxbx.big      (the rider models, one .mxf each)
 *     data\char\texxbx.big      (their textures)
 *
 * is served from <folder>\data\char\... when that file exists there, and from
 * the disc otherwise. Only data\char\ is looked at: courses, menus and sounds
 * always come from the disc (or AltTracks). The replacement archives are made
 * on the player's own machine from their own disc by port/tools (mxf.py,
 * rider_designs.py); nothing of the game is shipped. Textures alone are
 * simpler as designs (nv2a_designs.c); this is for changed meshes.
 * See docs/characters/PLAN.md.
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
#endif
#include "xbox_file_hook.h"
#include "riderfiles.h"

static char s_root[1024];
static char s_second[1024];          /* guestrider.c: looked in when s_root has no such file */

static void *(*s_models)(uint32_t *out_size);        /* casts.c: puts the second folder's model archive together itself */
void riderfiles_set_models(void *(*fn)(uint32_t *out_size)) { s_models = fn; }

/* "D:\data\char\mdlxbx.big" -> "<root>/data/char/mdlxbx.big"; 0 for any other tree */
static int path_in(const char *root, const char *xbox_path, char *out, size_t cap)
{
    const char *p = strstr(xbox_path, ":\\");
    size_t n, i;
    if (!root[0]) return 0;
    p = p ? p + 2 : xbox_path;
    while (*p == '\\' || *p == '/') p++;
    for (i = 0; i < 10; i++) {                        /* "data\char\" */
        char c = p[i] == '/' ? '\\' : (char)tolower((unsigned char)p[i]);
        if (c != "data\\char\\"[i]) return 0;
    }
    if (strstr(p, "..")) return 0;
    n = (size_t)snprintf(out, cap, "%s/", root);
    if (n >= cap || n + strlen(p) + 1 > cap) return 0;
    for (i = 0; p[i]; i++) out[n + i] = p[i] == '\\' ? '/' : (char)tolower((unsigned char)p[i]);
    out[n + i] = 0;
    return 1;
}

static int is_file(const char *p)
{
    FILE *f = fopen(p, "rb");
    if (f) fclose(f);
    return f != NULL;
}

static int host_path(const char *xbox_path, char *out, size_t cap)
{
    if (path_in(s_root, xbox_path, out, cap) && (!s_second[0] || is_file(out))) return 1;
    return path_in(s_second, xbox_path, out, cap);
}

static int match(const char *xbox_path)
{
    char p[1200];
    FILE *f;
    if (!host_path(xbox_path, p, sizeof p) || !(f = fopen(p, "rb"))) return 0;
    fclose(f);
    return 1;
}

static void *rewrite(const char *xbox_path, const void *data, uint32_t size, uint32_t *out_size)
{
    char p[1200];
    FILE *f;
    long n;
    void *buf = NULL;
    (void)data; (void)size;
    if (!host_path(xbox_path, p, sizeof p)) return NULL;
    if (s_models && !strncmp(p, s_second, strlen(s_second)) && strlen(p) > 11 && !strcmp(p + strlen(p) - 11, "/mdlxbx.big") && (buf = s_models(out_size))) return buf;
    if (!(f = fopen(p, "rb"))) return NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 0 && n < (64L << 20) && fseek(f, 0, SEEK_SET) == 0 &&
        (buf = malloc((size_t)n)) != NULL && fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf); buf = NULL;
    }
    fclose(f);
    if (buf) {
        *out_size = (uint32_t)n;
        printf("RiderFiles: %s served from %s (%ld bytes)\n", xbox_path, p, n);
    }
    return buf;
}

/* customlook.c: rider files from <root>/data/char from now on ("" = the disc's
 * again). Takes effect at the next open of a rider file (the next race or
 * rider screen). Installs the file hook the first time it is asked. */
static void hook_files(void)
{
    static int hooked;
    if (!hooked) {
        hooked = 1;
        xbox_file_add_hook_large(match, rewrite);
    }
}

void riderfiles_set_root(const char *root)
{
    size_t i;
    char tmp[sizeof s_root];
    snprintf(tmp, sizeof tmp, "%s", root ? root : "");
    memcpy(s_root, tmp, sizeof s_root);
    for (i = 0; s_root[i]; i++) if (s_root[i] == '\\') s_root[i] = '/';
    while (i > 1 && s_root[i - 1] == '/') s_root[--i] = 0;
    if (s_root[0]) hook_files();
    if (s_root[0]) printf("RiderFiles: rider files from %s/data/char\n", s_root);
    else printf("RiderFiles: rider files from the disc\n");
}

/* guestrider.c: a second folder, for the files the first has not */
void riderfiles_set_second(const char *root)
{
    size_t i;
    snprintf(s_second, sizeof s_second, "%s", root ? root : "");
    for (i = 0; s_second[i]; i++) if (s_second[i] == '\\') s_second[i] = '/';
    while (i > 1 && s_second[i - 1] == '/') s_second[--i] = 0;
    if (s_second[0]) hook_files();
}

/* 1 while the second folder's model and picture archives are the ones served */
int riderfiles_second_ok(void)
{
    char p[1200];
    if (!s_second[0]) return 0;
    if (path_in(s_root, "data\\char\\mdlxbx.big", p, sizeof p) && is_file(p)) return 0;
    if (path_in(s_root, "data\\char\\texxbx.big", p, sizeof p) && is_file(p)) return 0;
    return 1;
}

void riderfiles_init(void)
{
    const char *e = getenv("XBOX_RIDER_FILES");
    size_t i;
    if (!e || !e[0] || !strcmp(e, "0") || !strcmp(e, "off") || !strcmp(e, "OFF")) return;
    if (!strcmp(e, "1")) {
#ifdef _WIN32
        char exe[MAX_PATH], *slash;
        DWORD n = GetModuleFileNameA(NULL, exe, (DWORD)sizeof exe);
        if (!n || n >= sizeof exe) return;
        slash = strrchr(exe, '\\');
        if (slash) *slash = 0;
        snprintf(s_root, sizeof s_root, "%s/riders", exe);
#else
        snprintf(s_root, sizeof s_root, "riders");
#endif
    } else {
        snprintf(s_root, sizeof s_root, "%s", e);
    }
    (void)i;
    riderfiles_set_root(s_root);
}
