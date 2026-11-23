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
    {TX_UNKNOWN, "unknown", "trainer: unknown technique '%s' (counter_z, vanish_melee, dodge_super, throw_break, rush_dodge, deflect)"},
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
    if (sOn == 0 || !on() || fid(chr) != 0) {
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
    if (sOn == 0 || tech != sTech || !on() || fid(def) != 0 || (atk != NULL && fid(atk) != 1)) {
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

void Bt3Trainer_Tick(void *chr) {
    if (sOn == 0 || !on()) {
        return;
    }
    if (BtlChar_IsFrozen(BtlChar_Get(0))) {
        sFrozenAt = BtlChar_GetFrame();
    }
    if (fid(chr) == 0 && sPendC >= 0 && BtlChar_GetFrame() - sPendC > LATE_TICKS) {
        pending_drop();
    }
}

int PortTrainer_Text(char *out, int size) {
    static int seen, frames;
    int g;
    if (sOn != 1 || sGen == 0 || size <= 0) {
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
