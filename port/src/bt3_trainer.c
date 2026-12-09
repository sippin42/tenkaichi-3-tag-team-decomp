/* Training menu, part T1 (part 206): the READ-ONLY technique validator. See port/include/bt3_trainer.h and
 * tagteam_pc_port/TRAINING_MENU_RECON.md (sections 3, 6 and "T1 / parte 206").
 *
 * What it does. Fighter 0 (the trainee) against fighter 1 (the dummy), 1 vs 1 fights only, test gate
 * BT3_TRAINER=<id>. For the chosen technique it follows one defence window of the trainee:
 *   - every press that could open it (Bt3Trainer_Windows, end of BtlMove_UpdateDefenseTimers): opened (its length L is
 *     the value the game set) or refused (the window was still counting down to its floor: the anti-mash lock-out);
 *   - every contact where the game would have used that window (Bt3Trainer_Contact, called by the game's own test,
 *     after its decision): ok = the game took the blow through the window.
 * and gives one verdict per contact (tick = fight frame, BtlChar_GetFrame; a press opens the window before the
 * contact of the same tick is tested, so a press at P covers the contacts P .. P + L - 1):
 *   OK         the game took it: P = the press that opened the window (or C itself when a test hook opened it at the
 *              contact: BT3_TEST_ZC / BT3_TEST_DODGE), L = the window it opened
 *   EARLY n    the last press opened a window that had closed: n = C - P - L + 1 ticks too early
 *   LOCKOUT n  the last press was refused by the lock-out: n = ticks it still had to wait (the counter's distance to
 *              its floor); L = the window it would have opened
 *   LATE n     no press before the contact, one within LATE_TICKS after it: n = P - C
 *   FREEZE     no press read and the trainee was frozen (a cinematic, a hit-stop) in the ticks where the press had to be
 *              made: a press during a freeze is not read by the game (P printed as -1)
 * A contact with no press around it and no freeze is not an attempt: nothing is printed. Presses are used once (a press
 * judged for one blow is not judged again for the next). Contacts on consecutive ticks are one blow.
 *
 * Window values: the validator never assumes a length, it uses the one the game opened. The ORIGINAL game's values
 * (the training's rule: New mechanics are always off in it, user decision 7 of 2026-11-22) and what New mechanics
 * (the ranked rules) change, for the per-technique notes of T4 / T5:
 *   id            field    opened by                                   original length          New mechanics (ranked)
 *   counter_z     +0x1070  Up + Square (action 0x26)                   1 tick                   2 ticks for a player
 *                                                                                               (mechanic 1); also
 *                                                                                               against vanish-war
 *                                                                                               blows (mechanic 2)
 *   vanish_melee  +0x1068  Circle (action 0x27) with lock-on (flag 5)  4 / 3 / 2 ticks (health  needs 1 ki bar
 *                                                                      >= 70 % / >= 30 % / less) against war and
 *                                                                                               Dragon Homing blows
 *                                                                                               (mechanic 3)
 *   dodge_super   +0x106C  the same Circle                             2 ticks (4 with flag     +1 tick when opened on
 *                                                                      0x138)                   the first tick after a
 *                                                                                               freeze (mechanic 7): the
 *                                                                                               "-1" powers become "0"
 *   throw_break   +0x1078  the same Circle                             5 ticks                  unchanged
 *   rush_dodge    +0x107C  the same Circle                             2 ticks (4 with 0x138)   unchanged
 *   deflect       +0x1074  Guard + Left / Right (action 0x2B), only    5 ticks                  unchanged
 *                          characters with parameter flags2 0x20
 * Lock-outs (all original, unchanged by New mechanics): the counters run down to -30 (deflect -15) and only a press
 * there opens the window; a press while counting sets counter_z / vanish_melee / dodge_super / rush_dodge back to -1
 * (30 more ticks), throw_break and deflect just ignore it. When a fight has New mechanics on, one note line says so; with
 * deflect, one note line says when fighter 0's character cannot open that window at all.
 *
 * Test hooks and ticks: BT3_TEST_BTN_AT=a (and BTN2) presses from phase a; the pad is sampled before the frame counter
 * moves on, so the press is seen on fight tick a + 1 (a + 2 or later right after a freeze: the first unfrozen tick uses
 * the stale record).
 *
 * Rules: nothing here is game state (not in make_state.py PORT_STATE: not saved, restored or compared); every hook
 * only reads (fighter fields, flags, the input record through the pure readers BtlInput_IsPressed /
 * BtlInput_IsCmdPressed, never BtlInput_TestAction which marks the frame bits); no generator, no HudNotice, nothing
 * drawn in the game's style; skipped while gPortResim (SYNCTEST / rollback replays) and online. Texts: one table by
 * identifier (kText), English for now, ready for a Spanish column (user decision 10). */
#include <stdio.h>
#include <string.h>
#include "bt3_trainer.h"

extern char *getenv(const char *name);
extern int gPortResim;
extern int Port_NetActive(void), Port_NetSession(void);
extern int BtlChar_GetFrame(void);
extern int BtlChar_GetCount(void);
extern int BtlChar_PortRecCtrl(int i); /* (part 240) btl_char_mgr.c: 0x100 = the fighter takes the game's injected (CPU) input */
extern void *BtlChar_Get(int i);
extern int BtlChar_TestFlag(void *chr, int n);
extern int BtlChar_IsFrozen(void *chr);
extern int BtlInput_IsPressed(void *chr, unsigned int mask);
extern int BtlInput_IsCmdPressed(void *chr, unsigned int mask);
extern unsigned int BtlParam_GetFlags2(void *chr);
extern int Bt3TagTeam_Absent(int f);
extern int Bt3NewMech_On(void);

#define LATE_TICKS 10  /* a press this many ticks after a contact still counts as a late try for it */
#define EARLY_TICKS 40 /* a press longer ago than this before a contact is not a try for it */
#define PRESS_MAX 8

/* ---- texts (user decision 10: no fixed phrase in the code; add a language column here) ---- */
enum { TX_LINE, TX_OK, TX_EARLY, TX_LATE, TX_LOCKOUT, TX_FREEZE, TX_UNKNOWN, TX_NEWMECH, TX_NOT1V1, TX_NODEFLECT, TX_COUNT };
static const struct {
    int id;
    const char *key;
    const char *en; /* (es: next) */
} kText[TX_COUNT] = {
    {TX_LINE, "line", "trainer: %s %s, press tick %d contact tick %d window %d"},
    {TX_OK, "ok", "OK"},
    {TX_EARLY, "early", "EARLY %d"},
    {TX_LATE, "late", "LATE %d"},
    {TX_LOCKOUT, "lockout", "LOCKOUT %d"},
    {TX_FREEZE, "freeze", "FREEZE"},
    {TX_UNKNOWN, "unknown", "trainer: unknown technique '%s' (counter_z, vanish_melee, dodge_super, throw_break, rush_dodge, deflect, step)"},
    {TX_NEWMECH, "newmech", "trainer: note: New mechanics are on in this fight: %s's window is theirs, not the original game's (the training keeps them off)"},
    {TX_NOT1V1, "not1v1", "trainer: note: not a 1 vs 1 fight: nothing is validated"},
    {TX_NODEFLECT, "nodeflect", "trainer: note: fighter 0's character cannot open the perfect deflect window (its parameter flags2 lack 0x20)"},
};
static const char *T(int id) {
    return kText[id].en;
}

/* The techniques: test id, window field, its floor, its original length (when it does not depend on the fighter). */
static const struct {
    const char *id;
    int field, floor, len;
} kTech[BT3T_COUNT] = {
    {"vanish_melee", 0x1068, -30, 0}, /* (0: 2 / 3 / 4 by health, given by the caller) */
    {"dodge_super", 0x106C, -30, 0},  /* (0: 2, 4 with flag 0x138) */
    {"counter_z", 0x1070, -30, 1},
    {"deflect", 0x1074, -15, 5},
    {"throw_break", 0x1078, -30, 5},
    {"rush_dodge", 0x107C, -30, 0},   /* (0: 2, 4 with flag 0x138) */
    {"step", 0, 0, 0},                /* (part entren15: no window field; Bt3Trainer_Tick judges it: step_judge) */
};

typedef struct {
    int tick, opened, len, wait, used;
} Press;

static int sOn = -1, sTech;
static int sFrame = -1;           /* the last fight frame a hook saw (a smaller one = a new fight) */
static int sNoted;                /* the fight's notes were given */
static int sDeflectNoted;         /* the deflect note was given in this fight */
static int sLast;                 /* the window's value when last seen (the lock-out's distance at the next press) */
static Press sPress[PRESS_MAX];
static int sPressHead;            /* next slot of the ring */
static int sContact = -1000;      /* the last contact's tick (the same blow on the next tick is not a new one) */
static int sPendC = -1, sPendL;   /* a contact without a press yet: waits LATE_TICKS for one */
static int sFrozenAt = -1000;     /* the last tick fighter 0 was seen frozen */

static char sScreen[2][192];
static volatile int sGen;

/* (part 213) the last verdict, for the scenario runner (TRY's restart) and T3 (Bt3Trainer_LastVerdict) */
static volatile int sVerdictSeq;
static int sVerdict[5]; /* kind (0 OK, 1 EARLY, 2 LATE, 3 LOCKOUT, 4 FREEZE), n, press, contact, window */
static int sc_tech(void); /* the playing / recording scenario's validator (-1 none), below */
static int trainee(void); /* (part 235) the fighter the validator judges: the clip's student (0 without a scenario), below */

static int fid(void *chr) {
    return *(int *)((char *)chr + 8);
}
static int field(void *chr) {
    return *(int *)((char *)chr + kTech[sTech].field);
}

static void reset_fight(void) {
    int i;
    memset(sPress, 0, sizeof sPress);
    for (i = 0; i < PRESS_MAX; i++) {
        sPress[i].used = 1; /* (empty) */
    }
    sPressHead = 0;
    sContact = -1000;
    sPendC = -1;
    sFrozenAt = -1000;
    sNoted = 0;
    sDeflectNoted = 0;
    sLast = kTech[sTech].floor;
}

static void line(const char *text) {
    int g = sGen + 1;
    printf("bt3: %s%c", text, 10);
    snprintf(sScreen[g & 1], sizeof sScreen[0], "bt3: %s", text);
    __sync_synchronize();
    sGen = g;
}

static void verdict(int what, int n, int press, int contact, int len) {
    char v[32], text[192];
    snprintf(v, sizeof v, T(what), n);
    snprintf(text, sizeof text, T(TX_LINE), kTech[sTech].id, v, press, contact, len);
    line(text);
    sVerdict[0] = what - TX_OK;
    sVerdict[1] = n;
    sVerdict[2] = press;
    sVerdict[3] = contact;
    sVerdict[4] = len;
    sVerdictSeq++;
}

/* The gate: BT3_TRAINER names a technique, not a replay pass, not online, a 1 vs 1 fight. Also notices a new fight. */
static int on(void) {
    int f, i, n;
    if (sOn < 0) {
        const char *e = getenv("BT3_TRAINER");
        sOn = 0;
        if (e != NULL && e[0] != '\0') {
            for (i = 0; i < BT3T_COUNT; i++) {
                if (strcmp(e, kTech[i].id) == 0) {
                    sTech = i;
                    sOn = 1;
                }
            }
            if (!sOn) {
                char text[192];
                snprintf(text, sizeof text, T(TX_UNKNOWN), e);
                printf("bt3: %s%c", text, 10);
            }
        }
        if (!sOn && sc_tech() >= 0) { /* (part 213) a scenario names its own validator */
            sTech = sc_tech();
            sOn = 1;
        }
        reset_fight();
    }
    if (!sOn || gPortResim || Port_NetActive() || Port_NetSession()) {
        return 0;
    }
    f = BtlChar_GetFrame();
    if (f < sFrame) {
        reset_fight();
    }
    sFrame = f;
    n = BtlChar_GetCount();
    for (i = 2; i < n; i++) {
        if (!Bt3TagTeam_Absent(i)) {
            if (sNoted != 2) {
                sNoted = 2;
                line(T(TX_NOT1V1));
            }
            return 0;
        }
    }
    if (n < 2) {
        return 0;
    }
    if (!sNoted) {
        sNoted = 1;
        if (Bt3NewMech_On()) {
            char text[192];
            snprintf(text, sizeof text, T(TX_NEWMECH), kTech[sTech].id);
            line(text);
        }
    }
    return 1;
}

/* (part 217, training menu T3) the technique chosen in Ultimate Training's "Advanced techniques" (src/menu/
   port_trainmenu.c), set before its fight: validated as BT3_TRAINER=<id> would (an unknown id: nothing). NULL = back to
   BT3_TRAINER (read again at the next hook; unset = off). Only the gate changes: the validator itself is the same. */
void Bt3Trainer_Select(const char *id) {
    int i;
    if (id == NULL) {
        sOn = -1;
        return;
    }
    sOn = 0;
    for (i = 0; i < BT3T_COUNT; i++) {
        if (strcmp(id, kTech[i].id) == 0) {
            sTech = i;
            sOn = 1;
        }
    }
    sFrame = -1;
    reset_fight();
}

/* The newest press not used yet in ticks [from, to] (covering: only one whose window still covers tick `to`), or NULL. */
static Press *last_press(int from, int to, int covering) {
    int i;
    for (i = 1; i <= PRESS_MAX; i++) {
        Press *p = &sPress[(sPressHead - i + PRESS_MAX * 2) % PRESS_MAX];
        if (!p->used && p->tick >= from && p->tick <= to && (!covering || (p->opened && to - p->tick < p->len))) {
            return p;
        }
    }
    return NULL;
}

/* A contact still waiting gets no press in time: FREEZE if the trainee was frozen when the press was due. The window
   had to open in ticks C - L + 1 .. C; the first tick after a freeze still uses the record sampled when it began (the
   original rule, DODGE_MEASUREMENTS.md section 0), so a freeze that ended at C - L - 1 or later hid that press. */
static void pending_drop(void) {
    if (sPendC >= 0 && sFrozenAt >= sPendC - sPendL - 1 && sFrozenAt <= sPendC) {
        verdict(TX_FREEZE, 0, -1, sPendC, sPendL);
    }
    sPendC = -1;
}

static int nominal(void *chr, int vanishLen) {
    if (kTech[sTech].len > 0) {
        return kTech[sTech].len;
    }
    if (sTech == BT3T_VANISH) {
        return vanishLen;
    }
    return BtlChar_TestFlag(chr, 0x138) ? 4 : 2;
}

void Bt3Trainer_Windows(void *chr, int circle, int vanishLen) {
    int v, press, opened;
    if (sOn == 0 || !on() || fid(chr) != trainee() || sTech == BT3T_STEP) { /* (part entren15: the step has no window) */
        return;
    }
    v = field(chr);
    if (sTech == BT3T_DEFLECT && !sDeflectNoted) {
        sDeflectNoted = 1;
        if (!(BtlParam_GetFlags2(chr) & 0x20)) {
            line(T(TX_NODEFLECT));
        }
    }
    switch (sTech) {
    case BT3T_ZC:
        press = BtlInput_IsPressed(chr, 0x10) && BtlInput_IsPressed(chr, 0x08); /* (action 0x26: Up + Square) */
        break;
    case BT3T_DEFLECT:
        press = BtlInput_IsCmdPressed(chr, 0x80000) && (BtlParam_GetFlags2(chr) & 0x20); /* (action 0x2B) */
        break;
    default:
        press = circle != 0;
        break;
    }
    if (press) {
        Press *p = &sPress[sPressHead];
        opened = (sTech == BT3T_THROW || sTech == BT3T_DEFLECT) ? v == 5 : v > 0;
        p->tick = BtlChar_GetFrame();
        p->opened = opened;
        p->len = opened ? v : nominal(chr, vanishLen);
        p->wait = opened ? 0 : (sLast - kTech[sTech].floor > 0 ? sLast - kTech[sTech].floor : 1);
        p->used = 0;
        sPressHead = (sPressHead + 1) % PRESS_MAX;
        if (sPendC >= 0 && p->tick - sPendC <= LATE_TICKS) {
            p->used = 1;
            verdict(TX_LATE, p->tick - sPendC, p->tick, sPendC, p->len);
            sPendC = -1;
        }
    }
    sLast = v;
}

void Bt3Trainer_Contact(int tech, void *atk, void *def, int ok, int shrink) {
    int c, v;
    Press *p;
    if (sOn == 0 || tech != sTech || !on() || fid(def) != trainee() || (atk != NULL && fid(atk) != 1 - trainee())) {
        return;
    }
    c = BtlChar_GetFrame();
    v = field(def);
    sLast = v;
    if (c == sContact || c == sContact + 1) {
        sContact = c; /* (the same blow) */
        return;
    }
    sContact = c;
    if (sPendC >= 0) {
        pending_drop();
    }
    if (ok) {
        p = last_press(c - EARLY_TICKS, c, 1);
        if (p != NULL) {
            p->used = 1;
            verdict(TX_OK, 0, p->tick, c, p->len);
        } else {
            verdict(TX_OK, 0, c, c, v); /* (opened at the contact by a test hook) */
        }
        return;
    }
    p = last_press(c - EARLY_TICKS, c, 0);
    if (p != NULL && !p->opened) {
        p->used = 1;
        verdict(TX_LOCKOUT, p->wait, p->tick, c, p->len);
    } else if (p != NULL && c - p->tick - (p->len - shrink) + 1 >= 1) {
        p->used = 1;
        verdict(TX_EARLY, c - p->tick - (p->len - shrink) + 1, p->tick, c, p->len);
    } else if (p == NULL) {
        sPendC = c;
        sPendL = sTech == BT3T_VANISH ? 4 : nominal(def, 4); /* (vanish: its longest window, for the freeze test) */
    }
}

static void fix_apply(void *chr); /* (part trainer15, below) */
static int sFixOn;
static void step_judge(void *chr); /* (part entren15, below) */
void Bt3Trainer_Tick(void *chr) {
    if (sFixOn) {
        fix_apply(chr); /* (part trainer15) the clip's fixed gauges; nothing without them */
    }
    if (sOn == 0 || !on()) {
        return;
    }
    if (sTech == BT3T_STEP) {
        step_judge(chr); /* (part entren15) the step: judged by its outcome, in the practice only */
        return;
    }
    if (BtlChar_IsFrozen(BtlChar_Get(trainee()))) {
        sFrozenAt = BtlChar_GetFrame();
    }
    if (fid(chr) == trainee() && sPendC >= 0 && BtlChar_GetFrame() - sPendC > LATE_TICKS) {
        pending_drop();
    }
}

/* (part 226, the user: "saquemos los avisos esos de arriba y abajo que están por encima que quedan feos, los que te dicen
   los ticks y demás") The two testing lines over the picture (this one and PortTrainer_Status) are drawn only with
   BT3_TRAINER_LINES=1 (testing); their stdout lines are unchanged. */
static int lines_on(void) {
    static int on = -1;
    extern int atoi(const char *);
    if (on < 0) {
        on = getenv("BT3_TRAINER_LINES") != NULL && atoi(getenv("BT3_TRAINER_LINES")) == 1;
    }
    return on;
}

int PortTrainer_Text(char *out, int size) {
    static int seen, frames;
    int g;
    if (!lines_on() || sOn != 1 || sGen == 0 || size <= 0) {
        return 0;
    }
    g = sGen;
    __sync_synchronize();
    if (g != seen) {
        seen = g;
        frames = 0;
    }
    if (++frames > 480) { /* (about 8 s of the window's frames after the last line) */
        return 0;
    }
    snprintf(out, (size_t)size, "%s", sScreen[g & 1]);
    return 1;
}

/* =====================================================================================================================
 * Part T2 (part 213): the scenario runner (TRAINING_MENU_RECON.md section 6 "T2" and "T2 / parte 213").
 *
 * A scenario is one clip file of our own (e.g. trainer/<id>.clip; never disc data), recorded from a fight of this port:
 *   header   magic "BT3CLIP", version, the fighters and ticks it holds, the tick its loop starts at (the ticks before it
 *            are the lead-in: played once to set the scene), the fight's set-up key (bt3_ttrec.c Bt3TtRec_ConfigKey: the
 *            battle setup, the 6-slot match setup, the settings and environment lines a replay keeps, New mechanics among
 *            them), the F1 > Tech rules (Bt3Gameplay_CurrentRules), the training rules it was recorded under
 *            (BT3T_RULE_*), New mechanics (always off: a clip recorded with them is refused), the T1 validator id, the
 *            start conditions put at the loop's start (health percent, ki, blast per fighter, -1 = as it is), the build
 *            that recorded it (shown only), and the generators and fight frame at tick 0;
 *   ticks    per tick: the fighters' checksum at the tick's top (bt3_ttrec.c's), the fight frame, the generators at the
 *            tick's top (libc rand, VU0 R, the twister's draws since tick 0: put back at every tick of a playback, as the
 *            Tag Team replays do, because drawing draws from the twister: a window and no window draw differently), and
 *            per fighter the
 *            16-byte record of bt3_ttrec.c (buttons, stick, flags 1 = taken / 8 = fresh sample, target, fresh buttons,
 *            fresh stick).
 * Tick 0 = the fight's first Fight tick (sequence state 3, roster started, not paused); a tick = such an iteration
 * (paused ones and the Ready state do not count). A clip plays only in a fight set up as the one it was recorded in
 * (the key and the rules must be equal; else REFUSED and the fight runs as without it).
 *
 * Modes. WATCH: every fighter takes the clip's record (lead-in and loop), and at the clip's end the trainer's snapshot of
 * the loop's start is put back: the loop repeats exactly (each tick's checksum is compared with the clip's; the first
 * difference of a cycle is reported). TRY: the lead-in from the clip, then fighter 0 (the trainee) from the pad and the
 * others (the dummy) from the clip; the T1 validator judges fighter 0 and RESTART_TICKS (~1 s, user decision 5) after its
 * first verdict of the cycle (or after the clip's end when none came) the snapshot is put back. Past the clip's end a
 * clip fighter gets a neutral record (no buttons, stick centred). REC: nothing is injected; every tick is kept in memory
 * from tick 0 and the loop start / end marks (F8 with BT3_TRAINER_DEV=1, or BT3_TRAINER_REC=<start>:<end> in clip
 * ticks) write the file at the end mark.
 *
 * Rules (user decisions 6 / 7): a scenario plays with the training rules it was recorded under (the game's battle modes
 * 5 / 6: infinite ki and blast, health refilled, no KO; a scenario may turn some off and set gauges at its start:
 * BT3_TRAINER_RULES=training,-ki,... / BT3_TRAINER_START=hp0=30,ki1=0,... when recording); New mechanics always off.
 *
 * The snapshot: one private slot (gs/state.c Port_TasSnap*, with the picture and sound kept as a TAS slot keeps them;
 * never one of the 10 TAS slots, no TAS or recorder line), taken and put back only here, at the top of a battle
 * iteration, never while frames are re-run (gPortResim) and never online. Port_TasSnapLoad does not return: the save
 * returns a second time. A restart drops the battle's Tag Team recording quietly (Bt3TtRec_TrainerLoaded) and tells
 * the SYNCTEST its stretch is not to be compared (Port_SyncTestForget, as a TAS load).
 *
 * Game state: the clip tick and the per-tick samples (bt3_trainer_state.c, PORT_STATE). The clip, the mode, the rules
 * and the snapshot are set before the fight and never change during it (like the settings); the cycle count, the
 * verdicts and the restart tick only decide WHEN the snapshot is put back, which is never done while frames are re-run.
 * ================================================================================================================== */
#include <stdlib.h>
#include <stdint.h>
#define MINIZ_NO_ARCHIVE_WRITING_APIS /* (part entren15: the packed built-in clips; miniz is compiled in gs/net_update.c) */
#define MINIZ_NO_STDIO
#define MINIZ_NO_TIME
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include "../third_party/miniz/miniz.h"
#include <time.h> /* (part 232: the recording mode names its clips by date) */

typedef struct {
    int tick, isTick, sampled[6];
    unsigned int mt[624];
    int mtIdx;
    unsigned int mtDraws, mtBase;
} Bt3TrainerState; /* (bt3_trainer_state.c: the same layout) */
extern uint32_t gPortMtDraws; /* (sys/rand.c: the twister's draws since the start) */
extern uint32_t Rand_Next(void);
extern Bt3TrainerState gBt3TrainerState;

extern int BtlSeq_GetState(void);
extern int BtlChars_PortRecInfo(void);
extern int Battle_GetMode(void);
extern unsigned Bt3TtRec_ConfigKey(void);
extern unsigned Bt3TtRec_ConfigKeyTrainer(void); /* (part 222: without the volume / pace / drawing lines) */
extern uint32_t Bt3TtRec_TickChecksum(void);
extern void Bt3TtRec_TrainerLoaded(void);
extern const char *Bt3TtRec_BuildId(void);
struct Bt3GameplayRulesT2 { uint32_t revision, flags; };
extern struct Bt3GameplayRulesT2 Bt3Gameplay_CurrentRules(void);
extern void BtlMember_PortGauges(void *chr, int *out);
extern void BtlMember_PortFuse(void *chr, int healthMax, int health, int ki);
extern void BtlMember_AddBlast(void *chr, int amount);
extern void *Port_TasSnapNew(void);
extern int Port_TasSnapSave(void *snap);
extern void Port_TasSnapLoad(void *snap);
extern void Port_TasSnapSizes(void *snap, size_t out[5]);
extern void Port_SyncTestForget(void);
extern void BattleResult_Set(int flags, int reason);
extern size_t Gs_SlotKeep(void **kept);
extern void Gs_SlotBack(void *kept);
extern int Port_AdxPosSize(void);
extern void Port_AdxPosKeep(void *buf);
extern void Port_AdxResyncAt(const void *buf);
extern size_t PortSe_SlotKeep(void **kept);
extern void PortSe_SlotBack(void *kept);
extern uint64_t SDL_GetTicksNS(void);
extern unsigned long long gPortRandNext;
extern uint32_t gPortVu0R;
extern uint32_t gRandState[624];
extern int32_t gRandIndex;

#define CLIP_MAGIC "BT3CLIP"
#define CLIP_VERSION 2 /* (2: the generators per tick) */
#define CLIP_TICKHEAD 24 /* checksum, fight frame, libc rand (8), VU0 R, the twister's draws since tick 0 */
#define CLIP_HEAD 256
#define CLIP_GENS (16 + 624 * 4)
#define CLIP_FIGHTERS 6
#define CLIP_REC 16
#define CLIP_MAX_TICKS (30 * 60 * 10) /* 10 minutes of fight */
#define RESTART_TICKS 30              /* TRY: the restart ~1 s after the verdict (user decision 5) */
#define PAGE_FAST 6400                /* (part 220) the technique page's hidden lead-in: blanks at 64 x the pace (as fast
                                         as the machine draws them; the pace only, every step computed as always; part 250: 16 -> 64 x, the cap was
                                         the limit once the hidden ticks stopped preparing pictures) */

enum { SC_OFF = 0, SC_WATCH = 1, SC_TRY = 2, SC_REC = 3 };

typedef struct {
    int fighters, ticks, loopStart;
    uint32_t key, rulesRev, rulesFlags, trainRules, newMech;
    int tech;                 /* index in kTech, -1 none */
    int student;              /* (part 235) the fighter TRY gives the pad and the validator judges: 0 or 1 (byte 208; 0 in older clips) */
    int startFrame;
    int hp[CLIP_FIGHTERS], ki[CLIP_FIGHTERS], blast[CLIP_FIGHTERS];
    char build[64];
    unsigned char gens[CLIP_GENS];
} ClipHead;

static int sScInit;            /* the environment was read */
static int sMode;              /* SC_* (0: nothing at all) */
static int sRulesSet;          /* the training rules are the scenario's (sRules), not the game's own test */
static unsigned sRules;
static ClipHead sH;
static unsigned char *sTicks;  /* play: the clip's ticks; rec: the ticks recorded */
static int sRecCap;
static char sPath[600];
static int sChecked;           /* the fight's set-up was checked (1) or refused (-1), at the battle's first iteration */
static int sDev;               /* BT3_TRAINER_DEV=1 */
static volatile int sDevMarks; /* F8 presses not taken yet */
static int sRecMarkAt[2] = {-1, -1}; /* BT3_TRAINER_REC=<start>:<end> */
static int sRecStart = -1;     /* rec: the loop start mark (clip tick) */
static int sRecDone;           /* rec: written */
/* (part 232, the recording mode) */
static int sRecTechEnv = -1;   /* rec: BT3_TRAINER's technique (-1: the one the menu chose for the fight) */
static char sRecSaved[700];    /* rec: the last clip written (its dated file) */
static volatile uint64_t sRecSavedAt; /* rec: when it was written (or failed), 0 none in this fight */
static int sRecFailed;         /* rec: the last write failed */
/* (part 234) retry and the two passes */
static int sRecPass = 1;       /* rec: 1 = the pad drives fighter 0; 2 = fighter 0 replays pass 1, the pad drives fighter 1 */
static int sRecEnd = -1;       /* rec: the clip tick pass 1 ended at (pass 2 ends there) */
static int sRecPassReady;      /* rec: pass 1 saved; F8 starts pass 2 */
static int sRecLoad;           /* rec: put the loop's start back at the next tick's top (retry or pass 2) */
static volatile int sRecRetryKey; /* rec: F7 presses not taken yet */
static int sP2Tick = -1, sP2Phase[2]; /* rec pass 2: the tick and the samples taken of fighters 0 / 1 */
static unsigned int sP2Btn[2];
static unsigned char sP2Stick[2][2];
/* (part 235) who acts first and who is the student */
static int sRecFirst;          /* rec: the fighter (0 / 1) the pad drives in pass 1 (BT3_TRAINER_FIRST=1|2); pass 2 = the other */
static int sRecStudent;        /* rec: the student written into the clip (BT3_TRAINER_STUDENT=1|2) */
/* (part 236) the positioning before the loop's start mark */
static int sRecFirstEnv;       /* rec: BT3_TRAINER_FIRST's fighter: who the pad drives when a fight starts */
static int sPosCtl;            /* rec: the fighter the pad drives before the start mark (F6 switches it); at the mark it
                                  becomes pass 1's fighter */
static volatile int sPosSwitchKey; /* rec: F6 presses not taken yet */
/* (part trainer15, the owner's three requests for the recorder) */
static int sPad2;              /* rec: controller 2 drives fighter 1 in pass 1 (BT3_TRAINER_PAD2=1, F5 switches it) */
static volatile int sPad2Key;  /* rec: F5 presses not taken yet */
static volatile int sRestartKey; /* rec: F10 presses not taken yet (record again from the fight's first tick) */
static void *sSnap0, *sSnap0Gs, *sSnap0Se, *sSnap0Adx; /* rec: the fight's first tick, for F10 */
static int sSnap0Taken;
/* fixed gauges, put back every tick (BT3_TRAINER_FIX when recording, the clip's header when played): fighters 0 / 1 x
   FIX_KI (ki points, 1 bar = 20000), FIX_BLAST (blast points, 1 stock = 100000), FIX_HP (percent of its maximum);
   -1 = not fixed */
enum { FIX_KI = 0, FIX_BLAST = 1, FIX_HP = 2, FIX_COUNT = 3 };
#define FIX_FIGHTERS 2
#define CLIP_FIX_MARK 0xF1 /* header byte 209 (0 in older clips: nothing fixed) */
#define CLIP_FIX_AT 212    /* header bytes 212..235: FIX_FIGHTERS x FIX_COUNT int32 */
static int sFix[FIX_FIGHTERS][FIX_COUNT] = {{-1, -1, -1}, {-1, -1, -1}};
static int sFixOn;

static int trainee(void) {
    if (sMode == SC_REC) {
        return sRecStudent;
    }
    return (sMode == SC_WATCH || sMode == SC_TRY) && sH.student == 1 ? 1 : 0;
}

/* (part 235) the page's two viewers and the recording notice: the clip's student (0 / 1), and while recording 1 when
   the pad drives the student in this pass */
int Bt3Trainer_Student(void) {
    return trainee();
}
int Bt3Trainer_RecDrivesStudent(void) {
    int ctl = sRecPass == 2 ? 1 - sRecFirst : sRecStart < 0 ? sPosCtl : sRecFirst; /* (part 236: positioning: F6's choice) */
    return ctl == sRecStudent;
}
/* (part entren15, round 3: the owner after trying the menu) a technique's own practice rules, set before its fight by
   the menu (Bt3Trainer_MenuTry, src/menu/port_trainmenu.c) and never changed during it: the same on every pass. */
static int sSnapTaken, sCycle;   /* (tentative: defined below) */
static int sTryOos = -1, sTryOosCycle = -1; /* (testing, BT3_TRAINER_TRYCHECK: below) */
static void sc_say(const char *text);
#define TRY_RIVAL_ZC 1   /* the rival counters (Z Counter) every blow it gets, its recorded buttons left out (A16) */
#define TRY_AUTO_FIRST 2 /* the student's first Square of the loop is the clip's own, the pad after it (I01) */
#define TRY_AUTO_MASK 0x00000008u /* (BTLB_RUSH: Square) */
static int sTryMode;
static int sTryAutoEnd = -1; /* the clip tick the pad takes over at (TRY_AUTO_FIRST), -1 not looked up yet */
void Bt3Trainer_MenuTry(int mode) {
    sTryMode = mode;
    sTryAutoEnd = -1;
}
static int try_auto_end(void) {
    if (sTryAutoEnd < 0) { /* the first Square held at or pressed after the loop's start, and the tick it is let go */
        int k, pressed = -1, who = Bt3Trainer_Student();
        unsigned int b = 0, prev = 0;
        sTryAutoEnd = sH.loopStart;
        for (k = sH.loopStart; k < sH.ticks && Bt3Trainer_ClipInputAt(who, k, &b); k++) {
            b &= TRY_AUTO_MASK;
            if (pressed < 0 && (b & ~prev) != 0) { /* (I01: the charge began before the loop's start: held at its first tick) */
                pressed = k;
            } else if (pressed >= 0 && b == 0) {
                sTryAutoEnd = k; /* (the first tick it is up: the pad's) */
                break;
            }
            prev = b;
        }
        if (!gPortResim) {
            char text[120];
            snprintf(text, sizeof text, "practice: the student's first Square is the clip's (clip ticks %d..%d), the pad's after it",
                     pressed, sTryAutoEnd - 1);
            sc_say(text);
        }
    }
    return sTryAutoEnd;
}
/* src/battle/btl_char_hit.c BtlHit_PortTestDefender, at every blow's contact: 1 = fighter `def` counters it (its
   counter-Z window opened at the contact, as the game's test hook BT3_TEST_ZC does): the rival of a TRY_RIVAL_ZC
   technique's practice, so its vanish war starts at the student's first blow whenever it comes (the owner: "que cell haga
   una contra z automática cuando lo van a golpear"). A forced window never misses: one attempt. Decided by the mode and
   the fighter only: the same in frames run again. */
int Bt3Trainer_AutoZc(void *def) {
    static int lastCycle = -1;
    if (!(sTryMode & TRY_RIVAL_ZC) || sMode != SC_TRY || !sSnapTaken || def == NULL ||
        *(int *)((char *)def + 8) != 1 - trainee()) {
        return 0;
    }
    if (!gPortResim && lastCycle != sCycle) {
        char text[120];
        lastCycle = sCycle;
        snprintf(text, sizeof text, "practice: the rival's automatic Z Counter at clip tick %d (cycle %d, attempt 1)",
                 gBt3TrainerState.tick, sCycle);
        sc_say(text);
    }
    return 1;
}
static int sSlow = 100;        /* WATCH's slow motion, percent */
#ifdef BT3_TRAINER_TOOLS /* (part 250: the clip cleaning tool, only in a training authoring build: build.sh --trainer-tools) */
/* (part 249) the technique page's input cleaning (R1): the state of its list; not game state (the clip is this file's) */
static unsigned char sEditHead[CLIP_HEAD]; /* the clip's header as read */
static int sEditOn;            /* the cleaning list is up */
static int sEditSide;          /* its fighter: 0 = the student, 1 = the other */
static int sEditCur;           /* its cursor row */
static int sEditOp;            /* asked by the page's buttons, done at the next tick's top: 1 remove the cursor's row, 2 undo all */
static int sEditRebase;        /* 2 = cleaned: the next cycle takes the new checksums; 1 = that cycle runs */
static unsigned sEditMask = 0xFFFFFFFFu, sEditDirs; /* the viewer's buttons (and its directions), from the page */
static void edit_save(void);
#endif
/* (bt3_trainer_clips.c) part entren15: `raw` = the clip's size when `data` is its zlib stream (port/tools/trainer_clips.py
   packs every clip: the owner's 40 take 5.8 MB as they are, 1.3 MB packed), 0 = stored as it is */
typedef struct { const char *id; const unsigned char *data; unsigned size, raw; } Bt3TrainerClip;
extern const Bt3TrainerClip gBt3TrainerClips[];
extern const int gBt3TrainerClipCount;
static int sBoxParsed, sBoxOk, sBox[4], sBoxDrawing; /* (part 219 B0: the box; part 220: read by the pace too) */
/* the snapshot and the cycles (not game state) */
static void *sSnap, *sSnapGs, *sSnapSe, *sSnapAdx;
static int sSnapTaken;
static int sCycle;             /* cycles started (1 = the first, from the snapshot's save) */
static int sCycleSeq;          /* sVerdictSeq when the cycle started */
static int sVerdictTick = -1;  /* TRY: the clip tick its first verdict was seen at */
static int sOosAt = -1;        /* WATCH: the cycle's first tick whose checksum differed from the clip's */
static int sOk;                /* WATCH: ticks of the cycle whose checksum matched */
static uint64_t sLoadT0;
static volatile int sShowTick, sShowCycle; /* (the testing line: any thread) */
/* (part 222, B2) the training menu's technique fight: its clip chosen by code (Bt3Trainer_MenuScenario), its page */
static volatile int sMenuOn;   /* this fight's scenario is the menu's (not the environment's) */
static volatile int sMenuPage; /* its page (the box, the texts, silence) while it plays in WATCH */
static const char *sMenuTech;  /* the technique's id of the menu's table (the page's texts) */
static int sWant;              /* a mode asked by the page's buttons (SC_TRY / SC_WATCH), taken at the next tick's top */
static int sWantExit;          /* the page's Triangle: leave the fight for the technique list, at the next tick's top */
static int sWantQuick;         /* (part entren15) sWant came from the practice's L1 + R1 (the log line only) */
static int sWantForce;         /* (part 223) sWant restarts the loop even in the same mode (TRY's pause: "Reset standing position") */
static int sWantWatch;         /* (part vermas102) sWant came from TRY's pause "Watch Again" (the log line only) */
static unsigned int sSwallow;  /* (part 226) pad 0's buttons (the read's bits) held when the practice started: up for the game until let go */
static int sSwallowArm;        /* (part 226) take the buttons held at the next read as sSwallow (after the pause's restart) */
static int sUiSePending;       /* (part 226) the page's Cross: its "confirm" sound once the practice's loop is put back */
extern void PortSe_PlayUi(int id); /* (part 226) gs/snd_se.c: a menu sound of the game's system bank, heard over the page's silence */
static int sHideShown;         /* PortTrainer_HideFrame: the page's first picture was shown */
static const int kMenuBox[4] = {264, 28, 232, 203}; /* (B1's tested box: 45 % of the width, top right, question 6 (a)) */

static uint32_t rd32(const unsigned char *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static void wr32(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}
static int tick_size(void) {
    return CLIP_TICKHEAD + sH.fighters * CLIP_REC;
}
static unsigned char *tick_at(int t) {
    return sTicks + (size_t)t * (size_t)tick_size();
}
static const char *mode_name(void) {
    return sMode == SC_WATCH ? "watch" : sMode == SC_TRY ? "try" : "rec";
}
static void sc_say(const char *text) {
    printf("bt3: trainer: %s%c", text, 10);
}

/* BT3_TRAINER_RULES: "training" (all, the default), "none", then "-ki" / "-blast" / "-gauge" / "-health" / "-noko" /
   "-superlock" take one off, "+<name>" puts one on. */
static unsigned parse_rules(const char *e) {
    static const struct { const char *name; unsigned bit; } kNames[] = {
        {"ki", BT3T_RULE_KI}, {"blast", BT3T_RULE_BLAST}, {"gauge", BT3T_RULE_GAUGE}, {"health", BT3T_RULE_HEALTH},
        {"noko", BT3T_RULE_NOKO}, {"superlock", BT3T_RULE_SUPERLOCK}, {"notaunt", BT3T_RULE_NOTAUNT}};
    unsigned r = BT3T_RULES_TRAINING | BT3T_RULE_NOTAUNT; /* (part 220: no idle taunt in a clip unless -notaunt) */
    char tok[32];
    while (e != NULL && *e != '\0') {
        int n = 0, k;
        while (*e == ',' || *e == ' ') {
            e++;
        }
        while (e[n] != '\0' && e[n] != ',' && n < (int)sizeof(tok) - 1) {
            tok[n] = e[n];
            n++;
        }
        tok[n] = '\0';
        e += n;
        if (n == 0) {
            break;
        }
        if (strcmp(tok, "training") == 0) {
            r = BT3T_RULES_TRAINING | BT3T_RULE_NOTAUNT;
        } else if (strcmp(tok, "none") == 0) {
            r = 0;
        } else {
            for (k = 0; k < (int)(sizeof(kNames) / sizeof(kNames[0])); k++) {
                if (strcmp(tok + 1, kNames[k].name) == 0) {
                    r = tok[0] == '-' ? r & ~kNames[k].bit : r | kNames[k].bit;
                }
            }
        }
    }
    return r;
}

/* BT3_TRAINER_START: hp<f>=<percent of its maximum>, ki<f>=<ki points>, blast<f>=<blast points> (1 ki bar = 20000, 1
   blast stock = 100000), comma separated: put at the loop's start tick. */
static void parse_start(const char *e) {
    int f;
    for (f = 0; f < CLIP_FIGHTERS; f++) {
        sH.hp[f] = sH.ki[f] = sH.blast[f] = -1;
    }
    while (e != NULL && *e != '\0') {
        char what[8];
        int v, n = 0;
        while (*e == ',' || *e == ' ') {
            e++;
        }
        if (*e == '\0') {
            break;
        }
        if (sscanf(e, "%7[a-z]%d=%d%n", what, &f, &v, &n) != 3 || f < 0 || f >= CLIP_FIGHTERS) {
            printf("bt3: trainer: BT3_TRAINER_START: cannot read \"%s\"%c", e, 10);
            break;
        }
        if (strcmp(what, "hp") == 0) {
            sH.hp[f] = v;
        } else if (strcmp(what, "ki") == 0) {
            sH.ki[f] = v;
        } else if (strcmp(what, "blast") == 0) {
            sH.blast[f] = v;
        }
        e += n;
    }
}

/* (part trainer15, the owner: "opciones para poder cambiar estadísticas y que queden fijas, por ejemplo, poder ponerle el ki
   en 0 todo el tiempo") BT3_TRAINER_FIX: ki<f>=<ki points>, blast<f>=<blast points>, hp<f> (or health<f>)=<percent of its
   maximum>, f = 0 or 1, comma separated: put back at the end of every tick of that fighter, the whole clip (recording,
   WATCH and TRY); written into the clip's header. */
static void fix_reset(void) {
    int f, k;
    for (f = 0; f < FIX_FIGHTERS; f++) {
        for (k = 0; k < FIX_COUNT; k++) {
            sFix[f][k] = -1;
        }
    }
    sFixOn = 0;
}
static void parse_fix(const char *e) {
    fix_reset();
    while (e != NULL && *e != '\0') {
        char what[8];
        int f, v, n = 0, k = -1;
        while (*e == ',' || *e == ' ') {
            e++;
        }
        if (*e == '\0') {
            break;
        }
        if (sscanf(e, "%7[a-z]%d=%d%n", what, &f, &v, &n) != 3 || f < 0 || f >= FIX_FIGHTERS || v < 0) {
            printf("bt3: trainer: BT3_TRAINER_FIX: cannot read \"%s\" (ki0=, blast0=, hp0= .. with fighter 0 or 1)%c", e, 10);
            break;
        }
        k = strcmp(what, "ki") == 0 ? FIX_KI : strcmp(what, "blast") == 0 ? FIX_BLAST
            : strcmp(what, "hp") == 0 || strcmp(what, "health") == 0 ? FIX_HP : -1;
        if (k < 0) {
            printf("bt3: trainer: BT3_TRAINER_FIX: \"%s\" is not ki, blast, hp or health%c", what, 10);
        } else {
            sFix[f][k] = k == FIX_HP && v > 100 ? 100 : v;
            sFixOn = 1;
        }
        e += n;
    }
}
static void fix_text(char *out, size_t size) {
    static const char *const kName[FIX_COUNT] = {"ki", "blast", "hp"};
    int f, k, n = 0;
    out[0] = '\0';
    for (f = 0; f < FIX_FIGHTERS; f++) {
        for (k = 0; k < FIX_COUNT; k++) {
            if (sFix[f][k] >= 0 && n < (int)size - 24) {
                n += snprintf(out + n, size - (size_t)n, "%s%s%d=%d%s", n ? " " : "", kName[k], f, sFix[f][k], k == FIX_HP ? "%" : "");
            }
        }
    }
}
/* the fixed gauges of one fighter, at the end of its tick (Bt3Trainer_Tick: btl_char_mgr.c BtlChar_RaiseEvents, the
   fighter's last step of the frame): game state written the same way on every run of the clip, from the first Fight tick */
static void fix_apply(void *chr) {
    int f = chr != NULL ? *(int *)((char *)chr + 8) : -1, g[6];
    if (!sFixOn || f < 0 || f >= FIX_FIGHTERS || (sMode != SC_REC && sMode != SC_WATCH && sMode != SC_TRY) || sChecked < 0 ||
        !gBt3TrainerState.isTick || gBt3TrainerState.tick < 0) {
        return;
    }
    BtlMember_PortGauges(chr, g);
    if (sFix[f][FIX_HP] >= 0 || sFix[f][FIX_KI] >= 0) {
        int hp = sFix[f][FIX_HP] >= 0 ? (int)((long long)g[1] * sFix[f][FIX_HP] / 100) : g[0];
        BtlMember_PortFuse(chr, 0, hp > 0 ? hp : 1, sFix[f][FIX_KI] >= 0 ? sFix[f][FIX_KI] : g[2]);
    }
    if (sFix[f][FIX_BLAST] >= 0) {
        BtlMember_AddBlast(chr, (sFix[f][FIX_BLAST] < g[5] ? sFix[f][FIX_BLAST] : g[5]) - g[4]);
    }
}

/* A clip from `size` bytes at `data` (a file read whole, or one built into the program: part 222). */
static int clip_parse(const char *path, const unsigned char *data, long size) {
    const unsigned char *h = data;
    int f, need;
    char text[700];
    if (size < CLIP_HEAD || memcmp(h, CLIP_MAGIC, 8) != 0 || rd32(h + 8) != CLIP_VERSION || rd32(h + 12) != CLIP_HEAD + CLIP_GENS) {
        snprintf(text, sizeof text, "scenario \"%s\": not a clip of this format (version %d): nothing is played", path, CLIP_VERSION);
        sc_say(text);
        return 0;
    }
    sH.fighters = (int)rd32(h + 16);
    sH.ticks = (int)rd32(h + 20);
    sH.loopStart = (int)rd32(h + 24);
    sH.key = rd32(h + 28);
    sH.rulesRev = rd32(h + 32);
    sH.rulesFlags = rd32(h + 36);
    sH.trainRules = rd32(h + 40);
    sH.newMech = rd32(h + 44);
    sH.tech = (int)rd32(h + 48);
    sH.student = h[208] == 1 ? 1 : 0; /* (part 235) */
    fix_reset(); /* (part trainer15) the fixed gauges: only in a clip whose byte 209 says so (older clips: none) */
    if (h[209] == CLIP_FIX_MARK) {
        int k;
        for (f = 0; f < FIX_FIGHTERS; f++) {
            for (k = 0; k < FIX_COUNT; k++) {
                sFix[f][k] = (int)rd32(h + CLIP_FIX_AT + (f * FIX_COUNT + k) * 4);
                sFixOn |= sFix[f][k] >= 0;
            }
        }
    }
    sH.startFrame = (int)rd32(h + 52);
    for (f = 0; f < CLIP_FIGHTERS; f++) {
        sH.hp[f] = (int)rd32(h + 56 + f * 4);
        sH.ki[f] = (int)rd32(h + 80 + f * 4);
        sH.blast[f] = (int)rd32(h + 104 + f * 4);
    }
    memcpy(sH.build, h + 128, 63);
    sH.build[63] = '\0';
    if (sH.fighters < 2 || sH.fighters > CLIP_FIGHTERS || sH.ticks < 1 || sH.ticks > CLIP_MAX_TICKS || sH.loopStart < 0 ||
        sH.loopStart >= sH.ticks || sH.tech < -1 || sH.tech >= BT3T_COUNT) {
        snprintf(text, sizeof text, "scenario \"%s\": damaged header: nothing is played", path);
        sc_say(text);
        return 0;
    }
    need = CLIP_HEAD + CLIP_GENS + sH.ticks * tick_size();
    free(sTicks);
    sTicks = size == need ? (unsigned char *)malloc((size_t)sH.ticks * (size_t)tick_size()) : NULL;
    if (sTicks == NULL) {
        snprintf(text, sizeof text, "scenario \"%s\": %ld bytes, its header says %d: nothing is played", path, size, need);
        sc_say(text);
        return 0;
    }
    memcpy(sH.gens, data + CLIP_HEAD, CLIP_GENS);
#ifdef BT3_TRAINER_TOOLS /* (part 250: the clip cleaning tool, only in a training authoring build: build.sh --trainer-tools) */
    memcpy(sEditHead, data, CLIP_HEAD); /* (part 249) the header as read, written back as it is when the page's cleaning saves the clip */
#endif
    memcpy(sTicks, data + CLIP_HEAD + CLIP_GENS, (size_t)sH.ticks * (size_t)tick_size());
    return 1;
}

static int clip_read(const char *path) {
    FILE *fp = fopen(path, "rb");
    unsigned char *buf;
    long size;
    int ok;
    char text[700];
    if (fp == NULL) {
        snprintf(text, sizeof text, "scenario \"%s\": cannot open it: nothing is played", path);
        sc_say(text);
        return 0;
    }
    fseek(fp, 0, SEEK_END);
    size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    buf = size > 0 ? (unsigned char *)malloc((size_t)size) : NULL;
    if (buf == NULL || fread(buf, 1, (size_t)size, fp) != (size_t)size) {
        fclose(fp);
        free(buf);
        snprintf(text, sizeof text, "scenario \"%s\": cannot read it: nothing is played", path);
        sc_say(text);
        return 0;
    }
    fclose(fp);
    ok = clip_parse(path, buf, size);
    free(buf);
    return ok;
}

static void sc_init(void) {
    const char *file, *mode, *e;
    char text[760];
    int i;
    if (sScInit) {
        return;
    }
    sScInit = 1;
    file = getenv("BT3_TRAINER_SCENARIO");
    mode = getenv("BT3_TRAINER_MODE");
    sDev = getenv("BT3_TRAINER_DEV") != NULL && atoi(getenv("BT3_TRAINER_DEV")) == 1;
    e = getenv("BT3_TRAINER_REC");
    if (e != NULL && sscanf(e, "%d:%d", &sRecMarkAt[0], &sRecMarkAt[1]) != 2) {
        sRecMarkAt[0] = sRecMarkAt[1] = -1;
    }
    if (getenv("BT3_TRAINER_SLOW") != NULL) {
        Bt3Trainer_SetSlow(atoi(getenv("BT3_TRAINER_SLOW")));
    }
    if (Port_NetActive() || Port_NetSession()) {
        return; /* (never online) */
    }
    if ((mode != NULL && strcmp(mode, "rec") == 0) || ((file == NULL || file[0] == '\0') && (sDev || sRecMarkAt[1] > 0))) {
        sMode = SC_REC;
        if (file != NULL) {
            snprintf(sPath, sizeof sPath, "%s", file);
        }
        sRulesSet = getenv("BT3_TRAINER_RULES") != NULL;
        sRules = sRulesSet ? parse_rules(getenv("BT3_TRAINER_RULES")) : 0;
        parse_start(getenv("BT3_TRAINER_START"));
        sH.tech = -1;
        for (i = 0; getenv("BT3_TRAINER") != NULL && i < BT3T_COUNT; i++) {
            if (strcmp(getenv("BT3_TRAINER"), kTech[i].id) == 0) {
                sH.tech = i;
            }
        }
        sRecTechEnv = sH.tech;
        sRecFirst = sPosCtl = sRecFirstEnv = getenv("BT3_TRAINER_FIRST") != NULL && atoi(getenv("BT3_TRAINER_FIRST")) == 2; /* (parts 235 / 236) */
        sRecStudent = getenv("BT3_TRAINER_STUDENT") != NULL && atoi(getenv("BT3_TRAINER_STUDENT")) == 2;
        snprintf(text, sizeof text, "recording clips (%s%s): from the first Fight tick; loop start / end %s",
                 sRulesSet ? "rules from BT3_TRAINER_RULES" : "the fight's own rules", getenv("BT3_TRAINER_START") ? ", BT3_TRAINER_START" : "",
                 sRecMarkAt[1] > 0 ? "from BT3_TRAINER_REC" : "with F8");
        sc_say(text);
        /* (part trainer15) the fixed gauges and controller 2 for the opponent */
        parse_fix(getenv("BT3_TRAINER_FIX"));
        if (sFixOn) {
            char fx[160];
            fix_text(fx, sizeof fx);
            snprintf(text, sizeof text, "recording: fixed every tick (BT3_TRAINER_FIX): %s", fx);
            sc_say(text);
        }
        sPad2 = getenv("BT3_TRAINER_PAD2") != NULL && atoi(getenv("BT3_TRAINER_PAD2")) == 1;
        if (sPad2) {
            sc_say("recording: controller 2 drives fighter 1 in pass 1 (BT3_TRAINER_PAD2=1; F5 switches it)");
        }
        return;
    }
    if (file == NULL || file[0] == '\0') {
        return;
    }
    if (mode != NULL && strcmp(mode, "watch") != 0 && strcmp(mode, "try") != 0) {
        snprintf(text, sizeof text, "BT3_TRAINER_MODE=%s: watch, try or rec: nothing is played", mode);
        sc_say(text);
        return;
    }
    snprintf(sPath, sizeof sPath, "%s", file);
    if (!clip_read(file)) {
        return;
    }
    sMode = mode != NULL && strcmp(mode, "try") == 0 ? SC_TRY : SC_WATCH;
    sRules = sH.trainRules; /* (sRulesSet only once the fight's set-up is checked) */
    snprintf(text, sizeof text, "scenario \"%s\" (%s): %d fighters, %d ticks, loop from tick %d, validator %s, rules 0x%02X, "
                                "recorded by %s",
             file, mode_name(), sH.fighters, sH.ticks, sH.loopStart, sH.tech >= 0 ? kTech[sH.tech].id : "none", sH.trainRules, sH.build);
    sc_say(text);
    if (sFixOn) { /* (part trainer15) */
        char fx[160];
        fix_text(fx, sizeof fx);
        snprintf(text, sizeof text, "scenario: fixed every tick (the clip's): %s", fx);
        sc_say(text);
    }
}

static int sc_tech(void) {
    sc_init();
    return (sMode == SC_WATCH || sMode == SC_TRY) && sChecked >= 0 ? sH.tech : -1;
}

int Bt3Trainer_Rule(int bit, int orig) {
    if (!sScInit) {
        sc_init();
    }
    if (!sRulesSet) {
        return orig;
    }
    return (sRules & (unsigned)bit) != 0;
}

/* (part 220, the user: "los personajes tengan desactivado el taunt dentro de este loop") The neutral state's idle taunt
   (btl_act_d.c, action 0x43 after 90 idle frames) is not requested in a scenario whose clip was recorded with
   BT3T_RULE_NOTAUNT, nor while recording one (every recording has it unless BT3_TRAINER_RULES takes it off). Decided
   before the fight from the clip / the environment, the same on every run: deterministic. 0 without a scenario. */
int Bt3Trainer_NoTaunt(void *chr) {
    static int trace = -1, lastFrame[CLIP_FIGHTERS] = {-9, -9, -9, -9, -9, -9};
    int no, f = chr != NULL ? *(int *)((char *)chr + 8) : -1, frame = BtlChar_GetFrame();
    if (!sScInit) {
        sc_init();
    }
    if (sMode == SC_REC) {
        no = sRulesSet ? (sRules & BT3T_RULE_NOTAUNT) != 0 : 1;
    } else {
        no = (sMode == SC_WATCH || sMode == SC_TRY) && sRulesSet && (sRules & BT3T_RULE_NOTAUNT) != 0;
    }
    if (trace < 0) {
        trace = getenv("BT3_TRACE_TAUNT") != NULL;
    }
    if (trace && !gPortResim && f >= 0 && f < CLIP_FIGHTERS) { /* (testing: once per run of idle frames over 90) */
        if (frame != lastFrame[f] + 1) {
            printf("bt3: trainer: fighter %d's idle taunt %s at fight frame %d (clip tick %d)%c", f, no ? "NOT asked (no-taunt rule)" : "asked",
                   frame, gBt3TrainerState.tick, 10);
        }
        lastFrame[f] = frame;
    }
    return no;
}

/* The fight's set-up against the clip's (play), or noted (rec): at the battle's first iteration. */
static void sc_check(void) {
    struct Bt3GameplayRulesT2 gr = Bt3Gameplay_CurrentRules();
    unsigned key = Bt3TtRec_ConfigKeyTrainer(), old = Bt3TtRec_ConfigKey();
    char text[200];
    if (key != sH.key && old == sH.key) {
        key = old; /* (a clip recorded before part 222: the replays' key, with every setting line) */
    }
    if (key != sH.key && sMode != SC_REC && getenv("BT3_TRAINER_ANYKEY") != NULL) {
        /* (part entren15, testing only) BT3_TRAINER_ANYKEY=1: a clip of another set-up is played anyway, to see where
           this fight's ticks stop matching it (BT3_TRAINER_POSLOG); a player never sets it */
        fprintf(stderr, "trainer: BT3_TRAINER_ANYKEY: this fight's key %08X played with the clip's %08X\n", key, sH.key);
        key = sH.key;
    }
    if (sMode == SC_REC) {
        sH.key = key;
        sH.rulesRev = gr.revision;
        sH.rulesFlags = gr.flags;
        sH.newMech = (uint32_t)Bt3NewMech_On();
        sH.trainRules = sRulesSet ? sRules : ((Battle_GetMode() == 5 || Battle_GetMode() == 6) ? BT3T_RULES_TRAINING : 0) | BT3T_RULE_NOTAUNT;
        sChecked = 1;
        if (sH.newMech) {
            sc_say("note: New mechanics are on: a clip recorded now will be refused (the training keeps them off)");
        }
        return;
    }
    if (Bt3NewMech_On() || sH.newMech) {
        snprintf(text, sizeof text, "scenario REFUSED: New mechanics are on (%s): the training keeps them off; the fight runs without the scenario",
                 sH.newMech ? "in the clip" : "in this fight");
    } else if (key != sH.key) {
        fprintf(stderr, "trainer: a clip refused: this fight's key %08X, the clip's %08X\n", key, sH.key); /* (part 246: in the log) */
        snprintf(text, sizeof text, "scenario REFUSED: this fight is set up otherwise (key %08X, the clip's %08X: characters, stage, "
                                    "match slots, settings); the fight runs without the scenario", key, sH.key);
    } else if (gr.revision != sH.rulesRev || gr.flags != sH.rulesFlags) {
        snprintf(text, sizeof text, "scenario REFUSED: other F1 > Tech rules (%u / %08X, the clip's %u / %08X); the fight runs without it",
                 gr.revision, gr.flags, sH.rulesRev, sH.rulesFlags);
    } else {
        sChecked = 1;
        sRulesSet = 1;
        return;
    }
    sc_say(text);
    sChecked = -1;
    sMode = SC_OFF;
}

/* The start conditions at the loop's start tick (game state written: deterministic, the same tick on every run). */
static void sc_start_conditions(void) {
    int f, n = BtlChar_GetCount(), g[6];
    for (f = 0; f < n && f < CLIP_FIGHTERS; f++) {
        void *chr;
        if (sH.hp[f] < 0 && sH.ki[f] < 0 && sH.blast[f] < 0) {
            continue;
        }
        chr = BtlChar_Get(f);
        BtlMember_PortGauges(chr, g);
        if (sH.hp[f] >= 0 || sH.ki[f] >= 0) {
            int hp = sH.hp[f] >= 0 ? g[1] * sH.hp[f] / 100 : g[0];
            BtlMember_PortFuse(chr, 0, hp > 0 ? hp : 1, sH.ki[f] >= 0 ? sH.ki[f] : g[2]);
        }
        if (sH.blast[f] >= 0) {
            BtlMember_AddBlast(chr, (sH.blast[f] < g[5] ? sH.blast[f] : g[5]) - g[4]);
        }
    }
}

static void gens_take(unsigned char *p) {
    int k;
    wr32(p, (uint32_t)gPortRandNext);
    wr32(p + 4, (uint32_t)(gPortRandNext >> 32));
    wr32(p + 8, gPortVu0R);
    wr32(p + 12, (uint32_t)gRandIndex);
    for (k = 0; k < 624; k++) {
        wr32(p + 16 + k * 4, gRandState[k]);
    }
}
static void gens_put(const unsigned char *p) {
    int k;
    gPortRandNext = (unsigned long long)rd32(p) | (unsigned long long)rd32(p + 4) << 32;
    gPortVu0R = rd32(p + 8);
    gRandIndex = (int32_t)rd32(p + 12);
    for (k = 0; k < 624; k++) {
        gRandState[k] = rd32(p + 16 + k * 4);
    }
}

/* (part 240, testing) BT3_TRAINER_POSLOG=1: both fighters' positions (x y z, tenths), action and HP at the loop's first
   tick (every cycle / retry / pass); =2 also every tick from the fight's first. Reads only, to stderr. */
static int poslog_level(void) {
    static int lv = -1;
    if (lv < 0) {
        lv = getenv("BT3_TRAINER_POSLOG") != NULL ? atoi(getenv("BT3_TRAINER_POSLOG")) : 0;
    }
    return lv;
}
static void poslog(const char *what, int t) {
    extern void BtlCharApi_GetBasePos(int objId, void *out);
    extern int BtlCharApi_GetAction(int objId);
    extern int Bt3TagTeam_GetRealObjId(int fighterIndex);
    struct { float x, y, z, w; } v;
    char text[360];
    int f, n = BtlChar_GetCount() < 2 ? BtlChar_GetCount() : 2, len;
    extern uint32_t BtlChars_PortRecRand(void);
    extern int BtlMember_PortTotalHealth(void *chr);
    len = snprintf(text, sizeof text, "poslog %s %s tick %d frame %d pass %d rr %08X chk %08X hp %d %d:", what, mode_name(), t,
                   BtlChar_GetFrame(), sRecPass, BtlChars_PortRecRand(), Bt3TtRec_TickChecksum(),
                   BtlMember_PortTotalHealth(BtlChar_Get(0)), BtlMember_PortTotalHealth(BtlChar_Get(1)));
    for (f = 0; f < n; f++) {
        int o = Bt3TagTeam_GetRealObjId(f);
        BtlCharApi_GetBasePos(o, &v);
        len += snprintf(text + len, sizeof text - (size_t)len, " f%d %d %d %d act %X", f, (int)(v.x * 10.0f), (int)(v.y * 10.0f),
                        (int)(v.z * 10.0f), BtlCharApi_GetAction(o));
    }
    for (f = 0; f < n && len < (int)sizeof text - 40; f++) { /* (part trainer15) the gauges the fixed values set */
        int g[6];
        BtlMember_PortGauges(BtlChar_Get(f), g);
        len += snprintf(text + len, sizeof text - (size_t)len, " g%d hp %d ki %d blast %d", f, g[0], g[2], g[4]);
    }
    fprintf(stderr, "%s\n", text);
}

/* ---- the snapshot ---- */
static int snap_save(void) {
    size_t sz[5], gsBytes;
    uint64_t t0 = SDL_GetTicksNS();
    char text[200];
    if (sSnap == NULL) {
        sSnap = Port_TasSnapNew();
        sSnapAdx = malloc((size_t)Port_AdxPosSize());
    }
    if (sSnap == NULL || sSnapAdx == NULL) {
        sc_say("no memory for the scenario's snapshot: it plays once, without its loop");
        sMode = SC_OFF;
        return 0;
    }
    gsBytes = Gs_SlotKeep(&sSnapGs);
    Port_AdxPosKeep(sSnapAdx);
    PortSe_SlotKeep(&sSnapSe);
    sSnapTaken = 1;
    if (Port_TasSnapSave(sSnap) != 0) {
        return 1; /* (here again: the snapshot was put back) */
    }
    Port_TasSnapSizes(sSnap, sz);
    /* (whole numbers only: no 64-bit to floating conversion, which the Windows build would take from a stub) */
    snprintf(text, sizeof text, "loop start kept at clip tick %d (fight frame %d): state %u KB + picture %u KB; %u us", gBt3TrainerState.tick,
             BtlChar_GetFrame(), (unsigned)((sz[0] + sz[1] + sz[2] + sz[3] + sz[4]) >> 10), (unsigned)(gsBytes >> 10),
             (unsigned)((SDL_GetTicksNS() - t0) / 1000u));
    {   /* (part 222, testing: where a played pad recording stands, its byte offset; a restart reads it again from here) */
        extern long Port_PadPlayPos(void);
        if (Port_PadPlayPos() >= 0) {
            snprintf(text + strlen(text), sizeof text - strlen(text), "; pad recording at byte %ld", Port_PadPlayPos());
        }
    }
    sc_say(text);
    return 0;
}

/* (part trainer15) the recording's first Fight tick, kept for F10 (record again from the fight's start): 1 = here
   again, the snapshot was put back */
static int snap0_save(void) {
    if (sSnap0 == NULL) {
        sSnap0 = Port_TasSnapNew();
        sSnap0Adx = malloc((size_t)Port_AdxPosSize());
    }
    if (sSnap0 == NULL || sSnap0Adx == NULL) {
        sc_say("no memory for the recording's first tick: F10 does nothing");
        sSnap0Taken = 0;
        return 0;
    }
    Gs_SlotKeep(&sSnap0Gs);
    Port_AdxPosKeep(sSnap0Adx);
    PortSe_SlotKeep(&sSnap0Se);
    sSnap0Taken = 1;
    if (Port_TasSnapSave(sSnap0) != 0) {
        return 1;
    }
    return 0;
}

static void cycle_begin(void) {
    sCycle++;
    sCycleSeq = sVerdictSeq;
    sVerdictTick = -1;
    sOosAt = -1;
    sOk = 0;
    sShowCycle = sCycle;
}

static void after_load(void) {
    char text[160];
    gPortResim = 0;
    Port_SyncTestForget();
    Gs_SlotBack(sSnapGs);
    Port_AdxResyncAt(sSnapAdx);
    PortSe_SlotBack(sSnapSe);
    Bt3TtRec_TrainerLoaded();
    cycle_begin();
#ifdef BT3_TRAINER_TOOLS /* (part 250: the clip cleaning tool, only in a training authoring build: build.sh --trainer-tools) */
    if (sEditRebase == 2 && sMode == SC_WATCH) { /* (part 249) the cycle after a cleaning: it takes the new checksums */
        sEditRebase = 1;
    }
#endif
    if (sUiSePending) { /* (part 226) the page's Cross: the "confirm" sound, now that the voices are put back */
        sUiSePending = 0;
        PortSe_PlayUi(1);
    }
    snprintf(text, sizeof text, "%s cycle %d starts at clip tick %d (fight frame %d); restore %u us", mode_name(), sCycle,
             gBt3TrainerState.tick, BtlChar_GetFrame(), (unsigned)((SDL_GetTicksNS() - sLoadT0) / 1000u));
    sc_say(text);
}

static void cycle_end(int t) {
    char text[220];
#ifdef BT3_TRAINER_TOOLS /* (part 250: the clip cleaning tool, only in a training authoring build: build.sh --trainer-tools) */
    if (sEditRebase == 1 && sMode == SC_WATCH) { /* (part 249) the cleaned clip with its new checksums, saved again */
        sEditRebase = 0;
        edit_save();
    }
#endif
    if (sMode == SC_WATCH) {
        snprintf(text, sizeof text, "watch cycle %d ends at clip tick %d (fight frame %d): checksums %d / %d equal to the clip's", sCycle, t,
                 BtlChar_GetFrame(), sOk, t - sH.loopStart);
        if (sOosAt >= 0) {
            snprintf(text + strlen(text), sizeof text - strlen(text), ", OUT OF SYNC from tick %d", sOosAt);
        }
    } else if (sVerdictTick >= 0) {
        static const char *const kKind[] = {"OK", "EARLY", "LATE", "LOCKOUT", "FREEZE"};
        snprintf(text, sizeof text, "try cycle %d ends at clip tick %d: verdict %s at tick %d (%d verdicts)", sCycle, t,
                 sVerdict[0] >= 0 && sVerdict[0] < 5 ? kKind[sVerdict[0]] : "?", sVerdictTick, sVerdictSeq - sCycleSeq);
    } else {
        snprintf(text, sizeof text, "try cycle %d ends at clip tick %d: no attempt (no verdict)", sCycle, t);
    }
    if (sMode == SC_TRY && sTryOosCycle == sCycle && getenv("BT3_TRAINER_TRYCHECK") != NULL) { /* (part entren15, testing) */
        snprintf(text + strlen(text), sizeof text - strlen(text), sTryOos < 0 ? "; every tick equal to the clip's"
                 : "; first tick different from the clip's: %d (loop from %d)", sTryOos, sH.loopStart);
    }
    sc_say(text);
    if (poslog_level() >= 1) { /* (part 250, testing) the cycle's checksums too */
        fprintf(stderr, "poslog %s\n", text);
    }
    {   /* BT3_TRAINER_CYCLES=n (testing): the program ends after cycle n (BT3_STOP_BLANKS cannot end a scenario: the blank
           counter is game state and each restart brings it back) */
        static int stop = -1;
        if (stop < 0) {
            stop = getenv("BT3_TRAINER_CYCLES") != NULL ? atoi(getenv("BT3_TRAINER_CYCLES")) : 0;
        }
        if (stop > 0 && sCycle >= stop) {
            fflush(stderr);
            printf("stop: trainer cycle %d done (BT3_TRAINER_CYCLES=%d), exiting%c", sCycle, stop, 10);
            fflush(stdout);
            exit(0);
        }
    }
}

/* ---- recording ---- */
/* (part 232) the recording mode's folder: <BT3_SAVES or saves>/trainer_clips */
static void clips_dir(char *out, size_t size) {
    const char *root = getenv("BT3_SAVES") != NULL ? getenv("BT3_SAVES") : "saves";
    snprintf(out, size, "%s/trainer_clips", root);
}
static void mkdir_one(const char *path) {
#ifdef _WIN32
    extern int _mkdir(const char *);
    _mkdir(path);
#else
    extern int mkdir(const char *, unsigned int);
    mkdir(path, 0755);
#endif
}

/* (part 234) the recorded clip's name: BT3_TRAINER_CLIP (a scenario launcher's, letters, digits, _ and -), else the
   technique's id, else "clip" (no active copy then) */
static const char *clip_name(void) {
    static char name[48];
    const char *e = getenv("BT3_TRAINER_CLIP");
    int i, n = 0;
    for (i = 0; e != NULL && e[i] != 0 && n < 40; i++) {
        char c = e[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-') {
            name[n++] = c;
        }
    }
    name[n] = 0;
    if (n > 0) {
        return name;
    }
    return sH.tech >= 0 ? kTech[sH.tech].id : "clip";
}

static void rec_write(int end) {
    unsigned char h[CLIP_HEAD];
    char path[700], text[800];
    FILE *fp;
    int f, k, active = 0;
    if (end <= sRecStart || sRecStart < 0) {
        sc_say("clip not written: its end mark is not after its loop start");
        return;
    }
    if (sPath[0] != '\0') {
        snprintf(path, sizeof path, "%s", sPath);
    } else {
        /* (part 232, the recording mode) <saves>/trainer_clips/<technique>_<date>-<time>.clip, and the same clip as
           <saves>/trainer_clips/<technique>.clip: the one the technique's page plays from then on
           (Bt3Trainer_MenuScenario) */
        time_t now = time(NULL);
        struct tm *lt = localtime(&now);
        clips_dir(path, sizeof path);
        mkdir_one(path);
        snprintf(path + strlen(path), sizeof path - strlen(path), "/%s_%04d%02d%02d-%02d%02d%02d.clip",
                 clip_name(), lt != NULL ? lt->tm_year + 1900 : 0, lt != NULL ? lt->tm_mon + 1 : 0,
                 lt != NULL ? lt->tm_mday : 0, lt != NULL ? lt->tm_hour : 0, lt != NULL ? lt->tm_min : 0, lt != NULL ? lt->tm_sec : 0);
        active = strcmp(clip_name(), "clip") != 0;
    }
    memset(h, 0, sizeof h);
    memcpy(h, CLIP_MAGIC, 8);
    wr32(h + 8, CLIP_VERSION);
    wr32(h + 12, CLIP_HEAD + CLIP_GENS);
    wr32(h + 16, (uint32_t)sH.fighters);
    wr32(h + 20, (uint32_t)end);
    wr32(h + 24, (uint32_t)sRecStart);
    wr32(h + 28, sH.key);
    wr32(h + 32, sH.rulesRev);
    wr32(h + 36, sH.rulesFlags);
    wr32(h + 40, sH.trainRules);
    wr32(h + 44, sH.newMech);
    wr32(h + 48, (uint32_t)sH.tech);
    wr32(h + 52, (uint32_t)sH.startFrame);
    for (f = 0; f < CLIP_FIGHTERS; f++) {
        wr32(h + 56 + f * 4, (uint32_t)sH.hp[f]);
        wr32(h + 80 + f * 4, (uint32_t)sH.ki[f]);
        wr32(h + 104 + f * 4, (uint32_t)sH.blast[f]);
    }
    snprintf((char *)h + 128, 64, "%s", Bt3TtRec_BuildId());
    h[208] = (unsigned char)sRecStudent; /* (part 235) the student */
    if (sFixOn) { /* (part trainer15) the fixed gauges, played back every tick */
        h[209] = CLIP_FIX_MARK;
        for (f = 0; f < FIX_FIGHTERS; f++) {
            for (k = 0; k < FIX_COUNT; k++) {
                wr32(h + CLIP_FIX_AT + (f * FIX_COUNT + k) * 4, (uint32_t)sFix[f][k]);
            }
        }
    }
    if (sH.tech >= 0) {
        snprintf((char *)h + 192, 16, "%s", kTech[sH.tech].id);
    }
    for (k = 0; k < 1 + active; k++) {
        if (k == 1) { /* (part 232) the technique's active clip, beside the dated one */
            clips_dir(path, sizeof path);
            snprintf(path + strlen(path), sizeof path - strlen(path), "/%s.clip", clip_name());
        }
        fp = fopen(path, "wb");
        if (fp == NULL || fwrite(h, 1, CLIP_HEAD, fp) != CLIP_HEAD || fwrite(sH.gens, 1, CLIP_GENS, fp) != CLIP_GENS ||
            fwrite(sTicks, (size_t)tick_size(), (size_t)end, fp) != (size_t)end) {
            snprintf(text, sizeof text, "clip NOT written to \"%s\" (cannot write it)", path);
            if (fp != NULL) {
                fclose(fp);
            }
            sc_say(text);
            sRecFailed = 1;
            sRecSavedAt = SDL_GetTicksNS() | 1;
            return;
        }
        fclose(fp);
        if (k == 0) {
            snprintf(sRecSaved, sizeof sRecSaved, "%s", path);
        }
    }
    sRecFailed = 0;
    sRecSavedAt = SDL_GetTicksNS() | 1;
    sRecDone = 1;
    snprintf(text, sizeof text, "clip written to \"%s\": %d ticks, loop %d .. %d, %d fighters, validator %s, rules 0x%02X, key %08X",
             path, end, sRecStart, end, sH.fighters, sH.tech >= 0 ? kTech[sH.tech].id : "none", sH.trainRules, sH.key);
    sc_say(text);
}

#ifdef BT3_TRAINER_TOOLS /* (part 250: the clip cleaning tool, only in a training authoring build: build.sh --trainer-tools) */
/* ---- (part 249) the technique page's input cleaning ----
   The user: "poder limpiar inputs de una grabacion, porque si quizas diste un input que no hacia falta se podria limpiar y
   que no aparezca en los inputs. Obviamente se deberia poder ver la grabacion sin hacer esos inputs." On the page, R1 opens
   the list of every press of the loop (the button viewer's rows: a run of the same buttons held), of the student or (left /
   right) of the other fighter; Cross removes the cursor's press from the clip (those buttons let go for its ticks; a
   direction also centres the stick there), Square puts the clip back as it was before any cleaning, Triangle closes the
   list. The loop starts again at once with the cleaned clip: the fight is computed from the loop's start with the new
   inputs (the clip is deterministic: a removed press that changed what happened changes it from there on, e.g. a dodge
   taken away lets the blow land). The next cycle takes the clip's new per-tick checksums and the clip is saved again with
   them. The clip saved is the player's <saves>/trainer_clips/<technique>.clip; before its first cleaning it is copied to
   <technique>.orig.clip (a built-in clip has no file: Square removes the player's copy and the built-in one plays). Only
   the loop's ticks are cleaned: the lead-in (and so the loop's start) never changes. */
typedef struct EditRow {
    unsigned combo;
    int from, len;
} EditRow;

static int edit_fighter(int side) {
    return side == 0 ? trainee() : 1 - trainee();
}

/* the loop's presses of fighter f in order (the oldest first); returns how many (at most max kept) */
static int edit_rows(int f, EditRow *out, int max) {
    int t, n = 0;
    unsigned prev = 0;
    if (sTicks == NULL || f < 0 || f >= sH.fighters) {
        return 0;
    }
    for (t = sH.loopStart; t < sH.ticks; t++) {
        unsigned b = rd32(tick_at(t) + CLIP_TICKHEAD + f * CLIP_REC) & sEditMask;
        if (b != 0 && b == prev) {
            if (n - 1 < max) {
                out[n - 1].len++;
            }
        } else if (b != 0) {
            if (n < max) {
                out[n].combo = b;
                out[n].from = t;
                out[n].len = 1;
            }
            n++;
        }
        prev = b;
    }
    return n < max ? n : max;
}

static void edit_path(char *out, size_t size, const char *suffix) {
    clips_dir(out, size);
    snprintf(out + strlen(out), size - strlen(out), "/%s%s", sMenuTech != NULL ? sMenuTech : "clip", suffix);
}

static int file_copy(const char *from, const char *to) {
    FILE *a = fopen(from, "rb"), *b;
    char buf[4096];
    size_t n;
    int ok = 1;
    if (a == NULL) {
        return 0;
    }
    b = fopen(to, "wb");
    if (b == NULL) {
        fclose(a);
        return 0;
    }
    while ((n = fread(buf, 1, sizeof buf, a)) > 0) {
        ok &= fwrite(buf, 1, n, b) == n;
    }
    fclose(a);
    fclose(b);
    return ok;
}

/* the clip in memory to <technique>.clip (its first cleaning: the file as it was kept as <technique>.orig.clip) */
static void edit_save(void) {
    char path[700], orig[700], text[800];
    FILE *fp;
    edit_path(path, sizeof path, ".clip");
    edit_path(orig, sizeof orig, ".orig.clip");
    mkdir_one(path); /* (no-op on a file path: the folder) */
    {
        char dir[700];
        clips_dir(dir, sizeof dir);
        mkdir_one(dir);
    }
    fp = fopen(orig, "rb");
    if (fp != NULL) {
        fclose(fp);
    } else {
        file_copy(path, orig); /* (none when the page played the built-in clip: nothing to keep) */
    }
    fp = fopen(path, "wb");
    if (fp == NULL || fwrite(sEditHead, 1, CLIP_HEAD, fp) != CLIP_HEAD || fwrite(sH.gens, 1, CLIP_GENS, fp) != CLIP_GENS ||
        fwrite(sTicks, (size_t)tick_size(), (size_t)sH.ticks, fp) != (size_t)sH.ticks) {
        snprintf(text, sizeof text, "cleaning: the clip could not be saved to \"%s\"", path);
    } else {
        snprintf(text, sizeof text, "cleaning: the clip saved to \"%s\" (before the first cleaning: \"%s\")", path, orig);
    }
    if (fp != NULL) {
        fclose(fp);
    }
    fprintf(stderr, "trainer: %s\n", text);
}

/* at the tick's top (game thread): the page's cleaning asks */
static void edit_take(void) {
    EditRow rows[256];
    int op = sEditOp, n, f, t;
    sEditOp = 0;
    if (op == 0 || sMode != SC_WATCH || !sSnapTaken || gPortResim) {
        return;
    }
    if (op == 1) {
        f = edit_fighter(sEditSide);
        n = edit_rows(f, rows, 256);
        if (sEditCur < 0 || sEditCur >= n) {
            return;
        }
        for (t = rows[sEditCur].from; t < rows[sEditCur].from + rows[sEditCur].len && t < sH.ticks; t++) {
            unsigned char *x = tick_at(t) + CLIP_TICKHEAD + f * CLIP_REC;
            wr32(x, rd32(x) & ~rows[sEditCur].combo);
            if (x[6] & 8) {
                wr32(x + 8, rd32(x + 8) & ~rows[sEditCur].combo);
            }
            if (rows[sEditCur].combo & sEditDirs) { /* (a direction: the stick let go too) */
                x[4] = x[5] = 0x7F;
                x[12] = x[13] = 0x7F;
            }
        }
        fprintf(stderr, "trainer: cleaning: fighter %d's press at clip tick %d (%d ticks, buttons %08X) removed\n", f,
                rows[sEditCur].from, rows[sEditCur].len, rows[sEditCur].combo);
        if (sEditCur >= n - 1 && sEditCur > 0) {
            sEditCur--;
        }
    } else { /* undo all: the clip as before any cleaning */
        char path[700], orig[700];
        int ok;
        edit_path(path, sizeof path, ".clip");
        edit_path(orig, sizeof orig, ".orig.clip");
        if (file_copy(orig, path)) {
            remove(orig);
            ok = clip_read(path);
        } else { /* (no kept file: the built-in clip; the player's copy goes) */
            int i;
            remove(path);
            for (i = 0; i < gBt3TrainerClipCount && (sMenuTech == NULL || strcmp(gBt3TrainerClips[i].id, sMenuTech) != 0); i++) {
            }
            ok = i < gBt3TrainerClipCount && clip_parse(sPath, gBt3TrainerClips[i].data, (long)gBt3TrainerClips[i].size);
        }
        sEditCur = 0;
        sEditRebase = 0;
        fprintf(stderr, "trainer: cleaning: undone (the clip as before any cleaning%s)\n", ok ? "" : ": NOT read back");
        if (!ok) {
            return;
        }
        sWant = SC_WATCH;
        sWantForce = 1;
        return;
    }
    edit_save();
    sEditRebase = 2;
    sWant = SC_WATCH; /* (the loop again from its start, with the cleaned clip) */
    sWantForce = 1;
}

/* 1 only with BT3_TRAINER_CLEAN=1 (the clip cleaning tool's launcher, for the clips' author): the user, "esto es solo para
   limpiar las grabaciones, no es algo que deba quedar en el juego": without it R1 does nothing on the page and nothing of
   the cleaning is shown; no menu has an entry for it. */
int Bt3Trainer_CleanTool(void) {
    static int on = -1;
    if (on < 0) {
        on = getenv("BT3_TRAINER_CLEAN") != NULL && atoi(getenv("BT3_TRAINER_CLEAN")) == 1;
    }
    return on;
}

/* the page (port_trainpage.c, game thread) */
void Bt3Trainer_EditMask(unsigned mask, unsigned dirs) {
    sEditMask = mask;
    sEditDirs = dirs;
}
int Bt3Trainer_EditState(int *side, int *cur) {
    if (side != NULL) {
        *side = sEditSide;
    }
    if (cur != NULL) {
        *cur = sEditCur;
    }
    return sEditOn && Bt3Trainer_CleanTool() && sMode == SC_WATCH && sMenuPage;
}
/* row i of the list of side (0 = the student): 1 and its buttons / clip tick / length, 0 past the list */
int Bt3Trainer_EditRow(int side, int i, unsigned *combo, int *from, int *len) {
    static EditRow rows[256];
    int n = edit_rows(edit_fighter(side), rows, 256);
    if (i < 0) {
        return n;
    }
    if (i >= n) {
        return 0;
    }
    *combo = rows[i].combo;
    *from = rows[i].from;
    *len = rows[i].len;
    return 1;
}
#endif

/* The recording's marks at this tick's top: 1 = the loop starts here (its start conditions are put now). The marks are
   applied at the same tick by the run and by every later playback, so what they do is part of the clip. */
static int rec_marks(int t) {
    int start = 0;
    if (gPortResim) {
        return 0;
    }
    if (sRecPass == 2 && !sRecDone && t >= sRecEnd) { /* (part 234) pass 2 ends where pass 1 ended: the clip with both */
        rec_write(sRecEnd);
        sRecPass = 1;
        return 0;
    }
    if (sRecDone) {
        if (sRecPassReady && sDevMarks > 0) { /* (part 234) F8 after pass 1: pass 2, fighter 2 on the pad */
            sDevMarks = 0;
            sRecPassReady = 0;
            sRecPass = 2;
            sRecDone = 0;
            sRecSavedAt = 0;
            sRecLoad = 1;
            sc_say("pass 2: the loop again from its start; fighter 0 from pass 1, fighter 1 from the pad");
        }
        return 0;
    }
    if (sRecPass == 2) {
        sDevMarks = 0; /* (pass 2 ends by itself) */
        return 0;
    }
    if (sRecMarkAt[1] > 0) {
        if (t == sRecMarkAt[0]) {
            start = 1;
        } else if (t == sRecMarkAt[1] && sRecStart >= 0) {
            rec_write(t);
        }
    } else if (sDevMarks > 0) {
        sDevMarks--;
        if (sRecStart < 0) {
            start = 1;
        } else {
            rec_write(t);
            if (!sRecDone) {
                sRecStart = -1; /* (not written: F8 starts again) */
                sSnapTaken = 0;
            } else {
                sRecEnd = t;       /* (part 234) where pass 2 will end */
                sRecPassReady = 1; /* F8 now: pass 2 */
            }
        }
    }
    if (start) {
        char text[96];
        sRecStart = t;
        sRecFirst = sPosCtl; /* (part 236) pass 1 records the fighter the pad drives at the mark */
        snprintf(text, sizeof text, "clip loop start marked at clip tick %d (fight frame %d)", t, BtlChar_GetFrame());
        sc_say(text);
    }
    return start;
}

/* ---- the battle iteration's top ---- */
void Bt3Trainer_LoopTop(void) {
    Bt3TrainerState *s = &gBt3TrainerState;
    int info, st, t, f;
    char text0[96];
    if (!sScInit) {
        sc_init();
    }
    if (sMode == SC_OFF) {
        return;
    }
    if (!sChecked) {
        sc_check();
        if (sMode == SC_OFF) {
            return;
        }
    }
    info = BtlChars_PortRecInfo();
    st = BtlSeq_GetState();
    if (!(info & 1)) {
        s->tick = -1; /* (the roster is not started yet: a new fight starts its ticks again) */
        s->isTick = 0;
        return;
    }
    s->isTick = !(info & 2) && st == 3 && s->tick < CLIP_MAX_TICKS;
    if (!s->isTick) {
        return;
    }
    for (f = 0; f < CLIP_FIGHTERS; f++) {
        s->sampled[f] = 0;
    }
    if (s->tick < 0) { /* the first Fight tick: the generators the clip starts with */
        s->tick = 0;
        s->mtBase = gPortMtDraws;
        if (sMode == SC_REC) {
            if (!gPortResim) {
                gens_take(sH.gens);
                sH.startFrame = BtlChar_GetFrame();
                sH.fighters = BtlChar_GetCount() < CLIP_FIGHTERS ? BtlChar_GetCount() : CLIP_FIGHTERS;
                if (sDev && snap0_save()) {
                    /* (part trainer15) F10: the fight's first tick put back; the recording starts again from here (the
                       positioning too): what was recorded is let go, the next save replaces the same <clip>.clip */
                    gPortResim = 0;
                    Port_SyncTestForget();
                    Gs_SlotBack(sSnap0Gs);
                    Port_AdxResyncAt(sSnap0Adx);
                    PortSe_SlotBack(sSnap0Se);
                    Bt3TtRec_TrainerLoaded();
                    if (sTicks != NULL) {
                        memset(sTicks, 0, (size_t)sRecCap * (size_t)tick_size());
                    }
                    {
                        char text[160];
                        snprintf(text, sizeof text, "F10: the recording starts again from the fight's first tick (fight frame %d); restore %u us",
                                 BtlChar_GetFrame(), (unsigned)((SDL_GetTicksNS() - sLoadT0) / 1000u));
                        sc_say(text);
                    }
                }
                /* (part 232, the recording mode) each fight records anew (a run may record many: back to the list and
                   in again), and the clip's validator is the technique the menu chose when BT3_TRAINER names none */
                sRecDone = 0;
                sRecStart = -1;
                sDevMarks = 0;
                sRecSavedAt = 0;
                sSnapTaken = 0;    /* (part 234: the loop's start of this fight, for F7 and pass 2) */
                sRecPass = 1;
                sRecPassReady = 0;
                sRecLoad = 0;
                sRecRetryKey = 0;
                sRecEnd = -1;
                sRecFirst = sPosCtl = sRecFirstEnv; /* (part 236) each fight starts with BT3_TRAINER_FIRST's fighter on the pad */
                /* (part 240: F6 presses during the intro are kept: they switch at this first tick) */
                if (sRecTechEnv < 0) {
                    sH.tech = sOn == 1 ? sTech : -1;
                }
            }
        } else {
            gens_put(sH.gens);
            memcpy(s->mt, gRandState, sizeof(s->mt)); /* (the shadow twister starts from the clip's) */
            s->mtIdx = gRandIndex;
            s->mtDraws = 0;
            if (!gPortResim && BtlChar_GetFrame() != sH.startFrame) {
                char text[120];
                snprintf(text, sizeof text, "note: the first Fight tick is fight frame %d, the clip's %d", BtlChar_GetFrame(), sH.startFrame);
                sc_say(text);
            }
        }
    } else {
        s->tick++;
    }
    t = s->tick;
    sShowTick = t;
    if ((poslog_level() >= 2 || (poslog_level() >= 1 && t == 0)) && !gPortResim) {
        poslog("tick", t);
    }
    if (sMode == SC_REC && !gPortResim) {
        /* (part trainer15, testing) BT3_TRAINER_TESTKEYS=F5@50,F8@100,F7@250,F10@300...: the recorder's window keys
           pressed by the program, each once, at that recorded tick counted from the program's first (it goes on over F7 / F10: a key is taken as the window's) */
        static int nk = -1, kKey[16], kAt[16], kUsed[16], seq;
        int i;
        if (nk < 0) {
            const char *e = getenv("BT3_TRAINER_TESTKEYS");
            nk = 0;
            while (e != NULL && *e != '\0' && nk < 16) {
                int key, at, n = 0;
                if (sscanf(e, "F%d@%d%n", &key, &at, &n) != 2) {
                    break;
                }
                kKey[nk] = key;
                kAt[nk] = at;
                kUsed[nk++] = 0;
                e += n;
                while (*e == ',' || *e == ' ') {
                    e++;
                }
            }
        }
        for (i = 0; i < nk; i++) {
            if (!kUsed[i] && seq == kAt[i]) {
                kUsed[i] = 1;
                fprintf(stderr, "recording: test key F%d at clip tick %d: %s\n", kKey[i], t,
                        (kKey[i] == 5 ? PortTrainer_Pad2Key() : kKey[i] == 6 ? PortTrainer_SwitchKey() : kKey[i] == 7 ? PortTrainer_RetryKey()
                         : kKey[i] == 8 ? PortTrainer_DevKey() : kKey[i] == 10 ? PortTrainer_RestartKey() : 0) ? "taken" : "not taken");
            }
        }
        seq++;
    }
    if (sMode == SC_REC) {
        /* (part 234) F7 after the start mark: the loop's start again, what was recorded since is written over (the
           clip keeps only the take that is saved); F8 after pass 1: the same, for pass 2 */
        if (sRecRetryKey > 0 && !gPortResim) {
            sRecRetryKey = 0;
            if (sSnapTaken && sRecStart >= 0 && !sRecDone) {
                sRecLoad = 1;
                sc_say("retry: the loop again from its start");
            } else if (sSnapTaken && sRecStart >= 0 && sRecDone) {
                /* (part trainer15, the owner: "una opción de regrabar el clip luego de terminar de grabarlo, que reemplace
                   el mismo clip") F7 after a save: pass 1 again from the same loop start; its save replaces <clip>.clip
                   (and keeps a dated copy of that take, as every save) */
                sRecDone = 0;
                sRecPass = 1;
                sRecPassReady = 0;
                sRecSavedAt = 0;
                sRecEnd = -1;
                sRecLoad = 1;
                sc_say("record again: pass 1 from the same loop start; its save replaces the clip");
            }
        }
        /* (part trainer15) F10: the whole recording again from the fight's first tick (positioning included) */
        if (sRestartKey > 0 && !gPortResim) {
            sRestartKey = 0;
            if (sSnap0Taken) {
                sLoadT0 = SDL_GetTicksNS();
                Port_TasSnapLoad(sSnap0); /* (does not return: snap0_save returns a second time, above) */
            }
        }
        /* (part trainer15) F5 while no take runs: controller 2 drives fighter 1 in pass 1 (on / off) */
        if (sPad2Key > 0 && !gPortResim) {
            int n = sPad2Key;
            sPad2Key = 0;
            if ((n & 1) && sRecPass == 1 && (sRecStart < 0 || sRecDone)) {
                sPad2 = !sPad2;
                sc_say(sPad2 ? "controller 2 drives fighter 1 (pass 1)" : "controller 2 no longer drives fighter 1");
                fprintf(stderr, "recording: controller 2 %s fighter 1 from clip tick %d\n", sPad2 ? "drives" : "no longer drives", t);
            }
        }
        /* (part 236) F6 before the start mark: the pad drives the other fighter from this tick on (the positioning:
           both fighters are put where the loop starts, the one the pad drives at F8 is pass 1's) */
        if (sPosSwitchKey > 0 && !gPortResim) {
            int n = sPosSwitchKey;
            sPosSwitchKey = 0;
            if (sRecPass == 1 && sRecStart < 0 && !sRecDone && sH.fighters >= 2 && (n & 1)) {
                sPosCtl = 1 - sPosCtl;
                sc_say(sPosCtl ? "positioning: the pad drives fighter 1" : "positioning: the pad drives fighter 0");
                fprintf(stderr, "recording: positioning: the pad drives fighter %d from clip tick %d\n", sPosCtl, t); /* (part 241) */
            }
        }
        if (sRecLoad && sSnapTaken && !gPortResim) {
            sRecLoad = 0;
            sLoadT0 = SDL_GetTicksNS();
            Port_TasSnapLoad(sSnap); /* (does not return: the start mark's snap_save returns a second time, below) */
        }
        if (rec_marks(t)) {
            sc_start_conditions();
            if (!gPortResim && snap_save()) { /* (part 234) the loop's start kept, for F7 and pass 2 */
                after_load();
            }
        }
        if (poslog_level() >= 1 && !gPortResim && t == sRecStart) {
            poslog("loopstart", t);
        }
        if (!gPortResim && !sRecDone && sH.fighters >= 2) {
            if (t >= sRecCap) {
                int cap = sRecCap ? sRecCap * 2 : 30 * 60;
                unsigned char *p = (unsigned char *)realloc(sTicks, (size_t)cap * (size_t)tick_size());
                if (p == NULL) {
                    return;
                }
                memset(p + (size_t)sRecCap * (size_t)tick_size(), 0, (size_t)(cap - sRecCap) * (size_t)tick_size());
                sTicks = p;
                sRecCap = cap;
            }
            /* (part trainer15) a take recorded over an earlier one (F7, F10): this tick's records start empty, so a
               second sample of the earlier take (byte 6 bit 8) is not left in it. Pass 2 keeps pass 1's records of the
               fighter it replays: only the pad's fighter is emptied there. */
            if (sRecPass == 2) {
                int c = 1 - sRecFirst;
                if (c >= 0 && c < sH.fighters) {
                    memset(tick_at(t) + CLIP_TICKHEAD + c * CLIP_REC, 0, CLIP_REC);
                }
            } else {
                memset(tick_at(t) + CLIP_TICKHEAD, 0, (size_t)sH.fighters * CLIP_REC);
            }
            wr32(tick_at(t), Bt3TtRec_TickChecksum());
            wr32(tick_at(t) + 4, (uint32_t)BtlChar_GetFrame());
            wr32(tick_at(t) + 8, (uint32_t)gPortRandNext);
            wr32(tick_at(t) + 12, (uint32_t)(gPortRandNext >> 32));
            wr32(tick_at(t) + 16, gPortVu0R);
            wr32(tick_at(t) + 20, gPortMtDraws - s->mtBase);
        }
        return;
    }
    /* play: the clip's generators at this tick's top (as bt3_ttrec.c's playback: libc rand and VU0 R as recorded, the
       twister brought from the clip's tick 0 to the recorded number of draws), so what this run's pictures drew from
       them cannot move the fight's numbers (a clip recorded without a window plays the same in one, and the reverse) */
    if (t < sH.ticks) {
        const unsigned char *g = tick_at(t);
        uint32_t want = rd32(g + 20);
        gPortRandNext = (unsigned long long)rd32(g + 8) | (unsigned long long)rd32(g + 12) << 32;
        gPortVu0R = rd32(g + 16);
        memcpy(gRandState, s->mt, sizeof(s->mt));
        gRandIndex = s->mtIdx;
        while (s->mtDraws < want) { /* (fewer draws than this run already made, TRY: left as it is) */
            Rand_Next();
            s->mtDraws++;
        }
        memcpy(s->mt, gRandState, sizeof(s->mt));
        s->mtIdx = gRandIndex;
        gPortMtDraws = s->mtBase + s->mtDraws;
    }
    /* (part 222, B2) the page's Cross (WATCH -> TRY, full screen) or TRY's Triangle (TRY -> the page): the mode changes and
       the loop's start is put back now, as a cycle's restart (the mode only decides the inputs from the loop's start on) */
    if (sWantExit && !gPortResim) { /* the page's Triangle: the fight ends as the pause's "Character Select" ends it */
        sWantExit = 0;
        sWant = 0;
        Port_SyncTestForget(); /* (a change made here, outside the frame's own steps: the SYNCTEST does not compare it) */
        BattleResult_Set(8 /* BTL_RESULT_ABORT */, 0x10);
        snprintf(text0, sizeof text0, "page: Triangle at clip tick %d: back to the technique list", t);
        sc_say(text0);
    }
#ifdef BT3_TRAINER_TOOLS /* (part 250: the clip cleaning tool, only in a training authoring build: build.sh --trainer-tools) */
    edit_take(); /* (part 249) the page's cleaning: a press removed / undone, then the loop again (sWant below) */
#endif
    if (sWant != 0 && sSnapTaken && !gPortResim && (sMode == SC_WATCH || sMode == SC_TRY)) {
        int to = sWant;
        sWant = 0;
        if (to != sMode || sWantForce) {
            char text[120];
            snprintf(text, sizeof text, "page: %s at clip tick %d: the loop starts again in %s",
                     sWantQuick ? "L1 + R1 (quick restart)" : sWantForce ? "the pause's \"Reset standing position\""
                     : sWantWatch ? "the pause's \"Watch Again\"" : to == SC_TRY ? "Cross" : "Triangle", t,
                     to == SC_TRY ? "TRY, full screen, with sound" : "WATCH, on the technique's page");
            sWantForce = 0;
            sWantQuick = 0;
            sWantWatch = 0;
            sc_say(text);
            sMode = to;
            sLoadT0 = SDL_GetTicksNS();
            Port_TasSnapLoad(sSnap); /* (does not return: snap_save returns a second time; the streams take the new gain there) */
        }
    }
    /* play: the restart first (WATCH: the clip's end; TRY: ~1 s after the cycle's first verdict, or after the clip's end) */
    if (sSnapTaken && !gPortResim && t > sH.loopStart) {
        int end = sMode == SC_WATCH ? sH.ticks : sVerdictTick >= 0 ? sVerdictTick + RESTART_TICKS : sH.ticks + RESTART_TICKS;
        if (sMode == SC_TRY && sVerdictTick < 0 && sVerdictSeq != sCycleSeq) {
            sVerdictTick = t; /* (the cycle's first verdict, given during the last tick) */
            end = t + RESTART_TICKS;
        }
        if (t >= end) {
            cycle_end(t);
            sLoadT0 = SDL_GetTicksNS();
            Port_TasSnapLoad(sSnap); /* (does not return: snap_save returns a second time) */
        }
    }
    if (t == sH.loopStart) {
        sc_start_conditions();
        if (!sSnapTaken && !gPortResim) {
            if (snap_save()) {
                after_load();
            } else if (sMode != SC_OFF) {
                cycle_begin();
            }
        }
        if (poslog_level() >= 1 && !gPortResim) {
            poslog("loopstart", t);
        }
    }
    if (poslog_level() >= 1 && !gPortResim && !sSnapTaken && t < sH.loopStart && t < sH.ticks) {
        static int leadOos = -1, leadOk;
        uint32_t want = rd32(tick_at(t)), now = Bt3TtRec_TickChecksum();
        if (t == 0) {
            leadOos = -1;
            leadOk = 0;
        }
        if (now == want) {
            leadOk++;
        } else if (leadOos < 0) {
            leadOos = t;
            fprintf(stderr, "poslog lead-in OUT OF SYNC at clip tick %d (%d ticks equal before; checksum %08X, the clip's %08X)\n", t, leadOk,
                    now, want);
            poslog("lead-oos", t);
        }
        if (t == sH.loopStart - 1) {
            fprintf(stderr, "poslog lead-in: %d of %d ticks equal to the clip's\n", leadOk, sH.loopStart);
        }
    }
    {   /* (part entren15, testing) BT3_TRAINER_TRYCHECK=1: the practice's ticks compared with the clip's too; the cycle's
           end line says the first one that differs (with the clip's own record as the student, BT3_TRAINER_TRYCLIP=0:
           none; with the pad: where the student first did otherwise) */
        static int check = -1;
        if (check < 0) {
            check = getenv("BT3_TRAINER_TRYCHECK") != NULL;
        }
        if (check && sMode == SC_TRY && !gPortResim && sSnapTaken && t >= sH.loopStart && t < sH.ticks) {
            if (t == sH.loopStart || sTryOosCycle != sCycle) {
                sTryOosCycle = sCycle;
                sTryOos = -1;
            }
            if (sTryOos < 0 && Bt3TtRec_TickChecksum() != rd32(tick_at(t))) {
                sTryOos = t;
            }
        }
    }
    if (sMode == SC_WATCH && !gPortResim && sSnapTaken && t >= sH.loopStart && t < sH.ticks) {
        uint32_t want = rd32(tick_at(t)), now = Bt3TtRec_TickChecksum();
#ifdef BT3_TRAINER_TOOLS /* (part 250: the clip cleaning tool, only in a training authoring build: build.sh --trainer-tools) */
        if (sEditRebase == 1) { /* (part 249) the first cycle after a cleaning: its ticks' checksums are the clip's new ones */
            wr32(tick_at(t), now);
            want = now;
        }
#endif
        if (now == want) {
            sOk++;
        } else if (sOosAt < 0) {
            char text[200];
            sOosAt = t;
            snprintf(text, sizeof text, "watch cycle %d: OUT OF SYNC at clip tick %d (fight frame %d, the clip's %d): checksum %08X, the clip's %08X",
                     sCycle, t, BtlChar_GetFrame(), (int)rd32(tick_at(t) + 4), now, want);
            sc_say(text);
        }
    }
}

/* (part 235) while recording, the fighter the pad drives when it is not simply fighter 0 (-1: fighter 0 as always, the
   other fighter left to its own input): pass 1 = BT3_TRAINER_FIRST's fighter, pass 2 = the other one */
static int rec_ctl(void) {
    if (sRecPass == 2) {
        return 1 - sRecFirst;
    }
    if (sPad2) {
        return -1; /* (part trainer15) pass 1 with two controllers: each fighter its own (Bt3Trainer_PadFor) */
    }
    if (sRecStart < 0) {
        return sPosCtl == 1 ? 1 : -1; /* (part 236) positioning: the fighter F6 chose */
    }
    return sRecFirst == 1 ? 1 : -1;
}

/* (part trainer15, the owner: "poder controlar los 2 personajes a la vez ... que con un botón asigne el mando 2 al
   oponente") src/battle/btl_input.c: the game's controller fighter f reads instead of its own (its CPU's injected input),
   -1 = as always. While recording with BT3_TRAINER_PAD2=1 / F5, in pass 1 (the positioning and the take) fighter 1 reads
   controller 2 (the game's pad 1: F1's "player 2" controller) as a player's fighter does, from the first Fight tick on;
   fighter 0 keeps controller 1. What it does is recorded as any input (the clip plays it back the same: WATCH and TRY
   never ask). Pass 2 is as before (controller 1 over pass 1). */
int Bt3Trainer_PadFor(int f) {
    if (f != 1 || !sPad2 || sMode != SC_REC || !sDev || sRecPass != 1 || !gBt3TrainerState.isTick || gBt3TrainerState.tick < 0) {
        return -1;
    }
    return 1;
}

/* ---- btl_input.c ---- */
int Bt3Trainer_Input(int f, unsigned int *buttons, unsigned char *stick) {
    Bt3TrainerState *s = &gBt3TrainerState;
    unsigned char *x;
    int phase;
    /* (part 240) before the clip's first tick (the game's "Ready" / "Fight!" intro: fight frames 0..83) a fighter on a pad
       already moves (held up: walked; R1: flew up), and a clip starts recording only at its first Fight tick: what the pad
       did there was never in the clip, so WATCH / TRY replayed the lead-in from another start and the loop began with that
       fighter elsewhere (the user: his fighter on the ground instead of next to the opponent in the sky). A pad fighter
       takes no input until the first tick in every scenario mode (the CPUs are left to the game, as recorded). */
    if (s->tick < 0 && (sMode == SC_REC || sMode == SC_WATCH || sMode == SC_TRY) && f >= 0 && f < CLIP_FIGHTERS &&
        !(BtlChar_PortRecCtrl(f) & 0x100)) {
        *buttons = 0;
        stick[0] = stick[1] = 0x7F;
        return 1;
    }
    if ((f == 0 || f == 1) && s->isTick && s->tick >= 0 &&
        ((sMode == SC_REC && rec_ctl() >= 0) || (sMode == SC_TRY && sH.student == 1 && s->tick >= sH.loopStart))) {
        /* (parts 234 / 235) the pad given to another fighter, while recording (pass 1 of the fighter BT3_TRAINER_FIRST
           names, pass 2 of the other) or in the practice of a clip whose student is fighter 1: the pad's sample is
           what fighter 0 was given (fighter 0 is sampled first: btl_char_mgr.c BtlChars_SampleInput); the fighter the
           pad does not drive takes its pass-1 record / the clip's record, or, in pass 1, nothing (it stands). */
        int ctl = sMode == SC_TRY ? 1 : rec_ctl(), other;
        unsigned char *rec = NULL;
        if (sP2Tick != s->tick) {
            sP2Tick = s->tick;
            sP2Phase[0] = sP2Phase[1] = 0;
        }
        phase = sP2Phase[f]++ > 0;
        if (f == 0) {
            sP2Btn[phase] = *buttons;
            sP2Stick[phase][0] = stick[0];
            sP2Stick[phase][1] = stick[1];
        }
        if (f == ctl) {
            if (ctl == 0) {
                return 0; /* (the pad's own fighter) */
            }
            *buttons = sP2Btn[phase];
            stick[0] = sP2Stick[phase][0];
            stick[1] = sP2Stick[phase][1];
            return 1;
        }
        other = f;
        if (sMode == SC_TRY) {
            rec = s->tick < sH.ticks && other < sH.fighters ? tick_at(s->tick) + CLIP_TICKHEAD + other * CLIP_REC : NULL;
        } else if (sRecPass == 2 && s->tick < sRecCap && s->tick < sRecEnd) {
            rec = tick_at(s->tick) + CLIP_TICKHEAD + other * CLIP_REC;
        }
        if (rec == NULL) {
            if (other == 1 && sMode == SC_REC) {
                return 0; /* (pass 1 of fighter 0: the CPU fighter 1 stands, as before) */
            }
            *buttons = 0; /* (a neutral record: the fighter stands) */
            stick[0] = stick[1] = 0x7F;
            return 1;
        }
        if (phase == 0 || !(rec[6] & 8)) {
            *buttons = rd32(rec);
            stick[0] = rec[4];
            stick[1] = rec[5];
        } else {
            *buttons = rd32(rec + 8);
            stick[0] = rec[12];
            stick[1] = rec[13];
        }
        return 1;
    }
    if (sMode != SC_WATCH && sMode != SC_TRY) {
        return 0;
    }
    if (!s->isTick || s->tick < 0 || f < 0 || f >= CLIP_FIGHTERS) {
        return 0;
    }
    if (sMode == SC_TRY && s->tick >= sH.loopStart && s->tick < sH.ticks && f >= 0 && f < sH.fighters) {
        /* (part entren15, round 3) a technique's own practice rules (Bt3Trainer_MenuTry):
           TRY_AUTO_FIRST: the student's first press of sTryAutoMask in the loop (I01: the Hyper Smash, Square and a
           direction held to its charge) is the clip's own, from the loop's start to the tick it is let go: the pad takes
           over after it;
           TRY_RIVAL_ZC: the rival plays no recorded button (it stands; Bt3Trainer_AutoZc counters for it). */
        int other = 1 - trainee();
        if ((sTryMode & TRY_AUTO_FIRST) && f == trainee() && s->tick < try_auto_end()) {
            phase = s->sampled[f]++;
            x = tick_at(s->tick) + CLIP_TICKHEAD + f * CLIP_REC;
            if (phase == 0 || !(x[6] & 8)) {
                *buttons = rd32(x);
                stick[0] = x[4];
                stick[1] = x[5];
            } else {
                *buttons = rd32(x + 8);
                stick[0] = x[12];
                stick[1] = x[13];
            }
            return 1;
        }
        if ((sTryMode & TRY_RIVAL_ZC) && f == other) {
            s->sampled[f]++;
            *buttons = 0;
            stick[0] = stick[1] = 0x7F;
            return 1;
        }
    }
    {   /* (part entren15, testing) BT3_TRAINER_TRYCLIP=<n>: in the practice the trainee plays the clip's own record n ticks
           late (n < 0: early), as a player pressing like the demo, so the practice's cue, verdicts and "Success!" can be
           checked without a person at the pad. Unset (always for a player): the trainee is the pad, as before. */
        static int tryClip = -1, tryOff;
        if (tryClip < 0) {
            tryClip = getenv("BT3_TRAINER_TRYCLIP") != NULL;
            tryOff = tryClip ? atoi(getenv("BT3_TRAINER_TRYCLIP")) : 0;
        }
        if (sMode == SC_TRY && f == 0 && s->tick >= sH.loopStart && tryClip) {
            int tt = s->tick - tryOff;
            phase = s->sampled[f]++;
            if (tt < sH.loopStart || tt >= sH.ticks) {
                *buttons = 0;
                stick[0] = stick[1] = 0x7F;
                return 1;
            }
            x = tick_at(tt) + CLIP_TICKHEAD + f * CLIP_REC;
            if (phase == 0 || !(x[6] & 8)) {
                *buttons = rd32(x);
                stick[0] = x[4];
                stick[1] = x[5];
            } else {
                *buttons = rd32(x + 8);
                stick[0] = x[12];
                stick[1] = x[13];
            }
            return 1;
        }
    }
    if (sMode == SC_TRY && f == 0 && s->tick >= sH.loopStart) {
        return 0; /* (the trainee: the pad) */
    }
    phase = s->sampled[f]++;
    if (s->tick >= sH.ticks || f >= sH.fighters) {
        *buttons = 0; /* (past the clip: a neutral record) */
        stick[0] = stick[1] = 0x7F;
        return 1;
    }
    x = tick_at(s->tick) + CLIP_TICKHEAD + f * CLIP_REC;
    if (phase == 0 || !(x[6] & 8)) {
        *buttons = rd32(x);
        stick[0] = x[4];
        stick[1] = x[5];
    } else {
        *buttons = rd32(x + 8);
        stick[0] = x[12];
        stick[1] = x[13];
    }
    return 1;
}

void Bt3Trainer_RecInput(int f, unsigned int buttons, unsigned char *stick) {
    Bt3TrainerState *s = &gBt3TrainerState;
    unsigned char *x;
    int phase;
    if (sMode != SC_REC || !s->isTick || s->tick < 0 || f < 0 || f >= CLIP_FIGHTERS) {
        return;
    }
    phase = s->sampled[f]++;
    if (gPortResim || sRecDone || s->tick >= sRecCap || f >= sH.fighters) {
        return;
    }
    x = tick_at(s->tick) + CLIP_TICKHEAD + f * CLIP_REC;
    if (phase == 0) {
        wr32(x, buttons);
        x[4] = stick[0];
        x[5] = stick[1];
        x[6] |= 1;
    } else {
        wr32(x + 8, buttons);
        x[12] = stick[0];
        x[13] = stick[1];
        x[6] |= 8;
    }
    x[7] = 0xFF;
}

/* ---- queries (T3, the button viewer) ---- */
int Bt3Trainer_ClipInput(int f, unsigned int *buttons, unsigned char *stick) {
    int t = gBt3TrainerState.tick;
    unsigned char *x;
    if ((sMode != SC_WATCH && sMode != SC_TRY) || t < 0 || t >= sH.ticks || f < 0 || f >= sH.fighters) {
        return 0;
    }
    x = tick_at(t) + CLIP_TICKHEAD + f * CLIP_REC;
    if (buttons != NULL) {
        *buttons = rd32(x);
    }
    if (stick != NULL) {
        stick[0] = x[4];
        stick[1] = x[5];
    }
    return 1;
}

int Bt3Trainer_LastVerdict(int *kind, int *n, int *press, int *contact, int *len) {
    int seq = sVerdictSeq;
    if (seq == 0) {
        return 0;
    }
    if (kind != NULL) {
        *kind = sVerdict[0];
    }
    if (n != NULL) {
        *n = sVerdict[1];
    }
    if (press != NULL) {
        *press = sVerdict[2];
    }
    if (contact != NULL) {
        *contact = sVerdict[3];
    }
    if (len != NULL) {
        *len = sVerdict[4];
    }
    return seq;
}

int Bt3Trainer_ScenarioInfo(int *mode, int *cycle, int *tick, int *loopStart, int *ticks) {
    if (sMode != SC_WATCH && sMode != SC_TRY) {
        return 0;
    }
    if (mode != NULL) {
        *mode = sMode;
    }
    if (cycle != NULL) {
        *cycle = sShowCycle;
    }
    if (tick != NULL) {
        *tick = sShowTick;
    }
    if (loopStart != NULL) {
        *loopStart = sH.loopStart;
    }
    if (ticks != NULL) {
        *ticks = sH.ticks;
    }
    return 1;
}

void Bt3Trainer_SetSlow(int percent) {
    sSlow = percent < 10 ? 10 : percent > 100 ? 100 : percent;
}

/* WATCH's slow motion: the blanks' pace only (presentation; every step of the game is computed as always). */
static int box_asked(void);
/* (part 245) 1 while a clip's lead-in (what was recorded before the loop's start mark: the positioning, the fight's intro)
   runs before its loop's first start: hidden and fast on the technique's page (WATCH, part 220) and now in the practice
   too. The user, TRY of his clip: "no hace nada, se queda todo quieto": its 2438-tick lead-in (81 s of his positioning)
   played at normal pace in front of him with his pad unused (the clip drives both fighters until the loop), so for a
   minute and a half nothing answered him. The practice entered from the page starts after the page's loop start: no
   change there. Presentation only (the blanks' pace and which pictures are shown). */
static int lead_hidden(void) {
    return !sSnapTaken && ((sMode == SC_WATCH && box_asked()) || sMode == SC_TRY);
}
int PortTrainer_SpeedPercent(void) {
    if (lead_hidden()) { /* (= Bt3Trainer_PageHidden, read without parsing: any thread; part 245: TRY too) */
        return PAGE_FAST; /* (part 220: the page's hidden lead-in runs fast: the loop shows sooner) */
    }
    return sMode == SC_WATCH ? sSlow : 100;
}

/* ---- Part B0 (part 219, TRAINING_DEMO_BOX_RECON.md section 5): the scenario drawn small in a box ----
   BT3_TRAINER_BOX=x,y,w,h (testing; B2 will set it from the menu): while a scenario plays in WATCH the fight's picture is
   drawn into that rectangle of the 512 x 448 picture (src/battle/btl_cam.c BtlCam_PortBoxDraw), without the HUD, with
   black around it. Drawing only: these variables are not game state (this file is not in PORT_STATE). */
/* (sBoxParsed, sBoxOk, sBox, sBoxDrawing: declared above, beside sSlow) */

int Bt3Trainer_Box(int *x, int *y, int *w, int *h) {
    int mode = 0;
    if (!sBoxParsed) {
        const char *e = getenv("BT3_TRAINER_BOX");
        char text[160];
        sBoxParsed = 1;
        if (e != NULL && e[0] != '\0') {
            if (sscanf(e, "%d,%d,%d,%d", &sBox[0], &sBox[1], &sBox[2], &sBox[3]) == 4 && sBox[0] >= 0 && sBox[1] >= 0 &&
                sBox[2] >= 32 && sBox[3] >= 32 && sBox[0] + sBox[2] <= 512 && sBox[1] + sBox[3] <= 448) {
                sBoxOk = 1;
                snprintf(text, sizeof text, "box: WATCH drawn in x %d..%d y %d..%d of the 512 x 448 picture", sBox[0],
                         sBox[0] + sBox[2] - 1, sBox[1], sBox[1] + sBox[3] - 1);
            } else {
                snprintf(text, sizeof text, "BT3_TRAINER_BOX=%s: x,y,w,h inside the 512 x 448 picture, w and h at least 32: ignored", e);
            }
            sc_say(text);
        }
    }
    if ((!sBoxOk && !sMenuPage) || !Bt3Trainer_ScenarioInfo(&mode, NULL, NULL, NULL, NULL) || mode != SC_WATCH) {
        return 0;
    }
    {   /* (part 222) the menu's page: B1's box */
        const int *b = sMenuPage ? kMenuBox : sBox;
        *x = b[0];
        *y = b[1];
        *w = b[2];
        *h = b[3];
    }
    return 1;
}

/* (part 222) the page's box is asked for (the menu's page, or BT3_TRAINER_BOX), read without parsing: any thread */
static int box_asked(void) {
    return sMenuPage || (sBoxParsed && sBoxOk);
}

void Bt3Trainer_BoxSetDrawing(int on) {
    sBoxDrawing = on;
}

/* src/battle/hud_0.c: 1 while the box is drawn (the HUD is left out) */
int Bt3Trainer_BoxDrawing(void) {
    return sBoxDrawing;
}

/* ---- Part B1 (part 220, TRAINING_DEMO_BOX_RECON.md section 5 row B1): the technique's page around the box ----
   The page is on exactly when the box is (a scenario in WATCH with BT3_TRAINER_BOX: decided before the fight, the same
   on every run). While it is on the pause does not open (src/battle/hud_e_d.c BtlPause_CheckOpen); until the clip's loop
   starts (the snapshot of its first tick is taken) the page is "hidden": the fight's intro, "Ready? Fight" and the clip's
   lead-in run under an empty box, at PAGE_FAST (presentation: the blanks' pace). Nothing here is game state. */
int Bt3Trainer_PageOn(void) {
    int x, y, w, h;
    return Bt3Trainer_Box(&x, &y, &w, &h);
}

int Bt3Trainer_PageHidden(void) {
    return Bt3Trainer_PageOn() && !sSnapTaken;
}

/* (part 220, the user after the first page: "tampoco hace falta audio en el loop como tal, porque estar escuchando en loop
   el entrenamiento es insufrible") The technique's page is silent: gs/snd_adx.c (music, the announcer's and the
   fighters' voices, the stage's sound) and gs/snd_se.c (the effect banks) give every sound a gain of 0 while this is 1.
   The game asks for its sounds as always (nothing of the game changes): only what reaches the speakers. Any thread; from
   the environment (testing gate, as the box; B2 sets it from the menu) so that what starts before the fight's first
   iteration (its music) is silent too; a scenario that was refused gives its sound back to what starts after. */
int PortTrainer_Quiet(void) {
    static int q = -1;
    if (q < 0) {
        const char *b = getenv("BT3_TRAINER_BOX"), *f = getenv("BT3_TRAINER_SCENARIO"), *m = getenv("BT3_TRAINER_MODE");
        q = b != NULL && b[0] != '\0' && f != NULL && f[0] != '\0' && (m == NULL || strcmp(m, "watch") == 0);
    }
    if (sMenuPage) { /* (part 222) the menu's page: set before the fight (its music too); silent in WATCH only, TRY sounds */
        return sMode == SC_WATCH && sChecked >= 0;
    }
    if (sScInit && sMode == SC_TRY && !sSnapTaken && sChecked >= 0) { /* (part 245) TRY's hidden fast lead-in: no sound */
        return 1;
    }
    return q && (!sScInit || sMode == SC_WATCH) && sChecked >= 0 && !Port_NetActive() && !Port_NetSession();
}

/* (part 220, the user: "al inicio se escucha como la pantalla se pone en negro y simplemente lo pone muy rapido") gs_draw.c's
   frame skip: while the page waits for the clip's loop (its lead-in, the fight's intro and "Ready? Fight") no picture is
   recorded or shown after the page's first one, so nothing of the lead-in is seen and it runs as fast as the game can
   compute it; the first picture after the loop start is shown again. Presentation only (the renderer's own skip). */
int PortTrainer_HideFrame(void) {
    if (!lead_hidden()) {
        return 0;
    }
    if (!sHideShown) {
        sHideShown = 1; /* (the page's first picture: the painting and the texts, the box with the painting behind) */
        return 0;
    }
    return 1;
}

/* (part 250, battle.c Battle_Loop) 1 = this hidden lead-in tick prepares no drawing at all: after the lead-in's first
   (frozen) picture none of its pictures is ever shown (PortTrainer_HideFrame). The user: "es normal que tarde bastante en
   esta pantalla de carga? ... podemos mejorar la carga de esto?": the wait was the lead-in computed again (his clip: 2522
   ticks with the intro), about 4.5 ms a tick, of which about half was preparing pictures nobody sees. The fight's steps
   are not touched (checked tick by tick: BT3_TRAINER_POSLOG "lead-in: N of N ticks equal"). BT3_TRAINER_DRAWLEAD=1
   (testing): drawn as before, to compare. */
int Bt3Trainer_LeadFast(void) {
    static int drawLead = -1;
    if (drawLead < 0) {
        drawLead = getenv("BT3_TRAINER_DRAWLEAD") != NULL;
    }
    return !drawLead && !gPortResim && sHideShown && lead_hidden();
}

int Bt3Trainer_ClipInputAt(int f, int t, unsigned int *buttons) {
    unsigned char *x;
    if ((sMode != SC_WATCH && sMode != SC_TRY) || t < 0 || t >= sH.ticks || f < 0 || f >= sH.fighters || buttons == NULL) {
        return 0;
    }
    x = tick_at(t) + CLIP_TICKHEAD + f * CLIP_REC;
    *buttons = (x[6] & 8) ? rd32(x + 8) : rd32(x); /* (the fresh sample is the one the game used after a freeze) */
    return 1;
}

/* BT3_TRAINER_PAGE=<technique id of the menu's table> (testing; B2: the menu's technique), else the clip's validator. */
const char *Bt3Trainer_PageTech(void) {
    const char *e = getenv("BT3_TRAINER_PAGE");
    if (sMenuPage && sMenuTech != NULL) { /* (part 222) the menu's technique */
        return sMenuTech;
    }
    if (e != NULL && e[0] != '\0') {
        return e;
    }
    return (sMode == SC_WATCH || sMode == SC_TRY) && sH.tech >= 0 && sH.tech < BT3T_COUNT ? kTech[sH.tech].id : NULL;
}

/* ---- Part B2 (part 222, TRAINING_DEMO_BOX_RECON.md section 5 row B2): the menu's technique fight ----
   src/menu/port_trainmenu.c PortTrn_Leave, before the fight: the technique's clip, built into the program
   (bt3_trainer_clips.c, made from port/assets/trainer/<technique id>.clip by port/tools/trainer_clips.py), plays in WATCH
   on the technique's page (B1's box, texts, button viewer, silence), as BT3_TRAINER_SCENARIO + BT3_TRAINER_MODE=watch +
   BT3_TRAINER_BOX + BT3_TRAINER_PAGE did for testing. A technique without a clip: nothing (the fight of part 217, no page).
   The environment still wins when it names a scenario, a mode, a recording or F8 (testing; clips are recorded through the
   menu with BT3_TRAINER_MODE=rec). Bt3Trainer_MenuScenario(NULL) after the fight (PortTrn_AfterBattle): everything off.
   Returns 1 when the page will show. Nothing here is game state: the clip and the mode are set before the fight; the
   mode then changes only through a restart of the loop (Bt3Trainer_LoopTop, never while frames are re-run). */
/* (the built-in clips' table: declared above, part 249) */

static void sc_reset(void) {
    free(sTicks);
    sTicks = NULL;
    sRecCap = 0;
    memset(&sH, 0, sizeof sH);
    sMode = SC_OFF;
    sRulesSet = 0;
    sRules = 0;
    sPath[0] = '\0';
    sChecked = 0;
    sSnapTaken = 0;
    sCycle = sCycleSeq = 0;
    sVerdictTick = sOosAt = -1;
    sOk = 0;
    sShowTick = sShowCycle = 0;
    sWant = 0;
    sWantExit = 0;
    sWantWatch = 0; /* (part vermas102) */
    sSwallow = 0;
    sSwallowArm = 0;
    sUiSePending = 0;
    sHideShown = 0;
    sMenuOn = sMenuPage = 0;
    sMenuTech = NULL;
    fix_reset(); /* (part trainer15) */
#ifdef BT3_TRAINER_TOOLS /* (part 250: the clip cleaning tool, only in a training authoring build: build.sh --trainer-tools) */
    sEditOn = sEditOp = sEditRebase = 0; /* (part 249) */
#endif
}

int Bt3Trainer_MenuScenario(const char *id) {
    const char *e[4];
    char text[200];
    int i, k;
    sc_init();
    if (sMenuOn) {
        sc_reset();
    }
    e[0] = getenv("BT3_TRAINER_SCENARIO");
    e[1] = getenv("BT3_TRAINER_MODE");
    e[2] = getenv("BT3_TRAINER_REC");
    e[3] = sDev ? "1" : NULL;
    if (id == NULL || Port_NetActive() || Port_NetSession()) {
        return 0;
    }
    for (k = 0; k < 4; k++) {
        if (e[k] != NULL && e[k][0] != '\0') {
            sc_say("the menu's technique: the environment's scenario / recording is used (testing), not the built-in clip");
            return 0;
        }
    }
    {   /* (part 232, the recording mode) a clip the player recorded for this technique, <saves>/trainer_clips/<id>.clip,
           plays instead of the built-in one; a file that cannot be read or is damaged: the built-in one */
        char path[700];
        FILE *fp;
        clips_dir(path, sizeof path);
        snprintf(path + strlen(path), sizeof path - strlen(path), "/%s.clip", id);
        fp = fopen(path, "rb");
        if (fp != NULL) {
            fclose(fp);
            for (i = 0; i < gBt3TrainerClipCount && strcmp(gBt3TrainerClips[i].id, id) != 0; i++) {
            }
            if (clip_read(path)) {
                snprintf(sPath, sizeof sPath, "%s", path);
                sMode = SC_WATCH;
                sRules = sH.trainRules;
                sMenuOn = 1;
                sMenuPage = 1;
                sMenuTech = i < gBt3TrainerClipCount ? gBt3TrainerClips[i].id : NULL;
                if (sMenuTech == NULL) {
                    static char idCopy[32];
                    snprintf(idCopy, sizeof idCopy, "%s", id);
                    sMenuTech = idCopy;
                }
                snprintf(text, sizeof text, "the menu's technique %s: the player's clip \"%s\" in WATCH on the page (%d ticks, loop from tick %d)",
                         id, path, sH.ticks, sH.loopStart);
                sc_say(text);
                return 1;
            }
            sc_reset();
        }
    }
    for (i = 0; i < gBt3TrainerClipCount; i++) {
        if (strcmp(gBt3TrainerClips[i].id, id) == 0) {
            break;
        }
    }
    if (i >= gBt3TrainerClipCount) {
        snprintf(text, sizeof text, "the menu's technique %s has no clip yet: its fight without the page", id);
        sc_say(text);
        return 0;
    }
    snprintf(sPath, sizeof sPath, "(built in) %s", id);
    if (gBt3TrainerClips[i].raw != 0) { /* (part entren15) a packed clip: unpacked here, once per fight */
        size_t got = 0;
        void *raw = tinfl_decompress_mem_to_heap(gBt3TrainerClips[i].data, gBt3TrainerClips[i].size, &got, TINFL_FLAG_PARSE_ZLIB_HEADER);
        int ok = raw != NULL && got == gBt3TrainerClips[i].raw && clip_parse(sPath, (const unsigned char *)raw, (long)got);
        if (raw == NULL || got != gBt3TrainerClips[i].raw) {
            snprintf(text, sizeof text, "the menu's technique %s: its built-in clip could not be unpacked (%u of %u bytes)", id,
                     (unsigned)got, gBt3TrainerClips[i].raw);
            sc_say(text);
        }
        mz_free(raw);
        if (!ok) {
            return 0;
        }
    } else if (!clip_parse(sPath, gBt3TrainerClips[i].data, (long)gBt3TrainerClips[i].size)) {
        return 0;
    }
    sMode = SC_WATCH;
    sRules = sH.trainRules;
    sMenuOn = 1;
    sMenuPage = 1;
    sMenuTech = gBt3TrainerClips[i].id;
    snprintf(text, sizeof text, "the menu's technique %s: its clip in WATCH on the page (%d fighters, %d ticks, loop from tick %d, rules 0x%02X, recorded by %s)",
             id, sH.fighters, sH.ticks, sH.loopStart, sH.trainRules, sH.build);
    sc_say(text);
    return 1;
}

/* plat_stub.c scePad2Read, every controller read (the game's thread), after the read and before the game sees it.
   While a page is on (WATCH with its box) the game gets idle controllers: the clip plays exactly as it was recorded
   (found in part 222: a button pressed during the page's hidden lead-in reached the fight before the clip's first tick,
   e.g. the Cross that chose the technique held on, and the loop never matched its clip again; the recording itself had
   idle controllers). Decided by the scenario's mode only, which changes only at a restart of the loop: deterministic.
   The menu's page also takes its own buttons here, from controller 0's read (its new presses; not while frames are
   re-run): Cross = the same loop at full screen to practise (TRY), Triangle = back to the technique list (the fight
   is left as the pause's "Character Select", id 0xD, leaves a training technique's fight); in TRY, Triangle = back to
   the page. Each is taken at the next fight tick's top (Bt3Trainer_LoopTop). */
#define RAW_TRIANGLE 0x1000 /* (the read's buttons, active low: gs/gs_input.c B_*) */
#define RAW_CROSS 0x4000
#define RAW_SQUARE 0x8000 /* (part 247) */
#define RAW_CIRCLE 0x2000 /* (part 248) */
#define RAW_L1B 0x0400   /* (part entren15: the practice's quick restart, L1 + R1) */
#define RAW_R1B 0x0800
#ifdef BT3_TRAINER_TOOLS /* (part 250: the clip cleaning tool, only in a training authoring build: build.sh --trainer-tools) */
#define RAW_UP 0x10 /* (part 249: the cleaning list) */
#define RAW_RIGHT 0x20
#define RAW_DOWN 0x40
#define RAW_LEFT 0x80
#define RAW_R1 0x800
#endif
/* (part 248) the page's replay speed in percent (100, 50, 25), for its prompt */
int Bt3Trainer_PageSpeed(void) {
    return sSlow;
}
/* (part 247, the user: "poder ocultar los inputs del oponente dentro del menu para que solo aparezcan los que tenes que
   hacer vos") the page's Square: its button viewer shows only the student's buttons (1) or both fighters' (0). This PC's
   choice for the session, kept from page to page; drawing only (not game state). */
static volatile int sPageOnlyYou;
int Bt3Trainer_PageOnlyYou(void) {
    return sPageOnlyYou;
}
void PortTrainer_PadGate(int socket, unsigned char *data) {
    static unsigned int prev;
    int k;
    if (sMode != SC_WATCH && sMode != SC_TRY) {
        prev = 0;
        return;
    }
    if (sMenuPage && socket == 0 && !gPortResim) {
        unsigned int now = ~((unsigned int)data[0] | (unsigned int)data[1] << 8) & 0xFFFFu, edge = now & ~prev;
        prev = now;
#ifdef BT3_TRAINER_TOOLS /* (part 250: the clip cleaning tool, only in a training authoring build: build.sh --trainer-tools) */
        if (sMode == SC_WATCH && sEditOn) { /* (part 249) the cleaning list: its own buttons, nothing else of the page */
            int n = Bt3Trainer_EditRow(sEditSide, -1, NULL, NULL, NULL);
            if (edge & RAW_TRIANGLE) {
                sEditOn = 0;
                PortSe_PlayUi(2);
            } else if ((edge & RAW_CROSS) && n > 0 && sEditOp == 0) {
                sEditOp = 1;
                PortSe_PlayUi(1);
            } else if ((edge & RAW_SQUARE) && sEditOp == 0) {
                sEditOp = 2;
                PortSe_PlayUi(1);
            } else if (edge & RAW_UP) {
                sEditCur = sEditCur > 0 ? sEditCur - 1 : 0;
            } else if (edge & RAW_DOWN) {
                sEditCur = sEditCur < n - 1 ? sEditCur + 1 : (n > 0 ? n - 1 : 0);
            } else if ((edge & (RAW_LEFT | RAW_RIGHT)) && Bt3Trainer_EditRow(1 - sEditSide, -1, NULL, NULL, NULL) > 0) {
                sEditSide = 1 - sEditSide; /* (the other fighter's presses) */
                sEditCur = 0;
            }
            edge = 0;
        } else if (sMode == SC_WATCH && (edge & RAW_R1) && sSnapTaken && Bt3Trainer_CleanTool()) {
            sEditOn = 1; /* (part 249) R1: the cleaning list, the student's presses first */
            sEditSide = 0;
            sEditCur = 0;
            PortSe_PlayUi(1);
            edge = 0;
        }
#endif
        if (sMode == SC_WATCH && (edge & RAW_TRIANGLE)) {
            if (!sWantExit) {
                PortSe_PlayUi(2); /* (part 226: the game's "back" sound, as the training list's Triangle) */
            }
            sWantExit = 1;
        } else if (sMode == SC_WATCH && (edge & RAW_CROSS) && sSnapTaken && sWant != SC_TRY) {
            sWant = SC_TRY;
            sSwallow = now;  /* (part 226: the Cross that starts the practice, and whatever is held with it, is not the
                                fight's: kept from fighter 0 until it is let go) */
            sUiSePending = 1; /* (part 226: the game's "confirm" sound, played once the practice's loop is in place) */
        } else if (sMode == SC_WATCH && (edge & RAW_SQUARE) && sSnapTaken) {
            sPageOnlyYou = !sPageOnlyYou; /* (part 247) the viewer: only the student's buttons / both */
            PortSe_PlayUi(1);
            sc_say(sPageOnlyYou ? "page: Square: the viewer shows only the student's buttons" : "page: Square: the viewer shows both fighters' buttons"); /* (part entren15: in the log) */
        } else if (sMode == SC_WATCH && (edge & RAW_CIRCLE) && sSnapTaken) {
            /* (part 248, the user: "poner mas lento el clip en el menu ... solo en la repeticion en el menu con el monitor en
               pequeno") the page's Circle: the replay in the box at 100 -> 50 -> 25 -> 100 % (WATCH only: the practice and
               every other fight keep the normal pace; the blanks' pace only, PortTrainer_SpeedPercent) */
            Bt3Trainer_SetSlow(sSlow > 50 ? 50 : sSlow > 25 ? 25 : 100);
            PortSe_PlayUi(1);
            sc_say(sSlow == 50 ? "page: Circle: replay speed 50 %" : sSlow == 25 ? "page: Circle: replay speed 25 %" : "page: Circle: replay speed 100 %"); /* (part entren15: in the log) */
        }
        /* (part entren15, round 3, the owner: "una opción de reiniciar rápido con L1 + R1 dentro del try") in the practice
           L1 and R1 held together (the second of them just pressed) start the loop again at once, as the pause's "Reset
           standing position" does; the two buttons are kept from the fight until let go */
        if (sMode == SC_TRY && sSnapTaken && (now & (RAW_L1B | RAW_R1B)) == (RAW_L1B | RAW_R1B) &&
            (edge & (RAW_L1B | RAW_R1B)) != 0 && sWant == 0) {
            sWant = SC_TRY;
            sWantForce = 1;
            sWantQuick = 1;
            sSwallowArm = 1;
            PortSe_PlayUi(1);
        }
        /* (part 223, the user: "no volvamos con triángulo directamente": in TRY Triangle is the fight's again; the
           pause's two entries lead out, Bt3Trainer_TryPause) */
        if (sMode == SC_TRY) {
            if (sSwallowArm) { /* (the pause's "Reset standing position": its confirming press likewise) */
                sSwallowArm = 0;
                sSwallow = now;
            }
            sSwallow &= now; /* (a button let go is the fight's again) */
        }
    }
    if (sMode == SC_TRY && sSwallow != 0 && socket == 0) {
        /* (part 226, the user: "esa X no debería tomarla como que estoy moviendo algo, luego de esa X se deben tomar los
           inputs") the buttons held when the practice (re)started read as up for the game until released: a filter of
           the menu's own presses on what the game reads, only in the practice (the clip's WATCH does not read the pad) */
        data[0] |= (unsigned char)(sSwallow & 0xFF);
        data[1] |= (unsigned char)(sSwallow >> 8);
    }
    if (sMode == SC_WATCH && box_asked()) {
        data[0] = data[1] = 0xFF; /* (an idle controller, as plat_stub.c gives one) */
        for (k = 2; k < 6; k++) {
            data[k] = 0x80;
        }
        for (k = 6; k < 18; k++) {
            data[k] = 0;
        }
    }
}

/* (part 232, the recording mode: battle.c / port_trainpage.c draw its notice) 1 while a fight records a clip:
   *state 0 = waiting for the loop's start mark (F8), 1 = the start is marked (*tick = its clip tick), 2 = the clip was
   written (*saved = its file) or 3 = it could not be written, for the 5 s after; then the next recording needs the next
   fight. Read only. */
int Bt3Trainer_RecState(int *state, int *tick, const char **saved) {
    if (sMode != SC_REC || !sDev) {
        return 0;
    }
    /* (part 234) *tick is now the pass: 1 = the pad drives fighter 1 (fighter 0), 2 = it drives fighter 2 (fighter 1)
       over pass 1; state 2 after pass 1 stays up while F8 can start pass 2 */
    *tick = sRecPass;
    if (sRecSavedAt != 0) {
        /* (part trainer15) the window stays after a save: F7 / F10 record the clip again (it was hidden after 5 s) */
        *state = sRecFailed ? 3 : 2;
        *tick = sRecPassReady ? 1 : 2;
        *saved = sRecSaved;
        return 1;
    }
    if (sRecDone) {
        return 0;
    }
    *state = sRecPass == 2 || sRecStart >= 0 ? 1 : 0;
    return 1;
}

/* (part trainer15) the recording window's status line (port_trainpage.c PortTrainPage_RecFrame): controller 2 and the
   fixed gauges; 0 when there is nothing to say. Read only. */
int Bt3Trainer_RecPad2(void) {
    return sMode == SC_REC && sDev && sPad2 && sRecPass == 1;
}
int Bt3Trainer_RecStatus(char *out, int size) {
    char fx[160];
    int n = 0;
    if (sMode != SC_REC || !sDev || size <= 0) {
        return 0;
    }
    out[0] = '\0';
    if (sPad2) {
        n += snprintf(out + n, (size_t)(size - n), "Controller 2: opponent (F5)");
    }
    if (sFixOn && n < size - 8) {
        fix_text(fx, sizeof fx);
        n += snprintf(out + n, (size_t)(size - n), "%sFixed: %s", n ? "|" : "", fx);
    }
    return n > 0;
}

/* ---- Part 223 (the user's six requests after B2) ---- */
/* src/battle/hud_d_b.c: a menu technique's fight draws no "Ready" / "Fight!" announcement (drawing only). */
int PortTrainer_NoNotice(void) {
    return sMenuOn && (sMode == SC_WATCH || sMode == SC_TRY);
}

/* src/battle/hud_0.c: 1 while the practice (TRY) of a menu technique runs: its pause has only "Reset standing
   position" (the loop again from its start, Bt3Trainer_TryRestart) and "Return to Training Menu" (the pause's own
   "Character Select" path: the technique list); (part vermas102) and "Watch Again" between them (Bt3Trainer_TryWatch:
   the technique's page). Decided by the mode, which changes only at a restart: the same on every pass. */
int Bt3Trainer_TryPause(void) {
    return sMenuOn && sMode == SC_TRY && sSnapTaken;
}

/* The pause's "Reset standing position" in the practice: the loop starts again from its start at the next fight tick
   (the pause is closed by the caller). */
void Bt3Trainer_TryRestart(void) {
    if (Bt3Trainer_TryPause() && !gPortResim) {
        sWant = SC_TRY;
        sWantForce = 1;
        sSwallowArm = 1; /* (part 226: the confirming press is not the fight's) */
    }
}

/* (part vermas102, the owner: "en el menu dentro de 'try' de los entrenamientos nuevos me gustaría una opción de 'volver a
   ver el entrenamiento'") The pause's "Watch Again" in the practice: back to the technique's page, its clip in WATCH
   from the loop's start, at the next fight tick (the pause is closed by the caller). The same way the page's Cross
   comes to TRY, the other way round: the mode changes only at that restart of the loop (Bt3Trainer_LoopTop). */
void Bt3Trainer_TryWatch(void) {
    if (Bt3Trainer_TryPause() && !gPortResim) {
        sWant = SC_WATCH;
        sWantForce = 0;
        sWantQuick = 0;
        sWantWatch = 1;
    }
}

/* (request 5) The practice's last verdict was OK, `*age` ticks ago (the fight's frames since its contact); 0 when the
   current cycle has no OK. Read only (drawing). */
int Bt3Trainer_TryVerdict(int *kind, int *age);
int Bt3Trainer_TryOk(int *age) {
    int kind = -1;
    return Bt3Trainer_TryVerdict(&kind, age) && kind == 0;
}

/* (part 226) The practice cycle's last verdict: 1 with its kind (0 OK, 1 EARLY, 2 LATE, 3 LOCKOUT, 4 FREEZE) and `*age`
   ticks since its contact; 0 when this cycle has none. Read only (drawing). */
int Bt3Trainer_TryVerdict(int *kind, int *age) {
    if (!Bt3Trainer_TryPause() || sVerdictSeq == sCycleSeq) {
        return 0;
    }
    if (kind != NULL) {
        *kind = sVerdict[0];
    }
    if (age != NULL) {
        *age = BtlChar_GetFrame() - sVerdict[3];
    }
    return 1;
}

/* (request 6) The cue of a timed technique: the clip's own press of fighter 0 in the loop (the first new press after
   the loop's start, the demo's button(s)). Returns 1 with its buttons (BTLB_*) and how many ticks from now it comes
   (negative once past), from the clip only (read only). */
/* (part entren15) The menu technique's cue buttons (Bt3Trainer_MenuCue; 0 = the first new press, as before) and the
   clip ticks of the student's new presses of them in the loop (the clip's own moments: the owner's request "el propio
   clip muestra el momento donde se debe mostrar el input"). Drawing and the step's judging read them; not game state. */
static unsigned int sCueMask;
#define CUE_MAX 32
#define CUE_LIT 4 /* (port_trainpage.c TP_CUE_LIT: a press stays the one cued, lit, for this many ticks) */
void Bt3Trainer_MenuCue(unsigned int mask) {
    sCueMask = mask;
}
static int cue_ticks(int *out, int max) {
    int k, n = 0;
    unsigned int prev = 0, b = 0;
    for (k = sH.loopStart; k < sH.ticks && n < max; k++) {
        if (!Bt3Trainer_ClipInputAt(trainee(), k, &b)) {
            break;
        }
        b &= sCueMask;
        if ((b & ~prev) != 0 && k > sH.loopStart) {
            out[n++] = k;
        }
        prev = b;
    }
    return n;
}

int Bt3Trainer_TryCue(unsigned int *buttons, int *ticksTo) {
    int t = gBt3TrainerState.tick, k;
    unsigned int prev = 0, b = 0;
    if (!Bt3Trainer_TryPause() || t < 0 || (sH.tech < 0 && sOn != 1)) { /* (part entren15: or the menu's validator) */
        return 0;
    }
    if (sCueMask != 0) { /* (part entren15) each new press of the cue buttons in its turn: the one pressed in the last
                            CUE_LIT ticks (the latest), else the next one */
        int c[CUE_MAX], n = cue_ticks(c, CUE_MAX), i, pick = -1;
        for (i = 0; i < n; i++) {
            if (t - c[i] >= 0 && t - c[i] < CUE_LIT) {
                pick = i;
            }
        }
        for (i = 0; pick < 0 && i < n; i++) {
            if (c[i] > t) {
                pick = i;
            }
        }
        if (pick < 0 || !Bt3Trainer_ClipInputAt(trainee(), c[pick], &b)) {
            return 0;
        }
        *buttons = b & sCueMask;
        *ticksTo = c[pick] - t;
        return 1;
    }
    for (k = sH.loopStart; k < sH.ticks; k++) {
        if (!Bt3Trainer_ClipInputAt(0, k, &b)) {
            return 0;
        }
        if ((b & ~prev) != 0 && k > sH.loopStart) {
            *buttons = b;
            *ticksTo = k - t;
            return 1;
        }
        prev = b;
    }
    return 0;
}

/* (part entren15) The step ("step", Basic 14 / 15 of the owner's mechanics): the game opens no window for it (X near
   the rival is a step, actions 0x1B..0x1F, and a blow that reaches a stepping fighter misses), so the practice judges
   it by its outcome around the clip's own press of X (the cue, cue_ticks): from STEP_BEFORE ticks before that tick to
   STEP_AFTER after it the student must not lose health (a blow that lands) and must have pressed X: OK at the end of
   that stretch; a blow that lands after a press made before the clip's tick = EARLY, after one made at or after it
   (or within LATE_TICKS after the blow) = LATE; no press and no blow = no attempt. A chasing super's blow lands after
   its cinematic (STEP_HIT_MAX): OK waits until the student is not frozen (a late press against one gives no verdict: measured). Read only, as the other validators:
   the student's health (BtlMember_PortTotalHealth) and its new presses; nothing written; skipped while frames are run
   again. The tick numbers in the verdict line are the fight's frames, as the others'. */
#define STEP_BEFORE 20
#define STEP_AFTER 30
#define STEP_PRESS_FROM 40 /* (a press this long before the clip's tick is still this attempt's) */
#define STEP_HIT_MAX 150   /* (a blow landing this long after the clip's tick still counts: a chasing super's cinematic) */
extern int BtlMember_PortTotalHealth(void *chr);
static void step_judge(void *chr) {
    static int cycle = -1, lastTick = -1, prevHp, pressT, pressF, hitT, hitF, done;
    int c[CUE_MAX], t = gBt3TrainerState.tick, hp, cue;
    if (sMode != SC_TRY || !sSnapTaken || gPortResim || fid(chr) != trainee() || sCueMask == 0 || t < sH.loopStart) {
        return;
    }
    if (cycle != sCycle) {
        cycle = sCycle;
        lastTick = -1;
        prevHp = -1;
        pressT = hitT = -1;
        done = 0;
    }
    if (t == lastTick || done || cue_ticks(c, 1) < 1) {
        return;
    }
    lastTick = t;
    cue = c[0];
    hp = BtlMember_PortTotalHealth(chr);
    if (BtlInput_IsPressed(chr, sCueMask) && t >= cue - STEP_PRESS_FROM) {
        pressT = t;
        pressF = BtlChar_GetFrame();
        if (hitT >= 0 && pressT - hitT <= LATE_TICKS) { /* (pressed only after the blow landed) */
            verdict(TX_LATE, pressT - hitT, pressF, hitF, 0);
            done = 1;
            return;
        }
    }
    if (prevHp >= 0 && hp < prevHp && t >= cue - STEP_BEFORE && t <= cue + STEP_HIT_MAX && hitT < 0) {
        hitT = t;
        hitF = BtlChar_GetFrame();
        if (pressT >= 0) {
            verdict(pressT < cue ? TX_EARLY : TX_LATE, pressT < cue ? cue - pressT : pressT - cue + 1, pressF, hitF, 0);
            done = 1;
            return;
        }
    }
    prevHp = hp;
    if (t >= cue + STEP_AFTER && hitT < 0 && pressT >= 0 && !BtlChar_IsFrozen(chr)) { /* (a chasing super that caught the student freezes it: its blow lands later) */
        verdict(TX_OK, 0, pressF, BtlChar_GetFrame(), 0);
        done = 1;
    }
}

/* (gs/ui.cpp, any thread) 1 when a trainer line may be up: a scenario / recording runs, or the validator gave a line */
int PortTrainer_Shown(void) {
    return lines_on() && (sMode != SC_OFF || (sOn == 1 && sGen != 0)); /* (part 226: only with BT3_TRAINER_LINES=1) */
}

/* (part 241) the recording mode's keys in the program's log (bt3_log.txt), one line a press, so a user's report ("F6 does
   not change the fighter") shows whether the window got the key and what the recording did with it. Never in a fight that
   records nothing: only while a recording runs (BT3_TRAINER_MODE=rec with BT3_TRAINER_DEV=1). */
static void rec_key_log(const char *key, int taken) {
    if (!sScInit || !sDev || sMode != SC_REC) {
        return;
    }
    fprintf(stderr, "recording: %s %s (clip tick %d, pass %d, loop start %s, the pad drives fighter %d)\n", key,
            taken ? "taken" : "not used now", gBt3TrainerState.tick, sRecPass, sRecStart >= 0 ? "marked" : "not marked",
            sRecPass == 2 ? 1 - sRecFirst : sRecStart < 0 ? sPosCtl : sRecFirst);
}

int PortTrainer_DevKey(void) {
    rec_key_log("F8", sScInit && sDev && sMode == SC_REC);
    if (!sScInit || !sDev || sMode != SC_REC) {
        return 0;
    }
    sDevMarks++;
    return 1;
}

/* (part 234) the window's F7 while recording (gs_gl.c / gs_gpu.c): 1 = taken (after the loop's start mark: the start
   again at the next tick's top, Bt3Trainer_LoopTop); 0 = not ours (the TAS tools' F7 is left alone otherwise). */
int PortTrainer_RetryKey(void) {
    /* (part trainer15: after a save too, pass 1 again from the same start: the clip recorded again) */
    rec_key_log("F7", !(!sScInit || !sDev || sMode != SC_REC || sRecStart < 0 || (sRecDone && !sSnapTaken)));
    if (!sScInit || !sDev || sMode != SC_REC || sRecStart < 0 || (sRecDone && !sSnapTaken)) {
        return 0;
    }
    sRecRetryKey++;
    return 1;
}

/* (part 236) the window's F6 while recording: 1 = taken (before the loop's start mark, pass 1: the pad drives the
   other fighter from the next tick's top, Bt3Trainer_LoopTop); 0 = not ours. */
int PortTrainer_SwitchKey(void) {
    rec_key_log("F6", !(!sScInit || !sDev || sMode != SC_REC || sRecPass != 1 || sRecStart >= 0 || sRecDone));
    if (!sScInit || !sDev || sMode != SC_REC || sRecPass != 1 || sRecStart >= 0 || sRecDone) {
        return 0;
    }
    sPosSwitchKey++;
    return 1;
}

/* (part trainer15) the window's F5 while recording: 1 = taken (controller 2 drives fighter 1 in pass 1, on / off, while no
   take runs: before the loop's start mark or after a save; Bt3Trainer_LoopTop); 0 = not ours (the TAS tools' F5). */
int PortTrainer_Pad2Key(void) {
    int ok = sScInit && sDev && sMode == SC_REC && sRecPass == 1 && (sRecStart < 0 || sRecDone);
    rec_key_log("F5", ok);
    if (!ok) {
        return 0;
    }
    sPad2Key++;
    return 1;
}

/* (part trainer15) the window's F10 while recording: 1 = taken (the whole recording again from the fight's first tick,
   Bt3Trainer_LoopTop); 0 = not ours. */
int PortTrainer_RestartKey(void) {
    int ok = sScInit && sDev && sMode == SC_REC && sSnap0Taken;
    rec_key_log("F10", ok);
    if (!ok) {
        return 0;
    }
    sRestartKey++;
    return 1;
}

int PortTrainer_Status(char *out, int size) {
    static const struct { unsigned mask; const char *name; } kBtn[] = {
        {0x10, "Up"}, {0x20, "Down"}, {0x40, "Left"}, {0x80, "Right"}, {0x08, "Square"}, {0x02, "Cross"}, {0x04, "Triangle"},
        {0x01, "Circle"}, {0x4000, "L1"}, {0x200, "L2"}, {0x800, "R1"}, {0x1000, "R2"}};
    unsigned int b = 0;
    unsigned char st[2] = {0x7F, 0x7F};
    int n, k;
    if (!lines_on() || size <= 0 || (sMode != SC_WATCH && sMode != SC_TRY && sMode != SC_REC)) {
        return 0;
    }
    if (sMode == SC_REC) {
        snprintf(out, (size_t)size, "TRAINER REC   tick %d   %s", sShowTick,
                 sRecDone ? "clip written" : sRecStart >= 0 ? "loop start marked" : "waiting for the loop start mark");
        return 1;
    }
    n = snprintf(out, (size_t)size, "TRAINER %s   cycle %d   tick %d / %d%s   clip f0:", sMode == SC_WATCH ? "WATCH" : "TRY", sShowCycle,
                 sShowTick, sH.ticks, sMode == SC_WATCH && sSlow < 100 ? "   slow" : "");
    if (n > 0 && n < size && Bt3Trainer_ClipInput(0, &b, st)) {
        for (k = 0; k < (int)(sizeof(kBtn) / sizeof(kBtn[0])) && n < size - 12; k++) {
            if (b & kBtn[k].mask) {
                n += snprintf(out + n, (size_t)(size - n), " %s", kBtn[k].name);
            }
        }
    }
    return 1;
}

/* (part texto16, for the game's files: their pointers are 32-bit, and on Linux the environment lies above 4 GB) a copy of
   environment variable name in out (at most size - 1 characters); 1 when it is set. */
int Port_EnvCopy(const char *name, char *out, int size) {
    const char *v = getenv(name);
    if (size <= 0) {
        return 0;
    }
    out[0] = 0;
    if (v == NULL) {
        return 0;
    }
    snprintf(out, (size_t)size, "%s", v);
    return 1;
}
