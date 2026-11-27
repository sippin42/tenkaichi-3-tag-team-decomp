#include "common.h"
#include "menu/menu_a.h"
#include "menu/menu_e.h"
#include "sys/pad.h"
#include "menu/port_screen.h"

#ifdef PORT
/*
 * PC only (part R2): "Dragon Online", the Tag Team's REAL online menu, its skeleton. The main menu's online item opens
 * it (PORT_SCREEN_ONLINE; BT3_OLD_TBO=1 the old Tenkaichi Budokai Online screens, menu/port_tbo.c).
 *
 * What is here, all of it real (no mock data, ONLINE_DECISIONS.md "MENU ONLINE NUEVO" and "decisiones tras la maqueta"):
 *  - the first page: the nine entries (Quick Match, Ranked, Lobby, Invite, Friends, Customize, Shop, Inventory, Profile)
 *    in the approved mock's look (parts 257 to 293m, branch p290m, src/menu/port_screen.c P257_*): the Versus Menu's
 *    plates (the chosen one yellow, its glyphs), Ultimate Battle's ladybug as the cursor, an icon per entry (the main
 *    menu's, the Data Center's and Dragon History's cursors, the Zeni card of Evolution Z's shop, the rank letter), the
 *    Versus Menu's window for the lower box, the game's font and button icons for the lines with buttons;
 *  - on the right View 2's viewer (menu_h_b.c Port_View4Sel*): the player's favourite character standing (its first
 *    costume: the account keeps no costume yet), over his favourite map, or over the viewer's own 3D backdrop; no
 *    favourite (or no account): no model;
 *  - top right, with an account: the online Zeni (the wallet), the rank letter and the points, the nick under the
 *    model's feet (gs/online_profile.c: GET /tagteam/auth/me and /tagteam/me/wallet);
 *  - without an account Ranked, Friends, Customize, Shop and Inventory are locked (a window says why and opens Profile);
 *  - Profile = the sign-in of part 295 (gs/net_login.c, Port_Login_*), as part 297's page (branch privada2,
 *    src/menu/port_online.c Ol_DrawLogin): the state, the big code, the address and the time left while waiting, the
 *    account, errors in plain words, try again / cancel / sign out; the saved session is reused without asking when
 *    the menu opens;
 *  - every other entry (and the rest of Profile) opens a page that says "Coming soon": no data, no request.
 * No session of 4 is opened here (Relay4_Menu* come with Lobby, a later part).
 *
 * The lines are English and go through the translation file (port/translations/port/<lang>.json): whole lines as drawn
 * (Ps_Text, the Menu-font labels), Ps_Copy for a line put together or drawn in the game's font. Nothing here is the
 * game's state (every variable PORT_HOST): the language or the account never change it.
 *
 * The game's code (this file) has 32-bit pointers: no table of pointers to strings (a function copies the line into
 * the caller's buffer), no printf of a string.
 *
 * Adding a page (REAL_MENU_INTEGRATION_RECON.md "Parte R2"): an OM_ page, its title in Om_Title, its drawing in the
 * picture's switch of Om_Run, its buttons in the input's switch, its lower box line in Om_Help; the entry's row opens it
 * in Om_HubEnter instead of OM_SOON.
 */
#include "menu/tbo_art.h"
#include "../../port/src/port_host.h"
#include "../../port/src/gs/net_login.h"
#include "../../port/src/gs/online_profile.h"

extern void Port_MenuPage(int screen);
extern void Port_MenuFill(int on);
extern void Job_Run(void);
extern void IconWin_PortHideWords(void);
extern int Port_GameFileReadAt(int id, long offset, void *buf, int bytes);
extern long Port_GameFileSize(int id);
extern int Port_ViewEnv(const char *name, int def);
extern void Sprite_DrawList(void *res, s32 x, s32 y, void *list);
extern int printf(const char *, ...);
extern void *memcpy(void *, const void *, u32);
extern s32 Font_GetCmdCount(void);
extern void Font_Flush(s32 first);
extern s32 Font_GetWidth(u16 *str);
extern void Font_PrintAt(s32 x, s32 y, u16 *str);
extern void Font_PushStyle(void);
extern void Font_PopStyle(void);
extern void Font_SetScaleXY(f32 sx, f32 sy);
extern void Font_SetClip(s32 x0, s32 y0, s32 x1, s32 y1);
extern void Font_SetAlign(s32 align);
extern void Font_SetFlags(s32 flags);
extern void Font_SetShadowMode(s32 mode);
extern void Font_SetColorRGBA(s32 r, s32 g, s32 b, s32 a);
extern void Font_SetShadowColorRGBA(s32 r, s32 g, s32 b, s32 a);
extern s32 FontIcon_PortIndex(const u16 *name);
extern f32 gFontIconPortScale;
/* menu_h_b.c: View 2's viewer */
extern s32 Port_View4SelBegin(s32 me, s32 trace);
extern void Port_View4SelEnd(s32 trace);
extern void Port_View4SelWant(s32 q, s32 chara, s32 look);
extern void Port_View4SelFrame(f32 turn);
extern void Port_View4SelDraw(void);
extern s32 Port_View4SelShown(s32 q, s32 *look, s32 *loads);
extern void Port_View4SelMap(s32 stage);
extern void Port_View4SelMenuLook(s32 stage, s32 lx, s32 lz, s32 turn, s32 dist, s32 camy, s32 eye, s32 common);

enum { OM_HUB, OM_PROFILE, OM_SOON, OM_PAGES };
enum { POP_NONE, POP_NEEDLOGIN, POP_SIGNOUT };
#define OM_ROWS 9
#define OM_ROW_PROFILE 8

typedef struct {
    s32 flags, x0, y0, x1, y1, u0, v0, u1, v1, tex, r, g, b, a;
} OmSpr; /* (the layout of the game's LoadSprite, sys/loading.h) */

/* The entries, in the owner's order (an array of letters: no table of pointers in the game's code). */
static const char kOmItem[OM_ROWS][16] = { "Quick Match", "Ranked", "Lobby", "Invite", "Friends", "Customize", "Shop", "Inventory", "Profile" };
/* Each entry's icon (the mock's choice, parts 263 / 267): >= 0 the main menu's item n (3 Ultimate Battle's, 2 the World
   Tournament's mask, 7 the computer, 5 the capsule, 8 the book), -2 the Zeni card, -3 the rank letter Z, -8 the Data
   Center's cursor (Capsule Corp.), -9 Dragon History's cursor (the staff). */
static const s32 kOmIcon[OM_ROWS] = { 3, -3, 2, -8, 7, 5, -2, -9, 8 };
/* The entries locked without an account (ONLINE_DECISIONS: ranked, shop, friends, inventory, customize). */
static const s32 kOmNeedsAccount[OM_ROWS] = { 0, 1, 0, 0, 1, 1, 1, 1, 0 };

/* The screens' pictures, read from the disc when the menu opens and let go when it closes (the game's heap). */
static void *sOmWin PORT_HOST, *sOmMain PORT_HOST, *sOmBg PORT_HOST, *sOmBars PORT_HOST, *sOmCursor PORT_HOST;
static void *sOmIcons PORT_HOST, *sOmTrBars PORT_HOST, *sOmPanel PORT_HOST, *sOmBug PORT_HOST, *sOmZeni PORT_HOST;
static void *sOmDc PORT_HOST, *sOmHist PORT_HOST;
static s32 sOmRanks PORT_HOST; /* Ps_RanksLoad succeeded */
static s32 sOmRgb PORT_HOST = 0x80; /* the tint the icons are drawn with: dimmed when their row is not chosen */
static s32 sOmIconOn PORT_HOST, sOmFrames PORT_HOST;
static f32 sOmTextEnd PORT_HOST; /* (page x where the longest row's text ended, as last drawn: the plates end after it) */

static s32 sOmPage PORT_HOST, sOmCur[OM_PAGES] PORT_HOST;
static s32 sOmSoon PORT_HOST; /* OM_SOON: the entry it is for */
static s32 sOmPop PORT_HOST;
static s32 sOmResumed PORT_HOST;   /* the saved session was looked at once this run */
static s32 sOmLastLogin PORT_HOST; /* the sign-in's state last frame (a new sign-in asks for the profile) */
/* the model: the viewer started, the character it was asked to show (-1 none) */
static s32 sOmView PORT_HOST, sOmShowing PORT_HOST;

/* ---------------------------------------------------------------------------------------------- the disc's pictures */
/* Section n of the game's archive `id` (File_OpenById numbering), read by the port (only that section), unpacked. */
static void *Om_Section(s32 id, s32 n) {
    u32 hdr[64];
    u32 a, b;
    u8 *buf;
    void *res;
    long size = Port_GameFileSize(id);

    if (size <= 0 || Port_GameFileReadAt(id, 0, hdr, sizeof(hdr)) < 8 || n < 1 || (u32)n > hdr[0] || hdr[0] > 60) {
        return NULL;
    }
    a = hdr[n] & ~3u;
    b = (u32)n < hdr[0] ? (hdr[n + 1] & ~3u) : (u32)size;
    if (b <= a) {
        return NULL;
    }
    buf = Heap_Alloc((s32)(b - a), 0x40, 0, 2);
    if (buf == NULL) {
        return NULL;
    }
    Port_GameFileReadAt(id, (long)a, buf, (int)(b - a));
    res = Sprite_Unpack(buf, NULL, NULL);
    Heap_Free(buf);
    return res;
}

/* Only pack section `k` of section n of archive `id`: the texture list copied into a block of its own size, the rest
   freed at once (whole sections ran the heap out in the mock: part 267). */
static void *Om_SectionPack(s32 id, s32 n, s32 k) {
    u32 hdr[64];
    u32 a, b, size;
    u8 *buf, *raw, *copy;
    s32 rawSize = 0;
    long fsize = Port_GameFileSize(id);

    if (fsize <= 0 || Port_GameFileReadAt(id, 0, hdr, sizeof(hdr)) < 8 || n < 1 || (u32)n > hdr[0] || hdr[0] > 60) {
        return NULL;
    }
    a = hdr[n] & ~3u;
    b = (u32)n < hdr[0] ? (hdr[n + 1] & ~3u) : (u32)fsize;
    if (b <= a) {
        return NULL;
    }
    buf = Heap_Alloc((s32)(b - a), 0x40, 0, 2);
    if (buf == NULL) {
        return NULL;
    }
    Port_GameFileReadAt(id, (long)a, buf, (int)(b - a));
    raw = Sprite_Unpack(buf, NULL, &rawSize);
    Heap_Free(buf);
    if (raw == NULL) {
        return NULL;
    }
    {
        u32 *w = (u32 *)raw;
        u32 s0, s1;
        if (k < 1 || (u32)k > w[0] || w[0] > 400) {
            Heap_Free(raw);
            return NULL;
        }
        s0 = w[k] & ~3u;
        s1 = (u32)k < w[0] ? (w[k + 1] & ~3u) : (u32)rawSize;
        size = s1 > s0 ? s1 - s0 : 0;
        copy = NULL;
        if (size > 0) {
            copy = Heap_Alloc((s32)size, 0x40, 0, 2);
        }
        if (copy != NULL) {
            memcpy(copy, raw + s0, size);
        }
    }
    Heap_Free(raw);
    if (copy != NULL) {
        void *res = copy;
        Res_RelocateOffsets(&res, res, res);
        return res;
    }
    return NULL;
}

static void *Om_Res(void *pack, s32 n) {
    void *res;
    if (pack == NULL) {
        return NULL;
    }
    res = MPACK_AT(pack, n);
    Res_RelocateOffsets(&res, res, res);
    return res;
}

/* Texture entry `tex` of `res`, its texels (u0, v0)..(u1, v1), into the 512 x 448 frame's (x0, y0)..(x1, y1). */
static void Om_TexA(void *res, s32 tex, f32 x0, f32 y0, f32 x1, f32 y1, s32 u0, s32 v0, s32 u1, s32 v1, s32 a) {
    OmSpr s[2];
    if (res == NULL) {
        return;
    }
    memset(s, 0, sizeof(s));
    s[0].flags = 1;
    s[0].x0 = (s32)x0;
    s[0].y0 = (s32)y0;
    s[0].x1 = (s32)x1;
    s[0].y1 = (s32)y1;
    s[0].u0 = u0;
    s[0].v0 = v0;
    s[0].u1 = u1;
    s[0].v1 = v1;
    s[0].tex = tex;
    s[0].r = s[0].g = s[0].b = sOmRgb;
    s[0].a = a;
    s[1].flags = 2;
    s[1].a = 0x80;
    Sprite_DrawList(res, 0, 0, s);
}

/* An icon in the page box (x0, y0)..(x1, y1) (page units across; the game's sprites take the frame's: Ps_X). The main
   menu's icons: its 4 x 4 sheet of 64 (entry 0, the dim "off" set, its middle ~36 texels), a chosen row's the animated
   "on" one (entry 1, a row of 48 x 48 frames per item, as MainMenu_Draw animates it). */
static void Om_Icon(s32 icon, f32 x0, f32 y0, f32 x1, f32 y1) {
    f32 fx0 = Ps_X(x0), fx1 = Ps_X(x1);
    if (icon >= 0 && icon < 11) {
        s32 m = icon == 5 ? 19 : 14; /* (the mock, part 267: Customize's capsule larger) */
        if (sOmIconOn && icon < 10) {
            s32 cols = (icon == 3 || icon == 4 || icon == 5 || icon == 6 || icon == 8 || icon == 9) ? 5 : 4;
            s32 fr = (sOmFrames / 8) % cols;
            f32 in = icon == 5 ? 0.08f : 0.0f;
            Om_TexA(sOmIcons, 1, fx0 - (fx1 - fx0) * in, y0 - (y1 - y0) * in, fx1 + (fx1 - fx0) * in, y1 + (y1 - y0) * in, fr * 48,
                    icon * 48, fr * 48 + 48, icon * 48 + 48, 0x80);
            return;
        }
        Om_TexA(sOmIcons, 0, fx0, y0, fx1, y1, (icon % 4) * 64 + m, (icon / 4) * 64 + m, (icon % 4) * 64 + 64 - m,
                (icon / 4) * 64 + 64 - m, 0x80);
    } else if (icon == -2) { /* the Zeni card, a little over the box (the mock, part 267) */
        Om_TexA(sOmZeni, 2, fx0 - (fx1 - fx0) * 0.05f, y0 - (y1 - y0) * 0.05f, fx1 + (fx1 - fx0) * 0.05f, y1 + (y1 - y0) * 0.05f, 0, 0,
                64, 64, 0x80);
    } else if (icon == -3) { /* the rank letter Z (Mission 100's, as the ranks of part 260 draw it) */
        Ps_Rank(PS_RANK_Z, (x0 + x1) * 0.5f, (y0 + y1) * 0.5f, (y1 - y0) * 0.8f, sOmRgb == 0x80 ? 0x80 : 0x60);
    } else if (icon == -8) { /* the Data Center's cursor, the Capsule Corp. mark */
        Om_TexA(sOmDc, 3, fx0, y0, fx1, y1, 0, 0, 64, 64, 0x80);
    } else if (icon == -9) { /* Dragon History's cursor, the staff */
        Om_TexA(sOmHist, 0, fx0, y0, fx1, y1, 0, 0, 64, 64, 0x80);
    }
}

/* The ladybug of Ultimate Battle's menu (its two frames swapped every frame, as UbMenu_Draw does). */
static void Om_Bug(f32 x0, f32 y0, f32 x1, f32 y1) {
    s32 fr = sOmFrames & 1;
    Om_TexA(sOmBug, 2, Ps_X(x0), y0, Ps_X(x1), y1, fr * 64, 0, fr * 64 + 64, 64, 0x80);
}

/* The Versus Menu's window body in nine pieces (page units). */
static void Om_Panel9(f32 x0, f32 y0, f32 x1, f32 y1, s32 a) {
    f32 xs[4], ys[4];
    s32 us[4], vs[4];
    s32 i, j;
    us[0] = 0;
    us[1] = 24;
    us[2] = 278;
    us[3] = 302;
    vs[0] = 0;
    vs[1] = 24;
    vs[2] = 170;
    vs[3] = 194;
    xs[0] = x0;
    xs[1] = x0 + 12.0f;
    xs[2] = x1 - 12.0f;
    xs[3] = x1;
    ys[0] = y0;
    ys[1] = y0 + 12.0f;
    ys[2] = y1 - 12.0f;
    ys[3] = y1;
    for (j = 0; j < 3; j++) {
        for (i = 0; i < 3; i++) {
            Om_TexA(sOmPanel, 0, Ps_X(xs[i]), ys[j], Ps_X(xs[i + 1]), ys[j + 1], us[i], vs[j], us[i + 1], vs[j + 1], a);
        }
    }
}

/* Ultimate Training's rounded pill (entry 8 teal, 11 yellow = chosen) between page x0 and x1. */
static void Om_Pill(f32 x0, f32 x1, f32 y, f32 half, s32 sel, s32 a) {
    f32 cap = half * 1.05f * 0.857f;
    if (sOmTrBars == NULL) {
        return;
    }
    if (x1 - x0 < cap * 2.0f + 2.0f) {
        x1 = x0 + cap * 2.0f + 2.0f;
    }
    Om_TexA(sOmTrBars, sel ? 11 : 8, Ps_X(x0), y - half, Ps_X(x0 + cap), y + half, 2, 2, 20, 38, a);
    Om_TexA(sOmTrBars, sel ? 11 : 8, Ps_X(x0 + cap), y - half, Ps_X(x1 - cap), y + half, 20, 2, 328, 38, a);
    Om_TexA(sOmTrBars, sel ? 11 : 8, Ps_X(x1 - cap), y - half, Ps_X(x1), y + half, 328, 2, 346, 38, a);
}

/* A row's text in the Menu font with the disc's labels' look (kind 3; 4 the gold of the cursor); style 4 = grey (locked).
   Returns the width drawn. */
static f32 Om_Row(f32 x, f32 mid, const char *s, f32 k, f32 width, s32 style) {
    s32 kind = style == 1 ? 4 : 3;
    u32 tint = style == 4 ? 0x333333 : PS_PLAIN;
    f32 w = Ps_LabelXY(x, mid, (char *)s, k, k, width, kind, tint, 0x80);
    if (w < 0.0f) {
        Ps_Text(x, Ps_TextTop(mid, 0.9f * k), (char *)s, 0.9f * k, width, style);
        w = Ps_TextWidth((char *)s, 0.9f * k);
    }
    return w;
}

/* The full pages' look (TAG TEAM OPTIONS'): a dark veil under the title and the kit's window. */
static void Om_FullPanel(f32 p) {
    f32 l = Ps_Left();
    Ps_Rect(l, 56.0f, 512.0f - l, 448.0f, Ps_Rgba(0, 0, 0, 0x50), Ps_Rgba(0, 0, 0, 0x50));
    Ps_Panel(TBO_KIT_WINDOW, p + 8.0f, 60.0f, 512.0f - p - 8.0f, 332.0f, 0x80);
}

/* ------------------------------------------------------------- lines in the game's font with its button icons
   In the text: {X} cross, {T} triangle, {S} square, {O} circle, {L1} {R1} {L2} the shoulders, {LR} left / right, {UD}
   up / down become the printer's <PAD=...> tags; '|' starts a new line. A translation's accents (2-byte UTF-8) become
   the font's 16-bit letters. One proportion for the icons of every line (the mock's part 290m): 0.7 x scale / 0.62. */
static u16 sOmFs[220] PORT_HOST;
static s32 Om_FsTag(s32 n, u16 a, u16 b) {
    sOmFs[n++] = '<';
    sOmFs[n++] = 'P';
    sOmFs[n++] = 'A';
    sOmFs[n++] = 'D';
    sOmFs[n++] = '=';
    sOmFs[n++] = a;
    if (b != 0) {
        sOmFs[n++] = b;
    }
    sOmFs[n++] = '>';
    return n;
}
static u16 Om_CrossName(void) {
    u16 c[2];
    c[1] = 0;
    c[0] = 0x00D7;
    if (FontIcon_PortIndex(c) >= 0) {
        return c[0];
    }
    c[0] = 0xFF38;
    if (FontIcon_PortIndex(c) >= 0) {
        return c[0];
    }
    c[0] = 0x2573;
    if (FontIcon_PortIndex(c) >= 0) {
        return c[0];
    }
    return 0x00D7;
}
static s32 Om_FsBuild(const char *s, s32 from, s32 to) {
    s32 n = 0, i = from;
    while (i < to && n < 200) {
        u32 c = (u8)s[i];
        if (c == '{') {
            char c0 = s[i + 1], c1 = s[i + 2];
            if (c0 == 'X') {
                n = Om_FsTag(n, Om_CrossName(), 0);
            } else if (c0 == 'T') {
                n = Om_FsTag(n, 0x25B3, 0);
            } else if (c0 == 'S') {
                n = Om_FsTag(n, 0x25A1, 0);
            } else if (c0 == 'O') {
                n = Om_FsTag(n, 0x25CB, 0);
            } else if (c0 == 'L' && c1 == '1') {
                n = Om_FsTag(n, 0xFF2C, 0xFF11);
            } else if (c0 == 'R' && c1 == '1') {
                n = Om_FsTag(n, 0xFF32, 0xFF11);
            } else if (c0 == 'L' && c1 == '2') {
                n = Om_FsTag(n, 0xFF2C, 0xFF12);
            } else if (c0 == 'L' && c1 == 'R') {
                n = Om_FsTag(n, 0x2190, 0);
                n = Om_FsTag(n, 0x2192, 0);
            } else if (c0 == 'U' && c1 == 'D') {
                n = Om_FsTag(n, 0x2191, 0);
                n = Om_FsTag(n, 0x2193, 0);
            }
            while (i < to && s[i] != '}') {
                i++;
            }
            i++;
            continue;
        }
        if (c >= 0xC0 && c < 0xE0 && i + 1 < to) { /* (a translation's accents) */
            c = ((c & 0x1F) << 6) | ((u8)s[i + 1] & 0x3F);
            i++;
        }
        sOmFs[n++] = (u16)c;
        i++;
    }
    sOmFs[n] = 0;
    return n;
}
/* One line at page (x, y = its top), `align` 0 left, 1 centre, 2 right. */
static void Om_FsLine(f32 x, f32 y, const char *s, f32 scale, s32 align, s32 dim) {
    s32 font, w, fx;
    Om_FsBuild(s, 0, Ps_Len(s));
    gFontIconPortScale = 0.7f * scale / 0.62f;
    font = Font_GetCmdCount();
    Font_PushStyle();
    Font_SetFlags(1);
    Font_SetAlign(0);
    Font_SetClip(0, 0, 0x1FF, 0x1BF);
    Font_SetShadowMode(2);
    Font_SetScaleXY(scale, scale);
    Font_SetColorRGBA(0xFF, 0xFF, 0xFF, dim ? 0x40 : 0x80);
    Font_SetShadowColorRGBA(0x20, 0x2B, 0x5E, dim ? 0x40 : 0x80);
    w = (s32)((f32)Font_GetWidth(sOmFs) * scale);
    fx = (s32)Ps_X(x) - (align == 1 ? w / 2 : align == 2 ? w : 0);
    Font_PrintAt(fx, (s32)y, sOmFs);
    Font_PopStyle();
    Font_Flush(font);
    gFontIconPortScale = 1.0f; /* (after the flush, which draws the icons at it) */
}
/* A text wrapped into the page box x0..x1 from y (lines `step` apart), word by word measured in the font. */
static void Om_FsBox(const char *s, f32 x0, f32 y, f32 x1, f32 scale, f32 step, s32 dim) {
    char line[220];
    s32 len = Ps_Len(s), i = 0, ln = 0, lastOk = 0;
    f32 room = Ps_X(x1) - Ps_X(x0);
    line[0] = 0;
    while (i <= len) {
        if (i == len || s[i] == ' ' || s[i] == '|') {
            s32 n;
            Om_FsBuild(line, 0, ln);
            gFontIconPortScale = 0.7f * scale / 0.62f;
            n = Font_GetWidth(sOmFs);
            gFontIconPortScale = 1.0f;
            if ((f32)n * scale > room && lastOk > 0) {
                char rest[220];
                s32 k, r = 0;
                for (k = lastOk + 1; k < ln; k++) {
                    rest[r++] = line[k];
                }
                rest[r] = 0;
                line[lastOk] = 0;
                Om_FsLine(x0, y, line, scale, 0, dim);
                y += step;
                Ps_CopyRaw(line, rest, 220);
                ln = r;
            }
            if (i == len || s[i] == '|') {
                line[ln] = 0;
                Om_FsLine(x0, y, line, scale, 0, dim);
                y += step;
                ln = 0;
                lastOk = 0;
                line[0] = 0;
                i++;
                continue;
            }
            lastOk = ln;
        }
        if (ln < 218) {
            line[ln++] = s[i];
            line[ln] = 0;
        }
        i++;
    }
}

/* The lower box: the Versus Menu's window, its text (translated whole) in the game's font so the buttons are icons. */
static void Om_LowBox(const char *s) {
    char t[400];
    f32 l = Ps_Left();
    Ps_Copy(t, s, 400);
    Om_Panel9(l + 8.0f, 338.0f, 512.0f - l - 8.0f, 414.0f, 0x70);
    Om_FsBox(t, l + 20.0f, 344.0f, 512.0f - l - 20.0f, 0.62f, 17.0f, 0);
}

/* The prompts at the foot, in the game's font and icons, right-aligned at 490 (the mock's): Cross "Enter" (when the
   page has something to enter), Triangle "Back". */
static void Om_Prompts(s32 enter) {
    char a[60], t[200];
    t[0] = 0;
    if (enter) {
        Ps_CopyRaw(t, "{X} ", 200);
        Ps_Copy(a, "Enter", 60);
        Ps_Cat(t, a, 200);
        Ps_Cat(t, "   ", 200);
    }
    Ps_Cat(t, "{T} ", 200);
    Ps_Copy(a, "Back", 60);
    Ps_Cat(t, a, 200);
    Om_FsBuild(t, 0, Ps_Len(t));
    gFontIconPortScale = 0.75f;
    {
        s32 font = Font_GetCmdCount();
        Font_PushStyle();
        Font_SetFlags(1);
        Font_SetAlign(0);
        Font_SetClip(0, 0, 0x1FF, 0x1BF);
        Font_SetShadowMode(2);
        Font_SetScaleXY(0.8f, 0.8f);
        Font_SetColorRGBA(0xFF, 0xFF, 0xFF, 0x80);
        Font_SetShadowColorRGBA(0x20, 0x2B, 0x5E, 0x80);
        Font_PrintAt((s32)Ps_X(490.0f) - Font_GetWidth(sOmFs) * 8 / 10, 418, sOmFs);
        Font_PopStyle();
        Font_Flush(font);
    }
    gFontIconPortScale = 1.0f;
}

/* Digits by hand (no printf of a string in the game's code). `dots`: a dot every three (the mock's "12.450"). */
static void Om_Num(char *out, s32 v, s32 digits, s32 dots) {
    char t[20];
    s32 k = 0, n = 0, d = 0;
    if (v < 0) {
        v = 0;
    }
    do {
        if (dots && d > 0 && d % 3 == 0) {
            t[k++] = '.';
        }
        t[k++] = (char)('0' + v % 10);
        v /= 10;
        d++;
    } while ((v > 0 || d < digits) && k < 18);
    while (k > 0) {
        out[n++] = t[--k];
    }
    out[n] = 0;
}

/* ---------------------------------------------------------------------------------------------------- the sign-in */
static void Om_LoginError(const char *error, char *out, s32 max) {
    const char *s = "Could not sign in. Try again.";
    if (strcmp(error, "network") == 0) {
        s = "Could not reach the online service. Check your internet connection and try again.";
    } else if (strcmp(error, "server") == 0) {
        s = "The online service had a problem. Try again in a moment.";
    } else if (strcmp(error, "config") == 0) {
        s = "The game's online settings are wrong (the service's address).";
    } else if (strcmp(error, "denied") == 0) {
        s = "The sign-in was refused on the page.";
    } else if (strcmp(error, "expired") == 0) {
        s = "The code expired before it was approved. Try again.";
    } else if (strcmp(error, "banned") == 0) {
        s = "This account is suspended.";
    } else if (strcmp(error, "revoked") == 0) {
        s = "Your session was closed (signed out elsewhere, or by an administrator). Sign in again.";
    } else if (strcmp(error, "reused") == 0) {
        s = "Your saved session was used by another copy of the game and was closed for safety. Sign in again.";
    } else if (strcmp(error, "too_many_codes") == 0) {
        s = "Too many sign-in codes were asked for. Wait a few minutes and try again.";
    } else if (strcmp(error, "rate_limited") == 0) {
        s = "Too many tries. Wait a moment and try again.";
    } else if (strcmp(error, "bad_answer") == 0) {
        s = "The online service answered something the game did not understand. Try again later.";
    } else if (strcmp(error, "storage") == 0) {
        s = "The session could not be saved on this PC (the saves folder).";
    } else if (strcmp(error, "cancelled") == 0) {
        s = "The sign-in was cancelled.";
    } else if (strcmp(error, "headless") == 0) {
        s = "This copy of the game has no window: it cannot sign in.";
    }
    Ps_Copy(out, s, max);
}

static s32 Om_SignedIn(const PortLoginStatus *st) {
    return st->state == PORT_LOGIN_SIGNED_IN;
}

/* ------------------------------------------------------------------------------------------- the pop-up window */
static void Om_PopDraw(void) {
    char title[80], body[400], foot[120], a[40], b[40];
    f32 l = Ps_Left();
    if (sOmPop == POP_NEEDLOGIN) {
        Ps_CopyRaw(title, "Sign in first", 80);
        Ps_Copy(body, "Ranked, Friends, Customize, Shop and Inventory need your BTLeague account (Google). Sign in now, in Profile?", 400);
        Ps_Copy(a, "Sign in", 40);
    } else {
        Ps_CopyRaw(title, "Sign out?", 80);
        Ps_Copy(body, "To change the account. Ranked, Friends, Customize, Shop and Inventory lock again until you sign in.", 400);
        Ps_Copy(a, "Sign out", 40);
    }
    Ps_Copy(b, "Cancel", 40);
    Ps_CopyRaw(foot, "{X} ", 120);
    Ps_Cat(foot, a, 120);
    Ps_Cat(foot, "    {T} ", 120);
    Ps_Cat(foot, b, 120);
    Ps_Rect(l, 0.0f, 512.0f - l, 448.0f, Ps_Rgba(0, 0, 0, 0x60), Ps_Rgba(0, 0, 0, 0x60));
    Ps_Panel(TBO_KIT_WINDOW, 72.0f, 128.0f, 440.0f, 308.0f, 0x80);
    Ps_Align(1);
    Om_Row(256.0f, 152.0f, title, 0.8f, 340.0f, 1);
    Ps_Align(0);
    Om_FsBox(body, 90.0f, 172.0f, 422.0f, 0.6f, 17.0f, 0);
    Om_FsLine(256.0f, 280.0f, foot, 0.62f, 1, 0);
}

static void Om_PopInput(Pad *pad) {
    u32 pr = pad->gamePressed;
    if (pr & (PADG_CROSS | PADG_START)) {
        s32 kind = sOmPop;
        sOmPop = POP_NONE;
        Snd_PlaySe(1, 1);
        if (kind == POP_NEEDLOGIN) {
            sOmPage = OM_PROFILE;
            sOmCur[OM_HUB] = OM_ROW_PROFILE;
        } else if (kind == POP_SIGNOUT) {
            Port_Login_Logout();
            Port_OnlineProfile_Forget();
            printf("bt3: online menu: signed out%c", 10);
        }
    } else if (pr & (PADG_TRIANGLE | PADG_CIRCLE)) {
        sOmPop = POP_NONE;
        Snd_PlaySe(1, 2);
    }
}

/* ---------------------------------------------------------------------------------------------------- the drawing */
/* The first page: the nine entries as the Versus Menu's plates, all shown (the mock's style 0: bars 26 high, 27.5
   apart, letters ~0.73 of the game's, measured on the real Versus Menu in part 259); the title's emblem (Dragon Net
   Battle's icon); two passes, every plate / glyph / cursor / icon first, then the texts (part 263: no plate over an
   earlier row's letters). */
static void Om_DrawHub(s32 cur, s32 guest) {
    f32 left = Ps_Left();
    f32 s = (512.0f - 2.0f * left) / 512.0f;
    f32 y0 = 92.0f, step = 27.5f, half = 13.0f, k = 0.95f, textF = 84.0f;
    f32 maxEnd = 0.0f;
    s32 i;
    char text[40];

    Om_Icon(4, left + 4.0f * s, 2.0f, left + 64.0f * s, 62.0f);
    for (i = 0; i < OM_ROWS; i++) {
        f32 y = y0 + (f32)i * step;
        s32 on = i == cur, locked = guest && kOmNeedsAccount[i];
        /* the plate ends a little after the longest text (measured as drawn the frame before: any language, any
           shape of the window), its body stretched (texels 0..282), its rounded end (282..322) at the game's size */
        f32 end = sOmTextEnd > 0.0f ? sOmTextEnd + 22.0f * s : left + 322.0f * s;
        f32 cap = 40.0f * s * half / 15.0f;
        if (end > left + 322.0f * s) {
            end = left + 322.0f * s;
        }
        Om_TexA(sOmBars, on ? 1 : 0, Ps_X(left), y - half, Ps_X(end - cap), y + half, 0, 0, 282, 32, locked ? 0x50 : 0x80);
        Om_TexA(sOmBars, on ? 1 : 0, Ps_X(end - cap), y - half, Ps_X(end), y + half, 282, 0, 322, 32, locked ? 0x50 : 0x80);
        if (on) { /* the plate's glyphs (a row of 4, a few frames each) and the ladybug */
            s32 row = (sOmFrames / 8) % 4;
            Om_TexA(sOmCursor, 2, Ps_X(end - 72.0f * s), y - half / 3.0f, Ps_X(end - 10.0f * s), y + half / 3.0f, 0, row * 16, 64,
                    row * 16 + 16, 0x40);
            Om_Bug(left + 8.0f * s, y - half - 6.0f, left + 8.0f * s + 2.0f * half + 12.0f, y + half + 6.0f);
        }
        sOmRgb = on ? 0x80 : (kOmIcon[i] >= 0 ? 0x68 : 0x50); /* (part 267: every icon dimmed when its row is not chosen) */
        sOmIconOn = on;
        Om_Icon(kOmIcon[i], left + 48.0f * s, y - half - 1.0f, left + 48.0f * s + 2.0f * half, y + half + 1.0f);
        sOmRgb = 0x80;
        sOmIconOn = 0;
    }
    for (i = 0; i < OM_ROWS; i++) {
        f32 y = y0 + (f32)i * step, tx = left + textF * s, w;
        s32 on = i == cur, locked = guest && kOmNeedsAccount[i];
        Ps_CopyRaw(text, kOmItem[i], 40);
        w = Om_Row(tx, y, text, k, 260.0f * s - (textF - 47.0f) * s, on ? 1 : locked ? 4 : 0);
        if (tx + w > maxEnd) {
            maxEnd = tx + w;
        }
    }
    sOmTextEnd = maxEnd;
}

/* Top right: with an account, the online Zeni (the card of Evolution Z's shop and the wallet's amount) and the rank
   letter with the points (the mock's places); without one, whether a session is being looked at. The nick goes under
   the model's feet (the mock's part 263), or here when no model is shown. */
static void Om_DrawTop(const PortLoginStatus *st, const PortOnlineProfile *pr, s32 model) {
    char t[40];
    if (!Om_SignedIn(st)) {
        Ps_CopyRaw(t, st->state == PORT_LOGIN_CHECKING ? "Checking your session..." : "Not signed in", 40);
        Ps_Align(2);
        Ps_Text(498.0f, 14.0f, t, 0.6f, 200.0f, 4);
        Ps_Align(0);
        return;
    }
    if (pr->hasZeni) {
        Om_TexA(sOmZeni, 2, Ps_X(468.0f), 8.0f, Ps_X(498.0f), 38.0f, 0, 0, 64, 64, 0x80);
        Om_Num(t, pr->zeni, 1, 1);
        Ps_Align(2);
        Ps_Text(464.0f, 11.0f, t, 0.8f, 120.0f, 0);
        Ps_Align(0);
    }
    if (pr->state == PORT_OPROF_READY) {
        char u[24];
        s32 r = pr->rank == 'Z' ? PS_RANK_Z : pr->rank == 'S' ? PS_RANK_S : pr->rank == 'A' ? PS_RANK_A : pr->rank == 'B' ? PS_RANK_B
              : pr->rank == 'C' ? PS_RANK_C : pr->rank == 'D' ? PS_RANK_D : -1;
        if (r >= 0) {
            Ps_Rank(r, 483.0f, 57.0f, 34.0f, 0x80);
        }
        Om_Num(t, pr->points, 1, 1);
        Ps_Copy(u, "pts", 24);
        Ps_Cat(t, " ", 40);
        Ps_Cat(t, u, 40);
        Ps_Align(2);
        Ps_Text(r >= 0 ? 464.0f : 498.0f, 47.0f, t, 0.6f, 120.0f, 3);
        Ps_Align(0);
    } else if (pr->state == PORT_OPROF_LOADING) {
        Ps_Align(2);
        Ps_Text(498.0f, 47.0f, pr->waking > 0 ? "The online service is waking up..." : "Loading your profile...", 0.5f, 200.0f, 4);
        Ps_Align(0);
    }
    Ps_CopyRaw(t, pr->state == PORT_OPROF_READY && pr->nick[0] != 0 ? pr->nick : st->nick, 40);
    Ps_Align(model ? 1 : 2);
    if (model) {
        Om_Row(373.0f, 325.0f, t, 0.72f, 200.0f, 0);
    } else {
        Ps_Text(498.0f, 80.0f, t, 0.6f, 200.0f, 0);
    }
    Ps_Align(0);
}

/* One button in the middle of a full page's window (the sign-in page's): the chosen pill, the ladybug, its text. */
static void Om_CenterButton(const char *text, f32 y) {
    Om_Pill(150.0f, 362.0f, y, 13.0f, 1, 0x80);
    Om_Bug(146.0f, y - 15.0f, 174.0f, y + 15.0f);
    Ps_Align(1);
    Om_Row(266.0f, y, text, 0.85f, 180.0f, 1);
    Ps_Align(0);
}

/* Profile: the sign-in (part 297's page). With an account, its nick and Sign out; the rest of Profile (the favourite,
   the map, the nick): coming soon. */
static void Om_DrawProfile(const PortLoginStatus *st) {
    f32 l = 40.0f, x0 = l + 8.0f, x1 = 512.0f - l - 8.0f, mid = 256.0f;
    char t[400], u[60];
    const char *head = "Not signed in";
    Om_FullPanel(l);
    t[0] = 0;
    switch (st->state) {
    case PORT_LOGIN_CHECKING:
        head = "Checking your saved session...";
        if (st->waking > 0) {
            Ps_Copy(t, "The online service is waking up (this can take up to a minute)...", 400);
        }
        break;
    case PORT_LOGIN_STARTING:
        head = "Asking the online service for a code...";
        if (st->waking > 0) {
            Ps_Copy(t, "The online service is waking up (this can take up to a minute)...", 400);
        }
        break;
    case PORT_LOGIN_WAITING:
        head = "Approve this code in your browser";
        break;
    case PORT_LOGIN_SIGNED_IN:
        head = "Signed in";
        Ps_Copy(t, "Your BTLeague account stays signed in on this PC until you sign out. Your favourite character, favourite map and nick: coming soon.", 400);
        break;
    case PORT_LOGIN_ERROR:
        head = "Could not sign in";
        Om_LoginError(st->error, t, 400);
        break;
    default:
        Ps_Copy(t, "Sign in with your BTLeague account (Google) to play online. Your browser opens BTLeague's page: sign in there and approve the code this screen shows.", 400);
        break;
    }
    Ps_Align(1);
    Ps_Text(mid, 70.0f, (char *)head, 0.75f, 380.0f, st->state == PORT_LOGIN_ERROR ? 4 : st->state == PORT_LOGIN_SIGNED_IN ? 5 : 2);
    Ps_Align(0);
    if (st->state == PORT_LOGIN_SIGNED_IN || (st->state == PORT_LOGIN_ERROR && st->nick[0] != 0)) {
        char n[80];
        Ps_Copy(n, "Account:", 80);
        Ps_Cat(n, " ", 80);
        Ps_Cat(n, st->nick, 80);
        Ps_Align(1);
        Om_Row(mid, 112.0f, n, 0.95f, 380.0f, 0);
        Ps_Align(0);
    }
    if (st->state == PORT_LOGIN_WAITING) {
        char code[16];
        Ps_CopyRaw(code, st->userCode, 16);
        Ps_Align(1);
        Om_Row(mid, 128.0f, code, 2.0f, 380.0f, 1);
        Ps_Align(0);
        Ps_Copy(t, st->browserOpened ? "The page opened in your browser. If it did not, open this address:" : "Open this address in your browser:", 400);
        Om_FsBox(t, x0 + 16.0f, 158.0f, x1 - 16.0f, 0.55f, 15.0f, 0);
        Ps_Align(1);
        Ps_Text(mid, 190.0f, (char *)st->url, 0.45f, 400.0f, 3);
        Ps_Align(0);
        Ps_Copy(t, "Time left:", 400);
        Ps_Cat(t, " ", 400);
        Om_Num(u, st->secondsLeft / 60, 1, 0);
        Ps_Cat(t, u, 400);
        Ps_Cat(t, ":", 400);
        Om_Num(u, st->secondsLeft % 60, 2, 0);
        Ps_Cat(t, u, 400);
        Ps_Align(1);
        Ps_Text(mid, 212.0f, t, 0.55f, 300.0f, 0);
        Ps_Align(0);
    } else if (t[0] != 0) {
        Om_FsBox(t, x0 + 16.0f, st->state == PORT_LOGIN_SIGNED_IN ? 140.0f : 112.0f, x1 - 16.0f, 0.6f, 17.0f, 0);
    }
    {   /* the page's one button */
        const char *b = st->state == PORT_LOGIN_NONE ? "Sign in with Google"
                      : st->state == PORT_LOGIN_STARTING || st->state == PORT_LOGIN_WAITING ? "Cancel"
                      : st->state == PORT_LOGIN_SIGNED_IN ? "Sign out"
                      : st->state == PORT_LOGIN_ERROR ? "Try again" : "";
        if (b[0] != 0) {
            char items[40];
            Ps_CopyRaw(items, b, 40);
            Om_CenterButton(items, 300.0f);
        }
    }
}

/* An entry that is not made yet: its page says so (no data, nothing asked of any service). */
static void Om_DrawSoon(void) {
    Om_FullPanel(40.0f);
    Ps_Align(1);
    Om_Row(256.0f, 170.0f, "Coming soon", 1.6f, 380.0f, 1);
    Ps_Text(256.0f, 214.0f, "This part of Dragon Online is not ready yet.", 0.6f, 380.0f, 4);
    Ps_Align(0);
}

/* The page's title (a whole line: translated as drawn). */
static void Om_Title(char *out) {
    if (sOmPage == OM_SOON) {
        Ps_CopyRaw(out, kOmItem[sOmSoon], 40);
    } else {
        Ps_CopyRaw(out, sOmPage == OM_PROFILE ? "Profile" : "Online", 40);
    }
}

/* The lower box's line for the page (English: Om_LowBox translates it whole). */
static void Om_Help(const PortLoginStatus *st, char *out) {
    s32 c = sOmCur[OM_HUB];
    const char *s = "";
    switch (sOmPage) {
    case OM_HUB:
        if (!Om_SignedIn(st) && kOmNeedsAccount[c]) {
            s = "Ranked, Friends, Customize, Shop and Inventory need your BTLeague account (Google). Sign in in Profile.";
            break;
        }
        switch (c) {
        case 0:
            s = "Quick match: 2 vs 2 (Free for all: coming soon).";
            break;
        case 1:
            s = "Ranked: 2 vs 2 with New mechanics always on. Search by rank and connection quality, see the ranking (the top 100 and your own top) and the rules. Only ranked matches give online Zeni.";
            break;
        case 2:
            s = "Create a lobby with every Tag Team rule (revive, fusion, New mechanics, time) and share its code, or join one with a code. Up to 8: 4 fight and 4 watch; no points.";
            break;
        case 3:
            s = "Invite a player by his nick to search together.";
            break;
        case 4:
            s = "Your friends (up to 10) and pending requests.";
            break;
        case 5:
            s = "Skins and accessories on your characters.";
            break;
        case 6:
            s = "This season's shop: accessories and skins, from common to legendary, paid with the online Zeni you win in ranked. Your favourite character shows each piece.";
            break;
        case 7:
            s = "What you own: accessories and skins.";
            break;
        default:
            s = Om_SignedIn(st) ? "Your profile: your BTLeague account (sign out to change it). Your nick, favourite character and map: coming soon."
                                : "Sign in with your BTLeague account (Google).";
            break;
        }
        break;
    case OM_PROFILE:
        s = st->state == PORT_LOGIN_WAITING ? "Sign in on BTLeague's page with Google and approve the code shown here. {X} cancels."
            : st->state == PORT_LOGIN_SIGNED_IN ? "{X} sign out (to change the account). {T} back."
            : st->state == PORT_LOGIN_ERROR ? "{X} try again. {T} back."
            : st->state == PORT_LOGIN_NONE ? "{X} sign in: your browser opens BTLeague's page. {T} back."
                                           : "A moment... {T} back.";
        break;
    case OM_SOON:
        s = "Coming in a later version of the game. {T} back.";
        break;
    }
    Ps_CopyRaw(out, s, 400);
}

/* --------------------------------------------------------------------------------------------- the pages' input */
static void Om_HubEnter(const PortLoginStatus *st) {
    s32 c = sOmCur[OM_HUB];
    if (!Om_SignedIn(st) && kOmNeedsAccount[c]) {
        sOmPop = POP_NEEDLOGIN;
        Snd_PlaySe(1, 7);
    } else if (c == OM_ROW_PROFILE) {
        sOmPage = OM_PROFILE;
        Snd_PlaySe(1, 1);
    } else {
        sOmSoon = c;
        sOmPage = OM_SOON;
        Snd_PlaySe(1, 1);
    }
}

static void Om_ProfileInput(Pad *pad, const PortLoginStatus *st) {
    if (pad->gamePressed & PADG_CROSS) {
        if (st->state == PORT_LOGIN_NONE || st->state == PORT_LOGIN_ERROR) {
            /* (a network error of a saved session: renewed again; else a new sign-in) */
            if (st->state == PORT_LOGIN_ERROR && strcmp(st->error, "network") == 0 && st->nick[0] != 0 ? Port_Login_Resume() : Port_Login_Start()) {
                printf("bt3: online menu: sign-in asked%c", 10);
                Snd_PlaySe(1, 1);
            } else {
                Snd_PlaySe(1, 7);
            }
        } else if (st->state == PORT_LOGIN_STARTING || st->state == PORT_LOGIN_WAITING) {
            Port_Login_Cancel();
            printf("bt3: online menu: sign-in cancelled%c", 10);
            Snd_PlaySe(1, 2);
        } else if (st->state == PORT_LOGIN_SIGNED_IN) {
            sOmPop = POP_SIGNOUT;
            Snd_PlaySe(1, 1);
        } else {
            Snd_PlaySe(1, 7);
        }
    } else if (pad->gamePressed & PADG_TRIANGLE) {
        if (st->state == PORT_LOGIN_STARTING || st->state == PORT_LOGIN_WAITING) {
            Port_Login_Cancel();
        }
        sOmPage = OM_HUB;
        Snd_PlaySe(1, 2);
    }
}

/* ---------------------------------------------------------------------------------------------------- the model */
/* The viewer's look (the approved mock's numbers, part 259: farther, lower, almost level; the large and giant models
   brought to 2750). */
static void Om_ViewStart(void) {
    sOmView = Port_View4SelBegin(1, 1);
    sOmShowing = -1;
    if (sOmView) {
        Port_View4SelMenuLook(1, 1500, 0, 1500, 4800, -800, 8, 2750);
    }
}

/* Once a frame: the favourite in place 1 (my place: the right stick turns it), the favourite map behind; no favourite any
   more = the viewer started again (it has no way to empty a place). */
static void Om_ViewFrame(Pad *pad, s32 fav, s32 map) {
    if (sOmView && sOmShowing >= 0 && fav < 0) {
        Port_View4SelEnd(1);
        Om_ViewStart();
    }
    if (!sOmView) {
        return;
    }
    Port_View4SelMap(map);
    if (fav >= 0) {
        Port_View4SelWant(1, fav, 0);
    }
    sOmShowing = fav;
    Port_View4SelFrame(pad->gameRight[0]);
}

/* ------------------------------------------------------------------------------------------------ the test driver */
/* (testing) BT3_OM_SCRIPT=<steps>: the menu's own buttons pressed by the program, so a copy with a window can be looked
   at without anybody at it. Steps, comma separated: wN wait N frames, cN the page's cursor to row N, x t o s press
   Cross / Triangle / Circle / Start, pN print "shot N" (the test takes its picture), gN wait for the sign-in's state N
   (PORT_LOGIN_*), m wait for the profile and the model (or none), q end the program (exit 0). Refused (exit 3) unless
   BT3_BACKEND_URL is a local test backend (http://127.0.0.1:<port>): a test never reaches the real service. */
static char sOmScr[400] PORT_HOST;
static s32 sOmScrOn PORT_HOST = -1, sOmScrAt PORT_HOST, sOmScrWait PORT_HOST, sOmScrUntil PORT_HOST = -1, sOmScrT PORT_HOST;
static s32 Om_ScrNum(void) {
    s32 v = 0;
    while (sOmScr[sOmScrAt] >= '0' && sOmScr[sOmScrAt] <= '9') {
        v = v * 10 + (sOmScr[sOmScrAt] - '0');
        sOmScrAt++;
    }
    return v;
}
static void Om_Script(Pad *pad, const PortLoginStatus *st, const PortOnlineProfile *pr) {
    char op;
    if (sOmScrOn < 0) {
        sOmScrOn = Port_OnlineProfile_TestScript(sOmScr, 400);
        sOmScrAt = 0;
        if (sOmScrOn) {
            if (!Port_OnlineProfile_TestLocal()) {
                printf("bt3: online menu: test script refused: BT3_BACKEND_URL is not http://127.0.0.1:<port>%c", 10);
                Port_OnlineProfile_TestEnd(3);
            }
            printf("bt3: online menu: test script on%c", 10);
        }
    }
    if (!sOmScrOn) {
        return;
    }
    if (sOmScrWait > 0) {
        sOmScrWait--;
        return;
    }
    if (sOmScrUntil >= 0) {
        s32 done = sOmScrUntil == 100 ? (!Om_SignedIn(st) || pr->state == PORT_OPROF_ERROR ||
                                         (pr->state == PORT_OPROF_READY && (pr->favChara < 0 || Port_View4SelShown(1, NULL, NULL) == pr->favChara)))
                                      : st->state == sOmScrUntil;
        if (done) {
            sOmScrUntil = -1;
        } else if (++sOmScrT > 3600) {
            Port_OnlineProfile_TestSay("test script: still waiting after 60 s, step", sOmScrAt);
            Port_OnlineProfile_TestEnd(4);
        } else {
            return;
        }
    }
    while (sOmScr[sOmScrAt] == ',' || sOmScr[sOmScrAt] == ' ') {
        sOmScrAt++;
    }
    op = sOmScr[sOmScrAt];
    if (op == 0) {
        return;
    }
    sOmScrAt++;
    switch (op) {
    case 'w':
        sOmScrWait = Om_ScrNum();
        break;
    case 'c':
        sOmCur[sOmPage] = Om_ScrNum() % OM_ROWS;
        break;
    case 'x':
        pad->gamePressed |= PADG_CROSS;
        break;
    case 't':
        pad->gamePressed |= PADG_TRIANGLE;
        break;
    case 'o':
        pad->gamePressed |= PADG_CIRCLE;
        break;
    case 's':
        pad->gamePressed |= PADG_START;
        break;
    case 'p':
        Port_OnlineProfile_TestSay("shot", Om_ScrNum());
        break;
    case 'g':
        sOmScrUntil = Om_ScrNum();
        sOmScrT = 0;
        break;
    case 'm':
        sOmScrUntil = 100;
        sOmScrT = 0;
        break;
    case 'q':
        Port_OnlineProfile_TestEnd(0);
        break;
    default:
        break;
    }
}

/* ---------------------------------------------------------------------------------------------------- the screen */
static void Om_Load(void) {
    void *icons;
    sOmWin = Sprite_Unpack(MPACK_AT(gMenuArc5, 1), NULL, NULL);
    icons = MPACK_AT(sOmWin, 24);
    Res_RelocateOffsets(&icons, icons, icons);
    IconWin_Init(MPACK_AT(sOmWin, 23), icons);
    IconWin_PortHideWords();
    IconWin_Open();
    sOmBg = Om_Res(sOmWin, 1);                                  /* the Duel menu's sky (only when the viewer is not up) */
    sOmBars = Om_Res(sOmWin, 6);                                /* the Versus Menu's plates */
    sOmCursor = Om_Res(sOmWin, 7);                              /* its cursor and glyphs */
    sOmPanel = Om_Res(sOmWin, 9);                               /* its window body */
    sOmMain = Om_Section(gProgress->baseFile + 1, 2);           /* the main menu's screen */
    sOmIcons = Om_Res(sOmMain, 7);                              /* its icons */
    sOmTrBars = Om_SectionPack(gProgress->baseFile + 13, 1, 7); /* Ultimate Training's pills */
    sOmBug = Om_SectionPack(gProgress->baseFile + 3, 1, 3);     /* Ultimate Battle's ladybug */
    sOmZeni = Om_SectionPack(gProgress->baseFile + 4, 2, 4);    /* Evolution Z's shop: the Zeni card */
    sOmDc = Om_SectionPack(gProgress->baseFile + 0xB, 1, 10);   /* the Data Center: its cursor */
    sOmHist = Om_SectionPack(gProgress->baseFile + 0xC, 1, 8);  /* Dragon History: its cursor */
    sOmRanks = Ps_RanksLoad();                                  /* Mission 100's rank letters (part 260) */
}

static void Om_Free(void) {
    IconWin_Term();
    if (sOmRanks) {
        Ps_RanksFree();
    }
    if (sOmHist != NULL) {
        Heap_Free(sOmHist);
    }
    if (sOmDc != NULL) {
        Heap_Free(sOmDc);
    }
    if (sOmZeni != NULL) {
        Heap_Free(sOmZeni);
    }
    if (sOmBug != NULL) {
        Heap_Free(sOmBug);
    }
    if (sOmTrBars != NULL) {
        Heap_Free(sOmTrBars);
    }
    if (sOmMain != NULL) {
        Heap_Free(sOmMain);
    }
    if (sOmWin != NULL) {
        Heap_Free(sOmWin);
    }
    sOmWin = sOmMain = sOmBg = sOmBars = sOmCursor = sOmIcons = sOmTrBars = sOmPanel = sOmBug = sOmZeni = sOmDc = sOmHist = NULL;
    sOmRanks = 0;
}

static s32 Om_Run(void) {
    s32 leaving = 0;
    PortLoginStatus st;
    PortOnlineProfile pr;
    char help[400], title[40];

    sOmPage = OM_HUB;
    memset(sOmCur, 0, sizeof(sOmCur));
    sOmPop = POP_NONE;
    sOmFrames = 0;
    sOmTextEnd = 0.0f;
    Om_Load();
    Om_ViewStart();
    if (!sOmResumed && Port_Login_Allowed()) { /* the saved session, without asking anything */
        PortLoginStatus s0;
        Port_Login_Status(&s0);
        sOmResumed = 1;
        if (s0.state == PORT_LOGIN_NONE && !s0.busy) {
            Port_Login_Resume();
        }
    }
    Port_Login_Status(&st);
    sOmLastLogin = st.state;
    if (Om_SignedIn(&st)) { /* (the numbers may have changed since the menu was last up) */
        Port_OnlineProfile_Ask();
    }
    printf("bt3: online menu: open (model viewer %d)%c", (int)sOmView, 10);
    ColorFade_StartIn(0, 0, 0, 0x14);
    while (1) {
        Pad *pad;
        s32 live, guest, fav, model;

        Job_Run();
        Gfx_BeginFrame();
        Pad_Update();
        pad = &gPad[0];
        Snd_Update();
        ColorFade_Update();
        live = !leaving && ColorFade_IsInDone();
        Ps_PromptsClear();
        Port_Login_Status(&st);
        Port_OnlineProfile_Step();
        if (st.state != sOmLastLogin) { /* a sign-in that ended: the profile; signed out (or lost): forgotten */
            Port_OnlineProfile_TestSay("sign-in state", st.state); /* (its log line, at once) */
            if (st.state == PORT_LOGIN_SIGNED_IN) {
                Port_OnlineProfile_Ask();
            } else if (sOmLastLogin == PORT_LOGIN_SIGNED_IN && st.state != PORT_LOGIN_CHECKING) {
                Port_OnlineProfile_Forget();
            }
            sOmLastLogin = st.state;
        }
        Port_OnlineProfile_Get(&pr);
        guest = !Om_SignedIn(&st);
        if (live) {
            Om_Script(pad, &st, &pr);
        }

        if (live && sOmPop != POP_NONE) {
            Om_PopInput(pad);
        } else if (live) {
            switch (sOmPage) {
            case OM_HUB:
                Ps_Move(&sOmCur[OM_HUB], OM_ROWS);
                if (pad->gamePressed & PADG_CROSS) {
                    Om_HubEnter(&st);
                } else if (pad->gamePressed & PADG_TRIANGLE) {
                    Snd_PlaySe(1, 2);
                    leaving = 1;
                    ColorFade_StartOut(0, 0, 0, 0x14);
                }
                break;
            case OM_PROFILE:
                Om_ProfileInput(pad, &st);
                break;
            case OM_SOON:
                if (pad->gamePressed & (PADG_TRIANGLE | PADG_CIRCLE | PADG_CROSS)) {
                    sOmPage = OM_HUB;
                    Snd_PlaySe(1, 2);
                }
                break;
            default:
                break;
            }
        }

        /* the model: the favourite of a signed-in account, over its favourite map */
        fav = !guest && pr.state == PORT_OPROF_READY ? pr.favChara : -1;
        Om_ViewFrame(pad, fav, !guest && pr.state == PORT_OPROF_READY ? pr.favMap : -1);
        model = sOmView && fav >= 0 && sOmPage == OM_HUB;

        /* ---- the picture ---- */
        Port_MenuPage(52);
        Ps_PageSet();
        if (sOmView) {
            Port_View4SelDraw();
        } else if (sOmBg != NULL) {
            Port_MenuFill(1);
            Sprite_DrawPicture(sOmBg, 0, 0, 0x80);
            Port_MenuFill(0);
        }
        IconWin_Draw();
        Ps_PageSet();
        Ps_Align(0);
        Om_Title(title);
        Ps_HeadingKind(70.0f, Ps_TextTop(32.0f, 1.3f), title, 1.3f, 260.0f, 0x80, 5);
        switch (sOmPage) {
        case OM_HUB:
            Om_DrawHub(sOmCur[OM_HUB], guest);
            break;
        case OM_PROFILE:
            Om_DrawProfile(&st);
            break;
        case OM_SOON:
            Om_DrawSoon();
            break;
        }
        Om_DrawTop(&st, &pr, model);
        Om_Help(&st, help);
        Om_LowBox(help);
        if (sOmPop != POP_NONE) {
            Om_PopDraw();
        }
        Om_Prompts(sOmPage != OM_SOON);
        ColorFade_Draw();
        Port_MenuPage(0);
        File_Stub264D90();
        Gfx_EndFrame(1);
        Dma_Flush();
        sOmFrames++;
        if (leaving && ColorFade_IsOutDone()) {
            break;
        }
    }
    sceGsSyncPath(0, 0);
    if (st.state == PORT_LOGIN_STARTING || st.state == PORT_LOGIN_WAITING) {
        Port_Login_Cancel();
    }
    if (sOmView) {
        Port_View4SelEnd(1);
        sOmView = 0;
    }
    Om_Free();
    printf("bt3: online menu: closed%c", 10);
    return 0;
}

s32 PortOnlineMenu_Run(void) {
    return Om_Run();
}
#endif
