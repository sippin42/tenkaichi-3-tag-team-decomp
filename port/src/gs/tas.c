/*
 * TAS savestates, step S1 (part 174; tagteam_pc_port/TAS_SAVESTATES_RECON.md, the user's decisions of 2026-11-19):
 * ten slots in memory, saved and loaded with keys during a Tag Team fight, only with the option "TAS tools" on and never
 * online. Files (S3) and configurable keys (S4) come later. Part 180 (S2, the TAS movie): each slot also keeps a copy of
 * the Tag Team recorder (bt3_ttrec.c Bt3TtRec_TasSave); a load while a fight is recorded is a re-record (the recording is
 * cut at the slot's tick and goes on, lab_rerecords=N), a load while a Tag Team replay plays is allowed only for a slot
 * whose recorded ticks begin that replay (read only: the replay goes on from the slot's tick); saving during a replay is
 * still refused. With the tools on a recording has no 480 s cap and is written to saves/lab_movies.
 *
 *   setting lab_tools=1 (part 174: tas_tools) / BT3_TAS=1 (or BT3_LAB=1)   the option (off by default; always off online: PortTas_On)
 *   F5          save the current slot (overwritten without asking)
 *   F7          load the current slot
 *   F6 / Shift+F6   next / previous slot (1..10)
 *   Ctrl+Shift+F1  (part 175; Alt+F1 until part 178) the TAS panel (gs/ui.cpp): the option, the keys, the slots, the TAS speed; offline only
 *   setting lab_speed=10..100 / BT3_TAS_SPEED   (part 175) the TAS speed, percent of the player's own game speed, in
 *               force only while the option is on and never online (PortTas_SpeedPercent; default 100)
 *
 * A slot holds what the recon's 2.1 lists for the in-memory case:
 *   - the game's whole state (gs/state.c Port_TasSnap*: variables with PORT_STATE, heap, scratchpad, the port's block
 *     region and allocator, the used stack and the registers);
 *   - the picture: GS memory, registers and the vertex unit (gs_core.c Gs_SlotKeep), so a slot loaded from another scene
 *     shows its own textures;
 *   - the sound: where each stream was in its file (snd_adx.c Port_AdxPosKeep: music and voices resume at that place),
 *     and the effects' bank table and sound memory (snd_se.c PortSe_SlotKeep, shared between slots with the same banks);
 *     with the option on, streams are counted in blanks (snd_adx.c by_ticks), as the recon asks;
 *   - what the fight is set up with outside the state (bt3_ttrec.c Bt3TtRec_ConfigKey: the port's match setup, the
 *     settings and environment lines a recording keeps, the battle setup): S1 applies no overrides, so a slot of a
 *     battle set up otherwise is refused with a message. A slot of the same battle (a "Fight Again" included) loads.
 * Saving and loading happen at one point, the top of a battle iteration (battle.c Battle_Loop, before the recorder's
 * Bt3TtRec_LoopTop): a slot always holds whole ticks. Never while frames are re-run (gPortResim); no saving while a replay
 * plays (Bt3TtRec_TasReplay), loading then only through Bt3TtRec_TasCheck. A load puts the slot's recorder back
 * (Bt3TtRec_TasLoad; part 174's Bt3TtRec_TasLoaded, which ends the battle's recording, only for a slot without that copy),
 * and drops the sync test's stretch in progress (BT3_SYNCTEST runs).
 *
 * Testing (headless, off unless set):
 *   BT3_TAS_TEST=<a><slot>@<n>,...   a = s (save) or l (load), slot 1..10, n = the TAS iteration (battle iterations of
 *                    Tag Team fights run for real, counted from the start of the program, never brought back by a load):
 *                    e.g. s1@600,l1@900,s2@1400,l2@1700,l1@2100
 *   BT3_TAS_VERBOSE=1   a line at every change of the fight's sequence state (iteration, blank, state, clock)
 *   BT3_TAS_MEASURE=1   after each save: the slot's state compressed with deflate level 1 (miniz), size and time
 *   BT3_TAS_TEST_NET=1  (part 175) as if an online session had run in this program: no slots, no panel, speed 100%
 *
 * Nothing here is the game's state (a gs_ file): these variables are not saved, rolled back or brought back by a load.
 */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gs_internal.h"
#include "../../third_party/miniz/miniz.h"

#define TAS_SLOTS 10
#define TAS_TEST_MAX 64

extern int Port_Setting(const char *name, int def); /* plat_settings.c */
extern int Port_NetActive(void), Port_NetSession(void); /* net.c */
extern unsigned gPortVBlanks;                         /* plat_stub.c */
/* gs/state.c */
extern void *Port_TasSnapNew(void);
extern int Port_TasSnapSave(void *snap);
extern void Port_TasSnapLoad(void *snap);
extern void Port_TasSnapSizes(void *snap, size_t out[5]);
extern int Port_TasSnapPart(void *snap, int k, const void **p, size_t *n);
extern void Port_SyncTestForget(void);
/* gs_core.c, snd_adx.c, snd_se.c */
extern size_t Gs_SlotKeep(void **kept);
extern void Gs_SlotBack(void *kept);
extern int Port_AdxPosSize(void);
extern void Port_AdxPosKeep(void *buf);
extern void Port_AdxResyncAt(const void *buf);
extern size_t PortSe_SlotKeep(void **kept);
extern void PortSe_SlotBack(void *kept);
/* the game / the port's game-side files (read only, but Bt3TtRec_TasLoaded) */
extern int Bt3TagTeam_Enabled(void);
extern int Bt3TtRec_TasReplay(void), Bt3TtRec_BattleNo(void);
extern unsigned Bt3TtRec_ConfigKey(void);
extern void Bt3TtRec_TasLoaded(void);
/* (part 180, S2: the movie) the recorder's copy in each slot */
extern size_t Bt3TtRec_TasSize(void);
extern void Bt3TtRec_TasSave(void *buf);
extern int Bt3TtRec_TasCheck(const void *buf, int slotNo, char *text, int size);
extern int Bt3TtRec_TasLoad(const void *buf);
extern int BtlSeq_GetState(void), BtlSeq_PortClockSeconds(void);

typedef struct TasSlot {
    int used;
    void *snap, *gs, *se, *adx;
    void *rec;               /* (part 180) the recorder's copy (bt3_ttrec.c Bt3TtRec_TasSave) */
    size_t recCap;
    int recOk;               /* (part 180) rec holds this state's copy (0: none, the blank test's slots) */
    unsigned key;           /* the battle's set-up (Bt3TtRec_ConfigKey) */
    int battle, clock;       /* the battle it was taken in; the fight's clock then (seconds) */
    unsigned iter, blank;    /* the TAS iteration and the game's blank it was taken at */
} TasSlot;

static TasSlot sSlots[TAS_SLOTS];
static int sOn = -1, sVerbose, sMeasure;
static int sNetSeen;                 /* an online session ran in this program: the slots are dropped */
static volatile int sSlot;           /* the current slot, 0..9 (the window's thread changes it) */
static volatile int sReq, sReqSlot;  /* a key's request for the game's thread: 1 save, 2 load */
static volatile Uint64 sLiveAt;      /* SDL_GetTicks of the last battle iteration where saving was possible */
static unsigned sIter;               /* TAS iterations so far */
static int sKeyBattle = -1;
static unsigned sKey;
static int sLoading = -1;            /* the slot being loaded (read back after the load, where the save returns again) */
static Uint64 sLoadT0;
static unsigned sLoadIter;
static int sLastSeq = -1;
static struct { char act; int slot; unsigned at; int done; } sTest[TAS_TEST_MAX];
static int sTests;

/* ---- the line on the screen (gs/ui.cpp draws it) ---- */
static SDL_Mutex *sTextLock;
static char sText[192];
static Uint64 sTextUntil;

static void say(const char *text) {
    if (sTextLock == NULL) {
        sTextLock = SDL_CreateMutex();
    }
    SDL_LockMutex(sTextLock);
    SDL_strlcpy(sText, text, sizeof(sText));
    sTextUntil = SDL_GetTicks() + 2500;
    SDL_UnlockMutex(sTextLock);
    fprintf(stderr, "bt3: lab: %s\n", text);
}

/* The line to show now (gs/ui.cpp, the window's thread); 0 when there is none. */
int PortTas_Text(char *out, int size) {
    int on = 0;
    if (sTextLock == NULL || sTextUntil == 0) {
        return 0;
    }
    SDL_LockMutex(sTextLock);
    if (SDL_GetTicks() < sTextUntil) {
        SDL_strlcpy(out, sText, (size_t)size);
        on = 1;
    }
    SDL_UnlockMutex(sTextLock);
    return on;
}

/* ---- the option ---- */
static SDL_SpinLock sInitLock; /* (part 175: the game's, the window's and the sound's threads all ask PortTas_On) */
static volatile int sSpeed = 100; /* (part 175) the TAS speed, percent 10..100 (setting lab_speed; BT3_TAS_SPEED wins) */

/* (part 175, the user: no "TAS" where a player can look) The settings file's names are lab_tools / lab_speed; part
   174's tas_tools is renamed to lab_tools in place the first time (plat_settings.c Port_SettingMove). */
static void init_once(void) {
    extern int Port_SettingMove(const char *from, const char *to);
    extern void Port_SettingsWrite(void);
    const char *e = getenv("BT3_TAS"), *t = getenv("BT3_TAS_TEST"), *sp = getenv("BT3_TAS_SPEED");
    int v = sp != NULL && sp[0] != '\0' ? atoi(sp) : Port_Setting("lab_speed", 100);
    if (e == NULL) { e = getenv("BT3_LAB"); } /* (the same switch under a neutral name) */
    if (Port_SettingMove("tas_tools", "lab_tools")) {
        Port_SettingsWrite();
    }
    sSpeed = v < 10 ? 10 : v > 100 ? 100 : v;
    sOn = e != NULL && e[0] != '\0' ? atoi(e) != 0 : Port_Setting("lab_tools", 0) != 0;
    sVerbose = getenv("BT3_TAS_VERBOSE") != NULL;
    sMeasure = getenv("BT3_TAS_MEASURE") != NULL;
    while (sOn && t != NULL && *t != '\0' && sTests < TAS_TEST_MAX) {
        char act;
        int slot, n = 0;
        unsigned at;
        if (sscanf(t, " %c%d@%u%n", &act, &slot, &at, &n) == 3 && (act == 's' || act == 'l') && slot >= 1 && slot <= TAS_SLOTS) {
            sTest[sTests].act = act;
            sTest[sTests].slot = slot - 1;
            sTest[sTests].at = at;
            sTests++;
        } else {
            fprintf(stderr, "bt3: lab: BT3_TAS_TEST: cannot read \"%s\"\n", t);
            break;
        }
        t += n;
        while (*t == ',' || *t == ' ') {
            t++;
        }
    }
    if (sOn) {
        fprintf(stderr, "bt3: lab: Lab tools on (F5 save, F7 load, F6 / Shift+F6 slot; never online)%s; speed %d%%\n",
                sTests ? ", test schedule set" : "", sSpeed);
    }
}

static void init(void) {
    SDL_LockSpinlock(&sInitLock);
    if (sOn < 0) {
        init_once();
    }
    SDL_UnlockSpinlock(&sInitLock);
}

/* (part 175) 1 once an online session or match has been on in this program (it stays 1): the slots are then
   dropped, and the TAS panel (gs/ui.cpp) and the TAS speed do nothing. Any thread. */
int PortTas_NetEver(void) {
    static int test = -1; /* (testing: BT3_TAS_TEST_NET=1 = as if an online session had run before) */
    if (test < 0) {
        test = getenv("BT3_TAS_TEST_NET") != NULL;
    }
    if (!sNetSeen && (test || Port_NetActive() || Port_NetSession())) {
        sNetSeen = 1;
    }
    return sNetSeen;
}

/* 1 when the TAS tools are on: the option, and no online session or match now. */
int PortTas_On(void) {
    if (sOn < 0) {
        init();
    }
    if (sOn <= 0) {
        return 0;
    }
    if (Port_NetActive() || Port_NetSession()) {
        sNetSeen = 1;
        return 0;
    }
    return 1;
}

/* ---- (part 175) the TAS panel's side (gs/ui.cpp, the window's thread) ---- */
int PortTas_Option(void) { /* the option as set (online it is still forced off: PortTas_On) */
    if (sOn < 0) {
        init();
    }
    return sOn > 0;
}

void PortTas_OptionSet(int on) {
    extern void Port_SettingSave(const char *name, int value);
    extern void Port_SettingsWrite(void);
    if (sOn < 0) {
        init();
    }
    on = on != 0;
    if (on == sOn) {
        return;
    }
    sReq = 0; /* (a key pressed before it was turned off is not carried out when it is turned on again) */
    sOn = on;
    Port_SettingSave("lab_tools", on);
    Port_SettingsWrite();
    fprintf(stderr, "bt3: lab: Lab tools %s\n", on ? "on" : "off");
}

int PortTas_Speed(void) { /* the TAS speed as set, 10..100 */
    if (sOn < 0) {
        init();
    }
    return sSpeed;
}

void PortTas_SpeedSet(int percent, int write) {
    extern void Port_SettingSave(const char *name, int value);
    extern void Port_SettingsWrite(void);
    if (sOn < 0) {
        init();
    }
    percent = percent < 10 ? 10 : percent > 100 ? 100 : percent;
    if (percent != sSpeed) {
        sSpeed = percent;
        Port_SettingSave("lab_speed", percent);
    }
    if (write) {
        Port_SettingsWrite();
    }
}

/* The TAS speed in force, percent (plat_stub.c Port_SpeedMilli: a multiplier on the player's own game speed): the
   setting while the TAS tools are on, 100 otherwise; always 100 online or once an online session ran in this program
   (online the pace is the match's alone). Like the game speed it is only the vertical blanks' pace and the pitch of
   what is heard: every tick is computed as at any speed (with the tools on, the streams are counted in blanks). */
int PortTas_SpeedPercent(void) {
    if (!PortTas_On() || PortTas_NetEver()) {
        return 100;
    }
    return sSpeed;
}

/* A slot as the panel shows it: 1 = it holds a state (its fight clock in *clock, seconds), 0 = empty. */
int PortTas_SlotInfo(int k, int *clock) {
    if (k < 0 || k >= TAS_SLOTS || !sSlots[k].used || sNetSeen) {
        return 0;
    }
    *clock = sSlots[k].clock;
    return 1;
}

int PortTas_CurrentSlot(void) {
    return sSlot;
}

/* ---- keys (the window's thread: gs_gpu.c / gs_gl.c, after the settings window had its turn) ---- */
int PortTas_Event(const SDL_Event *ev) {
    char text[96];
    SDL_Keycode key;
    if (ev->type != SDL_EVENT_KEY_DOWN || ev->key.repeat || !PortTas_On()) {
        return 0;
    }
    key = ev->key.key;
    if (key == SDLK_F6) {
        int s = (sSlot + ((ev->key.mod & SDL_KMOD_SHIFT) ? TAS_SLOTS - 1 : 1)) % TAS_SLOTS;
        sSlot = s;
        if (sSlots[s].used && !sNetSeen) {
            snprintf(text, sizeof(text), "Slot %d: state at %d:%02d", s + 1, sSlots[s].clock / 60, sSlots[s].clock % 60);
        } else {
            snprintf(text, sizeof(text), "Slot %d: empty", s + 1);
        }
        say(text);
        return 1;
    }
    if (key == SDLK_F5 || key == SDLK_F7) {
        /* (part 175: "during a fight" = a battle iteration in the last half second, or in the last 4 blanks when the
           TAS speed makes them longer: at 10% of the game's pace an iteration takes 334 ms, at 5% 667 ms) */
        extern unsigned long long Port_BlankNs(void); /* plat_stub.c */
        Uint64 live = 4ull * Port_BlankNs() / 1000000ull;
        if (sLiveAt == 0 || SDL_GetTicks() - sLiveAt > (live > 500 ? live : 500)) {
            say("States are saved and loaded only during a Tag Team fight");
            return 1;
        }
        sReqSlot = sSlot;
        sReq = key == SDLK_F5 ? 1 : 2;
        return 1;
    }
    return 0;
}

/* ---- saving, loading ---- */
static double ms_since(Uint64 t) {
    return (double)(SDL_GetTicksNS() - t) / 1e6;
}

static mz_bool count_out(const void *buf, int len, void *user) {
    (void)buf;
    *(size_t *)user += (size_t)len;
    return MZ_TRUE;
}

static void measure(TasSlot *s, size_t gsBytes) {
    Uint64 t = SDL_GetTicksNS();
    const void *p;
    size_t n, raw = 0, packed = 0;
    int k;
    for (k = 0; Port_TasSnapPart(s->snap, k, &p, &n); k++) {
        raw += n;
        tdefl_compress_mem_to_output(p, n, count_out, &packed, 1 | TDEFL_GREEDY_PARSING_FLAG);
    }
    {
        size_t img = 0;
        tdefl_compress_mem_to_output(s->gs, gsBytes, count_out, &img, 1 | TDEFL_GREEDY_PARSING_FLAG);
        fprintf(stderr, "bt3: lab: measure: slot %d deflate level 1: state %.2f MB -> %.2f MB, picture %.2f MB -> %.2f MB, %.0f ms\n",
                (int)(s - sSlots) + 1, (double)raw / 1048576.0, (double)packed / 1048576.0, (double)gsBytes / 1048576.0,
                (double)img / 1048576.0, ms_since(t));
    }
}

static void after_load(void);

static void do_save(int k) {
    TasSlot *s = &sSlots[k];
    Uint64 t0 = SDL_GetTicksNS(), t1, t2;
    size_t gsBytes, seAdded, sz[5];
    char text[96];

    if (s->snap == NULL) {
        s->snap = Port_TasSnapNew();
        s->adx = malloc((size_t)Port_AdxPosSize());
    }
    gsBytes = Gs_SlotKeep(&s->gs);
    Port_AdxPosKeep(s->adx);
    seAdded = PortSe_SlotKeep(&s->se);
    {   /* (part 180) the recorder (the movie up to this tick), kept apart from the game's state */
        size_t need = Bt3TtRec_TasSize();
        if (need > s->recCap) {
            void *p = realloc(s->rec, need);
            if (p != NULL) {
                s->rec = p;
                s->recCap = need;
            }
        }
        s->recOk = s->rec != NULL && need <= s->recCap;
        if (s->recOk) {
            Bt3TtRec_TasSave(s->rec);
        }
    }
    s->key = sKey;
    s->battle = Bt3TtRec_BattleNo();
    s->clock = BtlSeq_PortClockSeconds();
    s->iter = sIter;
    s->blank = gPortVBlanks;
    s->used = s->snap != NULL && s->adx != NULL && s->gs != NULL;
    t1 = SDL_GetTicksNS();
    sLoading = -1;
    if (Port_TasSnapSave(s->snap) != 0) {
        after_load(); /* (here again: this slot was loaded) */
        return;
    }
    t2 = SDL_GetTicksNS();
    Port_TasSnapSizes(s->snap, sz);
    fprintf(stderr, "bt3: lab: slot %d saved at iteration %u (blank %u, fight clock %d:%02d, sequence state %d): state %.2f MB "
                    "(variables %.2f, heap %.2f, scratchpad %.3f, port memory %.2f, stack %.3f) + picture %.2f MB + effects memory "
                    "%.2f MB new; %.2f ms (picture and sound %.2f, state %.2f)\n",
            k + 1, sIter, gPortVBlanks, s->clock / 60, s->clock % 60, BtlSeq_GetState(),
            (double)(sz[0] + sz[1] + sz[2] + sz[3] + sz[4]) / 1048576.0, (double)sz[0] / 1048576.0, (double)sz[1] / 1048576.0,
            (double)sz[2] / 1048576.0, (double)sz[3] / 1048576.0, (double)sz[4] / 1048576.0, (double)gsBytes / 1048576.0,
            (double)seAdded / 1048576.0, (double)(t2 - t0) / 1e6, (double)(t1 - t0) / 1e6, (double)(t2 - t1) / 1e6);
    if (sMeasure) {
        measure(s, gsBytes);
    }
    snprintf(text, sizeof(text), "State saved to slot %d", k + 1);
    say(text);
}

static void do_load(int k) {
    sLoading = k;
    sLoadT0 = SDL_GetTicksNS();
    sLoadIter = sIter;
    Port_TasSnapLoad(sSlots[k].snap); /* (does not return: the slot's save returns a second time, after_load) */
}

static void after_load(void) {
    int k = sLoading;
    TasSlot *s;
    Uint64 t1 = SDL_GetTicksNS();
    char text[160];
    sLoading = -1;
    if (k < 0 || k >= TAS_SLOTS) {
        return;
    }
    s = &sSlots[k];
    gPortResim = 0;
    Port_SyncTestForget();
    Gs_SlotBack(s->gs);
    Port_AdxResyncAt(s->adx);
    PortSe_SlotBack(s->se);
    {   /* (part 180, S2) the recorder from the slot: a re-record, or a replay going on from the slot's tick */
        Uint64 t2 = SDL_GetTicksNS();
        int how = s->recOk ? Bt3TtRec_TasLoad(s->rec) : 0;
        if (!s->recOk) {
            Bt3TtRec_TasLoaded();
        }
        sLastSeq = -1;
        fprintf(stderr, "bt3: lab: slot %d loaded at iteration %u: back to iteration %u (blank %u, fight clock %d:%02d); %.2f ms (state %.2f, "
                        "picture and sound %.2f, movie %.2f)\n",
                k + 1, sLoadIter, s->iter, s->blank, s->clock / 60, s->clock % 60, ms_since(sLoadT0), (double)(t1 - sLoadT0) / 1e6,
                (double)(t2 - t1) / 1e6, ms_since(t2));
        if (how == 2) {
            snprintf(text, sizeof(text), "State loaded from slot %d   (the replay goes on from there)", k + 1);
        } else if (how == 1) {
            snprintf(text, sizeof(text), "State loaded from slot %d", k + 1);
        } else {
            snprintf(text, sizeof(text), "State loaded from slot %d   (this battle's replay recording is off)", k + 1);
        }
    }
    say(text);
}

static void act(int what, int k) {
    char text[128];
    if (what == 1) {
        if (Bt3TtRec_TasReplay()) {
            say("No saving of states while a replay plays");
            return;
        }
        do_save(k);
        return;
    }
    if (!sSlots[k].used || sNetSeen) {
        snprintf(text, sizeof(text), "No state in slot %d", k + 1);
        say(text);
        return;
    }
    if (sSlots[k].key != sKey) {
        snprintf(text, sizeof(text), "Slot %d holds a state of a fight set up otherwise (other fighters, stage or rules): not loaded", k + 1);
        say(text);
        return;
    }
    /* (part 180) while a replay plays: only a state whose movie begins this replay (read only); the game's own replay: none */
    if (!Bt3TtRec_TasCheck(sSlots[k].recOk ? sSlots[k].rec : NULL, k + 1, text, sizeof(text))) {
        say(text);
        return;
    }
    do_load(k);
}

/* (part 174, testing only: the feasibility experiment of savestates in the menus) BT3_TAS_TEST_BLANK=<a><slot>@<blank>,...
   saves / loads a slot at the top of that vertical blank (plat_stub.c Port_VBlank, the point an online session's state
   exchange uses), anywhere: menus, character select, a fight. Each entry once (counted by blanks run for real, never
   brought back by a load). Nothing user-visible; unset: nothing happens. */
static struct { char act; int slot; unsigned at; int done; } sBlankTest[TAS_TEST_MAX];
static int sBlankTests = -1;
static unsigned sLiveBlanks;
static int sBlankLoading = -1;
static Uint64 sBlankT0;

void Port_TasBlankTest(void) {
    int i, what = 0, k = 0;
    if (sBlankTests < 0) {
        const char *t = getenv("BT3_TAS_TEST_BLANK");
        sBlankTests = 0;
        while (t != NULL && *t != '\0' && sBlankTests < TAS_TEST_MAX) {
            char act;
            int slot, n = 0;
            unsigned at;
            if (sscanf(t, " %c%d@%u%n", &act, &slot, &at, &n) != 3 || slot < 1 || slot > TAS_SLOTS) {
                break;
            }
            sBlankTest[sBlankTests].act = act;
            sBlankTest[sBlankTests].slot = slot - 1;
            sBlankTest[sBlankTests].at = at;
            sBlankTests++;
            t += n;
            while (*t == ',' || *t == ' ') {
                t++;
            }
        }
    }
    if (sBlankTests == 0 || gPortResim || Port_NetActive() || Port_NetSession()) {
        return;
    }
    sLiveBlanks++;
    for (i = 0; i < sBlankTests && what == 0; i++) {
        if (!sBlankTest[i].done && sBlankTest[i].at == sLiveBlanks) {
            sBlankTest[i].done = 1;
            what = sBlankTest[i].act == 's' ? 1 : 2;
            k = sBlankTest[i].slot;
        }
    }
    if (what == 1) {
        TasSlot *s = &sSlots[k];
        Uint64 t0 = SDL_GetTicksNS();
        size_t gsBytes, sz[5];
        if (s->snap == NULL) {
            s->snap = Port_TasSnapNew();
            s->adx = malloc((size_t)Port_AdxPosSize());
        }
        gsBytes = Gs_SlotKeep(&s->gs);
        Port_AdxPosKeep(s->adx);
        PortSe_SlotKeep(&s->se);
        s->blank = gPortVBlanks;
        s->iter = sLiveBlanks;
        s->used = 1;
        s->recOk = 0; /* (part 180: no copy of the recorder here) */
        sBlankLoading = -1;
        if (Port_TasSnapSave(s->snap) == 0) {
            Port_TasSnapSizes(s->snap, sz);
            fprintf(stderr, "bt3: lab: blank test: slot %d saved at live blank %u (game blank %u): state %.2f MB (variables %.2f, heap %.2f, "
                            "port memory %.2f, stack %.3f) + picture %.2f MB; %.2f ms\n",
                    k + 1, sLiveBlanks, gPortVBlanks, (double)(sz[0] + sz[1] + sz[2] + sz[3] + sz[4]) / 1048576.0, (double)sz[0] / 1048576.0,
                    (double)sz[1] / 1048576.0, (double)sz[3] / 1048576.0, (double)sz[4] / 1048576.0, (double)gsBytes / 1048576.0, ms_since(t0));
            if (sMeasure) {
                measure(s, gsBytes);
            }
            return;
        }
        /* here again: loaded */
        k = sBlankLoading;
        sBlankLoading = -1;
        if (k >= 0) {
            s = &sSlots[k];
            gPortResim = 0;
            Port_SyncTestForget();
            Gs_SlotBack(s->gs);
            Port_AdxResyncAt(s->adx);
            PortSe_SlotBack(s->se);
            Bt3TtRec_TasLoaded();
            fprintf(stderr, "bt3: lab: blank test: slot %d loaded at live blank %u: back to game blank %u; %.2f ms\n", k + 1, sLiveBlanks,
                    s->blank, ms_since(sBlankT0));
        }
        return;
    }
    if (what == 2) {
        if (!sSlots[k].used) {
            fprintf(stderr, "bt3: lab: blank test: slot %d is empty\n", k + 1);
            return;
        }
        sBlankLoading = k;
        sBlankT0 = SDL_GetTicksNS();
        Port_TasSnapLoad(sSlots[k].snap);
    }
}

/* The top of each battle iteration (battle.c Battle_Loop, before the recorder's Bt3TtRec_LoopTop), on the game's thread.
   With the option off it returns at once: the game runs as without it. */
void Port_TasLoopTop(void) {
    int what = 0, k = 0, i, seq;
    if (!PortTas_On() || gPortResim || !Bt3TagTeam_Enabled()) {
        return;
    }
    sLiveAt = SDL_GetTicks();
    sIter++;
    if (Bt3TtRec_BattleNo() != sKeyBattle) { /* (a new battle: its set-up, once) */
        sKeyBattle = Bt3TtRec_BattleNo();
        sKey = Bt3TtRec_ConfigKey();
        if (sVerbose) {
            fprintf(stderr, "bt3: lab: battle %d set-up %08X\n", sKeyBattle, sKey);
        }
    }
    seq = BtlSeq_GetState();
    if (sVerbose && seq != sLastSeq) {
        fprintf(stderr, "bt3: lab: iteration %u blank %u sequence state %d clock %d\n", sIter, gPortVBlanks, seq, BtlSeq_PortClockSeconds());
    }
    sLastSeq = seq;
    for (i = 0; i < sTests && what == 0; i++) { /* (testing: one action per iteration, in the schedule's order) */
        if (!sTest[i].done && sTest[i].at == sIter) {
            sTest[i].done = 1;
            what = sTest[i].act == 's' ? 1 : 2;
            k = sTest[i].slot;
        }
    }
    if (what == 0 && sReq != 0) {
        what = sReq;
        k = sReqSlot;
        sReq = 0;
    }
    if (what != 0) {
        act(what, k);
    }
}
