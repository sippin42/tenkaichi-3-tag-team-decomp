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
 * Center > Replay in the replay viewer (only a movie of this build).
 * Part 188 (TAS_SAVESTATES_RECON.md section 13, the user's 2026-11-22 flow, part 1 of 3): states ANYWHERE offline, not
 * only in a Tag Team fight: the menus, Battle Settings, the selects, loading screens, a fight of any mode, the end menu.
 * A key's request is carried out at the top of the next battle iteration while a Tag Team fight's iterations run (as
 * before: whole ticks, the recorder's copy exact), else at the top of the next vertical blank (Port_TasBlankTest, from
 * plat_stub.c Port_VBlank: the point the online session and the experiment of section 6 use). And a slot loads
 * wherever the game is (S3b): each slot also keeps what the game goes by outside its state (the match setup of
 * bt3_match.c, the settings the menus and fights read, the 7 rule variables of a replay), put back at the load as
 * temporary overrides (never written to the player's settings file); so a slot of a fight set up otherwise, of a menu,
 * or of another fight loads from the main menu, another screen or another fight, and the game jumps there. No state is
 * saved while a movie (MPEG) is shown: its pictures are not the game's state. Slot files are version 2 (version 1 files
 * are refused as of another version).
 * Part 190 (section 14 of the recon, part 2 of 3): Start / End recording in the Lab panel (tools on, offline): a state
 * of the moment is the recording's start, every pad read from there on is kept, a load of a state saved during the
 * recording rewinds it there; End writes saves/lab_movies/movie_*.bt3m (the start state's slot file inside). A movie is
 * played only by a test hook (BT3_LAB_TEST_PLAY) in this part. See "Lab recordings" below.
 * Part 195 (part 3 of 3): the Lab panel's Open movie lists the .bt3m too and Play plays one from any screen: the game
 * itself runs from the movie's start state on its recorded reads (no local controller / key reaches the game; F5 / F7 and
 * Start / End recording refused meanwhile), a line in the replay viewer's style (time, re-records, SELECT: hide; a red
 * OUT OF SYNC line), at its end the controls are the player's again; Stop / Back go to the state of before the movie.
 * See "feeding a movie's reads" below.
 *
 * Part 200 (S4, TAS_SAVESTATES_RECON.md section 16): the Lab panel lists the 10 slots with their data (fighters, fight
 * clock, date; select / save / load from the list), the keys below are configurable in the panel (settings lab_key_*,
 * defaults when absent), three more keys set the Lab speed (-10 / +10 points, back to 100%), and Open movie deletes and
 * renames movies of saves/lab_movies.
 * Part 202 (section 17): the Lab panel's Macros: up to 4 "combined buttons" (a key or a controller-1 button held = two or
 * more of the game's buttons pressed together on controller 1), applied offline in PortTas_PadHook before a recording
 * keeps the read; never online, never with the tools off (see "Macros" below; settings lab_macro_*).
 *
 *   setting lab_tools=1 (part 174: tas_tools) / BT3_TAS=1 (or BT3_LAB=1)   the option (off by default; always off online: PortTas_On)
 *   F5          save the current slot (overwritten without asking)          (part 200: these seven are lab_key_*, kLabKeys)
 *   F7          load the current slot
 *   F6 / Shift+F6   next / previous slot (1..10)
 *   Keypad - / Keypad + / Keypad *   (part 200) Lab speed 10 points down / up (10..100%), back to 100%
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
 *   - (part 188) what the game goes by outside its state (cfg_take: bt3_match.c Bt3Match_LabSave, plat_settings.c
 *     Port_SettingsLabExport, the rule variables kRuleEnv), put back at the load (cfg_put) before the game goes on.
 *     (S1-S3 refused a slot of a fight set up otherwise, Bt3TtRec_ConfigKey; the key is now only checked and logged.)
 * In a Tag Team fight, saving and loading happen at the top of a battle iteration (battle.c Battle_Loop, before the
 * recorder's Bt3TtRec_LoopTop): such a slot holds whole ticks; (part 188) elsewhere at the top of a vertical blank (a
 * slot of kind 2, without a recording: its load leaves the battle being played, Bt3TtRec_TasLeave). Never while frames are re-run (gPortResim); no saving while a replay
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
 *   BT3_TAS_TEST_BLANK=<a><slot>@<n>,...   (part 174's experiment; part 188: the keys themselves) at the top of live
 *                    blank n (blanks run for real, counted from the first one, never brought back by a load) F5 (a = s),
 *                    F7 (l) or F7 from the slot's file (f) is pressed on that slot: carried out where a key's request
 *                    is (that blank's top, or the next battle iteration's in a Tag Team fight)
 *
 * Nothing here is the game's state (a gs_ file): these variables are not saved, rolled back or brought back by a load.
 */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gs_internal.h"
#include "ui.h" /* (part 200: the controllers' keys, PORT_ACTIONS) */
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
extern uint64_t Port_StateHash(void); /* (part 190: a Lab recording's checksums) */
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
/* (part 188) states anywhere: what a slot keeps beside the game's state, the battle left, the movies */
extern int Bt3Match_LabSize(void);
extern void Bt3Match_LabSave(void *out), Bt3Match_LabLoad(const void *in);
extern int Port_SettingsLabExport(char *out, int size);
extern void Port_SettingsLabImport(const char *text);
extern void Bt3TtRec_TasLeave(void);
extern int Bt3TtRec_TasMovieIn(const void *buf);
extern int Port_MoviePlaying(void);
extern void Port_MovieDrop(void);

/* (part 190) A Lab recording (Start / End recording of the Lab panel): every pad read the game made offline after the
   recording's start state, the reads made before the top of each vertical blank after it, and every LAB_CHECK_EVERY
   blanks the state's checksum (gs/state.c Port_StateHash). In process memory only (never the game's state); slots saved
   while recording keep a copy up to their point (a load rewinds the recording there). */
#define LAB_READ 19          /* one read: the controller port (socket), then the 18 bytes the game got */
#define LAB_CHECK_EVERY 60
/* hash: the whole state (gs/state.c Port_StateHash); fight: the fight's own values (headless.c Port_FightHash, 0
   outside a fight). With a window the first differs between two runs of the same input (recon 11.4 / 14), the second
   does not. */
typedef struct LabCheck { uint32_t blank, zero; uint64_t hash, fight; } LabCheck;
extern unsigned long long Port_FightHash(void); /* headless.c */
typedef struct LabRec {
    unsigned char *read;     /* LAB_READ bytes per read */
    size_t reads, readCap;
    uint32_t *blank;         /* blank[b]: the reads made before the top of blank b + 1 after the start */
    size_t blanks, blankCap;
    LabCheck *check;         /* the checksum at the top of blank .blank after the start (0: the start itself) */
    size_t checks, checkCap;
} LabRec;

typedef struct TasSlot {
    int used;
    uint64_t movId;          /* (part 190) the recording this slot was saved during (0: none), and its copy up to here */
    LabRec mov;
    int kind;                /* (part 188) 1 = taken at a Tag Team fight's iteration top, 2 = at a blank's top (anywhere) */
    void *cfg;               /* (part 188) what the game goes by outside its state (cfg_take) */
    size_t cfgSize, cfgCap;
    void *snap, *gs, *se, *adx;
    void *rec;               /* (part 180) the recorder's copy (bt3_ttrec.c Bt3TtRec_TasSave) */
    size_t recCap;
    int recOk;               /* (part 180) rec holds this state's copy (0: none, the blank test's slots) */
    size_t recSize;          /* (part 183) its bytes (Bt3TtRec_TasSize at the save) */
    int fromFile;            /* (part 183) read from the slot's file in this program run */
    unsigned key;           /* the battle's set-up (Bt3TtRec_ConfigKey) */
    int battle, clock, seq;     /* the battle it was taken in; the fight's clock then (seconds) */
    unsigned iter, blank;    /* the TAS iteration and the game's blank it was taken at */
    char who[200];           /* (part 200) the fighters, for the panel's list (kind 1 only; "" unknown) */
    int64_t saved;           /* (part 200) when it was saved (time(); a file's: its header's) */
} TasSlot;

/* (part 190) one slot more, never shown: a Lab recording's start state (TAS_REC_SLOT; its file
   <saves>/lab_movies/.recording_start.bt3s until the movie holds it). (part 195) And one more, in memory only: the
   state the game was in when a Lab movie was played (TAS_BACK_SLOT; Stop / Back load it: the screen, the match setup,
   the settings and the rule variables of before the movie). */
#define TAS_REC_SLOT TAS_SLOTS
#define TAS_BACK_SLOT (TAS_SLOTS + 1)
static TasSlot sSlots[TAS_SLOTS + 2];
static int sOn = -1, sVerbose, sMeasure;
static int sNetSeen;                 /* an online session ran in this program: the slots are dropped */
static volatile int sSlot;           /* the current slot, 0..9 (the window's thread changes it) */
static volatile int sReq, sReqSlot;  /* a key's request for the game's thread: 1 save, 2 load (3 from the file: tests) */
static int sIterSeen;                /* (part 188) a Tag Team fight's iterations run: sIterBlank = the blank of the last */
static unsigned sIterBlank;
static unsigned sIter;               /* TAS iterations so far */
static int sKeyBattle = -1;
static unsigned sKey;
static int sLoading = -1;            /* the slot being loaded (read back after the load, where the save returns again) */
static Uint64 sLoadT0;
static unsigned sLoadIter, sLoadBlank;
static int sLoadReadOnly;            /* (part 188) the load was made while a replay plays (Bt3TtRec_TasCheck's read-only case) */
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

/* ---- (part 200, S4) the Lab's keys, configurable in the Lab panel (gs/ui.cpp, tab "Keys") ----
   Each one is a setting lab_key_<name> = an SDL scancode + LAB_KEY_MODS x the modifiers held with it (1 Shift, 2 Ctrl,
   4 Alt): e.g. lab_key_prev=1087 = Shift+F6. A setting the file does not have = the default below; nothing is written
   until the player changes a key (or restores the defaults). A key is matched with exactly its modifiers; a key bound
   without any also works with modifiers held when no other Lab key is bound to that combination (F5 with Shift held still
   saves, as before part 200). Refused when bound (PortTas_KeyTaken): a key of another Lab action, a key of controller
   1 or 2 (they would reach the game too), the settings window's key (F1), Ctrl+Shift+F1 (this panel), Esc, F9, F11,
   the chat's key (Tab), the accessibility keys (F2 / F3 / F4), Alt+F4. */
#define LAB_KEY_MODS 1024
static void init(void);
enum { LAB_KEY_SAVE, LAB_KEY_LOAD, LAB_KEY_NEXT, LAB_KEY_PREV, LAB_KEY_SLOWER, LAB_KEY_FASTER, LAB_KEY_SPEED100, LAB_KEYS };
static const struct { const char *setting, *label; int def; } kLabKeys[LAB_KEYS] = {
    {"lab_key_save", "Save to the current slot", SDL_SCANCODE_F5},
    {"lab_key_load", "Load the current slot (rewind)", SDL_SCANCODE_F7},
    {"lab_key_next", "Next slot", SDL_SCANCODE_F6},
    {"lab_key_prev", "Previous slot", SDL_SCANCODE_F6 + LAB_KEY_MODS * 1},
    {"lab_key_slower", "Speed 10 points down", SDL_SCANCODE_KP_MINUS},
    {"lab_key_faster", "Speed 10 points up", SDL_SCANCODE_KP_PLUS},
    {"lab_key_speed100", "Speed back to 100%", SDL_SCANCODE_KP_MULTIPLY},
};
static volatile int sLabKey[LAB_KEYS];
extern int *PortInput_Keys(int player), *PortInput_OverlayKey(void), *PortInput_ChatKey(void); /* gs_input.c */
extern const char *PortInput_ActionLabel(int action);
extern void PortInput_SwallowKeys(void);

static int key_ok(int v) {
    return v % LAB_KEY_MODS > SDL_SCANCODE_UNKNOWN && v % LAB_KEY_MODS < SDL_SCANCODE_COUNT && v >= 0 && v / LAB_KEY_MODS < 8;
}

static void keys_load(void) {
    int a, v;
    for (a = 0; a < LAB_KEYS; a++) {
        v = Port_Setting(kLabKeys[a].setting, kLabKeys[a].def);
        sLabKey[a] = key_ok(v) ? v : kLabKeys[a].def;
    }
}

/* A key's name as the panel shows it ("Shift+F6", "Keypad -"; "none"). Any thread. */
void PortTas_KeyName(int v, char *out, int size) {
    const char *n;
    if (!key_ok(v)) {
        SDL_strlcpy(out, "none", (size_t)size);
        return;
    }
    n = SDL_GetScancodeName((SDL_Scancode)(v % LAB_KEY_MODS));
    snprintf(out, (size_t)size, "%s%s%s%s", (v / LAB_KEY_MODS) & 2 ? "Ctrl+" : "", (v / LAB_KEY_MODS) & 4 ? "Alt+" : "",
             (v / LAB_KEY_MODS) & 1 ? "Shift+" : "", n != NULL && n[0] != '\0' ? n : "?");
}

int PortTas_KeyCount(void) { return LAB_KEYS; }
const char *PortTas_KeyLabel(int a) { return a >= 0 && a < LAB_KEYS ? kLabKeys[a].label : ""; }
int PortTas_KeyGet(int a) {
    if (sOn < 0) {
        init();
    }
    return a >= 0 && a < LAB_KEYS ? sLabKey[a] : 0;
}

/* (with p = 0 / 1) the controller action of player p bound to scancode sc, -1 none */
static int pad_key(int p, int sc) {
    const int *k = PortInput_Keys(p);
    int a;
    for (a = 0; a < PORT_ACTIONS; a++) {
        if (k[a] == sc) {
            return a;
        }
    }
    return -1;
}

static int macro_of_key(int sc); /* (part 202) the macro whose trigger is key sc, -1 none */
static void macros_load(void), macros_test(void);

/* 1 = key v cannot be Lab action a's: why (the panel's red line) says who has it. */
int PortTas_KeyTaken(int a, int v, char *why, int size) {
    int sc = v % LAB_KEY_MODS, mods = v / LAB_KEY_MODS, b, p;
    char name[48];
    PortTas_KeyName(v, name, (int)sizeof(name));
    if (!key_ok(v)) {
        snprintf(why, (size_t)size, "Not a key that can be used");
        return 1;
    }
    if (a >= 0 && (b = macro_of_key(sc)) >= 0) { /* (part 202: a macro's trigger is held for the macro, any modifier) */
        snprintf(why, (size_t)size, "%s is the trigger of Lab macro %d (Macros tab)", SDL_GetScancodeName((SDL_Scancode)sc), b + 1);
        return 1;
    }
    for (b = 0; b < LAB_KEYS; b++) {
        if (b != a && sLabKey[b] == v) {
            snprintf(why, (size_t)size, "%s is already the Lab's \"%s\"", name, kLabKeys[b].label);
            return 1;
        }
    }
    if (sc == SDL_SCANCODE_ESCAPE) {
        snprintf(why, (size_t)size, "Esc is taken (it closes the panel / asks to quit)");
        return 1;
    }
    if (sc == SDL_SCANCODE_F1 && (mods & 3) == 3) {
        snprintf(why, (size_t)size, "Ctrl+Shift+F1 opens and closes this panel");
        return 1;
    }
    if (sc == *PortInput_OverlayKey() || sc == SDL_SCANCODE_F1) {
        snprintf(why, (size_t)size, "%s opens the settings window", SDL_GetScancodeName((SDL_Scancode)sc));
        return 1;
    }
    if (sc == SDL_SCANCODE_F9 || sc == SDL_SCANCODE_F11) {
        snprintf(why, (size_t)size, "%s is taken (%s)", SDL_GetScancodeName((SDL_Scancode)sc),
                 sc == SDL_SCANCODE_F9 ? "smooth motion on / off" : "full screen");
        return 1;
    }
    if (sc == *PortInput_ChatKey()) {
        snprintf(why, (size_t)size, "%s opens the online chat", SDL_GetScancodeName((SDL_Scancode)sc));
        return 1;
    }
    if (sc == Port_Setting("a11y_key_repeat", SDL_SCANCODE_F2) || sc == Port_Setting("a11y_key_gauges1", SDL_SCANCODE_F3) ||
        sc == Port_Setting("a11y_key_gauges2", SDL_SCANCODE_F4)) {
        snprintf(why, (size_t)size, "%s is an accessibility key", SDL_GetScancodeName((SDL_Scancode)sc));
        return 1;
    }
    if (sc == SDL_SCANCODE_F4 && (mods & 4)) {
        snprintf(why, (size_t)size, "Alt+F4 closes the window");
        return 1;
    }
    for (p = 0; p < 2; p++) {
        if ((b = pad_key(p, sc)) >= 0) {
            snprintf(why, (size_t)size, "%s is controller %d's %s (F1 > Controls): it would reach the game", SDL_GetScancodeName((SDL_Scancode)sc),
                     p + 1, PortInput_ActionLabel(b));
            return 1;
        }
    }
    return 0;
}

/* (the window's thread, or init) key v becomes action a's: 1 done (setting written), 0 refused (why). */
static int key_set(int a, int v, char *why, int size) {
    extern void Port_SettingSave(const char *name, int value);
    extern void Port_SettingsWrite(void);
    char name[48];
    if (a < 0 || a >= LAB_KEYS || PortTas_KeyTaken(a, v, why, size)) {
        return 0;
    }
    sLabKey[a] = v;
    Port_SettingSave(kLabKeys[a].setting, v);
    Port_SettingsWrite();
    PortTas_KeyName(v, name, (int)sizeof(name));
    snprintf(why, (size_t)size, "%s: %s", kLabKeys[a].label, name);
    fprintf(stderr, "bt3: lab: key \"%s\" is now %s (%s=%d)\n", kLabKeys[a].label, name, kLabKeys[a].setting, v);
    return 1;
}

int PortTas_KeySet(int a, int v, char *why, int size) {
    if (sOn < 0) {
        init();
    }
    return key_set(a, v, why, size);
}

/* All seven keys back to their defaults (written to the settings file). */
static void keys_default(void) {
    extern void Port_SettingSave(const char *name, int value);
    extern void Port_SettingsWrite(void);
    int a;
    for (a = 0; a < LAB_KEYS; a++) {
        sLabKey[a] = kLabKeys[a].def;
        Port_SettingSave(kLabKeys[a].setting, kLabKeys[a].def);
    }
    Port_SettingsWrite();
    fprintf(stderr, "bt3: lab: the Lab keys are back to their defaults\n");
}

void PortTas_KeysDefault(void) {
    if (sOn < 0) {
        init();
    }
    keys_default();
}

/* 1 = action a's key is also a key of controller 1 / 2 now (bound later in F1 > Controls): it does nothing for the Lab
   then (the game gets it); why says so (the panel). */
int PortTas_KeyClash(int a, char *why, int size) {
    int sc, p, b;
    if (a < 0 || a >= LAB_KEYS) {
        return 0;
    }
    sc = sLabKey[a] % LAB_KEY_MODS;
    for (p = 0; p < 2; p++) {
        if ((b = pad_key(p, sc)) >= 0) {
            snprintf(why, (size_t)size, "also controller %d's %s: does nothing here", p + 1, PortInput_ActionLabel(b));
            return 1;
        }
    }
    return 0;
}

/* (testing) BT3_LAB_TEST_BIND=<action>=<value>,...  (action: save load next prev slower faster speed100, or "default"
   alone; value: a scancode + 1024 x modifiers) as the panel's "click, press the key" does; each result in the log. */
static void keys_test_bind(void) {
    static const char *const kNames[LAB_KEYS] = {"save", "load", "next", "prev", "slower", "faster", "speed100"};
    const char *t = getenv("BT3_LAB_TEST_BIND");
    while (t != NULL && *t != '\0') {
        char act[16], why[160];
        int v = 0, n = 0, a;
        if (sscanf(t, " %15[a-z0-9]%n", act, &n) == 1 && strcmp(act, "default") == 0) {
            keys_default();
        } else if (sscanf(t, " %15[a-z0-9]=%d%n", act, &v, &n) == 2) {
            for (a = 0; a < LAB_KEYS && strcmp(kNames[a], act) != 0; a++) {
            }
            if (a == LAB_KEYS) {
                fprintf(stderr, "bt3: lab: BT3_LAB_TEST_BIND: no action \"%s\"\n", act);
            } else if (key_set(a, v, why, (int)sizeof(why))) {
                fprintf(stderr, "bt3: lab: bind test: %s=%d accepted: %s\n", act, v, why);
            } else {
                fprintf(stderr, "bt3: lab: bind test: %s=%d refused: %s\n", act, v, why);
            }
        } else {
            fprintf(stderr, "bt3: lab: BT3_LAB_TEST_BIND: cannot read \"%s\"\n", t);
            break;
        }
        t += n;
        while (*t == ',' || *t == ' ') {
            t++;
        }
    }
}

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
    keys_load(); /* (part 200) */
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
        char names[LAB_KEYS][40];
        int a;
        for (a = 0; a < LAB_KEYS; a++) {
            PortTas_KeyName(sLabKey[a], names[a], (int)sizeof(names[a]));
        }
        fprintf(stderr, "bt3: lab: Lab tools on (%s save, %s load, %s / %s slot, %s / %s / %s speed; never online)%s; speed %d%%\n",
                names[0], names[1], names[2], names[3], names[4], names[5], names[6], sTests ? ", test schedule set" : "", sSpeed);
    }
    keys_test_bind(); /* (part 200, testing: BT3_LAB_TEST_BIND) */
    macros_load();    /* (part 202) */
    macros_test();    /* (part 202, testing: BT3_LAB_TEST_MACRO) */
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
        return sSlots[k].kind == 2 ? 3 : 1; /* (part 188: 3 = a state taken outside a Tag Team fight) */
    }
    return file_peek(k, clock);
}

int PortTas_CurrentSlot(void) {
    return sSlot;
}

/* (part 200) Slot k's data for the panel's list: as PortTas_SlotInfo (0 empty, 1 a state in a Tag Team fight, 2 another
   version / damaged, 3 a state outside a Tag Team fight), *clock its fight clock, *saved when it was saved (0 unknown),
   who its fighters ("" when not known: a state outside a Tag Team fight, or not found). Any thread. */
static int file_peek_who(int k, char *who, int size, int64_t *saved);
static SDL_SpinLock sFileLock; /* (defined with the files below) */
int PortTas_SlotDetail(int k, int *clock, long long *saved, char *who, int size) {
    int info;
    int64_t when = 0;
    who[0] = '\0';
    *clock = 0;
    *saved = 0;
    if (k < 0 || k >= TAS_SLOTS || sNetSeen) {
        return 0;
    }
    info = PortTas_SlotInfo(k, clock);
    if (sSlots[k].used) {
        SDL_LockSpinlock(&sFileLock);
        SDL_strlcpy(who, sSlots[k].who, (size_t)size);
        when = sSlots[k].saved;
        SDL_UnlockSpinlock(&sFileLock);
    } else if (info != 0) {
        file_peek_who(k, who, size, &when);
    }
    *saved = (long long)when;
    return info;
}

static int play_busy(void); /* (part 195) a Lab movie is being played (or about to be) */

/* (part 200) The current slot becomes s (F6 / Shift+F6, a click in the panel's list): the line says what it holds. */
static void slot_choose(int s) {
    char text[96];
    int clock = 0, info;
    sSlot = s;
    info = PortTas_SlotInfo(s, &clock); /* (part 183: its file too) */
    if (info == 1) {
        snprintf(text, sizeof(text), "Slot %d: state at %d:%02d", s + 1, clock / 60, clock % 60);
    } else if (info == 3) {
        snprintf(text, sizeof(text), "Slot %d: state outside a Tag Team fight", s + 1);
    } else if (info == 2) {
        snprintf(text, sizeof(text), "Slot %d: a state this version cannot load", s + 1);
    } else {
        snprintf(text, sizeof(text), "Slot %d: empty", s + 1);
    }
    say(text);
}

/* (part 200) save (1) / load (2) of the current slot: the keys and the panel's buttons. */
static void slot_ask(int what) {
    if (play_busy()) { /* (part 195) a load or a save in the middle would throw the movie's feeding out of order */
        say("Not while a Lab movie plays");
        return;
    }
    /* (part 188: anywhere; the game's thread carries it out at the next battle iteration's top in a Tag Team fight,
       else at the next blank's top. Part 175's "only during a Tag Team fight" is gone.) */
    sReqSlot = sSlot;
    sReq = what;
}

/* (part 200) The panel's list (the window's thread): a click chooses slot k; its Save / Load buttons. Lab tools on only. */
void PortTas_SlotSelect(int k) {
    if (PortTas_On() && k >= 0 && k < TAS_SLOTS) {
        slot_choose(k);
    }
}

void PortTas_SlotAct(int what) {
    if (PortTas_On() && (what == 1 || what == 2)) {
        slot_ask(what);
    }
}

/* (part 200) Lab speed keys: 10 points down / up within 10..100, or back to 100; the panel's slider shows the same value */
static void speed_key(int a) {
    char text[32];
    int v = a == LAB_KEY_SPEED100 ? 100 : sSpeed + (a == LAB_KEY_FASTER ? 10 : -10);
    PortTas_SpeedSet(v, 1);
    snprintf(text, sizeof(text), "Speed %d%%", sSpeed);
    say(text);
}

/* ---- keys (the window's thread: gs_gpu.c / gs_gl.c, after the settings window had its turn) ----
   (part 200) the seven Lab keys of kLabKeys (lab_key_*), matched by scancode and modifiers. Nothing with the Lab tools off. */
int PortTas_Event(const SDL_Event *ev) {
    char text[160], name[48];
    int sc, mods, v, a, b;
    if (ev->type != SDL_EVENT_KEY_DOWN || ev->key.repeat || !PortTas_On()) {
        return 0;
    }
    sc = (int)ev->key.scancode;
    mods = ((ev->key.mod & SDL_KMOD_SHIFT) ? 1 : 0) | ((ev->key.mod & SDL_KMOD_CTRL) ? 2 : 0) | ((ev->key.mod & SDL_KMOD_ALT) ? 4 : 0);
    v = sc + LAB_KEY_MODS * mods;
    for (a = 0; a < LAB_KEYS && sLabKey[a] != v; a++) {
    }
    for (b = 0; a == LAB_KEYS && b < LAB_KEYS; b++) { /* (a key bound without modifiers, pressed with some held) */
        if (sLabKey[b] == sc) {
            a = b;
        }
    }
    if (a == LAB_KEYS) {
        return 0;
    }
    if (PortTas_KeyClash(a, text, (int)sizeof(text))) { /* (bound to a controller since: the game's, not the Lab's) */
        return 0;
    }
    if (mods != 0 && ev->key.windowID != 0) {
        /* (part 200, as part 190's Ctrl+Shift+F1) a modifier held for the key that is a controller's key too (Right Shift =
           SELECT by default): not the game's until it is let go */
        static const int kMods[] = {SDL_SCANCODE_LSHIFT, SDL_SCANCODE_RSHIFT, SDL_SCANCODE_LCTRL, SDL_SCANCODE_RCTRL, SDL_SCANCODE_LALT, SDL_SCANCODE_RALT};
        const bool *ks = SDL_GetKeyboardState(NULL);
        size_t i;
        for (i = 0; ks != NULL && i < sizeof(kMods) / sizeof(kMods[0]); i++) {
            if (ks[kMods[i]] && (pad_key(0, kMods[i]) >= 0 || pad_key(1, kMods[i]) >= 0)) {
                PortInput_SwallowKeys();
                break;
            }
        }
    }
    if (sVerbose) {
        PortTas_KeyName(v, name, (int)sizeof(name));
        fprintf(stderr, "bt3: lab: key %s: %s\n", name, kLabKeys[a].label);
    }
    switch (a) {
    case LAB_KEY_NEXT:
    case LAB_KEY_PREV:
        slot_choose((sSlot + (a == LAB_KEY_PREV ? TAS_SLOTS - 1 : 1)) % TAS_SLOTS);
        return 1;
    case LAB_KEY_SAVE:
    case LAB_KEY_LOAD:
        slot_ask(a == LAB_KEY_SAVE ? 1 : 2);
        return 1;
    default: /* (the speed: also while a Lab movie plays, it is only the pace) */
        if (PortTas_NetEver()) {
            return 0;
        }
        speed_key(a);
        return 1;
    }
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

/* (part 188) version 2: + the slot's kind and its cfg block (cfg_take) at the end of the stream; a version 1 file (part
   183) is refused as of another version (it lacks what a load anywhere puts back; it was saved by an older build too) */
#define LAB_FILE_VERSION 2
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
    int32_t kind;              /* (version 2) 1 a Tag Team fight's iteration top, 2 a blank's top (TasSlot.kind) */
    uint32_t cfgSize;          /* (version 2) the cfg block's bytes, the stream's last piece */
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
static struct {
    int checked, state, clock; /* state: 0 none, 1 a state, 2 another build's / damaged (3 outside a Tag Team fight) */
    int64_t saved;             /* (part 200) the header's date (states 1 / 3) */
    int whoDone;               /* (part 200) who read (file_peek_who) */
    char who[200];
} sFile[TAS_SLOTS + 2];
static SDL_SpinLock sFileLock;

static const char *saves_root(void) {
    const char *r = getenv("BT3_SAVES");
    return r != NULL && r[0] != '\0' ? r : "saves";
}

static void slot_path(int k, char *out, size_t size) {
    if (k == TAS_REC_SLOT) { /* (part 190) a recording's start state, until End recording puts it in the movie */
        snprintf(out, size, "%s/lab_movies/.recording_start.bt3s", saves_root());
        return;
    }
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
        snprintf(dir, sizeof(dir), "%s/%s", saves_root(), k == TAS_REC_SLOT ? "lab_movies" : "lab_states");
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
    j->head.seq = s->seq;
    j->head.iter = s->iter;
    j->head.blank = s->blank;
    j->head.parts = (uint32_t)parts;
    j->head.ctxSize = (uint32_t)ctx;
    j->head.gsSize = Gs_SlotSize();
    j->head.adxSize = (uint64_t)Port_AdxPosSize();
    j->head.banksSize = PortSe_SlotBanksSize();
    j->head.recSize = s->recOk ? s->recSize : 0;
    j->head.saved = (int64_t)time(NULL);
    j->head.kind = s->kind;
    j->head.cfgSize = (uint32_t)s->cfgSize;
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
    j->piece[j->pieces].p = s->cfg; /* (part 188) */
    j->piece[j->pieces++].n = s->cfgSize;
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
            SDL_LockSpinlock(&sFileLock);
            sFile[k].saved = state == 1 ? h.saved : 0;
            sFile[k].whoDone = 0;
            SDL_UnlockSpinlock(&sFileLock);
            if (state == 1 && h.kind == 2) {
                state = 3; /* (part 188: taken outside a Tag Team fight) */
            }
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

/* (part 200) The fighters of a battle setup (BattleSetup, include/battle/battle.h; as bt3_ttrec.c Bt3TtRec_ScanSlot reads
   one: side s at 0xC0 + s x 0x270, its member count, then member m's character at 4 + m x 0x64), "A, B vs C, D"; "" when
   it does not hold a fight's sides. */
#define LAB_SETUP_SIZE 0x5A8
extern void *Battle_GetSetup(void);         /* src/battle/battle_work.c: the setup of the game's battle work (a global) */
extern const char *Ui_CharaName(int chara); /* gs/fight_panels_ui.cpp: the characters' names in English */
static void who_from_setup(const unsigned char *setup, char *out, int size) {
    int s, m, n = 0;
    out[0] = '\0';
    for (s = 0; s < 2; s++) {
        const unsigned char *side = setup + 0xC0 + s * 0x270;
        int32_t count;
        memcpy(&count, side, 4);
        if (count < 1 || count > 5) {
            out[0] = '\0';
            return;
        }
        if (s == 1 && n < size - 1) {
            n += snprintf(out + n, (size_t)(size - n), " vs ");
        }
        for (m = 0; m < count && n < size - 1; m++) {
            int32_t chara;
            const char *name;
            memcpy(&chara, side + 4 + m * 0x64, 4);
            name = chara >= 0 && chara < 0xA4 ? Ui_CharaName(chara) : NULL;
            if (name != NULL) {
                n += snprintf(out + n, (size_t)(size - n), "%s%s", m > 0 ? ", " : "", name);
            } else {
                n += snprintf(out + n, (size_t)(size - n), "%s#%d", m > 0 ? ", " : "", (int)chara);
            }
        }
    }
}

/* (part 200) Slot s's fighters from its snapshot (a kind 1 slot: a Tag Team fight's iteration), into s->who. */
static void who_from_snap(TasSlot *s) {
    char who[sizeof(s->who)];
    uint64_t addr = (uint64_t)(uintptr_t)Battle_GetSetup();
    const void *p;
    size_t n;
    int i;
    who[0] = '\0';
    for (i = 0; s->kind == 1 && s->snap != NULL && Port_TasSnapPart(s->snap, i, &p, &n); i++) {
        uint64_t at = Port_TasSnapAt(s->snap, i);
        if (addr >= at && addr + LAB_SETUP_SIZE <= at + n) {
            who_from_setup((const unsigned char *)Port_TasSnapPartBuf(s->snap, i) + (addr - at), who, (int)sizeof(who));
            break;
        }
    }
    SDL_LockSpinlock(&sFileLock);
    SDL_strlcpy(s->who, who, sizeof(s->who));
    SDL_UnlockSpinlock(&sFileLock);
}

/* (part 200) A slot file's fighters without reading it whole and without a new file format: the battle setup is a global
   of the game, at the same address in every run that can load the file (Port_TasSnapFit); its place in the data stream
   follows from the header's parts table, and only the stream up to it is inflated (the variables come first). "" when
   not found (a state outside a Tag Team fight, another version, damaged). */
static void file_who(const char *path, char *out, int size) {
    FILE *fp = fopen(path, "rb");
    LabHead h;
    unsigned char *table = NULL, *in = NULL, *dict = NULL, setup[LAB_SETUP_SIZE];
    tinfl_decompressor *inf = NULL;
    uint64_t addr = (uint64_t)(uintptr_t)Battle_GetSetup(), off = 0, total = 0, end;
    size_t inAvail = 0, inPos = 0, dictOfs = 0;
    int i, found = 0, eof = 0;
    out[0] = '\0';
    if (fp == NULL) {
        return;
    }
    if (fread(&h, sizeof(h), 1, fp) != 1 || memcmp(h.magic, "BT3LABS", 8) != 0 || h.version != LAB_FILE_VERSION ||
        strncmp(h.build, Bt3TtRec_BuildId(), sizeof(h.build)) != 0 || h.kind != 1 || h.parts < 1 || h.parts > 256 ||
        (table = malloc((size_t)h.parts * 16)) == NULL || fread(table, 16, h.parts, fp) != h.parts) {
        goto done;
    }
    for (i = 0; i < (int)h.parts; i++) {
        uint64_t at, n;
        memcpy(&at, table + i * 16, 8);
        memcpy(&n, table + i * 16 + 8, 8);
        if (addr >= at && addr + LAB_SETUP_SIZE <= at + n) {
            off += addr - at;
            found = 1;
            break;
        }
        off += n;
    }
    if (!found || fseek(fp, (long)h.headSize, SEEK_SET) != 0 || (in = malloc(65536)) == NULL || (dict = malloc(TINFL_LZ_DICT_SIZE)) == NULL ||
        (inf = malloc(sizeof(tinfl_decompressor))) == NULL) {
        goto done;
    }
    end = off + LAB_SETUP_SIZE;
    tinfl_init(inf);
    while (total < end) {
        size_t inBytes, outBytes = TINFL_LZ_DICT_SIZE - dictOfs, j;
        tinfl_status st;
        if (inPos == inAvail && !eof) {
            inAvail = fread(in, 1, 65536, fp);
            inPos = 0;
            eof = inAvail < 65536;
        }
        inBytes = inAvail - inPos;
        st = tinfl_decompress(inf, in + inPos, &inBytes, dict, dict + dictOfs, &outBytes, eof ? 0 : TINFL_FLAG_HAS_MORE_INPUT);
        inPos += inBytes;
        if (total + outBytes > off) { /* (the setup's bytes among these) */
            for (j = 0; j < outBytes; j++) {
                uint64_t at = total + j;
                if (at >= off && at < end) {
                    setup[at - off] = dict[dictOfs + j];
                }
            }
        }
        total += outBytes;
        dictOfs = (dictOfs + outBytes) & (TINFL_LZ_DICT_SIZE - 1);
        if (st <= TINFL_STATUS_DONE || (st == TINFL_STATUS_NEEDS_MORE_INPUT && eof && inPos == inAvail)) {
            break;
        }
    }
    if (total >= end) {
        who_from_setup(setup, out, size);
    }
done:
    free(inf);
    free(dict);
    free(in);
    free(table);
    fclose(fp);
}

/* (part 200) Slot k's file: its state (file_peek), its date, and its fighters (read once, until the file is written again). */
static int file_peek_who(int k, char *who, int size, int64_t *saved) {
    int state = file_peek(k, NULL), done;
    SDL_LockSpinlock(&sFileLock);
    done = sFile[k].whoDone;
    SDL_UnlockSpinlock(&sFileLock);
    if (!done) {
        char path[600], w[200];
        w[0] = '\0';
        slot_path(k, path, sizeof(path));
        if (state == 1) {
            Uint64 t0 = SDL_GetTicksNS();
            file_who(path, w, (int)sizeof(w));
            fprintf(stderr, "bt3: lab: slot %d's file: fighters \"%s\" (read in %.1f ms)\n", k + 1, w, (double)(SDL_GetTicksNS() - t0) / 1e6);
        }
        SDL_LockSpinlock(&sFileLock);
        SDL_strlcpy(sFile[k].who, w, sizeof(sFile[k].who));
        sFile[k].whoDone = 1;
        SDL_UnlockSpinlock(&sFileLock);
    }
    SDL_LockSpinlock(&sFileLock);
    SDL_strlcpy(who, sFile[k].who, (size_t)size);
    *saved = sFile[k].saved;
    SDL_UnlockSpinlock(&sFileLock);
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
/* (part 190) A slot file's bytes (data, len: read whole; path: what the log calls it) into slot k: the part of
   file_import after the reading, also used for the start state a Lab movie holds. data stays the caller's. */
static int slot_import(int k, unsigned char *data, long len, const char *path, char *text, int size);

/* (part 190) a whole file in memory (malloc), its length in *len; NULL when it cannot be read whole */
static unsigned char *read_whole(const char *path, long *len) {
    FILE *fp = fopen(path, "rb");
    unsigned char *data = NULL;
    *len = -1;
    if (fp == NULL) {
        return NULL;
    }
    if (fseek(fp, 0, SEEK_END) == 0) {
        *len = ftell(fp);
    }
    fseek(fp, 0, SEEK_SET);
    if (*len > 0 && (data = malloc((size_t)*len)) != NULL && fread(data, 1, (size_t)*len, fp) != (size_t)*len) {
        free(data);
        data = NULL;
    }
    fclose(fp);
    return data;
}

static int file_import(int k, char *text, int size) {
    char path[600];
    long len = -1;
    unsigned char *data;
    int ok;
    FILE *fp;
    writer_wait(k);
    slot_path(k, path, sizeof(path));
    fp = fopen(path, "rb");
    if (fp == NULL) {
        snprintf(text, (size_t)size, "No state in slot %d", k + 1);
        return 0;
    }
    fclose(fp);
    data = read_whole(path, &len);
    if (data == NULL || len < (long)sizeof(LabHead)) {
        snprintf(text, (size_t)size, "Slot %d's file is damaged: not loaded", k + 1);
        fprintf(stderr, "bt3: lab: %s: cannot be read whole (%ld bytes)\n", path, len);
        free(data);
        return 0;
    }
    ok = slot_import(k, data, len, path, text, size);
    free(data);
    return ok;
}

static int slot_import(int k, unsigned char *data, long len, const char *path, char *text, int size) {
    TasSlot *s = &sSlots[k];
    char why[200];
    unsigned char *table;
    LabHead h;
    LabPiece piece[8 + 256];
    void *banks = NULL;
    uint8_t *mem = NULL;
    int ok = 0, i, parts;
    Uint64 t0 = SDL_GetTicksNS();
    snprintf(text, (size_t)size, "Slot %d's file is damaged: not loaded", k + 1);
    if (len < (long)sizeof(LabHead)) {
        return 0;
    }
    memcpy(&h, data, sizeof(h));
    if (memcmp(h.magic, "BT3LABS", 8) != 0) {
        fprintf(stderr, "bt3: lab: %s is not a saved state of this format\n", path);
        goto done;
    }
    if (h.version != LAB_FILE_VERSION) { /* (part 188: a version 1 file, part 183's, or a later one) */
        fprintf(stderr, "bt3: lab: %s is a saved state of file version %u, this build reads version %d only: refused\n", path,
                (unsigned)h.version, LAB_FILE_VERSION);
        snprintf(text, (size_t)size, "Slot %d was saved by another version of the game: not loaded", k + 1);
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
        (h.kind != 1 && h.kind != 2) || h.cfgSize < 16 || h.cfgSize > (1u << 20) || head_hash(&h, data + sizeof(LabHead)) != h.headHash) {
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
    if (h.cfgSize > s->cfgCap) { /* (part 188) */
        void *p = realloc(s->cfg, (size_t)h.cfgSize);
        if (p != NULL) {
            s->cfg = p;
            s->cfgCap = (size_t)h.cfgSize;
        }
    }
    banks = malloc(PortSe_SlotBanksSize());
    mem = h.memSize != 0 ? malloc((size_t)h.memSize) : NULL;
    if (s->gs == NULL || s->adx == NULL || banks == NULL || (h.memSize != 0 && mem == NULL) || h.recSize > s->recCap ||
        h.cfgSize > s->cfgCap) {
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
        piece[in.pieces].p = s->cfg; /* (part 188) */
        piece[in.pieces++].n = (size_t)h.cfgSize;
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
    s->kind = h.kind;
    s->cfgSize = (size_t)h.cfgSize;
    s->key = h.key;
    s->battle = h.battle;
    s->clock = h.clock;
    s->seq = h.seq;
    s->iter = h.iter;
    s->blank = h.blank;
    s->fromFile = 1;
    s->movId = 0; /* (part 190: a file never belongs to the recording going on) */
    s->saved = h.saved; /* (part 200) */
    who_from_snap(s);
    s->used = 1;
    fprintf(stderr, "bt3: lab: slot %d read from %s: %.2f MB in the file, %.2f MB of data, saved at fight clock %d:%02d; %.0f ms\n", k + 1,
            path, (double)len / 1048576.0, (double)h.raw / 1048576.0, h.clock / 60, h.clock % 60, ms_since(t0));
done:
    free(banks);
    free(mem);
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
static void feed_begin(void);
static void back_done(void); /* (part 195) */

/* ---- (part 188) what the game goes by outside its state, kept by each slot and put back at its load ----
   The cfg block: 4 little-endian 32-bit sizes (the match setup, the settings' text, the variables' text, 0), then the
   match setup (bt3_match.c Bt3Match_LabSave: same build only, as the rest of a slot), the settings of
   plat_settings.c lab_name as `name=value` lines (Port_SettingsLabExport), the rule variables of kRuleEnv that are set as
   `NAME=value` lines. A load puts them back (cfg_put): the match setup as it was, the settings as temporary overrides
   (Port_SettingsLabImport: never written to the player's file), each variable set or removed as it was. */
#define LAB_CFG_TEXT 8192
static const char *const kRuleEnv[7] = {"BT3_NEW_MECH", "BT3_REVIVE", "BT3_FUSION", "BT3_ASSIST_CPU", "BT3_FUSION_TIME",
                                        "BT3_FUSION_BUFFS", "BT3_LONE_BUFFS"}; /* (bt3_ttrec.c kPlayEnvNames) */
static char sRuleEnvBuf[7][80]; /* (putenv keeps the string on Linux) */

static void put32le(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static void cfg_take(TasSlot *s) {
    int msize = Bt3Match_LabSize(), slen, elen = 0, i;
    size_t need = 16 + (size_t)msize + LAB_CFG_TEXT + 7 * 80;
    unsigned char *b;
    char *env;
    if (need > s->cfgCap) {
        void *p = realloc(s->cfg, need);
        if (p == NULL) {
            s->cfgSize = 0;
            return;
        }
        s->cfg = p;
        s->cfgCap = need;
    }
    b = s->cfg;
    Bt3Match_LabSave(b + 16);
    slen = Port_SettingsLabExport((char *)b + 16 + msize, LAB_CFG_TEXT);
    env = (char *)b + 16 + msize + slen;
    for (i = 0; i < 7; i++) {
        const char *v = getenv(kRuleEnv[i]);
        if (v != NULL) {
            elen += snprintf(env + elen, (size_t)(7 * 80 - elen), "%s=%.60s\n", kRuleEnv[i], v);
        }
    }
    put32le(b, (uint32_t)msize);
    put32le(b + 4, (uint32_t)slen);
    put32le(b + 8, (uint32_t)elen);
    put32le(b + 12, 0);
    s->cfgSize = 16 + (size_t)msize + (size_t)slen + (size_t)elen;
}

/* 1 = put back; 0 = the block does not fit this build (nothing changed) */
static int cfg_put(const TasSlot *s) {
    const unsigned char *b = s->cfg;
    uint32_t msize, slen, elen;
    char *text;
    int i;
    if (b == NULL || s->cfgSize < 16) {
        return 0;
    }
    msize = (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
    slen = (uint32_t)b[4] | (uint32_t)b[5] << 8 | (uint32_t)b[6] << 16 | (uint32_t)b[7] << 24;
    elen = (uint32_t)b[8] | (uint32_t)b[9] << 8 | (uint32_t)b[10] << 16 | (uint32_t)b[11] << 24;
    if (msize != (uint32_t)Bt3Match_LabSize() || 16 + (size_t)msize + slen + elen != s->cfgSize || (text = malloc(slen + elen + 2)) == NULL) {
        return 0;
    }
    Bt3Match_LabLoad(b + 16);
    memcpy(text, b + 16 + msize, slen);
    text[slen] = '\0';
    Port_SettingsLabImport(text);
    memcpy(text, b + 16 + msize + slen, elen);
    text[elen] = '\0';
    for (i = 0; i < 7; i++) {
        size_t n = strlen(kRuleEnv[i]);
        const char *v = NULL, *line = text;
        while (line != NULL && *line != '\0') {
            if (strncmp(line, kRuleEnv[i], n) == 0 && line[n] == '=') {
                v = line + n + 1;
                break;
            }
            line = strchr(line, '\n');
            line = line != NULL ? line + 1 : NULL;
        }
        if (v != NULL) {
            const char *e = strchr(v, '\n');
            int len = e != NULL ? (int)(e - v) : (int)strlen(v);
            snprintf(sRuleEnvBuf[i], sizeof(sRuleEnvBuf[i]), "%s=%.*s", kRuleEnv[i], len, v);
            putenv(sRuleEnvBuf[i]);
        } else if (getenv(kRuleEnv[i]) != NULL) {
#ifdef _WIN32
            snprintf(sRuleEnvBuf[i], sizeof(sRuleEnvBuf[i]), "%s=", kRuleEnv[i]); /* (the CRT: "NAME=" removes it) */
            putenv(sRuleEnvBuf[i]);
#else
            unsetenv(kRuleEnv[i]);
#endif
        }
    }
    free(text);
    return 1;
}

/* ---- (part 190) the Lab recording's buffers ---- */
static void *grow(void *p, size_t *cap, size_t need, size_t unit, int *ok) {
    size_t n;
    void *q;
    if (need <= *cap) {
        return p;
    }
    n = *cap != 0 ? *cap : 4096;
    while (n < need) {
        n += n / 2;
    }
    q = realloc(p, n * unit);
    if (q == NULL) {
        *ok = 0;
        return p;
    }
    *cap = n;
    return q;
}

/* d becomes a copy of s (d's buffers reused / grown); 0 = no memory (d unchanged in length) */
static int lr_copy(LabRec *d, const LabRec *s) {
    int ok = 1;
    d->read = grow(d->read, &d->readCap, s->reads, LAB_READ, &ok);
    d->blank = grow(d->blank, &d->blankCap, s->blanks, sizeof(uint32_t), &ok);
    d->check = grow(d->check, &d->checkCap, s->checks, sizeof(LabCheck), &ok);
    if (!ok) {
        return 0;
    }
    if (s->reads) {
        memcpy(d->read, s->read, s->reads * LAB_READ);
    }
    if (s->blanks) {
        memcpy(d->blank, s->blank, s->blanks * sizeof(uint32_t));
    }
    if (s->checks) {
        memcpy(d->check, s->check, s->checks * sizeof(LabCheck));
    }
    d->reads = s->reads;
    d->blanks = s->blanks;
    d->checks = s->checks;
    return 1;
}

static void lr_free(LabRec *r) {
    free(r->read);
    free(r->blank);
    free(r->check);
    memset(r, 0, sizeof(*r));
}

static volatile int sRecOn;          /* a Lab recording goes on */
static uint64_t sRecId;              /* its number (slots saved during it carry it) */
static LabRec sRec;
static volatile unsigned sRecRerec;  /* loads that rewound it */
static unsigned sRecPorts, sRecStartBlank, sRecFlags;
static Uint64 sRecT0;

/* Saves slot k: 1 saved, 0 refused (the line said), 2 = this is the slot's save returning again after a load of it
   (after_load has run). */
static int do_save(int k, int kind) {
    TasSlot *s = &sSlots[k];
    Uint64 t0 = SDL_GetTicksNS(), t1, t2;
    size_t gsBytes, seAdded, sz[5];
    char text[96];

    if (Port_MoviePlaying()) { /* (part 188) a movie's pictures are not the game's state */
        say("No saving of states while a movie plays");
        return 0;
    }
    s->movId = 0;
    if (k < TAS_SLOTS && sRecOn) { /* (part 190) the recording up to here: a load of this slot rewinds it here */
        if (lr_copy(&s->mov, &sRec)) {
            s->movId = sRecId;
        } else {
            fprintf(stderr, "bt3: lab: no memory to keep the recording in slot %d: loading it will not rewind the recording\n", k + 1);
        }
    }
    writer_wait(k); /* (part 183: this slot's file still being written from its copy) */
    cfg_take(s); /* (part 188) */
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
    s->kind = kind;
    s->key = kind == 1 ? sKey : 0; /* (part 188: outside a battle its setup and sequence may not exist) */
    s->battle = Bt3TtRec_BattleNo();
    s->clock = kind == 1 ? BtlSeq_PortClockSeconds() : 0;
    s->seq = kind == 1 ? BtlSeq_GetState() : -1;
    s->iter = sIter;
    s->blank = gPortVBlanks;
    s->used = s->snap != NULL && s->adx != NULL && s->gs != NULL && s->cfgSize >= 16;
    t1 = SDL_GetTicksNS();
    sLoading = -1;
    if (Port_TasSnapSave(s->snap) != 0) {
        after_load(); /* (here again: this slot was loaded) */
        return 2;
    }
    t2 = SDL_GetTicksNS();
    s->saved = (int64_t)time(NULL); /* (part 200: the panel's list) */
    who_from_snap(s);
    Port_TasSnapSizes(s->snap, sz);
    fprintf(stderr, "bt3: lab: slot %d saved %s %u (blank %u, fight clock %d:%02d, sequence state %d): state %.2f MB "
                    "(variables %.2f, heap %.2f, scratchpad %.3f, port memory %.2f, stack %.3f) + picture %.2f MB + effects memory "
                    "%.2f MB new; %.2f ms (picture and sound %.2f, state %.2f)\n",
            k + 1, kind == 1 ? "at iteration" : "at a blank's top (outside a Tag Team fight's iterations), iteration", sIter,
            gPortVBlanks, s->clock / 60, s->clock % 60, s->seq,
            (double)(sz[0] + sz[1] + sz[2] + sz[3] + sz[4]) / 1048576.0, (double)sz[0] / 1048576.0, (double)sz[1] / 1048576.0,
            (double)sz[2] / 1048576.0, (double)sz[3] / 1048576.0, (double)sz[4] / 1048576.0, (double)gsBytes / 1048576.0,
            (double)seAdded / 1048576.0, (double)(t2 - t0) / 1e6, (double)(t1 - t0) / 1e6, (double)(t2 - t1) / 1e6);
    if (sMeasure) {
        measure(s, gsBytes);
    }
    if (k < TAS_SLOTS) { /* (part 190: a recording's start says "Recording..."; part 195: the state before a movie, nothing) */
        snprintf(text, sizeof(text), "State saved to slot %d", k + 1);
        say(text);
    }
    if (s->used && k != TAS_BACK_SLOT) { /* (part 195: the state before a movie stays in memory only) */
        file_write(k); /* (part 183) its file, on a thread of its own */
    }
    return s->used ? 1 : 0;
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
    sLoadBlank = gPortVBlanks;
    sLoadReadOnly = Bt3TtRec_TasReplay(); /* (part 188) */
    Port_TasSnapLoad(sSlots[k].snap); /* (does not return: the slot's save returns a second time, after_load) */
}

static void after_load(void) {
    int k = sLoading;
    TasSlot *s;
    Uint64 t1 = SDL_GetTicksNS();
    char text[160];
    sLoading = -1;
    if (k < 0 || k > TAS_BACK_SLOT) { /* (part 190: the recording's start state too; part 195: the state before a movie) */
        return;
    }
    s = &sSlots[k];
    gPortResim = 0;
    /* (part 188) what the game goes by outside its state, as when the slot was saved; not while a replay plays (read
       only: the replay's own setup and rules stay, and the slot's recording begins that replay: Bt3TtRec_TasCheck) */
    if (!sLoadReadOnly && !cfg_put(s)) {
        fprintf(stderr, "bt3: lab: slot %d: its match setup / settings block does not fit this build: not put back\n", k + 1);
    }
    Port_SyncTestForget();
    Gs_SlotBack(s->gs);
    Port_AdxResyncAt(s->adx);
    PortSe_SlotBack(s->se);
    Port_MovieDrop(); /* (part 188: a movie decoder open belongs to the timeline that was left) */
    sKeyBattle = -1;  /* (part 188: the set-up is read again at the next iteration) */
    sIterSeen = s->kind == 1;
    sIterBlank = gPortVBlanks;
    {   /* (part 180, S2) the recorder from the slot: a re-record, or a replay going on from the slot's tick */
        Uint64 t2 = SDL_GetTicksNS();
        int how = 0;
        if (s->recOk && s->kind == 2 && !Bt3TtRec_TasMovieIn(s->rec)) {
            Bt3TtRec_TasLeave(); /* (part 188: a state outside a battle's iterations) */
            how = 3;
        } else if (s->recOk) {
            how = Bt3TtRec_TasLoad(s->rec);
        } else {
            Bt3TtRec_TasLoaded();
        }
        sLastSeq = -1;
        if (s->kind == 1) { /* (part 188: S1's key, no longer a refusal: the set-up put back should give it again) */
            unsigned now = Bt3TtRec_ConfigKey();
            if (now != s->key) {
                fprintf(stderr, "bt3: lab: slot %d: WARNING: the fight's set-up after the load is %08X, the slot's was %08X\n", k + 1, now, s->key);
            }
        }
        fprintf(stderr, "bt3: lab: slot %d loaded at iteration %u (blank %u): back to %s %u (blank %u, fight clock %d:%02d); %.2f ms (state %.2f, "
                        "picture and sound %.2f, movie %.2f)\n",
                k + 1, sLoadIter, sLoadBlank, s->kind == 1 ? "iteration" : "a blank's top, iteration", s->iter, s->blank, s->clock / 60,
                s->clock % 60, ms_since(sLoadT0), (double)(t1 - sLoadT0) / 1e6, (double)(t2 - t1) / 1e6, ms_since(t2));
        if (k == TAS_REC_SLOT) { /* (part 190) a Lab movie's start state: its reads are fed from here */
            feed_begin();
            return;
        }
        if (k == TAS_BACK_SLOT) { /* (part 195) back from a Lab movie (Stop / Back) */
            back_done();
            return;
        }
        if (sRecOn && s->movId == sRecId) { /* (part 190) the recording goes back to this slot's point (act checked it) */
            if (lr_copy(&sRec, &s->mov)) {
                sRecRerec++;
                fprintf(stderr, "bt3: lab: recording rewound to slot %d's point: %u blanks, %llu reads (re-record %u)\n", k + 1,
                        (unsigned)sRec.blanks, (unsigned long long)sRec.reads, sRecRerec);
            }
            snprintf(text, sizeof(text), "State loaded from slot %d   (the recording goes on from there)", k + 1);
        } else if (how == 3) {
            snprintf(text, sizeof(text), "State loaded from slot %d", k + 1);
        } else if (how == 2) {
            snprintf(text, sizeof(text), "State loaded from slot %d   (the replay goes on from there)", k + 1);
        } else if (how == 1) {
            snprintf(text, sizeof(text), "State loaded from slot %d", k + 1);
        } else {
            snprintf(text, sizeof(text), "State loaded from slot %d   (this battle's replay recording is off)", k + 1);
        }
    }
    say(text);
}

/* kind: where the game's thread is (1 a Tag Team fight's iteration top, 2 a blank's top) */
static void act(int what, int k, int kind) {
    char text[128];
    if (play_busy()) { /* (part 195: the tests' schedules too; the keys are refused in PortTas_Event) */
        say("Not while a Lab movie plays");
        return;
    }
    if (what == 1) {
        if (Bt3TtRec_TasReplay()) {
            say("No saving of states while a replay plays");
            return;
        }
        do_save(k, kind);
        return;
    }
    if (sNetSeen) {
        snprintf(text, sizeof(text), "No state in slot %d", k + 1);
        say(text);
        return;
    }
    if (sRecOn && (!sSlots[k].used || sSlots[k].movId != sRecId || what == 3)) {
        /* (part 190) while recording, only a state saved during this recording: its load rewinds the recording to its
           point; any other (an earlier one, a file, another recording's) would leave the movie without the way there */
        snprintf(text, sizeof(text), "Slot %d was not saved during this recording: not loaded", k + 1);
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
    /* (part 188, S3b: no refusal of a slot of a fight set up otherwise or of another screen: its set-up is put back in
       after_load; part 174's "set up otherwise" message is gone) */
    /* (part 180) while a replay plays: only a state whose movie begins this replay (read only); the game's own replay: none */
    if (!Bt3TtRec_TasCheck(sSlots[k].recOk ? sSlots[k].rec : NULL, k + 1, text, sizeof(text))) {
        say(text);
        return;
    }
    do_load(k);
}

/* ---- (part 190) Lab recordings: Start / End recording (the Lab panel), the movie file, the test hook ----
   TAS_SAVESTATES_RECON.md section 14. Start recording (only with the Lab tools on, never online) takes a state at the
   top of the next vertical blank, wherever the game is (the recording's start state: slot TAS_REC_SLOT, written to
   <saves>/lab_movies/.recording_start.bt3s like any slot file); from there every pad read of the game (plat_stub.c
   scePad2Read, offline: keyboard and controllers of the 4 ports, what the game got) is kept, with the reads made before
   each blank's top and every LAB_CHECK_EVERY blanks the state's checksum. A slot saved during the recording keeps the
   recording up to its point; loading it rewinds the recording there (what came after is dropped, re-records + 1); a slot
   not saved during this recording is not loaded while recording. End recording (at a blank's top) writes
   <saves>/lab_movies/movie_<date>_<time>.bt3m on a thread of its own: LabMovieHead, the start state's slot file as it
   is (version 2, deflate inside), and one deflate block of the reads, the blank counts and the checksums.
   Testing (no interface): BT3_LAB_TEST_PLAY=<movie file | last>, BT3_LAB_TEST_PLAY_AT=<n> (default 30): at the n-th
   blank top of the run (blanks run for real) the movie's start state is loaded and its reads are fed to the game in
   place of the pads until its last blank; every blank's read count and every checksum compared, a summary in the log.
   BT3_TAS_TEST_BLANK actions r<slot>@n / e<slot>@n: Start / End recording at live blank n (the slot number unused). */
#define LAB_MOVIE_VERSION 1
typedef struct LabMovieHead {
    char magic[8];            /* "BT3LABM" */
    uint32_t version, headSize;
    char build[64];           /* Bt3TtRec_BuildId: only this build plays it the same */
    uint32_t flags;           /* bit 0: started while a Tag Team fight's iterations ran; bit 1: recorded with a window */
    uint32_t rerecords;       /* loads that rewound the recording */
    uint32_t blanks;          /* its length: vertical blanks after the start state */
    uint32_t readSize;        /* LAB_READ */
    uint64_t reads;           /* pad reads recorded */
    uint32_t ports;           /* bit p: controller port p was read */
    uint32_t checkEvery, checks, startBlank; /* startBlank: the game's blank count at the start */
    uint64_t stateOff, stateSize;            /* the start state: a whole slot file (LabHead version 2) */
    uint64_t dataOff, dataPacked, dataRaw;   /* deflate of: reads (LAB_READ each), blanks (uint32 each), checks (LabCheck each) */
    uint64_t dataHash, stateHash;            /* XXH3 of the data (unpacked) and of the start state's bytes */
    int64_t created;          /* time() */
    uint32_t reserved[8];
    uint64_t headHash;        /* XXH3 of this header with this field 0 */
} LabMovieHead;

typedef struct LabMovieJob {
    LabMovieHead head;
    LabRec rec;
    char state[600], dir[520];
    Uint64 t0;
} LabMovieJob;

static volatile int sRecReq;           /* 1 Start, 2 End (the panel's buttons, the tests), carried out at a blank's top */
static SDL_Thread *sMovieWriter;
static char sLastMovie[640];           /* the last movie written (BT3_LAB_TEST_PLAY=last) */
static volatile int sRecSaved;         /* movies written in this run */

static uint64_t movie_head_hash(const LabMovieHead *h) {
    LabMovieHead c = *h;
    c.headHash = 0;
    return XXH3_64bits(&c, sizeof(c));
}

static void movie_writer_wait(void) {
    if (sMovieWriter != NULL) {
        SDL_WaitThread(sMovieWriter, NULL);
        sMovieWriter = NULL;
    }
}

static int SDLCALL movie_writer(void *user) {
    LabMovieJob *j = user;
    LabMovieHead *h = &j->head;
    long stLen = -1;
    unsigned char *st = read_whole(j->state, &stLen), *raw = NULL;
    void *packed = NULL;
    size_t rawLen, packedLen = 0, nr = j->rec.reads * LAB_READ, nb = j->rec.blanks * sizeof(uint32_t), nc = j->rec.checks * sizeof(LabCheck);
    char path[700], tmp[720], name[80];
    FILE *fp = NULL;
    int ok = 0, n;
    struct tm *tm;
    time_t now = time(NULL);
    if (st == NULL || stLen < (long)sizeof(LabHead) || memcmp(st, "BT3LABS", 8) != 0) {
        fprintf(stderr, "bt3: lab: the recording's start state %s cannot be read: the movie is not written\n", j->state);
        goto out;
    }
    rawLen = nr + nb + nc;
    raw = malloc(rawLen ? rawLen : 1);
    if (raw == NULL) {
        goto out;
    }
    if (nr) {
        memcpy(raw, j->rec.read, nr);
    }
    if (nb) {
        memcpy(raw + nr, j->rec.blank, nb);
    }
    if (nc) {
        memcpy(raw + nr + nb, j->rec.check, nc);
    }
    packed = tdefl_compress_mem_to_heap(raw, rawLen, &packedLen, 128); /* (level 6's probes; on this thread) */
    if (packed == NULL && rawLen != 0) {
        goto out;
    }
    h->stateOff = sizeof(LabMovieHead);
    h->stateSize = (uint64_t)stLen;
    h->stateHash = XXH3_64bits(st, (size_t)stLen);
    h->dataOff = h->stateOff + h->stateSize;
    h->dataPacked = packedLen;
    h->dataRaw = rawLen;
    h->dataHash = XXH3_64bits(raw, rawLen);
    h->created = (int64_t)now;
    h->headHash = movie_head_hash(h);
    tm = localtime(&now);
    snprintf(name, sizeof(name), "movie_%04d%02d%02d_%02d%02d%02d", tm ? tm->tm_year + 1900 : 0, tm ? tm->tm_mon + 1 : 0, tm ? tm->tm_mday : 0,
             tm ? tm->tm_hour : 0, tm ? tm->tm_min : 0, tm ? tm->tm_sec : 0);
    snprintf(path, sizeof(path), "%s/%s.bt3m", j->dir, name);
    for (n = 2; (fp = fopen(path, "rb")) != NULL && n < 1000; n++) { /* (a name not taken) */
        fclose(fp);
        snprintf(path, sizeof(path), "%s/%s_%d.bt3m", j->dir, name, n);
    }
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    fp = fopen(tmp, "wb");
    if (fp == NULL) {
        goto out;
    }
    ok = fwrite(h, sizeof(*h), 1, fp) == 1 && fwrite(st, 1, (size_t)stLen, fp) == (size_t)stLen &&
         (packedLen == 0 || fwrite(packed, 1, packedLen, fp) == packedLen);
    ok = fclose(fp) == 0 && ok;
    if (ok) {
        remove(path);
        ok = rename(tmp, path) == 0;
    }
    if (!ok) {
        remove(tmp);
    }
out:
    if (ok) {
        char text[200];
        const char *base = strrchr(path, '/');
        unsigned sec = h->blanks / 60;
        remove(j->state); /* (the movie holds it now) */
        SDL_strlcpy(sLastMovie, path, sizeof(sLastMovie));
        sRecSaved++;
        fprintf(stderr, "bt3: lab: recording written: %s: %u blanks (%u:%02u), %llu pad reads, %u checksums, %u re-records; "
                        "start state %.2f MB, input %.1f KB -> %.1f KB; file %.2f MB; %.0f ms after End\n",
                path, h->blanks, sec / 60, sec % 60, (unsigned long long)h->reads, h->checks, h->rerecords, (double)stLen / 1048576.0,
                (double)rawLen / 1024.0, (double)packedLen / 1024.0, (double)(sizeof(*h) + (size_t)stLen + packedLen) / 1048576.0, ms_since(j->t0));
        snprintf(text, sizeof(text), "Recording saved: lab_movies/%s   (%u:%02u, %u re-record%s)", base != NULL ? base + 1 : path, sec / 60, sec % 60,
                 h->rerecords, h->rerecords == 1 ? "" : "s");
        say(text);
    } else {
        fprintf(stderr, "bt3: lab: the recording could not be written to %s\n", j->dir);
        say("The recording could not be saved");
    }
    free(st);
    free(raw);
    free(packed);
    lr_free(&j->rec);
    free(j);
    return ok;
}

static void check_take(LabCheck *c, uint32_t blank) {
    c->blank = blank;
    c->zero = 0;
    c->hash = Port_StateHash();
    c->fight = Port_FightHash();
}

/* Start recording (the game's thread, at a blank's top) */
static void rec_start(void) {
    static uint64_t serial;
    int r;
    if (sRecOn) {
        say("Already recording");
        return;
    }
    if (play_busy()) { /* (part 195) */
        say("Not while a Lab movie plays");
        return;
    }
    if (PortTas_NetEver()) {
        say("No recording once online play has been on");
        return;
    }
    if (Bt3TtRec_TasReplay()) {
        say("No recording while a replay plays");
        return;
    }
    movie_writer_wait(); /* (the movie before still reads the start state's file) */
    r = do_save(TAS_REC_SLOT, 2);
    if (r != 1) {
        return; /* (refused, said; or 2: the start state was loaded and the game goes on from it: after_load) */
    }
    lr_free(&sRec);
    sRecId = ((uint64_t)SDL_GetPerformanceCounter() << 8) ^ (uint64_t)time(NULL) ^ ++serial;
    if (sRecId == 0) {
        sRecId = 1;
    }
    sRecRerec = 0;
    sRecPorts = 0;
    sRecStartBlank = gPortVBlanks;
    sRecFlags = (sIterSeen && gPortVBlanks - sIterBlank <= 4u ? 1u : 0u) | (GsGpu_Enabled() ? 2u : 0u);
    sRecT0 = SDL_GetTicksNS();
    sRecOn = 1;
    {
        int ok = 1;
        sRec.check = grow(sRec.check, &sRec.checkCap, 1, sizeof(LabCheck), &ok);
        if (ok) {
            check_take(&sRec.check[0], 0);
            sRec.checks = 1;
        }
    }
    fprintf(stderr, "bt3: lab: recording started at blank %u (start state in slot file %d's place)\n", gPortVBlanks, TAS_REC_SLOT + 1);
    say("Recording...");
}

static void rec_drop(const char *why) {
    if (!sRecOn) {
        return;
    }
    sRecOn = 0;
    fprintf(stderr, "bt3: lab: recording dropped (%s): %u blanks\n", why, (unsigned)sRec.blanks);
    lr_free(&sRec);
}

/* End recording (the game's thread, at a blank's top): the movie is written on a thread of its own */
static void rec_end(void) {
    LabMovieJob *j;
    if (!sRecOn) {
        say("Not recording");
        return;
    }
    j = calloc(1, sizeof(*j));
    if (j == NULL) {
        say("No memory to save the recording");
        return;
    }
    sRecOn = 0;
    j->rec = sRec;
    memset(&sRec, 0, sizeof(sRec));
    j->t0 = SDL_GetTicksNS();
    memcpy(j->head.magic, "BT3LABM", 8);
    j->head.version = LAB_MOVIE_VERSION;
    j->head.headSize = sizeof(LabMovieHead);
    SDL_strlcpy(j->head.build, Bt3TtRec_BuildId(), sizeof(j->head.build));
    j->head.flags = sRecFlags;
    j->head.rerecords = sRecRerec;
    j->head.blanks = (uint32_t)j->rec.blanks;
    j->head.readSize = LAB_READ;
    j->head.reads = j->rec.reads;
    j->head.ports = sRecPorts;
    j->head.checkEvery = LAB_CHECK_EVERY;
    j->head.checks = (uint32_t)j->rec.checks;
    j->head.startBlank = sRecStartBlank;
    slot_path(TAS_REC_SLOT, j->state, sizeof(j->state));
    snprintf(j->dir, sizeof(j->dir), "%s/lab_movies", saves_root());
    SDL_CreateDirectory(j->dir);
    writer_wait(TAS_REC_SLOT); /* (the start state's file: long written by now) */
    fprintf(stderr, "bt3: lab: recording ended at blank %u: %u blanks, %llu reads, %u re-records (%.1f s of wall clock)\n", gPortVBlanks,
            j->head.blanks, (unsigned long long)j->head.reads, j->head.rerecords, ms_since(sRecT0) / 1000.0);
    {
        static int exitHook;
        if (!exitHook) {
            exitHook = 1;
            atexit(movie_writer_wait);
        }
    }
    movie_writer_wait();
    sMovieWriter = SDL_CreateThread(movie_writer, "lab_movie", j);
    if (sMovieWriter == NULL) {
        movie_writer(j);
    }
}

/* the top of each blank while recording */
static void rec_blank(void) {
    int ok = 1;
    if (Port_NetActive() || Port_NetSession()) {
        rec_drop("online play began");
        say("The recording was dropped: online play began");
        return;
    }
    sRec.blank = grow(sRec.blank, &sRec.blankCap, sRec.blanks + 1, sizeof(uint32_t), &ok);
    if (!ok) {
        rec_drop("no memory");
        say("The recording was dropped: no memory");
        return;
    }
    sRec.blank[sRec.blanks++] = (uint32_t)sRec.reads;
    if (sRec.blanks % LAB_CHECK_EVERY == 0) {
        sRec.check = grow(sRec.check, &sRec.checkCap, sRec.checks + 1, sizeof(LabCheck), &ok);
        if (ok) {
            check_take(&sRec.check[sRec.checks], (uint32_t)sRec.blanks);
            sRec.checks++;
        }
    }
}

/* ---- feeding a movie's reads to the game (part 190's test hook; part 195: the Lab panel's Open movie > Play) ----
   (part 195, TAS_SAVESTATES_RECON.md "Parte 195") Playing a Lab movie: at the top of a vertical blank, wherever the game
   is, the movie file is checked (build, checksums), the state of this moment is kept in TAS_BACK_SLOT (memory only), the
   movie's start state is loaded and from there every pad read of the game is the recorded one (no local controller or
   key reaches the game: PortTas_PadHook replaces each read; F5 / F7, Start / End recording and the panel's Lab tools /
   Play are refused while it plays). The line at the bottom of the picture (gs/ui.cpp, drawn as the replay viewer's):
   the time played / the movie's length, its re-records, "SELECT: hide" (the LIVE SELECT of controller 1 / its key,
   read before the read is replaced: it hides / shows the line, for the rest of the run, never saved); a red line once
   the movie went out of sync (shown when the line is hidden too). Out of sync = a checksum of the fight's values
   differs, the game read the pads another number of times in a blank or of another port, or (only when the movie was
   recorded AND is played without a window) the whole state's checksum differs (recon 14.5: with a window that one
   differs between two runs of the same input). It goes on after that (only the red line). While it plays the settings
   the game stores are kept as overrides (plat_settings.c Port_SettingsLabHold): the player's settings file is not
   written with the movie's choices. At the movie's last blank the feeding stops, the controls are the player's again and
   the game goes on live from there ("Movie ended"); the panel's Back (or Stop while it plays) loads TAS_BACK_SLOT: the
   screen, the match setup, the rule variables and the settings' overrides of before the movie come back. */
static volatile int sFeedOn;
static int sFeedPending;
static LabRec sFeed;
static volatile size_t sFeedBlank;
static size_t sFeedPos, sFeedCheck;
static unsigned sFeedCountBad, sFeedSockBad, sFeedChecksOk, sFeedChecksBad, sFeedOut, sFeedFightOk, sFeedFightBad;
static unsigned sFeedFlags;              /* (part 195) the movie's flags (bit 1: recorded with a window) */
static volatile unsigned sFeedRerec;     /* (part 195) its re-records (the line) */
static volatile int sFeedOosAt = -1;     /* (part 195) the blank after the start where it first went out of sync, -1 not */
static volatile int sPlayReq;            /* (part 195) the panel's: 1 play sPlayPath, 2 stop / back; at the next blank's top */
static char sPlayPath[640], sPlayName[160];
static SDL_SpinLock sPlayLock;           /* (part 195) sPlayPath / sPlayName (the window's thread writes them) */
static volatile int sPlayHide;           /* (part 195) the live SELECT hid the line (for the rest of the run) */
static int sPlaySelect;                  /* (part 195) the live SELECT was down at the last read of port 0 */
static volatile int sBackHeld;           /* (part 195) TAS_BACK_SLOT holds the state from before the movie */
static volatile int sPlayEnded;          /* (part 195) the movie ended and the game goes on live (Back still possible) */

static int play_busy(void) {
    return sFeedOn || sFeedPending || sPlayReq == 1;
}

/* (part 209: TAS_SAVESTATES_RECON.md "Parte 209") 1 while a Lab movie plays (or is about to): the settings window's
   settings that can change what the game computes or reads are read-only then (gs/ui.cpp), and every other way to
   change them says "Not while a Lab movie plays". A movie only plays with the Lab tools on and offline, so with the
   Lab tools off, or online, this is always 0 and nothing changes. Any thread. */
int PortTas_SettingsLocked(void) {
    return play_busy();
}

/* (part 209) The settings that can change the game's simulation or what it reads (the classification of the doc's
   table, for the test hook below; gs/ui.cpp greys the same ones). Presentation (picture, sound, interface, the pace)
   is not in it. "unlock" = Cheats > Unlock everything. */
int PortTas_SettingIsSim(const char *n) {
    static const char *const kNames[] = {"tech_zcounter2", "tech_bombardment", "save_quick", "net_dnb_menu", "clash_square",
                                         "clash_square_x", "aspect_milli", "unlock"};
    size_t k;
    for (k = 0; k < sizeof(kNames) / sizeof(kNames[0]); k++) {
        if (strcmp(n, kNames[k]) == 0) {
            return 1;
        }
    }
    /* the Tag Team test controllers; the four players' bindings, controller, deadzones (F1 > Controls) */
    return strncmp(n, "test_pad_actor", 14) == 0 || strncmp(n, "key_p", 5) == 0 || strncmp(n, "pad_p", 5) == 0 ||
           strncmp(n, "padslot_p", 9) == 0 || strncmp(n, "deadzone_p", 10) == 0;
}

static void feed_oos(void) {
    if (sFeedOosAt < 0) {
        sFeedOosAt = (int)sFeedBlank;
        fprintf(stderr, "bt3: lab: movie: OUT OF SYNC from blank %u after the start (game blank %u)\n", (unsigned)sFeedBlank, gPortVBlanks);
    }
}

static void feed_check(void) {
    while (sFeedCheck < sFeed.checks && sFeed.check[sFeedCheck].blank <= sFeedBlank) {
        const LabCheck *c = &sFeed.check[sFeedCheck++];
        if (c->blank == sFeedBlank) {
            LabCheck now;
            check_take(&now, c->blank);
            if (now.hash == c->hash) {
                sFeedChecksOk++;
            } else {
                if (sFeedChecksBad++ == 0) {
                    fprintf(stderr, "bt3: lab: movie: the state's checksum differs first at blank %u after the start (game blank %u): "
                                    "%016llx, recorded %016llx\n", c->blank, gPortVBlanks, (unsigned long long)now.hash, (unsigned long long)c->hash);
                }
                if ((sFeedFlags & 2u) == 0 && !GsGpu_Enabled()) { /* (part 195: only without a window on both sides, 14.5) */
                    feed_oos();
                }
            }
            if (now.fight == c->fight) {
                sFeedFightOk++;
            } else {
                if (sFeedFightBad++ == 0) {
                    fprintf(stderr, "bt3: lab: movie: the fight's values differ first at blank %u after the start (game blank %u): "
                                    "%016llx, recorded %016llx\n", c->blank, gPortVBlanks, (unsigned long long)now.fight, (unsigned long long)c->fight);
                }
                feed_oos();
            }
        }
    }
}

static void feed_begin(void) {
    if (!sFeedPending) {
        return;
    }
    sFeedPending = 0;
    sFeedOn = 1;
    sFeedPos = sFeedBlank = sFeedCheck = 0;
    sFeedCountBad = sFeedSockBad = sFeedChecksOk = sFeedChecksBad = sFeedOut = sFeedFightOk = sFeedFightBad = 0;
    sFeedOosAt = -1; /* (part 195) */
    sPlaySelect = 1; /* (a SELECT held from before does not hide the line: only a new press) */
    fprintf(stderr, "bt3: lab: movie: start state loaded at game blank %u; feeding %u blanks, %llu reads\n", gPortVBlanks,
            (unsigned)sFeed.blanks, (unsigned long long)sFeed.reads);
    feed_check(); /* (the start's own checksum) */
}

static void feed_read(int socket, unsigned char *data) {
    const unsigned char *p;
    if (sFeedPos >= sFeed.reads) {
        if (sFeedOut++ == 0) {
            fprintf(stderr, "bt3: lab: movie: the game read more than recorded (read %llu, blank %u after the start)\n",
                    (unsigned long long)sFeedPos, (unsigned)sFeedBlank);
        }
        feed_oos();
        { /* (part 195: no local controller reaches the game while the movie plays: the pad left alone) */
            int i;
            data[0] = 0xFF;
            data[1] = 0xFF;
            for (i = 2; i < 6; i++) {
                data[i] = 0x80;
            }
            memset(data + 6, 0, 12);
        }
        return;
    }
    p = sFeed.read + sFeedPos * LAB_READ;
    if (p[0] != (unsigned char)socket) {
        if (sFeedSockBad++ == 0) {
            fprintf(stderr, "bt3: lab: movie: read %llu is of port %d, recorded of port %d (blank %u after the start)\n",
                    (unsigned long long)sFeedPos, socket, p[0], (unsigned)sFeedBlank);
        }
        feed_oos();
    }
    memcpy(data, p + 1, 18);
    sFeedPos++;
}

static void play_end(void);

static void feed_blank(void) {
    sFeedBlank++;
    if (sFeedBlank <= sFeed.blanks && sFeed.blank[sFeedBlank - 1] != sFeedPos) {
        if (sFeedCountBad++ == 0) {
            fprintf(stderr, "bt3: lab: movie: before blank %u after the start the game made %llu reads, the movie %u\n", (unsigned)sFeedBlank,
                    (unsigned long long)sFeedPos, sFeed.blank[sFeedBlank - 1]);
        }
        feed_oos();
    }
    feed_check();
    if (sFeedBlank >= sFeed.blanks) {
        int reads = sFeedCountBad == 0 && sFeedSockBad == 0 && sFeedOut == 0 && sFeedPos == sFeed.reads;
        fprintf(stderr, "bt3: lab: movie played to its end (game blank %u): %u blanks, %llu of %llu reads, state checksums %u of %u identical, "
                        "fight values %u of %u identical, %u blanks with another read count, %u reads of another port: %s\n",
                gPortVBlanks, (unsigned)sFeedBlank, (unsigned long long)sFeedPos, (unsigned long long)sFeed.reads, sFeedChecksOk,
                (unsigned)sFeed.checks, sFeedFightOk, (unsigned)sFeed.checks, sFeedCountBad, sFeedSockBad,
                reads && sFeedChecksBad == 0 && sFeedFightBad == 0 ? "PLAYED THE SAME"
                : reads && sFeedFightBad == 0 ? "THE SAME FIGHT VALUES (the whole state's checksum differs)" : "DIFFERENT");
        sFeedOn = 0;
        play_end(); /* (part 195) */
    }
}

/* Reads a movie file: its start state into TAS_REC_SLOT and its reads into sFeed. 1 ready; 0 refused (logged; (part
   195) the line to show in why). */
#define LAB_MOVIE_OTHER "This Lab movie was recorded with another version of the game: it would not play the same. Not played"
#define LAB_MOVIE_DAMAGED "The Lab movie file is damaged: not played"
static int movie_load(const char *path, char *why, int whySize) {
    long len = -1;
    unsigned char *data = read_whole(path, &len), *raw = NULL;
    LabMovieHead h;
    size_t rawLen = 0, nr, nb, nc;
    char text[160];
    int ok = 0;
    snprintf(why, (size_t)whySize, "%s", LAB_MOVIE_DAMAGED);
    if (data == NULL || len < (long)sizeof(h)) {
        fprintf(stderr, "bt3: lab: movie %s cannot be read\n", path);
        snprintf(why, (size_t)whySize, "The Lab movie file cannot be read: not played");
        goto out;
    }
    memcpy(&h, data, sizeof(h));
    if (memcmp(h.magic, "BT3LABM", 8) == 0 && h.version != LAB_MOVIE_VERSION) { /* (part 195: a later format) */
        fprintf(stderr, "bt3: lab: movie %s is of format %u, this build plays format %d: refused\n", path, (unsigned)h.version, LAB_MOVIE_VERSION);
        snprintf(why, (size_t)whySize, "%s", LAB_MOVIE_OTHER);
        goto out;
    }
    if (memcmp(h.magic, "BT3LABM", 8) == 0 && h.headSize == sizeof(h) && strncmp(h.build, Bt3TtRec_BuildId(), sizeof(h.build)) != 0) {
        /* (part 195: the build first, so that a movie of another build is told as such) */
        fprintf(stderr, "bt3: lab: movie %s was recorded by another build (\"%.64s\"): refused\n", path, h.build);
        snprintf(why, (size_t)whySize, "%s", LAB_MOVIE_OTHER);
        goto out;
    }
    if (memcmp(h.magic, "BT3LABM", 8) != 0 || h.headSize != sizeof(h) || movie_head_hash(&h) != h.headHash ||
        h.readSize != LAB_READ || h.stateOff != sizeof(h) || h.dataOff != h.stateOff + h.stateSize || (uint64_t)len != h.dataOff + h.dataPacked) {
        fprintf(stderr, "bt3: lab: movie %s: not a Lab movie of version %d, or its header does not hold together\n", path, LAB_MOVIE_VERSION);
        goto out;
    }
    nr = (size_t)h.reads * LAB_READ;
    nb = (size_t)h.blanks * sizeof(uint32_t);
    nc = (size_t)h.checks * sizeof(LabCheck);
    if (XXH3_64bits(data + h.stateOff, (size_t)h.stateSize) != h.stateHash) {
        fprintf(stderr, "bt3: lab: movie %s: its start state is damaged\n", path);
        goto out;
    }
    if (h.dataPacked != 0) {
        raw = tinfl_decompress_mem_to_heap(data + h.dataOff, (size_t)h.dataPacked, &rawLen, 0);
    }
    if (rawLen != h.dataRaw || rawLen != nr + nb + nc || XXH3_64bits(raw, rawLen) != h.dataHash) {
        fprintf(stderr, "bt3: lab: movie %s: its input is damaged\n", path);
        goto out;
    }
    {
        LabRec r;
        r.read = raw;
        r.reads = (size_t)h.reads;
        r.blank = (uint32_t *)(void *)(raw + nr); /* (copied below: aligned buffers of their own) */
        r.blanks = h.blanks;
        r.check = (LabCheck *)(void *)(raw + nr + nb);
        r.checks = h.checks;
        {
            uint32_t *b = malloc(nb ? nb : 4);
            LabCheck *c = malloc(nc ? nc : sizeof(LabCheck));
            if (b == NULL || c == NULL) {
                free(b);
                free(c);
                goto out;
            }
            if (nb) {
                memcpy(b, raw + nr, nb);
            }
            if (nc) {
                memcpy(c, raw + nr + nb, nc);
            }
            r.blank = b;
            r.check = c;
            ok = lr_copy(&sFeed, &r);
            free(b);
            free(c);
        }
    }
    if (!ok) {
        goto out;
    }
    writer_wait(TAS_REC_SLOT);
    ok = slot_import(TAS_REC_SLOT, data + h.stateOff, (long)h.stateSize, path, text, (int)sizeof(text));
    if (!ok) {
        fprintf(stderr, "bt3: lab: movie %s: its start state is refused: %s\n", path, text);
        snprintf(why, (size_t)whySize, "%s", strstr(text, "another version") != NULL ? LAB_MOVIE_OTHER
                                             : strstr(text, "other addresses") != NULL ? "This Lab movie was recorded with the game's memory at other addresses: not played"
                                             : strstr(text, "No memory") != NULL ? "No memory to play the Lab movie"
                                             : LAB_MOVIE_DAMAGED);
        goto out;
    }
    sFeedFlags = h.flags;
    sFeedRerec = h.rerecords;
    fprintf(stderr, "bt3: lab: movie %s read: %u blanks, %llu reads, %u checksums, %u re-records, started at game blank %u\n", path,
            h.blanks, (unsigned long long)h.reads, h.checks, h.rerecords, h.startBlank);
out:
    free(raw);
    free(data);
    return ok;
}

/* (part 195) Play a Lab movie (the game's thread, at a blank's top; the Lab tools on, offline). Refused with the line
   (nothing changed) while recording, while a replay plays, for a file of another build / damaged. Else the state of
   this moment goes to TAS_BACK_SLOT and the movie's start state is loaded (does not return then). */
extern void Port_SettingsLabHold(int on), Port_SettingsLabBack(void); /* plat_settings.c */
void PortTas_MovieCancel(void);
static void play_start(const char *path) {
    char why[200];
    int r;
    if (!PortTas_On() || PortTas_NetEver()) {
        say("Turn Lab tools on to play a Lab movie");
        return;
    }
    if (sRecOn) {
        say("End the recording first: no Lab movie plays while recording");
        return;
    }
    if (play_busy()) {
        say("A Lab movie plays already");
        return;
    }
    if (Bt3TtRec_TasReplay()) {
        say("No Lab movie while a replay plays");
        return;
    }
    if (!movie_load(path, why, (int)sizeof(why))) {
        say(why);
        return;
    }
    PortTas_MovieCancel(); /* (an old movie chosen for the Data Center's list is not played over it) */
    sPlayEnded = 0;
    r = do_save(TAS_BACK_SLOT, 2);
    if (r == 2) {
        return; /* (back from the movie: TAS_BACK_SLOT was loaded, after_load / back_done did the rest) */
    }
    if (r != 1) {
        sBackHeld = 0;
        say("The game's state could not be kept: the Lab movie is not played");
        return;
    }
    sBackHeld = 1;
    Port_SettingsLabHold(1); /* (the overrides of now kept; the settings the game stores while it plays: overrides) */
    fprintf(stderr, "bt3: lab: playing the Lab movie %s (the state of before kept for Stop / Back)\n", path);
    sFeedPending = 1;
    do_load(TAS_REC_SLOT); /* (does not return: the start state's save returns again, after_load, feed_begin) */
}

/* (part 195) the movie's last blank: the controls are the player's again, the game goes on live from there */
static void play_end(void) {
    char text[160];
    Port_SettingsLabHold(0); /* (from here on the settings work as after any Lab load: overrides until stored again) */
    sPlayEnded = sBackHeld;
    if (sFeedOosAt >= 0) {
        unsigned s = (unsigned)sFeedOosAt / 60;
        snprintf(text, sizeof(text), "Movie ended (out of sync from %u:%02u): the controls are yours", s / 60, s % 60);
    } else {
        snprintf(text, sizeof(text), "Movie ended: the controls are yours   (Lab panel: Back goes to where you were)");
    }
    say(text);
}

/* (part 195) Stop (while it plays) / Back (after its end): TAS_BACK_SLOT is loaded (does not return) */
static void play_back(void) {
    if (!sBackHeld) {
        return;
    }
    if (sRecOn) {
        say("Not while recording");
        return;
    }
    if (Bt3TtRec_TasReplay()) {
        say("Not while a replay plays");
        return;
    }
    if (sFeedOn) {
        fprintf(stderr, "bt3: lab: movie stopped at blank %u of %u (game blank %u)\n", (unsigned)sFeedBlank, (unsigned)sFeed.blanks, gPortVBlanks);
    }
    sFeedOn = 0;
    sFeedPending = 0;
    do_load(TAS_BACK_SLOT);
}

/* (part 195) after_load of TAS_BACK_SLOT: the settings' overrides of before the movie, exactly (cfg_put put back the
   match setup and the rule variables) */
static void back_done(void) {
    Port_SettingsLabBack();
    sBackHeld = 0;
    sPlayEnded = 0;
    sFeedOn = 0;
    fprintf(stderr, "bt3: lab: back to the state of before the Lab movie (game blank %u)\n", gPortVBlanks);
    say("Back to where you were before the movie");
}

/* BT3_LAB_TEST_PLAY (testing): at the blank top chosen, the movie's start state is loaded and its reads fed, as the
   panel's Play does (part 195: the same play_start). BT3_LAB_TEST_STOP_AT=<n> (part 195): at the n-th blank top of the
   run, the panel's Stop / Back. Both counted from the first blank top, blanks run for real. */
static void test_play(void) {
    static int state = -1;
    static unsigned at, stopAt, live;
    char path[640];
    if (state < 0) {
        const char *p = getenv("BT3_LAB_TEST_PLAY"), *a = getenv("BT3_LAB_TEST_PLAY_AT"), *s = getenv("BT3_LAB_TEST_STOP_AT");
        state = p != NULL && p[0] != '\0' ? 1 : 0;
        at = a != NULL && atoi(a) > 0 ? (unsigned)atoi(a) : 30;
        stopAt = s != NULL && atoi(s) > 0 ? (unsigned)atoi(s) : 0;
    }
    if (state == 0 && stopAt == 0) {
        return;
    }
    live++;
    if (stopAt != 0 && live == stopAt) {
        fprintf(stderr, "bt3: lab: BT3_LAB_TEST_STOP_AT: Stop / Back at live blank %u\n", live);
        play_back();
        return;
    }
    if (state != 1 || live != at) {
        return;
    }
    state = 2;
    SDL_strlcpy(path, getenv("BT3_LAB_TEST_PLAY"), sizeof(path));
    if (strcmp(path, "last") == 0) {
        movie_writer_wait();
        SDL_strlcpy(path, sLastMovie, sizeof(path));
    }
    if (sRecOn) {
        rec_drop("a movie is played (test)");
    }
    play_start(path);
}

/* ---- (part 202) Macros: a "combined button" (TAS_SAVESTATES_RECON.md section 17, "Macros / parte 202") ----
   The Lab panel's tab Macros: up to LAB_MACROS macros, each a TRIGGER (a key of the keyboard, or a button / trigger of
   controller 1's controller) and two or more of the game's pad buttons (the d-pad, Square / Triangle / Circle / Cross,
   L1 / L2 / L3, R1 / R2 / R3, START, SELECT). While the trigger is held, every read of controller port 1 (socket 0) the
   game makes gets the macro's buttons pressed too (OR with what the player presses): in plat_stub.c scePad2Read, offline,
   through PortTas_PadHook, BEFORE a Lab recording keeps the read; the Tag Team recorder takes the fighters' input from
   what the game read. So a Lab movie and a Tag Team replay hold the final buttons and play back the same without the
   macro. A controller trigger is swallowed while its macro acts (the game's buttons it stands for in F1 > Controls are
   taken off that read; the macro's own buttons are then added, so a macro may name the trigger's button itself), unless
   the macro's "Also keeps its function" is on. A key trigger has no function in the game (a controller's key is refused
   as a trigger), so it only adds. Not a sequence, not a turbo: the same buttons on every read while it is held.
   Doubly kept away from online play (the only part of the input the deterministic simulation cannot tell from a
   person's): (1) online the game's reads never come here (scePad2Read takes the session's input instead); (2) here
   nothing is applied unless the Lab tools are on (PortTas_On) and no session, match, lobby or session of 4 copies is on
   or has been on in this program (macro_block). Also nothing while a Lab movie plays (play_busy: the reads are the
   movie's), while a replay plays (the Tag Team viewer / Data Center, or the game's own), while the Lab panel takes a key
   or a button, or while the settings window / a binding / the chat / a keypad of Tenkaichi Budokai Online has the
   input. With the Lab tools off nothing at all is read or changed (macro_apply returns first).
   Settings (written only when the player changes one, plat_settings.c): lab_macro_<n>_on (0 / 1), lab_macro_<n>_trigger
   (an SDL scancode, or LAB_MACRO_PAD + a controller source: an SDL_GamepadButton, PORT_PAD_LT / PORT_PAD_RT; 0 none),
   lab_macro_<n>_buttons (the game's pad bits, include/sys/pad.h's low 16), lab_macro_<n>_keep (0 / 1), n = 1..4.
   Testing: BT3_LAB_TEST_MACRO (macros_test, below), BT3_LAB_TEST_KEYS holds (key_test). */
#define LAB_MACROS 4
#define LAB_MACRO_PAD 10000
static volatile int sMacroOn[LAB_MACROS], sMacroTrig[LAB_MACROS], sMacroBtn[LAB_MACROS], sMacroKeep[LAB_MACROS];
static volatile int sMacroUsed[LAB_MACROS];  /* the macro acted at the game's last read of port 1 (the panel's "in use") */
static volatile int sMacroReady;             /* macros on with a trigger and two buttons or more */
static int sMacroSeen[LAB_MACROS];           /* (logs) 0 idle, 1 acting, 2 held but blocked */
static int sMacroLog = -1;                   /* (logs) BT3_TAS_VERBOSE or a test hook */
static unsigned long sMacroReads[LAB_MACROS];
static const struct { const char *name, *label; unsigned bit; } kMacroButtons[16] = {
    {"up", "Up", 0x0010}, {"down", "Down", 0x0040}, {"left", "Left", 0x0080}, {"right", "Right", 0x0020},
    {"square", "Square", 0x8000}, {"triangle", "Triangle", 0x1000}, {"circle", "Circle", 0x2000}, {"cross", "Cross", 0x4000},
    {"l1", "L1", 0x0400}, {"l2", "L2", 0x0100}, {"l3", "L3", 0x0002}, {"start", "Start", 0x0008},
    {"r1", "R1", 0x0800}, {"r2", "R2", 0x0200}, {"r3", "R3", 0x0004}, {"select", "Select", 0x0001},
};
static const char *const kMacroField[4] = {"on", "trigger", "buttons", "keep"};
extern int gPortOverlayOpen, gPortInputCapture, gPortChatTyping, gPortTboTyping, gPortLabTyping, gPortLabPadCapture;
extern int Port_NetMeshCopies(void), Lobby_Active(void);
extern long Port_PadPlayPos(void);
static int test_held(int v); /* (key_test's holds) */

static int bits16(unsigned v) {
    int n = 0;
    for (v &= 0xFFFFu; v != 0; v &= v - 1) {
        n++;
    }
    return n;
}

static int macro_trig_ok(int v) {
    return (v > SDL_SCANCODE_UNKNOWN && v < SDL_SCANCODE_COUNT) || (v >= LAB_MACRO_PAD && PortInput_PadHeldBit(v - LAB_MACRO_PAD) != 0);
}

static int macro_ready(int i) {
    return sMacroOn[i] && macro_trig_ok(sMacroTrig[i]) && bits16((unsigned)sMacroBtn[i]) >= 2;
}

static void macros_count(void) {
    int i, n = 0;
    for (i = 0; i < LAB_MACROS; i++) {
        n += macro_ready(i);
    }
    sMacroReady = n;
}

static int macro_of_key(int sc) {
    int i;
    for (i = 0; i < LAB_MACROS; i++) {
        if (sc > SDL_SCANCODE_UNKNOWN && sMacroTrig[i] == sc) {
            return i;
        }
    }
    return -1;
}

static void macro_name(int i, int f, char *out, size_t size) {
    snprintf(out, size, "lab_macro_%d_%s", i + 1, kMacroField[f]);
}

static void macros_load(void) {
    char name[32];
    int i, v;
    for (i = 0; i < LAB_MACROS; i++) {
        macro_name(i, 0, name, sizeof(name));
        sMacroOn[i] = Port_Setting(name, 0) != 0;
        macro_name(i, 1, name, sizeof(name));
        v = Port_Setting(name, 0);
        sMacroTrig[i] = macro_trig_ok(v) ? v : 0;
        macro_name(i, 2, name, sizeof(name));
        sMacroBtn[i] = Port_Setting(name, 0) & 0xFFFF;
        macro_name(i, 3, name, sizeof(name));
        sMacroKeep[i] = Port_Setting(name, 0) != 0;
    }
    macros_count();
    if (sOn > 0 && sMacroReady > 0) {
        fprintf(stderr, "bt3: lab: %d macro%s set (Macros tab)\n", sMacroReady, sMacroReady == 1 ? "" : "s");
    }
}

/* A controller source's name, as F1 > Controls shows it (ui.cpp pad_source_name) */
static const char *pad_src_name(int src) {
    static const char *const names[] = {"A / Cross", "B / Circle", "X / Square", "Y / Triangle", "Back / Select", "Guide", "Start",
                                        "Left stick click", "Right stick click", "Left shoulder", "Right shoulder", "D-pad up",
                                        "D-pad down", "D-pad left", "D-pad right", "Misc 1", "Right paddle 1", "Left paddle 1",
                                        "Right paddle 2", "Left paddle 2", "Touchpad"};
    if (src == PORT_PAD_LT) {
        return "Left trigger";
    }
    if (src == PORT_PAD_RT) {
        return "Right trigger";
    }
    return src >= 0 && src < (int)(sizeof(names) / sizeof(names[0])) ? names[src] : "a button";
}

/* A trigger's name for the panel ("Key Q", "Controller 1: Left shoulder"; "none"). Any thread. */
void PortTas_MacroTrigName(int v, char *out, int size) {
    if (!macro_trig_ok(v)) {
        SDL_strlcpy(out, "none", (size_t)size);
    } else if (v >= LAB_MACRO_PAD) {
        snprintf(out, (size_t)size, "Controller 1: %s", pad_src_name(v - LAB_MACRO_PAD));
    } else {
        const char *n = SDL_GetScancodeName((SDL_Scancode)v);
        snprintf(out, (size_t)size, "Key %s", n != NULL && n[0] != '\0' ? n : "?");
    }
}

/* A macro's buttons for the panel ("Up + Square"; "none"). */
void PortTas_MacroButtonsName(int mask, char *out, int size) {
    int k, n = 0;
    out[0] = '\0';
    for (k = 0; k < 16; k++) {
        if (mask & (int)kMacroButtons[k].bit) {
            n += snprintf(out + n, n < size ? (size_t)(size - n) : 0, "%s%s", n ? " + " : "", kMacroButtons[k].label);
        }
    }
    if (out[0] == '\0') {
        SDL_strlcpy(out, "none", (size_t)size);
    }
}

int PortTas_MacroCount(void) { return LAB_MACROS; }
const char *PortTas_MacroButtonLabel(int k) { return k >= 0 && k < 16 ? kMacroButtons[k].label : ""; }
int PortTas_MacroButtonBit(int k) { return k >= 0 && k < 16 ? (int)kMacroButtons[k].bit : 0; }

/* Macro i as set: 1 = it acts when its trigger is held (on, a trigger, two buttons or more). Any thread. */
int PortTas_MacroGet(int i, int *on, int *trig, int *buttons, int *keep) {
    if (sOn < 0) {
        init();
    }
    if (i < 0 || i >= LAB_MACROS) {
        return 0;
    }
    *on = sMacroOn[i];
    *trig = sMacroTrig[i];
    *buttons = sMacroBtn[i];
    *keep = sMacroKeep[i];
    return macro_ready(i);
}

/* 1 = macro i acted at the game's last read of controller 1 (the panel's "in use"). */
int PortTas_MacroInUse(int i) {
    return i >= 0 && i < LAB_MACROS && sMacroUsed[i];
}

static void macro_write(int i, int f, int v) {
    extern void Port_SettingSave(const char *name, int value);
    extern void Port_SettingsWrite(void);
    char name[32];
    macro_name(i, f, name, sizeof(name));
    Port_SettingSave(name, v);
    Port_SettingsWrite();
    fprintf(stderr, "bt3: lab: macro %d: %s=%d\n", i + 1, name, v);
}

/* (the window's thread, or init) on / buttons / keep of macro i (written to the settings file). */
static void macro_set(int i, int f, int v) {
    if (i < 0 || i >= LAB_MACROS || f == 1) {
        return;
    }
    if (f == 0) {
        sMacroOn[i] = v = v != 0;
    } else if (f == 2) {
        sMacroBtn[i] = v &= 0xFFFF;
    } else {
        sMacroKeep[i] = v = v != 0;
    }
    macros_count();
    macro_write(i, f, v);
}

void PortTas_MacroSet(int i, int field, int v) {
    if (sOn < 0) {
        init();
    }
    macro_set(i, field, v);
}

/* 1 = trigger v cannot be macro i's: why says who has it. */
static int macro_trig_taken(int i, int v, char *why, int size) {
    int b, src;
    char name[64];
    PortTas_MacroTrigName(v, name, (int)sizeof(name));
    if (!macro_trig_ok(v)) {
        snprintf(why, (size_t)size, "Not a key or a button that can be used");
        return 1;
    }
    for (b = 0; b < LAB_MACROS; b++) {
        if (b != i && sMacroTrig[b] == v) {
            snprintf(why, (size_t)size, "%s is already the trigger of macro %d", name, b + 1);
            return 1;
        }
    }
    if (v >= LAB_MACRO_PAD) {
        src = v - LAB_MACRO_PAD;
        if (src == *PortInput_OverlayPad()) {
            snprintf(why, (size_t)size, "%s opens the settings window (F1 > Controls)", name);
            return 1;
        }
        return 0;
    }
    for (b = 0; b < LAB_KEYS; b++) { /* (a Lab key, with any modifier: the trigger is held with any) */
        if (sLabKey[b] % LAB_KEY_MODS == v) {
            snprintf(why, (size_t)size, "%s is the Lab's \"%s\" (Keys tab)", name, kLabKeys[b].label);
            return 1;
        }
    }
    /* the keys the port keeps, and the controllers' keys (a key trigger only adds: a controller's key would reach the
       game as well) */
    return PortTas_KeyTaken(-1, v, why, size);
}

/* (the window's thread, or init) v becomes macro i's trigger: 1 done (setting written), 0 refused (why). */
static int macro_trig_set(int i, int v, char *why, int size) {
    char name[64];
    if (i < 0 || i >= LAB_MACROS || macro_trig_taken(i, v, why, size)) {
        return 0;
    }
    sMacroTrig[i] = v;
    macros_count();
    macro_write(i, 1, v);
    PortTas_MacroTrigName(v, name, (int)sizeof(name));
    snprintf(why, (size_t)size, "Macro %d: trigger %s", i + 1, name);
    return 1;
}

int PortTas_MacroSetTrigger(int i, int v, char *why, int size) {
    if (sOn < 0) {
        init();
    }
    return macro_trig_set(i, v, why, size);
}

/* The panel's controller button for a trigger: LAB_MACRO_PAD + source. */
int PortTas_MacroPadValue(int src) {
    return LAB_MACRO_PAD + src;
}

/* Restore defaults: no macro (the 16 settings written as 0). */
static void macros_clear(void) {
    extern void Port_SettingSave(const char *name, int value);
    extern void Port_SettingsWrite(void);
    char name[32];
    int i, f;
    for (i = 0; i < LAB_MACROS; i++) {
        sMacroOn[i] = sMacroTrig[i] = sMacroBtn[i] = sMacroKeep[i] = 0;
        for (f = 0; f < 4; f++) {
            macro_name(i, f, name, sizeof(name));
            Port_SettingSave(name, 0);
        }
    }
    macros_count();
    Port_SettingsWrite();
    fprintf(stderr, "bt3: lab: the macros are cleared\n");
}

void PortTas_MacrosClear(void) {
    if (sOn < 0) {
        init();
    }
    macros_clear();
}

/* Why the macros do nothing now (0: they act). Any thread. 1 Lab tools off, 2 online (now or earlier in this program),
   3 a Lab movie plays, 4 a replay plays, 5 the Lab panel takes a key / button, 6 the settings window, a binding, the
   chat or a keypad has the input. */
static int macro_block(void) {
    if (PortTas_NetEver() || Port_NetActive() || Port_NetSession() || Port_NetMeshCopies() || Lobby_Active()) {
        sNetSeen = 1;
        return 2;
    }
    if (!PortTas_On()) {
        return 1;
    }
    if (play_busy()) {
        return 3;
    }
    if (Bt3TtRec_TasReplay()) {
        return 4;
    }
    if (gPortLabTyping || gPortLabPadCapture) {
        return 5;
    }
    if (gPortOverlayOpen || gPortInputCapture || gPortChatTyping || gPortTboTyping) {
        return 6;
    }
    return 0;
}

static const char *macro_block_text(int b) {
    static const char *const kText[7] = {"", "Lab tools are off", "Not online", "Not while a Lab movie plays", "Not while a replay plays",
                                         "Not while the panel waits for a key or button", "Not while the settings window or a typed line has the input"};
    return b >= 0 && b < 7 ? kText[b] : "";
}

int PortTas_MacroBlock(char *why, int size) {
    int b;
    if (sOn < 0) {
        init();
    }
    b = macro_block();
    SDL_strlcpy(why, macro_block_text(b), (size_t)size);
    return b;
}

/* (the game's thread) 1 = trigger v is held now: a key (the keyboard's state, any modifier), a controller source (what
   controller 1's controller had held at this read: gs_input.c), or a test hook's hold. */
static int macro_held(int v) {
    if (v >= LAB_MACRO_PAD) {
        return (PortInput_PadHeld(0) & PortInput_PadHeldBit(v - LAB_MACRO_PAD)) != 0 || test_held(v);
    }
    {
        int n = 0;
        const bool *ks = SDL_GetKeyboardState(&n);
        return (ks != NULL && v < n && ks[v]) || test_held(v);
    }
}

/* (the game's thread) controller port 1's read, offline, not a movie's: the macros whose trigger is held. */
static void macro_apply(unsigned char *data) {
    unsigned clear = 0, add = 0, cur;
    int i, block = -1;
    if (sOn < 0) {
        init();
    }
    if (sOn <= 0 || sMacroReady == 0) { /* (Lab tools off, or no macro: nothing read, nothing changed) */
        for (i = 0; i < LAB_MACROS; i++) {
            sMacroUsed[i] = 0;
        }
        return;
    }
    if (sMacroLog < 0) {
        sMacroLog = sVerbose || getenv("BT3_LAB_TEST_MACRO") != NULL || getenv("BT3_LAB_TEST_KEYS") != NULL;
    }
    for (i = 0; i < LAB_MACROS; i++) {
        int st = 0;
        if (macro_ready(i) && macro_held(sMacroTrig[i])) {
            if (block < 0) {
                block = macro_block();
            }
            st = block == 0 ? 1 : 2;
        }
        if (st == 1) {
            add |= (unsigned)sMacroBtn[i];
            if (sMacroTrig[i] >= LAB_MACRO_PAD && !sMacroKeep[i]) {
                clear |= PortInput_PadBits(0, sMacroTrig[i] - LAB_MACRO_PAD);
            }
            sMacroReads[i]++;
        }
        sMacroUsed[i] = st == 1;
        if (st != sMacroSeen[i] && sMacroLog) {
            char tn[64], bn[160];
            PortTas_MacroTrigName(sMacroTrig[i], tn, (int)sizeof(tn));
            PortTas_MacroButtonsName(sMacroBtn[i], bn, (int)sizeof(bn));
            if (st == 1) {
                sMacroReads[i] = 1;
                fprintf(stderr, "bt3: lab: macro %d (%s -> %s) acts from game blank %u (pad file at %ld)\n", i + 1, tn, bn, gPortVBlanks, Port_PadPlayPos());
            } else if (st == 2) {
                fprintf(stderr, "bt3: lab: macro %d (%s -> %s): trigger held at game blank %u, not applied: %s\n", i + 1, tn, bn, gPortVBlanks,
                        macro_block_text(block));
            } else if (sMacroSeen[i] == 1) {
                fprintf(stderr, "bt3: lab: macro %d stops at game blank %u (pad file at %ld) after %lu reads of controller 1\n", i + 1, gPortVBlanks,
                        Port_PadPlayPos(), sMacroReads[i]);
            } else {
                fprintf(stderr, "bt3: lab: macro %d: trigger let go at game blank %u\n", i + 1, gPortVBlanks);
            }
        }
        sMacroSeen[i] = st;
    }
    if (add != 0 || clear != 0) {
        cur = ~((unsigned)data[0] | (unsigned)data[1] << 8) & 0xFFFFu; /* (active low: 1 = held here) */
        cur = (cur & ~clear) | add;
        data[0] = (unsigned char)(~cur & 0xFF);
        data[1] = (unsigned char)(~(cur >> 8) & 0xFF);
    }
}

/* (testing) BT3_LAB_TEST_MACRO=<trigger>:<buttons>[:keep][:off];...  macro 1, 2, ... set as the panel does (written to
   the settings file), at the start: trigger = a scancode (or k<scancode>), or p<controller source> (an SDL_GamepadButton
   number, 100 / 101 the triggers); buttons = names joined by '+': up down left right square triangle circle cross l1 l2
   l3 r1 r2 r3 start select. Each result in the log. Unset: nothing. */
static void macros_test(void) {
    const char *t = getenv("BT3_LAB_TEST_MACRO");
    int i = 0;
    while (t != NULL && *t != '\0' && i < LAB_MACROS) {
        char item[200], why[200], bn[160];
        const char *e = strchr(t, ';');
        size_t len = e != NULL ? (size_t)(e - t) : strlen(t);
        char *p, *tok;
        int v = 0, mask = 0, keep = 0, on = 1, bad = 0, k;
        if (len >= sizeof(item)) {
            len = sizeof(item) - 1;
        }
        memcpy(item, t, len);
        item[len] = '\0';
        t = e != NULL ? e + 1 : t + strlen(t);
        p = item;
        if (*p == 'p') {
            v = LAB_MACRO_PAD + atoi(p + 1);
        } else {
            v = atoi(*p == 'k' ? p + 1 : p);
        }
        p = strchr(p, ':');
        if (p == NULL) {
            fprintf(stderr, "bt3: lab: BT3_LAB_TEST_MACRO: cannot read \"%s\"\n", item);
            continue;
        }
        p++;
        while (*p != '\0') { /* (the buttons, then the flags: words ended by '+', ':' or the end) */
            char word[16];
            size_t w = strcspn(p, "+:");
            tok = p;
            p += w;
            if (w < sizeof(word)) {
                memcpy(word, tok, w);
                word[w] = '\0';
                if (strcmp(word, "keep") == 0) {
                    keep = 1;
                } else if (strcmp(word, "off") == 0) {
                    on = 0;
                } else {
                    for (k = 0; k < 16 && strcmp(kMacroButtons[k].name, word) != 0; k++) {
                    }
                    if (k == 16) {
                        bad = 1;
                    } else {
                        mask |= (int)kMacroButtons[k].bit;
                    }
                }
            } else {
                bad = 1;
            }
            if (*p != '\0') {
                p++;
            }
        }
        if (bad) {
            fprintf(stderr, "bt3: lab: BT3_LAB_TEST_MACRO: a button name not known in macro %d\n", i + 1);
        }
        if (!macro_trig_set(i, v, why, (int)sizeof(why))) {
            fprintf(stderr, "bt3: lab: macro test: macro %d trigger %d refused: %s\n", i + 1, v, why);
        } else {
            fprintf(stderr, "bt3: lab: macro test: macro %d trigger accepted: %s\n", i + 1, why);
        }
        macro_set(i, 2, mask);
        macro_set(i, 3, keep);
        macro_set(i, 0, on);
        PortTas_MacroButtonsName(mask, bn, (int)sizeof(bn));
        fprintf(stderr, "bt3: lab: macro test: macro %d = %s, %s, keep %d, %s\n", i + 1, bn, macro_ready(i) ? "ready" : "NOT ready (needs a trigger and 2 buttons)",
                keep, on ? "on" : "off");
        i++;
    }
}

/* plat_stub.c scePad2Read, offline, after the read (the game's thread): a recording keeps it, a movie played replaces it */
void PortTas_PadHook(int socket, unsigned char *data) {
    if (sFeedOn) {
        if (socket == 0) { /* (part 195) the LIVE SELECT (controller 1 / its key), before the read is replaced: the line */
            int sel = (data[0] & 1) == 0;
            if (sel && !sPlaySelect) {
                sPlayHide = !sPlayHide;
            }
            sPlaySelect = sel;
            macro_apply(data); /* (part 202) judged only: play_busy() blocks every macro, and the movie's read replaces this one */
        }
        feed_read(socket, data);
        return;
    }
    if (socket == 0) { /* (part 202) the macros, before a recording keeps the read: what the game gets is what is kept */
        macro_apply(data);
    }
    if (sRecOn && !gPortResim) {
        int ok = 1;
        unsigned char *p;
        sRec.read = grow(sRec.read, &sRec.readCap, sRec.reads + 1, LAB_READ, &ok);
        if (!ok) {
            rec_drop("no memory");
            say("The recording was dropped: no memory");
            return;
        }
        p = sRec.read + sRec.reads * LAB_READ;
        p[0] = (unsigned char)socket;
        memcpy(p + 1, data, 18);
        sRec.reads++;
        sRecPorts |= 1u << (socket & 31);
    }
}

/* The panel (the window's thread): 1 Start, 2 End; done at the game's next blank top. Only with the tools on, offline. */
void PortTas_RecRequest(int what) {
    if (!PortTas_On() || PortTas_NetEver()) {
        return;
    }
    sRecReq = what;
}

/* 1 while recording (*blanks: its length so far, *rerec: re-records) */
int PortTas_RecInfo(int *blanks, int *rerec) {
    if (!sRecOn) {
        return 0;
    }
    if (blanks != NULL) {
        *blanks = (int)sRec.blanks;
    }
    if (rerec != NULL) {
        *rerec = (int)sRecRerec;
    }
    return 1;
}

/* (part 195) The Lab movie being played, for the panel (the window's thread): 1 it plays (or is about to), 2 it ended
   and Back can still go to the state of before it, 0 neither. *blanks: played so far, *total: its length, *rerec, *oos:
   the blank after the start it went out of sync at (-1 not); name: its file's name. */
int PortTas_PlayInfo(int *blanks, int *total, int *rerec, int *oos, char *name, int size) {
    int st = play_busy() ? 1 : sBackHeld && sPlayEnded ? 2 : 0;
    if (st == 0) {
        return 0;
    }
    *blanks = sFeedOn ? (int)sFeedBlank : st == 2 ? (int)sFeed.blanks : 0;
    *total = (int)sFeed.blanks;
    *rerec = (int)sFeedRerec;
    *oos = sFeedOosAt;
    SDL_LockSpinlock(&sPlayLock);
    SDL_strlcpy(name, sPlayName, (size_t)size);
    SDL_UnlockSpinlock(&sPlayLock);
    return st;
}

/* (part 195) The panel's Stop (while it plays) / Back (after its end): at the game's next blank top */
void PortTas_PlayStop(void) {
    if (sBackHeld && sPlayReq == 0) {
        sPlayReq = 2;
    }
}

/* (part 195) The playback's line over the picture (gs/ui.cpp, drawn as the replay viewer's; not ImGui windows): 1 while a
   Lab movie plays. text: the line ("" when SELECT hid it); *oos: the blank after the start where it went out of sync, -1
   not (the red line, shown when the line is hidden too). */
int PortTas_PlayLine(char *text, int size, int *oos) {
    unsigned at, len;
    if (!sFeedOn) {
        return 0;
    }
    at = (unsigned)sFeedBlank / 60;
    len = (unsigned)sFeed.blanks / 60;
    if (sPlayHide) {
        text[0] = '\0';
    } else {
        unsigned rr = sFeedRerec;
        snprintf(text, (size_t)size, "LAB MOVIE   %u:%02u / %u:%02u   re-records %u   SELECT: hide", at / 60, at % 60, len / 60, len % 60, rr);
    }
    *oos = sFeedOosAt;
    return 1;
}

/* (part 188) The top of each vertical blank (plat_stub.c Port_VBlank, right after the online session's poll: the point
   an online session's state exchange uses), on the game's thread: a key's request (F5 / F7) is carried out here when no
   Tag Team fight's iterations run (no iteration in the last 4 blanks): the menus, Battle Settings, the selects, loading
   screens, the end menu, a fight of another mode. In a Tag Team fight it waits for the next iteration's top
   (Port_TasLoopTop). With the option off it returns at once (no request is ever made then).
   Testing: BT3_TAS_TEST_BLANK=<a><slot>@<n>,... (part 174's experiment, made the keys themselves in part 188): at live
   blank n (blanks run for real, never brought back by a load) F5 (s), F7 (l) or F7 from the file (f) on that slot, carried
   out as a key's request is. Unset: nothing. */
static struct { char act; int slot; unsigned at; int done; } sBlankTest[TAS_TEST_MAX];
static int sBlankTests = -1;
static void key_test(void); /* (part 200, testing) */
static unsigned sLiveBlanks;

void Port_TasBlankTest(void) {
    int i, what = 0, k = 0;
    if (sBlankTests < 0) {
        const char *t = getenv("BT3_TAS_TEST_BLANK");
        sBlankTests = 0;
        while (t != NULL && *t != '\0' && sBlankTests < TAS_TEST_MAX) {
            char act;
            int slot, n = 0;
            unsigned at;
            if (sscanf(t, " %c%d@%u%n", &act, &slot, &at, &n) != 3 || slot < 1 || slot > TAS_SLOTS ||
                (act != 's' && act != 'l' && act != 'f' && act != 'r' && act != 'e')) { /* (part 190: r / e Start / End recording) */
                fprintf(stderr, "bt3: lab: BT3_TAS_TEST_BLANK: cannot read \"%s\"\n", t);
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
    if (gPortResim) {
        return;
    }
    key_test(); /* (part 200, testing: BT3_LAB_TEST_KEYS / BT3_LAB_TEST_MOVIE_OP; nothing unless set) */
    /* (part 190) a Lab recording counts this blank (before any save / load of this blank's top); a movie played (test)
       too; the test hook's blank. All three nothing unless one is on / set. */
    if (sRecOn) {
        rec_blank();
    }
    if (sFeedOn) {
        feed_blank();
    }
    test_play();
    if (sPlayReq != 0) { /* (part 195) the panel's Play / Stop / Back of a Lab movie */
        int r = sPlayReq;
        char path[640];
        if (r == 1) {
            SDL_LockSpinlock(&sPlayLock);
            SDL_strlcpy(path, sPlayPath, sizeof(path));
            SDL_UnlockSpinlock(&sPlayLock);
        }
        sPlayReq = 0;
        if (r == 1) {
            play_start(path);
        } else {
            play_back();
        }
        return; /* (a key's request of this blank waits for the next) */
    }
    if ((sReq == 0 && sRecReq == 0 && sBlankTests == 0) || !PortTas_On()) {
        sRecReq = 0;
        return;
    }
    if (sBlankTests > 0) {
        sLiveBlanks++;
        for (i = 0; i < sBlankTests; i++) {
            if (!sBlankTest[i].done && sBlankTest[i].at == sLiveBlanks) {
                sBlankTest[i].done = 1;
                if (sBlankTest[i].act == 'r' || sBlankTest[i].act == 'e') { /* (part 190) */
                    sRecReq = sBlankTest[i].act == 'r' ? 1 : 2;
                    break;
                }
                sReqSlot = sBlankTest[i].slot;
                sReq = sBlankTest[i].act == 's' ? 1 : sBlankTest[i].act == 'f' ? 3 : 2;
                if (sVerbose) {
                    fprintf(stderr, "bt3: lab: blank test: live blank %u (game blank %u): %c%d\n", sLiveBlanks, gPortVBlanks,
                            sBlankTest[i].act, sBlankTest[i].slot + 1);
                }
                break;
            }
        }
    }
    if (sRecReq != 0) { /* (part 190) Start / End recording: always at a blank's top, in a Tag Team fight too */
        int r = sRecReq;
        sRecReq = 0;
        if (r == 1) {
            rec_start();
        } else {
            rec_end();
        }
        return; /* (a key's request of this blank waits for the next) */
    }
    if (sReq != 0 && !(sIterSeen && gPortVBlanks - sIterBlank <= 4u)) {
        what = sReq;
        k = sReqSlot;
        sReq = 0;
        sIterSeen = 0;
        act(what, k, 2);
    }
}

/* The top of each battle iteration (battle.c Battle_Loop, before the recorder's Bt3TtRec_LoopTop), on the game's thread.
   With the option off it returns at once: the game runs as without it. */
void Port_TasLoopTop(void) {
    int what = 0, k = 0, i, seq;
    if (!PortTas_On() || gPortResim || !Bt3TagTeam_Enabled()) {
        return;
    }
    sIterSeen = 1; /* (part 188: a key's request waits for this point while these iterations run) */
    sIterBlank = gPortVBlanks;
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
        act(what, k, 1);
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
    int lab, blanks;  /* (part 195) lab: a Lab recording (.bt3m, Start / End recording); blanks: its length */
    char build[65];   /* (part 195) the build that recorded it (.bt3m) */
} LabMovie;
static LabMovie *sMovies;
static int sMovieCount;
static SDL_SpinLock sMovieLock;
static char sMovieWant[640]; /* the movie chosen in the panel, until the replay list takes it */
static char sMovieWantName[160];

static uint32_t le32(const unsigned char *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* (part 195) a Lab recording's header (.bt3m): only what the list shows; movie_load checks the whole file */
static void lab_movie_read(LabMovie *m) {
    FILE *fp = fopen(m->path, "rb");
    LabMovieHead h;
    long size = -1;
    m->state = 3;
    m->lab = 1;
    m->build[0] = '\0';
    if (fp == NULL) {
        return;
    }
    if (fseek(fp, 0, SEEK_END) == 0) {
        size = ftell(fp);
    }
    fseek(fp, 0, SEEK_SET);
    if (fread(&h, sizeof(h), 1, fp) != 1 || memcmp(h.magic, "BT3LABM", 8) != 0) {
        fclose(fp);
        return;
    }
    fclose(fp);
    memcpy(m->build, h.build, 64);
    m->build[64] = '\0';
    if (h.version != LAB_MOVIE_VERSION) {
        m->state = 2; /* (another format: of another version of the game) */
        return;
    }
    if (h.headSize != sizeof(h)) {
        return;
    }
    m->blanks = (int)h.blanks;
    m->rerec = (int)h.rerecords;
    if (strncmp(h.build, Bt3TtRec_BuildId(), 64) != 0) {
        m->state = 2; /* (the build first, as movie_load) */
        return;
    }
    if (movie_head_hash(&h) != h.headHash || (uint64_t)size != h.dataOff + h.dataPacked) {
        return;
    }
    m->state = 1;
}

static void movie_read(LabMovie *m) {
    /* the header of format 2 (bt3_ttrec.c TtRec_Header; REPLAYS_RECON.md): its fixed part is 4400 bytes, its text after */
    static unsigned char h[4400 + 4 + 2048];
    FILE *fp;
    long size = -1;
    int n, f;
    if (m->lab) { /* (part 195) */
        lab_movie_read(m);
        return;
    }
    fp = fopen(m->path, "rb");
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
    for (int pass = 0; pass < 2; pass++) { /* (part 195: the Lab recordings, .bt3m, as well as the fights' .bt3r) */
        names = SDL_GlobDirectory(dir, pass == 0 ? "*.bt3r" : "*.bt3m", 0, &count);
        for (i = 0; names != NULL && i < count && k < LAB_MOVIES_MAX; i++) {
            LabMovie *m = &sMovies[k];
            SDL_PathInfo info;
            memset(m, 0, sizeof(*m));
            SDL_strlcpy(m->name, names[i], sizeof(m->name));
            snprintf(m->path, sizeof(m->path), "%s/%s", dir, names[i]);
            m->mtime = SDL_GetPathInfo(m->path, &info) ? (Sint64)info.modify_time : 0;
            m->lab = pass == 1;
            movie_read(m);
            k++;
        }
        SDL_free(names);
        names = NULL;
    }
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
    if (m->lab && m->state != 3) { /* (part 195) a Lab recording: its length, re-records and the build that recorded it */
        int sec = m->blanks / 60;
        snprintf(line, (size_t)lsize, "%s   Lab recording   %d:%02d   %d re-record%s\n    %s (%s)", date, sec / 60, sec % 60, m->rerec,
                 m->rerec == 1 ? "" : "s", m->build[0] != '\0' ? m->build : "unknown build", m->state == 1 ? "this version" : "another version");
    } else if (m->state == 3) {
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

/* (part 195) 1 = movie i is a Lab recording (.bt3m: played by the game itself, PortTas_MoviePlay) */
int PortTas_MovieIsLab(int i) {
    return sMovies != NULL && i >= 0 && i < sMovieCount && sMovies[i].lab;
}

/* (part 195) The panel's Play on a Lab recording (the window's thread): refused at once with the line when this build
   cannot play it (another build / format, damaged), while recording, while one plays, with the Lab tools off; else it is
   played at the game's next blank top, wherever the game is (play_start, which checks the whole file). 1 asked. */
int PortTas_MoviePlay(int i) {
    LabMovie *m;
    if (sMovies == NULL || i < 0 || i >= sMovieCount || !sMovies[i].lab) {
        return 0;
    }
    m = &sMovies[i];
    if (!PortTas_On() || PortTas_NetEver()) {
        say("Turn Lab tools on to play a Lab movie");
        return 0;
    }
    if (play_busy()) {
        say("A Lab movie plays already");
        return 0;
    }
    if (sRecOn) {
        say("End the recording first: no Lab movie plays while recording");
        return 0;
    }
    lab_movie_read(m); /* (the file again: it may have changed) */
    if (m->state == 2) {
        say(LAB_MOVIE_OTHER);
        return 0;
    }
    if (m->state != 1) {
        say(LAB_MOVIE_DAMAGED);
        return 0;
    }
    SDL_LockSpinlock(&sPlayLock);
    SDL_strlcpy(sPlayPath, m->path, sizeof(sPlayPath));
    SDL_strlcpy(sPlayName, m->name, sizeof(sPlayName));
    SDL_UnlockSpinlock(&sPlayLock);
    fprintf(stderr, "bt3: lab: Lab movie asked for: %s\n", m->path);
    sPlayReq = 1;
    return 1;
}

/* The panel's Play on movie i: refused at once (the line on the screen) when this build cannot play it, else chosen until
   the replay list takes it (it plays at once when the list is up). 1 chosen. */
int PortTas_MovieChoose(int i) {
    if (sMovies == NULL || i < 0 || i >= sMovieCount) {
        return 0;
    }
    if (sMovies[i].lab) { /* (part 195) a Lab recording plays at once, the game itself: PortTas_MoviePlay */
        return PortTas_MoviePlay(i);
    }
    if (play_busy()) { /* (part 195) */
        say("Not while a Lab movie plays");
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

/* ---- (part 200, S4) Open movie: delete and rename a movie of saves/lab_movies ----
   Only a file of that folder, by the name the folder's listing gave (no path in it, not hidden, .bt3m / .bt3r); a new
   name is a plain file name of that folder too (letters, digits, space, - _ . ( ), not starting or ending with a dot or a
   space, not a name Windows keeps for devices; the extension stays). Refused while a Lab movie plays or is recorded. */
static int movie_ext(const char *n, const char **ext) {
    size_t len = strlen(n);
    if (len > 5 && (SDL_strcasecmp(n + len - 5, ".bt3m") == 0 || SDL_strcasecmp(n + len - 5, ".bt3r") == 0)) {
        *ext = n + len - 5;
        return 1;
    }
    return 0;
}

static int movie_name_ok(const char *n) { /* a listed file's name */
    const char *ext;
    return n[0] != '\0' && n[0] != '.' && strpbrk(n, "/\\:") == NULL && strstr(n, "..") == NULL && movie_ext(n, &ext);
}

static int movie_base_ok(const char *b, char *why, int size) { /* a new name without its extension */
    static const char *const kDev[] = {"con", "prn", "aux", "nul", "com1", "com2", "com3", "com4", "com5", "com6", "com7", "com8", "com9",
                                       "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};
    size_t len = strlen(b), i;
    char first[8];
    if (len == 0 || len > 100) {
        snprintf(why, (size_t)size, len == 0 ? "Type a name" : "The name is too long (100 characters at most)");
        return 0;
    }
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)b[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_' || c == '.' ||
              c == '(' || c == ')')) {
            snprintf(why, (size_t)size, "Only letters, digits, spaces and - _ . ( ) in a name");
            return 0;
        }
    }
    if (b[0] == '.' || b[0] == ' ' || b[len - 1] == '.' || b[len - 1] == ' ' || strstr(b, "..") != NULL) {
        snprintf(why, (size_t)size, "A name cannot start or end with a dot or a space");
        return 0;
    }
    for (i = 0; i < sizeof(first) - 1 && b[i] != '\0' && b[i] != '.'; i++) {
        first[i] = (char)SDL_tolower((unsigned char)b[i]);
    }
    first[i] = '\0';
    for (i = 0; i < sizeof(kDev) / sizeof(kDev[0]); i++) {
        if (strcmp(first, kDev[i]) == 0) {
            snprintf(why, (size_t)size, "Windows keeps that name for a device");
            return 0;
        }
    }
    return 1;
}

static int movie_op_busy(char *why, int size) {
    if (play_busy()) {
        snprintf(why, (size_t)size, "Not while a Lab movie plays");
        return 1;
    }
    if (sRecOn) {
        snprintf(why, (size_t)size, "Not while recording");
        return 1;
    }
    return 0;
}

/* the chosen (not yet played) old movie is forgotten when its file goes */
static void movie_want_drop(const char *path) {
    SDL_LockSpinlock(&sMovieLock);
    if (strcmp(sMovieWant, path) == 0) {
        sMovieWant[0] = '\0';
    }
    SDL_UnlockSpinlock(&sMovieLock);
}

/* Movie i's file deleted (the panel asked first). 1 done; why: the line to show (said on the screen as well). */
int PortTas_MovieDelete(int i, char *why, int size) {
    char path[640];
    if (sMovies == NULL || i < 0 || i >= sMovieCount) {
        snprintf(why, (size_t)size, "No such movie");
        return 0;
    }
    if (movie_op_busy(why, size)) {
        say(why);
        return 0;
    }
    if (!movie_name_ok(sMovies[i].name)) {
        snprintf(why, (size_t)size, "Not a movie of saves/lab_movies: not deleted");
        say(why);
        return 0;
    }
    snprintf(path, sizeof(path), "%s/lab_movies/%s", saves_root(), sMovies[i].name);
    if (remove(path) != 0) {
        snprintf(why, (size_t)size, "%s could not be deleted", sMovies[i].name);
        say(why);
        return 0;
    }
    movie_want_drop(sMovies[i].path);
    fprintf(stderr, "bt3: lab: movie deleted: %s\n", path);
    snprintf(why, (size_t)size, "Deleted: %s", sMovies[i].name);
    say(why);
    return 1;
}

/* Movie i renamed to base + its extension, in the same folder. 1 done; why: the line. */
int PortTas_MovieRename(int i, const char *base, char *why, int size) {
    char from[640], to[640], name[160];
    const char *ext;
    FILE *fp;
    if (sMovies == NULL || i < 0 || i >= sMovieCount) {
        snprintf(why, (size_t)size, "No such movie");
        return 0;
    }
    if (movie_op_busy(why, size)) {
        say(why);
        return 0;
    }
    if (!movie_name_ok(sMovies[i].name) || !movie_ext(sMovies[i].name, &ext)) {
        snprintf(why, (size_t)size, "Not a movie of saves/lab_movies: not renamed");
        say(why);
        return 0;
    }
    if (!movie_base_ok(base, why, size)) {
        return 0;
    }
    snprintf(name, sizeof(name), "%s%s", base, ext);
    if (strcmp(name, sMovies[i].name) == 0) {
        snprintf(why, (size_t)size, "That is its name already");
        return 0;
    }
    snprintf(from, sizeof(from), "%s/lab_movies/%s", saves_root(), sMovies[i].name);
    snprintf(to, sizeof(to), "%s/lab_movies/%s", saves_root(), name);
    if ((fp = fopen(to, "rb")) != NULL) {
        fclose(fp);
        snprintf(why, (size_t)size, "There is a movie called %s already", name);
        return 0;
    }
    if (rename(from, to) != 0) {
        snprintf(why, (size_t)size, "%s could not be renamed", sMovies[i].name);
        say(why);
        return 0;
    }
    movie_want_drop(sMovies[i].path);
    fprintf(stderr, "bt3: lab: movie renamed: %s -> %s\n", from, to);
    snprintf(why, (size_t)size, "Renamed: %s -> %s", sMovies[i].name, name);
    say(why);
    return 1;
}

/* (part 200) The panel greys Delete / Rename out while this is 1 (a Lab movie plays or is recorded). */
int PortTas_MovieOpBusy(void) {
    char why[64];
    return movie_op_busy(why, (int)sizeof(why));
}

/* (part 200, testing; the game's thread, from Port_TasBlankTest, with or without the Lab tools)
   BT3_LAB_TEST_KEYS=<scancode>[s][c][a]@<n>,...   at live blank n (counted from the first blank, never brought back by a
                    load) that key is "pressed" (s Shift, c Ctrl, a Alt held): PortTas_Event, as the window's thread does
   BT3_LAB_TEST_MOVIE_OP=<del|ren>:<file name>[:<new name>]@<n>,...   Open movie's Delete / Rename of that movie at blank n
   Unset: nothing. */
/* (part 202) <scancode>[s][c][a]@<n>+<len>: that key is also HELD for len live blanks from n (a macro's trigger: the
   keyboard's state, macro_held); p<controller source>@<n>+<len>: controller 1's button / trigger held so (no event). */
/* (part 209) BT3_LAB_TEST_SETTING=<name>=<value>[!]@<n>,...   at live blank n that setting is changed as the settings
   window changes it (the live value where the window sets one: clash_square, clash_square_x, game_speed, aspect_milli,
   the four volumes, interp; unlock=1 = Cheats > Unlock everything; any other name: stored, as the window's
   Port_SettingSave), unless it is a simulation setting (PortTas_SettingIsSim) and a Lab movie plays: refused, "Not while
   a Lab movie plays", as the window refuses it. "!" forces it through even then: what happened before part 209 (the
   baseline of the tests). */
static struct { int kind, sc, mods; unsigned at, len; char name[160], to[120]; } sKeyTest[TAS_TEST_MAX];
static int sKeyTests = -1;
static unsigned sKeyTestBlank;
static void setting_test_apply(const char *n, int v) {
    extern void Port_SettingSave(const char *name, int value), Port_SettingsWrite(void);
    extern void Port_ClashSquareSet(int on), Port_ClashSquareXSet(int quarters), Port_GameSpeedSet(int percent);
    extern void Port_SetAspectMilli(int milli);
    extern volatile int gPortUnlockAll;
    extern int gPortMusicPercent, gPortSePercent, gPortVoicePercent, gPortStagePercent, gsInterp;
    if (strcmp(n, "unlock") == 0) {
        gPortUnlockAll = v != 0;
        return;
    }
    if (strcmp(n, "clash_square") == 0) {
        Port_ClashSquareSet(v);
    } else if (strcmp(n, "clash_square_x") == 0) {
        Port_ClashSquareXSet(v);
    } else if (strcmp(n, "game_speed") == 0) {
        Port_GameSpeedSet(v);
    } else {
        if (strcmp(n, "aspect_milli") == 0) {
            Port_SetAspectMilli(v);
        } else if (strcmp(n, "music") == 0) {
            gPortMusicPercent = v;
        } else if (strcmp(n, "effects") == 0) {
            gPortSePercent = v;
        } else if (strcmp(n, "voices") == 0) {
            gPortVoicePercent = v;
        } else if (strcmp(n, "stage_sounds") == 0) {
            gPortStagePercent = v;
        } else if (strcmp(n, "interp") == 0) {
            gsInterp = v;
        }
        Port_SettingSave(n, v);
    }
    Port_SettingsWrite();
}
static void key_test(void) {
    int i;
    if (sKeyTests < 0) {
        const char *t = getenv("BT3_LAB_TEST_KEYS");
        sKeyTests = 0;
        while (t != NULL && *t != '\0' && sKeyTests < TAS_TEST_MAX) {
            char m[8] = "";
            int sc, n = 0, pad = 0, n2 = 0;
            unsigned at, len = 0;
            while (*t == ' ') {
                t++;
            }
            if (*t == 'p') { /* (part 202) */
                pad = 1;
                t++;
            }
            if (sscanf(t, "%d%7[sca]@%u%n", &sc, m, &at, &n) != 3 && (m[0] = '\0', sscanf(t, "%d@%u%n", &sc, &at, &n)) != 2) {
                fprintf(stderr, "bt3: lab: BT3_LAB_TEST_KEYS: cannot read \"%s\"\n", t);
                break;
            }
            if (t[n] == '+' && sscanf(t + n, "+%u%n", &len, &n2) == 1) { /* (part 202) a hold */
                n += n2;
            }
            sKeyTest[sKeyTests].kind = pad ? 4 : 0;
            sKeyTest[sKeyTests].sc = pad ? LAB_MACRO_PAD + sc : sc;
            sKeyTest[sKeyTests].len = len;
            sKeyTest[sKeyTests].mods = (strchr(m, 's') ? 1 : 0) | (strchr(m, 'c') ? 2 : 0) | (strchr(m, 'a') ? 4 : 0);
            sKeyTest[sKeyTests++].at = at;
            t += n;
            while (*t == ',' || *t == ' ') {
                t++;
            }
        }
        t = getenv("BT3_LAB_TEST_MOVIE_OP");
        while (t != NULL && *t != '\0' && sKeyTests < TAS_TEST_MAX) {
            char op[4], name[160], to[120] = "";
            unsigned at;
            int n = 0;
            if (sscanf(t, " %3[a-z]:%159[^:@]:%119[^@]@%u%n", op, name, to, &at, &n) != 4 &&
                (to[0] = '\0', sscanf(t, " %3[a-z]:%159[^:@]@%u%n", op, name, &at, &n)) != 3) {
                fprintf(stderr, "bt3: lab: BT3_LAB_TEST_MOVIE_OP: cannot read \"%s\"\n", t);
                break;
            }
            sKeyTest[sKeyTests].kind = strcmp(op, "ren") == 0 ? 2 : strcmp(op, "lst") == 0 ? 3 : 1;
            SDL_strlcpy(sKeyTest[sKeyTests].name, name, sizeof(sKeyTest[0].name));
            SDL_strlcpy(sKeyTest[sKeyTests].to, to, sizeof(sKeyTest[0].to));
            sKeyTest[sKeyTests++].at = at;
            t += n;
            while (*t == ',' || *t == ' ') {
                t++;
            }
        }
        t = getenv("BT3_LAB_TEST_SETTING"); /* (part 209) */
        while (t != NULL && *t != '\0' && sKeyTests < TAS_TEST_MAX) {
            char name[40], force[2] = "";
            int value, n = 0;
            unsigned at;
            if (sscanf(t, " %39[a-z0-9_]=%d%1[!]@%u%n", name, &value, force, &at, &n) != 4 &&
                (force[0] = '\0', sscanf(t, " %39[a-z0-9_]=%d@%u%n", name, &value, &at, &n)) != 3) {
                fprintf(stderr, "bt3: lab: BT3_LAB_TEST_SETTING: cannot read \"%s\"\n", t);
                break;
            }
            sKeyTest[sKeyTests].kind = 5;
            SDL_strlcpy(sKeyTest[sKeyTests].name, name, sizeof(sKeyTest[0].name));
            sKeyTest[sKeyTests].sc = value;
            sKeyTest[sKeyTests].mods = force[0] == '!';
            sKeyTest[sKeyTests++].at = at;
            t += n;
            while (*t == ',' || *t == ' ') {
                t++;
            }
        }
    }
    if (sKeyTests == 0) {
        return;
    }
    sKeyTestBlank++;
    for (i = 0; i < sKeyTests; i++) {
        if (sKeyTest[i].len > 0 && (sKeyTest[i].at == sKeyTestBlank || sKeyTest[i].at + sKeyTest[i].len == sKeyTestBlank)) { /* (part 202) */
            char tn[64];
            PortTas_MacroTrigName(sKeyTest[i].sc, tn, (int)sizeof(tn));
            int b = macro_block();
            fprintf(stderr, "bt3: lab: key test: live blank %u (game blank %u): %s %s (macros now: %s)\n", sKeyTestBlank, gPortVBlanks, tn,
                    sKeyTest[i].at == sKeyTestBlank ? "held" : "let go", b == 0 ? "they act" : macro_block_text(b));
        }
        if (sKeyTest[i].at != sKeyTestBlank || sKeyTest[i].kind == 4) {
            continue;
        }
        if (sKeyTest[i].kind == 5) { /* (part 209) a setting changed as the settings window would */
            int sim = PortTas_SettingIsSim(sKeyTest[i].name), refused = sim && PortTas_SettingsLocked() && !sKeyTest[i].mods;
            if (refused) {
                say("Not while a Lab movie plays");
            } else {
                setting_test_apply(sKeyTest[i].name, sKeyTest[i].sc);
            }
            fprintf(stderr, "bt3: lab: setting test: live blank %u (game blank %u): %s=%d (%s%s, a movie %s): %s\n", sKeyTestBlank, gPortVBlanks,
                    sKeyTest[i].name, sKeyTest[i].sc, sim ? "simulation" : "presentation", sKeyTest[i].mods ? ", forced" : "",
                    PortTas_SettingsLocked() ? "plays" : "does not play", refused ? "refused" : "changed");
            continue;
        }
        if (sKeyTest[i].kind == 0) {
            SDL_Event ev;
            char name[48];
            int used;
            memset(&ev, 0, sizeof(ev));
            ev.type = SDL_EVENT_KEY_DOWN;
            ev.key.scancode = (SDL_Scancode)sKeyTest[i].sc;
            ev.key.mod = (SDL_Keymod)(((sKeyTest[i].mods & 1) ? SDL_KMOD_LSHIFT : 0) | ((sKeyTest[i].mods & 2) ? SDL_KMOD_LCTRL : 0) |
                                      ((sKeyTest[i].mods & 4) ? SDL_KMOD_LALT : 0));
            used = PortTas_Event(&ev);
            PortTas_KeyName(sKeyTest[i].sc + LAB_KEY_MODS * sKeyTest[i].mods, name, (int)sizeof(name));
            fprintf(stderr, "bt3: lab: key test: live blank %u (game blank %u): %s %s; speed %d%%, slot %d\n", sKeyTestBlank, gPortVBlanks,
                    name, used ? "used by the Lab" : "not the Lab's", PortTas_SpeedPercent(), sSlot + 1);
        } else if (sKeyTest[i].kind == 3) { /* lst:slots@n: the panel's list of slots, as it would show it now */
            int k;
            for (k = 0; k < TAS_SLOTS; k++) {
                char who[200], when[40] = "";
                int clock = 0, info;
                long long saved = 0;
                time_t tt;
                struct tm *tm;
                info = PortTas_SlotDetail(k, &clock, &saved, who, (int)sizeof(who));
                tt = (time_t)saved;
                if (saved > 0 && (tm = localtime(&tt)) != NULL) {
                    strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", tm);
                }
                fprintf(stderr, "bt3: lab: slot list test: live blank %u: slot %d: info %d, fight %d:%02d, saved %s, fighters \"%s\"%s\n", sKeyTestBlank,
                        k + 1, info, clock / 60, clock % 60, when[0] ? when : "-", who, k == sSlot ? " (current)" : "");
            }
        } else {
            char why[200];
            int k, found = -1, ok = 0;
            PortTas_MovieScan();
            for (k = 0; k < sMovieCount; k++) {
                if (strcmp(sMovies[k].name, sKeyTest[i].name) == 0) {
                    found = k;
                }
            }
            why[0] = '\0';
            if (found < 0) {
                snprintf(why, sizeof(why), "no movie %s in the list", sKeyTest[i].name);
            } else if (sKeyTest[i].kind == 1) {
                ok = PortTas_MovieDelete(found, why, (int)sizeof(why));
            } else {
                ok = PortTas_MovieRename(found, sKeyTest[i].to, why, (int)sizeof(why));
            }
            fprintf(stderr, "bt3: lab: movie op test: live blank %u: %s %s%s%s: %s (%s)\n", sKeyTestBlank, sKeyTest[i].kind == 1 ? "delete" : "rename",
                    sKeyTest[i].name, sKeyTest[i].kind == 2 ? " -> " : "", sKeyTest[i].to, ok ? "done" : "refused", why);
        }
    }
}

/* (part 202, testing) 1 = a hold of BT3_LAB_TEST_KEYS has trigger v down at this live blank (a key: its scancode, any
   modifiers; a controller source: LAB_MACRO_PAD + it). */
static int test_held(int v) {
    int i;
    for (i = 0; i < sKeyTests; i++) {
        if (sKeyTest[i].len > 0 && sKeyTest[i].sc == v && sKeyTestBlank >= sKeyTest[i].at && sKeyTestBlank < sKeyTest[i].at + sKeyTest[i].len) {
            return 1;
        }
    }
    return 0;
}

/* The replay list's side (the game's thread, bt3_ttrec.c Bt3TtRec_LabMovieTake): the chosen movie's path, taken (1), or
   0 when none is chosen. Never online. */
void PortTas_MovieTestInit(void);
int PortTas_MovieTake(char *path, int size) {
    int on;
    PortTas_MovieTestInit();
    if (sMovieWant[0] == '\0' || play_busy()) { /* (part 195: not while a Lab movie plays) */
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
