/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 heatmzr
 *
 * guestrider.c -- a guest rider with a name of his own in the rider select.
 *
 * Off by default: with XBOX_GUEST_RIDER unset no hook is handed out and the
 * select screen is the game's own twelve riders. XBOX_GUEST_RIDER=<folder>
 * (the player's own files, made on their own machine; nothing is shipped) with
 *
 *     <folder>/guest.txt                  line 1: the name shown (at most 5 letters); line 2, optional: the three
 *                                         letters in his files' names below (gst without it)
 *     <folder>/data/char/mdlxbx.big       the disc's archive plus zz_gst_body / zz_gst_head.mxf
 *     <folder>/clips.afl                  optional: his own idle loop and four gestures for the select screen
 *     <folder>/board.bin                  optional: his board as a solid thing, see TUB2 below
 *     <folder>/size.txt                   optional: how much smaller he is drawn, see hook_skin
 *     <folder>/voice.bin                  optional: his own lines in the host's places of speech.big (disc image only)
 *     <folder>/data/char/texxbx.big       the disc's archive plus gst1_suit / gst1_boot / gst1_bord / gst_head / gst_helm.xsh
 *
 * adds a 13th row right after the host rider's (Eddie). The select screen has
 * twelve stage spots and every table in the game has twelve riders
 * (docs/re/notes/characters.md), so the guest borrows the host's: his spot,
 * camera, stats and moves. Only the look is the guest's, the way the game's
 * own hidden guest (Mix Master Mike, 0x072CB6) does it: the host's rows of the
 * outfit and board tables give Mike's five asset numbers, whose file names
 * read "gst" instead of "mmm" for as long as the guest is on. Everything is
 * put back when another rider is chosen, so host and Mike stay as they are.
 * With both players on the host's spot both get the look chosen last.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif
#include "recomp/recomp_types.h"
#include "guestrider.h"
#include "casts.h"
#include "castvoice.h"
#include "riderfiles.h"
#include "xbox_file_hook.h"

uint32_t xbox_HeapAllocVirtual(uint32_t size, uint32_t alignment);    /* xbox_memory_layout.c: above the 64 MB the game uses itself */

void sub_00089980(void);            /* CharSel_Build, thiscall */
void sub_0008ACE0(void);            /* CharSel_OnFocus(old, new), thiscall, ret 8 */
void sub_00088080(void);            /* CharSel_OnItemSelected(item), thiscall, ret 4 */
void sub_000930A0(void);            /* CharSel_OnResume(prev), thiscall, ret 4 */
void sub_00087F30(void);            /* CharSel_Update, thiscall */
void sub_00085510(void);            /* cFEState_OnFocus(old, new), thiscall, ret 8 */
void sub_0008A5A0(void);            /* CharSel rider info(item), thiscall, ret 4 */
void sub_0001A620(void);            /* MicroTalk decoder: (state, samples, ?, float *out), cdecl */
void sub_000FDF30(void);            /* Skin_BlendMatrices (bones, slot starts, combos, count, dst), thiscall gfx, ret 20 */
void sub_000AD4A0(void);            /* InGameState_Tick */
void sub_0003A4A0(void);            /* a rider's shove move: (side, ahead), thiscall, ret 8 */
void sub_0007FA00(void);            /* the rider model of a menu: loads what changed; thiscall */
void sub_001234C0(void);            /* audio: a rider stumbles (0) or falls (1): (rider, which), thiscall, ret 8 */
void sub_00084570(void);            /* menu sounds: the announcer calls the rider on a spot(spot), thiscall, ret 4 */
void sub_0007EE70(void);            /* GameChar_Load (look, models, pictures), thiscall */
void sub_0007FA00(void);            /* GameChar_UpdateLoad, thiscall */
void sub_0012A050(void);            /* archive object ctor, thiscall */
void sub_0014B570(void);            /* File_Pump(0) cdecl */
void sub_00150D70(void);            /* Arena_Alloc(name, size, flags) cdecl -> eax */
void sub_00150DB0(void);            /* Mem_Fill(ptr, val, size) cdecl */
void sub_00083CF0(void);            /* a menu list's buttons (event), thiscall, ret 4 */
void sub_000A6840(void);            /* cFE3DWText_ctor(state, list, font), ret 12 */

#define APP_GLOBAL  0x001E3C7Cu
#define TAG_SNGLTXT 0x00198670u     /* "f3wsngltxt" */
#define SLOT_MAP    0x001B8D14u     /* stage spot -> rider */
#define REC_NAME    0x001B53F4u     /* rider record 0, name pointer */
#define OUTFITS     0x001E0E68u     /* [rider*7 + outfit] {suit, head pictures, body, head} */
#define BOARDS      0x001E0C28u     /* [rider*12 + board] */
#define HEAD_MESHES 0x001C0E00u     /* [head][4 levels][5] mesh names */
#define BODY_MESHES 0x001C0B90u     /* [body][4 levels][3] mesh names; Mike's ask for a pack as well */
#define CHEAT_MIKE  0x001E0C20u
#define HOST        0u              /* Eddie */
#define G_SUIT      0x54u           /* Mike's asset numbers */
#define G_MODEL     12u
#define G_BOARD     0x91u
#define G_BOARD2    (HOST * 12u + 1u)       /* the second look's: the host's own, free while the guest stands in for him */
#define BOARD_PIC2  (0x001C15D0u + 4u * G_BOARD2)
#define BOARD_NAMES 0x001B5690u             /* [rider*12 + board] of 20 bytes, name pointer first */
#define ITEM_LABEL  0x110u          /* our row's strings, after the 0x110 item */
#define ITEM_HOST   0x130u
#define ITEM_SIZE   0x150u

static const struct { uint32_t ptr; const char *name; } k_names[7] = {
    { 0x001C1240u + 4u * G_MODEL, "|data/char/zz_mmm_body.mxf" },
    { 0x001C1274u + 4u * G_MODEL, "|data/char/zz_mmm_head.mxf" },
    { 0x001C12A8u + 8u * G_SUIT, "|data/char/mmm1_suit.xsh" },
    { 0x001C12ACu + 8u * G_SUIT, "|data/char/mmm1_boot.xsh" },
    { 0x001C1560u + 8u * G_MODEL, "|data/char/mmm_head.xsh" },
    { 0x001C1564u + 8u * G_MODEL, "|data/char/mmm_helm.xsh" },
    { 0x001C15D0u + 4u * G_BOARD, "|data/char/mmm1_bord.xsh" },
};

static int  s_state = -1;           /* -1 not read, 0 off, 1 on */
static char s_name[8] = "Guest";    /* over "Eddie", 8 bytes with its padding */
static char s_tag[4] = "gst";         /* the letters his files have where Mike\'s have "mmm" */
static void (*s_next[12])(void);     /* build, focus, selected, resume, update, announce, speech decoder, race tick, skin matrices */
static int s_shouts = 1;             /* XBOX_GUEST_SHOUTS=0: only when the game asks, see shouts */
static volatile uint32_t s_reads;    /* his race lines read so far */
static int s_say;                    /* XBOX_GUEST_SAY, a test, see hook_tick */
static FILE *s_vout;                  /* XBOX_GUEST_VOICE_OUT, see hook_decode */
static uint32_t s_screen, s_row, s_host;    /* the select screen our row is in, our row, the host's */
static int  s_look;                 /* the guest's look is in the tables */
static int  s_pick[4];              /* per player: the guest was chosen */
static uint32_t s_outfits[7][4], s_boards[12], s_meshes[20], s_bodies[12];

/* The select screen's loop while browsing (0x2F9, the riders' FEINIT), four gestures (0x2FA-0x2FD, FE_TRANS1-4) and the loop
 * after one (0x2FE, FE_CYCLE; the guest has one loop for both) are found through
 * 0x1CAF10[clip] {file slot, entry}, filled when feanim.afl is read (0x05FF00). The menu's memory for
 * moves (0x07D864, 513,000 bytes) is full, so the guest's own file is kept outside it, in the slot of
 * a file only races use, and the five clips point there while his look is on. The game clears all
 * slots when the menu ends (0x060090), and that takes ours away before a race could meet it. */
#define CLIP_AT     0x001CAF10u
#define CLIP_NONE   0x001C1820u
#define MOVES_AT    (0x001CC520u + 0x1E4u)  /* [slot] {manager, file, entries, track table, tracks, -} */
#define MOVES_SLOT  0x1BDu                  /* the last one, frMarUber.afl */
static const uint16_t k_clip[6] = { 0x34D, 0x359, 0x365, 0x371, 0x37D, 0x341 };    /* the host's; the guest's entries are 7 apart */
static uint32_t s_moves, s_hostclip[6];     /* the guest's file in the game's memory, 0 = none */
/* casts.c: the same for other riders' places. idles.txt, a line per place: rider, the entries of the character's five clips
 * in clips.afl, the entries of the rider's own six in feanim.afl. */
static struct { int n; uint32_t own[6], ours[6]; uint16_t clip[6]; } s_idles[12];

static void load_moves(const char *folder)
{
    char p[1200];
    FILE *f;
    long n;
    snprintf(p, sizeof p, "%s/clips.afl", folder);
    if (!(f = fopen(p, "rb"))) return;
    if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 12 && n < (4L << 20) && fseek(f, 0, SEEK_SET) == 0) {
        uint32_t at = xbox_HeapAllocVirtual((uint32_t)n, 0x80u);
        if (at && fread((void *)XBOX_PTR(at), 1, (size_t)n, f) == (size_t)n && MEM16(at) == 0x114Cu && MEM16(at + 2u) >= 35u &&
            MEM32(at + 4u) < MEM32(at + 8u) && MEM32(at + 8u) < (uint32_t)n) s_moves = at;
    }
    fclose(f);
    snprintf(p, sizeof p, "%s/idles.txt", folder);
    if (s_moves && (f = fopen(p, "r"))) {
        uint32_t v[12], i;
        while (fscanf(f, "%u %u %u %u %u %u %u %u %u %u %u %u", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7, v + 8, v + 9, v + 10, v + 11) == 12) {
            for (i = 1; i < 6 && v[i] < MEM16(s_moves + 2u); i++) { }
            if (v[0] > 11u || i < 6) continue;
            for (i = 0; i < 6; i++) { s_idles[v[0]].ours[i] = v[1 + i % 5u]; s_idles[v[0]].own[i] = v[6 + i]; }
            s_idles[v[0]].n = 6;
        }
        fclose(f);
    }
}

/* voice.bin: "TUV2", count, how many of the last ones are the select screen's, count x {place in speech.big, bytes}, the bytes. Each of the host's remarks keeps its
 * place and size, so the game's own index stays right; the bytes are changed as they are read, while his look is on.
 * The select screen's stay in memory from the menu's start, so those are found there as they are read in, and
 * swapped with the look: only where the host's own bytes (or ours, on the way back) really are. */
#define V_HEAD 12u
#define V_MENU 8u
static uint8_t *s_voice;
static uint32_t s_voices, s_vmenu;
static struct { uint8_t *at, *orig; uint32_t got; } s_vm[V_MENU];
static int s_said;                              /* the first few are written to the log */

static uint32_t vu32(uint32_t at) { uint32_t v; memcpy(&v, s_voice + at, 4); return v; }

static void voice_patch(uint32_t off, uint8_t *bytes, uint32_t count)
{
    uint32_t lo = 0, hi = s_voices, i, data = V_HEAD + 8u * s_voices;
    if (!s_look && !s_vmenu) return;
    while (lo < hi) {                               /* the first place that ends after `off` */
        i = (lo + hi) / 2u;
        if (vu32(V_HEAD + 8u * i) + vu32(V_HEAD + 4u + 8u * i) <= off) lo = i + 1u; else hi = i;
    }
    for (; lo < s_voices; lo++) {
        uint32_t at = vu32(V_HEAD + 8u * lo), n = vu32(V_HEAD + 4u + 8u * lo), a = at > off ? at : off, e = at + n < off + count ? at + n : off + count, k, src = data;
        if (at >= off + count) break;
        if (lo >= s_voices - s_vmenu) {
            uint32_t m = lo - (s_voices - s_vmenu);
            uint8_t *to = bytes + (a - off);
            if (a == at) { s_vm[m].at = to; s_vm[m].got = 0; }
            if (s_vm[m].got == a - at && to == s_vm[m].at + (a - at)) { memcpy(s_vm[m].orig + (a - at), to, e - a); s_vm[m].got += e - a; }
        }
        if (!s_look) {
            if (s_vout && a == at && lo < s_voices - s_vmenu) { printf("GuestRider: the host's line %u read\n", lo + 1u); fflush(stdout); }
            continue;
        }
        for (k = 0; k < lo; k++) src += vu32(V_HEAD + 4u + 8u * k);
        memcpy(bytes + (a - off), s_voice + src + (a - at), e - a);
        if (a == at && lo < s_voices - s_vmenu) s_reads++;
        if (a == at && (s_said < 5 || s_vout)) { s_said++; printf("GuestRider: his line %u of %u read\n", lo + 1u, s_voices); fflush(stdout); }
    }
}

static void speech_patch(uint32_t off, uint8_t *bytes, uint32_t count)
{
    voice_patch(off, bytes, count);
    castvoice_patch(off, bytes, count);
}

static void voice_menu(int want)
{
    uint32_t m, k, n, src, done = 0;
    for (m = 0; m < s_vmenu; m++) {
        uint32_t i = s_voices - s_vmenu + m;
        n = vu32(V_HEAD + 4u + 8u * i);
        for (k = 0, src = V_HEAD + 8u * s_voices; k < i; k++) src += vu32(V_HEAD + 4u + 8u * k);
        if (s_vm[m].got != n || memcmp(s_vm[m].at, want ? s_vm[m].orig : s_voice + src, n)) continue;
        memcpy(s_vm[m].at, want ? s_voice + src : s_vm[m].orig, n);
        done++;
    }
    if (s_vmenu) printf("GuestRider: %u of %u select voices %s\n", done, s_vmenu, want ? "his" : "the host's");
}

static void load_voice(const char *folder)
{
    char p[1200];
    FILE *f;
    long n;
    uint32_t i, sum;
    snprintf(p, sizeof p, "%s/voice.bin", folder);
    if (!(f = fopen(p, "rb"))) return;
    if (fseek(f, 0, SEEK_END) == 0 && (n = ftell(f)) > 16 && n < (32L << 20) && fseek(f, 0, SEEK_SET) == 0 &&
        (s_voice = (uint8_t *)malloc((size_t)n)) != NULL) {
        int ok = fread(s_voice, 1, (size_t)n, f) == (size_t)n && !memcmp(s_voice, "TUV2", 4) && vu32(4) < 100000u && vu32(8) <= V_MENU && vu32(8) <= vu32(4) && V_HEAD + 8u * vu32(4) < (uint32_t)n;
        if (ok) for (i = 0, sum = V_HEAD + 8u * vu32(4); i < vu32(4) && ok; i++) {
            ok = vu32(V_HEAD + 4u + 8u * i) < 1u << 20 && (i == 0 || vu32(V_HEAD + 8u * i) >= vu32(V_HEAD - 8u + 8u * i) + vu32(V_HEAD - 4u + 8u * i));
            sum += vu32(V_HEAD + 4u + 8u * i);
            if (i + 1u == vu32(4)) ok = ok && sum == (uint32_t)n;
        }
        if (ok) for (i = 0; i < vu32(8); i++) ok = ok && (s_vm[i].orig = (uint8_t *)malloc(vu32(V_HEAD + 4u + 8u * (vu32(4) - vu32(8) + i)))) != NULL;
        if (ok) { s_voices = vu32(4); s_vmenu = vu32(8); ok = xbox_file_set_patch("data\\audio\\speech.big", voice_patch); }
        printf("GuestRider: voice, %u lines%s\n", s_voices, ok ? "" : ", not used");
        if (!ok) { free(s_voice); s_voice = NULL; s_voices = s_vmenu = 0; }
    }
    fclose(f);
}

static int moves_in(void)                           /* our file in its slot, once the menu's moves are read */
{
    uint32_t slot = MOVES_AT + 24u * MOVES_SLOT, i;
    if (!s_moves) return 0;
    if (MEM32(slot + 4u) == s_moves) return 1;
    if (MEM32(slot + 4u)) return 0;
    for (i = 0; i < 6; i++) if (MEM32(CLIP_AT + 4u * k_clip[i]) == MEM32(CLIP_NONE)) return 0;
    for (i = 0; i < 6; i++) if ((MEM32(CLIP_AT + 4u * k_clip[i]) & 0xFFFFu) == MOVES_SLOT) return 0;     /* of a menu that has ended */
    MEM32(slot + 4u) = s_moves;
    MEM32(slot + 8u) = s_moves + 12u;
    MEM32(slot + 0xCu) = s_moves + MEM32(s_moves + 4u);
    MEM32(slot + 0x10u) = s_moves + MEM32(s_moves + 8u);
    for (i = 0; i < 6; i++) s_hostclip[i] = MEM32(CLIP_AT + 4u * k_clip[i]);
    return 1;
}

static void set_moves(int want)
{
    uint32_t slot = MOVES_AT + 24u * MOVES_SLOT, i;
    if (want ? !moves_in() : !s_moves || MEM32(slot + 4u) != s_moves) return;
    for (i = 0; i < 6; i++) MEM32(CLIP_AT + 4u * k_clip[i]) = want ? MOVES_SLOT | (casts_on() && s_idles[HOST].n ? s_idles[HOST].ours[i] : 7u * (i % 5u)) << 16 : s_hostclip[i];
    if (!want && !casts_on()) for (i = 4; i <= 0x10u; i += 4) MEM32(slot + i) = 0;
}

void guestrider_idles(uint32_t r, int want)         /* the character on this rider's place moves their own way, or he his */
{
    uint32_t i, c, own;
    if (r == HOST) { set_moves(want); return; }
    if (r > 11u || !s_idles[r].n || !moves_in()) return;
    for (i = 0; i < 6; i++) {
        own = (s_hostclip[0] & 0xFFFFu) | s_idles[r].own[i] << 16;
        if (!s_idles[r].clip[i])
            for (c = 0; c < 0x580u; c++) if (MEM32(CLIP_AT + 4u * c) == own) { s_idles[r].clip[i] = (uint16_t)c; break; }
        if (s_idles[r].clip[i]) MEM32(CLIP_AT + 4u * s_idles[r].clip[i]) = want ? MOVES_SLOT | s_idles[r].ours[i] << 16 : own;
    }
}

static void guest_nap(void)
{
#ifdef _WIN32
    Sleep(1);
#else
    usleep(1000);
#endif
}

static void load_size(const char *folder);
static void load_board(const char *folder);

static uint32_t gcall(void (*fn)(void), uint32_t ecx, int n, const uint32_t *args)      /* as customlook.c */
{
    uint32_t sv[7] = { g_eax, g_ecx, g_edx, g_ebx, g_esi, g_edi, g_seh_ebp }, esp0 = g_esp, r;
    int i;
    g_esp = (g_esp - 0x80u) & ~0xFu;
    for (i = n - 1; i >= 0; i--) { g_esp -= 4; MEM32(g_esp) = args[i]; }
    g_esp -= 4; MEM32(g_esp) = 0;               /* return address */
    g_ecx = ecx;
    fn();
    r = g_eax;
    g_esp = esp0;
    g_eax = sv[0]; g_ecx = sv[1]; g_edx = sv[2]; g_ebx = sv[3]; g_esi = sv[4]; g_edi = sv[5]; g_seh_ebp = sv[6];
    return r;
}

static uint32_t vcall(uint32_t obj, uint32_t slot, int n, const uint32_t *args)
{
    void (*fn)(void) = recomp_resolve_icall(MEM32(MEM32(obj) + slot));
    return fn ? gcall(fn, obj, n, args) : 0;
}

static void put_str(uint32_t at, const char *t, size_t cap)
{
    size_t k;
    for (k = 0; k + 1 < cap && t[k]; k++) MEM8(at + k) = (uint8_t)t[k];
    for (; k < cap; k++) MEM8(at + k) = 0;
}

static int same_str(uint32_t at, const char *t)
{
    size_t k;
    if (at < 0x10000u) return 0;
    for (k = 0; t[k]; k++) if (MEM8(at + k) != (uint8_t)t[k]) return 0;
    return MEM8(at + k) == 0;
}

static int on(void)
{
    const char *e;
    char p[1200], line[64];
    FILE *f;
    int i;
    if (s_state >= 0) return s_state;
    s_state = 0;
    e = getenv("XBOX_GUEST_RIDER");
    if (!e || !e[0] || !strcmp(e, "0") || !strcmp(e, "off") || !strcmp(e, "OFF")) return 0;
    for (i = 0; i < 2; i++) {
        snprintf(p, sizeof p, "%s/data/char/%s", e, i ? "texxbx.big" : "mdlxbx.big");
        if (!(f = fopen(p, "rb"))) { printf("GuestRider: off, no %s\n", p); return 0; }
        fclose(f);
    }
    snprintf(p, sizeof p, "%s/guest.txt", e);
    if ((f = fopen(p, "r")) != NULL) {
        if (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0;
            line[5] = 0;
            if (line[0]) snprintf(s_name, sizeof s_name, "%s", line);
        }
        if (fgets(line, sizeof line, f)) {          /* line 2: three letters, a-z and 0-9 */
            line[strcspn(line, "\r\n")] = 0;
            if (strlen(line) == 3u && strspn(line, "abcdefghijklmnopqrstuvwxyz0123456789") == 3u) memcpy(s_tag, line, 4);
        }
        fclose(f);
    }
    riderfiles_set_second(e);
    load_voice(e);
    load_size(e);
    load_board(e);
    casts_load(e);
    if (casts_on()) xbox_file_set_patch("data\\audio\\speech.big", speech_patch);
    if (getenv("XBOX_GUEST_SHOUTS")) s_shouts = atoi(getenv("XBOX_GUEST_SHOUTS"));
    if (getenv("XBOX_GUEST_SAY")) s_say = atoi(getenv("XBOX_GUEST_SAY"));
    if (s_say < 0) s_say = 0;
    if (getenv("XBOX_GUEST_VOICE_OUT")) s_vout = fopen(getenv("XBOX_GUEST_VOICE_OUT"), "wb");
    s_state = 1;
    printf("GuestRider: %s from %s\n", s_name, e);
    fflush(stdout);
    return 1;
}

/* is this the game version the numbers above are for, with the disc's own names in place? */
static int tables_ok(void)
{
    int i;
    if (!same_str(MEM32(REC_NAME), "Eddie")) return 0;
    for (i = 0; i < 7; i++) if (!same_str(MEM32(k_names[i].ptr), k_names[i].name)) return 0;
    return 1;
}

static int tables_ok_once(void) { static int ok = -1; if (ok < 0 && !s_look) ok = tables_ok(); return ok == 1; }

/* His boards: the twelve places of the game's board menu keep their kind and numbers, and show his two looks in turn
 * (board.bin and board2.bin, names in boards.txt, the second picture gst2_bord.xsh). */
static unsigned char *s_board[2];
static long s_board_n[2];
static uint32_t s_kind;             /* the look of the board he has now */
static struct { unsigned char *data[4]; long n[4]; uint32_t kind; } s_cboard[CASTS_MAX + 1];     /* casts.c: the others' boards, by their number in s_sizes */
static char s_bname[2][0x20];
static void board_names(int want)
{
    static uint32_t text, pic, had[12];
    uint32_t i, at;
    if (!s_board[1] || !s_bname[0][0]) return;
    if (!text) {
        if (!(text = xbox_HeapAllocVirtual(0x80u, 0x10u))) return;
        for (i = 0; i < 2u; i++) memcpy((void *)XBOX_PTR(text + 0x20u * i), s_bname[i], 0x20u);
        snprintf((char *)XBOX_PTR(text + 0x40u), 0x40u, "|data/char/%s2_bord.xsh", s_tag);
    }
    if (want) pic = MEM32(BOARD_PIC2);
    MEM32(BOARD_PIC2) = want ? text + 0x40u : pic;
    for (i = 0; i < 12u; i++) {
        at = BOARD_NAMES + (HOST * 12u + i) * 20u;
        if (want) had[i] = MEM32(at);
        MEM32(at) = want ? text + 0x20u * (i & 1u) : had[i];
    }
}

static void set_look(int want)
{
    uint32_t i, k;
    if (want == s_look) return;
    if (want && !tables_ok()) { printf("GuestRider: the rider tables are not as expected, nothing changed\n"); s_state = 0; return; }
    for (i = 0; i < 7; i++) {                       /* the seven outfits of the host */
        uint32_t r = OUTFITS + (HOST * 7u + i) * 16u;
        if (want) for (k = 0; k < 4; k++) s_outfits[i][k] = MEM32(r + 4u * k);
        for (k = 0; k < 4; k++) MEM32(r + 4u * k) = want ? (k ? G_MODEL : G_SUIT) : s_outfits[i][k];
    }
    for (i = 0; i < 12; i++) {
        uint32_t r = BOARDS + (HOST * 12u + i) * 4u;
        if (want) s_boards[i] = MEM32(r);
        MEM32(r) = want ? (i & 1u && s_board[1] ? G_BOARD2 : G_BOARD) : s_boards[i];
    }
    board_names(want);
    for (i = 0; i < 12; i++) {                      /* the guest's body and head have the host's mesh names */
        uint32_t r = BODY_MESHES + (G_MODEL * 12u + i) * 4u;
        if (want) s_bodies[i] = MEM32(r);
        MEM32(r) = want ? MEM32(BODY_MESHES + (HOST * 12u + i) * 4u) : s_bodies[i];
    }
    for (i = 0; i < 20; i++) {
        uint32_t r = HEAD_MESHES + (G_MODEL * 20u + i) * 4u;
        if (want) s_meshes[i] = MEM32(r);
        MEM32(r) = want ? MEM32(HEAD_MESHES + (HOST * 20u + i) * 4u) : s_meshes[i];
    }
    for (i = 0; i < 7; i++) {
        uint32_t at = MEM32(k_names[i].ptr) + (uint32_t)(strstr(k_names[i].name, "mmm") - k_names[i].name);
        for (k = 0; k < 3; k++) MEM8(at + k) = (uint8_t)(want ? s_tag : "mmm")[k];
    }
    put_str(MEM32(REC_NAME), want ? s_name : "Eddie", 8);
    s_look = want;
    voice_menu(want);
    printf("GuestRider: %s\n", want ? "guest" : "host");
    fflush(stdout);
}

static uint32_t mgr(void) { return MEM32(MEM32(APP_GLOBAL) + 0x730u); }
static int offered(void) { return MEM8(CHEAT_MIKE) == 0 && riderfiles_second_ok(); }
static int ours(uint32_t s) { return s_row && s == s_screen; }

/* The figure on the spot changes. The screen frees its model archive once the twelve riders are
 * loaded (0x07CA2B), so it is opened again for this, as 0x07DDAA and 0x07DEBA do, and closed after.
 * All of it in one go, like the first load (0x07C9F0): nothing is left half loaded when the player moves on. */
static void reload(uint32_t gc)
{
    uint32_t bank, own, am = MEM32(mgr() + 0x14u), a[3];
    int i;
    a[0] = 0x00196A20u; a[1] = 0x14u; a[2] = 0x10u;
    if (am < 0x1000u || !(bank = gcall(sub_00150D70, 0, 3, a))) return;
    a[0] = bank; a[1] = 0xDEADC0DEu; a[2] = 0x14u;
    gcall(sub_00150DB0, 0, 3, a);
    gcall(sub_0012A050, bank, 0, 0);
    a[0] = 0x001879CCu; a[1] = 0x10u;               /* data/char/mdlxbx.big */
    vcall(bank, 4u, 2, a);
    own = MEM32(am + 8u);
    MEM32(am + 8u) = bank;
    gcall(sub_0007EE70, gc, 0, 0);
    for (i = 0; i < 4000 && (int32_t)MEM32(gc + 0xA0u) >= 0; i++) {
        a[0] = 0;
        gcall(sub_0014B570, 0, 1, a);
        gcall(sub_0007FA00, gc, 0, 0);
        if (i > 20) guest_nap();
    }
    MEM8(gc + 0x90u) = 3;                           /* just loaded: his move starts again (0x07FA00), the load cleared it */
    if ((int32_t)MEM32(gc + 0xA0u) >= 0) printf("GuestRider: the rider's files did not load\n");
    else printf("GuestRider: figure %u loaded, %d steps\n", MEM32(MEM32(gc + 0x94u) + 0x68u), i);
    fflush(stdout);
    MEM32(am + 8u) = own;
    vcall(bank, 8u, 0, a);                          /* close */
    a[0] = 1;
    vcall(bank, 0u, 1, a);                          /* delete */
}

static void hook_build(void)
{
    uint32_t s = g_ecx, list, it, k, spot, a[3];
    int n;
    (s_next[0] ? s_next[0] : sub_00089980)();
    s_row = 0;
    if (casts_on()) { if (!s_moves) load_moves(getenv("XBOX_GUEST_RIDER")); casts_build(s); return; }
    if (!s_moves) load_moves(getenv("XBOX_GUEST_RIDER"));
    if (!offered()) { set_look(0); memset(s_pick, 0, sizeof s_pick); return; }
    if (s < 0x1000u || (list = MEM32(s + 0x34u)) < 0x1000u) return;
    for (spot = 0; spot < 12 && MEM8(SLOT_MAP + spot) != HOST; spot++) { }
    for (k = MEM32(list + 0x108u), n = 0; k >= 0x1000u && n < 12 && MEM32(k + 4u) != spot; k = MEM32(k + 0x0Cu)) n++;
    if (spot == 12 || k < 0x1000u || n == 12) return;
    a[0] = TAG_SNGLTXT; a[1] = ITEM_SIZE; a[2] = 0;
    if (!(it = gcall(sub_00150D70, 0, 3, a))) return;
    a[0] = it; a[1] = 0xDEADC0DEu; a[2] = ITEM_SIZE;
    gcall(sub_00150DB0, 0, 3, a);
    a[0] = s; a[1] = 0; a[2] = MEM32(MEM32(APP_GLOBAL) + 0x5Cu);
    gcall(sub_000A6840, it, 3, a);
    MEM32(it + 0xF8u) = MEM32(0x00197BB8u);         /* as the build's own loop (0x089A80) */
    put_str(it + ITEM_LABEL, s_name, 32);
    put_str(it + ITEM_HOST, "Eddie", 32);           /* the host's row keeps his name while the record's says ours */
    a[0] = it + ITEM_LABEL;
    vcall(it, 0xA8u, 1, a);                         /* SetTextLiteral */
    a[0] = it + ITEM_HOST;
    vcall(k, 0xA8u, 1, a);
    MEM32(it + 4u) = spot;
    /* right after the host (nodes: +8 previous, +0xC next), so the camera's step from spot to spot fits */
    a[0] = MEM32(k + 0x0Cu);
    MEM32(it + 8u) = k; MEM32(it + 0x0Cu) = a[0];
    MEM32(a[0] + 8u) = it; MEM32(k + 0x0Cu) = it;
    s_screen = s; s_row = it; s_host = k;
}

static void hook_focus(void)
{
    uint32_t s = g_ecx, old = MEM32(g_esp + 4u), nw = MEM32(g_esp + 8u), a[2];
    if (!ours(s) || (nw != s_row && nw != s_host)) { (s_next[1] ? s_next[1] : sub_0008ACE0)(); return; }
    set_look(nw == s_row);
    if (old != s_row && old != s_host) { (s_next[1] ? s_next[1] : sub_0008ACE0)(); return; }
    /* host <-> guest: the same spot, so all of 0x08ACE0 but the camera's move and the spots' show */
    a[0] = old; a[1] = nw;
    gcall(sub_00085510, s, 2, a);
    a[0] = 1; vcall(nw, 0x0Cu, 1, a);
    a[0] = 0; vcall(old, 0x0Cu, 1, a);
    MEM32(s + 0xBCu) = MEM32(MEM8(MEM32(s + 0xE4u) + 0x11u) ? 0x001B9E38u : 0x001B9E34u);
    a[0] = nw;
    gcall(sub_0008A5A0, s, 1, a);
    if (nw == s_host) { a[0] = MEM32(s_host + 4u); vcall(MEM32(mgr() + 0x9Cu), 8u, 1, a); }     /* as 0x07C160 */
    g_esp += 12;                                    /* ret 8 */
}

static void hook_selected(void)
{
    uint32_t s = g_ecx, item = MEM32(g_esp + 4u);
    if (casts_on()) casts_selected(s, item);
    if (ours(s)) {
        int p = (int8_t)MEM8(s + 0x27u), n = (int8_t)MEM8(mgr() + 4u), i, any = 0;
        if (p >= 0 && p < 4) s_pick[p] = item == s_row;
        for (i = 0; i < 4; i++) { if (i >= n) s_pick[i] = 0; any |= s_pick[i]; }
        set_look(any);
    }
    (s_next[2] ? s_next[2] : sub_00088080)();
}

static void hook_resume(void)                       /* puts the cursor on the player's rider, by spot: the host's row */
{
    uint32_t s = g_ecx, a[1];
    (s_next[3] ? s_next[3] : sub_000930A0)();
    if (casts_on()) { casts_resume(s); return; }
    if (!ours(s)) return;
    a[0] = MEM8(s_host + 0x92u);
    vcall(s_row, 0x7Cu, 1, a);                      /* locked or not, as the host */
    {
        int p = (int8_t)MEM8(s + 0x27u);
        if (p >= 0 && p < 4 && s_pick[p] && MEM32(MEM32(s + 0x34u) + 0x120u) == s_host)
            vcall(MEM32(s + 0x34u), 0xA8u, 0, a);   /* the next row: ours */
    }
}

static void hook_update(void)
{
    uint32_t s = g_ecx, gc, desc;
    (s_next[4] ? s_next[4] : sub_00087F30)();
    if (casts_on()) { casts_update(s); return; }
    if (!ours(s)) return;
    if (MEM8(CHEAT_MIKE) && s_look) set_look(0);
    gc = MEM32(mgr() + 0x1Cu + 4u * MEM32(s_host + 4u));
    if (gc < 0x1000u || (desc = MEM32(gc + 0x94u)) < 0x1000u) return;
    if ((MEM32(desc + 0x68u) == G_MODEL) == s_look || (int32_t)MEM32(gc + 0xA0u) >= 0) return;
    set_moves(s_look);
    reload(gc);
}

static void hook_announce(void)                     /* the announcer has no line with the guest's name: silent for him */
{
    if (casts_on() && casts_guest_on(MEM32(g_esp + 4u))) { g_esp += 8; return; }
    if (s_look && s_row && MEM32(g_esp + 4u) == MEM32(s_host + 4u)) { g_esp += 8; return; }
    (s_next[5] ? s_next[5] : sub_00084570)();
}

/* Diagnostic: XBOX_GUEST_VOICE_OUT=<file> writes what the game's speech decoder gives out, before any mixing:
 * records of u32 decoder, u32 count, count x s16 at 36 kHz. */

static void hook_decode(void)
{
    uint32_t st = MEM32(g_esp + 4u), n = MEM32(g_esp + 8u), out = MEM32(g_esp + 0x10u), i, h[2];
    (s_next[6] ? s_next[6] : sub_0001A620)();
    if (!s_vout || !n || n > 8192u || out < 0x1000u) return;
    h[0] = st; h[1] = n;
    fwrite(h, 4, 2, s_vout);
    for (i = 0; i < n; i++) {
        float v = MEMF(out + 4u * i);
        int16_t w = (int16_t)(v > 32767.f ? 32767.f : v < -32768.f ? -32768.f : v);
        fwrite(&w, 2, 1, s_vout);
    }
    fflush(s_vout);
}

/* His size. Every rider of the game has the same bones, so a guest is made as tall as the others; size.txt says how
 * much smaller to draw him and where the soles are in the model: "scale lx ly lz rx ry rz", then per body mesh
 * "points x z" (its first point), to know his model by. The game makes one matrix per combination of joints right
 * before it draws a model, in the menus and on a course; there it gets a smaller copy of his joints, drawn
 * together towards the place between his soles. The game's own joints stay, so riding, hits and cameras do too. */
#define SIZE_BONES 256u
static struct size { float s, stage, sole[2][3]; uint32_t n, pts[8], x[8], z[8]; int own; float build[17], at[2][6][3]; } s_sizes[1 + CASTS_MAX], *s_sz = s_sizes;
static uint32_t s_nsizes = 1, s_size_at;
#define s_size (*s_sz)

static void load_size(const char *folder)
{
    char p[1200];
    FILE *f;
    float x, z;
    snprintf(p, sizeof p, "%s/size.txt", folder);
    if (!(f = fopen(p, "r"))) return;
    if (fscanf(f, "%f %f %f %f %f %f %f", &s_size.s, &s_size.sole[0][0], &s_size.sole[0][1], &s_size.sole[0][2], &s_size.sole[1][0], &s_size.sole[1][1], &s_size.sole[1][2]) == 7
        && s_size.s > 0.3f && s_size.s < 2.5f)
        while (s_size.n < 8u && fscanf(f, "%u %f %f", &s_size.pts[s_size.n], &x, &z) == 3) {
            memcpy(&s_size.x[s_size.n], &x, 4); memcpy(&s_size.z[s_size.n], &z, 4);
            s_size.n++;
        }
    fclose(f);
    if (s_size.n && !s_size_at) s_size_at = xbox_HeapAllocVirtual(SIZE_BONES * 0x40u, 0x40u);
    if (!s_size_at) s_size.n = 0;
    printf("GuestRider: drawn at %.2f of the riders' size%s\n", s_size.s, s_size.n ? "" : ", not used");
    s_size.stage = 1.f;                             /* stage.txt: smaller still in the menus, whose cameras stand close and would cut a tall one's head off */
    snprintf(p, sizeof p, "%s/stage.txt", folder);
    if ((f = fopen(p, "r")) != NULL) {
        if (fscanf(f, "%f", &x) == 1 && x > .5f && x <= 1.2f) s_size.stage = x;
        fclose(f);
    }
    snprintf(p, sizeof p, "%s/own.txt", folder);
    if (s_size.n && (f = fopen(p, "r")) != NULL) {
        int i, k, ok = 0;
        for (i = 0; i < 17; i++) ok += fscanf(f, "%f", &s_size.build[i]) == 1 && s_size.build[i] > -200.f && s_size.build[i] < 200.f;
        for (i = 0; i < 2; i++) for (k = 0; k < 18; k++) ok += fscanf(f, "%f", &s_size.at[i][k / 3][k % 3]) == 1;
        fclose(f);
        s_size.own = ok == 53;
    }
}

/* His own build. The riders share one skeleton; own.txt says how far out this one's shoulders, hips and feet are to the side
 * and how long his arms are, how much higher or lower his hips, waist, chest and leg tops are, how far chest and
 * neck are back, how much higher the neck, the head (and back), the shoulders (and back) and the knees are (17 numbers), and where the riders' shoulder, elbow, hand, hip, knee and foot are at rest,
 * left and right. The copies of his joints are moved there before they are drawn (tools: riders/own.py does the same sums):
 * an arm or leg piece is drawn out along itself, so nothing comes apart. The game's joints stay as they are. While riding
 * the arms are only half as much longer, so hands do not go through the board, and the feet stay near the bindings. */
static void own_at(const float *b, const float *p, float *o)
{
    int j;
    for (j = 0; j < 3; j++) o[j] = p[0] * b[j] + p[1] * b[4 + j] + p[2] * b[8 + j] + b[12 + j];
}
static void own_part(float *b, const float *p, const float *q, const float *from, const float *to)
{
    float n[3], len = 0.f, t;
    int i, j;
    for (j = 0; j < 3; j++) { n[j] = q[j] - p[j]; len += n[j] * n[j]; }
    if (len < 1e-4f) return;
    for (i = 0; i < 4; i++) {                       /* along the piece from p to q: `from` turning into `to` */
        t = 0.f;
        for (j = 0; j < 3; j++) t += (b[4 * i + j] - (i == 3 ? p[j] : 0.f)) * n[j];
        t /= len;
        for (j = 0; j < 3; j++) b[4 * i + j] += (to[j] - from[j]) * t + (i == 3 ? from[j] : 0.f);
    }
}
static void own_move(float *b, int ride)            /* b: his 19 joints */
{
    const float *v = s_size.build;
    float chest[3], hips[3], top[3], high[3], knee[3], line[3], foot[2][3], len, up = v[1], lo = v[2], wide = v[4], cap;
    int s, j;
    for (j = 0; j < 3; j++) { chest[j] = b[32 + j]; hips[j] = b[j]; }
    for (s = 0; s < 2; s++) own_at(b + 16 * (15 + 3 * s), s_size.at[s][5], foot[s]);
    for (j = 0; j < 3; j++) line[j] = ride ? foot[0][j] - foot[1][j] : j < 2 ? hips[j] : 0.f;
    len = sqrtf(line[0] * line[0] + line[1] * line[1] + line[2] * line[2]);
    for (j = 0; j < 3; j++) line[j] = len > 1e-3f ? line[j] / len : 0.f;
    if (ride) {
        up = 1.f + .5f * (up - 1.f); lo = 1.f + .5f * (lo - 1.f);
        cap = 12.f / s_size.s;
        if (wide > cap) wide = cap; else if (wide < -cap) wide = -cap;
    }
    {                                               /* short legs, long trunk: less of it the lower he crouches */
        static const float k_waist[3] = { 0.f, 0.f, 0.f }, k_chest[3] = { -0.000f, 4.723f, 22.959f }, k_neck[3] = { -0.000f, -3.096f, 45.247f }, k_head[3] = { -0.000f, -5.888f, 52.830f };    /* the riders' rest places */
        float W[3], C[3], N[3], D[3], w[3], c[3], n[3], d[3], low = 0.f, q[3];
        for (s = 0; s < 2; s++) {
            own_at(b + 16 * (13 + 3 * s), s_size.at[s][3], q);
            low += sqrtf((q[0] - foot[s][0]) * (q[0] - foot[s][0]) + (q[1] - foot[s][1]) * (q[1] - foot[s][1]) + (q[2] - foot[s][2]) * (q[2] - foot[s][2]));
        }
        low = low > 157.2f ? 1.f : low / 157.2f;
        own_at(b + 16, k_waist, W); own_at(b + 32, k_chest, C); own_at(b + 32, k_neck, N); own_at(b + 48, k_head, D);
        for (j = 0; j < 3; j++) {                   /* every offset turns with the joint below it, so the trunk keeps its shape in any pose */
            float a = low * v[5] * b[8 + j];
            w[j] = a + (v[6] - v[5]) * b[8 + j]; top[j] = a + (v[8] - v[5]) * b[8 + j]; knee[j] = low * v[16] * b[8 + j];
            c[j] = w[j] + (v[7] - v[6]) * b[24 + j] + v[9] * b[20 + j];
            n[j] = c[j] + (v[11] - v[7]) * b[40 + j] + (v[10] - v[9]) * b[36 + j];
            d[j] = n[j] + (v[12] - v[11]) * b[56 + j] + (v[13] - v[10]) * b[52 + j];
            high[j] = c[j] + (v[14] - v[7]) * b[40 + j] + (v[15] - v[9]) * b[36 + j];
        }
        for (j = 0; j < 3; j++) b[12 + j] += low * v[5] * b[8 + j];
        own_part(b + 16, W, C, w, c); own_part(b + 32, C, N, c, n); own_part(b + 48, N, D, n, d);
        for (j = 0; j < 3; j++) b[76 + j] += d[j];
    }
    for (s = 0; s < 2; s++) {                       /* 0 left, 1 right */
        float e = s ? -1.f : 1.f, *arm = b + 16 * (5 + 4 * s), *leg = b + 16 * (13 + 3 * s), S[3], E[3], H[3], P[3], K[3], ds[3], de[3], dh[3], hp[3], kn[3], ft[3];
        own_at(arm + 16, s_size.at[s][0], S); own_at(arm + 32, s_size.at[s][1], E); own_at(arm + 48, s_size.at[s][2], H);
        own_at(leg, s_size.at[s][3], P); own_at(leg + 16, s_size.at[s][4], K);
        for (j = 0; j < 3; j++) {
            ds[j] = e * v[0] * chest[j] + high[j]; de[j] = ds[j] + (up - 1.f) * (E[j] - S[j]); dh[j] = de[j] + (lo - 1.f) * (H[j] - E[j]);
            hp[j] = e * v[3] * hips[j] + top[j]; ft[j] = e * wide * line[j]; kn[j] = .5f * (hp[j] + ft[j]) + knee[j];
            arm[12 + j] += ds[j]; arm[60 + j] += dh[j];
        }
        own_part(arm + 16, S, E, ds, de); own_part(arm + 32, E, H, de, dh);
        own_part(leg, P, K, hp, kn); own_part(leg + 16, K, foot[s], kn, ft);
        for (j = 0; j < 3; j++) leg[44 + j] += ft[j];
    }
}

int guestrider_add_size(const char *folder)         /* casts.c: another character's size.txt */
{
    if (s_nsizes > CASTS_MAX) return 0;
    s_sz = &s_sizes[s_nsizes];
    load_size(folder);
    if (s_size.n) s_nsizes++;
    s_sz = s_sizes;
    return s_nsizes > 1;
}

static int model_of(uint32_t lod, int fresh);
static void hair_load(const char *folder, uint32_t c);
void sub_00104760(void);

/* His boards as solid things. board.bin, board<k>.bin: "TUB2", u32 points, strip indices, edges, shadow triangles, moving parts;
 * then the points (place, normal, picture: 8 floats, for the freestyle board), the indices, edges and shadow triangles as in an
 * .mxf, and the parts. The game sets a model's meshes up one at a time (0x104760, after 0x10A4E0 gave them their points): there
 * his board's mesh is given these instead of its own, with room for the largest of his looks, so its buffers and shadow are
 * the game's own work. Other lengths and the goofy ones (turned half round) are stretched from the one shape. Looks only. */
#define SOLIDS 48u
struct shape { uint32_t n, ni, ne, nt, ng; const float *v; const uint16_t *idx, *edge, *tri; const uint32_t *part; };
static struct { uint32_t mesh, who, kind, at, used, skin, tint, far_, cap[4]; float sx, sy, dz; } s_solid[SOLIDS];
static uint32_t s_used;                             /* one clock for setting up and drawing. Two of them gave a race's boards all the same room once the menus had filled the table */
static uint32_t s_cap[4], s_solid_n;                /* room: points, indices, edges, shadow triangles; here the largest of all */
static uint32_t s_room[CASTS_MAX + 1][2][4];        /* and per character, near and far: the game's own memory holds three copies of every point */
static uint32_t s_level;                            /* of the model model_of() found: 0 near, 1, 2 far */
static struct { unsigned char *data; long n; } s_far[CASTS_MAX + 1][4];     /* simpler boards for the far levels */

static int shape_of(const unsigned char *b, long size, struct shape *s)
{
    const uint32_t *h = (const uint32_t *)b;
    uint64_t need;
    if (!b || size < 24 || memcmp(b, "TUB2", 4)) return 0;
    s->n = h[1]; s->ni = h[2]; s->ne = h[3]; s->nt = h[4]; s->ng = h[5];
    if (!s->n || s->n > 900u || s->ni < 3u || s->ni > 6000u || s->ne > 4000u || s->nt > 3000u || s->ng > 16u) return 0;
    need = 24u + 32u * (uint64_t)s->n + 2u * ((s->ni + 1u) & ~1u) + 8u * s->ne + 20u * s->nt + 48u * s->ng;
    if (need != (uint64_t)size) return 0;
    s->v = (const float *)(b + 24); s->idx = (const uint16_t *)(s->v + 8u * s->n);
    s->edge = s->idx + ((s->ni + 1u) & ~1u); s->tri = s->edge + 4u * s->ne; s->part = (const uint32_t *)(s->tri + 10u * s->nt);
    return 1;
}
static unsigned char *load_shape(const char *path, long *size, uint32_t room[4])
{
    FILE *f = fopen(path, "rb");
    unsigned char *b;
    struct shape s;
    uint32_t i;
    long n;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    b = n > 24 && n < 400000 ? malloc((size_t)n) : NULL;
    if (b && (fread(b, 1, (size_t)n, f) != (size_t)n || !shape_of(b, n, &s))) { free(b); b = NULL; }
    fclose(f);
    for (i = 0; b && i < s.ni; i++) if (s.idx[i] >= s.n) { free(b); b = NULL; }
    for (i = 0; b && i < s.nt * 3u; i++) if (((const uint32_t *)(s.tri + 10u * (i / 3u) + 4u))[i % 3u] >= 2u * s.ne) { free(b); b = NULL; }
    for (i = 0; b && i < s.ng; i++) if (s.part[12u * i] + s.part[12u * i + 1u] > s.n) { free(b); b = NULL; }
    if (!b) return NULL;
    if (s.n > s_cap[0]) s_cap[0] = s.n;
    if (s.ni > s_cap[1]) s_cap[1] = s.ni;
    if (s.ne > s_cap[2]) s_cap[2] = s.ne;
    if (s.nt > s_cap[3]) s_cap[3] = s.nt;
    if (s.n > room[0]) room[0] = s.n;
    if (s.ni > room[1]) room[1] = s.ni;
    if (s.ne > room[2]) room[2] = s.ne;
    if (s.nt > room[3]) room[3] = s.nt;
    *size = n;
    return b;
}
static void load_board(const char *folder)
{
    static const char *k_file[2] = { "board.bin", "board2.bin" };
    char p[1200];
    FILE *f;
    int i;
    for (i = 0; i < 2; i++) {
        snprintf(p, sizeof p, "%s/%s", folder, k_file[i]);
        if (!(s_board[i] = load_shape(p, &s_board_n[i], s_room[0][0]))) break;    /* no second without a first */
        snprintf(p, sizeof p, "%s/%s", folder, i ? "board2_far.bin" : "board_far.bin");
        s_far[0][i].data = load_shape(p, &s_far[0][i].n, s_room[0][1]);
    }
    snprintf(p, sizeof p, "%s/boards.txt", folder);
    if (s_board[1] && (f = fopen(p, "r"))) {
        for (i = 0; i < 2 && fgets(s_bname[i], sizeof s_bname[i], f); i++) s_bname[i][strcspn(s_bname[i], "\r\n")] = 0;
        fclose(f);
    }
}
static int look_of(uint32_t who, uint32_t far_, struct shape *s, uint32_t *kind)
{
    uint32_t k = who ? s_cboard[who].kind : s_kind && s_board[1] ? 1u : 0u;
    *kind = k;
    if (far_ && s_far[who][k].data) return shape_of(s_far[who][k].data, s_far[who][k].n, s);
    return who ? shape_of(s_cboard[who].data[k], s_cboard[who].n[k], s) : shape_of(s_board[k], s_board_n[k], s);
}

/* The board gives a little: its ends rise under load (a landing, a hard turn) and sink in the air; between the feet it stays as it
 * is. The load is how hard the feet are pushed along their own up: looks only, nothing of the game reads it. Near models only, and
 * worked out again only while it changes. XBOX_GUEST_FLEX=0: stiff. */
#define FLEX_FROM 30.f                              /* the feet stand within this */
#define FLEX_LEN  54.f
static struct { double t; float at[3], v, load, bend, speed; int live; } s_flex[CASTS_MAX + 1];
static float s_bent[SOLIDS];                        /* as each mesh is drawn now */

static void flex_move(uint32_t who, const float at[3], uint32_t foot)     /* at: between the feet, in the world; foot: a foot's matrix */
{
    static int off = -1;
    uint32_t app = MEM32(0x001E3C7Cu), j, n, i;
    struct timespec ts;
    double now;
    float dt, v = 0.f, l = 0.f, far_ = 0.f, want, d;
    if (off < 0) { const char *e = getenv("XBOX_GUEST_FLEX"); off = e && e[0] == '0'; }
    if (off || app < 0x1000u || !MEM32(app + 0x72Cu)) { s_flex[who].live = 0; s_flex[who].bend = 0.f; return; }
    timespec_get(&ts, TIME_UTC);
    now = (double)ts.tv_sec + 1e-9 * (double)ts.tv_nsec;
    dt = (float)(now - s_flex[who].t);
    if (s_flex[who].live && dt >= 0.f && dt < .004f) return;         /* the same picture can ask more than once */
    for (j = 0; j < 3u; j++) { float m = MEMF(foot + 32u + 4u * j); d = at[j] - s_flex[who].at[j]; v += d * m; l += m * m; far_ += d * d; s_flex[who].at[j] = at[j]; }
    s_flex[who].t = now;
    if (!s_flex[who].live || dt < 0.f || dt > .2f || far_ > 600.f * 600.f || l < 1e-9f) {
        s_flex[who].live = 1; s_flex[who].v = s_flex[who].load = s_flex[who].bend = s_flex[who].speed = 0.f;
        return;
    }
    v /= sqrtf(l) * dt;
    s_flex[who].load += ((v - s_flex[who].v) / dt - s_flex[who].load) * (dt / (dt + .03f));
    s_flex[who].v = v;
    want = s_flex[who].load / 1500.f;
    want = want < -1.f ? -1.f : want > 7.f ? 7.f : want;
    n = 1u + (uint32_t)(dt / .004f);
    for (i = 0; i < n; i++) {                       /* a stiff spring: it settles after one small swing */
        s_flex[who].speed += (1600.f * (want - s_flex[who].bend) - 36.f * s_flex[who].speed) * dt / (float)n;
        s_flex[who].bend += s_flex[who].speed * dt / (float)n;
    }
    if (s_flex[who].bend > 7.f) { s_flex[who].bend = 7.f; s_flex[who].speed = 0.f; }
    if (s_flex[who].bend < -2.f) { s_flex[who].bend = -2.f; s_flex[who].speed = 0.f; }
}

/* points first.. of the look, moved to time t, into both of the mesh's lists */
static void solid_points(uint32_t e, const struct shape *s, uint32_t first, uint32_t count, const uint32_t *part, float t)
{
    uint32_t i, k, to = s_solid[e].at, two = 0x40u * s_solid[e].cap[0];
    const float *p = part ? (const float *)(part + 4) : NULL;       /* centre 3, axis 3, speed, size */
    float c = 1.f, d = 0.f, l;
    if (part && part[2] == 1u) { c = cosf(t * p[6]); d = sinf(t * p[6]); }
    for (i = first; i < first + count; i++) {
        const float *v = s->v + 8u * i;
        float q[6], out[6];
        if (t < 0.f && fabsf(v[0]) <= FLEX_FROM) continue;          /* only the ends have moved */
        memcpy(q, v, sizeof q);
        if (part && part[2] == 1u) {                /* turning about an axis */
            const float *a = p + 3;
            for (k = 0; k < 2u; k++) {
                float r[3], x[3], dot;
                r[0] = k ? v[3] : v[0] - p[0]; r[1] = k ? v[4] : v[1] - p[1]; r[2] = k ? v[5] : v[2] - p[2];
                dot = (a[0] * r[0] + a[1] * r[1] + a[2] * r[2]) * (1.f - c);
                x[0] = a[1] * r[2] - a[2] * r[1]; x[1] = a[2] * r[0] - a[0] * r[2]; x[2] = a[0] * r[1] - a[1] * r[0];
                q[3u * k] = r[0] * c + x[0] * d + a[0] * dot + (k ? 0.f : p[0]);
                q[3u * k + 1u] = r[1] * c + x[1] * d + a[1] * dot + (k ? 0.f : p[1]);
                q[3u * k + 2u] = r[2] * c + x[2] * d + a[2] * dot + (k ? 0.f : p[2]);
            }
        } else if (part && part[2] == 2u) {         /* a wave along it; axis 1 set: the ends only */
            float w = p[4] != 0.f ? v[0] / 84.2f : 1.f;
            q[2] += p[7] * w * w * sinf(v[0] * p[3] + v[1] * p[5] + t * p[6]);
        } else if (part && part[2] == 3u && part[3] > 2u) {     /* the skin slides round: rows of part[3] points, the last on the first */
            uint32_t cols = part[3] - 1u, row = first + (i - first) / part[3] * part[3], j = (i - first) % part[3];
            float a = t * p[6], g = a - floorf(a / (float)cols) * (float)cols, h = g - floorf(g);
            const float *v0 = s->v + 8u * (row + (j + (uint32_t)g) % cols), *v1 = s->v + 8u * (row + (j + (uint32_t)g + 1u) % cols);
            for (k = 0; k < 6u; k++) q[k] = v0[k] + (v1[k] - v0[k]) * h;
            q[2] += p[7] * sinf(q[0] * p[3] + t * p[6] * 2.f) * (q[2] > p[2] ? 0.f : 1.f);
        }
        if (s_bent[e] != 0.f && fabsf(q[0]) > FLEX_FROM) {
            float w = (fabsf(q[0]) - FLEX_FROM) / FLEX_LEN;
            q[2] += s_bent[e] * w * w;
            q[3] -= (q[0] > 0.f ? 2.f : -2.f) * s_bent[e] * w / FLEX_LEN * q[5];
        }
        out[0] = q[0] * s_solid[e].sx; out[1] = q[1] * s_solid[e].sy; out[2] = q[2] + s_solid[e].dz;
        out[3] = s_solid[e].sx < 0.f ? -q[3] : q[3]; out[4] = s_solid[e].sy < 0.f ? -q[4] : q[4]; out[5] = q[5];
        l = sqrtf(out[3] * out[3] + out[4] * out[4] + out[5] * out[5]); if (l < 1e-4f) { out[5] = l = 1.f; }
        for (k = 0; k < 2u; k++) {
            uint32_t o = to + k * two + 0x40u * i;
            MEMF(o) = out[0]; MEMF(o + 4u) = out[1]; MEMF(o + 8u) = out[2];
            MEMF(o + 0x10u) = out[3] / l; MEMF(o + 0x14u) = out[4] / l; MEMF(o + 0x18u) = out[5] / l;
        }
    }
}
/* the look into the mesh's room. Before the game has set it up: indices and shadow as in a file; after: as it left them. */
static void solid_fill(uint32_t e, const struct shape *s, int after)
{
    uint32_t m = s_solid[e].mesh, to = s_solid[e].at, i, k, idx = to + 0x80u * s_solid[e].cap[0], edge = idx + 2u * ((s_solid[e].cap[1] + 1u) & ~1u), tri = edge + 8u * s_solid[e].cap[2];
    for (i = 0; i < s_solid[e].cap[0]; i++)
        for (k = 0; k < 2u; k++) {
            uint32_t o = to + 0x40u * (k * s_solid[e].cap[0] + i);
            if (i >= s->n) memset((void *)XBOX_PTR(o), 0, 0x40u);
            MEMF(o + 0xCu) = 1.f; MEMF(o + 0x1Cu) = 0.f; MEMF(o + 0x20u) = 1.f; MEMF(o + 0x24u) = MEMF(o + 0x28u) = 0.f; MEMF(o + 0x2Cu) = 1.f;
            if (i < s->n) { MEMF(o + 0x30u) = s->v[8u * i + 6u]; MEMF(o + 0x34u) = s->v[8u * i + 7u]; }
            MEM32(o + 0x38u) = s_solid[e].tint; MEM32(o + 0x3Cu) = after ? s_solid[e].skin : 0u;
        }
    solid_points(e, s, 0, s->n, NULL, 0.f);
    for (i = 0; i < s->ni; i++) MEM16(idx + 2u * i) = (uint16_t)(s->idx[i] << (after ? 1 : 0));
    memcpy((void *)XBOX_PTR(edge), s->edge, 8u * s->ne);
    memcpy((void *)XBOX_PTR(tri), s->tri, 20u * s->nt);
    MEM32(MEM32(m + 0x4Cu)) = idx; MEM16(MEM32(m + 0x4Cu) + 4u) = (uint16_t)s->ni;
    if (after) {                                    /* 0x103900 turned the edges' numbers into places, and keeps both counts */
        uint32_t r = MEM32(MEM32(0x001E3C7Cu) + 0x720u) + 48u * MEM32(m + 0x64u);
        for (i = 0; i < s->nt; i++) for (k = 0; k < 3u; k++) { uint32_t o = tri + 20u * i + 8u + 4u * k, x = MEM32(o); MEM32(o) = edge + (x >> 1) * 8u + (x & 1u); }
        MEM32(r + 0x18E660u) = s->ne; MEM32(r + 0x18E668u) = s->nt;
        if (MEM32(m + 0x60u) < 0x200u)              /* the drawn points: the game writes their picture places once, at the start */
            for (k = 0; k < 3u; k++) {
                uint32_t b = MEM32(MEM32(MEM32(0x001E3C7Cu) + 0x720u) + 0x18FE44u + 48u * MEM32(m + 0x60u) + 16u * k);
                if (b >= 0x1000u) for (b |= 0x80000000u, i = 0; i < s->n; i++) {
                    MEMF(b + 0x80u * i + 0x30u) = MEMF(b + 0x80u * i + 0x70u) = s->v[8u * i + 6u];
                    MEMF(b + 0x80u * i + 0x34u) = MEMF(b + 0x80u * i + 0x74u) = s->v[8u * i + 7u];
                }
            }
    }
}
static uint32_t rooms(void)                         /* test: XBOX_GUEST_ROOMS=n, fewer rooms, so that they run out without a long look through the menus */
{
    static uint32_t n;
    if (!n) { const char *e = getenv("XBOX_GUEST_ROOMS"); int v = e ? atoi(e) : 0; n = v >= 18 && v < (int)SOLIDS ? (uint32_t)v : SOLIDS; }
    return n;
}
static uint32_t solid_find(uint32_t mesh)
{
    uint32_t e;
    for (e = 0; e < s_solid_n; e++) if (s_solid[e].mesh == mesh) return e;
    return SOLIDS;
}
static int s_solid_told;
static void hook_mesh(void)                         /* 0x104760(mesh, .., the model's level + 0x54, 0) */
{
    uint32_t m = MEM32(g_esp + 4u), lod = MEM32(g_esp + 12u) - 0x54u, e = SOLIDS, i, n, v, kind, uvtex, tri;
    float L = 1.f, W = 1.f, top = 0.f, slope = 0.f;
    int who = 0;
    struct shape s;
    if (m >= 0x1000u && MEM8(m + 0x186u) == 1u) {
        e = solid_find(m);
        if (e < SOLIDS) s_solid[e].mesh = 0;        /* another model in the same place */
        who = model_of(lod, 1);
        n = MEM16(m + 0x184u); v = MEM32(m + 0x50u);
        if (who && n > 8u && n < 600u && v >= 0x1000u && MEM16(m + 0x180u) == 1u && MEM32(MEM32(m + 0x54u) + 0x3Cu) == 0u && look_of((uint32_t)who - 1u, s_level, &s, &kind)) {
            const uint32_t *cap;
            for (i = 0, uvtex = 0; i < n; i++) {
                uint32_t o = v + 0x40u * i;
                if (fabsf(MEMF(o)) > L) L = fabsf(MEMF(o));
                if (fabsf(MEMF(o + 4u)) > W) W = fabsf(MEMF(o + 4u));
                if (MEMF(o + 0x18u) > .4f && fabsf(MEMF(o)) < 40.f) { top += MEMF(o + 8u); uvtex++; }
                slope += MEMF(o) * (MEMF(o + 0x34u) - .5f);
            }
            if (e == SOLIDS) {
                if (s_solid_n < rooms()) e = s_solid_n++;
                else for (e = 0, i = 1; i < s_solid_n; i++) if (s_solid[i].used < s_solid[e].used) e = i;       /* the one longest not seen */
            }
            if (!s_solid[e].at) s_solid[e].at = xbox_HeapAllocVirtual(0x80u * s_cap[0] + 2u * ((s_cap[1] + 1u) & ~1u) + 8u * s_cap[2] + 20u * s_cap[3], 0x80u);
            s_solid[e].far_ = s_level && s_far[who - 1][kind].data;
            memcpy(s_solid[e].cap, s_room[who - 1][s_solid[e].far_], sizeof s_solid[e].cap);
            cap = s_solid[e].cap;
            tri = 0x80u * cap[0] + 2u * ((cap[1] + 1u) & ~1u) + 8u * cap[2];
            if (s_solid[e].at) {
                s_solid[e].mesh = m; s_solid[e].who = (uint32_t)who - 1u; s_solid[e].kind = kind; s_solid[e].used = ++s_used;
                s_solid[e].tint = MEM32(v + 0x38u);
                s_solid[e].sx = L / 84.2f * (slope > 0.f ? -1.f : 1.f); s_solid[e].sy = W / 24.8f * (slope > 0.f ? -1.f : 1.f);
                s_solid[e].dz = uvtex ? top / (float)uvtex - 3.2f : 0.f;
                s_bent[e] = 0.f;
                solid_fill(e, &s, 0);
                MEM32(m + 0x50u) = s_solid[e].at; MEM32(m + 0x54u) = s_solid[e].at + 0x40u * cap[0];
                MEM32(m + 0x5Cu) = s_solid[e].at + tri - 8u * cap[2]; MEM32(m + 0x58u) = s_solid[e].at + tri;
                MEM16(m + 0x184u) = (uint16_t)cap[0]; MEM16(m + 0x188u) = (uint16_t)s.nt; MEM16(m + 0x18Au) = (uint16_t)cap[2];
            } else e = SOLIDS;
        } else e = SOLIDS;
        if (s_solid_told < 160) { s_solid_told++; printf("GuestRider: board mesh %08X, who %d, %s, room %d\n", m, who - 1, e < SOLIDS ? "solid" : "the game's", e < SOLIDS ? (int)e : -1); fflush(stdout); }
    }
    (s_next[11] ? s_next[11] : sub_00104760)();
    if (e < SOLIDS) {                               /* its buffers have the room; draw what there is */
        uint32_t r = MEM32(MEM32(0x001E3C7Cu) + 0x720u) + 48u * MEM32(m + 0x64u);
        MEM16(m + 0x184u) = (uint16_t)s.n; MEM16(m + 0x18Au) = (uint16_t)s.ne; MEM32(r + 0x18E660u) = s.ne;
        s_solid[e].skin = MEM32(MEM32(m + 0x50u) + 0x3Cu);
    }
}
static void give_board(uint32_t lod)                /* every time his model is drawn: another look chosen, the parts that move */
{
    uint32_t i, k, m, e, kind;
    struct shape s;
    struct timespec ts;
    float t;
    for (i = 0; i < MEM32(lod); i++) {
        m = MEM32(MEM32(lod + 4u) + i * 0x58u + 0xCu);
        if (m < 0x1000u || MEM8(m + 0x186u) != 1u || (e = solid_find(m)) == SOLIDS || MEM32(m + 0x50u) != s_solid[e].at) continue;
        s_solid[e].used = ++s_used;
        if (!look_of(s_solid[e].who, s_solid[e].far_, &s, &kind)) continue;
        if (kind != s_solid[e].kind) {
            s_solid[e].kind = kind;
            MEM16(m + 0x184u) = (uint16_t)s.n; MEM16(m + 0x188u) = (uint16_t)s.nt; MEM16(m + 0x18Au) = (uint16_t)s.ne;
            solid_fill(e, &s, 1);
            printf("GuestRider: %u takes board look %u\n", s_solid[e].who, kind + 1u); fflush(stdout);
        }
        if (!s_solid[e].far_ && fabsf(s_flex[s_solid[e].who].bend - s_bent[e]) > .5f) {
            s_bent[e] = s_flex[s_solid[e].who].bend;
            solid_points(e, &s, 0, s.n, NULL, -1.f);
        }
        if (!s.ng) continue;
        timespec_get(&ts, TIME_UTC);
        t = (float)(ts.tv_sec % 3600) + (float)ts.tv_nsec * 1e-9f;
        for (k = 0; k < s.ng; k++) solid_points(e, &s, s.part[12u * k], s.part[12u * k + 1u], s.part + 12u * k, t);
    }
}

int guestrider_add_boards(const char *folder)       /* casts.c, after its size: board0.bin.. ; how many */
{
    uint32_t c = s_nsizes - 1u;
    int i;
    if (c > 0u && c <= CASTS_MAX) hair_load(folder, c);
    for (i = 0; i < 4 && c > 0u && c <= CASTS_MAX; i++) {
        char p[1200];
        snprintf(p, sizeof p, "%s/board%d.bin", folder, i);
        if (!(s_cboard[c].data[i] = load_shape(p, &s_cboard[c].n[i], s_room[c][0]))) break;
        snprintf(p, sizeof p, "%s/board%d_far.bin", folder, i);
        s_far[c][i].data = load_shape(p, &s_far[c][i].n, s_room[c][1]);
    }
    return i;
}
int guestrider_last_size(void) { return (int)s_nsizes - 1; }
void guestrider_board(int who, uint32_t look) { if (who > 0 && who <= CASTS_MAX && look < 4u && s_cboard[who].data[look]) s_cboard[who].kind = look; }

/* <id>/hair.bin (hair.py): the character's hair moves as that of the title's own riders. Those have up to nine short hair clips,
 * and every 18 ticks 0x032F20 picks one by the head's speed along its own axes: this is the same choice, made here because a
 * character sits in any rider's place. 'HAR1', 9 frame counts, then per frame 2 bones x 4 rows of 3 (a move in the model's own
 * space, on top of the head's). The points hang on part 8, Eddie's hair, whose dummy mesh every head has. */
#define HAIR_PART 8u
#define BOARD_PART 1u
enum { H_STILL, H_BWD, H_BWDFAST, H_DOWN, H_FWD, H_FWDFAST, H_LEFT, H_RIGHT, H_UP, H_CLIPS };
static struct hair {
    unsigned char *file;
    const float *clip[H_CLIPS];
    uint32_t frames[H_CLIPS];
    double t, pick_t;                               /* last drawn; the last choice */
    float at[3], pick_at[3], phase, mix, now[24], from[24];
    int cur, live;
} s_hair[CASTS_MAX + 1];

static void hair_load(const char *folder, uint32_t c)
{
    char p[1200];
    struct hair *h = &s_hair[c];
    FILE *f;
    long n, need = 40;
    uint32_t i;
    snprintf(p, sizeof p, "%s/hair.bin", folder);
    if (!(f = fopen(p, "rb"))) return;
    fseek(f, 0, SEEK_END); n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n > 40 && n < 0x40000 && (h->file = malloc((size_t)n))) {
        if (fread(h->file, 1, (size_t)n, f) != (size_t)n || memcmp(h->file, "HAR1", 4)) need = -1;
        for (i = 0; need > 0 && i < H_CLIPS; i++) {
            memcpy(&h->frames[i], h->file + 4u + 4u * i, 4u);
            h->clip[i] = (const float *)(h->file + need);
            need = h->frames[i] && h->frames[i] < 200u ? need + (long)h->frames[i] * 96 : -1;
        }
        if (need != n) { free(h->file); h->file = NULL; }
        else { printf("GuestRider: moving hair, %s\n", p); fflush(stdout); }
    }
    fclose(f);
}

static int hair_pick(const float v[3], const uint32_t head, float slow)
{
    float a[3], sp = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) * slow, l;
    int i, j;
    for (i = 0; i < 3; i++) {                       /* along the head's own axes: x his left, y his back, z up */
        for (l = a[i] = 0.f, j = 0; j < 3; j++) { float m = MEMF(head + 16u * (uint32_t)i + 4u * (uint32_t)j); a[i] += v[j] * m; l += m * m; }
        a[i] = l > 1e-9f ? a[i] * slow / sqrtf(l) : 0.f;
    }
    if (sp < 138.89f) return H_STILL;               /* the game's own numbers (0x187CC8, 0x1875DC, 0x187CC4, 0x187628) */
    if (sp < 833.33f) return a[1] > 0.f ? H_BWD : H_FWD;
    if (fabsf(a[2]) > fabsf(a[0]) && fabsf(a[2]) > 611.11f) return a[2] < 0.f ? H_UP : H_DOWN;
    if (fabsf(a[0]) > 416.67f) return a[0] < 0.f ? H_LEFT : H_RIGHT;
    return a[1] > 0.f ? H_BWDFAST : H_FWDFAST;
}

static void hair_move(uint32_t c, uint32_t head, uint32_t bones)     /* head: his head's matrix as the game has it (full size, in the world); bones: the matrices drawn from */
{
    struct hair *h = &s_hair[c];
    struct timespec ts;
    uint32_t app = MEM32(0x001E3C7Cu), hm = bones + (MEM32(MEM32(g_esp + 8u)) + 4u) * 0x40u, to = bones + MEM32(MEM32(g_esp + 8u) + 4u * HAIR_PART) * 0x40u, i, j, k, f;
    int race = app >= 0x1000u && MEM32(app + 0x72Cu), want;
    float d[3], v[3], dt, far_ = 0.f, x, gain = race ? 1.f : .5f;
    double now;
    timespec_get(&ts, TIME_UTC);
    now = (double)ts.tv_sec + 1e-9 * (double)ts.tv_nsec;
    dt = (float)(now - h->t);
    for (j = 0; j < 3u; j++) { d[j] = MEMF(head + 48u + 4u * j) - h->at[j]; far_ += d[j] * d[j]; }
    if (!h->live || dt < 0.f || dt > .5f || far_ > 600.f * 600.f) {  /* new, away for a while, or put elsewhere */
        h->live = 1; h->t = h->pick_t = now; h->cur = H_STILL; h->phase = 0.f; h->mix = 1.f;
        for (j = 0; j < 3u; j++) h->at[j] = h->pick_at[j] = MEMF(head + 48u + 4u * j);
        memcpy(h->now, h->clip[H_STILL], sizeof h->now);
    } else if (dt > .004f) {                        /* the same picture can ask more than once */
        h->t = now;
        for (j = 0; j < 3u; j++) h->at[j] = MEMF(head + 48u + 4u * j);
        if (now - h->pick_t >= .3) {                /* 18 ticks */
            for (j = 0; j < 3u; j++) { v[j] = (h->at[j] - h->pick_at[j]) / (float)(now - h->pick_t); h->pick_at[j] = h->at[j]; }
            h->pick_t = now;
            want = hair_pick(v, head, race ? 1.f : 12.f);            /* in the menus a head only sways: the same moves, sooner and smaller */
            if (want != h->cur) {
                if (s_say) { printf("GuestRider: hair of %u, move %d\n", c, want); fflush(stdout); }
                memcpy(h->from, h->now, sizeof h->from); h->cur = want; h->phase = 0.f; h->mix = 0.f;
            }
        }
        h->phase = fmodf(h->phase + dt * 60.f, (float)h->frames[h->cur]);
        h->mix += dt * (race ? 6.f : 3.f); if (h->mix > 1.f) h->mix = 1.f;
        f = (uint32_t)h->phase; if (f >= h->frames[h->cur]) f = 0;
        x = h->mix * h->mix * (3.f - 2.f * h->mix);
        for (i = 0; i < 24u; i++) {
            float one = i % 12u < 9u && i % 12u % 4u == 0u ? 1.f : 0.f, w = one + (h->clip[h->cur][24u * f + i] - one) * gain;
            h->now[i] = h->mix < 1.f ? h->from[i] + (w - h->from[i]) * x : w;
        }
    }
    for (k = 0; k < 2u; k++)
        for (i = 0; i < 4u; i++) {
            const float *r = h->now + 12u * k + 3u * i;
            for (j = 0; j < 4u; j++)
                MEMF(to + 0x40u * k + 16u * i + 4u * j) = r[0] * MEMF(hm + 4u * j) + r[1] * MEMF(hm + 16u + 4u * j) + r[2] * MEMF(hm + 32u + 4u * j) + (i == 3u ? MEMF(hm + 48u + 4u * j) : 0.f);
        }
}

static int model_of(uint32_t lod, int fresh)        /* fresh: still being set up, the points are the record's (+0x24). 1 the guest, 2.. a cast's (s_sz is set to its record), 0 the game's own. A model's level: +0 records, +4 the records, 0x58 each, +0xC the mesh */
{
    uint32_t n, recs, i, k, m, v, c;
    s_sz = s_sizes;
    if (lod < 0x1000u || !(n = MEM32(lod)) || n > 32u || (recs = MEM32(lod + 4u)) < 0x1000u) return 0;
    for (i = 0; i < n; i++) {
        if ((m = MEM32(recs + i * 0x58u + 0xCu)) < 0x1000u || (v = fresh ? MEM32(recs + i * 0x58u + 0x24u) : MEM32(m + 0x50u)) < 0x1000u) return 0;
        if (MEM8(m + 0x186u) != 0u) continue;       /* the body only */
        for (c = 0; c < s_nsizes; c++)
            for (k = 0; k < s_sizes[c].n; k++)
                if (MEM16(m + 0x184u) == s_sizes[c].pts[k] && fabsf(MEMF(v) - *(float *)&s_sizes[c].x[k]) < .01f && fabsf(MEMF(v + 8u) - *(float *)&s_sizes[c].z[k]) < .01f) {
                    uint32_t q;
                    for (s_level = q = 0; q < s_sizes[c].n; q++) s_level += s_sizes[c].pts[q] > s_sizes[c].pts[k];
                    s_sz = &s_sizes[c]; return 1 + (int)c;
                }
    }
    return 0;
}
static int is_guest_model(uint32_t lod) { return model_of(lod, 0); }

static void hook_skin(void)
{
    static int told;
    uint32_t bones = MEM32(g_esp + 4u), starts = MEM32(g_esp + 8u), combos = MEM32(g_esp + 12u), count = MEM32(g_esp + 16u), i, j, k, top = 0, app;
    float c[2][3], a[3];
    if (s_say) {                                    /* test: which models are drawn, once each */
        static uint32_t seen[64], ns;
        uint32_t lod = combos - 0x54u, m;
        for (i = 0; i < ns && seen[i] != lod; i++) ;
        if (i == ns && ns < 64u && lod >= 0x1000u && MEM32(lod) && MEM32(lod) < 33u) {
            seen[ns++] = lod;
            printf("GuestRider: model %08X, joints at %08X, %u matrices, meshes", lod, bones, count);
            for (i = 0; i < MEM32(lod); i++) { m = MEM32(MEM32(lod + 4u) + i * 0x58u + 0xCu); if (m >= 0x1000u) printf(" %u/%u", MEM8(m + 0x186u), MEM16(m + 0x184u)); }
            printf("%s\n", is_guest_model(lod) ? " his" : ""); fflush(stdout);
        }
    }
    {
        int who = is_guest_model(combos - 0x54u);
        if (!who) goto stock;
        if (s_say) {
            static double sum; static uint32_t calls;
            struct timespec p, q;
            timespec_get(&p, TIME_UTC); give_board(combos - 0x54u); timespec_get(&q, TIME_UTC);
            sum += (double)(q.tv_sec - p.tv_sec) * 1e6 + (double)(q.tv_nsec - p.tv_nsec) * 1e-3;
            if (++calls % 3000u == 0) { printf("GuestRider: boards cost %.2f us a rider and picture; bend %.1f, load %.0f\n", sum / 3000., s_flex[who - 1].bend, s_flex[who - 1].load); fflush(stdout); sum = 0.; }
        } else
        give_board(combos - 0x54u);
    }
    if (count < 4096u) {
        for (i = 0; i < count; i++) {               /* the joints this model uses */
            uint32_t n = MEM32(combos + 0xCu * i), at = MEM32(combos + 0xCu * i + 4u);
            for (j = 0; j < n && j < 4u; j++) { k = MEM32(starts + 4u * MEM8(at + 4u * j + 3u)) + MEM8(at + 4u * j + 2u); if (k > top) top = k; }
        }
        k = MEM32(starts);
        if (k + 18u > top) top = k + 18u;
        if (!told) { told = 1; printf("GuestRider: his model found, %u joints\n", top + 1u); fflush(stdout); }
        if (top < SIZE_BONES) {
            float drawn = s_size.s;
            uint32_t still = ~0u;                   /* menus: the board's joint. It hangs in its own place beside him, whatever his size and wherever his feet go */
            for (i = 0; i < 2u; i++) {              /* joints 15 and 18: left and right foot */
                uint32_t b = bones + (k + 15u + 3u * i) * 0x40u;
                for (j = 0; j < 3u; j++) c[i][j] = s_size.sole[i][0] * MEMF(b + 4u * j) + s_size.sole[i][1] * MEMF(b + 16u + 4u * j) + s_size.sole[i][2] * MEMF(b + 32u + 4u * j) + MEMF(b + 48u + 4u * j);
            }
            for (j = 0; j < 3u; j++) a[j] = .5f * (c[0][j] + c[1][j]);
            if (!s_level) flex_move((uint32_t)(s_sz - s_sizes), a, bones + (k + 15u) * 0x40u);
            app = MEM32(0x001E3C7Cu);
            if (app < 0x1000u || !MEM32(app + 0x72Cu)) { a[2] = c[0][2] < c[1][2] ? c[0][2] : c[1][2]; drawn *= s_size.stage; still = MEM32(starts + 4u * BOARD_PART); }       /* menus: he stands on the lower foot */
            for (i = 0; i <= top; i++) for (j = 0; j < 16u; j++) MEMF(s_size_at + 0x40u * i + 4u * j) = MEMF(bones + 0x40u * i + 4u * j);
            if (s_size.own) own_move((float *)XBOX_PTR(s_size_at + 0x40u * k), app >= 0x1000u && MEM32(app + 0x72Cu));
            for (i = 0; i <= top; i++)
                for (j = 0; j < 16u; j++) {
                    float v = MEMF(s_size_at + 0x40u * i + 4u * j);
                    if ((j & 3u) != 3u) v = j < 12u ? v * drawn : i == still ? v : a[j - 12u] + (v - a[j - 12u]) * drawn;
                    MEMF(s_size_at + 0x40u * i + 4u * j) = v;
                }
            i = (uint32_t)(s_sz - s_sizes);
            if (i && s_hair[i].file && MEM32(starts + 4u * HAIR_PART) + 1u <= top) hair_move(i, bones + (k + 4u) * 0x40u, s_size_at);
            {
                uint32_t dst = MEM32(g_esp + 20u);
                if (!dst) dst = MEM32(g_ecx + 0x1A784u);        /* none given: the renderer's own buffer, as 0x0FDF30 does */
                MEM32(g_esp + 4u) = s_size_at;
                (s_next[8] ? s_next[8] : sub_000FDF30)();
            }
            return;                                 /* the callee took its arguments off: nothing to put back */
        }
    }
stock:
    (s_next[8] ? s_next[8] : sub_000FDF30)();
}

static uint32_t player(void)                        /* the first player's rider in a race, 0 none: +0x44C set (a rival's is 0) */
{
    static uint32_t last, in;                       /* test runs only: XBOX_AUTOPILOT's start of the computer's steering (0x0483C0) clears +0x44C at GO */
    static int self = -1;
    uint32_t race, i, r;
    if (self < 0) { const char *e = getenv("XBOX_AUTOPILOT"); self = e && e[0] == '1'; }
    if ((race = MEM32(0x001E3C7Cu)) < 0x1000u || (race = MEM32(race + 0x72Cu)) < 0x1000u || (race = MEM32(race + 0x1Cu)) < 0x1000u) return 0;      /* as vr_stereo.c */
    for (i = 0; i < MEM32(race + 0x88u) && i < 8u; i++)
        if ((r = MEM32(race + 0xC4u + 4u * i)) >= 0x1000u && MEM32(r + 0x44Cu)) { last = r; in = race; return r; }
    if (self && last && in == race)
        for (i = 0; i < MEM32(race + 0x88u) && i < 8u; i++) if (MEM32(race + 0xC4u + 4u * i) == last) return last;
    return 0;
}

/* The game's own call for a stumble (0) or fall (1) remark, as at 0x037862. It draws from the game's two random number
 * generators (0x1FAD70 and 0x1FAD88, 0x18 bytes each): put back, so the race goes on the same with or without it. */
static void ask(uint32_t rider, uint32_t fall)
{
    uint8_t rnd[0x30];
    uint32_t a[2] = { rider, fall };
    memcpy(rnd, (void *)XBOX_PTR(0x001FAD70u), sizeof rnd);
    gcall(sub_001234C0, MEM32(0x001F82F4u), 2, a);
    memcpy((void *)XBOX_PTR(0x001FAD70u), rnd, sizeof rnd);
}

/* Shouts: the game leaves most falls and shoves without a remark. The guest asks for one, once, when he falls (event state
 * +0x458 turns 19) and when somebody shoves him (a new grudge: +0x14C its tick, +0x154 its level), at least
 * 2.5 s after his last. Never again quickly: a second request stops the line he is speaking (0x123513). Sound only. */
static void shouts(uint32_t n)
{
    static uint32_t rider, state, grudge, level, reads, last;
    uint32_t r = casts_on() || (s_look && s_voices) ? player() : 0, st, g, lv, kind, p = r ? MEM32(MEM32(r + 0x494u) + 0x50u) : 12u, said;
    if (p > 11u || !((p == HOST && s_look && s_voices) || castvoice_has(casts_voice_of(p)))) r = 0;
    said = p < 12u ? s_reads + castvoice_reads[p] : 0u;
    if (!r || !MEM32(0x001F82F4u)) { rider = 0; return; }
    st = MEM32(r + 0x458u); g = MEM32(r + 0x14Cu); lv = MEM8(r + 0x148u) ? MEM32(r + 0x154u) : 0u;
    if (r != rider) { rider = r; state = st; grudge = g; level = lv; reads = said; last = n - 150u; }
    if (said != reads) { reads = said; last = n; if (s_vout) { printf("GuestRider: tick %u, he speaks\n", n); fflush(stdout); } }
    if ((st == 19u && state != 19u) || (lv && (g != grudge || lv > level)) || (s_say && n % (uint32_t)s_say == 0u)) {
        int go = n - last >= 150u;
        kind = st == 19u || (s_say && (n / (uint32_t)s_say) & 1u);
        if (s_vout) { printf("GuestRider: tick %u, he %s%s\n", n, kind ? "falls" : "is shoved", go ? "" : ", too soon"); fflush(stdout); }
        if (go) { last = n; ask(r, kind); }
        if (s_say && !kind) {                       /* test: the shove move too, right and left in turn (only the move, nobody is pushed) */
            float x[2] = { (n / (uint32_t)s_say) & 2u ? 1.f : -1.f, 0.f };
            uint32_t a[2];
            memcpy(a, x, sizeof a); gcall(sub_0003A4A0, r, 2, a);
        }
    }
    state = st; grudge = g; level = lv;
}

/* Which look: descriptor +0x50 rider, +0x60 board picture. In menus the model's loader (0x07FA00, called through its
 * table) has just filled it, in a race it is the rider's. */
static void board_of(uint32_t desc)
{
    uint32_t k;
    if (!s_look || !s_board[1] || desc < 0x1000u || MEM32(desc + 0x50u) != HOST) return;
    k = MEM32(desc + 0x60u) == G_BOARD2;
    if (k != s_kind) { s_kind = k; printf("GuestRider: takes board look %u\n", k + 1u); fflush(stdout); }
}
static void hook_menu_model(void)
{
    uint32_t c = g_ecx;
    if (c >= 0x1000u && casts_on()) casts_outfit(c);
    g_ecx = c;
    (s_next[9] ? s_next[9] : sub_0007FA00)();
    if (c >= 0x1000u) board_of(MEM32(c + 0x94u));
    if (c >= 0x1000u && casts_on()) { casts_board(MEM32(c + 0x94u)); casts_model(c); }
}

static void hook_key(void)                          /* a button on one of the menu's lists */
{
    uint32_t list = g_ecx, ev = MEM32(g_esp + 4u);
    if (casts_on() && ev >= 0x1000u && casts_key(list, MEM32(ev))) { g_eax = 1; g_esp += 8; return; }
    (s_next[10] ? s_next[10] : sub_00083CF0)();
}

/* for casts.c */
uint32_t guestrider_call(void (*fn)(void), uint32_t ecx, int n, const uint32_t *a) { return gcall(fn, ecx, n, a); }
uint32_t guestrider_vcall(uint32_t obj, uint32_t slot, int n, const uint32_t *a) { return vcall(obj, slot, n, a); }
void guestrider_reload(uint32_t gc) { reload(gc); }
int guestrider_look(int want) { set_look(want && offered()); return s_look; }
int guestrider_own_file(const char *name) { char t[16]; snprintf(t, sizeof t, "/zz_%s_", s_tag); return strstr(name, t) != NULL; }
int guestrider_files_ok(void) { return tables_ok_once() && offered(); }

/* Test: XBOX_GUEST_SAY=<race ticks> pretends a fall or a shove that often (see shouts). Sound only. */
static void hook_tick(void)
{
    static uint32_t n;
    (s_next[7] ? s_next[7] : sub_000AD4A0)();
    n++;
    if (s_shouts) shouts(n);
    if (n % 15u == 1u) { uint32_t r = player(); if (r) board_of(MEM32(r + 0x494u)); }
    if (n % 15u == 1u && casts_on()) {              /* everybody in the race */
        uint32_t race = MEM32(0x001E3C7Cu), i, r;
        if (race >= 0x1000u && (race = MEM32(race + 0x72Cu)) >= 0x1000u && (race = MEM32(race + 0x1Cu)) >= 0x1000u)
            for (i = 0; i < MEM32(race + 0x88u) && i < 8u; i++) if ((r = MEM32(race + 0xC4u + 4u * i)) >= 0x1000u) casts_board(MEM32(r + 0x494u));
    }
}

void (*guestrider_lookup(unsigned int xbox_va, void (*next)(void)))(void)
{
    static const uint32_t k_va[12] = { 0x00089980u, 0x0008ACE0u, 0x00088080u, 0x000930A0u, 0x00087F30u, 0x00084570u, 0x0001A620u, 0x000AD4A0u, 0x000FDF30u, 0x0007FA00u, 0x00083CF0u, 0x00104760u };
    static void (*const k_fn[12])(void) = { hook_build, hook_focus, hook_selected, hook_resume, hook_update, hook_announce, hook_decode, hook_tick, hook_skin, hook_menu_model, hook_key, hook_mesh };
    int i;
    for (i = 0; i < 12; i++)
        if (xbox_va == k_va[i]) {
            if (!on() || (i == 6 && !s_vout) || (i == 7 && !s_say && !s_shouts && !s_board[1]) || (i == 9 && !s_board[1] && !casts_on()) || (i == 10 && !casts_on()) || (i == 8 && !s_sizes[0].n && s_nsizes == 1) || (i == 11 && !s_cap[0])) return 0;
            s_next[i] = next;
            return k_fn[i];
        }
    return 0;
}
