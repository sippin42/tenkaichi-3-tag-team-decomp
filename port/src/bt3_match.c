#include "bt3_tagteam.h" /* (part 127: TT_FIGHTER_MAX) */
/* Tag Team PC port: the match setup for testing (tagteam_pc_port/MATCH_SETUP_MODES.md). One structure, 4 slots (one per
 * actor / fighter 0..3; team = slot % 2: slots 0 and 2 are team A, 1 and 3 team B), each with its controller (human on
 * controller 1..4, CPU, or none) and its character. Taken from the environment once, when first asked:
 *
 *   BT3_MATCH=<preset>                 2v1, 1v2, 2v2, 2v2_4h, team, 1h, com, 2v1_com, 1v2_com, 3v3_com, 3v3_1h (table below)
 *   BT3_SLOT<n>=<ctrl>[:<chara>[:<costume>]]   n = 0..3; ctrl p1 / p2 / p3 / p4 / cpu / none (overrides the preset)
 *   BT3_MATCH_STAGE, BT3_MATCH_TIME, BT3_MATCH_CPU      stage id, time limit (game's rule value), CPU level 0..4
 *
 * With BT3_MATCH set the game starts straight in a versus fight set up from it (port/src/headless.c, like BT3_DEMO) and
 * Tag Team is on for it whatever the settings say. Controllers 3 / 4 are players 3 / 4's (part 122: the game's pads 2 / 3,
 * F1 > Controls). Slots 0 / 1 (the team leaders) always have a fighter: "none" there becomes a CPU.
 * A slot 2 / 3 with "none" has no fighter: its side plays one fighter (2 vs 1 / 1 vs 2); the fighter record of that slot
 * stays inert (Bt3TagTeam_Absent, bt3_tagteam.c) and has no view on screen.
 * The setup is fixed for the run (it is read once and never changes): the same on every machine that reads the same
 * environment, so nothing of it needs to be in the saved state. Never used online (Bt3Match_Active is 0 in a session). */

extern char *getenv(const char *name);
extern long strtol(const char *s, char **end, int base);
extern int printf(const char *fmt, ...);

#define MATCH_NONE -1
#define MATCH_CPU 9

typedef struct {
    const char *name;
    signed char ctrl[TT_FIGHTER_MAX]; /* 0..3 = controller 1..4, MATCH_CPU, MATCH_NONE (part 129: slots 4 / 5 = the 3 vs 3) */
    const char *teams; /* (part 162, MV2) the team layout, as BT3_TEAMS (below); 0 = the parity rule (team = slot % 2) */
} MatchPreset;

static const MatchPreset kPresets[] = {
    {"2v1", {0, 1, MATCH_CPU, MATCH_NONE, MATCH_NONE, MATCH_NONE}},          /* actors 0 + 2 vs 1 */
    {"1v2", {0, 1, MATCH_NONE, MATCH_CPU, MATCH_NONE, MATCH_NONE}},          /* actor 0 vs 1 + 3 */
    {"2v2", {0, 1, MATCH_CPU, MATCH_CPU, MATCH_NONE, MATCH_NONE}},           /* one human per side, each with a CPU partner */
    {"2v2_4h", {0, 1, 2, 3, MATCH_NONE, MATCH_NONE}},                        /* two humans per side (controllers 1..4) */
    {"team", {0, MATCH_CPU, 1, MATCH_CPU, MATCH_NONE, MATCH_NONE}},          /* two humans in team A against two CPU */
    {"1h", {0, MATCH_CPU, MATCH_CPU, MATCH_CPU, MATCH_NONE, MATCH_NONE}},    /* one human + CPU partner against two CPU */
    {"com", {MATCH_CPU, MATCH_CPU, MATCH_CPU, MATCH_CPU, MATCH_NONE, MATCH_NONE}},  /* COM vs COM, 2 vs 2 */
    {"2v1_com", {MATCH_CPU, MATCH_CPU, MATCH_CPU, MATCH_NONE, MATCH_NONE, MATCH_NONE}},
    {"1v2_com", {MATCH_CPU, MATCH_CPU, MATCH_NONE, MATCH_CPU, MATCH_NONE, MATCH_NONE}},
    /* (part 129, SIX_ACTORS_RECON.md A2) COM vs COM, 3 vs 3: fighters 0 / 2 / 4 against 1 / 3 / 5 */
    {"3v3_com", {MATCH_CPU, MATCH_CPU, MATCH_CPU, MATCH_CPU, MATCH_CPU, MATCH_CPU}},
    /* (part 140, D1) 1P VS COM 3 vs 3: the human on controller 1 (fighter 0) with two CPU allies (2 / 4) against three CPU */
    {"3v3_1h", {0, MATCH_CPU, MATCH_CPU, MATCH_CPU, MATCH_CPU, MATCH_CPU}},
    /* (part 162, MV2 of MANY_VS_ONE_RECON.md) 1P VS COM, one human (fighter 0) against five / four CPUs: team B takes its
       own slots 1 / 3 / 5 (members 0 / 1 / 2) and borrows slot 2 (member 3) and slot 4 (member 4); in the 1 vs 4 slot 4
       has no fighter */
    {"1v5", {0, MATCH_CPU, MATCH_CPU, MATCH_CPU, MATCH_CPU, MATCH_CPU}, "ABBBBB"},
    {"1v4", {0, MATCH_CPU, MATCH_CPU, MATCH_CPU, MATCH_NONE, MATCH_CPU}, "ABBB-B"},
};

/* (part 162) the default characters of slots 2 / 4 when team B borrows them (Piccolo 22, character 3), so that a default 1 vs 5 has
   five different characters on team B (the parity defaults of 2 / 4 repeat 5's and 1's) */
static const int kBorrowChara[TT_FIGHTER_MAX] = {-1, -1, 22, -1, 3, -1};

/* default characters per slot: Goku (Early), the attract demo's sixth pairing's rival, Krillin, Freeza (1st form) */
static const int kDefaultChara[TT_FIGHTER_MAX] = {0, 0x1E, 25, 91, 0x1E, 25}; /* (part 129: slots 4 / 5 of a 3 vs 3) */

static int sParsed;
static int sOn;
static int sCtrl[TT_FIGHTER_MAX];    /* as asked: 0..3, MATCH_CPU, MATCH_NONE */
static int sChara[TT_FIGHTER_MAX];
static int sCostume[TT_FIGHTER_MAX];
static int sNoAi[TT_FIGHTER_MAX];    /* (testing: BT3_MATCH_AI=0 or BT3_SLOTn=...:noai: a CPU slot that gets no input at all) */
static int sCharaSet[TT_FIGHTER_MAX]; /* (part 162: BT3_SLOTn gave this slot's character) */
/* (part 162, MV2) A team layout other than the parity rule (BT3_TEAMS or a preset's): each slot's team (0 = A, 1 = B; a
   slot without a fighter keeps its parity), set only when at least one slot is on the team of the other parity. The
   fight's team table (bt3_tagteam.c Bt3TagTeam_BuildTeams) is built from it. Fixed for the run, as the rest. */
static signed char sTeam[TT_FIGHTER_MAX];
static int sTeamsOn;
extern char *strstr(const char *s, const char *sub);

static int Match_Eq(const char *a, const char *b) {
    while (*a != 0 && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

/* "p1".."p4", "cpu", "none" up to ':' or the end; -2 when not one of them */
static int Match_ParseCtrl(const char *p, const char **end) {
    char w[8];
    int n = 0;
    while (p[n] != 0 && p[n] != ':' && n < 7) {
        w[n] = (char)(p[n] >= 'A' && p[n] <= 'Z' ? p[n] - 'A' + 'a' : p[n]);
        n++;
    }
    w[n] = 0;
    *end = p + n;
    if (w[0] == 'p' && w[1] >= '1' && w[1] <= '4' && w[2] == 0) {
        return w[1] - '1';
    }
    if (Match_Eq(w, "cpu") || Match_Eq(w, "com")) {
        return MATCH_CPU;
    }
    if (Match_Eq(w, "none") || Match_Eq(w, "-")) {
        return MATCH_NONE;
    }
    return -2;
}

/* (part 145, E1) 1 when slot i (4 / 5) may be a human: slot 4 (team A's third) while slot 3 is not a human -- it then owns
   view 3 (bt3_tagteam.c, the view owner table). Slot 5: never (no view to own). */
static int Match_SlotMayBeHuman(int i) {
    return i == 4 && !(sCtrl[3] >= 0 && sCtrl[3] <= 3);
}

/* (part 160) The slot of the next member of slot i's team (bt3_tagteam.c, the team table: i + 2 with the parity table). */
static int Match_NextMember(int i) {
    return Bt3TagTeam_FighterAt(Bt3TagTeam_Team(i), Bt3TagTeam_Member(i) + 1);
}

/* (part 162, MV2 of MANY_VS_ONE_RECON.md) BT3_TEAMS=<layout>: the team of each slot 0..5, one letter per slot: A (or a, 0)
   = team A, B (or b, 1) = team B, - (or x, .) = no fighter in that slot. A slot given a team and no fighter by the preset
   gets a CPU (its default character); a missing letter (a shorter layout) leaves the slot as the preset has it. Examples:
   ABBBBB = 1 vs 5 (BT3_MATCH=1v5), ABBB-B = 1 vs 4 (BT3_MATCH=1v4), ABABBB = 2 vs 4, AB-B-B = 1 vs 3 (the parity rule).
   Accepted only when it can be played: slot 0 leads team A and slot 1 team B; each team fills its own slots in order (A:
   0, 2, 4; B: 1, 3, 5); only team B takes slots of the other parity (2 / 4: its members 3 / 4, after its own 1 / 3 / 5),
   because the only many-vs-one mode is 1P VS COM (the user's decision Q1). Refused (with a log line): the parity rule
   stays. With a slot on the other parity's team every slot but 0 is a CPU (no view for a CPU of a borrowed slot, and the
   recorder cannot store such a table yet: bt3_ttrec.c). Members: a team's own slots first in slot order, then the borrowed
   ones (bt3_tagteam.c Bt3TagTeam_BuildTeams). */
static void Match_ApplyTeams(const char *lay) {
    int ctrl[TT_FIGHTER_MAX], team[TT_FIGHTER_MAX], i, t, s, gap, borrowed = 0;
    const char *why = 0;
    for (i = 0; i < TT_FIGHTER_MAX; i++) {
        ctrl[i] = sCtrl[i];
        team[i] = i % 2;
    }
    for (i = 0; i < TT_FIGHTER_MAX && lay[i] != 0; i++) {
        char c = lay[i];
        if (c == 'A' || c == 'a' || c == '0' || c == 'B' || c == 'b' || c == '1') {
            team[i] = (c == 'B' || c == 'b' || c == '1');
            ctrl[i] = ctrl[i] == MATCH_NONE ? MATCH_CPU : ctrl[i];
        } else if (c == '-' || c == 'x' || c == 'X' || c == '.') {
            ctrl[i] = MATCH_NONE;
        } else {
            why = "each slot's letter must be A, B or -";
        }
    }
    if (why == 0 && i == TT_FIGHTER_MAX && lay[i] != 0) {
        why = "more than 6 slots";
    }
    if (why == 0 && (team[0] != 0 || team[1] != 1 || ctrl[0] == MATCH_NONE || ctrl[1] == MATCH_NONE)) {
        why = "slot 0 leads team A and slot 1 team B";
    }
    for (t = 0; t < 2 && why == 0; t++) { /* (a team's own slots in order: the game's members are filled in order) */
        for (s = t, gap = 0; s < TT_FIGHTER_MAX; s += 2) {
            if (ctrl[s] != MATCH_NONE && team[s] == t) {
                if (gap) {
                    why = "a team fills its own slots in order (A: 0, 2, 4; B: 1, 3, 5)";
                }
            } else {
                gap = 1;
            }
        }
    }
    for (s = 0; s < TT_FIGHTER_MAX && why == 0; s++) {
        if (ctrl[s] != MATCH_NONE && team[s] != s % 2) {
            borrowed++;
            if (team[s] == 0) {
                why = "only team B takes slots of the other parity (1P VS COM: the human's team is A)";
            } else if (ctrl[1] == MATCH_NONE || ctrl[3] == MATCH_NONE || ctrl[5] == MATCH_NONE || team[3] != 1 || team[5] != 1) {
                why = "team B takes slots 2 / 4 only after its own 1, 3 and 5";
            }
        }
    }
    if (why != 0) {
        printf("bt3: match: team layout \"%s\" refused: %s; the parity rule stays%c", lay, why, 10);
        return;
    }
    for (i = 0; i < TT_FIGHTER_MAX; i++) {
        if (ctrl[i] == MATCH_NONE) {
            sCtrl[i] = MATCH_NONE;
        } else if (sCtrl[i] == MATCH_NONE) {
            sCtrl[i] = MATCH_CPU;
            if (sChara[i] < 0) {
                sChara[i] = kDefaultChara[i];
            }
        }
        sTeam[i] = (signed char)(ctrl[i] != MATCH_NONE ? team[i] : i % 2);
        if (borrowed > 0 && sTeam[i] != i % 2 && !sCharaSet[i] && kBorrowChara[i] >= 0) {
            sChara[i] = kBorrowChara[i];
        }
        if (borrowed > 0 && i != 0 && sCtrl[i] >= 0 && sCtrl[i] <= 3) {
            printf("bt3: match: slot %d cannot be a player with this team layout (only slot 0): CPU%c", i, 10);
            sCtrl[i] = MATCH_CPU;
        }
    }
    sTeamsOn = borrowed > 0;
    printf("bt3: match: team layout %s:", lay);
    for (i = 0; i < TT_FIGHTER_MAX; i++) {
        printf(" %c", sCtrl[i] == MATCH_NONE ? '-' : sTeam[i] ? 'B' : 'A');
    }
    printf(" (%s)%c", sTeamsOn ? "team B takes slots of the other parity" : "the parity rule", 10);
}

static void Match_Parse(void) {
    const char *m = getenv("BT3_MATCH");
    int i, k;

    sParsed = 1;
    if (m == 0 || m[0] == 0) {
        return;
    }
    sOn = 1;
    for (i = 4; i < TT_FIGHTER_MAX; i++) { /* (part 128: slots 4 / 5 have no fighter until a 3 vs 3 setup gives them one) */
        sCtrl[i] = MATCH_NONE;
        sChara[i] = -1;
    }
    for (i = 0; i < TT_FIGHTER_MAX; i++) {
        sCtrl[i] = kPresets[0].ctrl[i];
        sChara[i] = kDefaultChara[i];
        sCostume[i] = 0;
    }
    for (k = 0; k < (int)(sizeof(kPresets) / sizeof(kPresets[0])); k++) {
        if (Match_Eq(m, kPresets[k].name)) {
            for (i = 0; i < TT_FIGHTER_MAX; i++) {
                sCtrl[i] = kPresets[k].ctrl[i];
            }
            break;
        }
    }
    if (k == (int)(sizeof(kPresets) / sizeof(kPresets[0])) && !Match_Eq(m, "custom")) {
        printf("bt3: match: unknown preset \"%s\": 2v1 (see MATCH_SETUP_MODES.md)%c", m, 10);
    }
    for (i = 0; i < TT_FIGHTER_MAX; i++) { /* (part 129: BT3_SLOT4 / BT3_SLOT5 too) */
        char key[10] = "BT3_SLOT0";
        const char *s, *e;
        int c;
        key[8] = (char)('0' + i);
        s = getenv(key);
        if (s == 0 || s[0] == 0) {
            continue;
        }
        if (strstr(s, ":noai") != 0) { /* (BT3_SLOTn=cpu[:chara[:costume]]:noai: that CPU gets no input) */
            sNoAi[i] = 1;
        }
        c = Match_ParseCtrl(s, &e);
        if (c == -2) {
            printf("bt3: match: %s=%s: the controller must be p1..p4, cpu or none%c", key, s, 10);
        } else {
            sCtrl[i] = c;
        }
        if (*e == ':') {
            char *e2;
            long v = strtol(e + 1, &e2, 0);
            if (e2 != e + 1) {
                sChara[i] = (int)v;
                sCharaSet[i] = 1;
            }
            if (*e2 == ':') {
                sCostume[i] = (int)strtol(e2 + 1, 0, 0);
            }
        }
    }
    if (getenv("BT3_MATCH_AI") != 0 && strtol(getenv("BT3_MATCH_AI"), 0, 0) == 0) { /* (every CPU slot without input) */
        for (i = 0; i < TT_FIGHTER_MAX; i++) {
            sNoAi[i] = 1;
        }
    }
    for (i = 0; i < 2; i++) {
        if (sCtrl[i] == MATCH_NONE) {
            printf("bt3: match: slot %d leads its team and cannot be empty: CPU%c", i, 10);
            sCtrl[i] = MATCH_CPU;
        }
    }
    for (i = 4; i < TT_FIGHTER_MAX; i++) { /* (part 140: a human needs a view; fighters 4 / 5 have none until E1) */
        /* (part 145, E1: a human in slot 4 -- team A's third -- owns view 3 while fighter 3 is not a human: the view owner
           table, bt3_tagteam.c; slot 5, and slot 4 beside a human fighter 3, stay the CPU) */
        if (sCtrl[i] >= 0 && sCtrl[i] <= 3 && !Match_SlotMayBeHuman(i)) {
            printf("bt3: match: slot %d cannot be a player yet (no view for fighters 4 / 5): CPU%c", i, 10);
            sCtrl[i] = MATCH_CPU;
        }
    }
    for (i = 2; i < 4; i++) { /* (part 130: a side's members are filled in order: slot 4 / 5 needs slot 2 / 3) */
        if (sCtrl[i] == MATCH_NONE && sCtrl[Match_NextMember(i)] != MATCH_NONE) { /* (part 160: the team table) */
            printf("bt3: match: slot %d has a fighter, so slot %d cannot be empty: CPU%c", Match_NextMember(i), i, 10);
            sCtrl[i] = MATCH_CPU;
            if (sChara[i] < 0) {
                sChara[i] = kDefaultChara[i];
            }
        }
    }
    {   /* (part 162, MV2) the team layout: BT3_TEAMS, else the preset's (1v5 / 1v4); none = the parity rule */
        const char *lay = getenv("BT3_TEAMS");
        if (lay == 0 || lay[0] == 0) {
            lay = k < (int)(sizeof(kPresets) / sizeof(kPresets[0])) ? kPresets[k].teams : 0;
        }
        if (lay != 0) {
            Match_ApplyTeams(lay);
        }
    }
    printf("bt3: match: %s: slot 0 %s %d, slot 1 %s %d, slot 2 %s %d, slot 3 %s %d%c", m,
           sCtrl[0] == MATCH_CPU ? "cpu" : sCtrl[0] == MATCH_NONE ? "none" : sCtrl[0] == 0 ? "p1" : sCtrl[0] == 1 ? "p2" : sCtrl[0] == 2 ? "p3" : "p4", sChara[0],
           sCtrl[1] == MATCH_CPU ? "cpu" : sCtrl[1] == MATCH_NONE ? "none" : sCtrl[1] == 0 ? "p1" : sCtrl[1] == 1 ? "p2" : sCtrl[1] == 2 ? "p3" : "p4", sChara[1],
           sCtrl[2] == MATCH_CPU ? "cpu" : sCtrl[2] == MATCH_NONE ? "none" : sCtrl[2] == 0 ? "p1" : sCtrl[2] == 1 ? "p2" : sCtrl[2] == 2 ? "p3" : "p4", sChara[2],
           sCtrl[3] == MATCH_CPU ? "cpu" : sCtrl[3] == MATCH_NONE ? "none" : sCtrl[3] == 0 ? "p1" : sCtrl[3] == 1 ? "p2" : sCtrl[3] == 2 ? "p3" : "p4", sChara[3], 10);
    if (sCtrl[4] != MATCH_NONE || sCtrl[5] != MATCH_NONE) { /* (part 129) */
        printf("bt3: match: slot 4 %s %d, slot 5 %s %d (3 vs 3)%c",
               sCtrl[4] == MATCH_CPU ? "cpu" : sCtrl[4] == MATCH_NONE ? "none" : "player", sChara[4],
               sCtrl[5] == MATCH_CPU ? "cpu" : sCtrl[5] == MATCH_NONE ? "none" : "player", sChara[5], 10);
    }
}

/* (part 129, SIX_ACTORS_RECON.md A2) the fighters a match setup asks for: 6 when slot 4 or 5 has a fighter (a 3 vs 3),
   else 4. (part 130) The fight's allocation through Bt3TagTeam_RealFighterCount; Bt3TagTeam_FighterCount (the 4-fighter
   mode switch of the views) stays 4. */
int Bt3Match_FighterCount(void);

/* 1 when the run was started with BT3_MATCH, or while a fight of the Tag Team menu is set up (Bt3Match_SetRuntime;
   Bt3Match_FromEnv tells the two apart). */
int Bt3Match_Active(void) {
    if (!sParsed) {
        Match_Parse();
    }
    return sOn;
}

/* (part 121b) 1 when the run was started with BT3_MATCH (the tests' fight straight from the start, the game ending when it
   is left), not for a fight of the Tag Team menu set up at run time: the menus decide on it each time they are entered
   (port/src/headless.c). p121 asked Bt3Match_Active there: once a Tag Team menu fight was over, every way back to the
   menus but "Fight again" was taken for a BT3_MATCH start and set up a battle of characters -1 (the crash after "Return
   to Character Select", a bad resource relocated in Res_RelocateOffsets). */
static int sRuntime; /* (a fight of the Tag Team menu: Bt3Match_SetRuntime, below) */

int Bt3Match_FromEnv(void) {
    return Bt3Match_Active() && !sRuntime;
}

/* 1 when slot f (0..3) has a fighter. */
int Bt3Match_Present(int f) {
    return Bt3Match_Active() && f >= 0 && f < TT_FIGHTER_MAX && sCtrl[f] != MATCH_NONE;
}

/* The game's pad (0..3: part 122 reads controllers 3 / 4 too) a slot's human plays on, -1 for a CPU or no fighter. */
int Bt3Match_Pad(int f) {
    if (!Bt3Match_Active() || f < 0 || f >= TT_FIGHTER_MAX) {
        return -1;
    }
    return sCtrl[f] >= 0 && sCtrl[f] <= 3 ? sCtrl[f] : -1;
}

/* 1 when slot f asks for a human (controllers 1..4, even 3 / 4 that the CPU plays today): such a slot has a view on
   screen (bt3_tagteam.c Bt3TagTeam_BuildLayout). */
int Bt3Match_IsHuman(int f) {
    return Bt3Match_Active() && f >= 0 && f < TT_FIGHTER_MAX && sCtrl[f] >= 0 && sCtrl[f] <= 3;
}

/* 1 when slot f is a CPU that must get no input (testing, BT3_MATCH_AI=0 / ":noai"): it stands still, alive, can be hit
   and grabbed, never moves, attacks or guards (btl_ai_mgr.c skips its AI). */
int Bt3Match_NoAi(int f) {
    {   /* (part 113, testing) BT3_TEST_AI_AT=<fight frame> BT3_TEST_AI_WHO=<fighter mask>: from that frame on those ":noai"
           CPUs get their AI (a struggle set up by the test hooks, then fought by the game's AI) */
        extern int BtlChar_GetFrame(void);
        static int at = -2, who;
        if (at == -2) {
            at = getenv("BT3_TEST_AI_AT") != NULL ? atoi(getenv("BT3_TEST_AI_AT")) : -1;
            who = getenv("BT3_TEST_AI_WHO") != NULL ? atoi(getenv("BT3_TEST_AI_WHO")) : 0;
        }
        if (at >= 0 && f >= 0 && f < TT_FIGHTER_MAX && ((who >> f) & 1) && BtlChar_GetFrame() >= at) {
            return 0;
        }
    }
    return Bt3Match_Active() && f >= 0 && f < TT_FIGHTER_MAX && sNoAi[f] && Bt3Match_Pad(f) < 0;
}

/* (part 121) the game's Tag Team menu (src/menu/port_ttmenu.c, menu_e_b.c): the fight it sets up is the match setup's,
   set at run time once the team select is done: each slot's controller (the pad's NUMBER 0..3, 9 the CPU with its AI,
   -1 no fighter), the partners' characters (slots 2 / 3: what the team select chose as its sides' second members) and
   the Battle Settings' CPU level. Cleared when the menus set up the next screen (the main menu, the duel menu, the team
   select), so a later fight from the game's own menus is the game's. Never with BT3_MATCH (the tests' setup wins) nor
   online. Not game state: it is fixed for the whole fight, as BT3_MATCH's is (set in the menus, before it). */
extern void Bt3TagTeam_PortMatchChanged(void); /* bt3_tagteam.c */
static int sRuntimeLevel = 2;
/* (part 163, MV3) the Tag Team menu's team layout (1P VS COM, team B of 4 / 5: Bt3Match_SetRuntimeTeams), as sTeam is for
   BT3_TEAMS; off (the parity rule) for every other fight of the menu */
static signed char sRuntimeTeam[TT_FIGHTER_MAX];
static int sRuntimeTeamsOn;

void Bt3Match_SetRuntime(const int *ctrl, const int *chara, const int *costume, int level) {
    extern int Port_NetSession(void), Port_NetMeshCopies(void);
    int i;
    if (!sParsed) {
        Match_Parse();
    }
    if ((sOn && !sRuntime) || (Port_NetSession() && !Port_NetMeshCopies())) { /* (part 277: a session of 4 sets its 2 vs 2 here) */
        return;
    }
    /* (part 139) six slots (ctrl / chara / costume of fighters 0..5; the 3 vs 3's members 2 = slots 4 / 5). Slots 4 / 5
       are the COM whatever is asked (a human there needs parts D1 / E1), and a slot 4 / 5 with a fighter makes slot
       2 / 3 have one (a side's members are filled in order), as BT3_SLOT4 / 5 do (Match_Parse). */
    for (i = 0; i < TT_FIGHTER_MAX; i++) {
        sCtrl[i] = ctrl[i] == 9 ? MATCH_CPU : ctrl[i] < 0 ? MATCH_NONE : ctrl[i];
        sChara[i] = chara[i];
        sCostume[i] = costume[i];
        sNoAi[i] = 0;
    }
    for (i = 4; i < TT_FIGHTER_MAX; i++) { /* (part 145: slot 4's human kept when it may own a view; else the COM) */
        if (sCtrl[i] != MATCH_NONE && !(sCtrl[i] >= 0 && sCtrl[i] <= 3 && Match_SlotMayBeHuman(i))) {
            sCtrl[i] = MATCH_CPU;
        }
    }
    for (i = 2; i < 4; i++) {
        if (sCtrl[i] == MATCH_NONE && sCtrl[Match_NextMember(i)] != MATCH_NONE) { /* (part 160: the team table) */
            sCtrl[i] = MATCH_CPU;
            if (sChara[i] < 0) {
                sChara[i] = kDefaultChara[i];
            }
        }
    }
    sRuntimeLevel = level;
    sRuntimeTeamsOn = 0; /* (part 163: the parity rule unless Bt3Match_SetRuntimeTeams follows) */
    sOn = 1;
    sRuntime = 1;
    Bt3TagTeam_PortMatchChanged();
    printf("bt3: match: Tag Team menu: slot 0 %d, slot 1 %d, slot 2 %d (chara %d), slot 3 %d (chara %d), CPU level %d"
           " (pad number, 9 CPU, -1 none)%c", ctrl[0], ctrl[1], ctrl[2], chara[2], ctrl[3], chara[3], level, 10);
    if (sCtrl[4] != MATCH_NONE || sCtrl[5] != MATCH_NONE) {
        printf("bt3: match: Tag Team menu: slot 4 %d (chara %d), slot 5 %d (chara %d) (3 vs 3)%c",
               sCtrl[4] == MATCH_CPU ? 9 : sCtrl[4] >= 0 ? sCtrl[4] : -1, /* (part 145: a human's pad) */
               sChara[4], sCtrl[5] == MATCH_CPU ? 9 : -1, sChara[5], 10);
    }
}

/* (part 163, MV3 of MANY_VS_ONE_RECON.md) The Tag Team menu's 1P VS COM with team B of 4 / 5 (src/menu/port_ttmenu.c
   PortTt_TeamBattle), right after Bt3Match_SetRuntime: each slot's team (0 A, 1 B, -1 no fighter), team B's members 3 / 4
   on team A's free slots 2 / 4. The same rules as BT3_TEAMS (Match_ApplyTeams): slot 0 leads team A, slot 1 team B, each
   team fills its own slots in order, only team B takes slots of the other parity and only after its own 1, 3, 5; every
   slot but 0 is the COM (the menu keeps team B at 3 while team A has a second human). Refused (log line): the parity
   rule stays. The fight's team table is built from it (bt3_tagteam.c Bt3TagTeam_BuildTeams, Bt3Match_TeamOf). */
void Bt3Match_SetRuntimeTeams(const int *team) {
    extern int Port_NetSession(void), Port_NetMeshCopies(void);
    int i, s, t, gap, borrowed = 0;
    const char *why = 0;
    if (!sRuntime || (Port_NetSession() && !Port_NetMeshCopies())) {
        return;
    }
    for (i = 0; i < TT_FIGHTER_MAX; i++) {
        if ((sCtrl[i] == MATCH_NONE) != (team[i] < 0) || team[i] > 1) {
            why = "a slot's team and fighter disagree";
        }
    }
    if (why == 0 && (team[0] != 0 || team[1] != 1)) {
        why = "slot 0 leads team A and slot 1 team B";
    }
    for (t = 0; t < 2 && why == 0; t++) {
        for (s = t, gap = 0; s < TT_FIGHTER_MAX; s += 2) {
            if (team[s] == t) {
                if (gap) {
                    why = "a team fills its own slots in order (A: 0, 2, 4; B: 1, 3, 5)";
                }
            } else {
                gap = 1;
            }
        }
    }
    for (s = 0; s < TT_FIGHTER_MAX && why == 0; s++) {
        if (team[s] >= 0 && team[s] != s % 2) {
            borrowed++;
            if (team[s] == 0) {
                why = "only team B takes slots of the other parity";
            } else if (team[1] != 1 || team[3] != 1 || team[5] != 1) {
                why = "team B takes slots 2 / 4 only after its own 1, 3 and 5";
            }
        }
    }
    if (why != 0 || borrowed == 0) {
        printf("bt3: match: Tag Team menu: team layout refused: %s; the parity rule stays%c", why != 0 ? why : "no slot borrowed", 10);
        return;
    }
    for (i = 0; i < TT_FIGHTER_MAX; i++) {
        sRuntimeTeam[i] = (signed char)(team[i] >= 0 ? team[i] : i % 2);
        if (i != 0 && sCtrl[i] >= 0 && sCtrl[i] <= 3) {
            printf("bt3: match: slot %d cannot be a player with this team layout (only slot 0): CPU%c", i, 10);
            sCtrl[i] = MATCH_CPU;
        }
    }
    sRuntimeTeamsOn = 1;
    Bt3TagTeam_PortMatchChanged();
    printf("bt3: match: Tag Team menu: team layout");
    for (i = 0; i < TT_FIGHTER_MAX; i++) {
        printf(" %c", team[i] < 0 ? '-' : team[i] ? 'B' : 'A');
    }
    printf(" (team B takes slots of the other parity): slot 2 %d (chara %d), slot 4 %d (chara %d)%c",
           sCtrl[2] == MATCH_CPU ? 9 : sCtrl[2] == MATCH_NONE ? -1 : sCtrl[2], sChara[2],
           sCtrl[4] == MATCH_CPU ? 9 : sCtrl[4] == MATCH_NONE ? -1 : sCtrl[4], sChara[4], 10);
}

void Bt3Match_ClearRuntime(void) {
    if (sRuntime) {
        sRuntime = 0;
        sOn = 0;
        sRuntimeLevel = 2;
        sRuntimeTeamsOn = 0; /* (part 163) */
        Bt3TagTeam_PortMatchChanged();
        /* (part 163) the team table back to the parity rule for the menus (the team select reads it: a 1 vs 5 of the menu
           left an uneven table behind; the next fight builds its own in BattleSetup_FinishEx) */
        Bt3TagTeam_BuildTeams();
    }
}

/* (part 125) The free-for-all: every fighter on its own (bt3_tagteam.c Bt3TagTeam_Foes), last one standing wins. Set by
   the Tag Team menu's free-for-all rows right after Bt3Match_SetRuntime (cleared with it); BT3_MATCH_FFA=1 (testing) with
   BT3_MATCH. Fixed for the whole fight. */
static int sRuntimeFfa;

void Bt3Match_SetRuntimeFfa(int on) {
    sRuntimeFfa = on != 0;
    printf("bt3: match: free-for-all %s%c", sRuntimeFfa ? "on" : "off", 10);
}

int Bt3Match_Ffa(void) {
    static int env = -1;
    if (!Bt3Match_Active()) {
        return 0;
    }
    if (sRuntime) {
        return sRuntimeFfa;
    }
    if (env < 0) {
        env = getenv("BT3_MATCH_FFA") != 0 && atoi(getenv("BT3_MATCH_FFA")) != 0;
    }
    return env;
}

/* The CPU level setting (0..4) of the partners the battle setup adds (BattleSetup_FinishEx): the Battle Settings' with
   the Tag Team menu's fight, else 2 as before. */
int Bt3Match_CpuSetting(void) {
    if (!sRuntime && sTeamsOn && getenv("BT3_MATCH_CPU") != 0) { /* (part 162, the user's decision Q13: one CPU level for
        every CPU of a many-vs-one, the leader's BT3_MATCH_CPU, view_b_c.c Demo_PortSetupMatch; other fights unchanged) */
        int l = atoi(getenv("BT3_MATCH_CPU"));
        return l < 0 ? 0 : l > 4 ? 4 : l;
    }
    return sRuntime ? sRuntimeLevel : 2;
}

/* (part 162, MV2) Slot f's team in a team layout other than the parity rule (Match_ApplyTeams), -1 without one (every
   other fight). (part 163, MV3) The Tag Team menu's fights: its layout (Bt3Match_SetRuntimeTeams), else -1. */
int Bt3Match_TeamOf(int f) {
    if (Bt3Match_Active() && sRuntime) {
        return sRuntimeTeamsOn && f >= 0 && f < TT_FIGHTER_MAX ? sRuntimeTeam[f] : -1;
    }
    return Bt3Match_Active() && !sRuntime && sTeamsOn && f >= 0 && f < TT_FIGHTER_MAX ? sTeam[f] : -1;
}

int Bt3Match_Chara(int f) {
    return Bt3Match_Active() && f >= 0 && f < TT_FIGHTER_MAX ? sChara[f] : -1;
}

int Bt3Match_Costume(int f) {
    return Bt3Match_Active() && f >= 0 && f < TT_FIGHTER_MAX && sCostume[f] > 0 ? sCostume[f] : 0;
}

int Bt3Match_FighterCount(void) {
    return Bt3Match_Present(4) || Bt3Match_Present(5) ? 6 : 4;
}

/* (part 141, testing) BT3_TEST_ZITEM<f>=id,id,... (1-based item ids, up to 8): the Z Items the Tag Team menu's team select
   gives fighter f's member, as if its item plate held them (src/menu/menu_e_b.c), so a save without item sets can test
   the Z Items of fighters 2..5. Writes 8 ids to out (unused 0) and returns how many were given, -1 when the variable is
   not set (out untouched). Host code: the game cannot read a host string. */
int Bt3Match_TestItems(int f, unsigned short *out) {
    char key[16] = "BT3_TEST_ZITEM0";
    const char *v;
    char *e;
    int k;
    if (f < 0 || f > 9) {
        return -1;
    }
    key[14] = (char)('0' + f);
    v = getenv(key);
    if (v == 0) {
        return -1;
    }
    for (k = 0; k < 8; k++) {
        out[k] = 0;
    }
    for (k = 0; k < 8 && *v; k++) {
        long id = strtol(v, &e, 10);
        if (e == v) {
            break;
        }
        out[k] = (unsigned short)id;
        v = *e == ',' ? e + 1 : e;
    }
    return k;
}

/* (part 188, Lab savestates anywhere: tagteam_pc_port/TAS_SAVESTATES_RECON.md section 13) The match setup is not the
   game's state (it is set by the Tag Team menu at a fight's start, or by BT3_MATCH once), but a fight goes by it. A Lab
   slot keeps a copy of it next to the game's state and a load puts the copy back, so a slot of a fight set up otherwise
   (other fighters, teams, CPU level) or taken in the menus loads anywhere and goes on as it was saved. Nothing is called
   back (Bt3TagTeam_PortMatchChanged): what bt3_tagteam.c built from the setup is the game's state, restored with it. */
typedef struct {
    int parsed, on, ctrl[TT_FIGHTER_MAX], chara[TT_FIGHTER_MAX], costume[TT_FIGHTER_MAX], noAi[TT_FIGHTER_MAX];
    int charaSet[TT_FIGHTER_MAX], teamsOn, runtime, runtimeLevel, runtimeTeamsOn, runtimeFfa;
    signed char team[TT_FIGHTER_MAX], runtimeTeam[TT_FIGHTER_MAX];
} MatchLab;

int Bt3Match_LabSize(void) {
    return (int)sizeof(MatchLab);
}

void Bt3Match_LabSave(void *out) {
    MatchLab *m = (MatchLab *)out;
    int i;
    m->parsed = sParsed;
    m->on = sOn;
    m->teamsOn = sTeamsOn;
    m->runtime = sRuntime;
    m->runtimeLevel = sRuntimeLevel;
    m->runtimeTeamsOn = sRuntimeTeamsOn;
    m->runtimeFfa = sRuntimeFfa;
    for (i = 0; i < TT_FIGHTER_MAX; i++) {
        m->ctrl[i] = sCtrl[i];
        m->chara[i] = sChara[i];
        m->costume[i] = sCostume[i];
        m->noAi[i] = sNoAi[i];
        m->charaSet[i] = sCharaSet[i];
        m->team[i] = sTeam[i];
        m->runtimeTeam[i] = sRuntimeTeam[i];
    }
}

void Bt3Match_LabLoad(const void *in) {
    const MatchLab *m = (const MatchLab *)in;
    int i;
    sParsed = m->parsed;
    sOn = m->on;
    sTeamsOn = m->teamsOn;
    sRuntime = m->runtime;
    sRuntimeLevel = m->runtimeLevel;
    sRuntimeTeamsOn = m->runtimeTeamsOn;
    sRuntimeFfa = m->runtimeFfa;
    for (i = 0; i < TT_FIGHTER_MAX; i++) {
        sCtrl[i] = m->ctrl[i];
        sChara[i] = m->chara[i];
        sCostume[i] = m->costume[i];
        sNoAi[i] = m->noAi[i];
        sCharaSet[i] = m->charaSet[i];
        sTeam[i] = m->team[i];
        sRuntimeTeam[i] = m->runtimeTeam[i];
    }
}

/* (part botcrash16) An online session of 4 (a player's or a spectator's, gs/net.c) sets ITS 2 vs 2 here when its fight is
   set up (Bt3Match_SetRuntime), and when the session ends the game's state goes back to the menu's (state.c
   Port_SessionReturn) but this match setup is host memory: it stayed. Every later fight that is not set up through a screen
   that clears it (the team select, the Tag Team menu, the replay menu, Training) was then a Tag Team fight of the
   session's four slots: in the video launcher's bots (no menu input, on the title screen) the attract demo, a 1 vs 1 whose
   fighter 2 was never set up, read by the HUD (Hud_PreUpdate -> Bt3TagTeam_GetOpponent -> BtlChar_IsDead): access
   violation, the three bots at once. The setup as it was is kept when a session begins and put back when it ends, as the
   rest of the game's state is. BT3_TEST_SESSION_MATCH_OLD=1 (testing): not put back, the old way, to compare. */
static MatchLab sSessionKept;
static int sSessionKeptOn;

void Bt3Match_SessionKeep(void) {
    Bt3Match_LabSave(&sSessionKept);
    sSessionKeptOn = 1;
}

void Bt3Match_SessionBack(void) {
    int wasOn = sOn;
    if (!sSessionKeptOn) {
        return;
    }
    sSessionKeptOn = 0;
    if (getenv("BT3_TEST_SESSION_MATCH_OLD") != 0) {
        printf("bt3: match: the session is over: its match setup is left as it is (BT3_TEST_SESSION_MATCH_OLD; Tag Team fight %s)%c",
               sOn ? "on" : "off", 10);
        return;
    }
    Bt3Match_LabLoad(&sSessionKept);
    Bt3TagTeam_PortMatchChanged();
    {   /* (the team table from the setup again, as Bt3Match_ClearRuntime does; the menu's own state put back right after
           by state.c overwrites it with the one it kept, built from this same setup) */
        extern void Bt3TagTeam_BuildTeams(void);
        Bt3TagTeam_BuildTeams();
    }
    printf("bt3: match: the session is over: the match setup is the one before it again (Tag Team fight %s, was %s)%c",
           sOn ? "on" : "off", wasOn ? "on" : "off", 10);
}

/* (part botcrash16, testing) BT3_TEST_STALE_MATCH=1: once, on the menus' first entry (headless.c), what a session of 4 does
   to the match setup -- kept as the session begins, its 2 vs 2 set as its fight is set up (the values of the video
   launcher's session: pads 0..3, partners 39 / 22, CPU level 2), the session's end -- without a network. Then the menus run
   as usual: with no input the title screen's attract demo comes after its idle time. */
static void Match_TestStaleNow(const char *when) {
    static const int ctrl[TT_FIGHTER_MAX] = {0, 1, 2, 3, -1, -1};
    static const int chara[TT_FIGHTER_MAX] = {0, 16, 39, 22, -1, -1};
    static const int costume[TT_FIGHTER_MAX] = {0, 0, 0, 0, 0, 0};
    printf("bt3: match: test: a session of 4 sets its 2 vs 2 and ends, %s (BT3_TEST_STALE_MATCH)%c", when, 10);
    Bt3Match_SetRuntime(ctrl, chara, costume, 2);
    Bt3Match_SessionBack();
}

/* BT3_TEST_STALE_MATCH=late: the session is kept on the menus' first entry as well, but its 2 vs 2 and its end come
   BT3_TEST_STALE_MATCH_DELAY (600) blanks after the attract demo was set up (Bt3Match_TestDemoBegan, menu_a_c.c): the
   menu's state that a session's end puts back can be a fight the game had already built without Tag Team (the bots'
   attract demo, a 1 vs 1 of 2 fighter records); with the setup left on, that same fight goes on as a Tag Team one. */
static int sTestLate, sTestLateAt = -1;
void Bt3Match_TestStaleSession(void) {
    static int done;
    const char *v = getenv("BT3_TEST_STALE_MATCH");
    if (done || v == 0) {
        return;
    }
    done = 1;
    Bt3Match_SessionKeep(); /* (a session of 4 begins) */
    if (v[0] == 'l') {
        sTestLate = 1;
        printf("bt3: match: test: a session of 4 begins; its fight and end come during the attract demo (BT3_TEST_STALE_MATCH=late)%c", 10);
        return;
    }
    Match_TestStaleNow("on the menus' first entry");
}

void Bt3Match_TestDemoBegan(void) {
    if (sTestLate && sTestLateAt < 0) {
        sTestLateAt = getenv("BT3_TEST_STALE_MATCH_DELAY") != 0 ? (int)strtol(getenv("BT3_TEST_STALE_MATCH_DELAY"), 0, 10) : 600;
    }
}

/* Once a blank (state.c Port_SessionPoll). */
void Bt3Match_TestStaleTick(void) {
    if (sTestLate && sTestLateAt >= 0 && sTestLateAt-- == 0) {
        sTestLate = 0;
        Match_TestStaleNow("during the attract demo");
    }
}
