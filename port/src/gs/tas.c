/*
 * TAS savestates, step S1 (part 174; tagteam_pc_port/TAS_SAVESTATES_RECON.md, the user's decisions of 2026-11-19):
 * ten slots in memory, saved and loaded with keys during a Tag Team fight, only with the option "TAS tools" on and never
 * online. Files (S3) and configurable keys (S4) come later. Part 180 (S2, the TAS movie): each slot also keeps a copy of
 * the Tag Team recorder (bt3_ttrec.c Bt3TtRec_TasSave); a load while a fight is recorded is a re-record (the recording is
 * cut at the slot's tick and goes on, lab_rerecords=N), a load while a Tag Team replay plays is allowed only for a slot
 * whose recorded ticks begin that replay (read only: the replay goes on from the slot's tick); saving during a replay is
 * still refused. With the tools on a recording has no 480 s cap and is written to saves/lab_movies.
 * Part 183 (S3, files): every save also writes the slot to <BT3_SAVES or saves>/lab_states/slot_NN.bt3s (deflate level
 * 1, on a thread of its own); a slot this program run has not saved is read from its file when it is loaded (another run
 * of the game, the same build, the game's memory at the same addresses, a fight set up the same way: else refused with a
 * message, nothing changed). The Lab panel's "Open movie" lists saves/lab_movies and plays the one chosen from Data
 * Center > Replay in the replay viewer (only a movie of this build). Loading a state into a fight set up otherwise, or
 * from the menus, is not done yet (TAS_SAVESTATES_RECON.md, part 183).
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
 *   BT3_TAS_TEST=f<slot>@<n>   (part 183) load that slot from its FILE (its copy in memory dropped first), as another run
 *                    of the game does; l<slot> of a slot not saved in this run reads its file too
 *   BT3_TAS_TEST_MOVIE=<path>  (part 183) that Lab movie is chosen at the start, as the panel's Play does (it plays when
 *                    the Data Center's replay list is up: BT3_MENU_MODE=56 starts there)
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
    size_t recSize;          /* (part 183) its bytes (Bt3TtRec_TasSize at the save) */
    int fromFile;            /* (part 183) read from the slot's file in this program run */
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

static SDL_SpinLock sTextInit;
static void say(const char *text) {
    SDL_LockSpinlock(&sTextInit); /* (part 183: the window's thread says things too, PortTas_Say) */
    if (sTextLock == NULL) {
        sTextLock = SDL_CreateMutex();
    }
    SDL_UnlockSpinlock(&sTextInit);
    SDL_LockMutex(sTextLock);
    SDL_strlcpy(sText, text, sizeof(sText));
    sTextUntil = SDL_GetTicks() + (SDL_strlen(text) > 64 ? 4000 : 2500);
    SDL_UnlockMutex(sTextLock);
    fprintf(stderr, "bt3: lab: %s\n", text);
}

/* (part 183) The same line from elsewhere (bt3_ttrec.c: a Lab movie refused; gs/ui.cpp: the Lab panel). Any thread. */
void PortTas_Say(const char *text) {
    say(text);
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
        if (sscanf(t, " %c%d@%u%n", &act, &slot, &at, &n) == 3 && (act == 's' || act == 'l' || act == 'f') && slot >= 1 && slot <= TAS_SLOTS) {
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

/* A slot as the panel shows it: 1 = it holds a state (its fight clock in *clock, seconds), 0 = empty; (part 183) its file
   counts when this run has not saved it: 2 = a file of another build or damaged. */
static int file_peek(int k, int *clock);
int PortTas_SlotInfo(int k, int *clock) {
    if (k < 0 || k >= TAS_SLOTS || sNetSeen) {
        return 0;
    }
    if (sSlots[k].used) {
        *clock = sSlots[k].clock;
        return 1;
    }
    return file_peek(k, clock);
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
        int clock = 0, info;
        sSlot = s;
        info = PortTas_SlotInfo(s, &clock); /* (part 183: its file too) */
        if (info == 1) {
            snprintf(text, sizeof(text), "Slot %d: state at %d:%02d", s + 1, clock / 60, clock % 60);
        } else if (info == 2) {
            snprintf(text, sizeof(text), "Slot %d: a state this version cannot load", s + 1);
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

/* ---- (part 183, S3) the slots in files: <BT3_SAVES or saves>/lab_states/slot_NN.bt3s ----
   Written after every save, on a thread of its own (the game goes on at once: the slot's copy in memory is what is
   written, deflate level 1); read when a slot that this program run has not saved is loaded (another run of the game).
   The file: a header (LabHead, then the snapshot's parts table: each part's address and size, then the registers'
   record), then one deflate stream of the parts' bytes, the picture, the streams' places, the effects' bank table and
   sound memory, and the recorder's copy. A file is refused, with a message and nothing changed, when it is damaged (sizes,
   checksums of the header and of the data), of another build (Bt3TtRec_BuildId) or made where this program's memory is
   not at the same addresses (gs/state.c Port_TasSnapFit: the game's pointers are absolute; the experiment of the recon's
   S0 / S3). Like a slot in memory it is loaded only in a fight set up the same way (Bt3TtRec_ConfigKey). */
#define XXH_INLINE_ALL
#include "../../third_party/xxhash/xxhash.h"
#include <time.h>

#define LAB_FILE_VERSION 1
extern const char *Bt3TtRec_BuildId(void);
extern size_t Gs_SlotSize(void);
extern size_t Port_TasSnapCtxSize(void);
extern void Port_TasSnapCtx(void *snap, void *out);
extern uint64_t Port_TasSnapAt(void *snap, int k);
extern int Port_TasSnapFit(void *snap, int parts, const uint64_t *at, const uint64_t *n, const void *ctx, char *why, int size);
extern void *Port_TasSnapPartBuf(void *snap, int k);
extern size_t PortSe_SlotBanksSize(void), PortSe_SlotMemSize(void);
extern const uint8_t *PortSe_SlotExport(const void *kept, void *banks);
extern int PortSe_SlotImport(void **kept, const void *banks, const uint8_t *mem);

typedef struct LabHead {
    char magic[8];             /* "BT3LABS" */
    uint32_t version, headSize; /* headSize: this, the parts table and the registers' record */
    char build[64];            /* Bt3TtRec_BuildId */
    uint32_t key;              /* the fight's set-up (Bt3TtRec_ConfigKey) */
    int32_t clock, battle, seq;
    uint32_t iter, blank, parts, ctxSize;
    uint64_t gsSize, adxSize, banksSize, memSize, recSize;
    uint64_t raw, packed, hash; /* the data's bytes, its deflate stream's bytes, XXH3 of the data */
    int64_t saved;             /* time() */
    uint64_t headHash;         /* XXH3 of the header (this field 0), the parts table and the record */
} LabHead;

typedef struct LabPiece { const void *p; size_t n; } LabPiece;
typedef struct LabJob {
    int slot;
    char path[600];
    LabHead head;
    unsigned char *table;      /* parts table + registers' record (head.headSize - sizeof(LabHead) bytes) */
    void *banks;
    LabPiece *piece;
    int pieces;
    Uint64 t0;
} LabJob;

static SDL_Thread *sWriter;
static int sWriterSlot = -1;
static struct { int checked, state, clock; } sFile[TAS_SLOTS]; /* state: 0 none, 1 a state, 2 another build's / damaged */
static SDL_SpinLock sFileLock;

static const char *saves_root(void) {
    const char *r = getenv("BT3_SAVES");
    return r != NULL && r[0] != '\0' ? r : "saves";
}

static void slot_path(int k, char *out, size_t size) {
    snprintf(out, size, "%s/lab_states/slot_%02d.bt3s", saves_root(), k + 1);
}

static void file_forget(int k) {
    SDL_LockSpinlock(&sFileLock);
    sFile[k].checked = 0;
    SDL_UnlockSpinlock(&sFileLock);
}

static uint64_t head_hash(const LabHead *h, const unsigned char *table) {
    LabHead c = *h;
    XXH3_state_t st;
    c.headHash = 0;
    XXH3_64bits_reset(&st);
    XXH3_64bits_update(&st, &c, sizeof(c));
    XXH3_64bits_update(&st, table, h->headSize - sizeof(LabHead));
    return XXH3_64bits_digest(&st);
}

typedef struct { FILE *fp; uint64_t n; int ok; } LabOut;
static mz_bool lab_out(const void *buf, int len, void *user) {
    LabOut *o = user;
    if (fwrite(buf, 1, (size_t)len, o->fp) != (size_t)len) {
        o->ok = 0;
        return MZ_FALSE;
    }
    o->n += (uint64_t)len;
    return MZ_TRUE;
}

static int SDLCALL lab_writer(void *user) {
    LabJob *j = user;
    char tmp[620];
    LabOut o = {NULL, 0, 1};
    tdefl_compressor *d = malloc(sizeof(tdefl_compressor));
    XXH3_state_t st;
    uint64_t raw = 0;
    int i;
    snprintf(tmp, sizeof(tmp), "%s.tmp", j->path);
    o.fp = fopen(tmp, "wb");
    if (o.fp == NULL || d == NULL) {
        fprintf(stderr, "bt3: lab: cannot write %s\n", tmp);
        o.ok = 0;
    } else {
        o.ok = fwrite(&j->head, sizeof(LabHead), 1, o.fp) == 1 &&
               fwrite(j->table, 1, j->head.headSize - sizeof(LabHead), o.fp) == j->head.headSize - sizeof(LabHead);
        tdefl_init(d, lab_out, &o, 1 | TDEFL_GREEDY_PARSING_FLAG);
        XXH3_64bits_reset(&st);
        for (i = 0; i < j->pieces && o.ok; i++) {
            if (j->piece[i].n == 0) {
                continue;
            }
            XXH3_64bits_update(&st, j->piece[i].p, j->piece[i].n);
            raw += j->piece[i].n;
            if (tdefl_compress_buffer(d, j->piece[i].p, j->piece[i].n, TDEFL_NO_FLUSH) != TDEFL_STATUS_OKAY) {
                o.ok = 0;
            }
        }
        if (o.ok && tdefl_compress_buffer(d, NULL, 0, TDEFL_FINISH) != TDEFL_STATUS_DONE) {
            o.ok = 0;
        }
        j->head.raw = raw;
        j->head.packed = o.n;
        j->head.hash = XXH3_64bits_digest(&st);
        j->head.headHash = head_hash(&j->head, j->table);
        if (o.ok && (fseek(o.fp, 0, SEEK_SET) != 0 || fwrite(&j->head, sizeof(LabHead), 1, o.fp) != 1)) {
            o.ok = 0;
        }
    }
    if (o.fp != NULL && fclose(o.fp) != 0) {
        o.ok = 0;
    }
    if (o.ok) {
        remove(j->path); /* (Windows: rename does not replace) */
        o.ok = rename(tmp, j->path) == 0;
    }
    if (!o.ok) {
        remove(tmp);
        fprintf(stderr, "bt3: lab: writing slot %d's file %s failed\n", j->slot + 1, j->path);
    } else {
        fprintf(stderr, "bt3: lab: slot %d written to %s: %.2f MB -> %.2f MB (deflate level 1) in %.0f ms\n", j->slot + 1, j->path,
                (double)raw / 1048576.0, (double)(o.n + j->head.headSize) / 1048576.0, ms_since(j->t0));
    }
    file_forget(j->slot);
    free(d);
    free(j->table);
    free(j->banks);
    free(j->piece);
    free(j);
    return o.ok;
}

/* waits for the file being written, when it is slot k's (k < 0: any) */
static void writer_wait(int k) {
    if (sWriter != NULL && (k < 0 || k == sWriterSlot)) {
        SDL_WaitThread(sWriter, NULL);
        sWriter = NULL;
        sWriterSlot = -1;
    }
}

static void writer_wait_all(void) {
    writer_wait(-1);
}

/* After a slot's save (the game's thread): its file, written on a thread of its own from the slot's copy. */
static void file_write(int k) {
    TasSlot *s = &sSlots[k];
    LabJob *j;
    size_t ctx = Port_TasSnapCtxSize(), table;
    const void *p;
    size_t n;
    int parts, i;
    static int exitHook;
    writer_wait_all(); /* (one at a time; the one before is mostly done by now) */
    for (parts = 0; Port_TasSnapPart(s->snap, parts, &p, &n); parts++) {
    }
    table = (size_t)parts * 16 + ctx;
    j = calloc(1, sizeof(LabJob));
    if (j == NULL || (j->table = malloc(table)) == NULL || (j->banks = malloc(PortSe_SlotBanksSize())) == NULL ||
        (j->piece = calloc((size_t)parts + 8, sizeof(LabPiece))) == NULL) {
        if (j != NULL) {
            free(j->table);
            free(j->banks);
            free(j);
        }
        fprintf(stderr, "bt3: lab: no memory to write slot %d's file\n", k + 1);
        return;
    }
    j->slot = k;
    j->t0 = SDL_GetTicksNS();
    {
        char dir[520];
        snprintf(dir, sizeof(dir), "%s/lab_states", saves_root());
        SDL_CreateDirectory(dir);
    }
    slot_path(k, j->path, sizeof(j->path));
    memcpy(j->head.magic, "BT3LABS", 8);
    j->head.version = LAB_FILE_VERSION;
    j->head.headSize = (uint32_t)(sizeof(LabHead) + table);
    SDL_strlcpy(j->head.build, Bt3TtRec_BuildId(), sizeof(j->head.build));
    j->head.key = s->key;
    j->head.clock = s->clock;
    j->head.battle = s->battle;
    j->head.seq = BtlSeq_GetState();
    j->head.iter = s->iter;
    j->head.blank = s->blank;
    j->head.parts = (uint32_t)parts;
    j->head.ctxSize = (uint32_t)ctx;
    j->head.gsSize = Gs_SlotSize();
    j->head.adxSize = (uint64_t)Port_AdxPosSize();
    j->head.banksSize = PortSe_SlotBanksSize();
    j->head.recSize = s->recOk ? s->recSize : 0;
    j->head.saved = (int64_t)time(NULL);
    for (i = 0; i < parts; i++) {
        uint64_t at = Port_TasSnapAt(s->snap, i), size;
        Port_TasSnapPart(s->snap, i, &p, &n);
        size = n;
        memcpy(j->table + i * 16, &at, 8);
        memcpy(j->table + i * 16 + 8, &size, 8);
        j->piece[j->pieces].p = p;
        j->piece[j->pieces++].n = n;
    }
    Port_TasSnapCtx(s->snap, j->table + (size_t)parts * 16);
    j->piece[j->pieces].p = s->gs;
    j->piece[j->pieces++].n = Gs_SlotSize();
    j->piece[j->pieces].p = s->adx;
    j->piece[j->pieces++].n = (size_t)Port_AdxPosSize();
    p = PortSe_SlotExport(s->se, j->banks);
    j->piece[j->pieces].p = j->banks;
    j->piece[j->pieces++].n = PortSe_SlotBanksSize();
    j->head.memSize = p != NULL ? PortSe_SlotMemSize() : 0;
    j->piece[j->pieces].p = p;
    j->piece[j->pieces++].n = (size_t)j->head.memSize;
    j->piece[j->pieces].p = s->rec;
    j->piece[j->pieces++].n = (size_t)j->head.recSize;
    if (!exitHook) {
        exitHook = 1;
        atexit(writer_wait_all); /* (a file being written when the game ends is finished first) */
    }
    sWriterSlot = k;
    sWriter = SDL_CreateThread(lab_writer, "lab_save", j);
    if (sWriter == NULL) {
        sWriterSlot = -1;
        lab_writer(j); /* (no thread: written here) */
    }
}

/* Reads only the header of slot k's file: 0 none, 1 a state of this build (*clock: its fight clock), 2 another build's or
   damaged. Remembered until the file is written again. Any thread. */
static int file_peek(int k, int *clock) {
    int state, c = 0;
    SDL_LockSpinlock(&sFileLock);
    if (sFile[k].checked) {
        state = sFile[k].state;
        c = sFile[k].clock;
        SDL_UnlockSpinlock(&sFileLock);
    } else {
        char path[600];
        FILE *fp;
        LabHead h;
        SDL_UnlockSpinlock(&sFileLock);
        slot_path(k, path, sizeof(path));
        state = 0;
        if ((fp = fopen(path, "rb")) != NULL) {
            state = fread(&h, sizeof(h), 1, fp) == 1 && memcmp(h.magic, "BT3LABS", 8) == 0 && h.version == LAB_FILE_VERSION &&
                    strncmp(h.build, Bt3TtRec_BuildId(), sizeof(h.build)) == 0 ? 1 : 2;
            c = state == 1 ? h.clock : 0;
            fclose(fp);
        }
        SDL_LockSpinlock(&sFileLock);
        sFile[k].checked = 1;
        sFile[k].state = state;
        sFile[k].clock = c;
        SDL_UnlockSpinlock(&sFileLock);
    }
    if (clock != NULL) {
        *clock = c;
    }
    return state;
}

typedef struct { LabPiece *piece; int pieces, at; size_t off; uint64_t total; XXH3_state_t *st; } LabIn;
static int lab_in(const void *buf, int len, void *user) {
    LabIn *in = user;
    const unsigned char *b = buf;
    XXH3_64bits_update(in->st, buf, (size_t)len);
    in->total += (uint64_t)len;
    while (len > 0) {
        size_t room, take;
        while (in->at < in->pieces && in->off >= in->piece[in->at].n) {
            in->at++;
            in->off = 0;
        }
        if (in->at >= in->pieces) {
            return 0; /* (more data than the header says: damaged) */
        }
        room = in->piece[in->at].n - in->off;
        take = (size_t)len < room ? (size_t)len : room;
        memcpy((unsigned char *)in->piece[in->at].p + in->off, b, take);
        in->off += take;
        b += take;
        len -= (int)take;
    }
    return 1;
}

/* Reads slot k's file into the slot (the game's thread, before a load). 1: the slot holds it; 0: refused or not there,
   with the line to show in text (nothing of the game changed). */
static int file_import(int k, char *text, int size) {
    TasSlot *s = &sSlots[k];
    char path[600], why[200];
    FILE *fp;
    long len = -1;
    unsigned char *data = NULL, *table;
    LabHead h;
    LabPiece piece[8 + 256];
    void *banks = NULL;
    uint8_t *mem = NULL;
    int ok = 0, i, parts;
    Uint64 t0 = SDL_GetTicksNS();
    writer_wait(k);
    slot_path(k, path, sizeof(path));
    fp = fopen(path, "rb");
    if (fp == NULL) {
        snprintf(text, (size_t)size, "No state in slot %d", k + 1);
        return 0;
    }
    if (fseek(fp, 0, SEEK_END) == 0) {
        len = ftell(fp);
    }
    fseek(fp, 0, SEEK_SET);
    if (len >= (long)sizeof(LabHead) && (data = malloc((size_t)len)) != NULL && fread(data, 1, (size_t)len, fp) != (size_t)len) {
        free(data);
        data = NULL;
    }
    fclose(fp);
    snprintf(text, (size_t)size, "Slot %d's file is damaged: not loaded", k + 1);
    if (data == NULL) {
        fprintf(stderr, "bt3: lab: %s: cannot be read whole (%ld bytes)\n", path, len);
        return 0;
    }
    memcpy(&h, data, sizeof(h));
    if (memcmp(h.magic, "BT3LABS", 8) != 0 || h.version != LAB_FILE_VERSION) {
        fprintf(stderr, "bt3: lab: %s is not a saved state of this format\n", path);
        goto done;
    }
    if (strncmp(h.build, Bt3TtRec_BuildId(), sizeof(h.build)) != 0) {
        fprintf(stderr, "bt3: lab: %s was saved by another build (\"%.64s\", this is \"%s\"): refused\n", path, h.build, Bt3TtRec_BuildId());
        snprintf(text, (size_t)size, "Slot %d was saved by another version of the game: not loaded", k + 1);
        goto done;
    }
    parts = (int)h.parts;
    if (parts < 1 || parts > 256 || h.ctxSize != Port_TasSnapCtxSize() || h.headSize != sizeof(LabHead) + (size_t)parts * 16 + h.ctxSize ||
        (uint64_t)len != h.headSize + h.packed || h.gsSize != Gs_SlotSize() || h.adxSize != (uint64_t)Port_AdxPosSize() ||
        h.banksSize != PortSe_SlotBanksSize() || (h.memSize != 0 && h.memSize != PortSe_SlotMemSize()) || h.recSize > (1ull << 30) ||
        head_hash(&h, data + sizeof(LabHead)) != h.headHash) {
        fprintf(stderr, "bt3: lab: %s: its header does not hold together (sizes or checksum)\n", path);
        goto done;
    }
    table = data + sizeof(LabHead);
    {
        uint64_t at[256], n[256];
        for (i = 0; i < parts; i++) {
            memcpy(&at[i], table + i * 16, 8);
            memcpy(&n[i], table + i * 16 + 8, 8);
        }
        if (s->snap == NULL) {
            s->snap = Port_TasSnapNew();
        }
        s->used = 0; /* (until the whole file is in) */
        if (s->snap == NULL || !Port_TasSnapFit(s->snap, parts, at, n, table + (size_t)parts * 16, why, (int)sizeof(why))) {
            fprintf(stderr, "bt3: lab: %s was saved with the game's memory elsewhere: %s: refused\n", path, s->snap != NULL ? why : "no memory");
            snprintf(text, (size_t)size, "Slot %d was saved with the game's memory at other addresses: not loaded", k + 1);
            goto done;
        }
    }
    if (s->gs == NULL) {
        s->gs = malloc(Gs_SlotSize());
    }
    if (s->adx == NULL) {
        s->adx = malloc((size_t)Port_AdxPosSize());
    }
    if (h.recSize > s->recCap) {
        void *p = realloc(s->rec, (size_t)h.recSize);
        if (p != NULL) {
            s->rec = p;
            s->recCap = (size_t)h.recSize;
        }
    }
    banks = malloc(PortSe_SlotBanksSize());
    mem = h.memSize != 0 ? malloc((size_t)h.memSize) : NULL;
    if (s->gs == NULL || s->adx == NULL || banks == NULL || (h.memSize != 0 && mem == NULL) || h.recSize > s->recCap) {
        snprintf(text, (size_t)size, "No memory to load slot %d", k + 1);
        goto done;
    }
    {
        LabIn in;
        size_t packed = (size_t)h.packed;
        uint64_t got;
        memset(&in, 0, sizeof(in));
        for (i = 0; i < parts; i++) {
            const void *dummy;
            size_t n;
            Port_TasSnapPart(s->snap, i, &dummy, &n);
            piece[in.pieces].p = Port_TasSnapPartBuf(s->snap, i);
            piece[in.pieces++].n = n;
        }
        piece[in.pieces].p = s->gs;
        piece[in.pieces++].n = (size_t)h.gsSize;
        piece[in.pieces].p = s->adx;
        piece[in.pieces++].n = (size_t)h.adxSize;
        piece[in.pieces].p = banks;
        piece[in.pieces++].n = (size_t)h.banksSize;
        piece[in.pieces].p = mem;
        piece[in.pieces++].n = (size_t)h.memSize;
        piece[in.pieces].p = s->rec;
        piece[in.pieces++].n = (size_t)h.recSize;
        in.piece = piece;
        in.st = XXH3_createState();
        if (in.st == NULL) {
            snprintf(text, (size_t)size, "No memory to load slot %d", k + 1);
            goto done;
        }
        XXH3_64bits_reset(in.st);
        ok = tinfl_decompress_mem_to_callback(data + h.headSize, &packed, lab_in, &in, 0) == 1;
        got = in.total;
        ok = ok && got == h.raw && XXH3_64bits_digest(in.st) == h.hash;
        XXH3_freeState(in.st);
        if (!ok) {
            fprintf(stderr, "bt3: lab: %s: its data is damaged (%llu of %llu bytes, checksum %s)\n", path, (unsigned long long)got,
                    (unsigned long long)h.raw, got == h.raw ? "differs" : "not reached");
            goto done;
        }
    }
    if (!PortSe_SlotImport(&s->se, banks, mem)) {
        ok = 0;
        snprintf(text, (size_t)size, "No memory to load slot %d", k + 1);
        goto done;
    }
    s->recOk = h.recSize > 0;
    s->recSize = (size_t)h.recSize;
    s->key = h.key;
    s->battle = h.battle;
    s->clock = h.clock;
    s->iter = h.iter;
    s->blank = h.blank;
    s->fromFile = 1;
    s->used = 1;
    fprintf(stderr, "bt3: lab: slot %d read from %s: %.2f MB in the file, %.2f MB of data, saved at fight clock %d:%02d; %.0f ms\n", k + 1,
            path, (double)len / 1048576.0, (double)h.raw / 1048576.0, h.clock / 60, h.clock % 60, ms_since(t0));
done:
    free(banks);
    free(mem);
    free(data);
    return ok;
}

/* (part 183) Before a load: the game thread's stack pages down to where the slot's stack begins, touched from here
   (Windows grows a thread's stack a page at a time, from its guard page; a state of another program run may reach a
   little deeper than this run has). */
static void __attribute__((noinline)) stack_ready(uint64_t downTo) {
    uintptr_t here = (uintptr_t)__builtin_frame_address(0);
    if (downTo != 0 && downTo + 256 < here && here - downTo < (8u << 20)) {
        size_t n = (size_t)(here - downTo) + 8192, off;
        volatile unsigned char *p = __builtin_alloca(n);
        for (off = n; off > 4096; off -= 4096) {
            p[off - 1] = 0;
        }
        p[0] = 0;
    }
}

static void after_load(void);

static void do_save(int k) {
    TasSlot *s = &sSlots[k];
    Uint64 t0 = SDL_GetTicksNS(), t1, t2;
    size_t gsBytes, seAdded, sz[5];
    char text[96];

    writer_wait(k); /* (part 183: this slot's file still being written from its copy) */
    if (s->snap == NULL) {
        s->snap = Port_TasSnapNew();
    }
    if (s->adx == NULL) {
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
        s->recSize = s->recOk ? need : 0;
        if (s->recOk) {
            Bt3TtRec_TasSave(s->rec);
        }
    }
    s->fromFile = 0;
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
    if (s->used) {
        file_write(k); /* (part 183) its file, on a thread of its own */
    }
}

static void do_load(int k) {
    if (sSlots[k].fromFile) { /* (part 183) */
        const void *p;
        size_t n;
        int parts;
        for (parts = 0; Port_TasSnapPart(sSlots[k].snap, parts, &p, &n); parts++) {
        }
        stack_ready(parts > 0 ? Port_TasSnapAt(sSlots[k].snap, parts - 1) : 0);
    }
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
    if (sNetSeen) {
        snprintf(text, sizeof(text), "No state in slot %d", k + 1);
        say(text);
        return;
    }
    if (what == 3) { /* (part 183, testing: BT3_TAS_TEST f<slot>@n) the slot from its file, as another run of the game would */
        writer_wait(k);
        sSlots[k].used = 0;
    }
    if (!sSlots[k].used && !file_import(k, text, (int)sizeof(text))) { /* (part 183) a slot not saved in this run: its file */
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
            what = sTest[i].act == 's' ? 1 : sTest[i].act == 'f' ? 3 : 2;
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

/* ---- (part 183, S3) "Open movie" of the Lab panel (gs/ui.cpp): the files of <BT3_SAVES or saves>/lab_movies ----
   The panel lists them (newest first: name, date, length, the teams, re-records, whether this build can play it) and one
   is chosen; the Data Center's replay list (Data Center > Replay, src/menu/menu_za_d.c through bt3_ttrec.c
   Bt3TtRec_LabMovieTake) then plays it at once, as one of its Tag Team slots: the same viewer (one screen, pause, 2x).
   Only a movie of this build is played (a movie plays the same only with the build and rules it was recorded with); one
   of another build or a damaged file is refused with the line on the screen. Offline only (the panel is). */
#define LAB_MOVIES_MAX 200
typedef struct LabMovie {
    char name[160], path[640];
    Sint64 mtime;
    int ticks, clock, sideN[2], players, cpus, rerec, win, ffa, state; /* state: 1 this build's, 2 another build's, 3 damaged */
} LabMovie;
static LabMovie *sMovies;
static int sMovieCount;
static SDL_SpinLock sMovieLock;
static char sMovieWant[640]; /* the movie chosen in the panel, until the replay list takes it */
static char sMovieWantName[160];

static uint32_t le32(const unsigned char *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void movie_read(LabMovie *m) {
    /* the header of format 2 (bt3_ttrec.c TtRec_Header; REPLAYS_RECON.md): its fixed part is 4400 bytes, its text after */
    static unsigned char h[4400 + 4 + 2048];
    FILE *fp = fopen(m->path, "rb");
    long size = -1;
    int n, f;
    m->state = 3;
    if (fp == NULL) {
        return;
    }
    if (fseek(fp, 0, SEEK_END) == 0) {
        size = ftell(fp);
    }
    fseek(fp, 0, SEEK_SET);
    n = (int)fread(h, 1, sizeof(h), fp);
    fclose(fp);
    if (n < 4404 || memcmp(h, "BT3TTRP", 8) != 0 || le32(h + 8) != 2 || le32(h + 16) != 140 ||
        (long)le32(h + 12) + (long)le32(h + 20) * 140 > size) {
        return;
    }
    m->ticks = (int)le32(h + 20);
    m->clock = (int)le32(h + 36);
    m->win = (int)le32(h + 40);
    m->ffa = le32(h + 388) != 0;
    m->sideN[0] = m->sideN[1] = m->players = m->cpus = 0;
    for (f = 0; f < 6; f++) {
        const unsigned char *s = h + 120 + f * 40;
        if (!le32(s)) {
            continue;
        }
        m->sideN[f & 1]++;
        if (le32(s + 8)) {
            m->players++;
        } else {
            m->cpus++;
        }
    }
    m->rerec = 0;
    {
        int len = (int)le32(h + 4400), i;
        len = len < 0 ? 0 : len > n - 4404 ? n - 4404 : len;
        for (i = 0; i + 14 < len; i++) {
            const char *t = (const char *)h + 4404 + i;
            if ((i == 0 || t[-1] == '\n') && memcmp(t, "lab_rerecords=", 14) == 0) {
                m->rerec = atoi(t + 14);
                break;
            }
        }
    }
    m->state = strncmp((const char *)h + 56, Bt3TtRec_BuildId(), 64) == 0 ? 1 : 2;
}

static int movie_newer(const void *a, const void *b) {
    const LabMovie *x = a, *y = b;
    if (x->mtime != y->mtime) {
        return x->mtime > y->mtime ? -1 : 1;
    }
    return strcmp(y->name, x->name);
}

/* Reads the folder again (the panel, when it opens and on Refresh: the window's thread). The number of movies. */
int PortTas_MovieScan(void) {
    char dir[520];
    char **names;
    int count = 0, i, k = 0;
    if (sMovies == NULL) {
        sMovies = calloc(LAB_MOVIES_MAX, sizeof(LabMovie));
        if (sMovies == NULL) {
            return 0;
        }
    }
    snprintf(dir, sizeof(dir), "%s/lab_movies", saves_root());
    names = SDL_GlobDirectory(dir, "*.bt3r", 0, &count);
    for (i = 0; names != NULL && i < count && k < LAB_MOVIES_MAX; i++) {
        LabMovie *m = &sMovies[k];
        SDL_PathInfo info;
        memset(m, 0, sizeof(*m));
        SDL_strlcpy(m->name, names[i], sizeof(m->name));
        snprintf(m->path, sizeof(m->path), "%s/%s", dir, names[i]);
        m->mtime = SDL_GetPathInfo(m->path, &info) ? (Sint64)info.modify_time : 0;
        movie_read(m);
        k++;
    }
    SDL_free(names);
    qsort(sMovies, (size_t)k, sizeof(LabMovie), movie_newer);
    sMovieCount = k;
    return k;
}

int PortTas_MovieCount(void) {
    return sMovieCount;
}

/* Movie i as the panel shows it: its name, and a line (date, length, teams, re-records). 1 this build's, 2 another
   build's, 3 damaged, 0 none. */
int PortTas_MovieInfo(int i, char *name, int nsize, char *line, int lsize) {
    const LabMovie *m;
    char date[40] = "";
    time_t t;
    struct tm *tm;
    if (sMovies == NULL || i < 0 || i >= sMovieCount) {
        return 0;
    }
    m = &sMovies[i];
    SDL_strlcpy(name, m->name, (size_t)nsize);
    t = (time_t)(m->mtime / 1000000000);
    tm = localtime(&t);
    if (tm != NULL) {
        strftime(date, sizeof(date), "%Y-%m-%d %H:%M", tm);
    }
    if (m->state == 3) {
        snprintf(line, (size_t)lsize, "%s   damaged or another format", date);
    } else {
        char rr[32] = "";
        if (m->rerec > 0) {
            snprintf(rr, sizeof(rr), "   %d re-record%s", m->rerec, m->rerec == 1 ? "" : "s");
        }
        char who[40];
        if (m->players > 0) {
            snprintf(who, sizeof(who), "%dP + %d COM", m->players, m->cpus);
        } else {
            snprintf(who, sizeof(who), "%d COM", m->cpus);
        }
        snprintf(line, (size_t)lsize, "%s   %d:%02d   %d vs %d%s, %s%s%s", date, m->clock / 60, m->clock % 60, m->sideN[0], m->sideN[1],
                 m->ffa ? " free-for-all" : "", who, rr, m->state == 2 ? "   (another version)" : "");
    }
    return m->state;
}

/* The panel's Play on movie i: refused at once (the line on the screen) when this build cannot play it, else chosen until
   the replay list takes it (it plays at once when the list is up). 1 chosen. */
int PortTas_MovieChoose(int i) {
    if (sMovies == NULL || i < 0 || i >= sMovieCount) {
        return 0;
    }
    movie_read(&sMovies[i]); /* (the file again: it may have changed) */
    if (sMovies[i].state == 2) {
        say("This movie was recorded with another version of the game: it would not play the same. Not played");
        return 0;
    }
    if (sMovies[i].state != 1) {
        say("The movie file is damaged or of another format: not played");
        return 0;
    }
    SDL_LockSpinlock(&sMovieLock);
    SDL_strlcpy(sMovieWant, sMovies[i].path, sizeof(sMovieWant));
    SDL_strlcpy(sMovieWantName, sMovies[i].name, sizeof(sMovieWantName));
    SDL_UnlockSpinlock(&sMovieLock);
    fprintf(stderr, "bt3: lab: movie chosen: %s\n", sMovies[i].path);
    return 1;
}

/* The movie chosen and not yet taken (its name), 0 none; and its cancel. */
int PortTas_MoviePending(char *name, int size) {
    int on;
    SDL_LockSpinlock(&sMovieLock);
    on = sMovieWant[0] != '\0';
    if (on) {
        SDL_strlcpy(name, sMovieWantName, (size_t)size);
    }
    SDL_UnlockSpinlock(&sMovieLock);
    return on;
}

void PortTas_MovieCancel(void) {
    SDL_LockSpinlock(&sMovieLock);
    sMovieWant[0] = '\0';
    SDL_UnlockSpinlock(&sMovieLock);
}

/* The replay list's side (the game's thread, bt3_ttrec.c Bt3TtRec_LabMovieTake): the chosen movie's path, taken (1), or
   0 when none is chosen. Never online. */
void PortTas_MovieTestInit(void);
int PortTas_MovieTake(char *path, int size) {
    int on;
    PortTas_MovieTestInit();
    if (sMovieWant[0] == '\0') {
        return 0;
    }
    SDL_LockSpinlock(&sMovieLock);
    on = sMovieWant[0] != '\0';
    if (on) {
        SDL_strlcpy(path, sMovieWant, (size_t)size);
        sMovieWant[0] = '\0';
    }
    SDL_UnlockSpinlock(&sMovieLock);
    if (on && (PortTas_NetEver() || Port_NetActive() || Port_NetSession())) {
        return 0;
    }
    if (on) {
        fprintf(stderr, "bt3: lab: the replay list plays the chosen movie %s\n", path);
    }
    return on;
}

/* (part 183, testing) BT3_TAS_TEST_MOVIE=<path>: that movie is chosen at the start, as the panel's Play does (it plays when
   the Data Center's replay list is up). Unset: nothing. */
void PortTas_MovieTestInit(void) {
    static int done;
    const char *p;
    if (done) {
        return;
    }
    done = 1;
    p = getenv("BT3_TAS_TEST_MOVIE");
    if (p == NULL || p[0] == '\0') {
        return;
    }
    SDL_strlcpy(sMovieWant, p, sizeof(sMovieWant));
    SDL_strlcpy(sMovieWantName, p, sizeof(sMovieWantName));
}
