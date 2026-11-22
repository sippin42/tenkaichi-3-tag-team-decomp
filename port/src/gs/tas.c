/*
 * TAS savestates, step S1 (part 174; tagteam_pc_port/TAS_SAVESTATES_RECON.md, the user's decisions of 2026-11-19):
 * ten slots in memory, saved and loaded with keys during a Tag Team fight, only with the option "TAS tools" on and never
 * online. Files (S3), the TAS movie (S2: the recorder truncated and re-recording at each load) and the F1 tab with the
 * keys (S4) come later.
 *
 *   setting tas_tools=1 / BT3_TAS=1   the option (off by default; always off online: PortTas_On)
 *   F5          save the current slot (overwritten without asking)
 *   F7          load the current slot
 *   F6 / Shift+F6   next / previous slot (1..10)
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
 * Bt3TtRec_LoopTop): a slot always holds whole ticks. Never while frames are re-run (gPortResim) or a replay plays
 * (Bt3TtRec_TasReplay: refused with a message). A load ends the battle's Tag Team recording (bt3_ttrec.c
 * Bt3TtRec_TasLoaded; S2 makes it a re-record), and drops the sync test's stretch in progress (BT3_SYNCTEST runs).
 *
 * Testing (headless, off unless set):
 *   BT3_TAS_TEST=<a><slot>@<n>,...   a = s (save) or l (load), slot 1..10, n = the TAS iteration (battle iterations of
 *                    Tag Team fights run for real, counted from the start of the program, never brought back by a load):
 *                    e.g. s1@600,l1@900,s2@1400,l2@1700,l1@2100
 *   BT3_TAS_VERBOSE=1   a line at every change of the fight's sequence state (iteration, blank, state, clock)
 *   BT3_TAS_MEASURE=1   after each save: the slot's state compressed with deflate level 1 (miniz), size and time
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
extern int BtlSeq_GetState(void), BtlSeq_PortClockSeconds(void);

typedef struct TasSlot {
    int used;
    void *snap, *gs, *se, *adx;
    unsigned key;            /* the battle's set-up (Bt3TtRec_ConfigKey) */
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
    fprintf(stderr, "bt3: tas: %s\n", text);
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
static void init(void) {
    const char *e = getenv("BT3_TAS"), *t = getenv("BT3_TAS_TEST");
    sOn = e != NULL && e[0] != '\0' ? atoi(e) != 0 : Port_Setting("tas_tools", 0) != 0;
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
            fprintf(stderr, "bt3: tas: BT3_TAS_TEST: cannot read \"%s\"\n", t);
            break;
        }
        t += n;
        while (*t == ',' || *t == ' ') {
            t++;
        }
    }
    if (sOn) {
        fprintf(stderr, "bt3: tas: TAS tools on (F5 save, F7 load, F6 / Shift+F6 slot; never online)%s\n", sTests ? ", test schedule set" : "");
    }
}

/* 1 when the TAS tools are on: the option, and no online session or match now. */
int PortTas_On(void) {
    if (sOn < 0) {
        init();
    }
    if (!sOn) {
        return 0;
    }
    if (Port_NetActive() || Port_NetSession()) {
        sNetSeen = 1;
        return 0;
    }
    return 1;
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
        if (sLiveAt == 0 || SDL_GetTicks() - sLiveAt > 500) {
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
        fprintf(stderr, "bt3: tas: measure: slot %d deflate level 1: state %.2f MB -> %.2f MB, picture %.2f MB -> %.2f MB, %.0f ms\n",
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
    fprintf(stderr, "bt3: tas: slot %d saved at iteration %u (blank %u, fight clock %d:%02d, sequence state %d): state %.2f MB "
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
    Bt3TtRec_TasLoaded();
    sLastSeq = -1;
    fprintf(stderr, "bt3: tas: slot %d loaded at iteration %u: back to iteration %u (blank %u, fight clock %d:%02d); %.2f ms (state %.2f, "
                    "picture and sound %.2f)\n",
            k + 1, sLoadIter, s->iter, s->blank, s->clock / 60, s->clock % 60, ms_since(sLoadT0), (double)(t1 - sLoadT0) / 1e6,
            ms_since(t1));
    snprintf(text, sizeof(text), "State loaded from slot %d   (this battle's replay recording is off: TAS movies come later)", k + 1);
    say(text);
}

static void act(int what, int k) {
    char text[128];
    if (Bt3TtRec_TasReplay()) {
        say("No TAS saving or loading while a replay plays");
        return;
    }
    if (what == 1) {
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
        sBlankLoading = -1;
        if (Port_TasSnapSave(s->snap) == 0) {
            Port_TasSnapSizes(s->snap, sz);
            fprintf(stderr, "bt3: tas: blank test: slot %d saved at live blank %u (game blank %u): state %.2f MB (variables %.2f, heap %.2f, "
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
            fprintf(stderr, "bt3: tas: blank test: slot %d loaded at live blank %u: back to game blank %u; %.2f ms\n", k + 1, sLiveBlanks,
                    s->blank, ms_since(sBlankT0));
        }
        return;
    }
    if (what == 2) {
        if (!sSlots[k].used) {
            fprintf(stderr, "bt3: tas: blank test: slot %d is empty\n", k + 1);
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
            fprintf(stderr, "bt3: tas: battle %d set-up %08X\n", sKeyBattle, sKey);
        }
    }
    seq = BtlSeq_GetState();
    if (sVerbose && seq != sLastSeq) {
        fprintf(stderr, "bt3: tas: iteration %u blank %u sequence state %d clock %d\n", sIter, gPortVBlanks, seq, BtlSeq_PortClockSeconds());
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
