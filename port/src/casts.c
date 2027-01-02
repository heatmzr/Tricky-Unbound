/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr
 *
 * casts.c -- several casts of characters in the rider select, one page each.
 *
 * Off unless the guest folder (XBOX_GUEST_RIDER, guestrider.c) has a cast.txt; XBOX_CASTS=0 turns it off
 * with one. Everything in the folder is made by the player on their own machine; nothing is shipped. cast.txt:
 *
 *     page My riders              a new page, its name in the screen's title
 *     0 guest                     place 0 (Eddie) is the guest of guestrider.c, with all he has
 *     1 ann Ann                   place 1 (Kaori) is "Ann": files <id>_body.mxf, <id>_head.mxf, <id>_suit.xsh,
 *                                 <id>_boot.xsh, <id>_face.xsh, <id>_helm.xsh in the folder's archives,
 *                                 her size in <folder>/<id>/size.txt
 *
 *     outfit ann Winter           names the outfit of the character above, or (another id) is one more: files of its own as a
 *     outfit anntwo Summer        character has, boards and poster are the character's. The seven places of the game's outfit
 *                                 menu show them in turn; the game only changes pictures there, so the figure is loaded anew.
 *
 * The first page is always the game's own twelve. LT and RT turn the pages: the game's lists get those two
 * buttons and ignore them (docs/re/notes/venue-carousel.md, 1.4). A character stands in for the rider whose
 * place they take: stats and riding moves stay that rider's; the look, and with files for them the boards, voice and
 * select-screen moves, are the character's. The game finds
 * models and pictures through tables of names, one row per rider (docs/re/notes/characters.md), so a rider's
 * rows are pointed at the character's names and back. All riders have the same bones at rest, and every
 * character's file is built in Eddie's frame, so his mesh names go with it.
 *
 * The posters behind the riders: <folder>/data/models/ssxfe.big (the menu's stage with more pictures at its end) is
 * served instead of the disc's, and <folder>/posters.txt holds the number of the first new one: per page and place a dim
 * and a lit picture. The stage's twelve pairs {2, dim, lit} are pointed at them and back.
 *
 * Who races: the players' choice, and the rivals from the same page. XBOX_CAST_RIVALS=0: rivals are the game's own.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "recomp/recomp_types.h"
#include "guestrider.h"
#include "riderfiles.h"
#include "xbox_file_hook.h"
#include "casts.h"
#include "castvoice.h"

uint32_t xbox_HeapAllocVirtual(uint32_t size, uint32_t alignment);
void filmcap_mark(void);                            /* tests: the film's list notes this moment */
void xinput_hle_autopress_mark(void);               /* tests: scripted keys can count from here */

#define APP         0x001E3C7Cu
#define SLOT_MAP    0x001B8D14u                     /* stage spot -> rider */
#define REC_NAME(r) (0x001B53F4u + 0x38u * (r))
#define OUTFIT(r,o) (0x001E0E68u + 16u * (7u * (r) + (o)))
#define BODY(r)     (0x001C1240u + 4u * (r))
#define HEAD(r)     (0x001C1274u + 4u * (r))
#define SUIT(i)     (0x001C12A8u + 8u * (i))        /* suit, boot */
#define FACE(i)     (0x001C1560u + 8u * (i))        /* head, helm */
#define BODY_MESHES 0x001C0B90u                     /* 12 words a rider */
#define HEAD_MESHES 0x001C0E00u                     /* 20 */
#define VT_CHARSEL  0x001985D0u
#define T_BODY 0u                                   /* a character's texts, 0x30 apart in the game's memory */
#define T_HEAD 1u
#define T_SUIT 2u
#define T_BOOT 3u
#define T_FACE 4u
#define T_HELM 5u
#define T_NAME 6u
#define T_BORD 7u                                   /* up to four boards: pictures, names */
#define T_BNAME 11u
#define T_ONAME 15u                                 /* the outfit's name */
#define T_ALL  16u
#define BOARDS(r)   (0x001E0C28u + 48u * (r))       /* [board] -> picture */
#define BOARD_PIC(i) (0x001C15D0u + 4u * (i))
#define OUTFIT_NAME(r,o) (0x001B61D0u + 8u * (7u * (r) + (o)))   /* name, price */
#define BOARD_NAME(r,i) (0x001B5690u + 20u * (12u * (r) + (i)))

static int s_on, s_pages = 1, s_page, s_n, s_rivals = 1;
static char s_title[8][32];
static struct { uint32_t text, poster, boards; int guest, num, base, outs; uint8_t out[7]; uint8_t *file[2]; uint32_t size[2]; } s_who[CASTS_MAX + 1];         /* from 1; 0 = the game's own rider */
static uint8_t s_at[8][12];                         /* [page][rider] -> s_who */
static uint8_t s_look[12], s_shown[12];             /* [rider]: whose names are in the tables, who stands on the stage */
static int8_t s_busy[12];
static int s_pin[4] = { -1, -1, -1, -1 };           /* per player: the rider's place they chose */
static uint32_t s_wait;
static uint8_t *s_big;                              /* the folder's model archive: the disc's and the guest's */
static uint32_t s_big_n;
static uint32_t s_poster, s_stage, s_table, s_book[12];      /* first new picture; the stage in memory, its pairs */
static char s_folder[1024];
static int s_one = -1;                              /* >= 0: only this rider's files are wanted */
static struct { int ok; uint32_t name, body, head, suit[7][2], face[2], bm[12], hm[20], fi, brow[12], bname[12], bpic[4], oname[7]; } s_own[12];

int casts_on(void) { return s_on; }
int casts_size_of(uint32_t rider) { return !s_on || rider > 11u || !s_look[rider] ? -1 : s_who[s_look[rider]].guest ? 0 : s_who[s_look[rider]].num ? s_who[s_look[rider]].num : -1; }
int casts_voice_of(uint32_t rider) { return s_on && rider < 12u && s_look[rider] ? s_who[s_look[rider]].base : 0; }     /* in every outfit the same voice */

static uint8_t *whole(const char *path, uint32_t *n)
{
    FILE *f = fopen(path, "rb");
    uint8_t *b = NULL;
    long l;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (l = ftell(f)) > 0 && l < (16L << 20) && fseek(f, 0, SEEK_SET) == 0 && (b = malloc((size_t)l))) {
        if (fread(b, 1, (size_t)l, f) != (size_t)l) { free(b); b = NULL; }
        *n = (uint32_t)l;
    }
    fclose(f);
    return b;
}

/* The model archive (C0FB: 3-byte offsets and sizes, big-endian). The one opened at the start is kept open for every
 * race, so it has everybody. One opened to load a single figure anew is read into memory whole (13 MB of it froze the
 * game), so it gets that rider's files only. The menu reads its own into memory too: those who may stand there now. */
#define MAX_PARTS 160u
static struct part { char name[48]; const uint8_t *data; uint32_t size; } s_part[MAX_PARTS];

static uint32_t be3(const uint8_t *p) { return (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2]; }
static void put3(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 16); p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)v; }

static int here(uint32_t who)                       /* may stand on the stage as things are */
{
    uint32_t r;
    for (r = 0; r < 12u; r++) if (s_look[r] && (s_look[r] == who || s_who[s_look[r]].base == (int)who)) return 1;
    for (r = 0; r < 12u; r++) if (s_at[s_page][r] == who) return 1;
    return 0;
}

static void *models(uint32_t *out_size)
{
    static int s_opened;                            /* the first is the one kept for the races */
    int all = s_one < 0 && !s_opened;
    uint32_t n = 0, i, k, r, at, o, head = 6, count = (uint32_t)s_big[4] << 8 | s_big[5];
    uint8_t *b, *t;
    for (i = 0, o = 6; i < count && o + 7u < s_big_n && n < MAX_PARTS; i++) {
        const char *name = (const char *)s_big + o + 6;
        uint32_t a = be3(s_big + o), l = be3(s_big + o + 3), len = (uint32_t)strnlen(name, s_big_n - o - 6u);
        int want = s_one < 0 || (s_one == 0 && guestrider_own_file(name));
        if (len > 46u || a + l > s_big_n || o + 7u + len > s_big_n) return NULL;
        for (r = 0; r < 12u; r++)                   /* a rider's own files: only while he stands there himself */
            for (k = 0; k < 2u && s_own[r].ok; k++) {
                const char *own = (const char *)XBOX_PTR(k ? s_own[r].head : s_own[r].body);
                if (!strcmp(own + (own[0] == '|'), name)) want = all || (s_one < 0 ? !s_look[r] || !s_at[s_page][r] : s_one == (int)r && !s_look[r]);
            }
        if (want) { memcpy(s_part[n].name, name, len + 1u); s_part[n].data = s_big + a; s_part[n++].size = l; }
        o += 7u + len;
    }
    for (i = 1; i <= (uint32_t)s_n; i++)
        for (k = 0; k < 2u && n < MAX_PARTS; k++)
            if (!s_who[i].guest && (all || (s_one < 0 ? here(i) : s_look[s_one] == i))) {
                snprintf(s_part[n].name, sizeof s_part[n].name, "%s", (const char *)XBOX_PTR(s_who[i].text + 0x30u * k) + 1);
                s_part[n].data = s_who[i].file[k]; s_part[n++].size = s_who[i].size[k];
            }
    for (i = 0; i < n; i++) head += 7u + (uint32_t)strlen(s_part[i].name);
    for (i = 0, at = (head + 127u) & ~127u; i < n; i++) at += (s_part[i].size + 127u) & ~127u;
    s_opened = 1;
    if (!n || at >= 1u << 24 || !(b = calloc(1, at))) return NULL;
    *out_size = at;
    b[0] = 0xC0; b[1] = 0xFB; b[2] = (uint8_t)((head - 4u) >> 8); b[3] = (uint8_t)(head - 4u); b[5] = (uint8_t)n;
    for (i = 0, t = b + 6, at = (head + 127u) & ~127u; i < n; i++) {
        put3(t, at); put3(t + 3, s_part[i].size); strcpy((char *)t + 6, s_part[i].name);
        t += 7u + strlen(s_part[i].name);
        memcpy(b + at, s_part[i].data, s_part[i].size);
        at += (s_part[i].size + 127u) & ~127u;
    }
    printf("Casts: archive of %u models, %u KB\n", n, at >> 10); fflush(stdout);
    return b;
}

static int stage_match(const char *path)
{
    static const char k_end[] = "data\\models\\ssxfe.big";
    size_t n = strlen(path), m = sizeof k_end - 1u, i;
    if (n < m) return 0;
    for (i = 0; i < m; i++) {
        char c = path[n - m + i];
        if ((c == '/' ? '\\' : c >= 'A' && c <= 'Z' ? c + 32 : c) != k_end[i]) return 0;
    }
    return 1;
}
static void *stage_file(const char *path, const void *data, uint32_t size, uint32_t *out_size)
{
    char p[1200];
    void *b;
    (void)path; (void)data; (void)size;
    snprintf(p, sizeof p, "%s/data/models/ssxfe.big", s_folder);
    if ((b = whole(p, out_size))) { printf("Casts: the stage with %s/data/models/ssxfe.big\n", s_folder); fflush(stdout); }
    return b;
}

static int guest_at(uint32_t p) { return (p >= 0x10000u && p < 0x08000000u) || (p >= 0x80010000u && p < 0x88000000u); }

static void posters(void)                           /* every frame: the pairs follow the looks */
{
    static const uint8_t k_own[12][2] = { {71,72}, {61,62}, {79,80}, {57,58}, {63,64}, {65,66}, {81,82}, {74,73}, {67,68}, {77,78}, {69,70}, {75,76} };
    uint32_t i, r, p, at, n, books, a, d;
    if (!s_poster) return;
    if (!s_stage || MEM32(s_stage) != 0x021E1800u || MEM32(s_book[0]) != 2u) {
        s_stage = 0;
        for (i = 0; i < 0x400u; i += 4) {           /* the level (.xbd) of the game's world */
            p = MEM32(0x001FAF88u + i);
            if (!(p & 3u) && guest_at(p) && MEM32(p) == 0x021E1800u) break;
        }
        if (i == 0x400u) return;
        at = p + 1071960u; books = MEM32(p + 0x30u);
        if (MEM32(p + 0x78u) != at + p) return;     /* the game adds the file's place to this one twice */
        if (!guest_at(at) || books != 25u || MEM32(p + 0x3Cu) != s_poster + 24u * (uint32_t)(s_pages - 1)) return;
        memset(s_book, 0, sizeof s_book);
        s_table = at;
        d = MEM32(at + 4u) - 9u;                    /* the game numbers the pictures on from those it had before: 9 is the first in the file */
        for (i = 0; i < books; i++, at += 4u + 4u * n) {
            if ((n = MEM32(at)) > 16u) return;
            for (r = 0; r < 12u; r++) if (n == 2u && MEM32(at + 4u) == d + k_own[r][0]) s_book[r] = at;
        }
        for (r = 0; r < 12u; r++) if (!s_book[r]) return;
        s_stage = p;
        printf("Casts: posters at %08X, pictures from %u\n", s_book[0], d); fflush(stdout);
    }
    d = MEM32(s_table + 4u) - 9u;
    for (r = 0; r < 12u; r++) {
        a = s_look[r] ? s_who[s_look[r]].poster : 0;
        MEM32(s_book[r] + 4u) = d + (a ? a : k_own[r][0]);
        MEM32(s_book[r] + 8u) = d + (a ? a + 1u : k_own[r][1]);
    }
}

static uint32_t text(int who, uint32_t k) { return s_who[who].text + 0x30u * k; }

void casts_load(const char *folder)
{
    char p[1200], line[128], id[16], name[24];
    const char *e = getenv("XBOX_CASTS");
    static const char *k_end[6] = { "body.mxf", "head.mxf", "suit.xsh", "boot.xsh", "face.xsh", "helm.xsh" };
    FILE *f, *g;
    unsigned r;
    int i, page = 0, last = 0, outfit;
    if (e && e[0] == '0') return;
    snprintf(p, sizeof p, "%s/cast.txt", folder);
    if (!(f = fopen(p, "r"))) return;
    snprintf(s_folder, sizeof s_folder, "%s", folder);
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "page ", 5) && s_pages < 8) { page = s_pages++; snprintf(s_title[page], sizeof s_title[page], "%s", line + 5); last = 0; continue; }
        outfit = !strncmp(line, "outfit ", 7);
        if (outfit) {
            if (!last || s_who[last].outs > 6 || s_n >= CASTS_MAX || sscanf(line + 7, "%15s %23[^\r\n]", id, name) != 2 || strlen(id) > 12) continue;
            snprintf(p, sizeof p, "|data/char/%s_body.mxf", id);
            if (!strcmp(p, (const char *)XBOX_PTR(s_who[last].text))) { snprintf((char *)XBOX_PTR(s_who[last].text + 0x30u * T_ONAME), 0x30, "%s", name); continue; }
            r = 0;
        } else {
        last = 0;
        if (!page || sscanf(line, "%u %15s", &r, id) != 2 || r > 11u || s_n >= CASTS_MAX) continue;
        if (!strcmp(id, "guest")) { if (r == 0) { s_who[++s_n].guest = 1; s_at[page][0] = (uint8_t)s_n; castvoice_pick(folder, s_n); } continue; }
        if (sscanf(line, "%*u %*s %23[^\r\n]", name) != 1 || strlen(id) > 12) continue;
        }
        for (i = 0; i < 2; i++) {
            snprintf(p, sizeof p, "%s/%s/%s.rp", folder, id, i ? "head" : "body");
            s_who[s_n + 1].file[i] = whole(p, &s_who[s_n + 1].size[i]);
        }
        if (!s_who[s_n + 1].file[0] || !s_who[s_n + 1].file[1]) { printf("Casts: %s has no model files\n", id); continue; }
        if (!(s_who[s_n + 1].text = xbox_HeapAllocVirtual(0x30u * T_ALL, 0x10u))) break;
        s_n++;
        for (i = 0; i < 6; i++) snprintf((char *)XBOX_PTR(s_who[s_n].text + 0x30u * (uint32_t)i), 0x30, "|data/char/%s_%s", id, k_end[i]);
        snprintf((char *)XBOX_PTR(s_who[s_n].text + 0x30u * T_NAME), 0x30, "%s", outfit ? (const char *)XBOX_PTR(s_who[last].text + 0x30u * T_NAME) : name);
        snprintf((char *)XBOX_PTR(s_who[s_n].text + 0x30u * T_ONAME), 0x30, "%s", name);
        if (outfit) { s_who[s_n].base = last; s_who[last].out[s_who[last].outs++] = (uint8_t)s_n; }
        else { s_at[page][r] = (uint8_t)s_n; s_who[s_n].base = last = s_n; s_who[s_n].out[s_who[s_n].outs++] = (uint8_t)s_n; }
        snprintf(p, sizeof p, "%s/%s", folder, id);
        if (!outfit) { castvoice_load(p, s_n, r); castvoice_pick(p, s_n); }
        i = guestrider_last_size();
        guestrider_add_size(p);
        if (guestrider_last_size() > i) {
            s_who[s_n].num = guestrider_last_size();
            s_who[s_n].boards = (uint32_t)guestrider_add_boards(p);
            strncat(p, "/boards.txt", sizeof p - strlen(p) - 1);
            for (i = 0; i < (int)s_who[s_n].boards; i++) {
                snprintf((char *)XBOX_PTR(text(s_n, T_BORD + (uint32_t)i)), 0x30, "%.*s_bord%d.xsh", (int)strcspn((const char *)XBOX_PTR(s_who[s_who[s_n].base].text), "_"), (const char *)XBOX_PTR(s_who[s_who[s_n].base].text), i);
                snprintf((char *)XBOX_PTR(text(s_n, T_BNAME + (uint32_t)i)), 0x30, "Board %d", i + 1);
            }
            if ((g = fopen(p, "r"))) {
                for (i = 0; i < (int)s_who[s_n].boards && fgets(name, sizeof name, g); i++) { name[strcspn(name, "\r\n")] = 0; snprintf((char *)XBOX_PTR(text(s_n, T_BNAME + (uint32_t)i)), 0x30, "%s", name); }
                fclose(g);
            }
        }
    }
    fclose(f);
    snprintf(p, sizeof p, "%s/data/char/mdlxbx.big", folder);
    if (!s_n || !(s_big = whole(p, &s_big_n)) || s_big_n < 16u || s_big[0] != 0xC0 || s_big[1] != 0xFB) return;
    riderfiles_set_models(models);
    if (getenv("XBOX_CAST_RIVALS")) s_rivals = getenv("XBOX_CAST_RIVALS")[0] != '0';
    snprintf(p, sizeof p, "%s/posters.txt", folder);
    if ((f = fopen(p, "r"))) {
        if (fscanf(f, "%u", &r) == 1 && r == 131u) {
            s_poster = r;
            for (page = 1; page < s_pages; page++) for (r = 0; r < 12u; r++) if (s_at[page][r]) s_who[s_at[page][r]].poster = s_poster + 24u * (uint32_t)(page - 1) + 2u * r;
            xbox_file_add_hook_large(stage_match, stage_file);
        }
        fclose(f);
    }
    for (i = 1; i <= s_n; i++) if (s_who[i].base) s_who[i].poster = s_who[s_who[i].base].poster;
    s_on = 1;
    printf("Casts: %d characters on %d more pages\n", s_n, s_pages - 1); fflush(stdout);
}

static void look(uint32_t r, int who)               /* rider r's names become this character's; 0 = his own again */
{
    uint32_t o, k, g = who ? s_who[who].text : 0;
    int was = s_look[r];
    if (was == who) return;
    if (!s_own[r].ok) {                             /* once, while nothing of ours is in the tables */
        s_own[r].ok = 1;
        s_own[r].name = MEM32(REC_NAME(r)); s_own[r].body = MEM32(BODY(r)); s_own[r].head = MEM32(HEAD(r));
        s_own[r].fi = MEM32(OUTFIT(r, 0u) + 4u);
        for (k = 0; k < 2u; k++) s_own[r].face[k] = MEM32(FACE(s_own[r].fi) + 4u * k);
        for (o = 0; o < 7u; o++) for (k = 0; k < 2u; k++) s_own[r].suit[o][k] = MEM32(SUIT(MEM32(OUTFIT(r, o))) + 4u * k);
        for (k = 0; k < 12u; k++) s_own[r].bm[k] = MEM32(BODY_MESHES + 48u * r + 4u * k);
        for (k = 0; k < 20u; k++) s_own[r].hm[k] = MEM32(HEAD_MESHES + 80u * r + 4u * k);
        for (k = 0; k < 12u; k++) { s_own[r].brow[k] = MEM32(BOARDS(r) + 4u * k); s_own[r].bname[k] = MEM32(BOARD_NAME(r, k)); }
        for (o = 0; o < 7u; o++) s_own[r].oname[o] = MEM32(OUTFIT_NAME(r, o));
        for (k = 0; k < 4u; k++) s_own[r].bpic[k] = MEM32(BOARD_PIC(12u * r + k));
    }
    if (was && s_who[was].guest) guestrider_look(0);
    if (who && s_who[who].guest) { s_look[r] = guestrider_look(1) ? (uint8_t)who : 0; return; }
    MEM32(REC_NAME(r)) = g ? text(who, T_NAME) : s_own[r].name;
    MEM32(BODY(r)) = g ? text(who, T_BODY) : s_own[r].body;
    MEM32(HEAD(r)) = g ? text(who, T_HEAD) : s_own[r].head;
    for (k = 0; k < 2u; k++) MEM32(FACE(s_own[r].fi) + 4u * k) = g ? text(who, T_FACE + k) : s_own[r].face[k];
    for (o = 0; o < 7u; o++) for (k = 0; k < 2u; k++) MEM32(SUIT(MEM32(OUTFIT(r, o))) + 4u * k) = g ? text(who, T_SUIT + k) : s_own[r].suit[o][k];
    for (k = 0; k < 12u; k++) MEM32(BODY_MESHES + 48u * r + 4u * k) = g ? MEM32(BODY_MESHES + 4u * k) : s_own[r].bm[k];     /* Eddie's row never changes */
    for (k = 0; k < 20u; k++) MEM32(HEAD_MESHES + 80u * r + 4u * k) = g ? MEM32(HEAD_MESHES + 4u * k) : s_own[r].hm[k];
    k = g ? (uint32_t)s_who[s_who[who].base].outs : 0;
    for (o = 0; o < 7u; o++) MEM32(OUTFIT_NAME(r, o)) = k > 1u ? text(s_who[s_who[who].base].out[o % k], T_ONAME) : s_own[r].oname[o];
    o = g ? s_who[who].boards : 0;                  /* the twelve places of the board menu show their boards in turn */
    for (k = 0; k < 12u; k++) {
        MEM32(BOARDS(r) + 4u * k) = o ? 12u * r + k % o : s_own[r].brow[k];
        MEM32(BOARD_NAME(r, k)) = o ? text(who, T_BNAME + k % o) : s_own[r].bname[k];
    }
    for (k = 0; k < 4u; k++) MEM32(BOARD_PIC(12u * r + k)) = k < o ? text(who, T_BORD + k) : s_own[r].bpic[k];
    s_look[r] = (uint8_t)who;
}

void casts_board(uint32_t desc)                     /* +0x50 the rider, +0x60 the board's picture */
{
    uint32_t r, k;
    if (desc < 0x1000u || (r = MEM32(desc + 0x50u)) > 11u || !s_look[r] || s_who[s_look[r]].guest) return;
    if ((k = MEM32(desc + 0x60u) - 12u * r) < s_who[s_look[r]].boards) guestrider_board(s_who[s_look[r]].num, k);
}

static int tables_ok(void)                          /* the version of the game these addresses are for */
{
    uint32_t r, o, v;
    if (!guestrider_files_ok()) return 0;
    for (r = 0; r < 12u; r++) {
        if ((v = MEM32(REC_NAME(r))) < 0x10000u || MEM32(BODY(r)) < 0x10000u || MEM32(OUTFIT(r, 0u) + 4u) > 13u || MEM8(SLOT_MAP + r) > 11u) return 0;
        for (o = 0; o < 7u; o++) if (MEM32(OUTFIT(r, o)) > 86u) return 0;
    }
    return 1;
}

static uint32_t mgr(void) { return MEM32(MEM32(APP) + 0x730u); }

static void labels(uint32_t s)                      /* the names on the list, and the page's in the title */
{
    uint32_t list = MEM32(s + 0x34u), k, a[1], r;
    int n;
    if (list < 0x1000u) return;
    for (k = MEM32(list + 0x108u), n = 0; k >= 0x1000u && n < 12; k = MEM32(k + 0xCu), n++) {
        if (MEM32(k + 4u) > 11u) continue;
        r = MEM8(SLOT_MAP + MEM32(k + 4u));
        a[0] = MEM32(REC_NAME(r));
        guestrider_vcall(k, 0xA8u, 1, a);           /* SetTextLiteral */
    }
}

static void turn(uint32_t s, int page)
{
    uint32_t r;
    int p, held;
    s_page = page;
    for (r = 0; r < 12u; r++) {
        for (p = 0, held = 0; p < 4; p++) held |= s_pin[p] == (int)r;
        if (!held) look(r, s_at[page][r]);
    }
    labels(s);
    s_wait = 0;
    printf("Casts: page %d %s\n", page, page ? s_title[page] : "(the game's own)"); fflush(stdout);
}

static int player(uint32_t s) { int p = (int8_t)MEM8(s + 0x27u); return p >= 0 && p < 4 ? p : 0; }

void casts_build(uint32_t s)
{
    static int ok = -1;
    if (ok < 0 && !(ok = tables_ok())) printf("Casts: the rider tables are not as expected, pages stay off\n");
    if (ok != 1) { s_on = 0; return; }
    xinput_hle_autopress_mark(); filmcap_mark();
    if (player(s) == 0) memset(s_pin, 0xFF, sizeof s_pin);      /* a new round of choosing */
    turn(s, s_page);
}

void casts_resume(uint32_t s)
{
    s_pin[player(s)] = -1;
    turn(s, s_page);
}

/* Figures change one at a time, the one in front first: loading one stops the menu for a moment. */
void casts_update(uint32_t s)
{
    uint32_t list = MEM32(s + 0x34u), cur, gc, spot, i, r;
    posters();
    for (r = 0; r < 12u; r++) guestrider_idles(r, s_shown[r] != 0);
    if (list < 0x1000u || (cur = MEM32(list + 0x120u)) < 0x1000u) return;
    if (s_wait) { s_wait--; return; }
    for (i = 0; i < 12u; i++) {
        spot = i ? (MEM32(cur + 4u) + i) % 12u : MEM32(cur + 4u) % 12u;
        r = MEM8(SLOT_MAP + spot);
        gc = MEM32(mgr() + 0x1Cu + 4u * spot);
        if (gc < 0x1000u || MEM32(gc + 0x94u) < 0x1000u || (int32_t)MEM32(gc + 0xA0u) >= 0 || s_shown[r] == s_look[r]) continue;
        s_one = (int)r;
        guestrider_idles(r, s_look[r] != 0);
        guestrider_reload(gc);
        s_one = -1;
        s_shown[r] = s_look[r];
        s_wait = i ? 4u : 1u;
        return;
    }
}

void casts_model(uint32_t gc)                       /* a load the game did itself: whose files it took is what the tables say */
{
    uint32_t spot, r, busy = (int32_t)MEM32(gc + 0xA0u) >= 0;
    for (spot = 0; spot < 12u && MEM32(mgr() + 0x1Cu + 4u * spot) != gc; spot++) ;
    if (spot == 12u) return;
    r = MEM8(SLOT_MAP + spot);
    if (s_busy[r] && !busy) s_shown[r] = s_look[r];
    s_busy[r] = (int8_t)busy;
}

/* Before the game's own look at a figure of the menu: its outfit (+0x146) may be one with files of its own. In the select
 * screen a figure of another character waits for its turn in casts_update. */
void casts_outfit(uint32_t gc)
{
    uint32_t spot, r;
    int who, base, want;
    if (MEM32(gc + 0x94u) < 0x1000u || (int32_t)MEM32(gc + 0xA0u) >= 0) return;
    for (spot = 0; spot < 12u && MEM32(mgr() + 0x1Cu + 4u * spot) != gc; spot++) ;
    if (spot == 12u) return;
    r = MEM8(SLOT_MAP + spot);
    who = s_look[r];
    if (!who || !(base = s_who[who].base) || s_who[base].outs < 2) return;
    want = s_who[base].out[MEM8(gc + 0x146u) % (uint32_t)s_who[base].outs];
    if (want != who) {
        look(r, want);
        printf("Casts: %s, outfit %s\n", (const char *)XBOX_PTR(text(want, T_NAME)), (const char *)XBOX_PTR(text(want, T_ONAME))); fflush(stdout);
    }
    if (s_shown[r] == want || !s_shown[r] || s_who[s_shown[r]].base != base) return;
    MEM8(gc + 0x147u) = MEM8(gc + 0x148u) = 0;
    s_one = (int)r;
    guestrider_reload(gc);
    s_one = -1;
    s_shown[r] = (uint8_t)want;
}

void casts_selected(uint32_t s, uint32_t item)
{
    uint32_t r;
    int p, held;
    if (item < 0x1000u || MEM32(item + 4u) > 11u) return;
    s_pin[player(s)] = MEM8(SLOT_MAP + MEM32(item + 4u));
    if (!s_rivals)
        for (r = 0; r < 12u; r++) {
            for (p = 0, held = 0; p < 4; p++) held |= s_pin[p] == (int)r;
            if (!held) look(r, 0);
        }
    castvoice_say(casts_pick_of((uint32_t)s_pin[player(s)]));       /* his move on the stage will call for the line */
    printf("Casts: player %d takes %s\n", player(s) + 1, (const char *)XBOX_PTR(MEM32(REC_NAME((uint32_t)s_pin[player(s)])))); fflush(stdout);
}

int casts_key(uint32_t list, uint32_t key)
{
    uint32_t s;
    if ((key != 0x6Cu && key != 0x72u) || list < 0x1000u || (s = MEM32(list + 0xD4u)) < 0x1000u || MEM32(s) != VT_CHARSEL) return 0;
    turn(s, (s_page + (key == 0x72u ? 1 : s_pages - 1)) % s_pages);
    return 1;
}

int casts_pick_of(uint32_t rider) { return !s_on || rider > 11u || !s_look[rider] ? 0 : s_who[s_look[rider]].guest ? s_look[rider] : s_who[s_look[rider]].base; }
int casts_guest_on(uint32_t spot) { return spot < 12u && s_look[MEM8(SLOT_MAP + spot)] != 0; }
