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
 *    favourite (or no account): no model; (part R6b) in a group, the partner's favourite to the right of it and farther
 *    back with his nick over it (his public profile, gs/online_profile.c Port_OnlineProfile_MateFav), none without one;
 *  - top right, with an account: the online Zeni (the wallet), the rank letter and the points, the nick under the
 *    model's feet (gs/online_profile.c: GET /tagteam/auth/me and /tagteam/me/wallet);
 *  - without an account Ranked, Invite, Friends, Customize, Shop and Inventory are locked (a window says why and opens Profile);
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
#include "../../port/src/gs/net_hub.h"
#include "../../port/src/gs/online_friends.h" /* (part friends) */
#include "../../port/src/gs/online_raffle.h" /* (part sorteo15) */
#include "menu/port_shop.h" /* (parts G1-G3) Shop, Inventory, Customize: src/menu/port_shop.c */
#define PORT_SHOP_GAME_SIDE
#include "../../port/src/gs/net_shop.h"

/* gs_input.c: the PC keyboard on a keyboard page (as Tenkaichi Budokai Online's keypads and the approved mock's) */
extern void PortTbo_TextMode(int on);
extern int PortTbo_TextRead(void);
extern void PortTbo_PasteText(void);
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
extern void Port_View4SelMenuMate(s32 px, s32 pz); /* (part R6b) */

enum { OM_HUB, OM_PROFILE, OM_SOON, OM_INVITE, OM_KEYS, /* (part R6: Invite and its keyboard) */
       OM_QUICK, OM_RANKED, OM_RSEARCH, OM_SEARCH, OM_FOUND, OM_ROOM, /* (part R4: online_mm.c) */
       OM_LOBBY, OM_LKEYS, OM_LROOM, OM_LGO, /* (part Lobby: online_lobby.c) */
       OM_STORE, /* (parts G1-G3: port_shop.c's pages; integration 10: last, so the test driver's page numbers uN of R4 stay) */
       OM_FRIENDS, /* (part friends: online_friends.c; after the others, their numbers stay) */
       OM_RANKING, OM_RULES, /* (part menus12: online_rank.c; after the others, their numbers stay) */
       OM_RAFFLE, /* (part sorteo15: the weekly draw's help, online_raffle.c; last, the numbers before it stay) */
       OM_TV, /* (part tv15: online_tv.c; after the others, their numbers stay) */
       OM_PAGES };
/* (part menus12) Ranked > Ranking, Ranked > Rules and the first page's Top 10: src/menu/online_rank.c */
static void OmRk_EnterRanking(void);
static void OmRk_EnterRules(void);
static void OmRk_Help(char *out);
/* (part tv15) the TV of replays: src/menu/online_tv.c */
static void OmTv_Enter(void);
static void OmTv_Help(char *out);
static void OmTv_DrawIcon(void);
/* (part menus12) Profile with an account, editable: src/menu/online_prof.c */
static void OmPf_Enter(void);
static void OmPf_Help(char *out);
static void OmPf_KeysDone(void);
static void OmPf_ScriptCursor(s32 n);
/* (part friends) Friends, the friend request's notice, the lobby's "invite a friend": src/menu/online_friends.c */
static void OmFr_Enter(void);
static void OmFr_Help(char *out);
static s32 OmFr_NoticeOn(void);
static void OmFr_NoticeDraw(void);
static void OmFr_NoticeInput(Pad *pad);
static void OmFr_KeysDone(void);
static void OmFr_HubEvent(const PortHubEvent *e);
static s32 OmFr_ScriptDone(s32 u);
static s32 OmFr_ScriptKind(char op);
static void OmFr_ScriptCursor(s32 n);
static void OmFr_PickOpen(const char *code);
static s32 OmFr_PickUp(void);
static void OmFr_PickInput(Pad *pad);
extern char *strstr(const char *s, const char *find);
static s32 sOmKeyFor PORT_HOST;       /* the keyboard is for: 0 Invite (part R6), 1 Add friend (part friends) */
static s32 sOmToastFriends PORT_HOST; /* the toast is about friends (its title "Friends", not "Group") */
static s32 sOmToastRaffle PORT_HOST;  /* (part sorteo15) the toast is the weekly draw's (its title "Weekly draw") */
/* (part sorteo15) the weekly draw: src/menu/online_raffle.c, included below (before Profile) */
static void OmRf_Frame(void);
static void OmRf_DrawTop(const PortLoginStatus *st);
static s32 OmRf_HubInput(Pad *pad, const PortLoginStatus *st);
static void OmRf_Draw(void);
static void OmRf_Input(Pad *pad);
static void OmRf_Help(char *out);
static s32 OmRf_NoticeOn(void);
static void OmRf_NoticeDraw(void);
static s32 OmRf_NoticeInput(Pad *pad);
static s32 OmRf_ScriptDone(s32 n);
/* (part R4) Quick Match and Ranked connected to the matchmaker: src/menu/online_mm.c, included below (after the model) */
static void OmMm_Title(char *out);
static void OmMm_Help(char *out);
static void OmMm_Enter(s32 row);
static void OmMm_Event(const PortHubEvent *e);
/* (part Lobby) the Lobby by code: src/menu/online_lobby.c, included below (after the test driver) */
static void OmLb_Enter(void);
static void OmLb_Title(char *out);
static void OmLb_Help(char *out);
static s32 OmLb_ScriptOp(char op);
static s32 OmLb_ScriptBusy(void);
/* (part lobbyfull) the group partner's lobby offer (the Hub's "partyLobby"): its notice, START joins */
static void OmLb_OfferTake(const char *text);
static void OmLb_OfferDraw(void);
static s32 OmLb_OfferInput(Pad *pad);
enum { POP_NONE, POP_NEEDLOGIN, POP_SIGNOUT };
#define OM_ROWS 9
#define OM_ROW_LOBBY 2
#define OM_ROW_INVITE 3
#define OM_ROW_PROFILE 8
#define OM_INVITE_ROWS 3

typedef struct {
    s32 flags, x0, y0, x1, y1, u0, v0, u1, v1, tex, r, g, b, a;
} OmSpr; /* (the layout of the game's LoadSprite, sys/loading.h) */

/* The entries, in the owner's order (an array of letters: no table of pointers in the game's code). */
static const char kOmItem[OM_ROWS][16] = { "Quick Match", "Ranked", "Lobby", "Invite", "Friends", "Customize", "Shop", "Inventory", "Profile" };
/* Each entry's icon (the mock's choice, parts 263 / 267): >= 0 the main menu's item n (3 Ultimate Battle's, 2 the World
   Tournament's mask, 7 the computer, 5 the capsule, 8 the book), -2 the Zeni card, -3 the rank letter Z, -8 the Data
   Center's cursor (Capsule Corp.), -9 Dragon History's cursor (the staff). */
static const s32 kOmIcon[OM_ROWS] = { 3, -3, 2, -8, 7, 5, -2, -9, 8 };
/* The entries locked without an account (ONLINE_DECISIONS: ranked, shop, friends, inventory, customize; part R6:
   invite too, "sin cuenta (guest) no puede invitar ni recibir": the Hub refuses a guest's invitation; part Lobby: the
   lobby too, its meeting point takes a signed-in account's token). */
/* (part menus12; the owner, 2026-11-29: "lobby y quickmatch, los que no tengan cuenta lo unico que pueden hacer es eso")
   Quick Match and Lobby are open without an account (a guest-<number> of the Worker); Profile only signs in. */
static const s32 kOmNeedsAccount[OM_ROWS] = { 0, 1, 0, 1, 1, 1, 1, 1, 0 };
static s32 sOmHubGuest PORT_HOST; /* (part menus12) the Hub connected as a guest (no account) */

/* The screens' pictures, read from the disc when the menu opens and let go when it closes (the game's heap). */
static void *sOmWin PORT_HOST, *sOmMain PORT_HOST, *sOmBg PORT_HOST, *sOmBars PORT_HOST, *sOmCursor PORT_HOST;
static void *sOmIcons PORT_HOST, *sOmTrBars PORT_HOST, *sOmPanel PORT_HOST, *sOmBug PORT_HOST, *sOmZeni PORT_HOST;
static void *sOmDc PORT_HOST, *sOmHist PORT_HOST;
static void *sOmMsgTex PORT_HOST; /* (part randsel) the main menu's message window (its light border 0, its body 1) */
static s32 sOmFsDry PORT_HOST;    /* (part randsel) Om_FsBox only counts its lines */
static s32 sOmRanks PORT_HOST; /* Ps_RanksLoad succeeded */
static s32 sOmRgb PORT_HOST = 0x80; /* the tint the icons are drawn with: dimmed when their row is not chosen */
static u32 sOmTint PORT_HOST;       /* (part randsel) 0, or 0xBBGGRR: the colour the next sprites are drawn with (the Lobby's bars) */
static s32 sOmIconOn PORT_HOST, sOmFrames PORT_HOST;
static f32 sOmTextEnd PORT_HOST; /* (page x where the longest row's text ended, as last drawn: the plates end after it) */

static s32 sOmPage PORT_HOST, sOmCur[OM_PAGES] PORT_HOST;
static s32 sOmSoon PORT_HOST; /* OM_SOON: the entry it is for */
static s32 sOmPop PORT_HOST;
static s32 sOmResumed PORT_HOST;   /* the saved session was looked at once this run */
static s32 sOmLastLogin PORT_HOST; /* the sign-in's state last frame (a new sign-in asks for the profile) */
/* the model: the viewer started, the character it was asked to show (-1 none) */
static s32 sOmView PORT_HOST, sOmShowing PORT_HOST;
static s32 sOmModelAway PORT_HOST; /* (part menus12) the model moved out of the picture (Ranked > Ranking / Rules) */
static s32 sOmMateShowing PORT_HOST; /* (part R6b) the group partner's favourite asked of place 3 (-1 none) */
static s32 sOmMateSaid PORT_HOST = -1;
/* (part R6) the Hub (connected while the menu is up with an account), the nick to invite, the keyboard, the notice */
static s32 sOmHubAsked PORT_HOST;     /* Port_Hub_Connect was asked this time the menu is up */
static char sOmNick[20] PORT_HOST;    /* the nick in Invite's field */
static char sOmKeyBuf[20] PORT_HOST;  /* the keyboard's text */
static s32 sOmKeyLen PORT_HOST, sOmKeyCur PORT_HOST, sOmKeyLower PORT_HOST, sOmTyping PORT_HOST;
static char sOmToast[160] PORT_HOST;  /* a short notice at the bottom left (no buttons), sOmToastT frames more */
static s32 sOmToastT PORT_HOST;
static u16 sOmStartTag[8] PORT_HOST;  /* the font's START icon's tag name ([0] = 0: none, the word START is written) */
static s32 sOmStartLooked PORT_HOST;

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
    if (sOmTint != 0) {
        s[0].r = (s32)(sOmTint & 0xFFu);
        s[0].g = (s32)(sOmTint >> 8 & 0xFFu);
        s[0].b = (s32)(sOmTint >> 16 & 0xFFu);
    }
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

/* Ultimate Training's rounded pill (entry 8 teal, 11 yellow = chosen) between page x0 and x1. (part menus12; the owner,
   2026-11-29: the submenu bars "a la derecha como que se corta, tanto la seleccionada como la no seleccionada, tendrian
   que estar completas a la derecha") The picture's right end reaches texel ~348 (its dark outline's arc; measured on the
   picture drawn 1:1): the right piece took 328..346 and cut the middle of that arc off, leaving two little ticks of
   outline above and below. Now the right piece is 328..352 and the left one 0..20 (the picture is empty around its art),
   each as wide on the screen as its texels, in every page that draws this pill (the Lobby's tinted ones too).
   (part menus12, the owner's second look: "la barra abajo tiene como un corte recto raro ... hacerlo como se ve la parte
   de arriba") The same at the bottom: the light outer rim goes below texel 38 and was cut straight there. Now texels
   1..41 (the art and the empty texels around it), the drawn height grown in the same proportion around y, so the
   texels keep their size and the bar its place. */
static void Om_Pill(f32 x0, f32 x1, f32 y, f32 half, s32 sel, s32 a) {
    f32 cap = half * 1.05f * 0.857f;
    f32 capL = cap * 20.0f / 18.0f, capR = cap * 24.0f / 18.0f;
    f32 y0 = y - half * 40.0f / 36.0f, y1 = y + half * 40.0f / 36.0f;
    if (sOmTrBars == NULL) {
        return;
    }
    if (x1 - x0 < capL + capR + 2.0f) {
        x1 = x0 + capL + capR + 2.0f;
    }
    Om_TexA(sOmTrBars, sel ? 11 : 8, Ps_X(x0), y0, Ps_X(x0 + capL), y1, 0, 1, 20, 41, a);
    Om_TexA(sOmTrBars, sel ? 11 : 8, Ps_X(x0 + capL), y0, Ps_X(x1 - capR), y1, 20, 1, 328, 41, a);
    Om_TexA(sOmTrBars, sel ? 11 : 8, Ps_X(x1 - capR), y0, Ps_X(x1), y1, 328, 1, 352, 41, a);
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
   In the text: {X} cross, {T} triangle, {S} square, {O} circle, {L1} {R1} {L2} {R2} the shoulders, {LR} left / right, {UD}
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
/* (part R6) The START button's icon in the font's table (the controller type in use): its tag name, looked for once. */
static void Om_StartLook(void) {
    static const u16 kNames[3][6] = { { 0xFF33, 0xFF34, 0xFF21, 0xFF32, 0xFF34, 0 }, { 'S', 'T', 'A', 'R', 'T', 0 }, { 0xFF33, 0xFF34, 0, 0, 0, 0 } };
    s32 i, k;
    if (sOmStartLooked) {
        return;
    }
    sOmStartLooked = 1;
    sOmStartTag[0] = 0;
    for (i = 0; i < 3; i++) {
        if (FontIcon_PortIndex(kNames[i]) >= 0) {
            for (k = 0; k < 6; k++) {
                sOmStartTag[k] = kNames[i][k];
            }
            sOmStartTag[6] = 0;
            break;
        }
    }
    Port_OnlineProfile_TestSay("START icon in the font (0 none, 1 fullwidth, 2 ascii, 3 ST)", sOmStartTag[0] == 0 ? 0 : i + 1);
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
            } else if (c0 == 'S' && c1 != 'T') {
                n = Om_FsTag(n, 0x25A1, 0);
            } else if (c0 == 'O') {
                n = Om_FsTag(n, 0x25CB, 0);
            } else if (c0 == 'L' && c1 == '1') {
                n = Om_FsTag(n, 0xFF2C, 0xFF11);
            } else if (c0 == 'R' && c1 == '1') {
                n = Om_FsTag(n, 0xFF32, 0xFF11);
            } else if (c0 == 'L' && c1 == '2') {
                n = Om_FsTag(n, 0xFF2C, 0xFF12);
            } else if (c0 == 'R' && c1 == '2') { /* (part sorteo15) R2: the weekly draw's help */
                n = Om_FsTag(n, 0xFF32, 0xFF12);
            } else if (c0 == 'L' && c1 == 'R') {
                n = Om_FsTag(n, 0x2190, 0);
                n = Om_FsTag(n, 0x2192, 0);
            } else if (c0 == 'U' && c1 == 'D') {
                n = Om_FsTag(n, 0x2191, 0);
                n = Om_FsTag(n, 0x2193, 0);
            } else if (c0 == 'S' && c1 == 'T') { /* (part R6) START: the font's icon when it has one, else the word */
                s32 k;
                Om_StartLook();
                if (sOmStartTag[0] != 0) {
                    sOmFs[n++] = '<';
                    sOmFs[n++] = 'P';
                    sOmFs[n++] = 'A';
                    sOmFs[n++] = 'D';
                    sOmFs[n++] = '=';
                    for (k = 0; sOmStartTag[k] != 0 && k < 7; k++) {
                        sOmFs[n++] = sOmStartTag[k];
                    }
                    sOmFs[n++] = '>';
                } else {
                    sOmFs[n++] = 'S';
                    sOmFs[n++] = 'T';
                    sOmFs[n++] = 'A';
                    sOmFs[n++] = 'R';
                    sOmFs[n++] = 'T';
                }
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
    if (sOmFsDry) {
        return;
    }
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
/* (part menus12, the owner: "Seguir editando ... se está saliendo del borde") Om_FsLine made smaller when it is wider than
   `width` page units (a translation longer than the English): never past a window's edge. */
static void Om_FsLineFit(f32 x, f32 y, const char *s, f32 scale, f32 width, s32 align, s32 dim) {
    f32 room = Ps_X(width) - Ps_X(0.0f), w;
    if (!sOmFsDry) {
        Om_FsBuild(s, 0, Ps_Len(s));
        gFontIconPortScale = 0.7f * scale / 0.62f;
        w = (f32)Font_GetWidth(sOmFs) * scale;
        gFontIconPortScale = 1.0f;
        if (w > room && w > 0.0f) {
            scale = scale * room / w;
        }
    }
    Om_FsLine(x, y, s, scale, align, dim);
}
/* A text wrapped into the page box x0..x1 from y (lines `step` apart), word by word measured in the font. Returns its
   lines (sOmFsDry: only counted). */
static s32 Om_FsBox(const char *s, f32 x0, f32 y, f32 x1, f32 scale, f32 step, s32 dim) {
    char line[220];
    f32 y0 = y;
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
    return (s32)((y - y0) / step + 0.5f);
}

/* (part randsel; the owner: the main menu's blue message window down to the screen's foot, its top corners in little
   steps with the light border following them, more room for the text, the buttons at the far right) The window's own body
   texture (the main menu's screen, its message window: sOmMsgTex 1) cut to its plain middle, from the screen's left edge to
   its right one: its top at y0 in the middle, two steps lower at each end; the light border (the window's own light blue,
   OM_LOW_LINE) along that whole edge. Without the texture: the Versus Menu's window, as before. */
#define OM_LOW_Y0 342.0f   /* the lower box's top (the full pages' window ends at 332) */
#define OM_LOW_STEP_W 8.0f /* one step: across */
#define OM_LOW_STEP_H 5.0f /* one step: down */
static void Om_LowBody(f32 x0, f32 y0, f32 x1) {
    Om_TexA(sOmMsgTex, 1, Ps_X(x0), y0, Ps_X(x1), 448.0f, 150, 24, 460, 120, 0x80);
}
static void Om_LowPanel(f32 y0) {
    f32 l = Ps_Left(), r = 512.0f - l, w = OM_LOW_STEP_W, h = OM_LOW_STEP_H, t = 2.0f;
    u32 c = Ps_Rgba(0x74, 0x7E, 0x80, 0x80); /* (the window's light border; the screen's colours are 0..0x80) */
    s32 side;
    if (sOmMsgTex == NULL) {
        Om_Panel9(l + 8.0f, y0 + 4.0f, r - 8.0f, 414.0f, 0x70);
        return;
    }
    Om_LowBody(l + 2.0f * w, y0, r - 2.0f * w);
    Om_LowBody(l + w, y0 + h, l + 2.0f * w);
    Om_LowBody(r - 2.0f * w, y0 + h, r - w);
    Om_LowBody(l, y0 + 2.0f * h, l + w);
    Om_LowBody(r - w, y0 + 2.0f * h, r);
    Ps_Rect(l + 2.0f * w, y0, r - 2.0f * w, y0 + t, c, c); /* the middle's top */
    for (side = 0; side < 2; side++) { /* each end's two steps: a riser, a tread, a riser, a tread to the screen's edge */
        f32 k = side == 0 ? 1.0f : -1.0f, e = side == 0 ? l : r;
        f32 xa = e + k * 2.0f * w, xb = e + k * w;
        Ps_Rect(side == 0 ? xa - t : xa, y0, side == 0 ? xa : xa + t, y0 + h + t, c, c);
        Ps_Rect(side == 0 ? xb : xa, y0 + h, side == 0 ? xa : xb, y0 + h + t, c, c);
        Ps_Rect(side == 0 ? xb - t : xb, y0 + h, side == 0 ? xb : xb + t, y0 + 2.0f * h + t, c, c);
        Ps_Rect(side == 0 ? e : xb, y0 + 2.0f * h, side == 0 ? xb : e, y0 + 2.0f * h + t, c, c);
    }
}

/* The lower box: the main menu's message window (Om_LowPanel), its text (translated whole) in the game's font so the
   buttons are icons, with room above and between the lines. (part randsel) The whole text always inside: a smaller
   letter when 4 lines are not enough. */
static void Om_LowBox(const char *s) {
    char t[400];
    f32 l = Ps_Left(), x0 = l + 24.0f, x1 = 512.0f - l - 24.0f, sc = 0.58f, st = 16.0f;
    Ps_Copy(t, s, 400);
    Om_LowPanel(OM_LOW_Y0);
    sOmFsDry = 1;
    if (Om_FsBox(t, x0, 0.0f, x1, sc, st, 0) > 4) {
        sc = 0.52f;
        st = 14.0f;
        if (Om_FsBox(t, x0, 0.0f, x1, sc, st, 0) > 5) {
            sc = 0.46f;
            st = 12.0f;
        }
    }
    sOmFsDry = 0;
    Om_FsBox(t, x0, OM_LOW_Y0 + 14.0f, x1, sc, st, 0);
}

/* The prompts at the foot, in the game's font and icons, right-aligned at the screen's right (part randsel; was 490): Cross "Enter" (when the
   page has something to enter), Triangle "Back"; (part reportes13, the owner 2026-11-26: "alguna forma de poder ir a
   https://www.btleague.org/tagteam ... usando cuadrado en el menu online ... y tambien en el menu principal"; the text "Visit
   us", the address never shown) Square "Visit us" first on the online menu's first page (the main menu shows only that one:
   PortOnline_MainMenuHint). */
static void Om_PromptLine(const char *t, f32 right, s32 y) {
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
        Font_PrintAt((s32)Ps_X(right) - Font_GetWidth(sOmFs) * 8 / 10, y, sOmFs); /* (part randsel: at the far right, under the text) */
        Font_PopStyle();
        Font_Flush(font);
    }
    gFontIconPortScale = 1.0f;
}
static void Om_Prompts(s32 enter) {
    char a[60], t[200];
    t[0] = 0;
    if (sOmPage == OM_HUB) { /* (part reportes13) Square: the Tag Team's site */
        Ps_Cat(t, "{S} ", 200);
        Ps_Copy(a, "Visit us", 60);
        Ps_Cat(t, a, 200);
        Ps_Cat(t, "   ", 200);
    }
    if (enter) {
        Ps_Cat(t, "{X} ", 200);
        Ps_Copy(a, "Enter", 60);
        Ps_Cat(t, a, 200);
        Ps_Cat(t, "   ", 200);
    }
    Ps_Cat(t, "{T} ", 200);
    Ps_Copy(a, "Back", 60);
    Ps_Cat(t, a, 200);
    Om_PromptLine(t, 512.0f - Ps_Left() - 18.0f, 426);
}
/* (part reportes13) The game's main menu (menu_a.c MainMenu_Draw): Square "Visit us" at the foot, as the online menu's. */
void PortOnline_MainMenuHint(void) {
    char a[60], t[120];
    Ps_PageSet();
    t[0] = 0;
    Ps_Cat(t, "{S} ", 120);
    Ps_Copy(a, "Visit us", 60);
    Ps_Cat(t, a, 120);
    Om_PromptLine(t, 512.0f - Ps_Left() - 18.0f, 426);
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
        Ps_Copy(body, "Ranked, Invite, Friends, Customize, Shop and Inventory need your BTLeague account (Google). Without one you can play Quick Match and Lobby as a guest. Sign in now, in Profile?", 400);
        Ps_Copy(a, "Sign in", 40);
    } else {
        Ps_CopyRaw(title, "Sign out?", 80);
        Ps_Copy(body, "To change the account. Ranked, Invite, Friends, Customize, Shop and Inventory lock again until you sign in (Quick Match and Lobby stay open, as a guest).", 400);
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
            Port_Friends_Forget(); /* (part friends) */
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
/* (part buscando102) "Searching: <n>" at page x, beside a row whose middle is y (gold on the chosen row) */
static void Om_DrawQueueCount(f32 x, f32 y, s32 count, s32 on) {
    char n[16], t[64];
    Om_Num(n, count, 1, 1);
    Ps_Copy(t, "Searching:", 64);
    Ps_Cat(t, " ", 64);
    Ps_Cat(t, n, 64);
    Ps_Text(x, Ps_TextTop(y, 0.5f), t, 0.5f, 110.0f, on ? 1 : 3);
}
static void Om_DrawHub(s32 cur, s32 guest, const PortHubView *hv) {
    f32 left = Ps_Left();
    f32 s = (512.0f - 2.0f * left) / 512.0f;
    f32 y0 = 92.0f, step = 27.5f, half = 13.0f, k = 0.95f, textF = 84.0f;
    f32 maxEnd = 0.0f, plateEnd;
    s32 i;
    char text[40];

    plateEnd = sOmTextEnd > 0.0f ? sOmTextEnd + 22.0f * s : left + 322.0f * s; /* (as each plate's end below) */
    if (plateEnd > left + 322.0f * s) {
        plateEnd = left + 322.0f * s;
    }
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
        /* (part menus12; the owner, 2026-11-29: these bars "cortado a la derecha recto, asi queda mejor eso redondo y completo",
           the same plate, not another one) the plate's round end reaches texel ~324 (its outline, measured with the picture
           drawn 1:1): the end piece took 282..322 and cut its outermost arc off. Now 282..326, as wide on the screen as
           its texels (cap x 44 / 40). */
        Om_TexA(sOmBars, on ? 1 : 0, Ps_X(left), y - half, Ps_X(end - cap), y + half, 0, 0, 282, 32, locked ? 0x50 : 0x80);
        Om_TexA(sOmBars, on ? 1 : 0, Ps_X(end - cap), y - half, Ps_X(end - cap + cap * 44.0f / 40.0f), y + half, 282, 0, 326, 32, locked ? 0x50 : 0x80);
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
    /* (part buscando102; the owner: "cuantos hay sí, quienes no hace falta en ningún caso") beside Quick Match and Ranked: how
       many players are searching now in the queues this copy can play (the Hub's queueCounts: only the number; only with a
       Hub that says it, never a 0 it did not say; Ranked not for a guest). (Outside the loop above: inside it the compiler
       made the row's number a 64-bit one, whose float conversion is a helper this build does not have.) */
    if (hv->qc && (hv->state == PORT_HUB_IDLE || hv->state == PORT_HUB_MATCHED)) {
        if (hv->qQuick >= 0) {
            Om_DrawQueueCount(plateEnd + 6.0f * s, y0, hv->qQuick, cur == 0);
        }
        if (hv->qRanked >= 0 && !guest) {
            Om_DrawQueueCount(plateEnd + 6.0f * s, y0 + step, hv->qRanked, cur == 1);
        }
    }
}

/* Top right: with an account, the online Zeni (the card of Evolution Z's shop and the wallet's amount) and the rank
   letter with the points (the mock's places); without one, whether a session is being looked at. The nick goes under
   the model's feet (the mock's part 263), or here when no model is shown. */
extern void Port_Points_Shown(int *points, char *rank); /* (part puntos15) port/src/gs/net_points.c */
extern void Port_Points_ZeniShown(int *zeni);           /* (part zeni15b) the same for the Zeni */
static void Om_DrawTop(const PortLoginStatus *st, const PortOnlineProfile *pr, s32 model) {
    char t[40];
    if (!Om_SignedIn(st)) {
        Ps_CopyRaw(t, st->state == PORT_LOGIN_CHECKING ? "Checking your session..." : "Not signed in", 40);
        Ps_Align(2);
        Ps_Text(498.0f, 14.0f, t, 0.6f, 200.0f, 4);
        Ps_Align(0);
        return;
    }
    if (sOmPage == OM_HUB) { /* (part tv15) [R1] and the TV's icon, left of the Zeni */
        OmTv_DrawIcon();
    }
    if (pr->hasZeni) {
        s32 zn = pr->zeni;
        Port_Points_ZeniShown(&zn); /* (part zeni15b) after a Ranked set: the balance counts to the new one, as the points */
        Om_TexA(sOmZeni, 2, Ps_X(468.0f), 8.0f, Ps_X(498.0f), 38.0f, 0, 0, 64, 64, 0x80);
        Om_Num(t, zn, 1, 1);
        Ps_Align(2);
        Ps_Text(464.0f, 11.0f, t, 0.8f, 120.0f, 7); /* (part zeni15b) in the Zeni's gold: apart from the points' cyan */
        Ps_Align(0);
    }
    if (pr->state == PORT_OPROF_READY) {
        char u[24], rk = pr->rank;
        s32 pts = pr->points, r;
        Port_Points_Shown(&pts, &rk); /* (part puntos15) after a Ranked set: the number counts to the new points */
        r = rk == 'Z' ? PS_RANK_Z : rk == 'S' ? PS_RANK_S : rk == 'A' ? PS_RANK_A : rk == 'B' ? PS_RANK_B
          : rk == 'C' ? PS_RANK_C : rk == 'D' ? PS_RANK_D : -1;
        if (r >= 0) {
            Ps_Rank(r, 483.0f, 57.0f, 34.0f, 0x80);
        }
        Om_Num(t, pts, 1, 1);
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
    } else if (sOmPage == OM_KEYS && sOmKeyFor == 1) { /* (part friends) */
        Ps_CopyRaw(out, "Add Friend", 40);
    } else if (sOmPage == OM_KEYS && sOmKeyFor == 2) { /* (part menus12) */
        Ps_CopyRaw(out, "Profile", 40);
    } else if (sOmPage == OM_FRIENDS) {
        Ps_CopyRaw(out, kOmItem[4], 40);
    } else if (sOmPage == OM_RANKING || sOmPage == OM_RULES) { /* (part menus12) */
        Ps_CopyRaw(out, sOmPage == OM_RANKING ? "Ranking" : "Rules", 40);
    } else if (sOmPage == OM_RAFFLE) { /* (part sorteo15) */
        Ps_CopyRaw(out, "Weekly draw", 40);
    } else if (sOmPage == OM_TV) { /* (part tv15) */
        Ps_CopyRaw(out, "TV", 40);
    } else if (sOmPage == OM_INVITE || sOmPage == OM_KEYS) {
        Ps_CopyRaw(out, "Invite", 40);
    } else if (sOmPage == OM_STORE) { /* (parts G1-G3; before R4's range below) */
        PortShop_Title(out);
    } else if (sOmPage >= OM_LOBBY && sOmPage <= OM_LGO) { /* (part Lobby) */
        OmLb_Title(out);
    } else if (sOmPage >= OM_QUICK) { /* (part R4) */
        OmMm_Title(out);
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
            s = "Ranked, Invite, Friends, Customize, Shop and Inventory need your BTLeague account (Google). Sign in in Profile. Without one: Quick Match and Lobby, as a guest.";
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
            s = "Create a lobby and give its code to your friends, or join one with a code: 2 vs 2, 4 players. You choose the teams when you lead it; it gives no points."; /* (part Lobby) */
            break;
        case 3:
            s = "Invite a player by his nick to search together (a group of 2: you lead it). An invitation for you shows at the bottom left: {ST} accepts, {O} declines.";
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
            s = Om_SignedIn(st) ? "Your profile: your numbers and last ranked fights, your favourite character (and its costume), your favourite map, your nick. Sign out to change the account."
                                : "Sign in with your BTLeague account (Google).";
            break;
        }
        break;
    case OM_PROFILE:
        if (st->state == PORT_LOGIN_SIGNED_IN) { /* (part menus12) */
            OmPf_Help(out);
            return;
        }
        s = st->state == PORT_LOGIN_WAITING ? "Sign in on BTLeague's page with Google and approve the code shown here. {X} cancels."
            : st->state == PORT_LOGIN_SIGNED_IN ? "{X} sign out (to change the account). {T} back."
            : st->state == PORT_LOGIN_ERROR ? "{X} try again. {T} back."
            : st->state == PORT_LOGIN_NONE ? "{X} sign in: your browser opens BTLeague's page. {T} back."
                                           : "A moment... {T} back.";
        break;
    case OM_SOON:
        s = "Coming in a later version of the game. {T} back.";
        break;
    case OM_INVITE:
        s = sOmCur[OM_INVITE] == 0 ? "Invite a player by his nick to search together: if he says yes, he joins your group (2 players) and you lead it. {X} type the nick. {T} back."
            : sOmCur[OM_INVITE] == 1 ? "{X} sends the invitation (or cancels the one waiting). He sees it at the bottom left of his screen for 60 seconds. {T} back."
                                     : "{X} leaves the group (when the leader leaves, the group ends for both). {T} back.";
        break;
    case OM_STORE:
        PortShop_Help(out);
        return;
    case OM_FRIENDS: /* (part friends) */
        OmFr_Help(out);
        return;
    case OM_RANKING: /* (part menus12) */
    case OM_RULES:
        OmRk_Help(out);
        return;
    case OM_RAFFLE: /* (part sorteo15) */
        OmRf_Help(out);
        return;
    case OM_TV: /* (part tv15) */
        OmTv_Help(out);
        return;
    case OM_KEYS:
        if (sOmKeyFor == 2) { /* (part menus12) */
            s = "{X} type. {S} delete. {L2} paste. {L1} {R1} upper / lower case. {ST} done (then Save profile). {T} back. 3 to 16: letters, numbers, _ and -. Or type on the PC keyboard: Enter done, Esc back, Ctrl+V paste.";
            break;
        }
        if (sOmKeyFor == 1) { /* (part friends) */
            s = "{X} type. {S} delete. {L2} paste. {L1} {R1} upper / lower case. {ST} send the friend request. {T} back. 3 to 16: letters, numbers, _ and -. Or type on the PC keyboard: Enter sends, Esc back, Ctrl+V paste.";
            break;
        }
        s = "{X} type. {S} delete. {L2} paste. {L1} {R1} upper / lower case. {ST} send. {T} back. 3 to 16: letters, numbers, _ and -. Or type on the PC keyboard: Enter sends, Esc back, Ctrl+V paste.";
        break;
    case OM_LOBBY: /* (part Lobby) */
    case OM_LKEYS:
    case OM_LROOM:
    case OM_LGO:
        OmLb_Help(out);
        return;
    default: /* (part R4) */
        OmMm_Help(out);
        return;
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
        if (Om_SignedIn(st)) { /* (part menus12) the editable profile */
            OmPf_Enter();
        } else {
            sOmPage = OM_PROFILE;
        }
        Snd_PlaySe(1, 1);
    } else if (c == 4) { /* (part friends) Friends */
        OmFr_Enter();
    } else if (c == OM_ROW_INVITE) { /* (part R6) */
        sOmPage = OM_INVITE;
        Snd_PlaySe(1, 1);
    } else if (c == 0 || c == 1) { /* (part R4) Quick Match, Ranked */
        OmMm_Enter(c);
    } else if (c == OM_ROW_LOBBY) { /* (part Lobby) */
        OmLb_Enter();
    } else if (c >= 5 && c <= 7) { /* (parts G1-G3) Customize, Shop, Inventory */
        PortOnlineProfile pr;
        Port_OnlineProfile_Get(&pr);
        PortShop_Open(c == 5 ? PORT_SHOP_CUSTOMIZE : c == 6 ? PORT_SHOP_SHOP : PORT_SHOP_INVENTORY, pr.state == PORT_OPROF_READY ? pr.favChara : -1,
                      pr.state == PORT_OPROF_READY ? (pr.favDamaged ? 4 : 0) + (pr.favCostume & 3) : 0);
        sOmPage = OM_STORE;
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

/* ================================================================================================================
 * (part R6) Invite, the group and the notice at the bottom left (gs/net_hub.c: PROTOCOL.md 10 "Grupos" and 11)
 * ================================================================================================================ */
/* The Hub while the menu is up: connected with an account (presence: an invitation reaches only a player connected
   to it), disconnected when signed out and when the menu closes (the Hub keeps a group 20 s for a return). A refusal
   that would only repeat (net_hub.c FAILED) is not tried again until the menu opens again. */
static void Om_HubKeep(const PortLoginStatus *st) {
    if (Om_SignedIn(st) && sOmHubAsked && sOmHubGuest) { /* (part menus12) signed in now: the guest's Hub goes, the account's comes */
        Port_Hub_Disconnect();
        sOmHubAsked = 0;
        sOmHubGuest = 0;
        Port_OnlineProfile_TestSay("hub disconnected (the guest signed in)", 0);
        return;
    }
    if (!Om_SignedIn(st) && sOmHubAsked && !sOmHubGuest) { /* signed out: the account's Hub goes */
        Port_Hub_Disconnect();
        sOmHubAsked = 0;
        Port_OnlineProfile_TestSay("hub disconnected (signed out)", 0);
        return;
    }
    if (!Om_SignedIn(st) && st->state != PORT_LOGIN_CHECKING) { /* (part menus12) a guest: the Hub only for Quick Match */
        if (!sOmHubAsked && sOmPage >= OM_QUICK && sOmPage <= OM_ROOM && sOmPage != OM_RANKED && sOmPage != OM_RSEARCH) {
            s32 r = Port_Hub_Connect(NULL, "guest");
            if (r != 0) {
                sOmHubAsked = 1;
                sOmHubGuest = 1;
                Port_OnlineProfile_TestSay("hub connect asked (guest)", r);
            }
        }
        return;
    }
    if (Om_SignedIn(st)) {
        if (!sOmHubAsked) {
            s32 r = Port_Hub_Connect(NULL, NULL);
            if (r != 0) { /* (0: the last connection is still closing: asked again next frame) */
                sOmHubAsked = 1;
                Port_OnlineProfile_TestSay("hub connect asked", r);
            }
        }
    } else if (sOmHubAsked) {
        Port_Hub_Disconnect();
        sOmHubAsked = 0;
        Port_OnlineProfile_TestSay("hub disconnected (signed out)", 0);
    }
}

/* A line "<before> <nick><after>" (the pieces translated, the nick as it is). */
static void Om_NickLine(char *out, s32 max, const char *before, const char *nick, const char *after) {
    char a[120];
    out[0] = 0;
    if (before[0] != 0) {
        Ps_Copy(out, before, max);
        Ps_Cat(out, " ", max);
    }
    Ps_Cat(out, nick, max);
    if (after[0] != 0) {
        Ps_Copy(a, after, 120);
        if (after[0] != '.' && after[0] != ':' && after[0] != ',') {
            Ps_Cat(out, " ", max);
        }
        Ps_Cat(out, a, max);
    }
}
static void Om_ToastSet(const char *before, const char *nick, const char *after) {
    sOmToastFriends = 0; /* (part friends: the caller sets it after, for a friends' toast) */
    sOmToastRaffle = 0;  /* (part sorteo15: the same for the weekly draw's) */
    Om_NickLine(sOmToast, 160, before, nick, after);
    sOmToastT = 300;
    Port_OnlineProfile_TestSay("notice (no buttons) shown", Ps_Len(sOmToast));
}

/* What the Hub said since the last frame: the short notices for the one who invited and for the group. */
static void Om_HubEvents(void) {
    PortHubEvent e;
    while (Port_Hub_NextEvent(&e)) {
        if (e.kind == PORT_HUB_EV_INVITE_RESULT) {
            if (strcmp(e.word, "accepted") == 0) {
                Om_ToastSet("", e.detail, "joined your group: you lead it.");
                Snd_PlaySe(1, 1);
            } else if (strcmp(e.word, "declined") == 0) {
                Om_ToastSet("", e.detail, "said no to your invitation.");
                Snd_PlaySe(1, 7);
            } else if (strcmp(e.word, "no_answer") == 0) {
                Om_ToastSet("No answer from", e.detail, ".");
            }
            Port_OnlineProfile_TestSay("hub: our invitation ended (accepted 1, declined 2, no answer 3, cancelled 4)",
                                       strcmp(e.word, "accepted") == 0 ? 1 : strcmp(e.word, "declined") == 0 ? 2 : strcmp(e.word, "no_answer") == 0 ? 3 : 4);
        } else if (e.kind == PORT_HUB_EV_PARTY) {
            if (strcmp(e.word, "partner_left") == 0) {
                Om_ToastSet("", e.detail[0] ? e.detail : "-", "left the group.");
            } else if (strcmp(e.word, "partner_gone") == 0) {
                Om_ToastSet("", e.detail[0] ? e.detail : "-", "lost the connection: the group ended.");
            } else if (strcmp(e.word, "gone") == 0) {
                Om_ToastSet("", "", "The group ended: the connection to the online service was lost.");
            } else if (e.group == 2 && e.detail[0] != 0 && e.word[0] == 0) {
                Om_ToastSet("You are in a group with", e.detail, ".");
            }
            Port_OnlineProfile_TestSay("hub: the group changed, members", e.group);
        } else if (e.kind == PORT_HUB_EV_INVITED) {
            Snd_PlaySe(1, 1);
            Port_OnlineProfile_TestSay("hub: an invitation came (the notice at the bottom left), seconds", e.acceptInS);
        } else if (e.kind == PORT_HUB_EV_INVITE_EXPIRED) {
            if (strcmp(e.word, "cancelled") == 0) {
                Om_ToastSet("", e.detail, "cancelled the invitation.");
            } else if (strcmp(e.word, "unavailable") == 0) {
                Om_ToastSet("The group of", e.detail, "cannot take you any more.");
            }
            Port_OnlineProfile_TestSay("hub: an invitation for us ended without our answer", 0);
        } else if (e.kind == PORT_HUB_EV_OTHER && strcmp(e.word, "partyLobby") == 0) { /* (part lobbyfull) */
            OmLb_OfferTake(e.text);
        } else if (e.kind == PORT_HUB_EV_OTHER && strcmp(e.word, "partyLobbySent") == 0) {
            if (strstr(e.text, "\"nick\"") == NULL) { /* (part friends: to a friend = the window says it) */
                Om_ToastSet("", "", "Your group partner got the lobby's code.");
            }
        } else if (e.kind == PORT_HUB_EV_OTHER) { /* (part friends) the presence when the hook was not there yet */
            Port_Friends_HubText(e.word, e.text);
        }
        OmFr_HubEvent(&e); /* (part friends) */
        OmMm_Event(&e); /* (part R4) the search's events: Quick Match / Ranked */
    }
}

/* The window of a notice at the bottom left (the Versus Menu's window, as the lower box), over the page. */
#define OM_NOTE_Y0 258.0f
#define OM_NOTE_Y1 334.0f
static void Om_NoteBox(f32 *x0, f32 *x1) {
    f32 l = Ps_Left();
    *x0 = l + 8.0f;
    *x1 = l + 250.0f;
    Om_Panel9(*x0, OM_NOTE_Y0, *x1, OM_NOTE_Y1, 0x78);
}

/* The notice of an invitation we got (the first one; the others wait behind it): who invites, the time left, START
   accepts, Circle declines (the owner's decision: ONLINE_DECISIONS 16); or the short notice of the toast. */
static void Om_UpdNote(void);
static void Om_DrawNotice(const PortHubParty *p, const PortHubView *hv) {
    f32 x0, x1;
    char t[200], u[40];
    if (p->inN > 0) {
        const PortHubInvite *in = &p->in[0];
        Om_NoteBox(&x0, &x1);
        Ps_CopyRaw(t, "Group invitation", 200);
        Om_Row(x0 + 12.0f, OM_NOTE_Y0 + 14.0f, t, 0.62f, x1 - x0 - 60.0f, 1);
        Om_Num(u, in->leftS / 60, 1, 0);
        Ps_Cat(u, ":", 40);
        {
            char v[8];
            Om_Num(v, in->leftS % 60, 2, 0);
            Ps_Cat(u, v, 40);
        }
        Ps_Align(2);
        Ps_Text(x1 - 12.0f, OM_NOTE_Y0 + 6.0f, u, 0.5f, 60.0f, 3);
        Ps_Align(0);
        if (in->replied) {
            Om_NickLine(t, 200, "Joining the group of", in->nick, "...");
        } else {
            Om_NickLine(t, 200, "", in->nick, "invites you to his group (he leads it).");
            if (in->letter[0] != 0) {
                Ps_Cat(t, " ", 200);
                Ps_Copy(u, "Rank", 40);
                Ps_Cat(t, u, 200);
                Ps_Cat(t, " ", 200);
                Ps_Cat(t, in->letter, 200);
                Ps_Cat(t, ".", 200);
            }
        }
        Om_FsBox(t, x0 + 12.0f, OM_NOTE_Y0 + 24.0f, x1 - 12.0f, 0.5f, 13.0f, 0);
        if (!in->replied) {
            char a[40], b[40];
            Ps_Copy(a, "Accept", 40);
            Ps_Copy(b, "Decline", 40);
            Ps_CopyRaw(t, "{ST} ", 200);
            Ps_Cat(t, a, 200);
            Ps_Cat(t, "   {O} ", 200);
            Ps_Cat(t, b, 200);
            Om_FsLine(x0 + 12.0f, OM_NOTE_Y1 - 19.0f, t, 0.55f, 0, 0);
        }
        if (p->inN > 1) {
            Ps_CopyRaw(t, "+", 200);
            Om_Num(u, p->inN - 1, 1, 0);
            Ps_Cat(t, u, 200);
            Ps_Align(2);
            Ps_Text(x1 - 12.0f, OM_NOTE_Y1 - 18.0f, t, 0.5f, 40.0f, 3);
            Ps_Align(0);
        }
    } else if (OmLb_OfferInput(NULL)) { /* (part lobbyfull) the partner's lobby */
        OmLb_OfferDraw();
    } else if (OmFr_NoticeOn()) { /* (part friends) a friend request: START accepts, Circle declines */
        OmFr_NoticeDraw();
    } else if (OmRf_NoticeOn()) { /* (part sorteo15) the last draw's notice: START hides it (seen) */
        OmRf_NoticeDraw();
    } else if (sOmToastT > 0) {
        Om_NoteBox(&x0, &x1);
        Ps_CopyRaw(t, sOmToastRaffle ? "Weekly draw" : sOmToastFriends ? "Friends" : "Group", 200);
        Om_Row(x0 + 12.0f, OM_NOTE_Y0 + 14.0f, t, 0.62f, x1 - x0 - 24.0f, 1);
        Om_FsBox(sOmToast, x0 + 12.0f, OM_NOTE_Y0 + 26.0f, x1 - 12.0f, 0.52f, 14.0f, 0);
    } else if (hv->state == PORT_HUB_FAILED && strcmp(hv->failWord, "version_too_old") == 0) {
        Om_UpdNote();
    }
}

/* (part rachajuego13; the owner: only the latest version plays online, and "un boton, por ejemplo start, para que inicie la
   descarga de la actualizacion, se descargue y se reinicie el juego") the online service refused this version: a window at
   the bottom left while the menu is up (the Lobby, Quick Match and Ranked refuse it too), taller than the other notices;
   START looks for the update, downloads it (its progress, Circle cancels), checks and installs it, and the game restarts
   by itself (gs/net_update.c Port_UpdateMenu, the same updater as F1's). A test ("dev") build says it cannot. */
extern int Port_UpdateMenu(int *percent, char *line, int size, char *latest, int latestSize); /* gs/net_update.c */
extern int Port_UpdateMenuAction(int act);
#define OM_UPD_Y0 196.0f
static void Om_UpdNote(void) {
    f32 l = Ps_Left(), x0 = l + 8.0f, x1 = l + 250.0f, y;
    char t[400], u[300], line[512], ver[32], n[12];
    s32 pct = 0, st = Port_UpdateMenu((int *)&pct, line, 512, ver, 32), lines;
    const char *prompt = "";
    Om_Panel9(x0, OM_UPD_Y0, x1, OM_NOTE_Y1, 0x78);
    Ps_CopyRaw(t, "Update needed", 200);
    Om_Row(x0 + 12.0f, OM_UPD_Y0 + 14.0f, t, 0.62f, x1 - x0 - 24.0f, 1);
    Ps_Copy(t, "Your version of the game is out of date: update it to play online (Lobby, Quick Match and Ranked).", 400);
    u[0] = 0;
    switch (st) {
    case 0: /* UM_DEV */
        Ps_Copy(u, "This is a test build: it cannot update itself. Ask for the new test package.", 300);
        break;
    case 2: /* UM_CHECKING */
        Ps_Copy(u, "Looking for the update...", 300);
        break;
    case 3: /* UM_NONE */
        Ps_Copy(u, "The update could not be found right now. Try again in a minute.", 300);
        prompt = "Update now";
        break;
    case 4: /* UM_AVAILABLE */
    case 10: /* UM_CANCELLED */
        Ps_Copy(u, st == 10 ? "Download cancelled." : "Version", 300);
        if (st == 4) {
            Ps_Cat(u, " ", 300);
            Ps_Cat(u, ver, 300);
            Ps_Cat(u, ".", 300);
        }
        prompt = "Update now";
        break;
    case 5: /* UM_CANNOT */
        Ps_Copy(u, line, 300);
        break;
    case 6: /* UM_DOWNLOADING */
        Ps_Copy(u, "Downloading the update:", 300);
        Ps_Cat(u, " ", 300);
        Om_Num(n, pct, 1, 0);
        Ps_Cat(u, n, 300);
        Ps_Cat(u, "%", 300);
        prompt = "Cancel";
        break;
    case 7: /* UM_VERIFYING */
        Ps_Copy(u, "Checking the download...", 300);
        break;
    case 8: /* UM_INSTALLING */
        Ps_Copy(u, "Installing the update: the game restarts by itself.", 300);
        break;
    case 9: /* UM_FAILED */
        Ps_Copy(u, line, 300);
        prompt = "Try again";
        break;
    default: /* UM_IDLE */
        prompt = "Update now";
        break;
    }
    if (u[0] != 0) {
        Ps_Cat(t, " ", 400);
        Ps_Cat(t, u, 400);
    }
    sOmFsDry = 1; /* (the text above the prompt: a smaller letter when it does not fit) */
    lines = Om_FsBox(t, x0 + 12.0f, 0.0f, x1 - 12.0f, 0.46f, 12.0f, 0);
    sOmFsDry = 0;
    y = OM_UPD_Y0 + 26.0f;
    if (lines > 7) {
        Om_FsBox(t, x0 + 12.0f, y, x1 - 12.0f, 0.4f, 10.5f, 0);
    } else {
        Om_FsBox(t, x0 + 12.0f, y, x1 - 12.0f, 0.46f, 12.0f, 0);
    }
    if (st == 6) { /* the download's bar: the Tag Team menu's pill, filled as far as it went */
        f32 bx0 = x0 + 14.0f, bx1 = x1 - 14.0f;
        Om_Pill(bx0, bx1, OM_NOTE_Y1 - 34.0f, 5.0f, 0, 0x60);
        if (pct > 0) {
            Om_Pill(bx0, bx0 + (bx1 - bx0) * (f32)(pct > 100 ? 100 : pct) / 100.0f, OM_NOTE_Y1 - 34.0f, 5.0f, 1, 0x80);
        }
    }
    if (prompt[0] != 0) {
        Ps_CopyRaw(t, st == 6 ? "{O} " : "{ST} ", 400);
        Ps_Copy(u, prompt, 300);
        Ps_Cat(t, u, 400);
        Om_FsLine(x0 + 12.0f, OM_NOTE_Y1 - 19.0f, t, 0.55f, 0, 0);
    }
}
/* START / Circle on that window (before the page's buttons; nothing else uses START there) */
static s32 Om_UpdInput(Pad *pad) {
    PortHubView hv;
    u32 pr = pad->gamePressed;
    Port_Hub_View(&hv);
    if (hv.state != PORT_HUB_FAILED || strcmp(hv.failWord, "version_too_old") != 0) {
        return 0;
    }
    if (pr & PADG_START) {
        pad->gamePressed &= ~(u32)PADG_START;
        Snd_PlaySe(1, Port_UpdateMenuAction(1) ? 1 : 7);
        Port_OnlineProfile_TestSay("update notice: START", 1);
        return 1;
    }
    if ((pr & PADG_CIRCLE) && Port_UpdateMenuAction(2)) {
        pad->gamePressed &= ~(u32)PADG_CIRCLE;
        Snd_PlaySe(1, 2);
        Port_OnlineProfile_TestSay("update notice: Circle, the download cancelled", 2);
        return 1;
    }
    return 0;
}
/* START / Circle on the notice, on every page (taken out of the page's buttons). Not under a pop-up window. */
static void Om_NoticeInput(Pad *pad, const PortHubParty *p) {
    u32 pr = pad->gamePressed;
    if (p->inN == 0 && !OmLb_OfferInput(NULL) && !OmFr_NoticeOn() && !OmRf_NoticeOn() && Om_UpdInput(pad)) { /* (part rachajuego13) */
        return;
    }
    if (p->inN == 0 && OmLb_OfferInput(pad)) { /* (part lobbyfull) the partner's lobby: START joins, Circle drops it */
        return;
    }
    if (p->inN == 0 && !OmLb_OfferInput(NULL) && OmFr_NoticeOn()) { /* (part friends) */
        OmFr_NoticeInput(pad);
        return;
    }
    if (p->inN == 0 && !OmLb_OfferInput(NULL) && OmRf_NoticeInput(pad)) { /* (part sorteo15) the weekly draw's notice */
        return;
    }
    if (p->inN == 0 || p->in[0].replied || !(pr & (PADG_START | PADG_CIRCLE))) {
        return;
    }
    pad->gamePressed &= ~(u32)(PADG_START | PADG_CIRCLE);
    if (pr & PADG_START) {
        if (Port_Hub_InviteReply(1)) {
            Snd_PlaySe(1, 1);
            Port_OnlineProfile_TestSay("notice: START = accept", 1);
        } else {
            Snd_PlaySe(1, 7);
        }
    } else {
        if (Port_Hub_InviteReply(0)) {
            Snd_PlaySe(1, 2);
            Port_OnlineProfile_TestSay("notice: CIRCLE = decline", 0);
        } else {
            Snd_PlaySe(1, 7);
        }
    }
}

/* The line under the nick on the first page: the partner of the group (lead or not) and the Hub's state. */
static void Om_DrawMate(const PortHubParty *p, const PortHubView *v, f32 y) {
    char t[120];
    if (v->state == PORT_HUB_RETRY || v->state == PORT_HUB_CONNECTING) {
        /* (part menus12, the owner's "Reconectando todo el tiempo": a Hub never reached, e.g. no Worker at that address)
           "Reconnecting..." only after a welcome of this connection (its nick), else it is still "Connecting..." */
        Ps_CopyRaw(t, v->state == PORT_HUB_RETRY && v->nick[0] != 0 ? "Reconnecting..." : "Connecting...", 120);
        Ps_Align(2);
        Ps_Text(498.0f, y, t, 0.5f, 220.0f, 4);
        Ps_Align(0);
        y += 14.0f;
    }
    if (p->members == 2 && p->mateNick[0] != 0) {
        Om_NickLine(t, 120, "Group:", p->mateNick, p->mateLeader ? "(leader)" : "(you lead)");
        Ps_Align(2);
        Ps_Text(498.0f, y, t, 0.55f, 240.0f, 5);
        Ps_Align(0);
    } else if (p->members == 1) {
        Ps_CopyRaw(t, "Group: only you", 120);
        Ps_Align(2);
        Ps_Text(498.0f, y, t, 0.55f, 240.0f, 4);
        Ps_Align(0);
    }
}

/* Why our invitation was refused, in plain words. */
static void Om_InviteRefused(const PortHubParty *p, char *out, s32 max) {
    const char *w = p->outWord;
    char n[12];
    out[0] = 0;
    if (strcmp(w, "bad_invite") == 0) {
        Ps_Copy(out, "A nick has 3 to 16 letters, numbers, _ or -.", max);
    } else if (strcmp(w, "invite_self") == 0) {
        Ps_Copy(out, "That is your own nick.", max);
    } else if (strcmp(w, "invite_needs_account") == 0) {
        Ps_Copy(out, "Sign in first (Profile) to invite.", max);
    } else if (strcmp(w, "invite_rate") == 0 || strcmp(w, "out_rate") == 0) {
        Ps_Copy(out, "Too many invitations in a minute. Wait a moment and try again.", max);
    } else if (strcmp(w, "invite_again") == 0) {
        Om_NickLine(out, max, "", p->outNick, "said no a moment ago: you can invite him again 5 minutes after his answer.");
    } else if (strcmp(w, "invite_pending") == 0 || strcmp(w, "invite_busy") == 0) {
        Ps_Copy(out, "Wait for the answer to your invitation first (or cancel it).", max);
    } else if (strcmp(w, "party_full") == 0) {
        Ps_Copy(out, "Your group is full (2 players). Leave it to invite someone else.", max);
    } else if (strcmp(w, "not_leader") == 0) {
        Ps_Copy(out, "Only the leader of the group can invite.", max);
    } else if (strcmp(w, "already_searching") == 0) {
        Ps_Copy(out, "You cannot invite while searching for a match.", max);
    } else if (strcmp(w, "not_connected") == 0) {
        Ps_Copy(out, "Not connected to the online service yet.", max);
    } else {
        Ps_Copy(out, "The invitation could not be sent. Try again.", max);
    }
    if (p->outRetryS > 0 && strcmp(w, "invite_again") != 0) {
        char a[40];
        Ps_Cat(out, " ", max);
        Ps_Copy(a, "Wait:", 40);
        Ps_Cat(out, a, max);
        Ps_Cat(out, " ", max);
        Om_Num(n, p->outRetryS, 1, 0);
        Ps_Cat(out, n, max);
        Ps_Cat(out, " s.", max);
    }
}

/* The Hub's state on the Invite page, in plain words. */
static void Om_HubLine(const PortHubView *v, char *out, s32 max, s32 *style) {
    char n[12];
    *style = 4;
    switch (v->state) {
    case PORT_HUB_OFF:
    case PORT_HUB_CONNECTING:
        Ps_Copy(out, v->waking > 0 ? "The online service is waking up (this can take up to a minute)..." : "Connecting to the online service...", max);
        break;
    case PORT_HUB_RETRY:
        Ps_Copy(out, "The connection was lost. Trying again in", max);
        Ps_Cat(out, " ", max);
        Om_Num(n, (v->retryInMs + 999) / 1000, 1, 0);
        Ps_Cat(out, n, max);
        Ps_Cat(out, " s.", max);
        break;
    case PORT_HUB_FAILED:
        if (strcmp(v->failWord, "replaced") == 0) {
            Ps_Copy(out, "Your account connected from another copy of the game: this one is not connected any more.", max);
        } else if (strcmp(v->failWord, "banned") == 0) {
            Ps_Copy(out, "This account is suspended.", max);
        } else if (strcmp(v->failWord, "version_too_old") == 0) {
            Ps_Copy(out, "Your version of the game is out of date: update it to play online (Lobby, Quick Match and Ranked).", max); /* (part rachajuego13) */
        } else if (strcmp(v->failWord, "maintenance") == 0) {
            Ps_Copy(out, "The online service is in maintenance. Try again later.", max);
        } else {
            Ps_Copy(out, "Could not connect to the online service. Leave Dragon Online and come back to try again.", max);
        }
        break;
    default:
        Ps_Copy(out, "Connected: while you are in Dragon Online, other players can invite you.", max);
        *style = 5;
        break;
    }
}

/* Invite: the nick's field, send / cancel, leave the group; the group (leader and partner); the state of the
   invitation; the Hub's state. A full page (no model: the owner's decision for Invite). */
static void Om_DrawInvite(const PortHubParty *p, const PortHubView *v) {
    f32 l = 40.0f, x0 = l + 8.0f, x1 = 512.0f - l - 8.0f, mid = 256.0f, y;
    char t[400], u[80];
    s32 i, style, cur = sOmCur[OM_INVITE], open = p->outState == PORT_HUB_OUT_ASKED || p->outState == PORT_HUB_OUT_PENDING;
    Om_FullPanel(l);
    Om_HubLine(v, t, 400, &style);
    Om_FsBox(t, x0 + 16.0f, 66.0f, x1 - 16.0f, 0.5f, 13.0f, style == 4);
    /* the group */
    Ps_CopyRaw(u, "Your group", 80);
    Om_Row(x0 + 16.0f, 104.0f, u, 0.62f, 200.0f, 1);
    if (p->members == 2) {
        const char *leader = p->leader ? v->nick : p->mateNick, *member = p->leader ? p->mateNick : v->nick;
        Om_NickLine(t, 400, "Leader:", leader, p->leader ? "(you)" : "");
        Ps_Text(x0 + 28.0f, 114.0f, t, 0.55f, 380.0f, 0);
        Om_NickLine(t, 400, "Partner:", member, p->leader ? "" : "(you)");
        Ps_Text(x0 + 28.0f, 130.0f, t, 0.55f, 380.0f, 0);
    } else if (p->members == 1) {
        Ps_CopyRaw(t, "Only you for now (you lead it).", 400);
        Ps_Text(x0 + 28.0f, 114.0f, t, 0.55f, 380.0f, 4);
    } else {
        Ps_CopyRaw(t, "You are not in a group.", 400);
        Ps_Text(x0 + 28.0f, 114.0f, t, 0.55f, 380.0f, 4);
    }
    /* the rows */
    for (i = 0, y = 172.0f; i < OM_INVITE_ROWS; i++, y += 32.0f) {
        s32 on = i == cur, dim = (i == 2 && p->members == 0) || (i == 1 && !open && (p->members == 2 || (p->members == 1 && !p->leader)));
        Om_Pill(x0 + 24.0f, x1 - 24.0f, y, 13.0f, on, dim ? 0x50 : 0x80);
        if (on) {
            Om_Bug(x0 + 20.0f, y - 15.0f, x0 + 48.0f, y + 15.0f);
        }
        if (i == 0) {
            Ps_Copy(t, "Nick:", 400);
            Ps_Cat(t, " ", 400);
            if (sOmNick[0] != 0) {
                Ps_Cat(t, sOmNick, 400);
            } else {
                Ps_Copy(u, "(press {X} to type it)", 80);
                Ps_Cat(t, u, 400);
            }
            Om_FsLine(x0 + 56.0f, y - 8.0f, t, 0.62f, 0, 0);
        } else {
            Ps_CopyRaw(t, i == 1 ? (open ? "Cancel invitation" : "Send invitation") : "Leave the group", 400);
            Om_Row(x0 + 56.0f, y, t, 0.75f, 300.0f, on ? 1 : dim ? 4 : 0);
        }
    }
    /* the invitation's state (an old one's end is not said any more once in a full group, or in someone else's) */
    t[0] = 0;
    switch (p->members > 0 && !open && p->outState != PORT_HUB_OUT_ACCEPTED && (p->members == 2 || !p->leader) ? PORT_HUB_OUT_NONE : p->outState) {
    case PORT_HUB_OUT_ASKED:
        Ps_Copy(t, "Sending the invitation...", 400);
        break;
    case PORT_HUB_OUT_PENDING:
        Om_NickLine(t, 400, "Invitation sent to", p->outNick, ". Waiting for the answer:");
        Ps_Cat(t, " ", 400);
        Om_Num(u, p->outLeftS / 60, 1, 0);
        Ps_Cat(t, u, 400);
        Ps_Cat(t, ":", 400);
        Om_Num(u, p->outLeftS % 60, 2, 0);
        Ps_Cat(t, u, 400);
        break;
    case PORT_HUB_OUT_ACCEPTED:
        Om_NickLine(t, 400, "", p->outNick, "said yes: he is in your group and you lead it.");
        break;
    case PORT_HUB_OUT_DECLINED:
        Om_NickLine(t, 400, "", p->outNick, "said no. You can invite him again in 5 minutes.");
        break;
    case PORT_HUB_OUT_NO_ANSWER:
        Om_NickLine(t, 400, "No answer from", p->outNick, ". The player has to be in Dragon Online, not searching and not in a full group (check the nick).");
        break;
    case PORT_HUB_OUT_CANCELLED:
        Ps_Copy(t, strcmp(p->outWord, "reconnected") == 0 ? "The invitation was cancelled: the connection to the online service was lost." : "The invitation was cancelled.", 400);
        break;
    case PORT_HUB_OUT_REFUSED:
        Om_InviteRefused(p, t, 400);
        break;
    default:
        if (p->members == 2) {
            Ps_Copy(t, "Your group is full (2 players). Leave it to invite someone else.", 400);
        } else if (p->members == 1 && !p->leader) {
            Ps_Copy(t, "Only the leader of the group can invite.", 400);
        }
        break;
    }
    if (t[0] != 0) {
        Om_FsBox(t, x0 + 16.0f, 262.0f, x1 - 16.0f, 0.55f, 15.0f, 0);
    }
    if (p->nextInviteS > 0 && !open) {
        Ps_Copy(t, "You can send another invitation in", 400);
        Ps_Cat(t, " ", 400);
        Om_Num(u, p->nextInviteS, 1, 0);
        Ps_Cat(t, u, 400);
        Ps_Cat(t, " s.", 400);
        Ps_Align(1);
        Ps_Text(mid, 310.0f, t, 0.5f, 380.0f, 4);
        Ps_Align(0);
    }
}

static void Om_InviteSend(void) {
    if (sOmNick[0] == 0) {
        sOmKeyFor = 0; /* (part friends) */
        sOmKeyLen = 0;
        sOmKeyBuf[0] = 0;
        sOmKeyCur = 0;
        sOmKeyLower = 0;
        while (PortTbo_TextRead() != 0) {
        }
        sOmPage = OM_KEYS;
        Snd_PlaySe(1, 1);
        return;
    }
    if (Port_Hub_Invite(sOmNick)) {
        Snd_PlaySe(1, 1);
        Port_OnlineProfile_TestSay("invite: sent, nick length", Ps_Len(sOmNick));
    } else {
        Snd_PlaySe(1, 7);
        Port_OnlineProfile_TestSay("invite: refused here", 0);
    }
}

static void Om_InviteInput(Pad *pad, const PortHubParty *p) {
    u32 pr = pad->gamePressed;
    s32 cur = sOmCur[OM_INVITE];
    Ps_Move(&sOmCur[OM_INVITE], OM_INVITE_ROWS);
    if (pr & PADG_CROSS) {
        if (cur == 0) { /* the keyboard, with the nick there was */
            sOmKeyFor = 0; /* (part friends) */
            Ps_CopyRaw(sOmKeyBuf, sOmNick, 20);
            sOmKeyLen = Ps_Len(sOmKeyBuf);
            sOmKeyCur = 0;
            sOmKeyLower = 0;
            while (PortTbo_TextRead() != 0) { /* (no old typing) */
            }
            sOmPage = OM_KEYS;
            Snd_PlaySe(1, 1);
        } else if (cur == 1) {
            if (p->outState == PORT_HUB_OUT_PENDING) {
                Snd_PlaySe(1, Port_Hub_InviteCancel() ? 2 : 7);
            } else if (p->outState == PORT_HUB_OUT_ASKED) {
                Snd_PlaySe(1, 7);
            } else {
                Om_InviteSend();
            }
        } else {
            if (p->members > 0 && Port_Hub_PartyLeave()) {
                Snd_PlaySe(1, 2);
                Port_OnlineProfile_TestSay("invite: leave the group asked", p->members);
            } else {
                Snd_PlaySe(1, 7);
            }
        }
    } else if (pr & PADG_TRIANGLE) {
        sOmPage = OM_HUB;
        Snd_PlaySe(1, 2);
    }
}

/* The keyboard (the approved mock's, part 272m / 282m / 290m: 10 keys a row A..J, K..T, U..Z _ -, 0..9; the last row
   case, Paste, Delete, OK): a nick of 3 to 16 letters, numbers, _ and -. The PC keyboard types too (gs_input.c: Enter
   is OK, Esc back, Backspace deletes, Ctrl+V pastes). OK keeps the nick and sends the invitation at once. */
static const char kOmKeys[4][11] = { "ABCDEFGHIJ", "KLMNOPQRST", "UVWXYZ_-  ", "0123456789" };
static void Om_KeysDone(void) {
    if (sOmKeyLen < PORT_HUB_NICK_MIN) {
        Snd_PlaySe(1, 7);
        Port_OnlineProfile_TestSay("keyboard: OK refused, length", sOmKeyLen);
        return;
    }
    if (sOmKeyFor == 1) { /* (part friends) Add friend: the request */
        OmFr_KeysDone();
        return;
    }
    if (sOmKeyFor == 2) { /* (part menus12) Profile's new nick (sent with Save) */
        OmPf_KeysDone();
        return;
    }
    Ps_CopyRaw(sOmNick, sOmKeyBuf, 20);
    sOmPage = OM_INVITE;
    sOmCur[OM_INVITE] = 1;
    Port_OnlineProfile_TestSay("keyboard: OK, nick length", sOmKeyLen);
    Om_InviteSend();
}
static void Om_KeyAdd(char ch) {
    if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-')) {
        return;
    }
    if (sOmKeyLen < PORT_HUB_NICK_MAX) {
        sOmKeyBuf[sOmKeyLen++] = ch;
        sOmKeyBuf[sOmKeyLen] = 0;
    }
}
/* What the PC keyboard / a paste typed (8 Backspace, 13 Enter = OK, 27 Esc = back). */
static void Om_KeysTake(void) {
    s32 c;
    while ((c = PortTbo_TextRead()) != 0) {
        if (c == 8) {
            if (sOmKeyLen > 0) {
                sOmKeyBuf[--sOmKeyLen] = 0;
                Snd_PlaySe(1, 2);
            }
        } else if (c == 13) {
            Om_KeysDone();
            return;
        } else if (c == 27) {
            sOmPage = sOmKeyFor == 1 ? OM_FRIENDS : sOmKeyFor == 2 ? OM_PROFILE : OM_INVITE;
            Snd_PlaySe(1, 2);
            return;
        } else {
            Om_KeyAdd((char)c);
        }
    }
}
static void Om_KeysInput(Pad *pad) {
    u32 pr = pad->gamePressed, rp = pad->gameRepeat;
    s32 r = sOmKeyCur / 10, c = sOmKeyCur % 10, moved = 0;
    if (rp & (PADG_LEFT | PADG_RIGHT | PADG_LEFT2 | PADG_RIGHT2)) {
        s32 d = (rp & (PADG_RIGHT | PADG_RIGHT2)) ? 1 : -1;
        if (r == 4) { /* case 2 wide, Paste 3, Delete 2, OK 3 */
            static const s32 kAct[4] = { 0, 2, 5, 7 };
            s32 a = c == 0 ? 0 : c == 2 ? 1 : c == 5 ? 2 : 3;
            c = kAct[(a + d + 4) % 4];
        } else {
            do {
                c = (c + d + 10) % 10;
            } while (kOmKeys[r][c] == ' ');
        }
        moved = 1;
    } else if (rp & (PADG_UP | PADG_DOWN | PADG_UP2 | PADG_DOWN2)) {
        s32 d = (rp & (PADG_DOWN | PADG_DOWN2)) ? 1 : -1;
        r = (r + d + 5) % 5;
        if (r == 4) {
            c = c < 2 ? 0 : c < 5 ? 2 : c < 7 ? 5 : 7;
        } else if (kOmKeys[r][c] == ' ') {
            c = 7;
        }
        moved = 1;
    }
    if (moved) {
        sOmKeyCur = r * 10 + c;
        Snd_PlaySe(1, 0);
        return;
    }
    Om_KeysTake();
    if (sOmPage != OM_KEYS) {
        return;
    }
    if (pr & PADG_L2) {
        while (PortTbo_TextRead() != 0) {
        }
        PortTbo_PasteText();
        Snd_PlaySe(1, 1);
    } else if (pr & (PADG_L1 | PADG_R1)) {
        sOmKeyLower ^= 1;
        Snd_PlaySe(1, 0);
    } else if (pr & PADG_SQUARE) {
        if (sOmKeyLen > 0) {
            sOmKeyBuf[--sOmKeyLen] = 0;
            Snd_PlaySe(1, 2);
        }
    } else if (pr & PADG_START) {
        Om_KeysDone();
    } else if (pr & PADG_CROSS) {
        if (r == 4) {
            if (c == 0) {
                sOmKeyLower ^= 1;
                Snd_PlaySe(1, 0);
            } else if (c == 2) {
                while (PortTbo_TextRead() != 0) {
                }
                PortTbo_PasteText();
                Snd_PlaySe(1, 1);
            } else if (c == 5) {
                if (sOmKeyLen > 0) {
                    sOmKeyBuf[--sOmKeyLen] = 0;
                }
                Snd_PlaySe(1, 2);
            } else {
                Om_KeysDone();
            }
        } else if (sOmKeyLen < PORT_HUB_NICK_MAX) {
            char ch = kOmKeys[r][c];
            if (sOmKeyLower && ch >= 'A' && ch <= 'Z') {
                ch = (char)(ch - 'A' + 'a');
            }
            Om_KeyAdd(ch);
            Snd_PlaySe(1, 1);
        } else {
            Snd_PlaySe(1, 7);
        }
    } else if (pr & PADG_TRIANGLE) {
        sOmPage = sOmKeyFor == 1 ? OM_FRIENDS : sOmKeyFor == 2 ? OM_PROFILE : OM_INVITE;
        Snd_PlaySe(1, 2);
    }
}
static void Om_DrawKeys(void) {
    f32 l = 40.0f, x0 = l + 8.0f, x1 = 512.0f - l - 8.0f;
    f32 cw = (x1 - x0 - 32.0f) / 10.0f, kx, ky;
    s32 r, c;
    char t[48], u[8];
    Om_FullPanel(l);
    Ps_Text(x0 + 14.0f, 68.0f, sOmKeyFor == 1 ? "Add a friend: his nick" : sOmKeyFor == 2 ? "Your new nick" : "Invite to your group: his nick", 0.6f, 300.0f, 2);
    Om_Pill(x0 + 16.0f, x1 - 16.0f, 100.0f, 14.0f, 0, 0x80);
    Ps_CopyRaw(t, sOmKeyBuf, 48);
    if ((sOmFrames / 20) % 2 == 0 && sOmKeyLen < PORT_HUB_NICK_MAX) {
        Ps_Cat(t, "_", 48);
    }
    Om_Row(x0 + 30.0f, 100.0f, t, 0.75f, 300.0f, 0);
    Om_Num(t, sOmKeyLen, 1, 0);
    Ps_Cat(t, " / ", 48);
    Om_Num(u, PORT_HUB_NICK_MAX, 1, 0);
    Ps_Cat(t, u, 48);
    Ps_Align(2);
    Ps_Text(x1 - 26.0f, Ps_TextTop(100.0f, 0.5f), t, 0.5f, 80.0f, 3);
    Ps_Align(0);
    /* (the places by steps, not (f32) of the loop's counter: part 290m, a helper this build does not have) */
    for (r = 0, ky = 136.0f; r < 5; r++, ky += 34.0f) {
        for (c = 0, kx = x0 + 16.0f; c < 10; c++, kx += cw) {
            s32 on = sOmKeyCur == r * 10 + c;
            char k[12];
            if (r < 4) {
                char ch = kOmKeys[r][c];
                if (ch == ' ') {
                    continue;
                }
                if (sOmKeyLower && ch >= 'A' && ch <= 'Z') {
                    ch = (char)(ch - 'A' + 'a');
                }
                k[0] = ch;
                k[1] = 0;
                Om_Pill(kx + 2.0f, kx + cw - 2.0f, ky, 12.0f, on, 0x80);
                Ps_Align(1);
                Ps_Text(kx + cw * 0.5f, Ps_TextTop(ky, 0.7f), k, 0.7f, cw, 0);
                Ps_Align(0);
            } else if (c == 0 || c == 2 || c == 5 || c == 7) {
                f32 w3 = cw * (c == 0 || c == 5 ? 2.0f : 3.0f);
                Om_Pill(kx + 2.0f, kx + w3 - 2.0f, ky, 12.0f, on, 0x80);
                Ps_Align(1);
                Ps_Text(kx + w3 * 0.5f, Ps_TextTop(ky, 0.6f), c == 0 ? (sOmKeyLower ? "ABC" : "abc") : c == 2 ? "Paste" : c == 5 ? "Delete" : "OK",
                        0.6f, w3, 0);
                Ps_Align(0);
            }
        }
    }
    {   /* the ladybug beside the key */
        s32 kc = sOmKeyCur % 10, kr = sOmKeyCur / 10;
        f32 bx = x0 + 16.0f + (f32)kc * cw, by = 136.0f + (f32)kr * 34.0f;
        Om_Bug(bx - 12.0f, by - 14.0f, bx + 12.0f, by + 10.0f);
    }
}

/* ---------------------------------------------------------------------------------------------------- the model */
/* The viewer's look (the approved mock's numbers, part 259: farther, lower, almost level; the large and giant models
   brought to 2750). */
static void Om_ViewStart(void) {
    sOmView = Port_View4SelBegin(1, 1);
    sOmShowing = sOmMateShowing = -1;
    sOmModelAway = 0;
    if (sOmView) {
        Port_View4SelMenuLook(1, 1500, 0, 1500, 4800, -800, 8, 2750);
        Port_View4SelMenuMate(30000, -1700); /* (part R6b: the partner out of the picture until his model is there) */
    }
}

/* (part R6b) 1 when the viewer shows the group partner's model asked of place 3 (his, not an earlier partner's) */
static s32 Om_MateShown(void) {
    return sOmView && sOmMateShowing >= 0 && Port_View4SelShown(3, NULL, NULL) == sOmMateShowing;
}

/* Once a frame: the favourite in place 1 (my place: the right stick turns it), the favourite map behind; no favourite any
   more = the viewer started again (it has no way to empty a place). (part R6b) The group partner's favourite in place 3
   (my team's place behind: to the right of mine and farther back; its first costume). He stands in his place only on the
   first page (`show`) and once the viewer shows HIS model; otherwise (another page, out of the group, no favourite,
   another partner's model still there while his loads) he is moved far off to the side, out of the picture: no restart
   of the viewer (my model and the map stay), and a full page's window never has him sticking out at its side. */
/* (part menus12, B) the group partner: his look as the Hub said it, his saved skin / accessories (port/src/gs/net_cosm.c,
   net_shop.c, bt3_accessory.c), this player's look told the Hub (net_hub.c) */
extern int Port_Cosm_MateLook(int *c, int *cos, int *dmg);
extern int PortShop_MateWear(int chara, int costume);
extern void Bt3Acc_MenuObjectOn(int m, int id);
extern s32 Port_View4SelObjId(s32 q); /* menu_h_b.c */
extern s32 Port_View4SelTaunt(s32 q); /* (part menus12) menu_h_b.c: a place's taunt again */
/* (part menus12, the owner: L1 = the model's taunt on every page that shows it on the right, except the Inventory, whose
   L1 / R1 change its tabs; the Shop's list too) */
static s32 Om_TauntPage(void) {
    return sOmPage == OM_HUB || sOmPage == OM_QUICK || sOmPage == OM_RANKED || sOmPage == OM_RSEARCH || sOmPage == OM_LOBBY ||
           sOmPage == OM_PROFILE || (sOmPage == OM_STORE && PortShop_TauntOk());
}
extern int Port_Hub_Look(int c, int cos, int dmg);
static void Om_ViewFrame(Pad *pad, s32 fav, s32 look, s32 map, s32 mate, s32 mateLook, s32 show) {
    if (sOmView && sOmShowing >= 0 && fav < 0) {
        Port_View4SelEnd(1);
        Om_ViewStart();
    }
    if (mate != sOmMateSaid) {
        Port_OnlineProfile_TestSay("partner's model", mate); /* (its log line, once a change) */
        sOmMateSaid = mate;
    }
    if (!sOmView) {
        return;
    }
    Port_View4SelMap(map);
    if (fav >= 0) {
        Port_View4SelWant(1, fav, look); /* (parts G1-G3: Customize's costume) */
    }
    if (mate >= 0) {
        Port_View4SelWant(3, mate, mateLook); /* (part menus12, B: his costume, battle-damaged version or skin) */
    }
    sOmShowing = fav;
    sOmMateShowing = mate;
    Port_View4SelMenuMate(Om_MateShown() && show ? 3600 : 30000, -1700); /* (the approved mock's place, part 259) */
    Port_View4SelFrame(pad->gameRight[0]);
}

/* (part R6b) The group partner's nick over his model's head (a fixed place measured on captures, as the mock's: this
   camera puts his head at about x 465, y 160 of the page in Widescreen, Stretched and 4:3; the mock's x 472, y 86 was
   for its higher camera and would sit on the "Group:" line), in the Menu font as mine under my model. */
static void Om_DrawMateNick(const PortHubParty *p) {
    char t[24];
    Ps_CopyRaw(t, p->mateNick, 24);
    Ps_Align(1);
    Om_Row(465.0f, 150.0f, t, 0.6f, 160.0f, 0);
    Ps_Align(0);
}

/* (part R4) Quick Match and Ranked: their pages, the search, Match found, the matchmaker's room (a file of its own) */
#define OM_MM_INSIDE
#include "online_mm.c"

/* ------------------------------------------------------------------------------------------------ the test driver */
/* (testing) BT3_OM_SCRIPT=<steps>: the menu's own buttons pressed by the program, so a copy with a window can be looked
   at without anybody at it. Steps, comma separated: wN wait N frames, cN the page's cursor to row N, x t o s press
   Cross / Triangle / Circle / Start, pN print "shot N" (the test takes its picture), gN wait for the sign-in's state N
   (PORT_LOGIN_*), m wait for the profile and the model (or none), (part R6b) k wait for the group partner's model, q end
   the program (exit 0). Refused (exit 3) unless BT3_BACKEND_URL is a local test backend (http://127.0.0.1:<port>): a test never reaches the real service. */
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
/* (part R6) the script's start, before anything is asked of anyone (the saved session's renewal, the Hub): refused
   (exit 3) unless BT3_BACKEND_URL is http://127.0.0.1:<port> AND BT3_RELAY_URL is ws://127.0.0.1:<port>. */
static void Om_ScriptInit(void) {
    if (sOmScrOn >= 0) {
        return;
    }
    sOmScrOn = Port_OnlineProfile_TestScript(sOmScr, 400);
    sOmScrAt = 0;
    if (sOmScrOn) {
        if (!Port_OnlineProfile_TestLocal()) {
            printf("bt3: online menu: test script refused: BT3_BACKEND_URL is not http://127.0.0.1:<port> or BT3_RELAY_URL is not ws://127.0.0.1:<port>%c", 10);
            Port_OnlineProfile_TestEnd(3);
        }
        printf("bt3: online menu: test script on%c", 10);
    }
}
/* (part R6) more steps: hN wait for the Hub's state N (PORT_HUB_*), jN for our invitation's state N (PORT_HUB_OUT_*),
   eN for a group of N members, iN for N invitations received; n<letters>. the nick typed (on the keyboard page as the
   PC keyboard would, else straight into Invite's field), up to the dot. Those waits last up to 150 s. */
static void Om_Script(Pad *pad, const PortLoginStatus *st, const PortOnlineProfile *pr, const PortHubView *hv, const PortHubParty *hp) {
    char op;
    Om_ScriptInit();
    if (!sOmScrOn) {
        return;
    }
    if (sOmScrWait > 0) {
        sOmScrWait--;
        return;
    }
    if (OmLb_ScriptBusy()) { /* (part Lobby) its waits */
        return;
    }
    if (sOmScrUntil >= 0) {
        s32 u = sOmScrUntil, done, cap = u >= 200 ? 9000 : 3600;
        done = u >= 800 ? OmFr_ScriptDone(u) /* (part friends) a b d y z P */
             : u == 690 ? !PortShop_Busy() /* (parts G1-G3) W (integration 10: 690, as 700 + N is R4's uN) */
             : u >= 700 ? sOmPage == u - 700 /* (part R4) uN: the page N */
             : u == 600 ? Om_MateShown() /* (part R6b) k */
             : u >= 650 && u < 660 ? OmRf_ScriptDone(u - 650) /* (part sorteo15) Q */
             : u == 100 ? (!Om_SignedIn(st) || pr->state == PORT_OPROF_ERROR ||
                           (pr->state == PORT_OPROF_READY && (pr->favChara < 0 || Port_View4SelShown(1, NULL, NULL) == pr->favChara)))
             : u >= 500 ? hp->inN == u - 500
             : u >= 400 ? hp->members == u - 400
             : u >= 300 ? hp->outState == u - 300
             : u >= 200 ? hv->state == u - 200
                        : st->state == u;
        if (done) {
            sOmScrUntil = -1;
        } else if (++sOmScrT > cap) {
            Port_OnlineProfile_TestSay("test script: still waiting, step", sOmScrAt);
            Port_OnlineProfile_TestSay("test script: the wait was", u);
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
        if (sOmPage == OM_STORE) { /* (parts G1-G3) the shop's page's own cursor */
            PortShop_ScriptCursor(Om_ScrNum());
            break;
        }
        if (sOmPage == OM_FRIENDS) { /* (part friends) the page's own cursor */
            OmFr_ScriptCursor(Om_ScrNum());
            break;
        }
        if (sOmPage == OM_PROFILE) { /* (part menus12) Profile's rows */
            OmPf_ScriptCursor(Om_ScrNum());
            break;
        }
        sOmCur[sOmPage] = Om_ScrNum() % (sOmPage == OM_INVITE ? OM_INVITE_ROWS : OmMm_Rows(sOmPage) > 0 ? OmMm_Rows(sOmPage) : OM_ROWS);
        break;
    case 'L': /* (parts G1-G3) Left, Right, Up, Down, Square, R1; W waits until the shop has no request under way */
        pad->gamePressed |= PADG_LEFT;
        pad->gameRepeat |= PADG_LEFT;
        break;
    case 'R':
        if (sOmPage != OM_STORE) { /* (integration 10) R and T are the Lobby's steps too (part Lobby: R wait, T teams): theirs outside the shop */
            OmLb_ScriptOp(op);
            break;
        }
        pad->gamePressed |= PADG_RIGHT;
        pad->gameRepeat |= PADG_RIGHT;
        break;
    case 'U':
        pad->gamePressed |= PADG_UP;
        pad->gameRepeat |= PADG_UP;
        break;
    case 'D':
        pad->gamePressed |= PADG_DOWN;
        pad->gameRepeat |= PADG_DOWN;
        break;
    case 'S':
        pad->gamePressed |= PADG_SQUARE;
        break;
    case 'T':
        if (sOmPage != OM_STORE) { /* (integration 10) see R */
            OmLb_ScriptOp(op);
            break;
        }
        pad->gamePressed |= PADG_R1;
        break;
    case 'W':
        sOmScrUntil = 690; /* (integration 10: 700 + N is R4's uN) */
        sOmScrT = 0;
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
    case 'k': /* (part R6b) wait for the group partner's model */
        sOmScrUntil = 600;
        sOmScrT = 0;
        break;
    case 'u': /* (part R4) wait for the page N (OM_*: 5 Quick Match, 6 Ranked, 7 Ranked Search, 8 Searching, 9 Match found, 10 the room) */
        sOmScrUntil = 700 + Om_ScrNum();
        sOmScrT = 0;
        break;
    case 'l': /* (part R4) left / right on the page (l0 left, l1 right) */
        pad->gameRepeat |= Om_ScrNum() ? PADG_RIGHT : PADG_LEFT;
        break;
    case 'h':
    case 'j':
    case 'e':
    case 'i':
        sOmScrUntil = (op == 'h' ? 200 : op == 'j' ? 300 : op == 'e' ? 400 : 500) + Om_ScrNum();
        sOmScrT = 0;
        break;
    case 'n': {
        s32 k = 0;
        if (sOmPage != OM_KEYS) {
            sOmNick[0] = 0;
        }
        while (sOmScr[sOmScrAt] != 0 && sOmScr[sOmScrAt] != '.' && k < 19) {
            if (sOmPage == OM_KEYS) {
                Om_KeyAdd(sOmScr[sOmScrAt]);
            } else {
                sOmNick[k] = sOmScr[sOmScrAt];
                sOmNick[k + 1] = 0;
            }
            k++;
            sOmScrAt++;
        }
        if (sOmScr[sOmScrAt] == '.') {
            sOmScrAt++;
        }
        break;
    }
    case 'q':
        Port_OnlineProfile_TestEnd(0);
        break;
    case 'a': /* (part friends) waits: a N friends, b N received, d N sent, y the notice (1 / 0), z presence, P action state */
    case 'b':
    case 'd':
    case 'y':
    case 'z':
    case 'P':
        if (op == 'P' && sOmPage == OM_LROOM && !OmFr_PickUp()) { /* (integration 11) P is the Lobby's step too (part randsel: the
                                                                      leader's L1): theirs in the room, the friends' wait elsewhere */
            OmLb_ScriptOp(op);
            break;
        }
        sOmScrUntil = 800 + 20 * OmFr_ScriptKind(op) + Om_ScrNum();
        sOmScrT = 0;
        break;
    case 'J': /* (part sorteo15) R2 */
        pad->gamePressed |= PADG_R2;
        break;
    case 'Q': /* (part sorteo15) QN: wait for the weekly draw: 1 its answer, 2 its notice, 3 a number, 0 no notice */
        sOmScrUntil = 650 + Om_ScrNum();
        sOmScrT = 0;
        break;
    case 'v': /* (part friends) L1 */
        pad->gamePressed |= PADG_L1;
        break;
    default:
        OmLb_ScriptOp(op); /* (part Lobby) its steps */
        break;
    }
}

/* (part Lobby) the Lobby by code: its pages, its room and its session (a file of its own) */
#define OM_LOBBY_INSIDE
#include "online_lobby.c"

/* (part friends) Friends, the friend request's notice, the lobby's "invite a friend" (a file of its own) */
#define OM_FR_INSIDE
#include "online_friends.c"

/* (part menus12) Ranked > Ranking, Ranked > Rules, the first page's Top 10 (a file of its own; after Friends: its renders) */
#define OM_RK_INSIDE
#include "online_rank.c"
#define OM_TV_INSIDE /* (part tv15) the TV of replays */
#include "online_tv.c"

/* (part sorteo15) the weekly draw: the top row's number, its help (R2), the last draw's notice (a file of its own) */
#define OM_RF_INSIDE
#include "online_raffle.c"

/* (part menus12) Profile with an account: its page, its Save (a file of its own) */
#define OM_PF_INSIDE
#include "online_prof.c"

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
    sOmMsgTex = NULL;
    if (sOmMain != NULL) { /* (part randsel) the main menu's message window: its pack (21), its textures (1) */
        u8 *wp = MPACK_AT(sOmMain, 21);
        void *r = MPACK_AT(wp, 1);
        Res_RelocateOffsets(&r, r, r);
        sOmMsgTex = r;
    }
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
    sOmWin = sOmMain = sOmBg = sOmBars = sOmCursor = sOmIcons = sOmTrBars = sOmPanel = sOmBug = sOmZeni = sOmDc = sOmHist = sOmMsgTex = NULL;
    sOmRanks = 0;
}

static s32 Om_Run(void) {
    s32 leaving = 0;
    PortLoginStatus st;
    PortOnlineProfile pr;
    PortHubView hv;
    PortHubParty hp;
    char help[400], title[40];

    Om_ScriptInit(); /* (part R6: a test's refusal comes before anything is asked of anyone) */
    OmLb_ScriptGuard(); /* (part Lobby: the lobby's test needs a local meeting point and STUN off) */
    sOmPage = OM_HUB;
    memset(sOmCur, 0, sizeof(sOmCur));
    sOmPop = POP_NONE;
    sOmFrames = 0;
    sOmTextEnd = 0.0f;
    sOmHubAsked = 0;
    sOmHubGuest = 0; /* (part menus12) */
    sOmToastT = 0;
    sOmTyping = 0;
    sMmRoomSt = 0; /* (part R4) */
    sMmNote[0] = 0;
    Om_Load();
    Om_ViewStart();
    PortShop_MenuOpen(); /* (parts G1-G3) */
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
        Port_Raffle_Ask(); /* (part sorteo15) the weekly draw */
        Port_Friends_Refresh(); /* (part friends) the friends and the requests (their notices) */
    }
    printf("bt3: online menu: open (model viewer %d)%c", (int)sOmView, 10);
    ColorFade_StartIn(0, 0, 0, 0x14);
    while (1) {
        Pad *pad;
        s32 live, guest, fav, look, model, mate, mateModel, mateLook;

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
        Port_Ranking_Step(); /* (part menus12) the ranking's answers */
        OmRf_Frame();        /* (part sorteo15) the weekly draw's answers, its "number got" toast */
        OmTv_Frame();
        if (st.state != sOmLastLogin) { /* a sign-in that ended: the profile; signed out (or lost): forgotten */
            Port_OnlineProfile_TestSay("sign-in state", st.state); /* (its log line, at once) */
            if (st.state == PORT_LOGIN_SIGNED_IN) {
                Port_OnlineProfile_Ask();
                Port_Raffle_Ask(); /* (part sorteo15) */
                Port_Friends_Refresh(); /* (part friends) */
            } else if (sOmLastLogin == PORT_LOGIN_SIGNED_IN && st.state != PORT_LOGIN_CHECKING) {
                Port_OnlineProfile_Forget();
                Port_Raffle_Forget(); /* (part sorteo15) */
                Port_Friends_Forget(); /* (part friends) */
                Port_Ranking_Forget(); /* (part menus12) */
            }
            sOmLastLogin = st.state;
        }
        Port_OnlineProfile_Get(&pr);
        guest = !Om_SignedIn(&st);
        PortShop_Step(!guest);                /* (parts G1-G3) the shop's answers; signed out = forgotten */
        PortShop_Zeni(&pr.hasZeni, &pr.zeni); /* (a purchase's balance, newer than the wallet's) */
        /* (part R6) the Hub: connected with an account; what it said; the group now */
        Om_HubKeep(&st);
        Port_Hub_View(&hv);
        OmMm_Before(&hv); /* (part R4: a match's session that is over, before this frame's events) */
        Om_HubEvents();
        Port_Hub_View(&hv);
        Port_Hub_Party(&hp);
        if (!sOmHubAsked) {
            memset(&hp, 0, sizeof(hp));
        }
        OmMm_Frame(&st, &hv, &hp); /* (part R4) the match's room and its session */
        if (guest && (sOmPage == OM_RANKED || sOmPage == OM_RSEARCH)) { /* (signed out meanwhile: Ranked needs the account) */
            sOmPage = OM_HUB;
        }
        OmLb_Frame(&st, live); /* (part Lobby) the lobby's news, its session */
        if (!guest) { /* (part friends) the lists' answers, the notice, and the Hub told in a match / in the menu */
            Port_Friends_Step();
            OmFr_NoticeFrame();
            Port_Friends_HubStatus(sMmRoomSt == 3 || (sOmPage == OM_LGO && sLbGoT < 0));
        }
        if (sOmToastT > 0 && hp.inN == 0) {
            sOmToastT--;
        }
        if (live) {
            Om_Script(pad, &st, &pr, &hv, &hp);
        }
        if (sOmPage == OM_KEYS && !live) { /* (what a paste typed arrives also during the fade) */
            Om_KeysTake();
        }
        {   /* the PC keyboard types on the keyboard page (its typing keys are not the pad's then); back to the pad the
               moment the page is left (the approved mock's part 290m) */
            s32 typing = (sOmPage == OM_KEYS || sOmPage == OM_LKEYS) && !leaving; /* (part Lobby: its keyboard too) */
            if (typing != sOmTyping) {
                PortTbo_TextMode(typing);
                sOmTyping = typing;
            }
        }

        if (live && sOmPop == POP_NONE && !OmLb_PopUp()) {
            Om_NoticeInput(pad, &hp); /* (START / Circle on an invitation's notice, on every page) */
        }
        if (live && sOmPop == POP_NONE && !OmLb_PopUp() && (pad->gamePressed & PADG_L1) && Om_TauntPage()) {
            /* (part menus12) L1: the model's taunt, from its start each press (a playing one is cut). Only on this screen: the
               owner did not want it sent to the group partner (Cloudflare bills per message) */
            s32 played;
            pad->gamePressed &= ~(u32)PADG_L1;
            played = Port_View4SelTaunt(1);
            printf("bt3: online menu: L1: taunt %d%c", (int)played, 10);
        }
        if (live && sOmPop != POP_NONE) {
            Om_PopInput(pad);
        } else if (live && sOmPage == OM_FRIENDS) { /* (part friends) */
            if (guest) {
                sOmPage = OM_HUB;
            } else {
                OmFr_Input(pad, &hp);
            }
        } else if (live) {
            switch (sOmPage) {
            case OM_HUB:
                Ps_Move(&sOmCur[OM_HUB], OM_ROWS);
                if (OmRf_HubInput(pad, &st)) { /* (part sorteo15) R2: the weekly draw's help */
                } else if (pad->gamePressed & PADG_CROSS) {
                    Om_HubEnter(&st);
                } else if ((pad->gamePressed & PADG_CIRCLE) && hp.inN == 0 && !OmFr_NoticeOn() && !OmLb_OfferInput(NULL)) {
                    OmRk_Top10Toggle(); /* (part menus12: the Top 10; a notice at the bottom left takes Circle first) */
                } else if ((pad->gamePressed & PADG_R1) && !guest) { /* (part tv15) R1: the TV (its icon at the top; only with an account) */
                    OmTv_Enter();
                } else if (pad->gamePressed & PADG_SQUARE) { /* (part reportes13) Square "Visit us": btleague.org/tagteam */
                    extern int Port_Login_OpenSite(void); /* gs/net_login.c: in the system's browser, on its own thread */
                    s32 ok = Port_Login_OpenSite();
                    Snd_PlaySe(1, ok ? 1 : 7);
                    Port_OnlineProfile_TestSay("Square: visit us (the Tag Team's site)", ok);
                } else if (pad->gamePressed & PADG_TRIANGLE) {
                    Snd_PlaySe(1, 2);
                    leaving = 1;
                    ColorFade_StartOut(0, 0, 0, 0x14);
                }
                break;
            case OM_PROFILE:
                if (Om_SignedIn(&st) && sOmPop == POP_NONE) { /* (part menus12) */
                    if (!OmPf_Input(pad, &st, &pr)) {
                        sOmPage = OM_HUB;
                    }
                } else {
                    Om_ProfileInput(pad, &st);
                }
                break;
            case OM_RANKING: /* (part menus12) */
                if (guest) {
                    sOmPage = OM_HUB;
                } else {
                    OmRk_RankingInput(pad);
                }
                break;
            case OM_RULES:
                OmRk_RulesInput(pad);
                break;
            case OM_RAFFLE: /* (part sorteo15) */
                if (guest) {
                    sOmPage = OM_HUB;
                } else {
                    OmRf_Input(pad);
                }
                break;
            case OM_TV: /* (part tv15) */
                if (guest) {
                    sOmPage = OM_HUB;
                } else {
                    OmTv_Input(pad);
                }
                break;
            case OM_SOON:
                if (pad->gamePressed & (PADG_TRIANGLE | PADG_CIRCLE | PADG_CROSS)) {
                    sOmPage = OM_HUB;
                    Snd_PlaySe(1, 2);
                }
                break;
            case OM_INVITE:
                if (guest) { /* (signed out meanwhile: Invite needs the account) */
                    sOmPage = OM_HUB;
                } else {
                    Om_InviteInput(pad, &hp);
                }
                break;
            case OM_KEYS:
                if (guest) {
                    sOmPage = OM_HUB;
                } else {
                    Om_KeysInput(pad);
                }
                break;
            case OM_STORE: /* (parts G1-G3) */
                if (guest || !PortShop_Input(pad)) {
                    sOmPage = OM_HUB;
                }
                break;
            case OM_LOBBY: /* (part Lobby) */
            case OM_LKEYS:
            case OM_LROOM:
            case OM_LGO:
                OmLb_Input(pad);
                break;
            default: /* (part R4) Quick Match, Ranked, the search */
                OmMm_Input(pad, &st, &hv, &hp);
                break;
            }
        }

        /* the model: the favourite of a signed-in account, over its favourite map */
        fav = !guest && pr.state == PORT_OPROF_READY ? pr.favChara : -1;
        /* (part R6b) and the group partner's favourite (his public profile, asked once per partner), behind mine */
        mate = Port_OnlineProfile_MateFav(!guest && sOmHubAsked && hp.members == 2 ? hp.mateNick : "");
        mate = !guest && sOmHubAsked && hp.members == 2 && hp.mateNick[0] != 0 ? mate : -1;
        mateLook = 0;
        if (!guest && pr.state == PORT_OPROF_READY) { /* (part menus12, B) this player's saved favourite, for the partner's menu */
            extern void Relay4_SetLook(int c, int cos, int dmg); /* port/src/gs/net_relay4.c (fixb13) */
            Port_Hub_Look(pr.favChara, pr.favCostume, pr.favDamaged);
            Relay4_SetLook(pr.favChara, pr.favCostume, pr.favDamaged); /* (fixb13) and for the session's hello: the select starts on it */
            {
                extern void Relay4_SetLookMap(int map); /* (part mapafav14) the saved favourite map, while "preselect" is on */
                Relay4_SetLookMap(OmPf_PreMap() ? pr.favMap : -1);
            }
        } else if (guest) {
            extern void Relay4_SetLook(int c, int cos, int dmg);
            extern void Relay4_SetLookMap(int map);
            Relay4_SetLook(-1, 0, 0); /* (fixb13: a guest: no favourite) */
            Relay4_SetLookMap(-1);    /* (part mapafav14: nor a map: Random, as before) */
        }
        if (mate >= 0 || (!guest && sOmHubAsked && hp.members == 2)) { /* (part menus12, B) the partner as he saved himself */
            s32 mc = -1, mcos = 0, mdmg = 0;
            if (Port_Cosm_MateLook((int *)&mc, (int *)&mcos, (int *)&mdmg)) {
                mate = mc;
                mateLook = (mdmg ? 4 : 0) + (mcos & 3);
            }
        }
        {
            s32 ml = PortShop_MateWear(mate, mateLook & 7); /* (his skin's look once checked; -1: his costume; fixb13: & 7, his battle-damaged version too) */
            if (ml >= 0) {
                mateLook = ml;
            }
        }
        look = 0;
        if (sOmPage == OM_STORE) { /* (parts G1-G3) Customize / the view: the character being dressed, its costume */
            s32 c2 = -1, l2 = 0;
            if (PortShop_Model(fav, &c2, &l2) && c2 >= 0) {
                fav = c2;
                look = l2;
            }
        }
        {   /* (part menus12) the favourite's costume (and its battle-damaged version) everywhere; on Profile the drafts */
            s32 favMap = !guest && pr.state == PORT_OPROF_READY ? pr.favMap : -1, c3, l3, m3;
            if (sOmPage != OM_STORE && fav >= 0) {
                look = (pr.favDamaged ? 4 : 0) + (pr.favCostume & 3);
            }
            if (!guest && OmPf_Model(&c3, &l3, &m3)) {
                fav = c3;
                look = l3;
                favMap = m3;
            }
            /* (part G3) the shop's pieces on Customize / the item view; (part menus12) elsewhere what is saved for the model shown */
            look = PortShop_Frame(sOmPage == OM_STORE, sOmPage == OM_STORE ? -1 : fav, look);
            /* (part menus12, the owner: the partner also on Quick Match, Ranked and the ranked search) */
            Om_ViewFrame(pad, fav, look, favMap, mate, mateLook, sOmPage == OM_HUB || sOmPage == OM_QUICK || sOmPage == OM_RANKED || sOmPage == OM_RSEARCH);
        }
        model = sOmView && fav >= 0 && (sOmPage == OM_HUB || (sOmPage == OM_PROFILE && !guest) || OmMm_ShowsModel(sOmPage) || OmLb_ShowsModel(sOmPage)); /* (part R4 / Lobby: the lists keep it) */
        mateModel = mate >= 0 && Om_MateShown() && (sOmPage == OM_HUB || sOmPage == OM_QUICK || sOmPage == OM_RANKED || sOmPage == OM_RSEARCH);
        Bt3Acc_MenuObjectOn(1, sOmView && mate >= 0 ? Port_View4SelObjId(3) : -1); /* (part menus12, B) his accessories on his model */
        {   /* (part menus12) the full pages of Ranked > Ranking / Rules have no model (the owner, 2026-11-25: "sin modelo en las de
               pantalla completa"; their window is narrow): it stands far off to the side meanwhile (the viewer keeps it: no reload) */
            s32 away = sOmPage == OM_RANKING || sOmPage == OM_RULES || sOmPage == OM_RAFFLE || sOmPage == OM_TV; /* (part sorteo15: its help too; part tv15: the TV's too) */
            if (sOmView && away != sOmModelAway) {
                Port_View4SelMenuLook(1, away ? 30000 : 1500, 0, 1500, 4800, -800, 8, 2750);
                sOmModelAway = away;
            } else if (!sOmView) {
                sOmModelAway = 0;
            }
        }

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
            Om_DrawHub(sOmCur[OM_HUB], guest, &hv);
            OmRk_DrawTop10(); /* (part menus12) */
            break;
        case OM_RANKING: /* (part menus12) */
            OmRk_DrawRanking();
            break;
        case OM_RULES:
            OmRk_DrawRules();
            break;
        case OM_RAFFLE: /* (part sorteo15) */
            OmRf_Draw();
            break;
        case OM_TV: /* (part tv15) */
            OmTv_Draw();
            break;
        case OM_PROFILE:
            if (Om_SignedIn(&st)) { /* (part menus12) */
                OmPf_Draw(&st, &pr);
                OmPf_DrawUnder();
            } else {
                Om_DrawProfile(&st);
            }
            break;
        case OM_SOON:
            Om_DrawSoon();
            break;
        case OM_INVITE:
            Om_DrawInvite(&hp, &hv);
            break;
        case OM_KEYS:
            Om_DrawKeys();
            break;
        case OM_STORE: /* (parts G1-G3) */
            PortShop_Draw(sOmFrames);
            break;
        case OM_FRIENDS: /* (part friends) */
            OmFr_Draw(&hp);
            break;
        case OM_LOBBY: /* (part Lobby) */
        case OM_LKEYS:
        case OM_LROOM:
        case OM_LGO:
            OmLb_Draw();
            break;
        default: /* (part R4) */
            OmMm_Draw(&hv, &hp);
            break;
        }
        Om_DrawTop(&st, &pr, model);
        if (sOmPage == OM_HUB) { /* (part sorteo15) R2, the coupon and the draw number, left of the Zeni */
            OmRf_DrawTop(&st);
        }
        if (sOmPage == OM_HUB && sOmHubAsked) { /* (part R6) the group's partner, under the account's numbers */
            Om_DrawMate(&hp, &hv, model ? 80.0f : 98.0f);
        }
        if (mateModel && !OmRk_Top10On()) { /* (part R6b) his nick over his model (part menus12: not under the Top 10, as the mock) */
            Om_DrawMateNick(&hp);
        }
        Om_Help(&st, help);
        Om_LowBox(help);
        if (sOmHubAsked) {
            Om_DrawNotice(&hp, &hv); /* (part R6) the notice at the bottom left */
        }
        if (sOmPage == OM_STORE) { /* (parts G1-G3) the shop's own message window */
            PortShop_DrawPop();
        }
        if (sOmPop != POP_NONE) {
            Om_PopDraw();
        }
        OmLb_PopDraw(); /* (part Lobby) its window */
        OmFr_PopDraw();  /* (part friends) "Remove friend?" */
        OmPf_PopDraw();  /* (part menus12) "Save the changes?" */
        OmFr_PickDraw(); /* (part friends) the lobby's "invite a friend" */
        if (!OmMm_Prompts()) { /* (part R4: the search's pages have their own) */
            Om_Prompts(sOmPage != OM_SOON && sOmPage != OM_RANKING && sOmPage != OM_RULES && sOmPage != OM_RAFFLE); /* (part menus12: nothing to enter there; part tv15: Cross watches) */
        }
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
    if (sOmTyping) {
        PortTbo_TextMode(0);
        sOmTyping = 0;
    }
    OmLb_Close(); /* (part Lobby) a lobby still open is left */
    if (sOmHubAsked) { /* (part R6) presence ends with the menu (the Hub keeps a group 20 s for a return) */
        Port_Hub_Disconnect();
        sOmHubAsked = 0;
        sOmHubGuest = 0;
    }
    if (sOmView) {
        Port_View4SelEnd(1);
        sOmView = 0;
    }
    PortShop_MenuClose(); /* (parts G1-G3) */
    OmFr_PortraitsFree(); /* (part friends) */
    sFrPick = sFrPop = 0;
    Port_Ranking_Forget(); /* (part menus12: asked again, at most, the next time the menu opens) */
    Om_Free();
    printf("bt3: online menu: closed%c", 10);
    return 0;
}

s32 PortOnlineMenu_Run(void) {
    return Om_Run();
}

/* (parts G1-G3) the drawing pieces of this menu, for its Shop, Inventory and Customize pages (src/menu/port_shop.c) */
void PortOm_Panel9(f32 x0, f32 y0, f32 x1, f32 y1, s32 a) {
    Om_Panel9(x0, y0, x1, y1, a);
}
void PortOm_Pill(f32 x0, f32 x1, f32 y, f32 half, s32 sel, s32 a) {
    Om_Pill(x0, x1, y, half, sel, a);
}
f32 PortOm_Row(f32 x, f32 mid, const char *s, f32 k, f32 width, s32 style) {
    return Om_Row(x, mid, s, k, width, style);
}
void PortOm_Bug(f32 x0, f32 y0, f32 x1, f32 y1) {
    Om_Bug(x0, y0, x1, y1);
}
void PortOm_FsLine(f32 x, f32 y, const char *s, f32 scale, s32 align, s32 dim) {
    Om_FsLine(x, y, s, scale, align, dim);
}
void PortOm_FsBox(const char *s, f32 x0, f32 y, f32 x1, f32 scale, f32 step, s32 dim) {
    char t[400];
    Ps_Copy(t, s, 400); /* (a whole line: translated as drawn) */
    Om_FsBox(t, x0, y, x1, scale, step, dim);
}
void PortOm_Num(char *out, s32 v, s32 digits, s32 dots) {
    Om_Num(out, v, digits, dots);
}
void PortOm_Zeni(f32 x0, f32 y0, f32 x1, f32 y1) {
    Om_TexA(sOmZeni, 2, Ps_X(x0), y0, Ps_X(x1), y1, 0, 0, 64, 64, 0x80);
}
void PortOm_FullPanel(f32 p) {
    Om_FullPanel(p);
}
#endif
