/* Phase 1, sub-step 1 (PHASE1_PLAN.md): the Tag Team mode flag. Scaffolding only, see bt3_tagteam.h
 * for what this is and deliberately is not yet. */
#include "bt3_tagteam.h"

extern int Port_Setting(const char *name, int def); /* plat_settings.c */

extern int Bt3Match_Active(void), Bt3Match_Present(int f), Bt3Match_Chara(int f), Bt3Match_Costume(int f); /* bt3_match.c */

/* (part modos14, the owner 2026-12-04: "Cualquier otro modo que no sea tag team debe estar en modo normal, 1v1 y con la
   posibilidad de cambio con L2 + R3") A Tag Team fight is one the match setup describes: the Tag Team menu's, the Lab's,
   a Tag Team replay's, an online session of 4 (Bt3Match_SetRuntime) or BT3_MATCH (testing). The old "tagteam" setting
   (phase 1: EVERY fight of the game's own menus in Tag Team mode, partners = the side's roster member 1 or the
   tagteam_pN_char2 hook) is now a TEST switch only: it counts only in a test run (BT3_DEMO, BT3_SYNCTEST,
   BT3_NET_SCRIPT or BT3_TAGTEAM_SETTING=1 in the environment: the regression's smoke / ref_on checks and the old
   2-copy scripts, unchanged). The friends' package wrote tagteam=1 into the player's settings (bt3_settings.default.txt):
   every Story / Ultimate Battle / Duel / Training fight became a 4-fighter fight; in a 1 vs 1 fighters 2 / 3 shared
   their leaders' objects (battle_work.c) and each object was updated and driven by two AI controllers every frame: the
   engine at double speed, the AI stuck repeating its animations, the CPU's cinematics in its hidden view, and a team
   (Story, Duel "teams") on the field two at a time. Read every call (the Lab's settings can change it at run time); the
   environment once. */
static int TagTeam_SettingCounts(void) {
    extern char *getenv(const char *name);
    static int test = -1;
    if (test < 0) {
        test = getenv("BT3_DEMO") != 0 || getenv("BT3_SYNCTEST") != 0 || getenv("BT3_NET_SCRIPT") != 0 ||
               getenv("BT3_TAGTEAM_SETTING") != 0;
    }
    return test && Port_Setting("tagteam", 0) != 0;
}

int Bt3TagTeam_Enabled(void) {
    return Bt3Match_Active() || TagTeam_SettingCounts(); /* (BT3_MATCH, testing: always a Tag Team fight) */
}

/* The match setup (BT3_MATCH, bt3_match.c, MATCH_SETUP_MODES.md): fighter f's slot has no fighter (a side of one in a
   2 vs 1 / 1 vs 2). Only fighters 2 / 3 can be absent; such a fighter has no pair on its side (Bt3TagTeam_HasPair 0), so
   its record still shares its leader's object (as before 6b) but it is left inert: never reset or updated
   (btl_char_mgr.c), out of every fighter-against-fighter test (btl_char_hit.c, eft_det_a.c) and of the AI (btl_ai_mgr.c),
   knocked out from the start (its health is the cleared record's 0: no target, never counted for its team) and without
   a view (the screen layouts below). Always 0 without the match setup: every other fight is unchanged. */
int Bt3TagTeam_Absent(int f) {
    return f >= 2 && f < TT_FIGHTER_MAX && Bt3Match_Active() && !Bt3Match_Present(f); /* (part 130: 4 / 5 too) */
}

int Bt3TagTeam_FighterCount(void) {
    return Bt3TagTeam_Enabled() ? 4 : 2;
}

/* (part 130, SIX_ACTORS_RECON.md A2) The fighters the fight really has: 6 in a 3 vs 3 of the match setup (slot 4 or 5
   with a fighter), else Bt3TagTeam_FighterCount(). Used ONLY to allocate the fighters (battle.c BtlChar_AllocAll) and by
   the pieces that load / serve fighters 4 / 5 (models, sound banks, AI work, effect pools); everything else asks
   BtlChar_GetCount(). Bt3TagTeam_FighterCount() stays 4: it is the "4-fighter mode" switch of the views, cameras and HUD
   (views stay 4: a view is not a fighter). Fixed for the run, as the match setup is. */
int Bt3TagTeam_RealFighterCount(void) {
    extern int Bt3Match_FighterCount(void);
    if (Bt3TagTeam_Enabled() && Bt3Match_Active() && Bt3Match_FighterCount() > 4) {
        return Bt3Match_FighterCount() < TT_FIGHTER_MAX ? Bt3Match_FighterCount() : TT_FIGHTER_MAX;
    }
    return Bt3TagTeam_FighterCount();
}

/* (part 130) The trace flag of the 3 vs 3's bound guards (BT3_TRACE_SIX): a guard that refuses an index logs it. */
int Bt3TagTeam_TraceSix(void) {
    extern char *getenv(const char *name);
    static int on = -1;
    if (on < 0) {
        on = getenv("BT3_TRACE_SIX") != 0;
    }
    return on;
}

/* (part 125) The free-for-all of the Tag Team menu (bt3_match.c Bt3Match_Ffa): no teams. As the ISO mod's G_FFA
   (patches 194..215): every pair of fighters is hostile (the 7 "same side" tests of hits, effects, clashes, targeting,
   retargeting and blinding become "a different fighter"), the fight ends when one fighter is left standing (the side
   of that fighter wins; none standing: the game's own double knock-out), revive / fusion / assists / the lone fighter's
   buffs are off (patches 209 / 210), and the winner's pose is the survivor's (patch 215). */
int Bt3TagTeam_Ffa(void) {
    extern int Bt3Match_Ffa(void);
    return Bt3TagTeam_Enabled() && Bt3Match_Ffa();
}

/* (part 160, MV1 of MANY_VS_ONE_RECON.md) THE TEAM TABLE: for each fighter f, its team T (who is an enemy, who is a
   teammate), its side S (the game's own chr->side: start place, side settings, events, results, the side's roster) and
   its member M (which roster entry of side S it plays). Until part 160 these were the slot's parity everywhere (T = S =
   f % 2, M = f / 2); now every place that derives them asks the table. Built once from the match setup
   (Bt3TagTeam_BuildTeams, BattleSetup_FinishEx) and fixed for the whole fight: the same on every copy, in every rewound
   frame and in a replay, so it needs no saved state of its own. Today the match setup has no team choice, so the table
   is the identity of the parity rule for every fight that can exist (MV2 adds the 1 vs 5 / N vs M tables). Outside
   0..TT_FIGHTER_MAX - 1 the accessors give the old formulas (f % 2, f & 1, f / 2), so every caller computes exactly the
   value it computed before, even for an index no fighter has. */
static signed char sTtTeam[TT_FIGHTER_MAX] = {0, 1, 0, 1, 0, 1};
static signed char sTtSide[TT_FIGHTER_MAX] = {0, 1, 0, 1, 0, 1};
static signed char sTtMember[TT_FIGHTER_MAX] = {0, 0, 1, 1, 2, 2};
/* (part 162, MV2) 1 when the table is not the parity rule's (a team takes slots of the other parity: BT3_MATCH=1v5 /
   1v4 / BT3_TEAMS, bt3_match.c Match_ApplyTeams), and each team's fighters (members 0..n-1). 0 / 3 / 3 for the parity
   rule. Built with the table, fixed for the fight. */
static int sTtUneven;
static int sTtSize[2] = {3, 3};

void Bt3TagTeam_BuildTeams(void) {
    extern int Bt3Match_TeamOf(int f);
    int f, t, n;
    sTtUneven = 0;
    sTtSize[0] = sTtSize[1] = 3;
    for (f = 0; f < TT_FIGHTER_MAX; f++) { /* (the parity layout: team A = 0, 2, 4, team B = 1, 3, 5, leaders 0 / 1) */
        sTtTeam[f] = (signed char)(f % 2);
        sTtSide[f] = (signed char)(f % 2);
        sTtMember[f] = (signed char)(f / 2);
    }
    if (!Bt3TagTeam_Enabled() || Bt3TagTeam_Ffa() || Bt3Match_TeamOf(0) < 0) {
        return;
    }
    /* (part 162) a team layout of the match setup: team = side = the slot's team; members: the team's own-parity slots
       first, in slot order (they keep the members the parity rule gives them), then the slots it takes from the other
       parity, in slot order (members 3 / 4 of team B: fighters 2 / 4). A slot without a fighter keeps the parity values:
       Match_ApplyTeams lets only team B borrow, after its own three, so such a slot is one of team A's past A's last member
       (Bt3TagTeam_HasMember 0 for it, as in a 2 vs 3 of the parity rule). */
    sTtUneven = 1;
    for (t = 0; t < 2; t++) {
        n = 0;
        for (f = t; f < TT_FIGHTER_MAX; f += 2) {
            if (Bt3Match_Present(f) && Bt3Match_TeamOf(f) == t) {
                sTtMember[f] = (signed char)n++;
            }
        }
        for (f = 1 - t; f < TT_FIGHTER_MAX; f += 2) {
            if (Bt3Match_Present(f) && Bt3Match_TeamOf(f) == t) {
                sTtTeam[f] = (signed char)t;
                sTtSide[f] = (signed char)t;
                sTtMember[f] = (signed char)n++;
            }
        }
        sTtSize[t] = n;
    }
    {
        extern int printf(const char *, ...);
        printf("bt3: teams: uneven table:");
        for (f = 0; f < TT_FIGHTER_MAX; f++) {
            printf(" %d=%c%d%s", f, sTtTeam[f] ? 'B' : 'A', (int)sTtMember[f], Bt3TagTeam_Absent(f) ? "(none)" : "");
        }
        printf(" (team A %d, team B %d)%c", sTtSize[0], sTtSize[1], 10);
    }
}

/* (part 162) 1 with a team table other than the parity rule's (MV2: 1 vs 5 / 1 vs 4 / BT3_TEAMS). */
int Bt3TagTeam_Uneven(void) {
    return sTtUneven;
}

/* (part 162) How many fighters team t has (its members), with an uneven table; 3 otherwise (the old cap). */
int Bt3TagTeam_TeamSize(int t) {
    return t >= 0 && t < 2 ? sTtSize[t] : 0;
}

/* (part 162, MV2) The clash slots (btl_char_flag_clash.c ClashPair / ClashSlotCount): with the parity rule slot s is
   anchored on member s of team A (fighters 0 / 2 / 4) and there are parityCount slots, as before. With an uneven table
   the anchors are the members of the SMALLER team (team A when equal) and there is one slot per such member (at most 3):
   every clash has one fighter of each team, so each fighter of the smaller team is in at most one of them and no two
   slots can hold the same pair (in a 1 vs 5 one slot, anchored on the human, whose clashes are every clash there is). */
int Bt3TagTeam_ClashAnchor(int slot) {
    if (!sTtUneven) {
        return Bt3TagTeam_FighterAt(0, slot);
    }
    return Bt3TagTeam_FighterAt(sTtSize[0] <= sTtSize[1] ? 0 : 1, slot);
}

int Bt3TagTeam_ClashSlots(int parityCount) {
    int n;
    if (!sTtUneven) {
        return parityCount;
    }
    n = sTtSize[0] <= sTtSize[1] ? sTtSize[0] : sTtSize[1];
    return n < 1 ? 1 : n > 3 ? 3 : n;
}

int Bt3TagTeam_Team(int f) {
    return f >= 0 && f < TT_FIGHTER_MAX ? sTtTeam[f] : f % 2;
}

int Bt3TagTeam_Side(int f) {
    return f >= 0 && f < TT_FIGHTER_MAX ? sTtSide[f] : (f & 1);
}

int Bt3TagTeam_Member(int f) {
    return f >= 0 && f < TT_FIGHTER_MAX ? sTtMember[f] : f / 2;
}

/* The fighter that is member m of team t (the first in fighter order); with no such fighter in the table, the parity
   rule's slot t + 2 * m (what the callers computed before part 160). (part 162) With an uneven table, -1 instead: there
   t + 2 * m can be a fighter of the OTHER team (1 vs 5: member 1 of team A would be fighter 2, a CPU of team B). */
int Bt3TagTeam_FighterAt(int t, int m) {
    int f;
    for (f = 0; f < TT_FIGHTER_MAX; f++) {
        if (sTtTeam[f] == t && sTtMember[f] == m && !(sTtUneven && Bt3TagTeam_Absent(f))) {
            return f;
        }
    }
    return sTtUneven ? -1 : t + 2 * m;
}

/* 1 when fighters a and b are enemies: of different teams (the team table), or any two different fighters in the
   free-for-all. Every "same team / other team" test of the port goes through here. */
static int sFfaHurt[TT_FIGHTER_MAX]; /* (part 125: Bt3TagTeam_FfaNoteHurt, below) */

int Bt3TagTeam_Foes(int a, int b) {
    if (Bt3TagTeam_Ffa()) {
        return a != b;
    }
    return Bt3TagTeam_Team(a) != Bt3TagTeam_Team(b);
}

/* Minimal, pointer-opaque externs into the fighter-core files (src/battle/btl_char_flag_opp.c
 * declares the exact same two this way, for the exact same reason: nobody here needs the real
 * BtlFlagChr layout, just to pass the pointer through and ask it a question). */
typedef struct BtlFlagChr BtlFlagChr;
extern BtlFlagChr *BtlChar_Get(int i);
extern int BtlChar_GetCount(void);
extern int BtlChar_IsDead(BtlFlagChr *chr);

/* (part 126) 1 when fighter f has a teammate in the fight: a Tag Team team fight (not the free-for-all), another fighter
   of its team (fighter % 2) present. The partner mini HUD's rule, and its button's: for such a fighter SELECT is the
   mini HUD's (src/battle/btl_input.c BtlInput_BuildRecord leaves it out of the fighter's buttons, so the camera's
   distance preset does not step; hud_a.c reads the press). The match setup is fixed for a fight: the same answer on every
   copy of a match and in every rewound frame. Written for any count of fighters a team (3 vs 3 later). */
int Bt3TagTeam_HasTeammate(int f) {
    int g;
    if (!Bt3TagTeam_Enabled() || Bt3TagTeam_Ffa() || f < 0 || f >= BtlChar_GetCount()) {
        return 0;
    }
    for (g = 0; g < BtlChar_GetCount(); g++) { /* (part 160: the team table) */
        if (g != f && Bt3TagTeam_Team(g) == Bt3TagTeam_Team(f) && !Bt3TagTeam_Absent(g)) {
            return 1;
        }
    }
    return 0;
}

/* (part 134, 3v3 B1, SIX_ACTORS_RECON row 4) The teammates of fighter f: the other fighters of its team (fighter % 2)
   present in the fight (not an absent match slot), in fighter order, into out[] (room for TT_FIGHTER_MAX - 1); returns
   how many. With 2 a side this is exactly the old "teammate = f ^ 2" (when present); with 3 a side fighter 0's are 2
   and 4, fighter 1's 3 and 5, fighter 4's 0 and 2. Team-based also in the free-for-all (whose revive / fusion / assist are
   switched off by their options, bt3_newmech.c): the callers keep their own rules. Knocked-out teammates included (the
   caller filters). The match setup is fixed for a fight: the same on every copy and in every rewound frame. */
int Bt3TagTeam_Teammates(int f, int *out) {
    int g, n = 0;
    if (!Bt3TagTeam_Enabled() || f < 0 || f >= BtlChar_GetCount() || f >= TT_FIGHTER_MAX) {
        return 0;
    }
    for (g = 0; g < BtlChar_GetCount() && g < TT_FIGHTER_MAX; g++) { /* (part 160: the team table) */
        if (g != f && Bt3TagTeam_Team(g) == Bt3TagTeam_Team(f) && !Bt3TagTeam_Absent(g)) {
            out[n++] = g;
        }
    }
    return n;
}

/* (part 134) 1 when fighters a and b are teammates (different fighters of the same team, both present). */
int Bt3TagTeam_IsTeammate(int a, int b) {
    int t[TT_FIGHTER_MAX], n, k;
    n = Bt3TagTeam_Teammates(a, t);
    for (k = 0; k < n; k++) {
        if (t[k] == b) {
            return 1;
        }
    }
    return 0;
}

/* Phase 1, sub-step 6b: a target the player chose (L3, src/battle/btl_input.c), -1 none. Part of the game's state
   (port/tools/make_state.py PORT_STATE: saved and rewound with it). */
static int sTarget[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1};

/* Phase 1, sub-step 6b: a connected sequence (a rush super or a throw that connected): the two fighters' partner in it,
   -1 none, and frames it lasts at least. While a fighter is in a sequence (or in a technique of its own: from the
   moment a power is triggered) its target cannot be changed, and while two fighters are in a connected sequence nobody
   else can hit them. Part of the game's state (PORT_STATE). */
static int sSeqPartner[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1};
static int sSeqHold[TT_FIGHTER_MAX];
/* Frames since fighter i's last connected sequence ended, counted down from 120 (playtest 2026-11-09b A: a thrown
   fighter's camera runs one more cut after the throw, e.g. on landing, which took the full screen). Game state. */
static int sSeqRecent[TT_FIGHTER_MAX];
/* (part 79, P1 of the clash assist, CLASH_AND_FUSION_RECON.md A.3) Who fighter i assists in a connected sequence (a
   clash of its teammate), -1 none: a sequence may have more than its two fighters. Nobody assists yet (always -1 until
   the assist itself, P2): every consumer of the member set below behaves exactly as with the pair. Game state. */
static int sAssistOf[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1};

int Bt3TagTeam_Enabled(void);

/* (part 79, P1) The members of fighter i's connected sequence, one bit per fighter (the pair plus whoever assists either
   of them), 0 when it is in none. */
int Bt3TagTeam_SeqMask(int i) {
    int root, p, m, j;
    if (!Bt3TagTeam_Enabled() || i < 0 || i >= TT_FIGHTER_MAX) {
        return 0;
    }
    root = sAssistOf[i] >= 0 && sAssistOf[i] < TT_FIGHTER_MAX ? sAssistOf[i] : i;
    p = sSeqPartner[root];
    if (p < 0 || p >= TT_FIGHTER_MAX) {
        return 0;
    }
    m = (1 << root) | (1 << p);
    for (j = 0; j < TT_FIGHTER_MAX; j++) { /* (part 130) */
        if (sAssistOf[j] >= 0 && (sAssistOf[j] == root || sAssistOf[j] == p)) {
            m |= 1 << j;
        }
    }
    return m;
}

/* (part 79, P1) 1 when fighter b is another member of fighter a's connected sequence (with the pair alone: b is a's
   partner). */
int Bt3TagTeam_InSeqWith(int a, int b) {
    if (b < 0 || b >= TT_FIGHTER_MAX || a == b) {
        return 0;
    }
    return (Bt3TagTeam_SeqMask(a) >> b) & 1;
}

/* (part 79, P1) Fighter i's assist, -1 none. */
int Bt3TagTeam_AssistOf(int i) {
    if (!Bt3TagTeam_Enabled() || i < 0 || i >= TT_FIGHTER_MAX) {
        return -1;
    }
    return sAssistOf[i];
}

/* (part 80, the clash assist for humans; the logic is btl_char_flag_clash.c BtlClash_PortUpdateAssist and the
   assistant's action btl_char_action.c BtlAct_PortAssist) Per fighter: frames since it joined (0 = the vanish starts),
   the technique slot of the beam power whose firing pose it holds, the enemy it faces, and whether its assist action
   is still to be let go (set while assisting, cleared once it is back to the neutral action). Game state. */
static int sAssistFrame[TT_FIGHTER_MAX], sAssistSlot[TT_FIGHTER_MAX], sAssistEnemy[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1}, sAssistLive[TT_FIGHTER_MAX];
static int sAssistCine[TT_FIGHTER_MAX], sAssistCineHp[TT_FIGHTER_MAX]; /* (part 85: Bt3TagTeam_SetAssistCine below) */

void Bt3TagTeam_StartAssist(int a, int ally, int enemy, int slot) {
    if (!Bt3TagTeam_Enabled() || a < 0 || a >= TT_FIGHTER_MAX || ally < 0 || ally >= TT_FIGHTER_MAX || Bt3TagTeam_Ffa()) { /* (part 125: no allies) */
        return;
    }
    sAssistOf[a] = ally;
    sAssistFrame[a] = 0;
    sAssistSlot[a] = slot;
    sAssistEnemy[a] = enemy;
    sAssistLive[a] = 1;
    if (enemy >= 0 && enemy < TT_FIGHTER_MAX) {
        sTarget[a] = enemy; /* (it faces the ally's clash enemy; its target is locked meanwhile: SeqMask) */
    }
}

void Bt3TagTeam_EndAssist(int a) {
    extern void EftDet_PortAssistCleanup(int f);
    if (a >= 0 && a < TT_FIGHTER_MAX) {
        EftDet_PortAssistCleanup(a); /* (part 87: its beam and effects go, whatever ended it) */
        sAssistOf[a] = -1;
        sAssistCine[a] = 0;
    }
}

int Bt3TagTeam_AssistFrame(int a) {
    return a >= 0 && a < TT_FIGHTER_MAX ? sAssistFrame[a] : 0;
}

void Bt3TagTeam_AssistTick(int a) {
    if (a >= 0 && a < TT_FIGHTER_MAX) {
        sAssistFrame[a]++;
    }
}

int Bt3TagTeam_AssistSlot(int a) {
    return a >= 0 && a < TT_FIGHTER_MAX ? sAssistSlot[a] : 2;
}

int Bt3TagTeam_AssistEnemy(int a) {
    return a >= 0 && a < TT_FIGHTER_MAX ? sAssistEnemy[a] : -1;
}

/* 1 once per assist that is over (sAssistOf cleared by its end or by the sequence's): the assistant goes back to the
   neutral action. */
int Bt3TagTeam_AssistTakeOver(int a) {
    if (a < 0 || a >= TT_FIGHTER_MAX || !sAssistLive[a] || sAssistOf[a] >= 0) {
        return 0;
    }
    sAssistLive[a] = 0;
    sAssistEnemy[a] = -1;
    return 1;
}

/* (part 81) The struggle fighter a assisted is resolved: its assist action is over (its own action runs again: the
   neutral one, or the loss 0x104 for a losing side), but it stays a MEMBER of the pair's sequence until that sequence
   ends -- in the pair's freeze, the torn-clothes stop (BtlChange_PortPairMask) and the shield, as the losing fighter
   it fell with (the ISO's 173-175 lesson: an assistant dropped from the sequence while its loss cut and level-2
   hit-stop run would stop everyone as a pre-cinematic). */
void Bt3TagTeam_FinishAssist(int a) {
    extern void EftDet_PortAssistCleanup(int f);
    if (a >= 0 && a < TT_FIGHTER_MAX) {
        EftDet_PortAssistCleanup(a); /* (part 87: its beam and effects go at once) */
        sAssistLive[a] = 0;
        sAssistCine[a] = 0; /* (part 85) */
        sAssistEnemy[a] = -1;
    }
}

/* (part 87, replacing part 85's) The struggle fighter a assisted was won by a power that starts a connection cinematic
   (BtlSuper_IsThrow: e.g. Goku (End)'s Genki Dama) and a was the LOSING side's assistant: 2 = it is a second victim of
   the cinematic (still a member of the pair's sequence, its assist over), until the cinematic ends and it takes the
   loser's damage and the loss. 0 none. With the loser's health at the resolution. Game state. */
void Bt3TagTeam_SetAssistCine(int a, int role, int hp) {
    if (a >= 0 && a < TT_FIGHTER_MAX) {
        sAssistCine[a] = role;
        sAssistCineHp[a] = hp;
    }
}

int Bt3TagTeam_AssistCine(int a) {
    return a >= 0 && a < TT_FIGHTER_MAX && sAssistOf[a] >= 0 ? sAssistCine[a] : 0; /* (part 87: 2 = a second victim) */
}

int Bt3TagTeam_AssistCineHp(int a) {
    return a >= 0 && a < TT_FIGHTER_MAX ? sAssistCineHp[a] : 0;
}

/* (part 81) 1 while fighter a's assist action runs (joined, struggle not resolved yet). */
int Bt3TagTeam_AssistActive(int a) {
    return a >= 0 && a < TT_FIGHTER_MAX && sAssistOf[a] >= 0 && sAssistLive[a];
}

/* (part 81) 1 while an assistant of fighter a or b still plays its own part of the clash's end (its loss action
   0x104, a camera cut or cinematic of its own): the pair's sequence does not end before it. */
static int Bt3TagTeam_InOwnSequence(int i); /* (below) */
static int Bt3TagTeam_AssistBusy(int a, int b) {
    extern int BtlAct_GetCurrent(void *chr);
    int j;
    for (j = 0; j < TT_FIGHTER_MAX && j < BtlChar_GetCount(); j++) {
        if (sAssistOf[j] >= 0 && (sAssistOf[j] == a || sAssistOf[j] == b) &&
            (sAssistLive[j] || sAssistCine[j] || Bt3TagTeam_InOwnSequence(j) || BtlAct_GetCurrent(BtlChar_Get(j)) == 0x104)) {
            return 1;
        }
    }
    return 0;
}

/* (part 83, the assist prompt, decision D1) 1 for a fighter that may join its teammate's beam struggle with L3+R3 right
   now (btl_char_flag_clash.c BtlClash_PortUpdateAssist, every frame); the port's overlay (gs/ui.cpp) writes
   "L3 + R3  ASSIST" in its quadrant when it is a human. Written by the game every frame from the game state. */
static int sAssistPrompt[TT_FIGHTER_MAX];

void Bt3TagTeam_SetAssistPrompt(int f, int on) {
    if (f >= 0 && f < TT_FIGHTER_MAX) {
        sAssistPrompt[f] = on;
    }
}

/* 1 when view v shows a human fighter that may join a struggle now (the overlay's question). */
int Bt3TagTeam_AssistPromptView(int v) {
    extern int Bt3Match_Active(void), Bt3Match_Pad(int f);
    extern int Bt3TagTeam_ViewShown(int v), Bt3TagTeam_ViewFighterOwn(int view);
    int f;
    if (!Bt3TagTeam_Enabled() || v < 0 || v >= 4 || !Bt3TagTeam_ViewShown(v)) {
        return 0;
    }
    f = Bt3TagTeam_ViewFighterOwn(v);
    {   /* (part 279, testing) BT3_TEST_ASSIST_PROMPT=<fighter>: that fighter's clash assist prompt shown all the time in the
           fight (its look and place checked with captures: a real clash with an assist is hard to set up); reads only */
        extern char *getenv(const char *);
        extern int atoi(const char *);
        extern void *gBtlChars;
        extern int BtlChar_GetFrame(void);
        if (getenv("BT3_TEST_ASSIST_PROMPT") != NULL && atoi(getenv("BT3_TEST_ASSIST_PROMPT")) == f && gBtlChars != NULL &&
            BtlChar_GetFrame() > 60) {
            return 1;
        }
    }
    if (f < 0 || f >= TT_FIGHTER_MAX || !sAssistPrompt[f]) {
        return 0;
    }
    return Bt3Match_Active() ? Bt3Match_Pad(f) >= 0 : f < 2;
}

/* (part 94, the ally revive) the text the overlay writes in view v's quadrant for a human fighter: the prompt while it
   can revive its teammate, or why its L2 + Down + Circle was refused (*warn 1); NULL none. Reads the game's state only. */
const char *Bt3TagTeam_RevivePromptView(int v, int *warn) {
    extern int Bt3Match_Active(void), Bt3Match_Pad(int f);
    extern int Bt3TagTeam_ViewShown(int v), Bt3TagTeam_ViewFighterOwn(int view);
    extern const char *BtlRevive_PortText(int f, int *warn);
    int f;
    *warn = 0;
    if (!Bt3TagTeam_Enabled() || v < 0 || v >= 4 || !Bt3TagTeam_ViewShown(v)) {
        return 0;
    }
    f = Bt3TagTeam_ViewFighterOwn(v);
    {
        extern int Bt3TagTeam_ViewOwner(int v);
        if (f != Bt3TagTeam_ViewOwner(v)) { /* (part 145: the view's owner; v without the owner table) */
            return 0;
        }
    }
    if (f < 0 || f >= TT_FIGHTER_MAX || !(Bt3Match_Active() ? Bt3Match_Pad(f) >= 0 : f < 2)) {
        return 0; /* (a knocked-out player watching its teammate does not get the teammate's prompt) */
    }
    return BtlRevive_PortText(f, warn);
}

/* (part 99, the overlay's texts: the fusion's countdown and notices, the prompts) where view v is on the screen NOW, in the
   GS coordinates of Bt3TagTeam_ViewRectGs: while one view is drawn full screen in a split screen (a cinematic, a
   transformation, the fusion's dance), only that view, over the whole screen; otherwise its layout's place. 0 when the
   view is not on the screen. Reads the scene's state only. */
int Bt3TagTeam_OverlayRectGs(int v, int *x0, int *y0, int *x1, int *y1) {
    extern int BtlScene_IsSingleView(void), BtlCam_GetPriorityView(void), Port_BattleQuadrants(void);
    extern int Port_NetOwnFighter(void); /* gs/net.c */
    extern int Bt3TagTeam_FighterView(int f);
    int own;
    if (v < 0 || v >= 4 || !Bt3TagTeam_ViewShown(v)) {
        return 0;
    }
    /* (part 274, the user, a real 2-PC session: "el texto de revive esta puesto en la posicion que estaria si estuviera la
       pantalla dividida en 4") a session of 4 copies shows each copy only its own player's view, full screen (battle.c:
       BtlCam_PortViewerDraw, set only while the frame is drawn); the overlay draws later, when the fight's four views are
       back, and placed its texts in that view's quadrant. There: the own fighter's view alone, over the whole screen, as
       the frame showed it; the other three views' texts are not on this copy's screen at all. Drawing only. */
    {   /* (part espect12b) the fighter this copy draws: a spectator's followed one */
        extern int Port_NetDrawFighter(void);
        own = Port_NetDrawFighter();
    }
    if (own >= 0 && Bt3TagTeam_FighterCount() == 4) {
        if (Bt3TagTeam_FighterView(own) != v) {
            return 0;
        }
        *x0 = 0x7000;
        *x1 = 0x9000;
        *y0 = 0x7200;
        *y1 = 0x7200 + 0x1C00;
        return 1;
    }
    if (Port_BattleQuadrants() && BtlScene_IsSingleView()) {
        if (BtlCam_GetPriorityView() != v) {
            return 0;
        }
        *x0 = 0x7000;
        *x1 = 0x9000;
        *y0 = 0x7200;
        *y1 = 0x7200 + 0x1C00;
        return 1;
    }
    Bt3TagTeam_ViewRectGs(v, x0, y0, x1, y1);
    return 1;
}

/* (part 100, src/battle/btl_ai_*.c AI_OPP) the object the AI of the fighter of object objId takes as its opponent: the
   object of that fighter's own target (Bt3TagTeam_GetOpponent: its chosen target alive, else the same-slot enemy, else
   the other), not objId ^ 1 (the 1 vs 1 original: with four fighters, after a knock-out or a fusion, that could be a
   hidden fighter with no health while the AI's sight and distance followed the real target). Tag Team off: objId ^ 1. */
int BtlAi_PortOpp(int objId) {
    int f;
    if (!Bt3TagTeam_Enabled()) {
        return objId ^ 1;
    }
    f = Bt3TagTeam_FighterOfObj(objId);
    if (f < 0 || f >= TT_FIGHTER_MAX) {
        return objId ^ 1;
    }
    return Bt3TagTeam_GetRealObjId(Bt3TagTeam_GetOpponent(f));
}

/* (part 102, src/battle/btl_ai_act.c AI_OPP_IDX) the index of the AI controller (gBtlAi->side[], one per fighter) of the
   opponent BtlAi_PortOpp gives: that object's fighter. Tag Team off (or an object of no fighter): objId ^ 1, the original. */
int BtlAi_PortOppIdx(int objId) {
    int f;
    if (!Bt3TagTeam_Enabled()) {
        return objId ^ 1;
    }
    f = Bt3TagTeam_FighterOfObj(BtlAi_PortOpp(objId));
    return f >= 0 && f < TT_FIGHTER_MAX ? f : objId ^ 1;
}


/* (part 97, the fusion's timer, gs/ui.cpp) frames of fusion left of the fighter view v shows when it is fused (its own
   view, its merged teammate's that watches it, a spectator's), -1 otherwise. Reads the game's state only. */
int Bt3TagTeam_FusionTimerView(int v) {
    extern int BtlFuse_PortTimer(int f);
    extern int Bt3TagTeam_ViewFighter(int view);
    if (!Bt3TagTeam_Enabled() || v < 0 || v >= 4 || !Bt3TagTeam_ViewShown(v)) {
        return -1;
    }
    return BtlFuse_PortTimer(Bt3TagTeam_ViewFighter(v));
}

/* (part texto16, the owner: "gané una pelea estando fusionado, fui a selección y se crasheó") THE OVERLAY'S SNAPSHOT.
   The window's overlay (gs/ui.cpp: the fusion's countdown, the revive / fusion / assist texts) asked the questions above
   while it drew, on the render thread, at the same time as the game's thread ran the next tick: after a fight won fused,
   the fusion's state (this file's and btl_char_action.c's statics, which live on after the fight) still said "fused",
   the setup still said split screen, and Bt3TagTeam_OverlayRectGs read the battle scene (BtlScene_IsSingleView:
   gBtlScene->singleView) after BtlScene_Term had freed it and set it to NULL: an access violation reading 0x24 on the
   render thread. Now the questions are asked ONLY on the game's thread, when the frame's list is handed over to be drawn
   (gs/gs_core.c), and only while the battle scene and its cameras exist; their answers are copied (texts too) into a
   snapshot that the drawing reads. Without a battle the snapshot is empty: no countdown or prompt outside a fight. The
   render thread takes the snapshot under the same lock as the list (gs_core.c render_thread), so it is never read half
   written. Reads the game's state only; the game never reads the snapshot. Drawing only. */
typedef struct {
    int valid;          /* a battle was on when it was taken */
    int fusion[4];      /* Bt3TagTeam_FusionTimerView */
    int assist[4];      /* Bt3TagTeam_AssistPromptView */
    int reviveSet[4];   /* Bt3TagTeam_RevivePromptView != NULL */
    int warn[4];
    char revive[4][64]; /* its text (the game's strings are literals; copied anyway) */
    int rectOk[4];      /* Bt3TagTeam_OverlayRectGs */
    int rect[4][4];
    int single;         /* Port_BattleQuadrants() && BtlScene_IsSingleView() */
} Bt3TtOverlay;
static Bt3TtOverlay sOvNext, sOvCur;

/* 1 while the battle scene and the battle cameras exist (game's thread). */
static int Bt3TagTeam_BattleAlive(void) {
    extern void *gBtlScene, *gBtlCam;
    return gBtlScene != NULL && gBtlCam != NULL;
}

/* The game's thread, as a frame's list is handed over to be drawn (gs/gs_core.c), the render thread idle: the questions. */
void Bt3TagTeam_OverlayCapture(void) {
    extern int BtlScene_IsSingleView(void), Port_BattleQuadrants(void);
    Bt3TtOverlay *o = &sOvNext;
    int v;
    static const Bt3TtOverlay kEmpty;
    *o = kEmpty;
    for (v = 0; v < 4; v++) {
        o->fusion[v] = -1;
    }
    if (!Bt3TagTeam_Enabled() || !Bt3TagTeam_BattleAlive()) {
        return;
    }
    o->valid = 1;
    o->single = Port_BattleQuadrants() && BtlScene_IsSingleView();
    for (v = 0; v < 4; v++) {
        const char *t;
        int w = 0, n;
        o->fusion[v] = Bt3TagTeam_FusionTimerView(v);
        o->assist[v] = Bt3TagTeam_AssistPromptView(v);
        t = Bt3TagTeam_RevivePromptView(v, &w);
        if (t != NULL) {
            o->reviveSet[v] = 1;
            o->warn[v] = w;
            for (n = 0; n < (int)sizeof(o->revive[v]) - 1 && t[n] != '\0'; n++) {
                o->revive[v][n] = t[n];
            }
        }
        o->rectOk[v] = Bt3TagTeam_OverlayRectGs(v, &o->rect[v][0], &o->rect[v][1], &o->rect[v][2], &o->rect[v][3]);
    }
}

/* The snapshot taken last becomes the one drawn: on the render thread as it takes the list (under the list's lock), or on
   the game's thread without the render thread. */
void Bt3TagTeam_OverlayPublish(void) {
    sOvCur = sOvNext;
}

/* What the overlay draws (gs/ui.cpp), from the snapshot only: the drawing's thread. */
int Bt3TagTeam_OvFusion(int v) {
    return v >= 0 && v < 4 && sOvCur.valid ? sOvCur.fusion[v] : -1;
}
int Bt3TagTeam_OvAssist(int v) {
    return v >= 0 && v < 4 && sOvCur.valid ? sOvCur.assist[v] : 0;
}
const char *Bt3TagTeam_OvRevive(int v, int *warn) {
    *warn = 0;
    if (v < 0 || v >= 4 || !sOvCur.valid || !sOvCur.reviveSet[v]) {
        return NULL;
    }
    *warn = sOvCur.warn[v];
    return sOvCur.revive[v];
}
int Bt3TagTeam_OvRect(int v, int *x0, int *y0, int *x1, int *y1) {
    if (v < 0 || v >= 4 || !sOvCur.valid || !sOvCur.rectOk[v]) {
        return 0;
    }
    *x0 = sOvCur.rect[v][0];
    *y0 = sOvCur.rect[v][1];
    *x1 = sOvCur.rect[v][2];
    *y1 = sOvCur.rect[v][3];
    return 1;
}
int Bt3TagTeam_OvSingleView(void) {
    return sOvCur.valid && sOvCur.single;
}

/* (part texto16, testing: BT3_TEST_OVERLAY=1, gs/gs_core.c, a copy without the render thread) after each list's snapshot,
   the overlay's questions as gs/ui.cpp asks them (the accessors above), on the game's thread; a line when the answer
   changes: whether a battle is on, which views would show the fusion's countdown, which a prompt. Reads only. */
void Bt3TagTeam_OverlayTestProbe(void) {
    extern int printf(const char *, ...);
    extern unsigned gPortVBlanks;
    static int last = -1;
    int v, now, cd = 0, pr = 0;
    for (v = 0; v < 4; v++) {
        int gx0, gy0, gx1, gy1, warn;
        if (Bt3TagTeam_OvFusion(v) >= 0 && Bt3TagTeam_OvRect(v, &gx0, &gy0, &gx1, &gy1)) {
            cd |= 1 << v;
        }
        if ((Bt3TagTeam_OvRevive(v, &warn) != NULL || Bt3TagTeam_OvAssist(v)) && Bt3TagTeam_OvRect(v, &gx0, &gy0, &gx1, &gy1)) {
            pr |= 1 << v;
        }
    }
    (void)Bt3TagTeam_OvSingleView();
    now = (sOvCur.valid ? 1 : 0) | cd << 1 | pr << 5;
    if (now != last) {
        last = now;
        printf("bt3: overlay test: blank %u: battle %d, countdown views %d%d%d%d, prompt views %d%d%d%d%c", gPortVBlanks, sOvCur.valid,
               cd & 1, cd >> 1 & 1, cd >> 2 & 1, cd >> 3 & 1, pr & 1, pr >> 1 & 1, pr >> 2 & 1, pr >> 3 & 1, 10);
    }
}

/* (part 79, P1) The sequence of fighters a and b is over: whoever assisted either of them is let go too. */
static void Bt3TagTeam_DropAssists(int a, int b) {
    extern void EftDet_PortAssistCleanup(int f);
    int j;
    for (j = 0; j < TT_FIGHTER_MAX; j++) { /* (part 130) */
        if (sAssistOf[j] >= 0 && (sAssistOf[j] == a || sAssistOf[j] == b)) {
            EftDet_PortAssistCleanup(j); /* (part 87) */
            sAssistCine[j] = 0;
            sAssistOf[j] = -1;
        }
    }
}

extern int BtlChar_GetObjId(int i);
extern int BtlCharApi_IsInTechnique(int objId), BtlCharApi_IsInSkill(int objId), BtlCharApi_IsInRushSequence(int objId);
extern int BtlCharApi_HasCamPriority(int objId);

/* 1 while fighter i is in a technique, a skill or a rush sequence of its own (from the moment it is triggered), or
   while its camera still runs a cut of the sequence (playtest 2026-11-09b A: a throw's camera outlasted the
   sequence's hold and then took the full screen). */
static int Bt3TagTeam_InOwnSequence(int i) {
    extern int DemoCam_PortPlaysFor(void *obj);
    extern void *BtlObj_Get(int id);
    extern int Bt3TagTeam_GetRealObjId(int fighterIndex);
    int obj = BtlChar_GetObjId(i);
    /* (also while a demo camera of its own plays, playtest 2026-11-09e #1: an ultimate that knocked its victim out
       ended the technique, the sequence ended after its hold, and the cinematic's camera, still playing, took the
       full screen after the attacker) */
    return BtlCharApi_IsInTechnique(obj) || BtlCharApi_IsInSkill(obj) || BtlCharApi_IsInRushSequence(obj) ||
           BtlCharApi_HasCamPriority(obj) || DemoCam_PortPlaysFor(BtlObj_Get(Bt3TagTeam_GetRealObjId(i)));
}

/* Fighters a (attacker) and b (victim) take each other as target and enter a connected sequence (a throw or rush
   super that connects, btl_char_coll_b.c). */
void Bt3TagTeam_SetPair(int a, int b) {
    if (!Bt3TagTeam_Enabled() || a < 0 || b < 0 || a >= TT_FIGHTER_MAX || b >= TT_FIGHTER_MAX || !Bt3TagTeam_Foes(a, b)) {
        return;
    }
    sTarget[a] = b;
    sTarget[b] = a;
    {   /* BT3_TEST_NOSEQ=1 (testing): no connected sequence (target lock, shield, pair freeze), to isolate them */
        extern char *getenv(const char *name);
        static int noSeq = -1;
        if (noSeq < 0) {
            noSeq = getenv("BT3_TEST_NOSEQ") != 0;
        }
        if (noSeq) {
            return;
        }
    }
    extern char *getenv(const char *name);
    if (getenv("BT3_TRACE_CAM") != 0 && sSeqPartner[a] != b) { /* (testing) */
        extern int printf(const char *, ...);
        extern int BtlChar_GetFrame(void);
        printf("bt3: seq: %d and %d, fight frame %d%c", a, b, BtlChar_GetFrame(), 10);
    }
    sSeqPartner[a] = b;
    sSeqPartner[b] = a;
    sSeqHold[a] = sSeqHold[b] = 60; /* (2 s at least: a throw's reaction outlasts its attacker's action) */
}

/* (part 77, playtest 2026-11-12) Actions 0x4D..0x52: the fully charged smash at MAX POWER (btl_act_a.c
   BtlAct_SmashFullHandler): a camera cut in front of the fighter with the level-2 hit-stop (flag 0x125) that stops the
   fight, i.e. a pre-cinematic. With four fighters it was taken for a "whole-screen camera outside a technique" (the
   Z counter rule below) and paired with its opponent: its camera stayed in the fighter's own view and only the pair
   was stopped. It is a pre-cinematic: full screen for everyone, everyone stopped. BT3_TEST_SMASHCAM_OLD=1 (testing):
   the old behaviour, to compare. */
static int Bt3TagTeam_IsMaxSmash(int act) {
    extern char *getenv(const char *name);
    static int old = -1;
    if (old < 0) {
        old = getenv("BT3_TEST_SMASHCAM_OLD") != 0;
    }
    return !old && act >= 0x4D && act <= 0x52;
}

static void Bt3TagTeam_UpdateTechLock(void); /* (part 61, below) */
static void Bt3TagTeam_UpdateWarHold(void);  /* (part 63, below) */
void Bt3TagTeam_CycleTarget(int i);

/* Once a frame (BtlChars_UpdateMain): a connected sequence ends when neither fighter is in a sequence of its own and its
   minimum is over. */
void Bt3TagTeam_UpdateSequences(void) {
    int i;
    if (!Bt3TagTeam_Enabled()) {
        return;
    }
    Bt3TagTeam_UpdateTechLock(); /* (part 61) */
    Bt3TagTeam_UpdateWarHold();  /* (part 63) */
    {   /* (part 146, BT3_TRACE_SHIELD, testing) on each change: every fighter's sequence mask (non-zero = shielded from
           everyone outside its sequence), assist link and frozen state */
        extern char *getenv(const char *name);
        extern int printf(const char *, ...);
        extern int BtlChar_GetFrame(void), BtlChar_IsFrozen(void *chr);
        static int on = -1;
        extern int sprintf(char *s, const char *fmt, ...), strcmp(const char *a, const char *b);
        extern char *strcpy(char *d, const char *s);
        static char last[320];
        char cur[320];
        int k, n = 0;
        if (on < 0) {
            on = getenv("BT3_TRACE_SHIELD") != 0;
        }
        if (on) {
            for (k = 0; k < BtlChar_GetCount() && k < TT_FIGHTER_MAX; k++) {
                n += sprintf(cur + n, " f%d[mask %d asst %d pair %d frz %d]", k, Bt3TagTeam_SeqMask(k), sAssistOf[k], sSeqPartner[k],
                             BtlChar_IsFrozen(BtlChar_Get(k)));
            }
            if (strcmp(cur, last) != 0) {
                strcpy(last, cur);
                printf("bt3: shield: frame %d%s%c", BtlChar_GetFrame(), cur, 10);
            }
        }
    }
    {   /* (part 76, testing: BT3_TRACE_BUFF) */
        extern void Bt3TagTeam_TraceBuff(void);
        Bt3TagTeam_TraceBuff();
    }
    {   /* (part 78, testing: BT3_TRACE_VMOVE=<fighter>) that fighter's action / animation / height every frame while
           R1 / R2 is held or its action changes: how long after a hit the vertical move starts */
        extern char *getenv(const char *name);
        extern int printf(const char *, ...);
        extern int atoi(const char *s);
        extern int BtlChar_GetFrame(void), BtlAct_GetCurrent(void *chr), BtlAnim_GetId(void *chr);
        extern int BtlInput_IsHeld(void *chr, unsigned mask);
        extern void BtlCharApi_GetPos(int objId, float *out);
        static int who = -2, lastAct = -1;
        if (who == -2) {
            who = getenv("BT3_TRACE_VMOVE") != 0 ? atoi(getenv("BT3_TRACE_VMOVE")) : -1;
        }
        if (who >= 0 && who < BtlChar_GetCount()) {
            void *c = BtlChar_Get(who);
            int a = BtlAct_GetCurrent(c), held = BtlInput_IsHeld(c, 0x1800);
            float p[4] __attribute__((aligned(16)));
            if (held || a != lastAct) {
                BtlCharApi_GetPos(BtlChar_GetObjId(who), p);
                printf("bt3: vmove: frame %d fighter %d action 0x%X anim 0x%X y*10 %d R1/R2 held %d%c", BtlChar_GetFrame(), who, a,
                       BtlAnim_GetId(c), (int)(p[1] * 10.0f), held != 0, 10);
            }
            lastAct = a;
        }
    }
    {   /* (part 77, testing: BT3_TRACE_SMASH) once a fight: which fighters can do the max-power smash (parameter word
           +0x18 bit 0x200, BtlAct_TestPoweredSkill), then every action change into or out of it (0x47..0x52) */
        extern char *getenv(const char *name);
        extern int printf(const char *, ...);
        extern int BtlChar_GetFrame(void), BtlAct_GetCurrent(void *chr);
        extern unsigned BtlParam_GetFlags3(void *chr);
        extern unsigned gGsFrame;
        static int on = -1, said = -1, last[4];
        int k;
        if (on < 0) {
            on = getenv("BT3_TRACE_SMASH") != 0;
        }
        if (on && BtlChar_GetCount() >= 4) {
            if (said != 1 || BtlChar_GetFrame() < 2) {
                if (said != 1) {
                    for (k = 0; k < 4; k++) {
                        printf("bt3: smash: fighter %d chara %d parameter flags3 0x%x (max-power smash %d)%c", k, Bt3Match_Chara(k),
                               BtlParam_GetFlags3(BtlChar_Get(k)), (BtlParam_GetFlags3(BtlChar_Get(k)) & 0x200) != 0, 10);
                    }
                }
                said = 1;
            }
            for (k = 0; k < 4; k++) {
                int a = BtlAct_GetCurrent(BtlChar_Get(k));
                int in = a >= 0x47 && a <= 0x52;
                if ((in || (last[k] >= 0x47 && last[k] <= 0x52)) && a != last[k]) {
                    printf("bt3: smash: frame %d picture %u fighter %d action 0x%X%s%c", BtlChar_GetFrame(), gGsFrame, k, a,
                           a >= 0x4D && a <= 0x52 ? " (FULL, max-power camera)" : "", 10);
                }
                if (a >= 0x47 && a <= 0x4C && (BtlChar_GetFrame() & 7) == 0) {
                    extern int BtlChar_TestFlag(void *chr, int flag);
                    printf("bt3: smash: frame %d fighter %d charging: charge-full frames %d, max power (flag 6) %d, opponent close (flag 0x13) %d%c",
                           BtlChar_GetFrame(), k, *(int *)((char *)BtlChar_Get(k) + 0xD84), BtlChar_TestFlag(BtlChar_Get(k), 6),
                           BtlChar_TestFlag(BtlChar_Get(k), 0x13), 10);
                }
                last[k] = a;
            }
        }
    }
    {   /* BT3_TRACE_ACTS=1 (testing): the four fighters' actions whenever one changes */
        extern char *getenv(const char *name);
        extern int printf(const char *, ...);
        extern int BtlChar_GetFrame(void), BtlAct_GetCurrent(void *chr);
        static int on = -1, last[4];
        if (on < 0) {
            on = getenv("BT3_TRACE_ACTS") != 0;
        }
        if (on && BtlChar_GetCount() >= 4) {
            int a[4], k, ch = 0;
            for (k = 0; k < 4; k++) {
                a[k] = BtlAct_GetCurrent(BtlChar_Get(k));
                ch |= a[k] != last[k];
                last[k] = a[k];
            }
            if (ch) {
                printf("bt3: acts %d: %X %X %X %X%c", BtlChar_GetFrame(), a[0], a[1], a[2], a[3], 10);
            }
        }
    }
    /* (playtest 2026-11-09d #3: a fighter whose camera takes the whole screen (flag 0xD3) outside a technique, a skill
       or a rush of its own -- the Z counter / vanish war's face-on camera, the Dragon Homing finisher's stomp -- is in
       a connected sequence with the fighter it is fighting: their cameras in their own quadrants, the freeze on them
       only, as a throw. A technique's pre-cinematic keeps its own rule.) */
    /* (playtest 2026-11-09e #3, the owner's rule: a character change -- a transformation, a fusion, a switch, actions
       0xEC..0xF8 -- is a pre-cinematic: full screen, everyone stopped, as the original. A fighter that starts one leaves
       its connected sequence and the 4 s after it (in or just after one, its camera stayed in its quadrant and the freeze
       was only the pair's: the others' models were hidden and one of them could move)) */
    for (i = 0; i < TT_FIGHTER_MAX && i < BtlChar_GetCount(); i++) {
        extern int BtlAct_GetCurrent(void *chr);
        int act = BtlAct_GetCurrent(BtlChar_Get(i)), p = sSeqPartner[i];
        if (act >= 0xEC && act <= 0xF8 && (p >= 0 || sSeqRecent[i] > 0)) {
            Bt3TagTeam_DropAssists(i, p); /* (part 79) */
            if (p >= 0 && p < TT_FIGHTER_MAX) {
                sSeqPartner[p] = -1;
                sSeqHold[p] = 0;
                sSeqRecent[p] = 0;
            }
            sSeqPartner[i] = -1;
            sSeqHold[i] = 0;
            sSeqRecent[i] = 0;
        }
    }
    for (i = 0; i < TT_FIGHTER_MAX && i < BtlChar_GetCount(); i++) {
        extern int BtlAct_GetCurrent(void *chr);
        int obj = BtlChar_GetObjId(i), o, act = BtlAct_GetCurrent(BtlChar_Get(i));
        /* (not a character change, 0xEC..0xF8: a transformation, a fusion, a switch: the owner's rule, playtest
           2026-11-09e #3: full screen, everyone stopped, as the original's pre-cinematic) */
        if (sSeqPartner[i] >= 0 || sAssistOf[i] >= 0 /* (part 80: an assistant's cuts are the clash's) */ ||
            !BtlCharApi_HasCamPriority(obj) || BtlCharApi_IsInTechnique(obj) || BtlCharApi_IsInSkill(obj) ||
            BtlCharApi_IsInRushSequence(obj) || Bt3TagTeam_IsOut(i) || (act >= 0xEC && act <= 0xF8) ||
            Bt3TagTeam_IsMaxSmash(act)) {
            continue;
        }
        o = Bt3TagTeam_GetOpponent(i);
        if (o >= 0 && o < TT_FIGHTER_MAX && Bt3TagTeam_Foes(o, i) && sSeqPartner[o] < 0 && !Bt3TagTeam_IsOut(o)) {
            extern char *getenv(const char *name);
            if (getenv("BT3_TRACE_CAM") != 0) { /* (testing) */
                extern int printf(const char *, ...);
                printf("bt3: seq: whole-screen camera of fighter %d (action 0x%X) with fighter %d (action 0x%X)%c", i,
                       BtlAct_GetCurrent(BtlChar_Get(i)), o, BtlAct_GetCurrent(BtlChar_Get(o)), 10);
            }
            Bt3TagTeam_SetPair(i, o);
        }
    }
    {   /* (a safe exit, playtest 2026-11-09 after part 41, N2: fighter 2 stayed in a sequence that never ended -- it could not
           change target and fighter 3 could not hit it -- until something else paired it again. A pair that does not
           point at each other any more, or a sequence older than 30 s of fight, ends here) */
        static int sSeqAge[TT_FIGHTER_MAX];
        for (i = 0; i < TT_FIGHTER_MAX && i < BtlChar_GetCount(); i++) { /* (part 130: 4 / 5 too) */
            int p = sSeqPartner[i];
            if (p < 0) {
                sSeqAge[i] = 0;
                continue;
            }
            {   /* (part 60: a sequence stopped by another fighter's pre-cinematic does not age meanwhile) */
                extern int BtlChar_IsFrozen(void *chr);
                if (p < TT_FIGHTER_MAX && BtlChar_IsFrozen(BtlChar_Get(i))) {
                    continue;
                }
            }
            if (p >= TT_FIGHTER_MAX || sSeqPartner[p] != i || ++sSeqAge[i] > 900) { /* (part 130: a partner 4 / 5 is valid) */
                extern char *getenv(const char *name);
                if (getenv("BT3_TRACE_SEQ") != 0) {
                    extern int printf(const char *, ...);
                    printf("bt3: seq: fighter %d's sequence with %d ended by the safe exit (age %d)%c", i, p, sSeqAge[i], 10);
                }
                Bt3TagTeam_DropAssists(i, p); /* (part 79) */
                if (p < TT_FIGHTER_MAX && sSeqPartner[p] == i) {
                    sSeqPartner[p] = -1;
                    sSeqHold[p] = 0;
                }
                sSeqPartner[i] = -1;
                sSeqHold[i] = 0;
                sSeqAge[i] = 0;
            }
        }
    }
    for (i = 0; i < TT_FIGHTER_MAX && i < BtlChar_GetCount(); i++) {
        int p = sSeqPartner[i];
        extern int BtlChar_IsFrozen(void *chr);
        if (sSeqHold[i] > 0 && !BtlChar_IsFrozen(BtlChar_Get(i))) { /* (part 60: not while stopped) */
            sSeqHold[i]--;
        }
        if (sSeqRecent[i] > 0) {
            sSeqRecent[i]--;
        }
        /* (with one of the two knocked out, the minimum hold does not apply: the sequence ends with the other's own one,
           and its opponent is a standing fighter again, Bt3TagTeam_GetOpponent) */
        if (p >= 0 && p > i && (sSeqHold[i] == 0 || Bt3TagTeam_IsOut(i) || Bt3TagTeam_IsOut(p)) && !Bt3TagTeam_InOwnSequence(i) &&
            !Bt3TagTeam_InOwnSequence(p) && !Bt3TagTeam_AssistBusy(i, p) /* (part 81) */) {
            Bt3TagTeam_DropAssists(i, p); /* (part 79) */
            sSeqPartner[i] = sSeqPartner[p] = -1;
            sSeqRecent[i] = sSeqRecent[p] = 120;
        }
    }
}

/* Part 61, the rush / chaser target rule (owner, always on, every mode; the design of the PS2 mod's patch 182,
   LGATE + LATCH):
   1. A rush or chaser technique (technique kinds 4 / 5 / 6 = rush with a dash, 10 = rush struck from where the fighter
      stands: the same set the ISO's gate covers) cannot START unless the fighter's target targets it too
      (Bt3TagTeam_GetOpponent of each, the notion every other rule of the port uses). The input does nothing: no
      pre-cinematic, no ki, the same as "not enough ki". A target that is knocked out, or no target at all (fewer than 3
      fighters, Tag Team off), leaves the original rule: with two fighters the opponent always targets you, so 1v1 never
      changes. CPUs go through the same input path (the AI only injects buttons), so it holds for them too.
   2. From the moment a technique's input is accepted (rush or not), the fighter's target is locked until the
      technique and its sequence are over: sTechLock covers the frames before the technique action itself (the
      step back, action 0x1B, queued before it when the opponent is close, and the frame the queue is taken), the
      rest was already covered by Bt3TagTeam_InOwnSequence (technique actions 0x105..0x132: the pre-cinematic pose,
      the travel, the sequence, the finish; the rush sequence; the cinematic's camera).
   Game state (PORT_STATE): sTechLock[i] = frames since the launch, 0 none. */
static int sTechLock[TT_FIGHTER_MAX];

static int Bt3TagTeam_TraceRush(void) {
    extern char *getenv(const char *name);
    static int on = -1;
    if (on < 0) {
        on = getenv("BT3_TRACE_RUSH") != 0;
    }
    return on;
}

int Bt3TagTeam_RushAllowed(int i, int kind) {
    int t;
    if (kind != 4 && kind != 5 && kind != 6 && kind != 10) {
        return 1;
    }
    if (!Bt3TagTeam_Enabled() || i < 0 || i >= TT_FIGHTER_MAX || BtlChar_GetCount() <= 2) {
        return 1;
    }
    t = Bt3TagTeam_GetOpponent(i);
    if (t < 0 || t >= BtlChar_GetCount() || !Bt3TagTeam_Foes(t, i) || Bt3TagTeam_IsOut(t)) {
        return 1; /* (no living target: the original rule) */
    }
    if (Bt3TagTeam_GetOpponent(t) == i) {
        if (Bt3TagTeam_TraceRush()) {
            extern int printf(const char *, ...);
            extern int BtlChar_GetFrame(void);
            printf("bt3: rush: fighter %d's rush (kind %d) on %d allowed (mutual), fight frame %d%c", i, kind, t, BtlChar_GetFrame(), 10);
        }
        return 1;
    }
    if (Bt3TagTeam_TraceRush()) {
        extern int printf(const char *, ...);
        extern int BtlChar_GetFrame(void);
        static int lastFrame[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1};
        if (i >= 0 && i < TT_FIGHTER_MAX && lastFrame[i] != BtlChar_GetFrame()) { /* (once a frame: the input is tested more than once) */
            lastFrame[i] = BtlChar_GetFrame();
            printf("bt3: rush: fighter %d's rush (kind %d) on %d refused: %d targets %d, fight frame %d%c", i, kind, t, t,
                   Bt3TagTeam_GetOpponent(t), BtlChar_GetFrame(), 10);
        }
    }
    return 0;
}

/* A technique's input was accepted (btl_act_j.c BtlAct_CheckTechniqueInput): its fighter's target is locked from now. */
void Bt3TagTeam_TechniqueLaunched(int i) {
    if (!Bt3TagTeam_Enabled() || i < 0 || i >= TT_FIGHTER_MAX) {
        return;
    }
    sTechLock[i] = 1;
}

/* Once a frame (Bt3TagTeam_UpdateSequences): the lock ends once the fighter is neither in the step back before the
   technique nor in a sequence of its own (after 2 frames at least: the queued action starts the frame after). */
static void Bt3TagTeam_UpdateTechLock(void) {
    int i;
    for (i = 0; i < TT_FIGHTER_MAX && i < BtlChar_GetCount(); i++) {
        extern int BtlAct_GetCurrent(void *chr);
        if (sTechLock[i] <= 0) {
            continue;
        }
        if (sTechLock[i] < 1000) {
            sTechLock[i]++;
        }
        if (sTechLock[i] > 2 && BtlAct_GetCurrent(BtlChar_Get(i)) != 0x1B && !Bt3TagTeam_InOwnSequence(i)) {
            sTechLock[i] = 0;
        }
    }
}

/* Part 63 (a bug of the original with more than 2 fighters; the design of the PS2 mod's patches 77 / 78 / 79): a counter Z
   (flag 0x7B) or a Circle vanish / dodge (0x7C paid, 0x74..0x76) answers the fighter that really struck, but what follows
   (the counter's vanishing attack, the vanish war's warps, BtlAct_GetEvasionAttack) goes to the fighter's TARGET: with
   fighter 0 targeting 1 and fighter 3 striking 0, 0's counter warped next to 1. At that moment (btl_char_hit.c, where both
   are known) the two take each other as target, as the ISO's g_target[defender] = attacker (here both ways: in the port the
   attacker may have struck a fighter it did not target, part 52). Always on with Tag Team (the ISO's fix was not gated); with
   two fighters they already target each other (no change).
   Then, during the vanish war, neither fighter's target can change (L3 refused): sWarHold[i] > 0 while i is in one of the
   war's actions (counter 0x39, vanishing steps 0x20..0x23, the approaches / warps 0x2B..0x32, the evasion attacks
   0x89..0x8C, the broken blow 0xCA) and for 1 s after. Game state. */
static int sWarHold[TT_FIGHTER_MAX];

void Bt3TagTeam_CounterPair(int def, int atk, int kind) {
    if (!Bt3TagTeam_Enabled() || def < 0 || atk < 0 || def >= TT_FIGHTER_MAX || atk >= TT_FIGHTER_MAX || !Bt3TagTeam_Foes(def, atk) || BtlChar_GetCount() <= 2) {
        return;
    }
    {   /* BT3_NO_WARFIX=1 (testing): the original behaviour, for comparison */
        extern char *getenv(const char *name);
        static int off = -1;
        if (off < 0) {
            off = getenv("BT3_NO_WARFIX") != 0;
        }
        if (off) {
            return;
        }
    }
    if (Bt3TagTeam_TraceRush()) {
        extern int printf(const char *, ...);
        extern int BtlChar_GetFrame(void);
        printf("bt3: war: fighter %d's %s against fighter %d: targets %d -> %d, %d -> %d, fight frame %d%c", def,
               kind == 0 ? "counter Z" : "vanish", atk, Bt3TagTeam_GetOpponent(def), atk, Bt3TagTeam_GetOpponent(atk), def,
               BtlChar_GetFrame(), 10);
    }
    sTarget[def] = atk;
    sTarget[atk] = def;
    sWarHold[def] = sWarHold[atk] = 30;
}

static int Bt3TagTeam_InWarAction(int i) {
    extern int BtlAct_GetCurrent(void *chr);
    int a = BtlAct_GetCurrent(BtlChar_Get(i));
    return (a >= 0x20 && a <= 0x23) || (a >= 0x2B && a <= 0x32) || a == 0x39 || (a >= 0x89 && a <= 0x8C) || a == 0xCA;
}

/* (part 126c, the user: a one-frame flash in a single view) 1 while fighter i is in an action of the counter Z / vanish war
   (Bt3TagTeam_InWarAction). The war's vanishing attack (0x2D) raises its fighter's camera priority for one frame: in a
   single view (1h) the whole screen showed that fighter's camera -- the two extras' war -- for that frame (BT3_TRACE_V0:
   "full 1 drawn 2 prio 2" at each 0x2D). Its cuts stay in its own view, as a connected sequence's (btl_cam.c
   BtlCam_GetPriorityView). Reading only. */
int Bt3TagTeam_WarCamera(int i) {
    return Bt3TagTeam_Enabled() && i >= 0 && i < TT_FIGHTER_MAX && i < BtlChar_GetCount() && Bt3TagTeam_InWarAction(i);
}

static void Bt3TagTeam_UpdateWarHold(void) {
    int i;
    if (Bt3TagTeam_TraceRush()) { /* (testing: a fighter in a war action, its opponent and its distance to each enemy) */
        extern int printf(const char *, ...);
        extern int BtlChar_GetFrame(void), BtlAct_GetCurrent(void *chr);
        extern void BtlCharApi_GetNodePos(int objId, int node, float *out);
        static int last[TT_FIGHTER_MAX];
        for (i = 0; i < TT_FIGHTER_MAX && i < BtlChar_GetCount(); i++) {
            int a = BtlAct_GetCurrent(BtlChar_Get(i));
            if (Bt3TagTeam_InWarAction(i) && a != last[i]) {
                float p[4], q[4], r[4];
                int e1 = (i + 1) % 4, e2 = (i + 3) % 4;
                BtlCharApi_GetNodePos(BtlChar_GetObjId(i), 3, p);
                BtlCharApi_GetNodePos(BtlChar_GetObjId(e1), 3, q);
                BtlCharApi_GetNodePos(BtlChar_GetObjId(e2), 3, r);
                printf("bt3: war: fighter %d action 0x%X opponent %d, distance to %d: %d, to %d: %d, fight frame %d%c", i, a,
                       Bt3TagTeam_GetOpponent(i), e1,
                       (int)__builtin_sqrtf((q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]) + (q[2] - p[2]) * (q[2] - p[2])), e2,
                       (int)__builtin_sqrtf((r[0] - p[0]) * (r[0] - p[0]) + (r[1] - p[1]) * (r[1] - p[1]) + (r[2] - p[2]) * (r[2] - p[2])),
                       BtlChar_GetFrame(), 10);
            }
            last[i] = a;
        }
    }
    for (i = 0; i < TT_FIGHTER_MAX && i < BtlChar_GetCount(); i++) {
        if (sWarHold[i] <= 0) {
            continue;
        }
        if (Bt3TagTeam_InWarAction(i) && !Bt3TagTeam_IsOut(i)) {
            sWarHold[i] = 30;
        } else {
            sWarHold[i]--;
        }
        {   /* BT3_TEST_WARL3=1 (testing): every fighter held by a vanish war tries L3 every 5 frames (must be refused) */
            extern char *getenv(const char *name);
            extern int BtlChar_GetFrame(void);
            static int on = -1;
            if (on < 0) {
                on = getenv("BT3_TEST_WARL3") != 0;
            }
            if (on && sWarHold[i] > 0 && BtlChar_GetFrame() % 5 == 0) {
                Bt3TagTeam_CycleTarget(i);
            }
        }
    }
}

/* Fighter i's partner in a connected sequence, -1 none. */
int Bt3TagTeam_SeqPartner(int i) {
    if (!Bt3TagTeam_Enabled() || i < 0 || i >= TT_FIGHTER_MAX) {
        return -1;
    }
    return sSeqPartner[i];
}

/* Playtest 2026-11-09c: who each fighter is clashing with (a beam struggle or a clash of blows), -1 none, and frames
   the entry is kept while the fighter is not (yet) in a clash action. The clash code paired its two slots by target
   ((0, 0's target), (2, 2's target)): a clash between 0 and 3 while 0 targeted 1 never formed its pair. Game state. */
static int sClashWith[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1};
static int sClashHold[TT_FIGHTER_MAX];
static int sVictim[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1}, sVictimFrame[TT_FIGHTER_MAX]; /* (Bt3TagTeam_SetVictim, below) */

void Bt3TagTeam_SetClash(int a, int b) {
    if (!Bt3TagTeam_Enabled() || a < 0 || b < 0 || a >= TT_FIGHTER_MAX || b >= TT_FIGHTER_MAX || !Bt3TagTeam_Foes(a, b)) {
        return;
    }
    sClashWith[a] = b;
    sClashWith[b] = a;
    sClashHold[a] = sClashHold[b] = 30;
}

int Bt3TagTeam_GetClash(int i) {
    if (!Bt3TagTeam_Enabled() || i < 0 || i >= TT_FIGHTER_MAX) {
        return -1;
    }
    return sClashWith[i];
}

/* Once a frame (BtlClash_Update): an entry ends 30 frames after its fighter was last in a clash action. */
void Bt3TagTeam_UpdateClash(int i, int inClash) {
    if (i < 0 || i >= TT_FIGHTER_MAX) {
        return;
    }
    if (inClash) {
        sClashHold[i] = 30;
    } else if (sClashHold[i] > 0 && --sClashHold[i] == 0) {
        sClashWith[i] = -1;
    }
}

/* 1 while fighter i's camera belongs to a connected sequence: in one, or out of one for less than 4 s (its cuts stay
   in its own quadrant: btl_cam.c, BtlCam_GetPriorityView). */
int Bt3TagTeam_SeqCamera(int i) {
    if (!Bt3TagTeam_Enabled() || i < 0 || i >= TT_FIGHTER_MAX) {
        return 0;
    }
    if (Bt3TagTeam_SeqMask(i) != 0) { /* (part 79: or assisting one) */
        return 1;
    }
    /* (part 72, playtest 2026-11-12, 1h: a CPU's power cast within the 4 s after its connected sequence ended stopped
       everyone -- its pre-cinematic, BtlChars_UpdateFreeze: level 2 hit-stop, no sequence partner -- but its camera did
       not compete for the full screen: the cinematic played in its own view, hidden in 1h / team / com, and the screen
       showed the frozen fight until the 4 s ran out, then the rest of the cinematic. A sequence ends only when neither
       fighter is in a technique or skill of its own (Bt3TagTeam_UpdateSequences), so a technique or skill running in that
       window is a new one: its pre-cinematic takes the full screen, as the freeze already says. sTechLock (part 61, set when
       the technique's input is accepted) covers the first frame, before the technique action itself.) */
    if (sSeqRecent[i] > 0) {
        extern int BtlAct_GetCurrent(void *chr);
        int obj = BtlChar_GetObjId(i);
        /* (part 77: the max-power smash's cut is a pre-cinematic too) */
        return !BtlCharApi_IsInTechnique(obj) && !BtlCharApi_IsInSkill(obj) && sTechLock[i] == 0 &&
               !Bt3TagTeam_IsMaxSmash(BtlAct_GetCurrent(BtlChar_Get(i)));
    }
    return 0;
}

/* 1 when fighter `who` may not be hit by fighter `by`: it is in a connected sequence with someone else. */
int Bt3TagTeam_IsShielded(int who, int by) {
    if (!Bt3TagTeam_Enabled() || who < 0 || who >= TT_FIGHTER_MAX) {
        return 0;
    }
    /* (part 79, P1: by any member of its sequence -- the pair's other fighter or an assistant -- it may still be hit) */
    return Bt3TagTeam_SeqMask(who) != 0 && !Bt3TagTeam_InSeqWith(who, by);
}

static void Bt3TagTeam_AiReset(void); /* (part 103, below) */
static void Bt3TagTeam_DeathReset(void); /* (part 135, below) */
void Bt3TagTeam_ResetTargets(void) {
    extern void BtlChar_PortWinClear(void);
    int i;
    Bt3TagTeam_AiReset();
    Bt3TagTeam_DeathReset();
    BtlChar_PortWinClear(); /* (the final scenes' shown fighter, btl_seq.c) */
    for (i = 0; i < TT_FIGHTER_MAX; i++) { /* (part 130: 4 / 5 too) */
        sTarget[i] = -1;
        sSeqPartner[i] = -1;
        sAssistOf[i] = -1; /* (part 79) */
        sAssistFrame[i] = sAssistSlot[i] = sAssistLive[i] = 0; /* (part 80) */
        sAssistEnemy[i] = -1;
        sAssistCine[i] = sAssistCineHp[i] = 0; /* (part 85) */
        if (i == 0) { /* (part 90: the assist's other per-fighter state, in the effect, action and clash code: a new fight
                         starts clean, "fight again" included) */
            extern void EftDet_PortAssistReset(void), BtlAct_PortAssistReset(void), BtlClash_PortAssistReset(void);
            EftDet_PortAssistReset();
            BtlAct_PortAssistReset();
            BtlClash_PortAssistReset();
        }
        sSeqHold[i] = 0;
        sSeqRecent[i] = 0;
        sFfaHurt[i] = 0; /* (part 125) */
        if (i == 0) {
            extern void Bt3TagTeam_FfaResetPick(void);
            Bt3TagTeam_FfaResetPick();
        }
        sClashWith[i] = -1;
        sClashHold[i] = 0;
        sVictim[i] = -1;
        sTechLock[i] = 0;
        sWarHold[i] = 0;
    }
    {   /* BT3_TEST_TARGETS=a,b,c,d (testing, part 61): each fighter's starting target as given, NOT made mutual (-1 none;
           e.g. "1,2,-1,-1": 0 targets 1, 1 targets 2) */
        extern char *getenv(const char *name);
        extern long strtol(const char *s, char **end, int base);
        const char *p = getenv("BT3_TEST_TARGETS");
        for (i = 0; p != 0 && i < TT_FIGHTER_MAX; i++) { /* (part 134: up to 6 entries) */
            char *end;
            sTarget[i] = (int)strtol(p, &end, 10);
            if (end == p) {
                sTarget[i] = -1;
                break;
            }
            p = *end == ',' ? end + 1 : end;
        }
    }
    {   /* BT3_TEST_TARGET0=<fighter> (testing): fighter 0 starts the fight targeting that fighter (a cross pair, e.g. 3) */
        extern char *getenv(const char *name);
        extern int atoi(const char *s);
        if (getenv("BT3_TEST_TARGET0") != 0) {
            sTarget[0] = atoi(getenv("BT3_TEST_TARGET0"));
            if (sTarget[0] >= 0 && sTarget[0] < 4) {
                sTarget[sTarget[0]] = 0;
            }
        }
        if (getenv("BT3_TEST_TARGET2") != 0) { /* (testing: the same for fighter 2, e.g. 1 for two cross pairs) */
            sTarget[2] = atoi(getenv("BT3_TEST_TARGET2"));
            if (sTarget[2] >= 0 && sTarget[2] < 4) {
                sTarget[sTarget[2]] = 2;
            }
        }
    }
}

/* (part 162, MV2) With an uneven team table: fighter i's enemy by rank -- the other team's member of i's own member number
   when it stands (a valid enemy: present, not knocked out), else the other team's members in member order, the first one
   standing; -1 when none stands. `skip`: a fighter not to answer (-1 none). Used by GetOpponent and FallbackEnemy. */
static int Bt3TagTeam_ValidEnemy(int i, int t);
static int Bt3TagTeam_RankedEnemy(int i, int skip) {
    int other = 1 - Bt3TagTeam_Team(i), m, k = Bt3TagTeam_FighterAt(other, Bt3TagTeam_Member(i));
    if (k != skip && Bt3TagTeam_ValidEnemy(i, k)) {
        return k;
    }
    for (m = 0; m < 5; m++) {
        k = Bt3TagTeam_FighterAt(other, m);
        if (k != skip && Bt3TagTeam_ValidEnemy(i, k)) {
            return k;
        }
    }
    return -1;
}

int Bt3TagTeam_GetOpponent(int fighterIndex) {
    int side, other, sameSlot, otherSlot;

    if (!Bt3TagTeam_Enabled()) {
        return 1 - fighterIndex; /* byte-identical to the original OPPONENT() macro for 0/1 */
    }
    /* (playtest 2026-11-09f #4: in a connected sequence its partner stays its opponent even when knocked out by it, so
       an ultimate rush that knocks its victim out plays to its end on that victim, as the original's final blow) */
    if (fighterIndex >= 0 && fighterIndex < TT_FIGHTER_MAX && sSeqPartner[fighterIndex] >= 0 && sSeqPartner[fighterIndex] < BtlChar_GetCount()) {
        return sSeqPartner[fighterIndex];
    }
    if (fighterIndex >= 0 && fighterIndex < TT_FIGHTER_MAX && sTarget[fighterIndex] >= 0 && sTarget[fighterIndex] < BtlChar_GetCount() &&
        Bt3TagTeam_Foes(sTarget[fighterIndex], fighterIndex) && !BtlChar_IsDead(BtlChar_Get(sTarget[fighterIndex]))) {
        return sTarget[fighterIndex];
    }
    if (Bt3TagTeam_Ffa() && fighterIndex >= 0 && fighterIndex < TT_FIGHTER_MAX) { /* (part 125: the next fighter standing) */
        int k, n = BtlChar_GetCount() < 4 ? BtlChar_GetCount() : 4;
        for (k = 1; k < n; k++) {
            int j = (fighterIndex + k) % n;
            if (!Bt3TagTeam_Absent(j) && !BtlChar_IsDead(BtlChar_Get(j))) {
                return j;
            }
        }
        return (fighterIndex + 1) % (n > 1 ? n : 2);
    }
    if (sTtUneven && fighterIndex >= 0 && fighterIndex < TT_FIGHTER_MAX) {
        /* (part 162, MV2) an uneven table: the same rank rule by MEMBER -- the enemy of my member number standing, else
           the other team's members in member order -- so in a 1 vs 5 the human faces team B's leader first and every CPU
           faces the human (the user's decision Q8: all of them attack at once); all down: the other team's leader */
        int k = Bt3TagTeam_RankedEnemy(fighterIndex, -1);
        return k >= 0 ? k : Bt3TagTeam_FighterAt(1 - Bt3TagTeam_Team(fighterIndex), 0);
    }
    /* (part 160: teams and ranks from the team table; the rank rule itself -- leader, member 1, member 2 -- is the old
       slot layout's, generalized in MV2) */
    side = Bt3TagTeam_Team(fighterIndex);
    other = 1 - side;
    sameSlot = Bt3TagTeam_FighterAt(other, fighterIndex < 2 ? 0 : 1);  /* same slot, other side: 0<->1, 2<->3 */
    otherSlot = Bt3TagTeam_FighterAt(other, fighterIndex < 2 ? 1 : 0); /* other side's other slot */
    if (fighterIndex >= 4 && fighterIndex < TT_FIGHTER_MAX && BtlChar_GetCount() > 4) {
        /* (part 130, a 3 vs 3: fighter 4 / 5's same rank on the other side, then the other side's others in order) */
        int k, same = Bt3TagTeam_FighterAt(other, 2);
        if (same < BtlChar_GetCount() && !Bt3TagTeam_Absent(same) && !BtlChar_IsDead(BtlChar_Get(same))) {
            return same;
        }
        for (k = 0; k < BtlChar_GetCount() && k < TT_FIGHTER_MAX; k++) {
            if (Bt3TagTeam_Team(k) == other && !Bt3TagTeam_Absent(k) && !BtlChar_IsDead(BtlChar_Get(k))) {
                return k;
            }
        }
        return Bt3TagTeam_FighterAt(other, 0); /* (all down: a valid pointer, its team's leader) */
    }
    if (!BtlChar_IsDead(BtlChar_Get(sameSlot))) {
        return sameSlot;
    }
    if (!BtlChar_IsDead(BtlChar_Get(otherSlot))) {
        return otherSlot;
    }
    if (BtlChar_GetCount() > 4 && Bt3TagTeam_FighterAt(other, 2) < BtlChar_GetCount() && !Bt3TagTeam_Absent(Bt3TagTeam_FighterAt(other, 2)) &&
        !BtlChar_IsDead(BtlChar_Get(Bt3TagTeam_FighterAt(other, 2)))) {
        return Bt3TagTeam_FighterAt(other, 2); /* (part 130, a 3 vs 3: the other side's third fighter) */
    }
    return sameSlot; /* both dead: still a valid pointer for callers that don't check */
}

/* Phase 1, sub-step 4 cont'd: see bt3_tagteam.h. (part 130) Per FIGHTER now (2..5: a side's members 1 and 2), was per
   side; indices outside 2..5 read -1 and are not written. */
static int sSlot2ModelSlot[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1};
static int sSlot2ObjId[TT_FIGHTER_MAX];

int Bt3TagTeam_GetSlot2ModelSlot(int f) {
    return f >= 2 && f < TT_FIGHTER_MAX ? sSlot2ModelSlot[f] : -1;
}

void Bt3TagTeam_SetSlot2ModelSlot(int f, int slot) {
    if (f >= 2 && f < TT_FIGHTER_MAX) {
        sSlot2ModelSlot[f] = slot;
    }
}

int Bt3TagTeam_GetSlot2ObjId(int f) {
    extern int BattleSide_GetObjId(int side);
    return f >= 2 && f < TT_FIGHTER_MAX ? sSlot2ObjId[f] : BattleSide_GetObjId(Bt3TagTeam_Side(f)); /* (part 160: the side table) */
}

void Bt3TagTeam_SetSlot2ObjId(int f, int objId) {
    if (f >= 2 && f < TT_FIGHTER_MAX) {
        sSlot2ObjId[f] = objId;
    }
}

extern int BtlChar_GetObjId(int i); /* src/battle/btl_char_mgr.c, PORT-only */

int Bt3TagTeam_GetRealObjId(int fighterIndex) {
    if (!Bt3TagTeam_Enabled()) {
        return fighterIndex; /* byte-identical to every caller's original assumption */
    }
    return BtlChar_GetObjId(fighterIndex);
}

/* Phase 1, sub-step 6b: see bt3_tagteam.h. */
int Bt3TagTeam_Char2(int side) {
    if (!Bt3TagTeam_Enabled() || side < 0 || side > 1) {
        return -1;
    }
    if (Bt3Match_Active()) { /* (the match setup's partner: slot side + 2, none = no pair) */
        return Bt3Match_Present(Bt3TagTeam_FighterAt(side, 1)) ? Bt3Match_Chara(Bt3TagTeam_FighterAt(side, 1)) : -1; /* (part 160) */
    }
    return Port_Setting(side == 0 ? "tagteam_p1_char2" : "tagteam_p2_char2", -1);
}

int Bt3TagTeam_Costume2(int side) {
    int c;
    if (side < 0 || side > 1) {
        return 0;
    }
    if (Bt3Match_Active()) {
        return Bt3Match_Costume(Bt3TagTeam_FighterAt(side, 1)); /* (part 160) */
    }
    c = Port_Setting(side == 0 ? "tagteam_p1_costume2" : "tagteam_p2_costume2", 0);
    return c < 0 ? 0 : c;
}

extern int BattleSide_GetMemberCount(int side); /* src/battle/battle_load.c */

int Bt3TagTeam_HasPair(int side) {
    return Bt3TagTeam_Enabled() && side >= 0 && side <= 1 && BattleSide_GetMemberCount(side) > 1;
}

/* (part 130, 3 vs 3) The character / costume of a side's member 2 (fighter side + 4): the match setup's slot 4 / 5, -1 /
   0 when it has none. Only the match setup gives a third member (no settings hook). */
int Bt3TagTeam_Char3(int side) {
    if (!Bt3TagTeam_Enabled() || side < 0 || side > 1 || !Bt3Match_Active()) {
        return -1;
    }
    return Bt3Match_Present(Bt3TagTeam_FighterAt(side, 2)) ? Bt3Match_Chara(Bt3TagTeam_FighterAt(side, 2)) : -1; /* (part 160) */
}

int Bt3TagTeam_Costume3(int side) {
    return side >= 0 && side <= 1 && Bt3Match_Active() ? Bt3Match_Costume(Bt3TagTeam_FighterAt(side, 2)) : 0; /* (part 160) */
}

/* (part 162, MV2) The character / costume of member m (3 / 4) of a side with an uneven table: the match setup's slot of
   that member (bt3_match.c), -1 / 0 when it has none. Members 1 / 2 stay Char2 / Char3 (the settings hook included). */
int Bt3TagTeam_MemberChara(int side, int m) {
    int f;
    if (!Bt3TagTeam_Enabled() || side < 0 || side > 1 || !Bt3Match_Active() || !sTtUneven) {
        return -1;
    }
    f = Bt3TagTeam_FighterAt(side, m);
    return Bt3Match_Present(f) ? Bt3Match_Chara(f) : -1;
}

int Bt3TagTeam_MemberCostume(int side, int m) {
    return side >= 0 && side <= 1 && Bt3Match_Active() && sTtUneven ? Bt3Match_Costume(Bt3TagTeam_FighterAt(side, m)) : 0;
}

/* (part 130) 1 when fighter f (2..5) plays a roster member of its own: its side has member f / 2 (members 1 / 2 =
   fighters 2-3 / 4-5). For 2 / 3 this is Bt3TagTeam_HasPair. Fighters 0 / 1 always. */
int Bt3TagTeam_HasMember(int f) {
    if (f >= 0 && f < 2) {
        return 1;
    }
    return Bt3TagTeam_Enabled() && f >= 2 && f < TT_FIGHTER_MAX && BattleSide_GetMemberCount(Bt3TagTeam_Side(f)) > Bt3TagTeam_Member(f); /* (part 160) */
}

/* Phase 1, sub-step 6b: the fighter whose battle object `objId` is, -1 for none (an object that is no fighter). */
int Bt3TagTeam_FighterOfObj(int objId) {
    int i;
    for (i = 0; i < BtlChar_GetCount(); i++) {
        if (BtlChar_GetObjId(i) == objId) {
            return i;
        }
    }
    return -1;
}

/* 1 while a Tag Team fight is shown in quadrants (the renderer's smooth-motion governor, gs_draw.c). */
extern int Battle_IsSplitScreen(void);
int Port_BattleQuadrants(void) {
    return Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4 && Battle_IsSplitScreen();
}

/* Screen layout of the Tag Team views in split screen (presentation: decided only by the fight's fixed setup, the same
   on every machine; the simulation runs every fighter's camera whether its view is shown or not). Which views are shown:
   - without the match setup, or in a match where BOTH teams have a human (2 vs 1, 1 vs 2, 2 vs 2 one human per side, the
     owner-approved layouts): every fighter in the fight has a view (CPUs included);
   - in a match where only ONE team has humans (`team`: 2 humans vs 2 CPU; `1h`: 1 human + CPU vs 2 CPU): only the humans'
     views (the owner's rule: a CPU's camera is not shown, HUMAN_VIEWS_RECON.md);
   - in a match without humans (`com`): one observer view, fighter 0's, full screen.
   Layout of the shown views: one = the whole screen; two = the console's split-screen halves (VIEW_LAYOUT_LEFT / RIGHT:
   by team when the two are rivals, else the lower fighter number on the left); three or four = team A (0 / 2) on the
   left half, team B (1 / 3) on the right half, a team with two shown views in two quadrants (fighter 0 / 1 on top), a team
   with one in its whole half. An absent fighter's view, or a CPU's hidden one, is not drawn. */
#define TT_LAYOUT_FULL 0  /* VIEW_LAYOUT_FULL, include/battle/btl_cam.h */
#define TT_LAYOUT_LEFT 1  /* VIEW_LAYOUT_LEFT */
#define TT_LAYOUT_RIGHT 2 /* VIEW_LAYOUT_RIGHT */
#define TT_LAYOUT_QUAD0 3 /* VIEW_LAYOUT_TOP_LEFT; + v for view v */
extern int Bt3Match_IsHuman(int f); /* bt3_match.c */
static signed char sViewLayout[4];
static int sViewLayoutReady;
/* (part 151) The Tag Team replay viewer (bt3_ttrec.c, a recording played back): while it draws the picture, the screen is
   ONE full view (view 0) showing the followed fighter. Set only around that drawing (btl_cam.c BtlCam_PortViewerDraw) and
   -1 again before anything of the fight runs: the views of the fight itself are never changed by it. -1: off. */
static int sViewerF = -1;
void Bt3TagTeam_PortViewerSet(int f) {
    sViewerF = f;
}

/* (part 145, E1: 1P VS COM with three HUMANS on team A, the user's request) THE VIEW OWNER TABLE. The game has 4 views
   and until now view v always showed fighter v (team = fighter % 2): team A's third member, fighter 4, had none, so it
   could not be a human. With a human in match slot 4 (bt3_match.c lets it only while fighter 3 is not a human), the
   views are owned: view 0 = fighter 0, view 1 = fighter 2, view 2 = fighter 1 (a hidden CPU view, as a hidden CPU's
   view today: it computes that fighter's camera and competes for the full screen), view 3 = fighter 4. With the three
   humans shown, the layout rule below gives view 0 the left half, view 1 the top right quadrant and view 3 the bottom
   right one (the user's layout: player 1 left half, player 2 top right, player 3 bottom right). Fighters 3 and 5 own no
   view: their pre-cinematics are lent view 0 as fighters 4 / 5's are in a 3 vs 3 (btl_cam.c BtlCam_PortFindOther).
   Every place where a view index meant a fighter asks Bt3TagTeam_ViewOwner(v) / Bt3TagTeam_FighterView(f). Without a
   human in slot 4 (every other fight): owner(v) = v, FighterView(f) = f for 0..3, -1 for 4 / 5 -- as before.
   Presentation decided by the fight's fixed setup (the same on every machine), built with the layout. */
static const signed char kViewOwnerRemap[4] = {0, 2, 1, 4};
static int Bt3TagTeam_RemapNow(void) {
    return Bt3TagTeam_Enabled() && Bt3Match_Active() && Bt3Match_Present(4) && Bt3Match_IsHuman(4) && !Bt3Match_IsHuman(3);
}

static void Bt3TagTeam_BuildLayout(void) {
    int shown[4], f, v, n = 0, a = -1, b = -1, humans[2] = {0, 0}, all = 1;
    int sViewRemap = Bt3TagTeam_RemapNow();
    signed char sViewOwner[4];

    for (v = 0; v < 4; v++) {
        sViewOwner[v] = (signed char)(sViewRemap ? kViewOwnerRemap[v] : v);
    }
    for (v = 0; v < 4; v++) { /* (shown[v]: view v, of its owner fighter f) */
        f = sViewOwner[v];
        shown[v] = !Bt3TagTeam_Absent(f);
        if (shown[v] && Bt3Match_Active() && Bt3Match_IsHuman(f)) {
            humans[Bt3TagTeam_Team(f)]++; /* (part 160: per team) */
        }
    }
    if (Bt3Match_Active() && !(humans[0] > 0 && humans[1] > 0)) {
        all = 0;
    }
    for (v = 0; v < 4; v++) {
        if (!all) {
            shown[v] = shown[v] && Bt3Match_IsHuman(sViewOwner[v]);
        }
    }
    {
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        if (sViewRemap && getenv("BT3_TRACE_VIEWS") != 0) { /* (testing) */
            printf("bt3: views: owners %d %d %d %d, shown %d %d %d %d%c", sViewOwner[0], sViewOwner[1], sViewOwner[2],
                   sViewOwner[3], shown[0], shown[1], shown[2], shown[3], 10);
        }
    }
    if (!all && humans[0] + humans[1] == 0) {
        shown[0] = 1; /* (no human: one observer view, fighter 0's) */
    }
    for (f = 0; f < 4; f++) {
        sViewLayout[f] = -1;
        if (shown[f]) {
            n++;
            if (a < 0) {
                a = f;
            } else if (b < 0) {
                b = f;
            }
        }
    }
    if (n == 1) {
        sViewLayout[a] = TT_LAYOUT_FULL;
    } else if (n == 2) {
        if ((a & 1) != (b & 1)) {
            sViewLayout[a] = (a & 1) ? TT_LAYOUT_RIGHT : TT_LAYOUT_LEFT;
            sViewLayout[b] = (b & 1) ? TT_LAYOUT_RIGHT : TT_LAYOUT_LEFT;
        } else {
            sViewLayout[a] = TT_LAYOUT_LEFT;
            sViewLayout[b] = TT_LAYOUT_RIGHT;
        }
    } else {
        for (f = 0; f < 4; f++) {
            if (shown[f]) {
                sViewLayout[f] = shown[f ^ 2] ? TT_LAYOUT_QUAD0 + f : ((f & 1) ? TT_LAYOUT_RIGHT : TT_LAYOUT_LEFT);
            }
        }
    }
    sViewLayoutReady = 1;
}

int Bt3TagTeam_ViewLayout(int v) {
    if (v < 0 || v >= 4) {
        return -1;
    }
    if (sViewerF >= 0) { /* (part 151: the replay viewer's drawing) */
        return v == 0 ? TT_LAYOUT_FULL : -1;
    }
    if (!sViewLayoutReady) {
        Bt3TagTeam_BuildLayout();
    }
    return sViewLayout[v];
}

/* (part 145) the view owner table (above): the fighter that owns view v (v itself in every fight without a human in slot
   4), the view fighter f owns (-1: none), and whether the table is not the identity. Asked from the fight's fixed setup
   every time (nothing cached here, so no layout is built early). */
int Bt3TagTeam_ViewRemap(void) {
    return Bt3TagTeam_RemapNow();
}

int Bt3TagTeam_ViewOwner(int v) {
    if (sViewerF >= 0 && v == 0) { /* (part 151) */
        return sViewerF;
    }
    if (v < 0 || v >= 4 || !Bt3TagTeam_RemapNow()) {
        return v;
    }
    return kViewOwnerRemap[v];
}

int Bt3TagTeam_FighterView(int f) {
    int v;
    if (sViewerF >= 0) { /* (part 151) */
        return f == sViewerF ? 0 : -1;
    }
    if (!Bt3TagTeam_RemapNow()) {
        return f >= 0 && f < 4 ? f : -1;
    }
    for (v = 0; v < 4; v++) {
        if (kViewOwnerRemap[v] == f) {
            return v;
        }
    }
    return -1;
}

int Bt3TagTeam_ViewShown(int v) {
    return Bt3TagTeam_ViewLayout(v) >= 0;
}

int Bt3TagTeam_ViewIsHalf(int v) {
    int l = Bt3TagTeam_ViewLayout(v);
    return l == TT_LAYOUT_LEFT || l == TT_LAYOUT_RIGHT;
}

int Bt3TagTeam_ViewIsFull(int v) {
    return Bt3TagTeam_ViewLayout(v) == TT_LAYOUT_FULL;
}

/* The column of view v: 0 left, 1 right, -1 the whole width (a full-screen view). A view not shown: v & 1. */
int Bt3TagTeam_ViewCol(int v) {
    int l = Bt3TagTeam_ViewLayout(v);
    if (l == TT_LAYOUT_FULL) {
        return -1;
    }
    if (l == TT_LAYOUT_LEFT) {
        return 0;
    }
    if (l == TT_LAYOUT_RIGHT) {
        return 1;
    }
    return v & 1;
}

/* View v's rectangle in the GS coordinates of the game's 2D (the screen 0x7000..0x9000 x 0x7200..0x8E00, 16 per pixel):
   a quadrant 0x1000 x 0xE00, a full-height half 0x1000 x 0x1C00, the whole screen. */
void Bt3TagTeam_ViewRectGs(int v, int *x0, int *y0, int *x1, int *y1) {
    int col = Bt3TagTeam_ViewCol(v);
    if (col < 0) {
        *x0 = 0x7000;
        *x1 = 0x9000;
    } else {
        *x0 = 0x7000 + col * 0x1000;
        *x1 = *x0 + 0x1000;
    }
    if (col < 0 || Bt3TagTeam_ViewIsHalf(v)) {
        *y0 = 0x7200;
        *y1 = 0x7200 + 0x1C00;
    } else {
        *y0 = 0x7200 + ((v >> 1) & 1) * 0xE00;
        *y1 = *y0 + 0xE00;
    }
}

/* 1 when the fighter of object objId is seen in a quadrant (a quarter of the screen): its cameras go back as the owner
   set for quadrants (btl_char_cam.c, btl_char_cam_cut.c). 0 for a fighter seen in a half or full screen (the console's
   own framing). A fighter without a view (a hidden CPU): as the shown views (its cuts appear in them): 1 when one of them
   is a quadrant. */
/* (part 221) In a session of 4 copies every copy shows one view, its player's, on the whole screen (battle.c): no
   camera is framed for a quadrant there -- each is framed as the console's full screen, as the one human's view of
   an offline fight against the CPU. The same answer on every copy (the cameras are the fight's). */
int Bt3TagTeam_ObjInQuadrant(int objId) {
    extern int Port_NetOwnFighter(void);
    int f = Bt3TagTeam_FighterOfObj(objId), v;
    int fv = Bt3TagTeam_FighterView(f); /* (part 145: the view fighter f owns; f for 0..3 without the owner table) */
    if (Port_NetOwnFighter() >= 0) {
        return 0;
    }
    if (f >= 0 && f < TT_FIGHTER_MAX && fv >= 0 && Bt3TagTeam_ViewShown(fv)) {
        return Bt3TagTeam_ViewLayout(fv) >= TT_LAYOUT_QUAD0;
    }
    for (v = 0; v < 4; v++) {
        if (Bt3TagTeam_ViewLayout(v) >= TT_LAYOUT_QUAD0) {
            return 1;
        }
    }
    return 0;
}

/* The player's L3: fighter i's target becomes the next living enemy after the current one (fighter order). Nothing
   when there is no other living enemy. */
void Bt3TagTeam_CycleTarget(int i) {
    int cur, k, n;
    if (!Bt3TagTeam_Enabled() || i < 0 || i >= TT_FIGHTER_MAX) {
        return;
    }
    if (Bt3TagTeam_SeqMask(i) != 0 || Bt3TagTeam_InOwnSequence(i) || sTechLock[i] > 0 || sWarHold[i] > 0) {
        /* (6b: no change of target during a sequence: its damage goes to its victim; part 61: nor from the moment a
           technique's input was accepted) */
        if (Bt3TagTeam_TraceRush()) {
            extern int printf(const char *, ...);
            extern int BtlChar_GetFrame(void), BtlAct_GetCurrent(void *chr);
            printf("bt3: rush: fighter %d's change of target refused (locked: action 0x%X, seq %d, launch %d, war %d), fight frame %d%c", i,
                   BtlAct_GetCurrent(BtlChar_Get(i)), sSeqPartner[i], sTechLock[i], sWarHold[i], BtlChar_GetFrame(), 10);
        }
        return;
    }
    n = BtlChar_GetCount();
    cur = Bt3TagTeam_GetOpponent(i);
    for (k = 1; k < n; k++) {
        int j = (cur + k) % n;
        if (Bt3TagTeam_Foes(j, i) && !BtlChar_IsDead(BtlChar_Get(j))) {
            sTarget[i] = j;
            return;
        }
    }
}

/* (part 102, AI_TARGET_SWITCH.md section 5) BT3_TRACE_AITARGET=1 (testing, stdout only): every change of a CPU's target (the one
   its AI follows, Bt3TagTeam_GetOpponent) with its reason, and every 1800 fight frames (1 minute) each CPU's counts since
   the fight started: changes (and per minute), oscillations (back to the target it had before within 300 frames = 10 s),
   frames without a valid target (the one it follows knocked out, absorbed or absent). The reason is the one the AI's own
   choice gave this frame (part 103, sAiReason) or else what the state shows (DEAD: the one it had is out; SEQ: a
   connected sequence; ASSIST; WAR: a counter war; BACK: the one it had before came back; OTHER). Its counters are this
   file's statics (game state, like everything here; they only move with the trace on). */
static int sAiTrOn = -1, sAiTrFight = -1;
static int sAiTrCur[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1}, sAiTrPrev[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1}, sAiTrSince[TT_FIGHTER_MAX], sAiTrChanges[TT_FIGHTER_MAX], sAiTrOsc[TT_FIGHTER_MAX],
           sAiTrInvalid[TT_FIGHTER_MAX], sAiTrFrames[TT_FIGHTER_MAX];
static int sAiReason[TT_FIGHTER_MAX]; /* (part 103) this frame's reason of the AI's own choice, 0 none */
#define AIR_NONE 0
#define AIR_DEAD 1
#define AIR_HIT_BY 2
#define AIR_STALE 3
#define AIR_PIN 4

static const char *Bt3TagTeam_AiReasonName(int r) {
    switch (r) {
    case AIR_DEAD:
        return "DEAD";
    case AIR_HIT_BY:
        return "HIT_BY";
    case AIR_STALE:
        return "STALE";
    case AIR_PIN:
        return "PIN";
    }
    return "?";
}

int Bt3TagTeam_AiTraceOn(void) {
    extern char *getenv(const char *name);
    if (sAiTrOn < 0) {
        sAiTrOn = getenv("BT3_TRACE_AITARGET") != 0;
    }
    return sAiTrOn;
}

static int Bt3TagTeam_ValidEnemy(int i, int t) {
    return t >= 0 && t < TT_FIGHTER_MAX && t < BtlChar_GetCount() && Bt3TagTeam_Foes(t, i) && !Bt3TagTeam_Absent(t) && !BtlChar_IsDead(BtlChar_Get(t));
}

/* Called by btl_ai_mgr.c for each CPU whose AI ran this frame (aiObj: its AI side, the object id its AI uses). */
void Bt3TagTeam_AiTargetObserve(int i, int aiObj) {
    extern int printf(const char *, ...);
    extern int BtlChar_GetFrame(void);
    int frame, t, k;
    if (!Bt3TagTeam_Enabled() || !Bt3TagTeam_AiTraceOn() || i < 0 || i >= TT_FIGHTER_MAX) {
        return;
    }
    frame = BtlChar_GetFrame();
    if (frame < sAiTrFight) { /* (a new fight) */
        for (k = 0; k < TT_FIGHTER_MAX; k++) {
            sAiTrCur[k] = sAiTrPrev[k] = -1;
            sAiTrSince[k] = sAiTrChanges[k] = sAiTrOsc[k] = sAiTrInvalid[k] = sAiTrFrames[k] = 0;
        }
    }
    if (sAiTrFrames[i] == 0) {
        printf("bt3: aitarget: fighter %d: AI side (object) %d, fighter's object %d, AI opponent object %d (controller %d)%c", i,
               aiObj, BtlChar_GetObjId(i), BtlAi_PortOpp(aiObj), BtlAi_PortOppIdx(aiObj), 10);
    }
    sAiTrFight = frame;
    sAiTrFrames[i]++;
    t = Bt3TagTeam_GetOpponent(i);
    if (!Bt3TagTeam_ValidEnemy(i, t)) {
        sAiTrInvalid[i]++;
    }
    if (t != sAiTrCur[i]) {
        if (sAiTrCur[i] >= 0) {
            const char *why;
            int old = sAiTrCur[i];
            sAiTrChanges[i]++;
            if (t == sAiTrPrev[i] && frame - sAiTrSince[i] < 300) {
                sAiTrOsc[i]++;
            }
            if (sAiReason[i] != AIR_NONE) {
                why = Bt3TagTeam_AiReasonName(sAiReason[i]);
            } else if (!Bt3TagTeam_ValidEnemy(i, old)) {
                why = "DEAD";
            } else if (sSeqPartner[i] == t) {
                why = "SEQ";
            } else if (sAssistOf[i] >= 0) {
                why = "ASSIST";
            } else if (sWarHold[i] > 0) {
                why = "WAR";
            } else if (t == sAiTrPrev[i]) {
                why = "BACK";
            } else {
                why = "OTHER";
            }
            printf("bt3: aitarget: fight frame %d fighter %d target %d -> %d (%s)%c", frame, i, old, t, why, 10);
        }
        sAiTrPrev[i] = sAiTrCur[i];
        sAiTrCur[i] = t;
        sAiTrSince[i] = frame;
    }
    sAiReason[i] = AIR_NONE;
    if (frame > 0 && frame % 1800 == 0) {
        printf("bt3: aitarget: summary fight frame %d fighter %d: changes %d (%d.%d per minute), oscillations %d, frames without a "
               "valid target %d of %d%c",
               frame, i, sAiTrChanges[i], sAiTrChanges[i] * 1800 / (sAiTrFrames[i] ? sAiTrFrames[i] : 1),
               sAiTrChanges[i] * 18000 / (sAiTrFrames[i] ? sAiTrFrames[i] : 1) % 10, sAiTrOsc[i], sAiTrInvalid[i], sAiTrFrames[i], 10);
    }
}

/* (part 103, AI_TARGET_SWITCH.md: the CPU's change of target, the PS2 mod's patch 120 decided by the user) Before its AI
   thinks (btl_ai_mgr.c, before the sight pair), a CPU with its AI on and two or more enemies standing may change the
   target it follows. Only this file's sTarget is written; the AI's tree is untouched and reads the new target through
   AI_OPP in the same frame. In order:
   1. locks: no change while it is in a sequence or assist (SeqMask), in a technique / skill / rush / camera cut of its own,
      from the moment a technique's input was accepted (sTechLock), in a counter war, assisting, while its team's fusion
      is asked / danced / undone, while it revives its teammate, while one view fills the screen (a cinematic, a
      transformation, the fusion's dance), and for 1 s after each hit it lands (its combo). While locked the "no contact"
      count does not grow;
   2. (every fighter, Bt3TagTeam_PinTargets) a target knocked out, absorbed or absent is replaced by the enemy the game
      falls back on, and kept: the user's Q3, a revived fighter does not get its attackers back (the PS2 mod's patch 99);
   3. HIT_BY: an enemy that is not its target hit it, and its target does not have it as target -> that enemy;
   4. STALE: BT3_AITGT_STALE frames without a hit between it and its target (either way) -> the nearest enemy standing
      (when that is another one);
   5. 3 and 4 wait BT3_AITGT_COOLDOWN frames after its last change by 3 or 4.
   The PS2 mod's values were 360 / 180 frames of the battle loop, which runs 30 times per second (the battle clock,
   btl_seq.c BtlClock_Tick, adds 34 + 32 + 34 ms every three battle frames: 100 ms / 3): 12 s / 6 s. The user chose 6 s
   and 6 s: 180 / 180 fight frames here (the same 30 per second). No random
   draw (the patch had none either). Game state: this file's statics, reset per fight (Bt3TagTeam_ResetTargets). */
#define BT3_AITGT_STALE 180    /* 6 s */
#define BT3_AITGT_COOLDOWN 180 /* 6 s */
#define BT3_AITGT_COMBO 30     /* 1 s after a hit it lands */
static int sAiHitBy[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1}; /* the enemy whose hit fighter i took last, -1 none (taken by its pass) */
static int sAiContact[TT_FIGHTER_MAX];                  /* fight frame of the last hit between fighter i and the target it follows */
static int sAiSwitched[TT_FIGHTER_MAX];                 /* fight frame of its last change by HIT_BY / STALE */
static int sAiDealt[TT_FIGHTER_MAX];                    /* fight frame of the last hit it landed */

static void Bt3TagTeam_AiReset(void) {
    int i;
    for (i = 0; i < TT_FIGHTER_MAX; i++) { /* (part 130) */
        sAiHitBy[i] = -1;
        sAiContact[i] = 0;
        sAiSwitched[i] = -100000;
        sAiDealt[i] = -100000;
        sAiReason[i] = AIR_NONE;
    }
}

/* (src/battle/btl_char_hit.c BtlHit_ApplyHit) fighter atk's hit is applied to fighter def. */
void Bt3TagTeam_NoteHit(int atk, int def) {
    extern int BtlChar_GetFrame(void);
    int frame;
    if (!Bt3TagTeam_Enabled() || atk < 0 || atk >= TT_FIGHTER_MAX || def < 0 || def >= TT_FIGHTER_MAX || !Bt3TagTeam_Foes(atk, def)) {
        return;
    }
    frame = BtlChar_GetFrame();
    sAiHitBy[def] = atk;
    sAiDealt[atk] = frame;
    if (Bt3TagTeam_GetOpponent(atk) == def) {
        sAiContact[atk] = frame;
    }
    if (Bt3TagTeam_GetOpponent(def) == atk) {
        sAiContact[def] = frame;
    }
}

/* The enemy the game falls back on for fighter i (GetOpponent without a chosen target): the same-slot enemy standing, else
   the other; -1 none standing. */
static int Bt3TagTeam_FallbackEnemy(int i) {
    int other = 1 - Bt3TagTeam_Team(i); /* (part 160: the team table; ranks as GetOpponent) */
    int sameSlot = Bt3TagTeam_FighterAt(other, i < 2 ? 0 : 1), otherSlot = Bt3TagTeam_FighterAt(other, i < 2 ? 1 : 0), k;
    if (sTtUneven) { /* (part 162, MV2: an uneven table, ranks by member as GetOpponent) */
        return Bt3TagTeam_RankedEnemy(i, -1);
    }
    if (i >= 4) { /* (part 130, a 3 vs 3: the same rank first) */
        sameSlot = Bt3TagTeam_FighterAt(other, 2);
        otherSlot = Bt3TagTeam_FighterAt(other, 0);
    }
    if (Bt3TagTeam_ValidEnemy(i, sameSlot)) {
        return sameSlot;
    }
    if (Bt3TagTeam_ValidEnemy(i, otherSlot)) {
        return otherSlot;
    }
    for (k = 0; k < TT_FIGHTER_MAX; k++) { /* (part 130: the third enemy of a 3 vs 3) */
        if (Bt3TagTeam_Team(k) == other && Bt3TagTeam_ValidEnemy(i, k)) {
            return k;
        }
    }
    return -1;
}

/* Rule 2 for every fighter standing (humans too: the Q3 rule is about who is targeted), once per frame. */
void Bt3TagTeam_PinTargets(void) {
    extern int BtlChar_GetFrame(void);
    extern int printf(const char *, ...);
    int i, e;
    if (!Bt3TagTeam_Enabled()) {
        return;
    }
    for (i = 0; i < TT_FIGHTER_MAX && i < BtlChar_GetCount(); i++) {
        if (Bt3TagTeam_Absent(i) || BtlChar_IsDead(BtlChar_Get(i)) || Bt3TagTeam_ValidEnemy(i, sTarget[i])) {
            continue;
        }
        e = Bt3TagTeam_FallbackEnemy(i);
        if (e < 0) {
            continue;
        }
        if (sTarget[i] >= 0 && Bt3TagTeam_AiTraceOn()) {
            printf("bt3: aitarget: fight frame %d fighter %d's target %d is out: kept on %d%c", BtlChar_GetFrame(), i, sTarget[i], e, 10);
        }
        sAiReason[i] = sTarget[i] >= 0 ? AIR_DEAD : AIR_PIN;
        sTarget[i] = e;
    }
}

static int Bt3TagTeam_AiLocked(int i, int frame) {
    extern int BtlFuse_PortBusy(int f), BtlRevive_PortActive(int f);
    extern int BtlScene_IsSingleView(void);
    return Bt3TagTeam_SeqMask(i) != 0 || Bt3TagTeam_InOwnSequence(i) || sTechLock[i] > 0 || sWarHold[i] > 0 || sAssistOf[i] >= 0 ||
           BtlFuse_PortBusy(i) || BtlRevive_PortActive(i) || BtlScene_IsSingleView() || frame - sAiDealt[i] < BT3_AITGT_COMBO;
}

static float Bt3TagTeam_AiDist2(int a, int b) {
    extern void BtlCharApi_GetPos(int objId, float *out);
    float pa[4], pb[4], dx, dy, dz;
    BtlCharApi_GetPos(BtlChar_GetObjId(a), pa);
    BtlCharApi_GetPos(BtlChar_GetObjId(b), pb);
    dx = pa[0] - pb[0];
    dy = pa[1] - pb[1];
    dz = pa[2] - pb[2];
    return dx * dx + dy * dy + dz * dz;
}

/* Rules 1 and 3-5 for CPU fighter i (btl_ai_mgr.c, its AI on and running this frame). */
void Bt3TagTeam_AiRetarget(int i) {
    extern int BtlChar_GetFrame(void);
    extern int printf(const char *, ...);
    int frame, cur, hit, n, k, j, why = AIR_NONE, to = -1;
    if (!Bt3TagTeam_Enabled() || i < 0 || i >= TT_FIGHTER_MAX || BtlChar_GetCount() <= 2 || BtlChar_IsDead(BtlChar_Get(i))) {
        return;
    }
    frame = BtlChar_GetFrame();
    hit = sAiHitBy[i];
    sAiHitBy[i] = -1;
    for (n = 0, k = 0; k < TT_FIGHTER_MAX; k++) { /* (part 130) */
        n += Bt3TagTeam_ValidEnemy(i, k);
    }
    if (n < 2) {
        return; /* (one enemy standing -- 1 vs 2, 2 vs 1, a fused team: nothing to choose) */
    }
    cur = Bt3TagTeam_GetOpponent(i);
    if (hit >= 0 && hit != cur && Bt3TagTeam_ValidEnemy(i, hit) && Bt3TagTeam_GetOpponent(cur) != i) {
        why = AIR_HIT_BY;
        to = hit;
    } else if (frame - sAiContact[i] >= BT3_AITGT_STALE) {
        float best = 0.0f;
        for (k = 0; k < TT_FIGHTER_MAX; k++) { /* (part 130: 3 enemies in a 3 vs 3) */
            if (Bt3TagTeam_ValidEnemy(i, k)) {
                float d = Bt3TagTeam_AiDist2(i, k);
                if (to < 0 || d < best) {
                    best = d;
                    to = k;
                }
            }
        }
        if (to != cur) {
            why = AIR_STALE;
        }
    }
    if (Bt3TagTeam_AiLocked(i, frame)) {
        sAiContact[i] = frame; /* (locked: no "no contact" time) */
        if (why == AIR_HIT_BY && Bt3TagTeam_AiTraceOn()) {
            printf("bt3: aitarget: fight frame %d fighter %d: HIT_BY %d refused (locked: seq %d own %d launch %d war %d assist %d "
                   "dealt %d)%c", frame, i, to, Bt3TagTeam_SeqMask(i) != 0, Bt3TagTeam_InOwnSequence(i), sTechLock[i], sWarHold[i],
                   sAssistOf[i], frame - sAiDealt[i], 10);
        }
        return;
    }
    if (why == AIR_NONE) {
        return;
    }
    if (frame - sAiSwitched[i] < BT3_AITGT_COOLDOWN) {
        if (why == AIR_HIT_BY && Bt3TagTeam_AiTraceOn()) {
            printf("bt3: aitarget: fight frame %d fighter %d: HIT_BY %d refused (cooldown, %d frames left)%c", frame, i, to,
                   BT3_AITGT_COOLDOWN - (frame - sAiSwitched[i]), 10);
        }
        return;
    }
    j = to;
    sTarget[i] = j;
    sAiSwitched[i] = frame;
    sAiContact[i] = frame;
    sAiReason[i] = why;
}

/* 1 when fighter i is out of the fight (BtlChar_IsDead). */
int Bt3TagTeam_IsOut(int i) {
    if (i < 0 || i >= BtlChar_GetCount()) { /* (part 130: no such fighter, e.g. a 3 vs 3's f ^ 2 = 6 / 7: out, never read past the roster) */
        if (Bt3TagTeam_TraceSix()) {
            extern int printf(const char *, ...);
            printf("bt3: six: IsOut(%d) refused (%d fighters)%c", i, BtlChar_GetCount(), 10);
        }
        return 1;
    }
    return BtlChar_IsDead(BtlChar_Get(i));
}

int Bt3TagTeam_RosterIndex(int fighterIndex) {
    return (fighterIndex >= 2 && Bt3TagTeam_HasMember(fighterIndex)) ? Bt3TagTeam_Member(fighterIndex) : 0; /* (part 130: member 2 for 4 / 5; part 160: the member table) */
}

/* Phase 1, sub-step 6b (victory): a team is out when every fighter of it is (fighter i belongs to team i % 2; a
   fighter 2 / 3 counts only with a real pair). BtlCtrl_IsTeamDead(f) looks at fighter f's own members. */
extern int BtlCtrl_IsTeamDead(int fighter);
int Bt3TagTeam_FfaWinner(void);
int Bt3TagTeam_IsTeamOut(int team) {
    int f;
    if (Bt3TagTeam_Ffa()) { /* (part 125, the ISO's CAVE_FFA_Gate: out when none stands, or one does and it is not this side's) */
        int alive = 0, who = -1;
        for (f = 0; f < BtlChar_GetCount() && f < TT_FIGHTER_MAX; f++) {
            if (!Bt3TagTeam_Absent(f) && !BtlCtrl_IsTeamDead(f)) {
                alive++;
                who = f;
            }
        }
        return alive == 0 || (alive == 1 && who % 2 != team);
    }
    for (f = 0; f < BtlChar_GetCount() && f < TT_FIGHTER_MAX; f++) { /* (part 160: the team table, members in fighter order) */
        if (Bt3TagTeam_Team(f) != team) {
            continue;
        }
        if (Bt3TagTeam_Member(f) > 0 && !Bt3TagTeam_HasMember(f)) { /* (part 130: member 2 too) */
            break;
        }
        if (!BtlCtrl_IsTeamDead(f)) {
            return 0;
        }
    }
    return 1;
}

/* The team's health for a time up: the sum of its fighters' health (the owner's rule: the team with more total health
   wins), each fighter's members included. */
extern int BtlMember_PortTotalHealth(void *chr);
int Bt3TagTeam_TeamHealth(int team) {
    int f, sum = 0;
    if (Bt3TagTeam_Ffa()) { /* (part 125: the most health of the side's fighters standing; the time up's own: FfaTimeUp) */
        int best = 0;
        for (f = team; f < BtlChar_GetCount() && f < TT_FIGHTER_MAX; f += 2) {
            if (!Bt3TagTeam_Absent(f) && !BtlCtrl_IsTeamDead(f) && BtlMember_PortTotalHealth(BtlChar_Get(f)) > best) {
                best = BtlMember_PortTotalHealth(BtlChar_Get(f));
            }
        }
        return best;
    }
    for (f = 0; f < BtlChar_GetCount() && f < TT_FIGHTER_MAX; f++) { /* (part 160: the team table, members in fighter order) */
        if (Bt3TagTeam_Team(f) != team) {
            continue;
        }
        if (Bt3TagTeam_Member(f) > 0 && !Bt3TagTeam_HasMember(f)) { /* (part 130: member 2 too) */
            break;
        }
        sum += BtlMember_PortTotalHealth(BtlChar_Get(f));
    }
    return sum;
}

/* (part 125) The free-for-all's PERFECT, per fighter (the p119 rule with a team of one): each fighter that lost health in
   the fight is marked; the K.O. is PERFECT when the winner never was. Game state (cleared at each fight's start). */
void Bt3TagTeam_FfaNoteHurt(int f) {
    if (f >= 0 && f < TT_FIGHTER_MAX) {
        sFfaHurt[f] = 1;
    }
}

int Bt3TagTeam_FfaPerfect(void) {
    int w = Bt3TagTeam_FfaWinner();
    return w >= 0 && !sFfaHurt[w];
}

/* (part 125) The free-for-all's winner: the one fighter standing, else the standing one with the most health, -1 when none
   stands. The game has no draw for it (the user): a tie of the most health at the time up is drawn among the tied
   fighters with the game's own random numbers (Rand_Range: deterministic, game state), once, by Bt3TagTeam_FfaTimeUp at
   the moment the time runs out (btl_seq.c), and kept for the fight (sFfaPick); asked before that, a tie gives the lower
   fighter number (no random number is drawn during the fight). */
static int sFfaPick = -1;

void Bt3TagTeam_FfaResetPick(void) {
    sFfaPick = -1;
}

static int Bt3TagTeam_FfaTied(int *tied, int *bestHp) {
    int f, n = 0;
    *bestHp = -1;
    for (f = 0; f < BtlChar_GetCount() && f < TT_FIGHTER_MAX; f++) {
        if (!Bt3TagTeam_Absent(f) && !BtlCtrl_IsTeamDead(f)) {
            int hp = BtlMember_PortTotalHealth(BtlChar_Get(f));
            if (hp > *bestHp) {
                *bestHp = hp;
                n = 0;
            }
            if (hp == *bestHp) {
                tied[n++] = f;
            }
        }
    }
    return n;
}

int Bt3TagTeam_FfaWinner(void) {
    int tied[4], hp, n = Bt3TagTeam_FfaTied(tied, &hp), k;
    if (n == 0) {
        return -1;
    }
    for (k = 0; k < n; k++) {
        if (tied[k] == sFfaPick) {
            return sFfaPick;
        }
    }
    return tied[0];
}

/* The time is up (btl_seq.c BtlSeq_CheckBattleEnd, before the game judges by the sides' health): the winner is the
   fighter with the most health (a tie drawn now, once); its side gets its health and the other side none, so the game's
   own judgement gives that side the win (never its draw). */
void Bt3TagTeam_FfaTimeUp(float *health) {
    extern unsigned Rand_Range(unsigned n);
    extern int printf(const char *, ...);
    int tied[4], hp, n = Bt3TagTeam_FfaTied(tied, &hp), w;
    if (n == 0) {
        return;
    }
    if (n > 1) {
        sFfaPick = tied[Rand_Range((unsigned)n)];
        printf("bt3: free-for-all: time up, %d fighters tied on %d health: fighter %d drawn as the winner%c", n, hp, sFfaPick, 10);
    }
    w = n > 1 ? sFfaPick : tied[0];
    health[w % 2] = (float)hp;
    health[(w % 2) ^ 1] = 0.0f;
    printf("bt3: free-for-all: time up: fighter %d wins with %d health%c", w, hp, 10);
}

/* Phase 1, sub-step 6b (spectator camera, owner's decision): a fighter knocked out while its team still stands
   watches another fighter: its quadrant shows that fighter's own camera (lock-on and cinematics included,
   btl_cam.c BtlCam_UpdateView) and its HUD's other panel that fighter (hud_a.c). It starts 60 frames after the
   knockout on its partner (or, with the partner down too, the first fighter standing after it), and Left / Right
   on its controller cycle through the fighters standing, in fighter order (the others only: never itself; a
   watched fighter knocked out passes to the next standing one). Simulation state (this file's statics are in the
   saved state, port/tools/make_state.py): the same on both machines online and after a rollback. */
static int sSpectate[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1}, sOutFrames[TT_FIGHTER_MAX];
extern int BtlInput_IsPressed(void *chr, unsigned mask);
#define SPEC_LEFT 0x40  /* BTLB_LEFT: d-pad or stick */
#define SPEC_RIGHT 0x80 /* BTLB_RIGHT */

/* (part 133, A3) the fighters a spectator's cycle goes through: 4, or all of them in a 3 vs 3 (6). Never below 4, so every
   fight of 4 or fewer fighters cycles exactly as before. */
static int Bt3TagTeam_CycleCount(void) {
    int n = BtlChar_GetCount();
    return n > 4 && n <= TT_FIGHTER_MAX ? n : 4;
}

static int Bt3TagTeam_NextStanding(int self, int from, int step) {
    int k, f, n = Bt3TagTeam_CycleCount();
    for (k = 1; k <= n; k++) {
        f = ((from + step * k) % n + n) % n;
        if (f != self && f < BtlChar_GetCount() && !Bt3TagTeam_IsOut(f)) {
            return f;
        }
    }
    return -1;
}

/* (part 135, 3v3 B2, user decision 2: a revive is for the teammate who died FIRST; random -- the game's Rand_Range -- when
   two died in the same frame) The order of the knock-outs: sDeathKey[f] > 0 while fighter f is knocked out (a smaller
   key died earlier), 0 standing. Kept once a fight frame here (sim state, this file's statics are saved / rewound),
   cleared per fight (Bt3TagTeam_ResetTargets). The random draw is made only in a fight of more than 4 fighters (two
   teammates of one team knocked out in the same frame, the only case with a choice), so every 2 vs 2 draws nothing. */
static int sDeathKey[TT_FIGHTER_MAX], sDeathNext;

static void Bt3TagTeam_DeathReset(void) {
    int f;
    for (f = 0; f < TT_FIGHTER_MAX; f++) {
        sDeathKey[f] = 0;
    }
    sDeathNext = 0;
}

int Bt3TagTeam_DeathKey(int f) {
    return f >= 0 && f < TT_FIGHTER_MAX ? sDeathKey[f] : 0;
}

static void Bt3TagTeam_UpdateDeaths(void) {
    extern unsigned Rand_Range(unsigned n);
    extern char *getenv(const char *name);
    extern int printf(const char *, ...);
    extern int BtlChar_GetFrame(void);
    int f, team, k, fresh[TT_FIGHTER_MAX], n;
    if (!Bt3TagTeam_Enabled()) {
        return;
    }
    for (f = 0; f < TT_FIGHTER_MAX && f < BtlChar_GetCount(); f++) {
        if (sDeathKey[f] > 0 && !Bt3TagTeam_IsOut(f)) {
            sDeathKey[f] = 0; /* (up again: revived, or "fight again") */
        }
    }
    for (team = 0; team < 2; team++) {
        n = 0;
        for (f = 0; f < TT_FIGHTER_MAX && f < BtlChar_GetCount(); f++) { /* (part 160: the team table) */
            if (Bt3TagTeam_Team(f) == team && sDeathKey[f] == 0 && !Bt3TagTeam_Absent(f) && Bt3TagTeam_IsOut(f)) {
                fresh[n++] = f;
            }
        }
        if (n >= 2 && BtlChar_GetCount() > 4) { /* (a tie: a random order, the game's generator) */
            int first = (int)Rand_Range((unsigned)n), t = fresh[0];
            fresh[0] = fresh[first];
            fresh[first] = t;
            if (getenv("BT3_TRACE_REVIVE") != 0) {
                printf("bt3: revive: fighters of team %d knocked out in the same frame: fighter %d drawn first, fight frame %d%c", team,
                       fresh[0], BtlChar_GetFrame(), 10);
            }
        }
        for (k = 0; k < n; k++) {
            sDeathKey[fresh[k]] = ++sDeathNext;
        }
    }
}

void Bt3TagTeam_UpdateSpectators(void) {
    int f;
    Bt3TagTeam_UpdateDeaths(); /* (part 135) */
    for (f = 0; f < TT_FIGHTER_MAX; f++) { /* (part 130) */
        if (!Bt3TagTeam_Enabled() || f >= BtlChar_GetCount() || !(Bt3TagTeam_HasPair(Bt3TagTeam_Side(f)) || Bt3TagTeam_Ffa()) ||
            Bt3TagTeam_Absent(f) || !Bt3TagTeam_IsOut(f)) { /* (part 125: in a free-for-all every knocked-out fighter watches) */
            sSpectate[f] = -1;
            sOutFrames[f] = 0;
            continue;
        }
        if (sSeqPartner[f] >= 0) {
            /* (playtest 2026-11-09f #4: knocked out in the middle of a connected sequence, an ultimate rush above all: its
               quadrant keeps the sequence's camera until the sequence is over, then the 60 frames, then the spectator) */
            sOutFrames[f] = 0;
            continue;
        }
        if (sOutFrames[f] < 60) {
            sOutFrames[f]++;
            continue;
        }
        if (sSpectate[f] < 0 || Bt3TagTeam_IsOut(sSpectate[f])) {
            /* (part 125: no partner in the free-for-all: the next fighter standing; part 134: the first teammate standing, in
               fighter order -- with 2 a side the old f ^ 2) */
            int partner = f, mates[TT_FIGHTER_MAX], nm = Bt3TagTeam_Ffa() ? 0 : Bt3TagTeam_Teammates(f, mates), k;
            for (k = 0; k < nm; k++) {
                if (!Bt3TagTeam_IsOut(mates[k])) {
                    partner = mates[k];
                    break;
                }
            }
            sSpectate[f] = (sSpectate[f] < 0 && partner != f && !Bt3TagTeam_IsOut(partner)) ? partner
                         : Bt3TagTeam_NextStanding(f, sSpectate[f] < 0 ? f : sSpectate[f], 1);
        }
        {   /* (playtest 2026-11-09c: a knocked-out CPU's injected input cycled its quadrant's camera all the time. Only a
               HUMAN fighter's quadrant follows Left / Right; a CPU's stays on the camera chosen above (its partner while
               standing). Nothing is kept: when a fighter stands again, sSpectate goes back to -1 above.) */
            extern int BtlCharApi_IsInputInjected(int objId);
            if (BtlCharApi_IsInputInjected(BtlChar_GetObjId(f))) {
                continue;
            }
        }
        if (BtlInput_IsPressed(BtlChar_Get(f), SPEC_RIGHT)) {
            sSpectate[f] = Bt3TagTeam_NextStanding(f, sSpectate[f] < 0 ? f : sSpectate[f], 1);
        } else if (BtlInput_IsPressed(BtlChar_Get(f), SPEC_LEFT)) {
            sSpectate[f] = Bt3TagTeam_NextStanding(f, sSpectate[f] < 0 ? f : sSpectate[f], -1);
        }
    }
    {   /* (part 145, BT3_TRACE_VIEWS, testing) each change of what a view shows (its owner, or the fighter it watches) */
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        extern int BtlChar_GetFrame(void);
        extern int Bt3TagTeam_ViewFighterOwn(int view), Bt3TagTeam_ViewOwner(int v);
        static int on = -1, last[4] = {-9, -9, -9, -9};
        int v;
        if (on < 0) {
            on = getenv("BT3_TRACE_VIEWS") != 0;
        }
        for (v = 0; on && v < 4; v++) {
            int w = Bt3TagTeam_ViewFighterOwn(v);
            if (w != last[v]) {
                printf("bt3: views: view %d (owner fighter %d) shows fighter %d, fight frame %d%c", v, Bt3TagTeam_ViewOwner(v), w,
                       BtlChar_GetFrame(), 10);
                last[v] = w;
            }
        }
    }
}

/* Part 73, the COM-vs-COM spectator (playtest 2026-11-12): in a match setup without any human fighter (`com`, any all-CPU
   setup) the one full-screen view (view 0) follows the fighter the person picks with controller 1: R1 / D-pad right the
   next fighter, L1 / D-pad left the previous one (knocked-out fighters skipped; a followed fighter knocked out passes to
   the next standing one after 1 s; part 133: the cycle goes through all six fighters of a 3 vs 3, fighters 4 / 5 have
   no view of their own, so view 0 shows their camera and bank 4 / 5 of the HUD, hud_a.c). Nothing of the fight reads it: it only chooses the camera, the effects shown "in its
   fighter's view" and the full-screen arbitration of view 0, all drawing; it is not part of the game's state and differs
   freely between machines (a match setup is never online). BT3_TEST_FOLLOW_EVERY=<n> (testing): "next" every n fight
   frames, without a controller. sFollow -1: no spectator. */
static int sFollow = -1, sFollowReady, sFollowOut;

static int Bt3TagTeam_SpectatorMatch(void) {
    int f;
    if (!Bt3Match_Active() || !Bt3TagTeam_Enabled() || BtlChar_GetCount() < 4) {
        return 0;
    }
    for (f = 0; f < BtlChar_GetCount() && f < TT_FIGHTER_MAX; f++) { /* (part 134: every fighter) */
        if (!Bt3TagTeam_Absent(f) && Bt3Match_IsHuman(f)) {
            return 0;
        }
    }
    return 1;
}

int Bt3TagTeam_PortFollowed(void) {
    if (sViewerF >= 0) { /* (part 151: the replay viewer's fighter, for its HUD) */
        return sViewerF;
    }
    return sFollow;
}

/* (part 121) The match setup was set or cleared at run time (the Tag Team menu's fights, bt3_match.c): the views'
   layout is built again for the next fight, and the spectator starts again on fighter 0. Presentation only. */
void Bt3TagTeam_PortMatchChanged(void) {
    sViewLayoutReady = 0;
    sFollow = -1;
    sFollowOut = 0;
}

/* Once a battle frame, before the cameras (Battle_Update): the spectator's choice. */
void Bt3TagTeam_PortUpdateFollow(void) {
    extern int Pad_IsPressed(int pad, unsigned mask);
    extern char *getenv(const char *name);
    extern int atoi(const char *s);
    extern int BtlChar_GetFrame(void), printf(const char *, ...);
    static int every = -1, lastFrame = -1;
    int step = 0, f;

    if (!sFollowReady) {
        sFollowReady = 1;
        every = getenv("BT3_TEST_FOLLOW_EVERY") != 0 ? atoi(getenv("BT3_TEST_FOLLOW_EVERY")) : 0;
    }
    if (!Bt3TagTeam_SpectatorMatch()) {
        sFollow = -1;
        return;
    }
    if (sFollow < 0) {
        sFollow = 0;
        sFollowOut = 0;
    }
    if (Pad_IsPressed(0, 0x800 | 0x20)) { /* PAD_R1 | PAD_RIGHT */
        step = 1;
    } else if (Pad_IsPressed(0, 0x400 | 0x80)) { /* PAD_L1 | PAD_LEFT */
        step = -1;
    }
    {   /* (part 151) the spectator's choice changes the fight (view 0's full-screen arbitration, which the AI's target lock
           reads): a Tag Team recording keeps it, and a recording played back takes it from there, never from the live pad
           (whose L1 / R1 / Left / Right are the replay viewer's then: bt3_ttrec.c) */
        extern int Bt3TtRec_FollowStep(int step);
        step = Bt3TtRec_FollowStep(step);
    }
    f = BtlChar_GetFrame();
    if (every > 0 && f > 0 && f % every == 0 && f != lastFrame) {
        step = 1;
    }
    lastFrame = f;
    if (Bt3TagTeam_IsOut(sFollow)) {
        if (++sFollowOut >= 60 && step == 0) {
            step = 1;
        }
    } else {
        sFollowOut = 0;
    }
    if (step != 0) {
        int k, n = sFollow, m = Bt3TagTeam_CycleCount(); /* (part 133: all six fighters in a 3 vs 3) */
        for (k = 1; k <= m; k++) {
            int c = ((sFollow + step * k) % m + m) % m;
            if (!Bt3TagTeam_IsOut(c) && !Bt3TagTeam_Absent(c)) {
                n = c;
                break;
            }
        }
        if (n != sFollow && getenv("BT3_TRACE_FOLLOW") != 0) { /* (testing) */
            extern unsigned gGsFrame; /* (the picture number BT3_SHOT_FROM / _TO count) */
            printf("bt3: follow: fighter %d -> %d at fight frame %d picture %u%c", sFollow, n, f, gGsFrame, 10);
        }
        sFollow = n;
        sFollowOut = 0;
    }
}

/* The fighter whose camera view `view` shows by the game's own rules: its own, or the one it watches (above). The HUD's
   panels use this one (the spectator does not change them). */
int Bt3TagTeam_ViewOwner(int v), Bt3TagTeam_ViewRemap(void);
int Bt3TagTeam_ViewFighterOwn(int view) {
    int o = Bt3TagTeam_ViewOwner(view); /* (part 145: the view's owner fighter; = view without the owner table) */
    return view >= 0 && view < 4 && o >= 0 && o < TT_FIGHTER_MAX && sSpectate[o] >= 0 ? sSpectate[o] : o;
}

/* (part 145) the fighter whose camera fighter f's own view shows: the one it watches when knocked out, else itself (the HUD's
   other panel, hud_a.c). Fighters 4 / 5 only with the view owner table (before, they had no view: themselves). */
int Bt3TagTeam_FighterWatches(int f) {
    if (f < 0 || f >= TT_FIGHTER_MAX || (f >= 4 && !Bt3TagTeam_ViewRemap())) {
        return f;
    }
    return sSpectate[f] >= 0 ? sSpectate[f] : f;
}

/* The fighter whose camera view `view` shows: its own, the one it watches (above), or for the spectator's view 0 the
   fighter followed. Drawing / camera only. */
int Bt3TagTeam_ViewFighter(int view) {
    if (view == 0 && sViewerF >= 0) { /* (part 151) */
        return Bt3TagTeam_ViewFighterOwn(0);
    }
    if (view == 0 && sFollow >= 0) {
        return sFollow;
    }
    return Bt3TagTeam_ViewFighterOwn(view);
}

/* Playtest 2026-11-09d #1, a safe exit: once a fight frame (BtlChars_UpdateInput), while fighting. The demo camera (a
   technique's cut, a clash's) only plays with Tag Team inside a connected sequence or a clash, which hold it in their
   own quadrants; one left playing for 10 s of fight with neither (a cut whose sequence ended under it) is stopped, so
   the screen and the fighters are not held by it. Counted in fight frames (the game's state: deterministic, rewound
   with it); a stage change (the destroyed stage's transition, which plays the demo camera) stops the fight frames
   and is not counted. */
static int sDemoCamAlone;
void Bt3TagTeam_DemoCamGuard(void) {
    extern int DemoCam_PortIsPlaying(void), BtlSeq_GetState(void);
    extern void DemoCam_Stop(void);
    int i, held = 0;

    if (!Bt3TagTeam_Enabled()) {
        return;
    }
    {   /* BT3_TEST_DEMO2=1 (testing N3): while the game's demo camera plays a cinematic of pair 0-1's connected sequence,
           fighters 2-3 are paired and the same animation starts on the second camera for fighter 2: two cinematics at
           once, each in its pair's quadrants (once per sequence of 0-1) */
        extern char *getenv(const char *);
        extern int DemoCam_PortTestSecond(int objId), DemoCam_PortPlaysFor(void *obj), printf(const char *, ...);
        extern void *BtlObj_Get(int id);
        static int on = -1, done;
        if (on < 0) {
            on = getenv("BT3_TEST_DEMO2") != 0;
        }
        if (on && BtlChar_GetCount() == 4) {
            int pl = (DemoCam_PortPlaysFor(BtlObj_Get(Bt3TagTeam_GetRealObjId(0))) || DemoCam_PortPlaysFor(BtlObj_Get(Bt3TagTeam_GetRealObjId(1)))) &&
                     sSeqPartner[0] == 1;
            if (!pl) {
                done = 0;
            } else if (!done && sSeqPartner[2] < 0 && !Bt3TagTeam_IsOut(2) && !Bt3TagTeam_IsOut(3)) {
                Bt3TagTeam_SetPair(2, 3);
                done = 1;
                printf("bt3: test demo2: second cinematic for fighter 2: %d%c", DemoCam_PortTestSecond(Bt3TagTeam_GetRealObjId(2)), 10);
            }
        }
    }
    for (i = 0; i < TT_FIGHTER_MAX && i < BtlChar_GetCount(); i++) {
        if (sSeqPartner[i] >= 0 || sClashWith[i] >= 0) {
            held = 1;
        }
    }
    if (held || !DemoCam_PortIsPlaying() || BtlSeq_GetState() != 3 || Bt3TagTeam_IsTeamOut(0) || Bt3TagTeam_IsTeamOut(1)) {
        sDemoCamAlone = 0;
        return;
    }
    if (++sDemoCamAlone >= 600) {
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        if (getenv("BT3_TRACE_SEQ") != 0) { /* (testing) */
            printf("bt3: demo camera playing 10 s with no sequence: stopped%c", 10);
        }
        DemoCam_Stop();
        sDemoCamAlone = 0;
    }
}

/* Playtest 2026-11-09d #2 (the PS2 mod's patch 52: the real victim, not the target): the fighter that fighter i's
   technique last touched (the effects' fighter pass, eft_det_a.c) and the fight frame it did, so a part of its effect
   that the game places "on the opponent" goes on the fighter actually reached for 1 s, not on i's target. */
void Bt3TagTeam_SetVictim(int i, int victim) {
    extern int BtlChar_GetFrame(void);
    if (i >= 0 && i < TT_FIGHTER_MAX && victim >= 0 && victim < TT_FIGHTER_MAX) {
        sVictim[i] = victim;
        sVictimFrame[i] = BtlChar_GetFrame();
    }
}

/* The object of fighter i's last victim within 1 s, else the object of its target (BtlCharApi_GetOpponentObjId). */
int Bt3TagTeam_VictimObjOf(int objId) {
    extern int BtlChar_GetFrame(void), BtlCharApi_GetOpponentObjId(int objId);
    int i = Bt3TagTeam_Enabled() ? Bt3TagTeam_FighterOfObj(objId) : -1;
    if (i >= 0 && i < TT_FIGHTER_MAX && sVictim[i] >= 0 && BtlChar_GetFrame() - sVictimFrame[i] >= 0 &&
        BtlChar_GetFrame() - sVictimFrame[i] <= 60 && !BtlChar_IsDead(BtlChar_Get(sVictim[i]))) {
        return Bt3TagTeam_GetRealObjId(sVictim[i]);
    }
    return BtlCharApi_GetOpponentObjId(objId);
}

/* Part 76: armour / rank buffs per fighter (the PS2 mod's patches 123 / 123b / 123c / 183 / 130e, the user's "armadura
   de remontada": BUILD_NOTES.md of dbz3_sc-main). Always on with Tag Team (the ISO has no option; T_MODE 2):
   - who: the lone fighter of a 1 vs 2 -- its team has exactly one fighter standing while the other team has two, at the
     moment of the query (a match setup's 2 vs 1 / 1 vs 2 from the start, a 2 vs 2 after a knock-out). A double
     knock-out 2 vs 2 -> 1 vs 1 never gives it; it ends as soon as the 1 vs 2 ends (1 vs 1, or a revive / "fight again");
   - armour (123): the character parameter's ARMOR bit (flag 4, Legendary Broly's) for that fighter: melee hits marked
     "armourable" and ki blasts do not move it (the game's own rule, each absorbed melee hit costs it 2000 ki); (183) the
     hits' armour-break value counts 10 less against it, so nobody breaks it, and the AI's "which of my hits breaks its
     armour" answers none;
   - ranks (123b / 183): +10 melee damage (curve row 4), +10 defence (row 7, damage taken), +10 speed (row 8), +4
     active ki charge (row 0, charging only), +10 damage of beam-type supers (Blast 2 / Ultimate rows 9 / 10, super
     types 0, 1, 2, 3, 7, 9), each over the game's own level and clamped to its -20..80;
   - HUD (123c / 183): the game's own attack / defence / speed / blast icons show "up" (+10). The ISO shows no armour
     icon (the game has none, not even for Broly).
   Game state (PORT_STATE): sBuffExtra (a second source for later mechanics, e.g. a fusion, 0 today); the 1 vs 2 part is
   derived from the fight's state on every query, as the ISO's CAVE_LoneEval. */
static int sBuffExtra[TT_FIGHTER_MAX];

/* The lone fighter of a 1 vs 2 now, -1 none. */
static int Bt3TagTeam_LoneFighter(void) {
    extern int Bt3NewMech_LoneBuffs(void);
    int alive[2] = {0, 0}, who[2] = {-1, -1}, f, t;
    if (!Bt3TagTeam_Enabled() || Bt3TagTeam_FighterCount() != 4 || BtlChar_GetCount() < 4) {
        return -1;
    }
    if (!Bt3NewMech_LoneBuffs() || Bt3TagTeam_Ffa()) { /* (part 125: the option "1 vs 2 buffs"; no teams in a free-for-all) */
        return -1;
    }
    for (f = 0; f < TT_FIGHTER_MAX && f < BtlChar_GetCount(); f++) { /* (part 130) */
        if (Bt3TagTeam_Member(f) > 0 && !Bt3TagTeam_HasMember(f)) { /* (part 160: a non-leader) */
            continue; /* (no fighter there: an absent match slot, or Tag Team without a partner) */
        }
        if (!Bt3TagTeam_IsOut(f)) {
            alive[Bt3TagTeam_Team(f)]++; /* (part 160: the team table) */
            who[Bt3TagTeam_Team(f)] = f;
        }
    }
    for (t = 0; t < 2; t++) {
        if (alive[t] == 1 && alive[t ^ 1] >= 2) { /* (part 130, user decision 4: 1 vs 2 and 1 vs 3) */
            /* (part 112, the user: "the buff icons always show with the fusion") a fused fighter is alone only because its
               teammate is absorbed: with the fusion's buffs off it gets no lone fighter's armour and ranks (and no icons) */
            extern int BtlFuse_PortMerged(int f), Bt3NewMech_FusionBuffs(void);
            if (who[t] >= 0 && !Bt3NewMech_FusionBuffs()) { /* (part 134: any teammate merged; with 2 a side who ^ 2) */
                int mates[TT_FIGHTER_MAX], nm = Bt3TagTeam_Teammates(who[t], mates), k;
                for (k = 0; k < nm; k++) {
                    if (BtlFuse_PortMerged(mates[k])) {
                        return -1;
                    }
                }
            }
            return who[t];
        }
    }
    return -1;
}

/* 1 while fighter f has the lone fighter's armour and buffs (or another source gives them). */
int Bt3TagTeam_Buffed(int f) {
    if (f < 0 || f >= TT_FIGHTER_MAX) {
        return 0;
    }
    return sBuffExtra[f] > 0 || Bt3TagTeam_LoneFighter() == f;
}

/* Rank bonus of fighter f for kind: 0 melee damage / attack icon, 1 defence, 2 speed, 3 beam supers / blast icon,
   4 active ki charge. 0 when not buffed. */
int Bt3TagTeam_BuffRank(int f, int kind) {
    static const int kRank[5] = {10, 10, 10, 10, 4};
    extern int BtlFuse_PortRank(int f, int kind);
    if (kind < 0 || kind > 4) {
        return 0;
    }
    /* (part 95) plus the fusion's: more while fused, the debuff after it (btl_char_action.c) */
    return (Bt3TagTeam_Buffed(f) ? kRank[kind] : 0) + BtlFuse_PortRank(f, kind);
}

/* (part 95) the second source of the armour and buffs: the fused fighter. */
void Bt3TagTeam_SetBuffExtra(int f, int v) {
    if (f >= 0 && f < TT_FIGHTER_MAX) {
        sBuffExtra[f] = v;
    }
}

/* How much less a hit's armour-break value counts against fighter f (patch 183's ARMX), 0 when not buffed. */
int Bt3TagTeam_BuffArmorBreakCut(int f) {
    return Bt3TagTeam_Buffed(f) ? 10 : 0;
}

/* (testing) BT3_TRACE_BUFF: each change of who is buffed. */
void Bt3TagTeam_TraceBuff(void) {
    extern char *getenv(const char *name);
    extern int printf(const char *, ...);
    extern int BtlChar_GetFrame(void);
    static int on = -1, last = -2;
    int lone;
    if (on < 0) {
        on = getenv("BT3_TRACE_BUFF") != 0;
    }
    if (!on) {
        return;
    }
    lone = Bt3TagTeam_LoneFighter();
    if (lone != last) {
        printf("bt3: buff: fight frame %d: lone fighter of a 1 vs 2 now %d (armour + ranks; -1 none)%c", BtlChar_GetFrame(), lone, 10);
        last = lone;
    }
    if (BtlChar_GetFrame() % 150 == 0) { /* (part 136) every 5 s: each fighter's buff source and the game's stat modifiers behind its HUD icons */
        extern int BtlStat_GetMod(void *chr, int stat), BtlFuse_PortRank(int f, int kind);
        int f;
        for (f = 0; f < BtlChar_GetCount() && f < TT_FIGHTER_MAX; f++) {
            void *c = BtlChar_Get(f);
            printf("bt3: buff: frame %d fighter %d out %d buffed %d extra %d fusion ranks %d %d %d %d, game mods %d %d %d %d%c", BtlChar_GetFrame(), f,
                   Bt3TagTeam_IsOut(f), Bt3TagTeam_Buffed(f), sBuffExtra[f], BtlFuse_PortRank(f, 0), BtlFuse_PortRank(f, 1),
                   BtlFuse_PortRank(f, 2), BtlFuse_PortRank(f, 3), BtlStat_GetMod(c, 0), BtlStat_GetMod(c, 1), BtlStat_GetMod(c, 2),
                   BtlStat_GetMod(c, 3), 10);
        }
    }
}
