/*
 * The online fight HUD (part 238, ONLINE_HUD_RECON.md): the players' names and the series score ("FT"), drawn into the
 * fight's own HUD in the game's style -- the Battle font of F1 > UI (on "Original" the first Battle font of fonts.tsv,
 * Anton), filled and outlined in colours the HUD already shows -- in place of the old line of the overlay (gs/ui.cpp,
 * white letters with a black edge under the gauges of a 2-copy match), which the user found ugly.
 *
 *   - A name under each gauge panel's health bar, right of the ki gauge: the left panel's (this view's fighter, the
 *     player's own) and the right panel's (the fighter that view has TARGETED: the panel follows a target switch,
 *     Bt3TagTeam_GetOpponent, so the name does too). The panel's place, size and widescreen layout are the HUD's own
 *     (hud_layout 0 / 1 / 2, a single view, halves, quadrants): the name is put through the same transform as the
 *     panel (src/battle/hud_a.c gPortHudQuad*) and narrowed for a wide picture as the renderer narrows the panel's art
 *     (hud_screen_x, part espect12i: the renderer leaves these port pictures alone), and follows the panel when it
 *     slides in / out.
 *   - The partner mini HUD (part 126) shows its teammate's name too, small.
 *   - The series score under the timer: the left team's wins (the view's own team), "-", the other team's (part 242,
 *     the user: no "FT<n>" line under it; the "first to" number is kept in the interface but not drawn).
 *
 * Where names come from (one fighter = one slot of a session: 0 / 1 the leaders, 2 / 3 their partners):
 *   1. Bt3HudInfo_SetName (the lobby / account layer, later: the BTLeague nickname, 3..16 of [A-Za-z0-9_-], or
 *      "guest-<number>"), 2. BT3_TEST_NAMES=a,b,c,d[,e,f] (testing: any fight, offline too), 3. a 2-copy online match:
 *      gs/net.c Port_NetName(0 / 1) (the lobby window's "Player name"). Nothing known: nothing drawn.
 * The score: Bt3HudInfo_SetSeries (the series / rematch counter of the online end-of-fight menu, part 237), or
 * BT3_TEST_FT=<wins A>,<wins B>[,<first to>] (testing; team A = fighters 0 / 2). Nothing known: nothing drawn.
 *
 * Offline, without the test variables, nothing of this runs (Bt3HudInfo_Wanted is 0 and the HUD's hooks return at
 * once): a fight looks exactly as before.
 *
 * Draw only. Every variable here is the port's (pc_bt3_hudinfo is not in make_state.py's PORT_STATE; PORT_HOST besides):
 * not saved by a rollback, not in the state's checksum. The names and the score are fixed during a fight (set before it),
 * so a blank run again by a rollback / the sync test draws exactly what its first run drew. Nothing the game reads is
 * written: the only writes are the frame's display list (the port's region, not in the checksum) and its cursor, as any
 * other HUD piece; no random number, no VU0 register, no game variable. The pieces are queued while the HUD draws and sent
 * after it (Bt3HudInfo_Flush, the end of Hud_Draw), so the HUD's own GS settings are never changed under its pieces.
 * Names are never translated (gs/tbo_text.c kind 8 skips the language catalog).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port_host.h"

extern int PortTbo_TextId(const char *text, int kind); /* gs/tbo_text.c */
extern int PortTbo_TextInfo(int id, int what);
extern void Ps_SpriteScreen(int id, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, unsigned tint,
                            int alpha);              /* src/menu/port_screen.c */
extern void Port_GsMarker(int effect);               /* gs_marker.c */
extern int Port_NetActive(void);                     /* gs/net.c */
extern int Port_NetMeshCopies(void);
extern const char *Port_NetName(int player);
extern int Bt3TagTeam_Enabled(void);                 /* bt3_tagteam.c */
extern int Bt3TagTeam_Team(int f);
extern int Port_IsWide(void);                        /* plat_stub.c */
extern int Port_AspectMilli(void);
extern int Port_HudLayout(void);                     /* gs/gs_draw.c: 2 = the HUD about the middle of the screen */
extern int gPortHudQuadPass;                         /* src/battle/hud_a.c: the HUD's transform while it draws a place */
extern float gPortHudQuadS, gPortHudQuadOx, gPortHudQuadOy;

#define HI_FIGHTERS 6
#define HI_NAME_CHARS 16 /* the online nickname's limit (ONLINE_DECISIONS.md 2026-11-25): more is cut */
#define HI_NAME_BYTES (HI_NAME_CHARS * 4 + 1)
#define HI_QUEUE 48
#define TBO_KIND_BATTLE 8

/* Colours (0..255 per channel), all taken from the HUD: the names are the timer's white with the dark navy edge of its
   box; the score is the gold of the blast stock's digit with its brown edge. */
#define RGB(r, g, b) ((unsigned)(r) | (unsigned)(g) << 8 | (unsigned)(b) << 16)
#define NAME_TOP RGB(0xFF, 0xFF, 0xFF)
#define NAME_BOTTOM RGB(0xC4, 0xD4, 0xEC)
#define NAME_EDGE RGB(0x0C, 0x12, 0x2C)
#define GOLD_TOP RGB(0xFF, 0xF4, 0x80)
#define GOLD_BOTTOM RGB(0xFF, 0x9C, 0x10)
#define GOLD_EDGE RGB(0x3A, 0x18, 0x00)

/* Measures in the HUD's own 512 x 448 frame (a panel at rest, measured on captures): the name's pen starts right of the
   ki gauge, under the health bar, and must end before the panel does. */
#define NAME_X (54.0f / 0.75f) /* (part espect12i: in the panel's own units; 54 was where it lies on a 16:9 picture) */       /* (part 238: right of the ki reserve box, under the stat icons -- buffs, 2 vs 1 -- that lie under the bar) */
#define NAME_X_TEAM (106.0f / 0.75f) /* (a fight that shows the team panel of the waiting members, under the gauges: clear of it, as the overlay had it) */
#define NAME_BASE 63.0f
#define NAME_CAP 9.0f
#define NAME_MINI_CAP 15.0f /* (in the mini panel's own units: 45 % of it on screen, ~6.8 frame units) */
#define NAME_MINI_DROP 8.0f /* (part espect12h, the owner: the partner's name sat on the mini panel's ki bars: this much lower, in its units) */
#define NAME_MAX_W 120.0f
#define SCORE_BASE 50.5f    /* under the timer's box (y 12..36) */
#define SCORE_CAP 10.0f
#define MIN_CAP 4.6f       /* (on screen, frame units: small places -- quadrants, the mini panel -- never smaller: readable) */

typedef struct {
    char text[HI_NAME_BYTES];
    float x, base, cap, maxw; /* screen (the frame's 512 x 448) */
    int align;                /* 0 the pen starts at x, 1 centred on it, 2 ends there */
    unsigned top, bottom, edge;
    int alpha;  /* 0..0x80 */
    int marker; /* the widescreen placement the HUD piece had */
    float narrow; /* (part espect12i) the letters across, as the HUD's art is narrowed (1 at 16:9) */
} HiItem;

PORT_HOST static int sInit;
PORT_HOST static char sTestName[HI_FIGHTERS][HI_NAME_BYTES];
PORT_HOST static char sSetName[HI_FIGHTERS][HI_NAME_BYTES];
PORT_HOST static int sTestFt = -1, sTestWins[2];
PORT_HOST static int sSetFt = -1, sSetWins[2];
PORT_HOST static int sMini;
PORT_HOST static HiItem sQueue[HI_QUEUE];
PORT_HOST static int sQueued;
PORT_HOST static int sTrace;
PORT_HOST static int sStreakSaid[HI_FIGHTERS]; /* (part rachajuego13, BT3_TRACE_HUDINFO) */
PORT_HOST static int sTraceKey[32], sTraceWho[32]; /* (BT3_TRACE_HUDINFO: each place seen, + 1, and the fighter it last showed) */

/* Copies a name, at most HI_NAME_CHARS characters (UTF-8 kept whole). */
static void name_copy(char *dst, const char *src) {
    int chars = 0, n = 0;
    const unsigned char *p = (const unsigned char *)(src != NULL ? src : "");
    while (*p != 0 && chars < HI_NAME_CHARS) {
        int len = *p < 0x80 ? 1 : (*p & 0xE0) == 0xC0 ? 2 : (*p & 0xF0) == 0xE0 ? 3 : (*p & 0xF8) == 0xF0 ? 4 : 1;
        int k;
        if (n + len >= HI_NAME_BYTES) {
            break;
        }
        for (k = 0; k < len && p[k] != 0; k++) {
            dst[n++] = (char)p[k];
        }
        p += k;
        chars++;
    }
    dst[n] = '\0';
}

static void hi_init(void) {
    const char *e;
    if (sInit) {
        return;
    }
    sInit = 1;
    sTrace = getenv("BT3_TRACE_HUDINFO") != NULL;
    e = getenv("BT3_TEST_NAMES"); /* "a,b,c,d": fighters 0..3 (slots), comma separated, an empty field = no name */
    if (e != NULL) {
        int f = 0;
        while (f < HI_FIGHTERS) {
            char one[HI_NAME_BYTES * 2];
            const char *c = strchr(e, ',');
            size_t n = c != NULL ? (size_t)(c - e) : strlen(e);
            if (n >= sizeof(one)) {
                n = sizeof(one) - 1;
            }
            memcpy(one, e, n);
            one[n] = '\0';
            name_copy(sTestName[f++], one);
            if (c == NULL) {
                break;
            }
            e = c + 1;
        }
    }
    e = getenv("BT3_TEST_FT"); /* "<wins of team A>,<wins of team B>[,<first to>]" */
    if (e != NULL) {
        int a = 0, b = 0, ft = 2;
        if (sscanf(e, "%d,%d,%d", &a, &b, &ft) >= 2) {
            sTestWins[0] = a < 0 ? 0 : a > 99 ? 99 : a;
            sTestWins[1] = b < 0 ? 0 : b > 99 ? 99 : b;
            sTestFt = ft < 0 ? 0 : ft > 99 ? 99 : ft;
        }
    }
    if (sTrace) {
        printf("bt3: hud info: test names \"%s\" \"%s\" \"%s\" \"%s\"; test series %d - %d, first to %d\n", sTestName[0], sTestName[1],
               sTestName[2], sTestName[3], sTestWins[0], sTestWins[1], sTestFt);
    }
}

/* ---- the sources (host side; set before a fight, never during it) ---- */

/* A player's name for fighter / session slot f (NULL or "" forgets it). The lobby / account layer's. */
void Bt3HudInfo_SetName(int f, const char *name) {
    hi_init();
    if (f >= 0 && f < HI_FIGHTERS) {
        name_copy(sSetName[f], name);
    }
}

/* The series: wins of team A (fighters 0 / 2) and team B (1 / 3), first to `ft` (kept for part 237, not drawn: part 242); ft < 0 forgets it.
   The online end-of-fight menu's series / rematch counter (part 237) sets it before each fight of a series. */
void Bt3HudInfo_SetSeries(int winsA, int winsB, int ft) {
    hi_init();
    sSetFt = ft < 0 ? -1 : ft > 99 ? 99 : ft;
    sSetWins[0] = winsA < 0 ? 0 : winsA > 99 ? 99 : winsA;
    sSetWins[1] = winsB < 0 ? 0 : winsB > 99 ? 99 : winsB;
}

static const char *name_of(int f) {
    if (f < 0 || f >= HI_FIGHTERS) {
        return "";
    }
    if (sSetName[f][0] != '\0') {
        return sSetName[f];
    }
    if (sTestName[f][0] != '\0') {
        return sTestName[f];
    }
    if (f < 2 && Port_NetMeshCopies() == 0 && Port_NetActive()) { /* (a 2-copy match: the lobby window's names) */
        return Port_NetName(f);
    }
    return "";
}

static int series(int *wins) {
    if (sSetFt >= 0) {
        wins[0] = sSetWins[0];
        wins[1] = sSetWins[1];
        return sSetFt;
    }
    if (sTestFt >= 0) {
        wins[0] = sTestWins[0];
        wins[1] = sTestWins[1];
        return sTestFt;
    }
    return -1;
}

/* 1 when there is anything to draw this fight (names or a score): the HUD's hooks do nothing otherwise. */
int Bt3HudInfo_Wanted(void) {
    int f, w[2];
    hi_init();
    if (series(w) >= 0) {
        return 1;
    }
    for (f = 0; f < HI_FIGHTERS; f++) {
        if (name_of(f)[0] != '\0') {
            return 1;
        }
    }
    return 0;
}

/* ---- the HUD's hooks (src/battle/hud_a.c) ---- */

/* The partner mini HUD's panel is being drawn (1) / not any more (0). */
void Bt3HudInfo_SetMini(int on) {
    sMini = on;
}

/* The widescreen placement of a piece anchored at frame x `at` (0 left, 256 middle, 512 right): what hud_a.c
   Hud_PortMarker2D sends for the HUD's own pieces (without its memory of the last placement: nothing of the game's). */
static int place_marker(float at) {
    if (gPortHudQuadPass) {
        int x16 = (int)((gPortHudQuadOx + gPortHudQuadS * at) * 16.0f);
        return (int)(0x51000000u | (unsigned)((x16 + 0x10000) & 0x1FFFF));
    }
    return at < 128.0f ? 0x10 : at > 384.0f ? 0x11 : 0x12;
}

/* The HUD's transform for the place being drawn: x' = ox + s * x (the identity outside a quadrant / mini pass). */
static void hud_xf(float *s, float *ox, float *oy) {
    if (gPortHudQuadPass) {
        *s = gPortHudQuadS;
        *ox = gPortHudQuadOx;
        *oy = gPortHudQuadOy;
    } else {
        *s = 1.0f;
        *ox = 0.0f;
        *oy = 0.0f;
    }
}

/* (part espect12i, the owner: with HUD Style "In the middle, as in 4:3" the names stayed where the panels are with the
   other styles, apart from their panels) The lines are pictures of the port's (gs/tbo_text.c), which the renderer never
   narrows for a wide picture: the placement markers do nothing to them. So the HUD's narrowing is done here: frame x `x` of a
   piece anchored at `at` (0 left, 256 middle, 512 right) lands where gs/gs_draw.c puts the HUD's art -- narrowed to
   1333 / aspect about the anchor, the anchor being the middle of the screen in HUD style 2 (a whole-screen pass), or the
   anchor through the place's transform (a quadrant, the partner mini HUD: their own edges, whatever the style). */
static float hi_narrow(void) {
    return Port_IsWide() ? 1333.333f / (float)Port_AspectMilli() : 1.0f;
}
static float hud_screen_x(float x, float at, float s, float ox, float oy) {
    int whole = !gPortHudQuadPass || (s == 1.0f && ox == 0.0f && oy == 0.0f);
    float pivot = whole && Port_HudLayout() == 2 ? 256.0f : ox + s * at;
    return pivot + (x - pivot) * hi_narrow();
}

static void queue(const char *text, float x, float base, float cap, float maxw, int align, unsigned top, unsigned bottom, unsigned edge,
                  int alpha, int marker) {
    HiItem *q;
    if (text[0] == '\0' || alpha <= 0 || sQueued >= HI_QUEUE) {
        return;
    }
    q = &sQueue[sQueued++];
    snprintf(q->text, sizeof(q->text), "%s", text);
    q->x = x;
    q->base = base;
    q->cap = cap < MIN_CAP ? MIN_CAP : cap;
    q->maxw = maxw;
    q->align = align;
    q->top = top;
    q->bottom = bottom;
    q->edge = edge;
    q->alpha = alpha > 0x80 ? 0x80 : alpha;
    q->marker = marker;
    q->narrow = hi_narrow() / 0.75f;
}

/* The gauge part just drew one panel: `place` 0 left / 1 right (the side's place on this screen), of fighter `f`,
   slid `away` (0 on screen .. 1 gone). Its name goes under its health bar, through the panel's own transform. */
void Bt3HudInfo_Gauge(int place, int f, float away) {
    const char *name = name_of(f);
    float s, ox, oy, hx, cap, base;
    int alpha;
    if (name[0] == '\0' || away >= 1.0f) {
        return;
    }
    hud_xf(&s, &ox, &oy);
    alpha = (int)(128.0f * (1.0f - (away < 0.0f ? 0.0f : away)));
    cap = sMini ? NAME_MINI_CAP : NAME_CAP;
    base = sMini ? NAME_BASE + NAME_MINI_DROP : NAME_BASE;
    /* the panel slides up / out by (-256, -224) x away in its own units (hud_b.c HudGauge_UpdateRoot / UpdatePanel);
       the right panel is the left one mirrored about the frame's middle (x' = 511 - x) */
    hx = (Bt3TagTeam_Enabled() ? NAME_X : NAME_X_TEAM) - 256.0f * away; /* (without Tag Team the team panel may be under the gauges) */
    if (place == 0) {
        queue(name, hud_screen_x(ox + s * hx, 0.0f, s, ox, oy), oy + s * (base - 224.0f * away), s * cap, s * NAME_MAX_W * hi_narrow() / 0.75f, 0, NAME_TOP, NAME_BOTTOM, NAME_EDGE, alpha,
              place_marker(0.0f));
    } else {
        queue(name, hud_screen_x(ox + s * (511.0f - hx), 512.0f, s, ox, oy), oy + s * (base - 224.0f * away), s * cap, s * NAME_MAX_W * hi_narrow() / 0.75f, 2, NAME_TOP, NAME_BOTTOM, NAME_EDGE,
              alpha, place_marker(512.0f));
    }
    if (sTrace) { /* what each place shows, on each change (the target's name follows a target switch) */
        int key = (sMini ? 1 << 24 : 0) | (place & 1) << 23 | ((int)ox & 0x7FF) << 11 | ((int)oy & 0x7FF), k;
        for (k = 0; k < 32 && sTraceKey[k] != 0 && sTraceKey[k] != key + 1; k++) {
        }
        if (k < 32 && (sTraceKey[k] == 0 || sTraceWho[k] != f)) {
            extern int BtlChar_GetFrame(void);
            sTraceKey[k] = key + 1;
            sTraceWho[k] = f;
            printf("bt3: hud info: %s%s panel of fighter %d: \"%s\" (transform %.2f at %.0f %.0f), fight frame %d\n", sMini ? "mini " : "",
                   place == 0 ? "left" : "right", f, name, s, ox, oy, BtlChar_GetFrame());
        }
    }
}

/* The timer part was just drawn; `left` = the fighter of the left panel of this place (its team's wins on the left). */
void Bt3HudInfo_Timer(int left) {
    int w[2], teamL;
    float s, ox, oy;
    char line[32];
    if (series(w) < 0) { /* (part 242, the user: only the score; the "first to" number is not drawn) */
        return;
    }
    hud_xf(&s, &ox, &oy);
    teamL = (Bt3TagTeam_Enabled() ? Bt3TagTeam_Team(left) : left) & 1;
    snprintf(line, sizeof(line), "%d - %d", w[teamL], w[teamL ^ 1]);
    queue(line, ox + s * 256.0f, oy + s * SCORE_BASE, s * SCORE_CAP, s * 60.0f, 1, GOLD_TOP, GOLD_BOTTOM, GOLD_EDGE, 0x80, place_marker(256.0f));
}

static unsigned tint(unsigned c) { /* 0..255 per channel to the GS's tint of the white letters (0x80 = as they are) */
    return ((c & 0xFF) >> 1) | ((((c >> 8) & 0xFF) >> 1) << 8) | ((((c >> 16) & 0xFF) >> 1) << 16);
}

static unsigned mix(unsigned a, unsigned b, float t) {
    unsigned out = 0;
    int k;
    for (k = 0; k < 24; k += 8) {
        float ca = (float)((a >> k) & 0xFF), cb = (float)((b >> k) & 0xFF);
        out |= (unsigned)(ca + (cb - ca) * t) << k;
    }
    return out;
}

/* The end of the HUD's drawing (Hud_Draw): every queued line, each after its placement marker. A line's picture is
   gs/tbo_text.c's: the filled letters in its upper half, the outline in its lower; the fill in 3 bands top to bottom. */
/* One line, `narrow` times as wide (1 in a fight; the menus' Port_MenuTextNarrow). 0 when it cannot be drawn. */
static int draw_item(const HiItem *q, float narrow) {
    int id = PortTbo_TextId(q->text, TBO_KIND_BATTLE), band;
    float ky, kx, w, x, x0, x1, y0, h;
    if (id < 0) {
        return 0;
    }
    ky = q->cap / 1000.0f;
    kx = ky * 0.857f * narrow; /* (a unit across is 7:6 of a unit down: the letters keep their shape, as the HUD's art) */
    w = (float)PortTbo_TextInfo(id, 0) * kx;
    if (q->maxw > 0.0f && w > q->maxw) { /* too long: narrowed to fit (at most to 60 %), as the game's menus do */
        float fit = q->maxw / w;
        fit = fit < 0.6f ? 0.6f : fit;
        kx *= fit;
        w *= fit;
    }
    x = q->align == 1 ? q->x - w * 0.5f : q->align == 2 ? q->x - w : q->x;
    x0 = x - (float)PortTbo_TextInfo(id, 4) * kx;
    x1 = x0 + (float)PortTbo_TextInfo(id, 1) * kx;
    y0 = q->base - (float)PortTbo_TextInfo(id, 3) * ky;
    h = (float)PortTbo_TextInfo(id, 2) * ky;
    Ps_SpriteScreen(id, x0, y0, x1, y0 + h, 0.0f, 0.5f, 1.0f, 1.0f, tint(q->edge), q->alpha);
    for (band = 0; band < 3; band++) {
        float t0 = (float)band / 3.0f, t1 = (float)(band + 1) / 3.0f;
        Ps_SpriteScreen(id, x0, y0 + h * t0, x1, y0 + h * t1, 0.0f, t0 * 0.5f, 1.0f, t1 * 0.5f,
                        tint(mix(q->top, q->bottom, ((float)band + 0.5f) / 3.0f)), q->alpha);
    }
    return 1;
}

/* (part 244) A player's name for slot f, as the fight's HUD has it ("" when none is known). */
const char *Bt3HudInfo_Name(int f) {
    hi_init();
    return name_of(f);
}

/* (part 244) The name of slot f drawn at once, in the HUD's letters and colours (the character select's quadrants and
   View 2): the frame's coordinates (512 x 448, as the caller's page part places them), its baseline at `base`, capitals
   `cap` high, at most `maxw` wide, `align` 0 from x / 1 centred / 2 ending there, `narrow` the menus' letters across.
   1 when drawn. Draw only, as the HUD's. */
/* (part rachajuego13) the width a line would take drawn as draw_item draws it (squeezed to maxw, at most to 60 %) */
static float item_width(const HiItem *q, float narrow) {
    int id = PortTbo_TextId(q->text, TBO_KIND_BATTLE);
    float w;
    if (id < 0) {
        return 0.0f;
    }
    w = (float)PortTbo_TextInfo(id, 0) * q->cap / 1000.0f * 0.857f * narrow;
    if (q->maxw > 0.0f && w > q->maxw) {
        w = w * (q->maxw / w < 0.6f ? 0.6f : q->maxw / w);
    }
    return w;
}

int Bt3HudInfo_DrawName(int f, float x, float base, float cap, float maxw, int align, int alpha, float narrow) {
    extern int Relay4_StreakOfFighter(int f, int *n); /* gs/net_relay4.c (part rachajuego13) */
    HiItem it, fire;
    const char *name = Bt3HudInfo_Name(f);
    int streak = 0, mult;
    if (name[0] == '\0' || alpha <= 0) {
        return 0;
    }
    memset(&it, 0, sizeof(it));
    snprintf(it.text, sizeof(it.text), "%s", name);
    it.x = x;
    it.base = base;
    it.cap = cap < MIN_CAP ? MIN_CAP : cap;
    it.maxw = maxw;
    it.align = align;
    it.top = NAME_TOP;
    it.bottom = NAME_BOTTOM;
    it.edge = NAME_EDGE;
    it.alpha = alpha > 0x80 ? 0x80 : alpha;
    /* (part rachajuego13; the owner: the win streaks of the 4 beside their names in the select, from x1.05 on) the
       multiplier in the colours of fire (yellow to red, a dark red edge: the HUD's gold pushed to red), right after the
       name, the pair placed as the name alone was (from x / centred / ending at x). Only drawn; host memory. */
    mult = Relay4_StreakOfFighter(f, &streak);
    if (mult > 100 && strcmp(name, "CPU") != 0) {
        float wn, wf, gap = it.cap * 0.45f, left;
        fire = it;
        snprintf(fire.text, sizeof(fire.text), "x%d.%02d", mult / 100, mult % 100);
        fire.maxw = 0.0f;
        fire.top = RGB(0xFF, 0xF0, 0x60);
        fire.bottom = RGB(0xFF, 0x38, 0x08);
        fire.edge = RGB(0x48, 0x06, 0x00);
        wf = item_width(&fire, narrow);
        it.maxw = maxw > wf + gap ? maxw - wf - gap : maxw;
        wn = item_width(&it, narrow);
        left = align == 1 ? x - (wn + gap + wf) * 0.5f : align == 2 ? x - (wn + gap + wf) : x;
        it.x = left;
        it.align = 0;
        fire.x = left + wn + gap;
        fire.align = 0;
        draw_item(&it, narrow);
        draw_item(&fire, narrow);
        if (sTrace) {
            if (sStreakSaid[f < 0 || f >= HI_FIGHTERS ? 0 : f] != mult * 1000 + streak) {
                sStreakSaid[f < 0 || f >= HI_FIGHTERS ? 0 : f] = mult * 1000 + streak;
                printf("bt3: hud info: select name of slot %d: \"%s\" with its win streak %d (%s)\n", f, name, streak, fire.text);
            }
        }
        return 1;
    }
    return draw_item(&it, narrow);
}

void Bt3HudInfo_Flush(void) {
    int i, last = -1;
    for (i = 0; i < sQueued; i++) {
        const HiItem *q = &sQueue[i];
        if (PortTbo_TextId(q->text, TBO_KIND_BATTLE) < 0) {
            continue;
        }
        if (q->marker != last) {
            Port_GsMarker(q->marker);
            last = q->marker;
        }
        draw_item(q, q->narrow);
    }
    if (last >= 0) {
        Port_GsMarker(0x12); /* (back to the HUD's middle placement, as Hud_Draw leaves it) */
    }
    sQueued = 0;
}

/* The start of the HUD's drawing: nothing left over from a frame that did not reach its end. */
void Bt3HudInfo_Begin(void) {
    sQueued = 0;
    sMini = 0;
}
