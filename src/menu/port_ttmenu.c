#include "common.h"
#include "menu/menu_g.h"
#include "sys/pad.h"
#include "menu/port_screen.h"
#include "menu/tbo_art.h"
#include "sys/save.h"
extern int Bt3TagTeam_Side(int f), Bt3TagTeam_Member(int f), Bt3TagTeam_FighterAt(int t, int m); /* (part 160: bt3_tagteam.c, the team table) */

#ifdef PORT
#include "../../port/src/port_host.h"
/*
 * PC only, part 120: the game's Tag Team menu (TAG_TEAM_MENU_PROPOSAL.md, final version). The main menu's item
 * "Tag Team" (menu_a.c, right after Duel) opens the duel menu (mode 38, menu_g_c.c) with gPortTtMenu set; this file
 * makes it the Tag Team menu:
 *   - the title: the icon window's words ("Versus Menu") hidden, its emblem kept, "Tag Team" written in their place
 *     with the Menu font in the main menu's heading style (Ps_Heading: the renderer's own way of drawing the main
 *     menu's replaced heading; the disc's orange titles lack the T, g and m to compose it);
 *   - the three branches are the duel menu's own plates (1P VS COM, 1P VS 2P, COM VS COM); their battle-type window
 *     (three rows) lists the branch's Tag Team modes instead, in the Menu font (F1 > UI), the ones not available yet grey
 *     with "Coming later." in the message window;
 *   - Battle Settings is the game's own (one COM level for every CPU); Square there opens TAG TEAM OPTIONS (the mod's
 *     rules, the same settings keys and defaults as before: bt3_settings.txt), Triangle comes back;
 *   - the branch and mode chosen are remembered (tt_branch, tt_mode0..2). Setting the fight up from here and the
 *     character select are part 121: a mode chosen now is saved and the menu says so.
 * Nothing here is game state (a menu, before any fight); with gPortTtMenu clear the duel menu is the game's.
 */

s32 gPortTtMenu; /* set by the main menu's item, cleared when the main menu is set up again */
s32 gPortTtFight = -1; /* (part 121) the mode chosen (branch * 3 + row) for the team select and the fight, -1 none */
void PortTt_KeepDuelProg(void);
#define TT_SLOTS 6 /* (part 139) the match setup's slots: fighters 0..5 (a 3 vs 3: members 2 = fighters 4 / 5) */
static s32 sTtJoin[TT_SLOTS] = {-1, -1, -1, -1, -1, -1}; /* (part 122) the pad that joined into slot f, -1 none (until another mode is chosen) */
static void PortTt_JoinClear(void) {
    s32 f;
    for (f = 0; f < TT_SLOTS; f++) {
        sTtJoin[f] = -1;
    }
}

extern int Port_Setting(const char *name, int def);
extern void Port_SettingSave(const char *name, int value);
extern void Port_SettingsWrite(void);
extern char *getenv(const char *);
extern int atoi(const char *);
extern int printf(const char *, ...);
extern void Flash_ClipSetCallbackC(MFlash *flash, MFlashRef *ref, void *fn, void *arg);
extern void Port_FlashDumpClips(void *flash, s32 what);
extern void IconWin_PortHideTitle(void);
extern MFlash *IconWin_PortFlash(void);
extern void MsgWin_PortDrawString(u16 *str);
extern void MsgWin_SetText(void *text);
extern void Voice_StopWithLip(void);

#define DM gDuelMenu
#define TT_BRANCHES 3
#define TT_ROWS 3
/* (part 125) the rows each window really has: 1P VS COM none (its plate starts the fight), 1P VS 2P two (the third plate
   is hidden), COM VS COM three */
static const s32 kTtRowCount[TT_BRANCHES] = {1, 2, 3};

/* ---------------------------------------------------------------------------------------------- the modes */
typedef struct TtMode {
    const char *label; /* the row */
    const char *say;   /* the message window's line ('|' a new line) */
    s32 on;            /* can be chosen in this version */
} TtMode;

/* (part 124, the user's decision: fixed leaders + START to join) 1P VS COM has no window (its plate goes straight to
   the character select); 1P VS 2P is Players vs Players; the free-for-all (part 125); COM VS COM 3 vs 3 (part 139). */
static const TtMode kTtModes[TT_BRANCHES][TT_ROWS] = {
    { /* 1P VS COM: no window (one mode: players against the COM) */
        {"Players vs COM", "You lead your team against the COM.|Friends join your team: START.", 1},
        {"", "", 0},
        {"", "", 0},
    },
    { /* 1P VS 2P: players against players */
        {"Players vs Players", "Players 1 and 2 lead a team each.|Players 3 and 4 join: START.", 1},
        {"Free-for-all", "Every player on their own: 2 to 4,|controllers 1 to 4. Last one standing!", 1},
        {"", "", 0},
    },
    { /* COM VS COM */
        {"Team", "Two COM teams, up to two fighters a side.", 1},
        {"Free-for-all", "Two to four COM, each on its own.|Last one standing!", 1},
        {"3 vs 3", "Two COM teams of three fighters.|Controller 1 picks all six.", 1}, /* (part 139) */
    },
};
/* The plates' lines in the message window (the guides' voiced lines are the duel's: not said here). */
static const char *const kTtPlateSay[TT_BRANCHES] = {
    "You lead your team against the COM.|Friends join your team: START.",
    "Teams of players, or a free-for-all|of up to four players.",
    "Watch the COM fight: in two teams,|or each on its own.",
};


static s32 sTtPortLine;  /* the message window shows a line of ours (the game's text is given back after) */
static s32 sTtTitleHooked; /* the title's callback is on the icon window's clip */
static s32 sTtFrames;
static s32 sTtTrace = -1;
static f32 sTtTitleDx = 18.0f, sTtTitleDy = 15.0f; /* the title from the words' clip origin (BT3_TT_TITLE_DX / _DY) */

static s32 PortTt_Trace(void) {
    if (sTtTrace < 0) {
        sTtTrace = getenv("BT3_TRACE_TTMENU") != NULL;
    }
    return sTtTrace;
}

static s32 PortTt_Branch(void) {
    s32 b = DM->sel[DUEL_LEVEL_TOP];

    return b >= 0 && b < TT_BRANCHES ? b : 0;
}

/* ---------------------------------------------------------------------------------------------- the options */
enum { TT_OPT_NEWMECH, TT_OPT_REVIVE, TT_OPT_FUSION, TT_OPT_FTIME, TT_OPT_FBUFFS, TT_OPT_ASSIST, TT_OPT_LONE, TT_OPT_PHUD,
       TT_OPT_RESET, TT_OPT_COUNT };

static const char *const kTtOptKey[TT_OPT_RESET] = {"new_mechanics", "revive", "fusion", "fusion_time", "fusion_buffs", "assist_cpu",
                                                    "lone_buffs", "partner_hud"};
static const s32 kTtOptDefault[TT_OPT_RESET] = {1, 1, 1, 30, 1, 1, 1, 1};
static const char *const kTtOptLabel[TT_OPT_COUNT] = {"New mechanics", "Revive", "Fusion", "Fusion time", "Fusion buffs",
                                                      "CPU assists clashes", "1 vs 2 buffs", "Partner mini HUD",
                                                      "Restore defaults"};
static const char *const kTtOptSay[TT_OPT_COUNT] = {
    "Dodge timing and the other new mechanics|of the Tag Team mod.",
    "Revive a knocked-out teammate|(L2 + Down + Circle).",
    "Two teammates can fuse into one fighter.",
    "How long a fusion lasts (also the next|fusion of a fight already going).",
    "The fused fighter's stat buffs (also the|next fusion of a fight already going).",
    "A CPU teammate joins your beam struggles.",
    "The lone fighter of a 1 vs 2 gets armour|and stat buffs.",
    "Your teammate's small panel when your|view fills the screen (L1 + Up: hide / show).",
    "Every option back to its first value.",
};

static s32 sTtOpt;           /* the options screen is up */
static s32 sTtOptCur;
static s32 sTtOptVal[TT_OPT_RESET];
static s32 sTtOptSaid;       /* frames the "restored" line is shown */

static void PortTt_OptLoad(void) {
    s32 i;

    for (i = 0; i < TT_OPT_RESET; i++) {
        sTtOptVal[i] = Port_Setting(kTtOptKey[i], kTtOptDefault[i]);
    }
    if (sTtOptVal[TT_OPT_FTIME] != 30 && sTtOptVal[TT_OPT_FTIME] != 60 && sTtOptVal[TT_OPT_FTIME] != 0) {
        sTtOptVal[TT_OPT_FTIME] = 30;
    }
}

static const char *PortTt_OptValue(s32 i) {
    if (i == TT_OPT_FTIME) {
        return sTtOptVal[i] == 60 ? "60 s" : sTtOptVal[i] == 0 ? "No limit" : "30 s";
    }
    return sTtOptVal[i] ? "On" : "Off";
}

/* ---------------------------------------------------------------------------------------------- drawing */
/* A line in the Menu font (F1 > UI; part 120b, the Battle font before) over the duel menu: gold under the cursor, cyan a value, grey not available yet, else
   the menu's white; `alpha` 0..1 (a window's own fade). */
static void PortTt_Line(f32 x, f32 y, const char *s, f32 scale, f32 width, s32 style, f32 alpha) {
    s32 a = (s32)(alpha * 128.0f);
    u32 top;
    u32 bottom;
    u32 line;

    if (a <= 0) {
        return;
    }
    if (a > 0x80) {
        a = 0x80;
    }
    switch (style) {
    case 1:
        top = Ps_Rgba(0xFF, 0xEC, 0xB8, a);
        bottom = Ps_Rgba(0xFF, 0x94, 0x30, a);
        line = Ps_Rgba(0x5C, 0x24, 0x08, a);
        break;
    case 3:
        top = Ps_Rgba(0xD0, 0xFC, 0xFF, a);
        bottom = Ps_Rgba(0x70, 0xE0, 0xFF, a);
        line = Ps_Rgba(0x08, 0x28, 0x50, a);
        break;
    case 5: /* the message window's white, a dark edge */
        top = Ps_Rgba(0xFF, 0xFF, 0xFF, a);
        bottom = Ps_Rgba(0xF0, 0xF0, 0xF8, a);
        line = Ps_Rgba(0x10, 0x14, 0x28, a);
        break;
    case 4:
        top = Ps_Rgba(0xB0, 0xB0, 0xBC, a);
        bottom = Ps_Rgba(0x84, 0x84, 0x96, a);
        line = Ps_Rgba(0x30, 0x30, 0x44, a);
        break;
    default:
        top = Ps_Rgba(0xFF, 0xFF, 0xFF, a);
        bottom = Ps_Rgba(0xE4, 0xD8, 0xFF, a);
        line = Ps_Rgba(0x40, 0x14, 0x64, a);
        break;
    }
    Ps_TextEx(x, y, (char *)s, scale, width, top, bottom, line); /* (the Menu font, F1 > UI: part 120b) */
}

/* (part 120b) a line as the duel menu's own labels are drawn by the port: the Menu font (F1 > UI), their colours and
   place (Ps_Label: kind 3 as they are, 4 chosen; gs/menu_text.c), the capitals `k` times theirs, centred on `mid`;
   grey (style 4) the duel menu's own dimming of a plate that cannot be chosen (its colour times 0.4, as "1P VS 2P"
   without a second controller). Without the list of labels (no disc catalogue): PortTt_Line. */
static void PortTt_TextXY(f32 x, f32 mid, const char *s, f32 kx, f32 k, f32 width, s32 style, f32 alpha) {
    s32 a = (s32)(alpha * 128.0f);
    s32 kind = style == 1 ? 4 : 3;
    u32 tint = style == 4 ? 0x333333 : PS_PLAIN;

    if (a <= 0) {
        return;
    }
    if (Ps_LabelXY(x, mid, (char *)s, kx, k, width, kind, tint, a > 0x80 ? 0x80 : a) < 0.0f) {
        PortTt_Line(x, Ps_TextTop(mid, 0.9f * k), s, 0.9f * k, width, style == 4 ? 4 : style == 1 ? 1 : style == 3 ? 3 : 0, alpha);
    }
}

static void PortTt_Text(f32 x, f32 mid, const char *s, f32 k, f32 width, s32 style, f32 alpha) {
    PortTt_TextXY(x, mid, s, k, k, width, style, alpha);
}

/* (part 120b) the chosen Battle Settings row's own animation (its lettering's clip matrix: across, down), followed by
   the chosen row of TAG TEAM OPTIONS over it; 1, 1 at rest */
static f32 sTtSetScale[2] = {1.0f, 1.0f};

static void PortTt_SetRowOver(void *arg, f32 *prop) {
    (void)arg;
    sTtSetScale[0] = prop[12];
    sTtSetScale[1] = prop[16];
    if (getenv("BT3_TRACE_TTROWS") != NULL && sTtOpt) {
        static s32 n;
        if (n++ < 80) {
            printf("bt3: ttrows: settings row scale (%d, %d)%c", (int)(prop[12] * 1000.0f), (int)(prop[16] * 1000.0f), 10);
        }
    }
}

/* The rows of the battle-type window: the clip's own lettering is hidden (its texture rectangle one see-through
   texel) and our row is written where it was: the clip's origin is the top left of its 512 x 32 label row (measured:
   rows at y 159, 209, 259, x 44 once the window is in), its alpha the clip's (the row's white lettering fades out and
   its gold one, the other clip, in while it is chosen). */
#define TT_ROW_DX 12.0f   /* the lettering's start from the clip's origin */
#define TT_ROW_MID 16.0f  /* its middle, down from it */
#define TT_ROW_SCALE 1.0f /* capitals about 13.5 units */
#define TT_ROW_WIDTH 232.0f

static void PortTt_RowOver(void *arg, f32 *prop) {
    s32 row = (s32)(u32)arg & 0xF;
    s32 lit = ((s32)(u32)arg & 0x10) != 0; /* (the row's lettering while chosen: the clip that fades in over the other) */
    const TtMode *m;
    f32 alpha = prop[24]; /* (FlashProp.cx.mul[3]) */
    s32 style;

    if (getenv("BT3_TRACE_TTROWS") != NULL && DM != NULL && DM->level == DUEL_LEVEL_TYPE && lit) {
        static s32 n;
        if (n++ < 80) {
            printf("bt3: ttrows: row %d lit %d at (%d, %d) scale (%d, %d) alpha %d box (%d, %d)-(%d, %d)%c", (int)row, (int)lit, (int)prop[14],
                   (int)prop[17], (int)(prop[12] * 100.0f), (int)(prop[16] * 100.0f), (int)(alpha * 100.0f), 0, 0, 0, 0, 10);
        }
    }
    if (!gPortTtMenu || DM == NULL || row < 0 || row >= TT_ROWS) {
        return;
    }
    m = &kTtModes[PortTt_Branch()][row];
    style = !m->on ? 4 : lit ? 1 : 0;
    Ps_PageIdentity();
    Ps_Align(0);
    /* (part 120b, the user: the chosen row squashes down only, as the game animates its clip: across and down apart) */
    PortTt_TextXY(prop[14] + TT_ROW_DX * prop[12], prop[17] + TT_ROW_MID * prop[16], m->label, prop[12], prop[16], TT_ROW_WIDTH * prop[12],
                  style, alpha);
    if (PortTt_Trace() && DM->level == DUEL_LEVEL_TYPE && DM->sel[DUEL_LEVEL_TYPE] == row) {
        static s32 said[TT_ROWS];
        if (!said[row]) {
            said[row] = 1;
            printf("bt3: ttmenu: row %d at (%d, %d) alpha %d%c", (int)row, (int)prop[14], (int)prop[17], (int)(alpha * 100.0f), 10);
        }
    }
}

/* ---------------------------------------------------------------------------------------------- the battle time */
/* (part 148, the user) Battle Settings' Time row in the Tag Team menu: 180 / 240 / 360 / 480 / infinite instead of the
   duel's 60 / 90 / 180 / 240 / infinite. Its own setting tt_time (seconds, 0 = infinite) in bt3_settings.txt: the duel's
   time (the save's rule 0) is neither read nor written by it, except as the first value when tt_time is not saved yet
   (mapped to the nearest: 60 / 90 -> 180). Any saved value maps to the nearest of the list (60 / 90 -> 180). The fight's
   time setting (BattleSetup_SetRule): 3 / 4 = the disc's 180 / 240, 6 / 7 = 360 / 480 (battle_load.c
   Battle_GetTimeLimit), 0 none. The picker shows the disc's own lettering for 180 / 240 / infinite (its rows 2 / 3 / 4)
   and writes 360 / 480 in the same label style (gs/menu_text.c: the "180" row as the template). */
#define TT_TIMES 5
static const s32 kTtTimeSec[TT_TIMES] = {180, 240, 360, 480, 0};
static const s32 kTtTimeRule[TT_TIMES] = {3, 4, 6, 7, 0};
static const s32 kTtTimeDiscRow[TT_TIMES] = {2, 3, -1, -1, 4}; /* the disc's lettering row, -1 ours */
static const char *const kTtTimeText[TT_TIMES] = {"180", "240", "360", "480", ""};

static s32 PortTt_TimeIndex(void) {
    static const s32 kDuelSec[5] = {60, 90, 180, 240, 0};
    s32 s = Port_Setting("tt_time", -1);

    if (s < 0) { /* (not saved yet: the duel's time, mapped) */
        s32 r = gSaveData->rule[0];
        s = r >= 0 && r < 5 ? kDuelSec[r] : 240;
    }
    if (s == 0) {
        return 4;
    }
    return s <= 210 ? 0 : s <= 300 ? 1 : s <= 420 ? 2 : 3;
}

/* TeamSel_Run (menu_e_b.c), a Tag Team menu fight: the fight's time setting. */
s32 PortTt_TimeRule(void) {
    s32 i = PortTt_TimeIndex();
    if (PortTt_Trace()) {
        printf("bt3: ttmenu: battle time %d s (tt_time %d, rule %d)%c", (int)kTtTimeSec[i], (int)Port_Setting("tt_time", -1),
               (int)kTtTimeRule[i], 10);
    }
    return kTtTimeRule[i];
}

/* DuelMenu_SetupValue: the Time row's picker starts on the Tag Team value. */
void PortTt_SetupValue(void) {
    if (gPortTtMenu && DM != NULL && DM->sel[DUEL_LEVEL_SETTING] == 0) {
        DM->value[0] = PortTt_TimeIndex();
    }
}

/* DuelMenu_Input, a value confirmed: non-zero when it was the Tag Team time (kept in tt_time, not in the save). */
s32 PortTt_SaveValue(s32 rule, s32 value) {
    if (!gPortTtMenu || rule != 0 || value < 0 || value >= TT_TIMES) {
        return 0;
    }
    Port_SettingSave("tt_time", kTtTimeSec[value]);
    Port_SettingsWrite();
    if (PortTt_Trace()) {
        printf("bt3: ttmenu: time set to %d s (tt_time)%c", (int)kTtTimeSec[value], 10);
    }
    return 1;
}

/* A time value's clip whose lettering is ours (360 / 480): written centred on its 256-wide row, as the disc's (centre
   128, capitals' middle 15 down), its alpha and size the clip's. arg: list index | 0x10 the chosen (orange) clip. */
static void PortTt_TimeOver(void *arg, f32 *prop) {
    s32 i = (s32)(u32)arg & 0xF;
    s32 lit = ((s32)(u32)arg & 0x10) != 0;
    f32 alpha = prop[24];
    s32 a = (s32)(alpha * 128.0f);

    if (!gPortTtMenu || i < 0 || i >= TT_TIMES || kTtTimeText[i][0] == 0 || a <= 0) {
        return;
    }
    Ps_PageIdentity();
    Ps_Align(1);
    if (Ps_LabelXY(prop[14] + 128.0f * prop[12], prop[17] + 15.0f * prop[16], (char *)kTtTimeText[i], prop[12], prop[16], 0.0f,
                   lit ? 7 : 6, PS_PLAIN, a > 0x80 ? 0x80 : a) < 0.0f) {
        PortTt_Line(prop[14] + 128.0f * prop[12], Ps_TextTop(prop[17] + 15.0f * prop[16], 0.9f * prop[16]), kTtTimeText[i], 0.9f * prop[16],
                    0.0f, lit ? 1 : 0, alpha);
    }
    Ps_Align(0);
    if (getenv("BT3_TRACE_TTTIME") != NULL) {
        static s32 n;
        if (n++ < 40) {
            printf("bt3: tttime: value %d lit %d at (%d, %d) scale (%d, %d) alpha %d%c", (int)i, (int)lit, (int)prop[14], (int)prop[17],
                   (int)(prop[12] * 100.0f), (int)(prop[16] * 100.0f), (int)(alpha * 100.0f), 10);
        }
    }
}

/* One time value clip (its "off" and "on" letterings): the disc's row of value i, or hidden + ours. */
static void PortTt_TimeClip(MFlash *flash, const char *parent, const char *off, const char *on, s32 i) {
    MFlashRef ref;
    MFlashUv uv;
    s32 k;

    uv.unk10 = 0;
    uv.x0 = 0;
    if (kTtTimeDiscRow[i] >= 0) {
        uv.y0 = kTtTimeDiscRow[i] * 0x20;
        uv.y1 = uv.y0 + 0x20;
        uv.x1 = 0x100;
    } else {
        uv.y0 = 0;
        uv.y1 = 1;
        uv.x1 = 1;
    }
    for (k = 0; k < 2; k++) {
        Flash_FindLabel(flash, (char *)parent, (char *)(k ? on : off), &ref);
        Flash_ClipSetUv(flash, &ref, &uv);
        if (kTtTimeDiscRow[i] >= 0) {
            Flash_ClipSetCallbackC(flash, &ref, NULL, NULL);
        } else {
            Flash_ClipSetCallbackC(flash, &ref, PortTt_TimeOver, (void *)(u32)(i | (k ? 0x10 : 0)));
        }
    }
}

/* PortTt_DuelBeforeFlash: the Time row's shown value and its picker's five values, the Tag Team list. */
static void PortTt_TimeClips(MFlash *flash) {
    char name[32];
    s32 i;

    PortTt_TimeClip(flash, "mc_set_1", "mc_set_1_off", "mc_set_1_on", PortTt_TimeIndex()); /* (as the game: the saved value) */
    for (i = 0; i < TT_TIMES; i++) {
        Ps_CopyRaw(name, "mc_set_1_1", sizeof(name));
        name[9] = (char)('1' + i);
        PortTt_TimeClip(flash, name, "mc_set_1_off", "mc_set_1_on", i);
    }
}

/* The title, where the icon window's words were (its clip's origin; their texture is gone, the emblem stays). */
static void PortTt_TitleOver(void *arg, f32 *prop) {
    f32 alpha = prop[24];

    (void)arg;
    if (!gPortTtMenu || alpha <= 0.0f) {
        return;
    }
    Ps_PageIdentity();
    Ps_Align(0);
    Ps_HeadingKind(prop[14] + sTtTitleDx, Ps_TextTop(prop[17] + sTtTitleDy, 1.95f), "Tag Team", 1.95f, 380.0f, (s32)(alpha * 128.0f), 5);
    if (PortTt_Trace()) {
        static s32 said;
        if (!said) {
            said = 1;
            printf("bt3: ttmenu: title clip at (%d, %d)%c", (int)prop[14], (int)prop[17], 10);
        }
    }
}

/* A line of ours in the message window ('|' a new line), written by the game's text box as its own lines are (and
   by the port's text of the message window, as theirs: part 120b). */
extern int Port_TrLine(const char *original, char *out, int size); /* gs/menu_translation.c */

static void PortTt_Say(const char *s) {
    /* (part 230) the buffers hold the line as this PC shows it (its language, once the lines are translated): PORT_HOST,
       not the game's state, and written again every frame (a rollback puts `cur` back, not them). `cur` / `last` follow
       the English line only, so the game's state is the same in every language. */
    static u16 buf[2][160] PORT_HOST;
    static char shown[480] PORT_HOST;
    static s32 cur;
    static const char *last;
    const u8 *p;
    s32 n = 1;

    if (s != last) { /* (a changed line is another buffer: the screen reader tells lines apart by where they are) */
        cur = !cur;
        last = s;
    }
    /* (part idioma102) the line in the chosen language (the catalog's "tbo/" lines, looked up by the English: the
       message window's lines were "pending"), UTF-8 to the window's UTF-16; the English as it was otherwise */
    p = (const u8 *)(Port_TrLine(s, shown, (int)sizeof(shown)) ? shown : s);
    buf[cur][0] = 0xFEFF;
    while (*p != 0 && n < 158) {
        u32 c = *p++;
        if (c >= 0xC0 && c < 0xE0 && (*p & 0xC0) == 0x80) {
            c = ((c & 0x1F) << 6) | (*p++ & 0x3F);
        } else if (c >= 0xE0 && c < 0xF0 && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80) {
            c = ((c & 0x0F) << 12) | ((u32)(p[0] & 0x3F) << 6) | (p[1] & 0x3F);
            p += 2;
        }
        buf[cur][n++] = c == '|' ? (u16)10 : (u16)c;
    }
    buf[cur][n] = 0;
    MsgWin_PortDrawString(buf[cur]);
    sTtPortLine = 1;
}

/* ---------------------------------------------------------------------------------------------- the duel menu */
/* A mode chosen (branch b, row r): saved (tt_branch, tt_mode<b>), and on to the game's team select (mode 40), as a team
   battle of the duel: its "players" is the branch (0 pad against CPU, 1 pad against pad, 2 CPU against CPU); the duel's
   own remembered choice is given back when the main menu is set up again (PortTt_MainMenuInit). (part 121; part 124:
   from the top level too, 1P VS COM having no window) */
static void PortTt_StartFight(s32 b, s32 r) {
    char name[16];

    Port_SettingSave("tt_branch", b);
    Ps_CopyRaw(name, "tt_mode0", sizeof(name));
    name[7] = (char)('0' + b);
    Port_SettingSave(name, r);
    Port_SettingsWrite();
    PortTt_KeepDuelProg();
    if (gPortTtFight != b * TT_ROWS + r) { /* (part 122: a new mode: nobody has joined it) */
        PortTt_JoinClear();
    }
    gPortTtFight = b * TT_ROWS + r;
    DUEL_PROG->versus = b;
    DUEL_PROG->battleType = 1;
    DM->startState = 3; /* (DuelMenu_UpdateStart: leave now, no guide line) */
    Snd_PlaySe(1, 1);
    if (PortTt_Trace()) {
        printf("bt3: ttmenu: mode chosen: branch %d row %d: to the team select%c", (int)b, (int)r, 10);
    }
}
/* DuelMenu_Init: the title, the remembered branch and mode, the callbacks. */
void PortTt_DuelInit(void) {
    s32 b;
    char name[32];

    sTtOpt = 0;
    sTtOptSaid = 0;
    sTtPortLine = 0;
    if (getenv("BT3_TT_TITLE_DX") != NULL) {
        sTtTitleDx = (f32)atoi(getenv("BT3_TT_TITLE_DX"));
    }
    if (getenv("BT3_TT_TITLE_DY") != NULL) {
        sTtTitleDy = (f32)atoi(getenv("BT3_TT_TITLE_DY"));
    }
    sTtTitleHooked = 0;
    sTtFrames = 0;
    {
        extern void Bt3Match_ClearRuntime(void); /* (part 121: no Tag Team menu fight set up past this screen) */
        Bt3Match_ClearRuntime();
    }
    if (!gPortTtMenu) {
        return;
    }
    IconWin_PortHideTitle();
    b = Port_Setting("tt_branch", 0);
    DM->sel[DUEL_LEVEL_TOP] = b >= 0 && b < TT_BRANCHES ? b : 0;
    if (DM->sel[DUEL_LEVEL_TOP] == 1 && gPad[1].status == 0xFF) { /* (no second controller: the duel menu's own rule) */
        DM->sel[DUEL_LEVEL_TOP] = 0;
    }
    Ps_CopyRaw(name, "tt_mode0", sizeof(name));
    name[7] = (char)('0' + DM->sel[DUEL_LEVEL_TOP]);
    b = Port_Setting(name, 0); /* (rows taken away in part 124 come back as the first row) */
    DM->sel[DUEL_LEVEL_TYPE] = b >= 0 && b < TT_ROWS && kTtModes[DM->sel[DUEL_LEVEL_TOP]][b].on ? b : 0;
    DM->sel[DUEL_LEVEL_DP] = 0;
}

/* The icon window's clip of its words: its clips have their names once the movie has placed them (not at once). */
static void PortTt_TitleHook(void) {
    static const char *const kTitle[] = {"mc_title", "mc_menu_title", "mc_title_text", "mc_icon_title", "mc_title_plate"};
    MFlash *icon = IconWin_PortFlash();
    MFlashRef ref;
    s32 i;

    if (sTtTitleHooked || icon == NULL) {
        return;
    }
    for (i = 0; i < 5; i++) {
        Flash_FindLabel(icon, NULL, (char *)kTitle[i], &ref);
        if (ref.id >= 0) {
            Flash_ClipSetCallbackC(icon, &ref, PortTt_TitleOver, NULL);
            sTtTitleHooked = 1;
            if (PortTt_Trace()) {
                printf("bt3: ttmenu: title on clip %d (name %d of the list)%c", (int)ref.id, (int)i, 10);
            }
            return;
        }
    }
}

/* DuelMenu_Draw, before the movie is drawn: the battle-type rows' lettering hidden, the callbacks on (once). */
void PortTt_DuelBeforeFlash(void) {
    MFlash *flash = &DM->flash[0];
    MFlashRef ref;
    MFlashUv uv;
    char name[32];
    s32 i;

    if (++sTtFrames == 60 && getenv("BT3_TRACE_CLIPS") != NULL) { /* (testing: the clips' names, once they have them) */
        Port_FlashDumpClips(&DM->flash[0], 0);
        Port_FlashDumpClips(IconWin_PortFlash(), 1);
    }
    if (!gPortTtMenu) {
        return;
    }
    PortTt_TitleHook();
    PortTt_TimeClips(flash); /* (part 148) */
    uv.x0 = 0;
    uv.y0 = 0;
    uv.x1 = 1;
    uv.y1 = 1;
    uv.unk10 = 0;
    for (i = 0; i < TT_ROWS; i++) {
        Ps_CopyRaw(name, "mc_mode_1", sizeof(name));
        name[8] = (char)('1' + i);
        /* (every frame: a clip is only found once the movie has placed it) */
        Flash_FindLabel(flash, name, "mc_mode_text_off", &ref);
        Flash_ClipSetUv(flash, &ref, &uv);
        Flash_ClipSetCallbackC(flash, &ref, PortTt_RowOver, (void *)(u32)i);
        Flash_FindLabel(flash, name, "mc_mode_text_on", &ref);
        Flash_ClipSetUv(flash, &ref, &uv);
        Flash_ClipSetCallbackC(flash, &ref, PortTt_RowOver, (void *)(u32)(i | 0x10));
    }
    for (i = 0; i < TT_ROWS; i++) { /* (part 125) a window's rows past its own (1P VS 2P: the third) are not drawn */
        Ps_CopyRaw(name, "mc_mode_1", sizeof(name));
        name[8] = (char)('1' + i);
        Flash_FindLabel(flash, NULL, name, &ref);
        if (ref.id >= 0 && i >= kTtRowCount[PortTt_Branch()]) {
            Flash_ClipSetFlags(flash, &ref, 2, 0);
        }
    }
    for (i = 0; i < 6; i++) { /* (the chosen Battle Settings row's animation, for TAG TEAM OPTIONS' chosen row) */
        Ps_CopyRaw(name, "mc_battle_set_text_1", sizeof(name));
        name[19] = (char)('1' + i);
        Flash_FindLabel(flash, name, "mc_battle_set_text_on", &ref);
        Flash_ClipSetCallbackC(flash, &ref, i == DM->sel[DUEL_LEVEL_SETTING] ? (void *)PortTt_SetRowOver : NULL, NULL);
    }
}

/* DuelMenu_Draw, the message window: non-zero when ours was drawn (else the game's MsgWin_Draw runs). */
s32 PortTt_DuelMsg(void) {
    const char *say = NULL;

    if (!gPortTtMenu) {
        return 0;
    }
    if (sTtOpt) {
        say = sTtOptSaid > 0 ? "Restored." : kTtOptSay[sTtOptCur];
    } else if (DM->level == DUEL_LEVEL_TYPE) {
        say = kTtModes[PortTt_Branch()][DM->sel[DUEL_LEVEL_TYPE] % TT_ROWS].say;
    } else if (DM->level == DUEL_LEVEL_TOP && DM->sel[DUEL_LEVEL_TOP] < TT_BRANCHES) {
        static s32 last = -1;
        if (last != DM->sel[DUEL_LEVEL_TOP]) { /* (part 124: our line, not the guide's voiced one) */
            last = DM->sel[DUEL_LEVEL_TOP];
            Voice_StopWithLip();
            DM->voiceLine = -1;
        }
        say = kTtPlateSay[DM->sel[DUEL_LEVEL_TOP]];
    }
    if (sTtOptSaid > 0) {
        sTtOptSaid--;
    }
    if (say != NULL) {
        PortTt_Say(say);
        return 1;
    }
    if (sTtPortLine) { /* (the game's text again for its own lines) */
        sTtPortLine = 0;
        MsgWin_SetText(DM->level == DUEL_LEVEL_SETTING || DM->level == DUEL_LEVEL_VALUE ? DM->setText : DM->msgText);
    }
    return 0;
}

/* A button's picture and its word, from the left at x (the kit's pictures of the pad's buttons). */
static f32 PortTt_Prompt(f32 x, f32 y, s32 kind, const char *word, f32 alpha) {
    f32 size = 21.0f;
    f32 bw = Ps_ButtonW(kind, size);

    f32 w;

    Ps_Icon(Ps_ButtonPic(kind), x + bw * 0.5f, y, size, (s32)(alpha * 128.0f));
    w = Ps_Label(x + bw + 5.0f, y, (char *)word, 0.7f, 0.0f, 3, PS_PLAIN, (s32)(alpha * 128.0f));
    if (w < 0.0f) {
        PortTt_Line(x + bw + 5.0f, Ps_TextTop(y, 0.8f), word, 0.8f, 0.0f, 0, alpha);
        w = Ps_TextWidth((char *)word, 0.8f);
    }
    return x + bw + 5.0f + w + 16.0f;
}

static void PortTt_Options(void);

/* The renderer's frame counter (gs: gGsFrame), for the breathing of the join prompt (drawing only). */
static u32 gGsFramePort(void) {
    extern unsigned gGsFrame;
    return gGsFrame;
}

/* DuelMenu_Draw, at its end: the Square prompt of Battle Settings, the options screen. */
void PortTt_DuelOverlay(void) {
    if (!gPortTtMenu) {
        return;
    }
    Ps_PageIdentity();
    Ps_Align(0);
    PortTt_Options();
}

static void PortTt_Options(void) {
    s32 i;

    if (!sTtOpt) {
        if (DM->level == DUEL_LEVEL_SETTING && DM->reset.state == 0) {
            PortTt_Prompt(318.0f, 418.0f, 1, "Tag Team options", 1.0f); /* (the message window's lower right) */
        }
        return;
    }
    Ps_Rect(0.0f, 0.0f, 512.0f, 448.0f, Ps_Rgba(0, 0, 0, 0x50), Ps_Rgba(0, 0, 0, 0x50));
    Ps_Panel(TBO_KIT_WINDOW, 64.0f, 44.0f, 448.0f, 322.0f, 0x80);
    Ps_HeadingKind(84.0f, Ps_TextTop(68.0f, 1.2f), "Tag Team Options", 1.2f, 300.0f, 0x80, 5); /* (as the title) */
    for (i = 0; i < TT_OPT_COUNT; i++) {
        f32 y = 100.0f + (f32)i * 21.0f; /* (part 126: ten rows) */
        s32 dim = (i == TT_OPT_FTIME || i == TT_OPT_FBUFFS) && !sTtOptVal[TT_OPT_FUSION];
        s32 style = i == sTtOptCur ? 1 : dim ? 4 : 0;

        PortTt_TextXY(i == TT_OPT_FTIME || i == TT_OPT_FBUFFS ? 112.0f : 90.0f, y, kTtOptLabel[i],
                      0.66f * (i == sTtOptCur ? sTtSetScale[0] : 1.0f), 0.66f * (i == sTtOptCur ? sTtSetScale[1] : 1.0f), 200.0f, style, 1.0f);
        if (i < TT_OPT_RESET) {
            Ps_Align(1);
            PortTt_Text(372.0f, y, PortTt_OptValue(i), 0.66f, 84.0f, i == sTtOptCur ? 1 : dim ? 4 : 0, 1.0f);
            if (i == sTtOptCur) {
                PortTt_Text(318.0f, y, "<", 0.66f, 0.0f, 1, 1.0f);
                PortTt_Text(426.0f, y, ">", 0.66f, 0.0f, 1, 1.0f);
            }
            Ps_Align(0);
        }
    }
    {
        f32 x = 90.0f;
        if (sTtOptCur == TT_OPT_RESET) {
            x = PortTt_Prompt(x, 310.0f, 0, "Restore", 1.0f);
        } else {
            x = PortTt_Prompt(x, 310.0f, 3, "Change", 1.0f);
        }
        PortTt_Prompt(x, 310.0f, 2, "Back", 1.0f);
    }
}

/* ---------------------------------------------------------------------------------------------- input */
static void PortTt_OptInput(void) {
    Pad *pad = &gPad[0];
    s32 side;

    if (sTtOptSaid > 0 && sTtOptCur != TT_OPT_RESET) {
        sTtOptSaid = 0;
    }
    if (Ps_Move(&sTtOptCur, TT_OPT_COUNT)) {
        sTtOptSaid = 0;
        return;
    }
    if (pad->gamePressed & PADG_TRIANGLE) {
        sTtOpt = 0;
        Port_SettingsWrite();
        Snd_PlaySe(1, 2);
        return;
    }
    if (sTtOptCur == TT_OPT_RESET) {
        if (pad->gamePressed & PADG_CROSS) {
            s32 i;
            for (i = 0; i < TT_OPT_RESET; i++) {
                sTtOptVal[i] = kTtOptDefault[i];
                Port_SettingSave(kTtOptKey[i], sTtOptVal[i]);
            }
            Port_SettingsWrite();
            sTtOptSaid = 90;
            Snd_PlaySe(1, 1);
        }
        return;
    }
    side = Ps_Side();
    if (side == 0 && (pad->gamePressed & PADG_CROSS)) {
        side = 1;
    }
    if (side != 0) {
        if (sTtOptCur == TT_OPT_FTIME) { /* 30 s, 60 s, no limit */
            s32 order[3] = {30, 60, 0};
            s32 k;
            for (k = 0; k < 3 && order[k] != sTtOptVal[TT_OPT_FTIME]; k++) {
            }
            k = (k + (side > 0 ? 1 : 2)) % 3;
            sTtOptVal[TT_OPT_FTIME] = order[k];
        } else {
            sTtOptVal[sTtOptCur] = !sTtOptVal[sTtOptCur];
        }
        Port_SettingSave(kTtOptKey[sTtOptCur], sTtOptVal[sTtOptCur]);
        Snd_PlaySe(1, 0);
        if (PortTt_Trace()) {
            printf("bt3: ttmenu: option %d = %d%c", (int)sTtOptCur, (int)sTtOptVal[sTtOptCur], 10);
        }
    }
}

#define TT_GOTO(label) DuelMenu_ClipGoto(DM->level, label)
extern void DuelMenu_ClipGoto(s32 level, char *label);

/* DuelMenu_Input, first: non-zero when the Tag Team menu took the frame's input. */
s32 PortTt_DuelInput(void) {
    Pad *pad = &gPad[0];
    s32 b;
    s32 r;

    if (!gPortTtMenu) {
        return 0;
    }
    if (sTtOpt) {
        PortTt_OptInput();
        return 1;
    }
    switch (DM->level) {
    case DUEL_LEVEL_TOP:
        if ((pad->gamePressed & PADG_CROSS) && DM->sel[DUEL_LEVEL_TOP] < TT_BRANCHES) {
            char name[16];

            DM->idle = 0;
            if (DM->sel[DUEL_LEVEL_TOP] == 1 && (DM->flags & DUELMENU_NO_PAD2)) {
                Snd_PlaySe(1, 7);
                return 1;
            }
            if (DM->sel[DUEL_LEVEL_TOP] == 0) { /* (part 124) 1P VS COM: one mode, no window */
                PortTt_StartFight(0, 0);
                return 1;
            }
            TT_GOTO("fl_ok");
            Ps_CopyRaw(name, "fl_mode_1", sizeof(name));
            name[8] = (char)('1' + DM->sel[DUEL_LEVEL_TOP]);
            Flash_GotoLabel(&DM->flash[0], name, 1);
            DM->level = DUEL_LEVEL_TYPE;
            Ps_CopyRaw(name, "tt_mode0", sizeof(name));
            name[7] = (char)('0' + DM->sel[DUEL_LEVEL_TOP]);
            r = Port_Setting(name, 0);
            DM->sel[DUEL_LEVEL_TYPE] = r >= 0 && r < TT_ROWS && kTtModes[DM->sel[DUEL_LEVEL_TOP]][r].on ? r : 0;
            Voice_StopWithLip(); /* (the guides' lines of the battle types are the duel's: ours are in the window) */
            DM->voiceLine = -1;
            TT_GOTO("fl_on_start");
            Snd_PlaySe(1, 1);
            return 1;
        }
        return 0;
    case DUEL_LEVEL_TYPE:
        b = PortTt_Branch();
        if (pad->gameRepeat & (PADG_UP | PADG_DOWN)) {
            DM->idle = 0;
            TT_GOTO("fl_off_start");
            DM->sel[DUEL_LEVEL_TYPE] = (DM->sel[DUEL_LEVEL_TYPE] + ((pad->gameRepeat & PADG_UP) ? kTtRowCount[b] - 1 : 1)) %
                                       kTtRowCount[b]; /* (part 125: the window's own rows) */
            TT_GOTO("fl_on_start");
            Snd_PlaySe(1, 0);
        } else if (pad->gamePressed & PADG_CROSS) {
            char name[16];

            DM->idle = 0;
            r = DM->sel[DUEL_LEVEL_TYPE];
            if (!kTtModes[b][r].on) {
                Snd_PlaySe(1, 7);
                return 1;
            }
            (void)name;
            PortTt_StartFight(b, r);
        } else if (pad->gamePressed & PADG_TRIANGLE) {
            char name[24];

            DM->idle = 0;
            TT_GOTO("fl_off_start");
            DM->level = DUEL_LEVEL_TOP;
            TT_GOTO("fl_on_start");
            Ps_CopyRaw(name, "fl_mode_1_cansel", sizeof(name));
            name[8] = (char)('1' + DM->sel[DUEL_LEVEL_TOP]);
            Flash_GotoLabel(&DM->flash[0], name, 1);
            DM->talker = 0;
            DM->voiceLine = DM->sel[DUEL_LEVEL_TOP] + 1;
            Voice_PlayWithSubtitle(DM->subtitles, DUEL_VOICE_BASE, DM->voiceLine);
            Snd_PlaySe(1, 2);
        } else {
            DuelMenu_Idle();
        }
        return 1;
    case DUEL_LEVEL_SETTING:
        if ((pad->gamePressed & PADG_SQUARE) && DM->reset.state == 0) {
            DM->idle = 0;
            PortTt_OptLoad();
            sTtOpt = 1;
            sTtOptCur = 0;
            sTtOptSaid = 0;
            Snd_PlaySe(1, 1);
            if (PortTt_Trace()) {
                printf("bt3: ttmenu: options opened%c", 10);
            }
            return 1;
        }
        return 0;
    }
    return 0;
}

/* DuelMenu_Run: the choice of the duel menu's own cursors is not written to its progress while it is the Tag Team
   menu (the duel keeps its own). */
s32 PortTt_DuelKeepsCursors(void) {
    return !gPortTtMenu;
}

/* ---------------------------------------------------------------------------------------------- the fight (part 121) */
/* Each mode's four slots (fighters 0..3; team A = 0 + 2, team B = 1 + 3): who plays it, a pad NUMBER (0.., controllers
   3 / 4 later) or 9 the CPU with its AI; and the fewest members each side may end its team with (the most is 2: two
   slots a side are shown and chosen). In the team select a side is picked by the pad the game's "players" gives it
   (0: pad 0 picks both, 1: pad 0 side A and pad 1 side B, 2: pad 0 both): the CPU allies / rivals of a side by the
   human who picks that side. A side ended with one member plays one fighter (its slot 2 / 3 has no fighter). */
/* (part 139) six slots: fighters 4 / 5 (members 2 of teams A / B) only exist in a mode of 3 a side (kTtTeamMax), and
   are always the COM (a human there needs parts D1 / E1: SIX_ACTORS_RECON.md). */
static const signed char kTtCtrl[TT_BRANCHES][TT_ROWS][TT_SLOTS] = {
    {{0, 9, 9, 9, 9, 9}, {0, 9, 9, 9, 9, 9}, {0, 9, 9, 9, 9, 9}},  /* 1P VS COM: player 1 leads team A, team B the COM (part 124) */
    {{0, 1, 9, 9, 9, 9}, {0, 1, 2, 3, 9, 9}, {0, 1, 9, 9, 9, 9}},  /* 1P VS 2P: players 1 / 2 lead teams A / B (fixed); the
                                                                       free-for-all: fighter n on controller n + 1, fixed (part 125) */
    {{9, 9, 9, 9, 9, 9}, {9, 9, 9, 9, 9, 9}, {9, 9, 9, 9, 9, 9}},  /* COM VS COM: Team, free-for-all, 3 vs 3 */
};
/* (part 139) the slots a side shows and may fill (its fighters): 2, or 3 in COM VS COM's "3 vs 3". (part 140, D1) 1P VS
   COM: 3 a side -- player 1 with up to two allies (a friend who joined takes the first, START; the second is always the
   COM until E1) against one to three COM, END to stop a side early as before. BT3_TT_1PCOM_MAX=2 (testing only) gives
   it back its 2 a side of parts 124..139. */
static const signed char kTtTeamMax[TT_BRANCHES][TT_ROWS] = {
    {3, 3, 3},
    {2, 2, 2},
    {2, 2, 3},
};
#define TT_IS_3V3_ROW(b, r) ((b) == 2 && (r) == 2) /* COM VS COM "3 vs 3": each side ends with its three */
/* (parts 122 / 124) START to join: the COM slots a player with a controller of their own may take in the team select
   (the CPU partner becomes that player's): 1P VS COM -> player 1's partner (players 2..4 may join); Players vs Players
   -> team A's partner, then team B's (players 3 / 4: players 1 / 2 are the fixed leaders); a freed place goes to the
   next one who joins, A first. COM VS COM: none. */
static const signed char kTtJoinable[TT_BRANCHES][TT_ROWS][TT_SLOTS] = {
    {{0, 0, 1, 0, 1, 0}, {0, 0, 1, 0, 1, 0}, {0, 0, 1, 0, 1, 0}},  /* 1P VS COM: player 1's partners (part 145, E1: member 2 too, its own view) */
    {{0, 0, 1, 1, 0, 0}, {0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0}},  /* Players vs Players: team A's partner, then team B's */
    {{0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0}},
};
/* Which controllers (pads) may join, a bit each: 1P VS COM players 2..4, Players vs Players 3 / 4 (players 1 / 2 lead). */
static const unsigned char kTtJoinPads[TT_BRANCHES] = {0x0E, 0x0C, 0x00};

/* (part 125) The free-for-all rows: 1P VS 2P row 1 (players only) and COM VS COM row 1 (COM only). */
s32 PortTt_TeamActive(void);
s32 PortTt_TeamFfa(void) {
    return PortTt_TeamActive() && gPortTtFight % TT_ROWS == 1 && gPortTtFight / TT_ROWS >= 1;
}
static s32 sTtJoinSaid;                    /* frames the last "joined" / "left" notice is still shown */
static s32 sTtJoinSaidSide;
static char sTtJoinText[40];
extern void BattleSetup_SetSide(s32 sideNo, s32 control, s32 pad, s32 memberCount, s32 unk1FC, s32 unk200, s32 lead,
                                void *bits);

static s32 sTtKept;
static s32 sTtKeptVersus;
static s32 sTtKeptType;

/* The duel's own remembered choice (its top item and battle type, in gProgress), kept before the Tag Team menu uses the
   same words for the team select, and given back at the main menu. */
void PortTt_KeepDuelProg(void) {
    if (!sTtKept) {
        sTtKept = 1;
        sTtKeptVersus = DUEL_PROG->versus;
        sTtKeptType = DUEL_PROG->battleType;
    }
}

/* MainMenu_Init: the Tag Team menu is left: the duel's choice back, no Tag Team fight pending. */
void PortTt_MainMenuInit(void) {
    extern void Bt3Match_ClearRuntime(void);
    extern void ChrTbl_PortDumpLinks(void);
    ChrTbl_PortDumpLinks(); /* (part 156, BT3_DUMP_CHRLINKS, testing) */
    if (sTtKept) {
        sTtKept = 0;
        DUEL_PROG->versus = sTtKeptVersus;
        DUEL_PROG->battleType = sTtKeptType;
    }
    gPortTtFight = -1;
    PortTt_JoinClear();
    Bt3Match_ClearRuntime();
}

/* The team select is the Tag Team menu's (a mode was chosen from it). */
s32 PortTt_TeamActive(void) {
    return gPortTtMenu && gPortTtFight >= 0 && gPortTtFight < TT_BRANCHES * TT_ROWS;
}

/* (part 207) The stages the Tag Team menu does NOT offer: not in its Map / BGM Select (the team select's reel,
   menu_e_b.c TeamSel: the list is rebuilt without them, so the cursor, the arrows and the picture never land on them),
   never drawn by its "Random", and not in the View 2 prototype's backdrop list (menu_h_b.c). Only what is chosen INSIDE
   the Tag Team menu: the duel and the other modes keep every stage, and the testing hooks (BT3_MATCH_STAGE...) still take
   any id. One line per stage, with why; meant also for the online vote later. */
const s32 gPortTtStageNotOffered[] = {
    4,  /* World Tournament Stage - Noon: broken in Tag Team (the user, part 207: "no deben ser seleccionables") */
    27, /* World Tournament Stage - Evening: the same */
};
const s32 gPortTtStageNotOfferedCount = (s32)(sizeof(gPortTtStageNotOffered) / sizeof(gPortTtStageNotOffered[0]));

/* 1 if the Tag Team menu offers stage `id` */
s32 PortTt_StageOffered(s32 id) {
    s32 i;
    for (i = 0; i < gPortTtStageNotOfferedCount; i++) {
        if (gPortTtStageNotOffered[i] == id) {
            return 0;
        }
    }
    return 1;
}

/* (part 163, MV3 of MANY_VS_ONE_RECON.md, the user's decisions Q1 / Q2) MANY VS ONE in 1P VS COM, automatic: once player
   1 has CONFIRMED team A in the team select (side 0 done), team B (the COM) may have min(5, 6 - A's fighters): 1 vs 5,
   1 vs 4, 2 vs 4, and 3 a side as before. Team B's members 3 / 4 play the slots team A leaves free (2, then 4: the layout
   the engine of part 162 takes, bt3_match.c Bt3Match_SetRuntimeTeams). Limit (the engine of part 162 makes every slot but
   0 a CPU with such a layout): while a second human plays on team A (a friend who joined), team B keeps its 3. Before
   team A is confirmed team B shows its 3 slots, as before. Nothing changes in the other modes. BT3_NO_MANY=1 (testing) =
   the old 3 a side. */
extern s32 TeamSel_PortMemberCount(s32 side); /* menu_e_b.c */
extern s32 TeamSel_PortSideDone(s32 side);    /* menu_e_b.c */
s32 PortTt_SlotCtrl(s32 f);
static s32 PortTt_ManyOn(void) {
    static s32 off = -1;
    if (off < 0) {
        off = getenv("BT3_NO_MANY") != NULL && atoi(getenv("BT3_NO_MANY")) != 0;
    }
    if (off || !PortTt_TeamActive() || gPortTtFight / TT_ROWS != 0) {
        return 0;
    }
    return !(getenv("BT3_TT_1PCOM_MAX") != NULL && atoi(getenv("BT3_TT_1PCOM_MAX")) == 2);
}

/* (part 163) team B's most once team A is confirmed: min(5, 6 - A's fighters); 3 while team A has a second human */
static s32 PortTt_ManyMax(void) {
    s32 a = TeamSel_PortMemberCount(0), f, humans = 0;
    a = a < 1 ? 1 : a > 3 ? 3 : a;
    for (f = 0; f < a; f++) { /* (team A's fighters: slots 0, 2, 4; a human = a controller, the leader's or a friend's) */
        if (PortTt_SlotCtrl(2 * f) >= 0 && PortTt_SlotCtrl(2 * f) <= 3) {
            humans++;
        }
    }
    if (humans > 1) {
        return 3;
    }
    return 6 - a < 5 ? 6 - a : 5;
}

/* (part 163) The fighter slot (0..5) that plays member m of side s, for the members a side has (count[0] / count[1]) and
   the side of slot f: team A's members 0..2 = slots 0, 2, 4, team B's 0..2 = slots 1, 3, 5 (the parity rule); team B's
   members 3 / 4 (more than 3 only in 1P VS COM, part 163) take team A's free slots in order (2, then 4). A slot no member
   plays keeps its parity side / member (it then has no fighter: its member is past its side's count). */
void PortTt_LayoutOf(const s32 *count, s32 f, s32 *side, s32 *member) {
    s32 k;
    *side = f & 1;
    *member = f / 2;
    if (count[1] <= 3 || (f & 1) || f / 2 < count[0]) {
        return;
    }
    k = f / 2 - count[0];
    if (3 + k < count[1]) {
        *side = 1;
        *member = 3 + k;
    }
}

s32 PortTt_LayoutSlot(const s32 *count, s32 side, s32 member) {
    s32 f, s, m;
    for (f = 0; f < TT_SLOTS; f++) {
        PortTt_LayoutOf(count, f, &s, &m);
        if (s == side && m == member) {
            return f;
        }
    }
    return -1;
}

/* (part 163) The most members a side may ever show in this mode (the remembered picks loaded / kept: team B's 5 in
   1P VS COM). */
s32 PortTt_TeamMax(s32 side);
s32 PortTt_TeamMaxEver(s32 side) {
    return side == 1 && PortTt_ManyOn() ? 5 : PortTt_TeamMax(side);
}

/* (part 163) A friend's START may take team A's slot f now: always, until team A is confirmed; after that only a slot
   team A plays, and only while team B's most is already 3 (a second human on team A keeps team B at 3: the join may not
   take back slots team B was given). Else "Team full". */
static s32 PortTt_JoinFits(s32 f) {
    if (!PortTt_ManyOn() || !TeamSel_PortSideDone(0) || Bt3TagTeam_Side(f) != 0) {
        return 1;
    }
    return Bt3TagTeam_Member(f) < TeamSel_PortMemberCount(0) && PortTt_ManyMax() <= 3;
}

/* The most members a side may choose (the slots shown), and the fewest it may end its team with. */
s32 PortTt_TeamFfa(void);
s32 PortTt_TeamMax(s32 side) {
    (void)side;
    if (!PortTt_TeamActive()) {
        return 5;
    }
    if (side == 1 && PortTt_ManyOn() && TeamSel_PortSideDone(0)) { /* (part 163, MV3) */
        return PortTt_ManyMax();
    }
    /* (part 125b) the free-for-all too: two slots a bar (top: fighters 0 / 2 = controllers 1 / 3, bottom: fighters 1 / 3
       = controllers 2 / 4), each player its own; 2..4 fighters. (Part 125 capped the bottom bar at one while the top had
       fewer than two: the select hides the slots past this once, when it opens, so the bottom's second never showed.)
       (part 139) COM VS COM "3 vs 3": three a bar (fighters 0 / 2 / 4 top, 1 / 3 / 5 bottom). */
    if (gPortTtFight / TT_ROWS == 0) {
        static s32 env = -1;
        if (env < 0) { /* (part 140: 3 a side is the default now; =2 the old 2, testing only) */
            env = getenv("BT3_TT_1PCOM_MAX") != NULL && atoi(getenv("BT3_TT_1PCOM_MAX")) == 2 ? 2 : 0;
        }
        if (env == 2) {
            return 2;
        }
    }
    return kTtTeamMax[gPortTtFight / TT_ROWS][gPortTtFight % TT_ROWS];
}

/* (part 124) the fewest: a fighter for every human of the side (its leader and who joined it), at least 1 */
s32 PortTt_TeamMin(s32 side) {
    s32 f, n = 0;

    if (!PortTt_TeamActive() || side < 0 || side > 1 || PortTt_TeamFfa()) {
        return 1; /* (part 125: a free-for-all has 2..4 fighters: one a side at least, its second slot as wanted) */
    }
    if (TT_IS_3V3_ROW(gPortTtFight / TT_ROWS, gPortTtFight % TT_ROWS)) {
        return 3; /* (part 139) "3 vs 3": END once the side has its three (two a side is the Team row) */
    }
    for (f = 0; f < TT_SLOTS; f++) { /* (part 160: the side table) */
        if (Bt3TagTeam_Side(f) != side) {
            continue;
        }
        if (PortTt_SlotCtrl(f) >= 0 && PortTt_SlotCtrl(f) <= 3) { n = Bt3TagTeam_Member(f) + 1; } /* (part 145: up to its last human member: a human member 2 needs three fighters) */
    }
    return n > 1 ? n : 1;
}

/* The pad that plays slot f (0..5, part 139; 9 the CPU), for the team select's own use (-1 outside it): the mode's, or
   the player who joined it (part 122). */
s32 PortTt_SlotCtrl(s32 f) {
    s32 c;

    if (!PortTt_TeamActive() || f < 0 || f >= TT_SLOTS) {
        return -1;
    }
    c = kTtCtrl[gPortTtFight / TT_ROWS][gPortTtFight % TT_ROWS][f];
    return c == 9 && sTtJoin[f] >= 0 ? sTtJoin[f] : c;
}

/* (part 122) START to join, once a frame of the team select (TeamSel_Input; not while the stage is chosen): START on a
   controller (pads 1..3: players 2..4) that plays no slot of the mode takes the first free COM slot it may take (its
   fighter is then picked by that player); START again from a player who joined gives the slot back to the COM. A
   notice in the game's letters says it (PortTt_TeamOverlay). */
void PortTt_TeamJoinPoll(void) {
    s32 k, f, mine, b, r;

    if (!PortTt_TeamActive()) {
        return;
    }
    b = gPortTtFight / TT_ROWS;
    r = gPortTtFight % TT_ROWS;
    if (sTtJoinSaid > 0) {
        sTtJoinSaid--;
    }
    if (!(kTtJoinable[b][r][2] | kTtJoinable[b][r][3])) {
        return; /* (part 125: nothing to join, e.g. the free-for-all: its controllers are fixed) */
    }
    for (k = 1; k < PORT_PAD_COUNT; k++) {
        if (!(PAD_AT(k)->gamePressed & PADG_START) || !(kTtJoinPads[b] & (1 << k))) {
            continue; /* (part 124: the leaders 1 / 2 of Players vs Players are fixed) */
        }
        mine = -1;
        for (f = 0; f < TT_SLOTS; f++) {
            if (PortTt_SlotCtrl(f) == k) {
                mine = f;
            }
        }
        if (mine >= 0 && sTtJoin[mine] == k) { /* (it had joined: it leaves) */
            sTtJoin[mine] = -1;
            Ps_CopyRaw(sTtJoinText, "Player 0 left", sizeof(sTtJoinText));
            sTtJoinText[7] = (char)('1' + k);
            sTtJoinSaidSide = Bt3TagTeam_Side(mine);
            sTtJoinSaid = 150;
            Snd_PlaySe(1, 2);
            printf("bt3: ttmenu: player %d left slot %d (back to the COM)%c", (int)k + 1, (int)mine, 10);
        } else if (mine < 0) {
            for (f = 0; f < TT_SLOTS && !(kTtJoinable[b][r][f] && sTtJoin[f] < 0 && Bt3TagTeam_Member(f) < PortTt_TeamMax(Bt3TagTeam_Side(f))
                                         && PortTt_JoinFits(f)); f++) { /* (part 145: a slot the side shows; part 163: team B's slots) */
            }
            if (f == TT_SLOTS) { /* (part 124) every place it could take is taken (part 139: members 2 never, until E1) */
                Ps_CopyRaw(sTtJoinText, b == 0 ? "Team full" : "Teams full", sizeof(sTtJoinText));
                sTtJoinSaidSide = b == 0 ? 0 : 1;
                sTtJoinSaid = 90;
                Snd_PlaySe(1, 7);
                printf("bt3: ttmenu: player %d (controller %d): %s%c", (int)k + 1, (int)k + 1, sTtJoinText, 10); /* (part 145) */
            } else {
                sTtJoin[f] = k;
                Ps_CopyRaw(sTtJoinText, "Player 0 joined!", sizeof(sTtJoinText));
                sTtJoinText[7] = (char)('1' + k);
                sTtJoinSaidSide = Bt3TagTeam_Side(f);
                sTtJoinSaid = 150;
                Snd_PlaySe(1, 1);
                printf("bt3: ttmenu: player %d (controller %d) joined slot %d (team %c)%c", (int)k + 1, (int)k + 1, (int)f,
                       Bt3TagTeam_Side(f) ? 'B' : 'A', 10);
            }
        }
    }
}

/* (part 122) TeamSel_Draw, over the screen: on each side with a COM slot free to join, "START  Press to join" (the
   button's picture and the game's menu letters, as the duel menu's prompts), and the last joined / left notice in its
   place for 2.5 s. Each side's in its own half above the name plates (the slot bars are not covered). */
/* (part 230) The notice as this PC shows it: sTtJoinText (game state) keeps the English line, "Player <n> ..." with the
   player's number; the translation is looked up here, at draw time, for the line with 0 in the number's place (the
   line the file lists), and the number put in place of its first 0. PORT_HOST: not the game's state. */
static const char *PortTt_JoinShown(void) {
    extern int Port_TrLine(const char *original, char *out, int size);
    static char tmpl[40] PORT_HOST;
    static char shown[160] PORT_HOST;
    s32 i;

    Ps_CopyRaw(tmpl, sTtJoinText, sizeof(tmpl));
    if (tmpl[7] >= '1' && tmpl[7] <= '9' && tmpl[0] == 'P') {
        tmpl[7] = '0';
        if (Port_TrLine(tmpl, shown, sizeof(shown))) {
            for (i = 0; shown[i] != 0 && shown[i] != '0'; i++) {
            }
            if (shown[i] == '0') {
                shown[i] = sTtJoinText[7];
            }
            return shown;
        }
        return sTtJoinText;
    }
    return Port_TrLine(sTtJoinText, shown, sizeof(shown)) ? shown : sTtJoinText;
}

void PortTt_TeamOverlay(void) {
    extern f32 sinf(f32 x);
    s32 b, r, f, side;

    if (!PortTt_TeamActive()) {
        return;
    }
    b = gPortTtFight / TT_ROWS;
    r = gPortTtFight % TT_ROWS;
    Ps_PageIdentity();
    Ps_Align(0);
    for (side = 0; side < 2; side++) {
        f32 x = side == 0 ? 22.0f : 278.0f;
        s32 free = 0;

        for (f = 0; f < TT_SLOTS; f++) { /* (part 160: the side table) */
            if (Bt3TagTeam_Side(f) != side) {
                continue;
            }
            free |= kTtJoinable[b][r][f] && sTtJoin[f] < 0 && PortTt_JoinFits(f); /* (part 163) */
        }
        if (sTtJoinSaid > 0 && sTtJoinSaidSide == side) {
            f32 a = sTtJoinSaid > 20 ? 1.0f : (f32)sTtJoinSaid / 20.0f;
            PortTt_Text(x, 268.0f, (char *)PortTt_JoinShown(), 0.78f, 0.0f, 1, a);
        } else if (free) {
            /* (the prompt breathes as the revive prompt does: slowly, never out) */
            f32 a = 0.75f + 0.25f * sinf((f32)gGsFramePort() * 0.08f);
            PortTt_Prompt(x, 268.0f, 7, "Press to join", a);
        }
    }
}

/* (part 181) a line of the online select's parallel picks (menu_e_b.c, BT3_SEL_PAR, testing: "Ready" over a confirmed
   quadrant), centred on x, in the duel menu's letters as the notices above (the chosen labels' colours) */
void PortTt_SelParText(f32 x, f32 mid, const char *s, f32 k, f32 alpha) {
    Ps_PageIdentity();
    Ps_Align(1);
    PortTt_Text(x, mid, s, k, 0.0f, 1, alpha);
    Ps_Align(0);
}

/* (part 224, the user: "nos falta un indicador abajo a la derecha de la pantalla que indique que con select se puede
   cambiar la vista") the online select's hint that SELECT switches View 1 / View 2 (menu_e_b.c TeamSel_PortV2Hint): the
   same lettering as this menu's own prompts and "Ready" (Ps_Label, the game's menu letters), "SELECT" in the chosen
   rows' gold, "Change view" in white, right-aligned to `right`, its middle at `mid` (page units). The game's font has
   no SELECT button picture (its icon table: + / ( ) the arrows, the four face buttons, L1-L3, R1-R3; no START or
   SELECT), so the button is named in letters, as the game names START. Drawing only. */
void PortTt_SelViewHint(f32 right, f32 mid, f32 alpha) {
    s32 a = (s32)(alpha * 128.0f);
    f32 w;

    if (a <= 0) {
        return;
    }
    Ps_PageIdentity();
    Ps_Align(2);
    w = Ps_Label(right, mid, "Change view", 0.58f, 0.0f, 3, PS_PLAIN, a > 0x80 ? 0x80 : a);
    if (w < 0.0f) {
        w = 0.0f;
    }
    Ps_Label(right - w - 8.0f, mid, "SELECT", 0.58f, 0.0f, 4, PS_PLAIN, a > 0x80 ? 0x80 : a);
    Ps_Align(0);
}

/* TeamSel_Run, the battle written: each side's leader human (control 0, its pad) or CPU (control 2), split screen (the
   views by who is human: bt3_tagteam.c), and the match setup's slots for the fight (Bt3Match_SetRuntime): a side of one
   member has no fighter in its slot 2 / 3. count: the team select's sides' members; memChara / memCostume: each side's
   members' choices (index side * 5 + member, part 163: up to 5 a side; before, the choices of fighters 2..5). Each fighter
   slot plays the member PortTt_LayoutOf gives it (the parity rule, or team B's members 3 / 4 on slots 2 / 4, part 163). */
void PortTt_TeamBattle(const s32 *count, const s32 *memChara, const s32 *memCostume, s32 levelSetting, s32 *handicap) {
    extern void Bt3Match_SetRuntime(const int *ctrl, const int *chara, const int *costume, int level);
    extern void Bt3Match_SetRuntimeTeams(const int *team);
    int ctrl[TT_SLOTS], chara[TT_SLOTS], costume[TT_SLOTS], team[TT_SLOTS];
    s32 f, uneven = 0;

    {   /* (part 125: the slots shown are the fighters: a member past PortTt_TeamMax is not one) */
        s32 i;
        for (i = 0; i < 2; i++) {
            ((s32 *)count)[i] = count[i] < PortTt_TeamMax(i) ? count[i] : PortTt_TeamMax(i);
        }
    }
    for (f = 0; f < TT_SLOTS; f++) {
        s32 member, fs;
        PortTt_LayoutOf(count, f, &fs, &member); /* (part 163; the parity rule unless team B has more than 3) */
        ctrl[f] = PortTt_SlotCtrl(f) >= 0 ? PortTt_SlotCtrl(f) : 9;
        chara[f] = f >= 2 && count[fs] > member ? memChara[fs * 5 + member] : -1;
        costume[f] = f >= 2 && count[fs] > member ? memCostume[fs * 5 + member] : 0;
        if (f >= 2 && count[fs] <= member) {
            ctrl[f] = -1;
        }
        if (f >= 4 && ctrl[f] != -1 && !(f == 4 && sTtJoin[f] >= 0)) { /* (part 145: a player who joined as member 2 of team A keeps it: its own view) */
            ctrl[f] = 9; /* (part 139: members 2 are the COM until E1) */
        }
        {   /* (part 266) a session of 4 copies (online 2 vs 2): the four slots are always humans (ONLINE_DECISIONS.md: "online
               los 4 slots son SIEMPRE humanos"), slot f on the game's pad f (the network's input of that copy); the mode's
               table gave the partners (2 / 3) to the COM, so they fought as CPUs and their players' pads were not read */
            extern int Port_NetMeshCopies(void), Port_NetSlotKind(int g);
            if (Port_NetMeshCopies() == 4 && f < 4 && ctrl[f] != -1) {
                ctrl[f] = f;
                /* (part lobbyfull) a code lobby's CPU place: the game's CPU with its AI from the first frame (an empty place
                   has no fighter: its side's count from the select already leaves it out) */
                if (Port_NetSlotKind(f) == 1) {
                    ctrl[f] = 9;
                } else if (Port_NetSlotKind(f) == 2) {
                    ctrl[f] = -1;
                }
            }
        }
        team[f] = ctrl[f] != -1 ? fs : -1;
        if (ctrl[f] != -1 && fs != (f & 1)) { /* (part 163) a slot team B takes from team A's: always the COM */
            ctrl[f] = 9;
            uneven = 1;
        }
    }
    for (f = 0; f < 2; f++) {
        if (ctrl[f] != 9) {
            BattleSetup_SetSide(f, 0, ctrl[f], count[f], 1, 1, 0, NULL);
        } else {
            BattleSetup_SetSide(f, 2, f, count[f], handicap[f], 1, 0, NULL);
        }
    }
    Bt3Match_SetRuntime(ctrl, chara, costume, levelSetting);
    if (uneven) {
        Bt3Match_SetRuntimeTeams(team); /* (part 163, MV3: the team table of the fight, bt3_match.c) */
    }
    {
        extern void Bt3Match_SetRuntimeFfa(int on);
        Bt3Match_SetRuntimeFfa(PortTt_TeamFfa()); /* (part 125) */
    }
}
#endif
