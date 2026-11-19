/*
 * Tag Team replay recorder (part 149, roadmap 7b R1; format: tagteam_pc_port/REPLAYS_RECON.md "R1 format").
 *
 * Records a Tag Team fight's inputs EXACTLY, for every fighter (up to 6): the input record each fighter's fight really
 * uses (BtlInput_BuildRecord: a player's pad on whatever controller after the key configuration, a CPU's AI output), one
 * record per fight tick, plus what decides the fight besides the inputs: the battle setup, the 6-slot match setup, the
 * rules and settings that change the fight, the generators' full state at the fight's first tick, and per tick the
 * generators and a checksum of the fighters (to find where a playback stops matching).
 *
 * RECORD ONLY: nothing here writes anything the game reads (the test switches BT3_TEST_RPL_* below, which change a REPLAY's
 * generators for the recon's measurements, excepted). The game's own replay (btl_replay.c, the Data Center's 2-track
 * block) is untouched and keeps working as before. Not part of the game's state (a pc_ file not in make_state.py's
 * PORT_STATE): a rollback does not bring these variables back, so nothing is recorded while frames are re-run
 * (gPortResim) and never online (R6 will decide that).
 *
 *   BT3_TTREC=<folder>      on: each Tag Team fight is written to <folder>/ttrec_<nnn>_<rec|play>.bt3r when it is left
 *                           (and once more when the 480 s cap stops it). "play": the fight was the game's replay playing.
 *   BT3_TEST_RPL_SEED=1     (testing, R0) a replay starts with the generators of the fight it shows (its first tick)
 *   BT3_TEST_RPL_FORCE=1    (testing, R0) a replay's libc rand() and VU0 R are set to the fight's at every tick
 *   BT3_TEST_RPL_FORCE=2    (testing, R0) the same and the twister too (kept in memory for the fight's first 3000 ticks)
 *
 * Cap (the user's decision 8, 2026-11-19): at most 480 s of fight, counted by the battle clock (the game's own clock,
 * which stops while the fight is paused or frozen): the tick on which the clock reaches 480 s is the last recorded one;
 * the fight itself goes on untouched and the file says "truncated" when its result was not decided by then. (A fight whose
 * result is decided by then, a 480 s time-up, is recorded to its end: its clock stops at 480.)
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "port_release.h"

#define TTREC_FIGHTERS 6
#define TTREC_VERSION 2 /* (part 150: 2 adds the twister's draw count per tick; 1 is refused) */
#define TTREC_CAP_SECONDS 480
#define TTREC_MAX_TICKS (TTREC_CAP_SECONDS * 30 * 2) /* 480 s at 30 ticks a second, twice over for frozen time */
#define TTREC_TICK 140
#define TTREC_MT_N 624

/* the game's and the port's functions read here (all read only) */
extern int Bt3TagTeam_Enabled(void), Bt3TagTeam_Ffa(void), Bt3TagTeam_Absent(int f), Bt3TagTeam_RealFighterCount(void);
extern int Bt3TagTeam_GetOpponent(int f);
extern int Bt3Match_Active(void), Bt3Match_FromEnv(void), Bt3Match_Present(int f), Bt3Match_Pad(int f), Bt3Match_IsHuman(int f);
extern int Bt3Match_Chara(int f), Bt3Match_Costume(int f), Bt3Match_NoAi(int f), Bt3Match_CpuSetting(void);
extern int Bt3NewMech_On(void), Bt3NewMech_ReviveOn(void), Bt3NewMech_FusionOn(void), Bt3NewMech_AssistCpuOn(void);
extern int Bt3NewMech_FusionFrames(void), Bt3NewMech_FusionBuffs(void), Bt3NewMech_LoneBuffs(void);
extern int Bt3Gameplay_MatchActive(void);
extern int Port_Setting(const char *name, int def);
extern int Port_NetActive(void), Port_NetSession(void);
extern int BtlSeq_GetState(void), BtlSeq_PortClockSeconds(void);
extern int BtlChars_PortRecInfo(void), BtlChar_PortRecCtrl(int i);
extern unsigned BtlChars_PortRecRand(void);
extern int BtlChar_GetFrame(void), BtlChar_GetCount(void), BtlChar_GetObjId(int i);
extern void *BtlChar_Get(int i);
extern void BtlCharApi_GetPos(int objId, void *out);
extern int BtlMember_PortTotalHealth(void *chr);
extern int BtlAct_GetCurrent(void *chr);
extern int BattleReplay_IsActive(void);
extern int BattleResult_GetFlags(void), BattleResult_GetReason(void);
extern int Battle_GetTimeLimit(void), Battle_GetStage(void);
extern int BattleSide_GetOptionA(int side), BattleSide_GetOptionB(int side);
extern void *Battle_GetSetup(void);
extern char *getenv(const char *name);
/* the generators (simulation state): libc rand (plat_sys.c), the VU0 R register (mathf_pc.c), the twister (sys/rand.c) */
extern unsigned long long gPortRandNext;
extern uint32_t gPortVu0R;
extern uint32_t gRandState[TTREC_MT_N];
extern int32_t gRandIndex;
extern uint32_t gPortMtDraws; /* (sys/rand.c: the twister's draws since the start) */
extern uint32_t Rand_Next(void);
#include <stdlib.h> /* (putenv) */
extern int gPortResim;
/* the gameplay rules (bt3_gameplay_rules.h; its struct returned by value) */
struct Bt3TtRecRules { uint32_t revision, flags; };
extern struct Bt3TtRecRules Bt3Gameplay_CurrentRules(void);

#define TTREC_SETUP_SIZE 0x5A8 /* sizeof(BattleSetup), include/battle/battle.h */
#define TTREC_HEADER_FIXED 4400  /* the header up to its text block, see Rec_Header */
#define TTREC_TEXT_MAX 2048

typedef struct {
    unsigned char *buf;  /* TTREC_TICK bytes per tick */
    int count;           /* ticks recorded */
    int active;          /* a fight is being recorded */
    int stopped;         /* the cap or the buffer stopped it (the fight goes on) */
    int endReason;       /* 0 left the fight, 1 cap 480 s, 2 buffer full */
    int truncated;       /* stopped before the fight's result was decided */
    int playback;        /* recorded while the game's replay played */
    int haveHeader;      /* the first tick's facts are in */
    int number;          /* the file's number */
    unsigned pausedRun;  /* paused iterations since the last tick */
    /* the first tick */
    unsigned long long rand0;
    uint32_t vu0, mtIndex, mt[TTREC_MT_N];
    unsigned char setup[TTREC_SETUP_SIZE];
    int32_t slot[TTREC_FIGHTERS][10];
    int32_t rules[16];
    int32_t misc[4];
    int32_t fighterCount, realCount, flags;
    char text[TTREC_TEXT_MAX];
    int textLen;
    uint32_t mtBase;     /* gPortMtDraws at the first tick's top */
} TtRec;

static unsigned char sBuf[2][TTREC_MAX_TICKS * TTREC_TICK];
#define TTREC_TEST_MT_TICKS 3000 /* (testing, BT3_TEST_RPL_FORCE=2: the fight's whole twister per tick, its first 100 s) */
static uint32_t sTestMt[TTREC_TEST_MT_TICKS][TTREC_MT_N], sTestMtIndex[TTREC_TEST_MT_TICKS];
static TtRec sRec[2]; /* 0 a fight as played, 1 the game's replay of it */
static TtRec *sCur;
static int sOn = -1, sSeed, sForce, sNumber;
static char sDir[400];
static int sTick;     /* this battle iteration is a recorded tick (decided at the loop's top) */
static int sPhase;    /* 0 until the fighters' inputs were sampled (phase 2), 1 after: a second sample is a "fresh" one */
static unsigned char *sTickRec; /* this tick's record, once written */
static unsigned long long sPendRand;
static uint32_t sPendVu0, sPendMtIndex, sPendMtHash, sPendMtDraws;
static struct {
    uint32_t buttons;
    unsigned char stick[2], flags;
} sIn[TTREC_FIGHTERS];

static void put32(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static void put16(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

static uint32_t fnv(uint32_t h, uint32_t v) {
    int k;
    for (k = 0; k < 4; k++) {
        h ^= (v >> (k * 8)) & 0xFF;
        h *= 16777619u;
    }
    return h;
}

static int TtRec_On(void) {
    if (sOn < 0) {
        const char *d = getenv("BT3_TTREC");
        sOn = d != 0 && d[0] != 0;
        if (sOn) {
            strncpy(sDir, d, sizeof(sDir) - 1);
            sDir[sizeof(sDir) - 1] = 0;
        }
        sSeed = getenv("BT3_TEST_RPL_SEED") != 0 && getenv("BT3_TEST_RPL_SEED")[0] == '1';
        sForce = getenv("BT3_TEST_RPL_FORCE") != 0 ? atoi(getenv("BT3_TEST_RPL_FORCE")) : 0;
        sRec[0].buf = sBuf[0];
        sRec[1].buf = sBuf[1];
        {   /* (part 150) a playback records too, in memory (its file only with BT3_TTREC): its ticks are compared */
            extern void Bt3TtRec_PlayInit(void);
            const char *p = getenv("BT3_TTREC_PLAY");
            if (p != 0 && p[0] != 0) {
                Bt3TtRec_PlayInit();
                sOn = 1;
            }
        }
    }
    return sOn && !gPortResim && !Port_NetActive() && !Port_NetSession();
}

/* ---- Playback (part 150, R2): BT3_TTREC_PLAY=<file> ----
   A test harness for now (the Data Center is R4): the run sets up the same fight as the recording (BT3_MATCH and its slots,
   as the recording's own run did; the header is checked against it) and its first Tag Team fight is played from the file:
   - every fighter takes its own recorded record each tick (the first sample, and the fresh one after a freeze where one was
     recorded: never decided from the live pad or AI), and the recorded L3 cycles at the same point;
   - the generators are the recorded ones at every tick's top: libc rand() and VU0 R as recorded, the twister brought from
     the header's state to the recorded number of draws (so drawing, which draws from it as many times as views are shown,
     cannot move the fight's numbers);
   - the rules that change the fight are the header's (temporary environment overrides for this run: the user's settings
     are never written);
   - each tick's checksum, targets, active fighters and twister are compared with the recording: the first difference is
     logged as "OUT OF SYNC" and the playback goes on (decision 10); with a recording of another build it stops there
     (decision 4). A format other than this one is refused.
   Shown as the fight was (its views): forcing one full-screen view through the game's camera override (as its own replays
   do) changes the fight -- the AI's target lock reads BtlScene_IsSingleView and the second demo camera is stepped only in
   the quadrant branch (part 150: a COM 3 vs 3 played back that way differed from tick 198) -- so the single view of decision 6
   is left to the viewer (R3), as presentation only. */
#define TTREC_PLAY_MAX (TTREC_HEADER_FIXED + 4 + TTREC_TEXT_MAX + TTREC_MAX_TICKS * TTREC_TICK)
static unsigned char sPlay[TTREC_PLAY_MAX];
static int sPlayMode;     /* 0 none, 1 a recording to play, -1 refused */
static int sPlayInit;
static int sPlayStopped;  /* refused at the start, the end of the recording, or a mismatch with another build's recording */
static int sPlayFight;    /* the fight being played was started (only the run's first Tag Team fight is played) */
static int sPlayCount, sPlayHsize, sPlayOtherBuild, sPlayOos = -1, sPlayBad;
static int sPlayTick;     /* the tick being played */
static int sPlayEnd = -1; /* ticks played when the playback stopped before the recording's end */
static uint32_t sShadowMt[TTREC_MT_N], sShadowDraws;
static int32_t sShadowIdx;
static char sPlayEnv[8][48];

static uint32_t get32(const unsigned char *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static const char *TtRec_Build(void) {
    static char build[64];
    snprintf(build, sizeof(build), "release %d %s %s", PORT_RELEASE, __DATE__, __TIME__); /* (the recorder's own compile) */
    return build;
}

static void TtRec_PlayEnv(int k, const char *name, int value) {
    snprintf(sPlayEnv[k], sizeof(sPlayEnv[k]), "%s=%d", name, value);
    putenv(sPlayEnv[k]);
}

/* Reads the recording (once, before the battle: headless.c Progress_Main, and lazily) and sets the header's rules. */
void Bt3TtRec_PlayInit(void) {
    const char *path;
    FILE *fp;
    int n, ver;
    const unsigned char *rules;
    if (sPlayInit) {
        return;
    }
    sPlayInit = 1;
    path = getenv("BT3_TTREC_PLAY");
    if (path == 0 || path[0] == 0) {
        return;
    }
    sPlayMode = -1;
    fp = fopen(path, "rb");
    if (fp == 0) {
        printf("bt3: ttrec: playback: cannot read %s%c", path, 10);
        return;
    }
    n = (int)fread(sPlay, 1, sizeof(sPlay), fp);
    fclose(fp);
    if (n < TTREC_HEADER_FIXED + 4 || memcmp(sPlay, "BT3TTRP", 8) != 0) {
        printf("bt3: ttrec: playback: %s is not a Tag Team recording%c", path, 10);
        return;
    }
    ver = (int)get32(sPlay + 8);
    if (ver != TTREC_VERSION || get32(sPlay + 16) != TTREC_TICK) {
        printf("bt3: ttrec: playback: %s has format %d, this build plays format %d only: REFUSED%c", path, ver, TTREC_VERSION, 10);
        return;
    }
    sPlayHsize = (int)get32(sPlay + 12);
    sPlayCount = (int)get32(sPlay + 20);
    if (sPlayHsize < TTREC_HEADER_FIXED + 4 || sPlayHsize + sPlayCount * TTREC_TICK > n) {
        printf("bt3: ttrec: playback: %s is cut short: REFUSED%c", path, 10);
        return;
    }
    sPlayOtherBuild = strncmp((const char *)sPlay + 56, TtRec_Build(), 64) != 0;
    if (sPlayOtherBuild) {
        printf("bt3: ttrec: playback: WARNING: recorded by another build (\"%.64s\", this is \"%s\"): it stops at the first "
               "difference%c", (const char *)sPlay + 56, TtRec_Build(), 10);
    }
    /* the rules that change the fight, as recorded: temporary overrides of this run (bt3_newmech.c reads them first) */
    rules = sPlay + 360;
    TtRec_PlayEnv(0, "BT3_NEW_MECH", (int)get32(rules));
    TtRec_PlayEnv(1, "BT3_REVIVE", (int)get32(rules + 4));
    TtRec_PlayEnv(2, "BT3_FUSION", (int)get32(rules + 8));
    TtRec_PlayEnv(3, "BT3_ASSIST_CPU", (int)get32(rules + 12));
    TtRec_PlayEnv(4, "BT3_FUSION_TIME", get32(rules + 16) == 1800 ? 60 : get32(rules + 16) == 0 ? 0 : 30);
    TtRec_PlayEnv(5, "BT3_FUSION_BUFFS", (int)get32(rules + 20));
    TtRec_PlayEnv(6, "BT3_LONE_BUFFS", (int)get32(rules + 24));
    sPlayMode = 1;
    printf("bt3: ttrec: playback of %s: %d ticks, %d fighters, flags 0x%X%s%c", path, sPlayCount, (int)get32(sPlay + 48),
           get32(sPlay + 24), (get32(sPlay + 24) & 4) ? " (truncated recording)" : "", 10);
}

/* 1 while a recording's tick is being played. */
int Bt3TtRec_Playing(void) {
    return sPlayMode == 1 && !sPlayStopped && sTick && sCur != 0 && sCur->playback && sPlayFight == 1 && sPlayTick < sPlayCount;
}

/* 1 while a recording is played in this run (for the viewer, R3). */
int Bt3TtRec_PlayView(void) {
    return sPlayMode == 1;
}

static unsigned char *TtRec_PlayFighter(int f) {
    return sPlay + sPlayHsize + sPlayTick * TTREC_TICK + 40 + f * 16;
}

/* This fighter's recorded record for this tick (btl_input.c): the first sample, or the fresh one after a freeze. */
int Bt3TtRec_PlayInput(int f, uint32_t *buttons, unsigned char *stick) {
    unsigned char *x;
    if (f < 0 || f >= TTREC_FIGHTERS || !Bt3TtRec_Playing()) {
        return 0;
    }
    x = TtRec_PlayFighter(f);
    if (sPhase == 0) {
        *buttons = get32(x);
        stick[0] = x[4];
        stick[1] = x[5];
    } else {
        *buttons = get32(x + 8);
        stick[0] = x[12];
        stick[1] = x[13];
    }
    return 1;
}

/* 1 when the recording has an L3 cycle of fighter f at this point of the tick (btl_input.c). */
int Bt3TtRec_PlayL3(int f) {
    if (f < 0 || f >= TTREC_FIGHTERS || !Bt3TtRec_Playing()) {
        return 0;
    }
    return (TtRec_PlayFighter(f)[6] & (sPhase == 0 ? 2 : 0x10)) != 0;
}

/* Whether fighter f's pad is sampled again after a freeze on this tick (btl_char_mgr.c): -1 when no recording is played. */
int Bt3TtRec_PlayFresh(int f) {
    if (!Bt3TtRec_Playing()) {
        return -1;
    }
    if (f < 0 || f >= TTREC_FIGHTERS) {
        return 0;
    }
    return (TtRec_PlayFighter(f)[6] & 8) != 0;
}

/* The tick's top during playback: the recorded generators. */
static void TtRec_PlayGenerators(void) {
    const unsigned char *t = sPlay + sPlayHsize + sPlayTick * TTREC_TICK;
    uint32_t want = get32(t + 136);
    gPortRandNext = (unsigned long long)get32(t + 16) | (unsigned long long)get32(t + 20) << 32;
    gPortVu0R = get32(t + 24);
    if (want < sShadowDraws) {
        printf("bt3: ttrec: playback: the twister's recorded draws go back at tick %d (%u after %u)%c", sPlayTick, want, sShadowDraws, 10);
        want = sShadowDraws;
    }
    memcpy(gRandState, sShadowMt, sizeof(sShadowMt));
    gRandIndex = sShadowIdx;
    while (sShadowDraws < want) {
        Rand_Next();
        sShadowDraws++;
    }
    memcpy(sShadowMt, gRandState, sizeof(sShadowMt));
    sShadowIdx = gRandIndex;
    gPortMtDraws = sCur->mtBase + sShadowDraws;
}

/* After a tick was recorded during playback: is it the recorded tick? */
static void TtRec_PlayCompare(const unsigned char *t) {
    const unsigned char *r = sPlay + sPlayHsize + sPlayTick * TTREC_TICK;
    const char *what = 0;
    int f;
    char buf[96];
    if (get32(t + 36) != get32(r + 36)) {
        what = "checksum (positions, health, actions, targets)";
    } else if (get32(t + 4) != get32(r + 4) || t[8] != r[8]) {
        what = "fight frame / sequence state";
    } else if (t[10] != r[10]) {
        what = "fighters taking input";
    } else if (get32(t + 28) != get32(r + 28) || get32(t + 32) != get32(r + 32)) {
        what = "twister";
    } else {
        for (f = 0; f < TTREC_FIGHTERS; f++) {
            if (t[40 + f * 16 + 7] != r[40 + f * 16 + 7]) {
                snprintf(buf, sizeof(buf), "fighter %d's target (recorded %d, now %d)", f, r[40 + f * 16 + 7], t[40 + f * 16 + 7]);
                what = buf;
                break;
            }
        }
    }
    if (what == 0) {
        return;
    }
    sPlayBad++;
    if (sPlayOos < 0) {
        sPlayOos = sPlayTick;
        printf("bt3: ttrec: playback OUT OF SYNC at tick %d (fight frame %d): %s%c", sPlayTick, (int)get32(r + 4), what, 10);
        if (sPlayOtherBuild) {
            sPlayStopped = 1;
            sPlayEnd = sPlayTick + 1;
            printf("bt3: ttrec: playback stopped at the first difference (a recording of another build)%c", 10);
        }
    }
}

/* ---- The replay viewer (part 151, R3) ----
   While a recording is played back (BT3_TTREC_PLAY): ONE full-screen view following ONE fighter (decision 6), drawn as
   presentation only (btl_cam.c BtlCam_PortViewerDraw: the fight keeps its own views); the followed fighter switched among
   every fighter of the fight with L1 / R1 or Left / Right of controller 1 (fighters not in the fight skipped); START pauses
   (no tick runs, the last picture is held: battle.c), SELECT toggles 2x (the blanks' pace, plat_stub.c Port_SpeedMilli,
   decision 7); a line at the top of the picture says which fighter is followed, the fight's time, and "OUT OF SYNC" when a
   tick did not match the recording (decision 10; gs/ui.cpp). None of it is the game's state (a pc_ file outside
   make_state.py's PORT_STATE) and none of it is read by the fight. Testing (headless): BT3_TEST_VIEW_EVERY=<n> the next
   fighter every n battle frames, BT3_TEST_VIEW_PAUSE=<tick>:<frames> a pause, BT3_TEST_VIEW_FAST=1 2x from the start. */
static int sViewF, sViewPaused, sViewFast, sViewClock, sViewInit, sViewEvery, sViewPauseAt = -1, sViewPauseLen, sViewFrames;
static int sViewPausedSince;

int Bt3TtRec_ViewerOn(void) {
    return sPlayMode == 1 && sPlayFight != 2;
}

int Bt3TtRec_ViewerFighter(void) {
    return sViewF;
}

int Bt3TtRec_ViewerPaused(void) {
    return Bt3TtRec_ViewerOn() && sViewPaused;
}

int Bt3TtRec_ViewerFast(void) {
    return Bt3TtRec_ViewerOn() && sViewFast;
}

static void TtRec_ViewerStep(int step) {
    int n = BtlChar_GetCount(), k;
    if (n <= 0) {
        return;
    }
    for (k = 1; k <= n; k++) {
        int c = ((sViewF + step * k) % n + n) % n;
        if (!Bt3TagTeam_Absent(c)) {
            sViewF = c;
            return;
        }
    }
}

/* Once a battle frame (battle.c, after the pads were read): the viewer's buttons. */
void Bt3TtRec_ViewerKeys(void) {
    extern int Pad_IsPressed(int pad, unsigned mask);
    if (!Bt3TtRec_ViewerOn()) {
        return;
    }
    if (!sViewInit) {
        const char *e = getenv("BT3_TEST_VIEW_EVERY");
        sViewInit = 1;
        sViewEvery = e != 0 ? atoi(e) : 0;
        e = getenv("BT3_TEST_VIEW_PAUSE");
        if (e != 0 && sscanf(e, "%d:%d", &sViewPauseAt, &sViewPauseLen) != 2) {
            sViewPauseAt = -1;
        }
        sViewFast = getenv("BT3_TEST_VIEW_FAST") != 0 && getenv("BT3_TEST_VIEW_FAST")[0] == '1';
        if (BtlChar_GetCount() > 0 && Bt3TagTeam_Absent(sViewF)) {
            TtRec_ViewerStep(1);
        }
    }
    sViewFrames++;
    if (Pad_IsPressed(0, 0x800 | 0x20)) { /* PAD_R1 | PAD_RIGHT: the next fighter */
        TtRec_ViewerStep(1);
    } else if (Pad_IsPressed(0, 0x400 | 0x80)) { /* PAD_L1 | PAD_LEFT: the previous one */
        TtRec_ViewerStep(-1);
    } else if (sViewEvery > 0 && sViewFrames % sViewEvery == 0) {
        TtRec_ViewerStep(1);
    }
    if (Pad_IsPressed(0, 0x8)) { /* PAD_START: pause / go on */
        sViewPaused = !sViewPaused;
    }
    if (Pad_IsPressed(0, 0x1)) { /* PAD_SELECT: 2x / 1x */
        sViewFast = !sViewFast;
    }
    if (sViewPauseAt >= 0 && sCur != 0 && sCur->playback && sCur->count == sViewPauseAt && !sViewPaused && sViewPausedSince == 0) {
        sViewPaused = 1; /* (testing) */
        sViewPausedSince = sViewFrames;
    }
    if (sViewPaused && sViewPausedSince > 0 && sViewFrames - sViewPausedSince >= sViewPauseLen) {
        sViewPaused = 0;
        sViewPausedSince = -1;
        printf("bt3: ttrec: viewer: test pause over after %d frames%c", sViewPauseLen, 10);
    }
}

/* A paused viewer's battle frame (battle.c): the last picture shown again (gs_draw.c Gs_HoldFrame: nothing of the game is
   touched), about 60 times a second. (Drawing the paused frame again blurred into the screen effects' feedback: part 151.) */
void Bt3TtRec_ViewerHold(void) {
    extern void Gs_HoldFrame(void);
    extern void SDL_Delay(uint32_t ms);
    Gs_HoldFrame();
    SDL_Delay(16);
}

/* The line the viewer shows (gs/ui.cpp, the window's thread: plain numbers only). 0 when there is no viewer. */
int Bt3TtRec_ViewerText(char *text, int size, int *oosTick) {
    int s = sViewClock;
    if (!Bt3TtRec_ViewerOn()) {
        return 0;
    }
    snprintf(text, (size_t)size, "REPLAY   Fighter %d (team %c)   %d:%02d%s%s   L1 / R1: fighter   START: pause   SELECT: 2x", sViewF,
             (sViewF & 1) ? 'B' : 'A', s / 60, s % 60, sViewPaused ? "   PAUSED" : "", sViewFast ? "   2x" : "");
    *oosTick = sPlayOos;
    return 1;
}

/* (part 151) The COM spectator's follow step this tick (bt3_tagteam.c Bt3TagTeam_PortUpdateFollow: it changes the fight):
   recorded, and taken from the recording when one is played back (never from the live pad then). */
int Bt3TtRec_FollowStep(int step) {
    if (Bt3TtRec_Playing()) {
        int r = TtRec_PlayFighter(0)[14];
        step = r == 1 ? 1 : r == 2 ? -1 : 0;
        if (sTickRec != 0) {
            sTickRec[40 + 14] = (unsigned char)r; /* (the playback's own recording says it too) */
        }
        return step;
    }
    if (sTick && sTickRec != 0 && step != 0 && TtRec_On()) {
        sTickRec[40 + 14] = (unsigned char)(step > 0 ? 1 : 2); /* (fighter 0's block, byte 14: the tick's spectator step) */
    }
    return step;
}

static uint32_t TtRec_MtHash(void) {
    uint32_t h = 2166136261u;
    int k;
    for (k = 0; k < TTREC_MT_N; k++) {
        h = fnv(h, gRandState[k]);
    }
    return fnv(h, (uint32_t)gRandIndex);
}

/* The fighters' checksum: the fight frame, the roster's generator, and every present fighter's position, health and
   action (what a playback that stops matching changes first). */
static uint32_t TtRec_Checksum(void) {
    uint32_t h = 2166136261u, pos[4];
    int i, n = BtlChar_GetCount();
    static int trFrom = -2, trTo;
    if (trFrom == -2) { /* (testing, R0) BT3_TTREC_TRACE=<from>:<to>: what the checksum covers, per fighter, on those ticks */
        const char *e = getenv("BT3_TTREC_TRACE");
        trFrom = -1;
        if (e != 0 && sscanf(e, "%d:%d", &trFrom, &trTo) != 2) {
            trFrom = -1;
        }
    }
    if (trFrom >= 0 && sCur != 0 && sCur->count >= trFrom && sCur->count <= trTo) {
        printf("ttrec %s tick %d frame %d rr %u:", sCur->playback ? "play" : "rec", sCur->count, BtlChar_GetFrame(), BtlChars_PortRecRand());
        for (i = 0; i < n && i < TTREC_FIGHTERS; i++) {
            pos[0] = pos[1] = pos[2] = pos[3] = 0;
            BtlCharApi_GetPos(BtlChar_GetObjId(i), pos);
            printf(" [%d %08X %08X %08X h%d a%X t%d]", i, pos[0], pos[1], pos[2], BtlMember_PortTotalHealth(BtlChar_Get(i)),
                   BtlAct_GetCurrent(BtlChar_Get(i)), Bt3TagTeam_GetOpponent(i));
        }
        printf("%c", 10);
    }
    h = fnv(h, (uint32_t)BtlChar_GetFrame());
    h = fnv(h, BtlChars_PortRecRand());
    for (i = 0; i < n && i < TTREC_FIGHTERS; i++) {
        void *chr;
        if (Bt3TagTeam_Absent(i)) {
            continue;
        }
        chr = BtlChar_Get(i);
        pos[0] = pos[1] = pos[2] = pos[3] = 0;
        BtlCharApi_GetPos(BtlChar_GetObjId(i), pos);
        h = fnv(fnv(fnv(h, pos[0]), pos[1]), pos[2]);
        h = fnv(h, (uint32_t)BtlMember_PortTotalHealth(chr));
        h = fnv(h, (uint32_t)BtlAct_GetCurrent(chr));
        h = fnv(h, (uint32_t)Bt3TagTeam_GetOpponent(i)); /* (its target: an L3 cycle or an AI's switch changes it) */
    }
    return h;
}

static void TtRec_Text(TtRec *r) {
    static const char *const kSettings[] = {"tagteam", "new_mechanics", "revive", "fusion", "fusion_time", "fusion_buffs", "lone_buffs",
                                            "assist_cpu", "tt_time", "tech_zcounter2", "tech_bombardment", "clash_square", "clash_square_x",
                                            "fx_off", "effects", "stage_sounds", "frame_skip", "late_input", "game_speed"};
    static const char *const kEnv[] = {"BT3_NEW_MECH", "BT3_REVIVE", "BT3_FUSION", "BT3_FUSION_TIME", "BT3_FUSION_BUFFS", "BT3_LONE_BUFFS",
                                       "BT3_ASSIST_CPU", "BT3_NO_L3FIX", "BT3_SEED", "BT3_MATCH", "BT3_MATCH_FFA", "BT3_MATCH_AI",
                                       "BT3_MATCH_TIME", "BT3_MATCH_STAGE", "BT3_MATCH_CPU", "BT3_CLASH_SQUARE", "BT3_FX_OFF", "BT3_TEST_L3"};
    int k, n = 0;
    r->text[0] = 0;
    for (k = 0; k < (int)(sizeof(kSettings) / sizeof(kSettings[0])) && n < TTREC_TEXT_MAX - 64; k++) {
        int v = Port_Setting(kSettings[k], -999999);
        if (v != -999999) {
            n += snprintf(r->text + n, TTREC_TEXT_MAX - n, "%s=%d\n", kSettings[k], v);
        }
    }
    for (k = 0; k < (int)(sizeof(kEnv) / sizeof(kEnv[0])) && n < TTREC_TEXT_MAX - 64; k++) {
        const char *v = getenv(kEnv[k]);
        if (v != 0) {
            n += snprintf(r->text + n, TTREC_TEXT_MAX - n, "env %s=%.40s\n", kEnv[k], v);
        }
    }
    r->textLen = n;
}

/* The first tick's facts, read after its inputs were sampled (the roster was reset on this tick: its controllers set). */
static void TtRec_TakeHeader(TtRec *r) {
    struct Bt3TtRecRules gr = Bt3Gameplay_CurrentRules();
    int f;
    memcpy(r->setup, Battle_GetSetup(), TTREC_SETUP_SIZE);
    r->fighterCount = BtlChar_GetCount();
    r->realCount = Bt3TagTeam_RealFighterCount();
    r->flags = (Bt3TagTeam_Enabled() ? 1 : 0) | (Bt3TagTeam_Ffa() ? 2 : 0) | (Bt3Match_FromEnv() ? 0x20 : 0) |
               (Bt3Match_Active() && !Bt3Match_FromEnv() ? 0x40 : 0);
    for (f = 0; f < TTREC_FIGHTERS; f++) {
        int32_t *s = r->slot[f];
        s[0] = f < r->fighterCount && !Bt3TagTeam_Absent(f);
        s[1] = Bt3Match_Active() ? (Bt3Match_Present(f) ? (Bt3Match_Pad(f) >= 0 ? Bt3Match_Pad(f) : 9) : -1) : -2;
        s[2] = Bt3Match_IsHuman(f);
        s[3] = Bt3Match_Chara(f);
        s[4] = Bt3Match_Costume(f);
        s[5] = Bt3Match_NoAi(f);
        s[6] = BtlChar_PortRecCtrl(f);
        s[7] = Bt3TagTeam_Absent(f);
        s[8] = s[9] = 0;
    }
    r->rules[0] = Bt3NewMech_On();
    r->rules[1] = Bt3NewMech_ReviveOn();
    r->rules[2] = Bt3NewMech_FusionOn();
    r->rules[3] = Bt3NewMech_AssistCpuOn();
    r->rules[4] = Bt3NewMech_FusionFrames();
    r->rules[5] = Bt3NewMech_FusionBuffs();
    r->rules[6] = Bt3NewMech_LoneBuffs();
    r->rules[7] = Bt3TagTeam_Ffa();
    r->rules[8] = Bt3Gameplay_MatchActive();
    r->rules[9] = (int32_t)gr.revision;
    r->rules[10] = (int32_t)gr.flags;
    r->rules[11] = Battle_GetTimeLimit();
    r->rules[12] = BattleSide_GetOptionA(0);
    r->rules[13] = BattleSide_GetOptionA(1);
    r->rules[14] = BattleSide_GetOptionB(0);
    r->rules[15] = BattleSide_GetOptionB(1);
    r->misc[0] = Bt3Match_CpuSetting();
    r->misc[1] = Battle_GetStage();
    r->misc[2] = r->misc[3] = 0;
    TtRec_Text(r);
    r->haveHeader = 1;
}

static void TtRec_Write(TtRec *r) {
    static unsigned char h[TTREC_HEADER_FIXED + TTREC_TEXT_MAX + 4];
    char path[512], build[64];
    unsigned char *p;
    int f, k, textPad, resultFlags, resultReason;
    FILE *fp;

    if (!r->haveHeader) {
        return;
    }
    resultFlags = BattleResult_GetFlags();
    resultReason = BattleResult_GetReason();
    textPad = (r->textLen + 3) & ~3;
    memset(h, 0, sizeof(h));
    memcpy(h, "BT3TTRP", 8);
    put32(h + 8, TTREC_VERSION);
    put32(h + 12, (uint32_t)(TTREC_HEADER_FIXED + 4 + textPad));
    put32(h + 16, TTREC_TICK);
    put32(h + 20, (uint32_t)r->count);
    put32(h + 24, (uint32_t)(r->flags | (r->truncated ? 4 : 0) | ((resultFlags & 0x1F) != 0 ? 8 : 0) | (r->playback ? 0x10 : 0)));
    put32(h + 28, (uint32_t)r->endReason);
    put32(h + 32, TTREC_CAP_SECONDS);
    put32(h + 36, (uint32_t)BtlSeq_PortClockSeconds());
    put32(h + 40, (uint32_t)resultFlags);
    put32(h + 44, (uint32_t)resultReason);
    put32(h + 48, (uint32_t)r->fighterCount);
    put32(h + 52, (uint32_t)r->realCount);
    snprintf(build, sizeof(build), "%s", TtRec_Build());
    memcpy(h + 56, build, strlen(build));
    p = h + 120;
    for (f = 0; f < TTREC_FIGHTERS; f++) {
        for (k = 0; k < 10; k++, p += 4) {
            put32(p, (uint32_t)r->slot[f][k]);
        }
    }
    for (k = 0; k < 16; k++, p += 4) { /* 360 */
        put32(p, (uint32_t)r->rules[k]);
    }
    for (k = 0; k < 4; k++, p += 4) { /* 424 */
        put32(p, (uint32_t)r->misc[k]);
    }
    put32(p, (uint32_t)r->rand0); /* 440 */
    put32(p + 4, (uint32_t)(r->rand0 >> 32));
    put32(p + 8, r->vu0);
    put32(p + 12, r->mtIndex);
    p += 16;
    for (k = 0; k < TTREC_MT_N; k++, p += 4) {
        put32(p, r->mt[k]);
    }
    memcpy(p, r->setup, TTREC_SETUP_SIZE); /* 2952 */
    p += TTREC_SETUP_SIZE;                 /* 4400 */
    put32(p, (uint32_t)r->textLen);
    memcpy(p + 4, r->text, (size_t)r->textLen);
    if (r->playback && sPlayMode == 1 && sPlayFight == 1) { /* (part 150) the playback's outcome */
        const unsigned char *rh = sPlay;
        printf("bt3: ttrec: playback summary: %d of %d recorded ticks played, %s; result recorded 0x%X / 0x%X, now 0x%X / 0x%X%s%c",
               sPlayEnd >= 0 ? sPlayEnd : r->count < sPlayCount ? r->count : sPlayCount, sPlayCount,
               sPlayOos < 0 ? "every tick identical" : "OUT OF SYNC", get32(rh + 40), get32(rh + 44), resultFlags, resultReason,
               sPlayOos < 0 ? "" : " (see the first difference above)", 10);
        if (sPlayOos >= 0) {
            printf("bt3: ttrec: playback: first difference at tick %d, %d ticks differ%c", sPlayOos, sPlayBad, 10);
        }
    }
    if (sDir[0] == 0) {
        return;
    }
    snprintf(path, sizeof(path), "%s/ttrec_%03d_%s.bt3r", sDir, r->number, r->playback ? "play" : "rec");
    fp = fopen(path, "wb");
    if (fp == 0) {
        printf("bt3: ttrec: cannot write %s%c", path, 10);
        return;
    }
    fwrite(h, 1, (size_t)(TTREC_HEADER_FIXED + 4 + textPad), fp);
    fwrite(r->buf, TTREC_TICK, (size_t)r->count, fp);
    fclose(fp);
    printf("bt3: ttrec: wrote %s: %d ticks, %d bytes, %d fighters, end reason %d%s, clock %d s, result 0x%X / 0x%X%c", path, r->count,
           TTREC_HEADER_FIXED + 4 + textPad + r->count * TTREC_TICK, r->fighterCount, r->endReason, r->truncated ? " (truncated)" : "",
           BtlSeq_PortClockSeconds(), resultFlags, resultReason, 10);
}

/* Top of each battle iteration (battle.c Battle_Loop, after a restart was handled). */
void Bt3TtRec_LoopTop(void) {
    int info, st, fight, tick;
    if (!TtRec_On()) {
        sTick = 0;
        return;
    }
    info = BtlChars_PortRecInfo();
    st = BtlSeq_GetState();
    fight = st >= 2 && st <= 4;
    sTick = 0;
    sTickRec = 0;
    sPhase = 0;
    memset(sIn, 0, sizeof(sIn));
    if (sCur != 0 && sCur->active && !fight) { /* the fight was left (victory scene, result menu, a restart) */
        sCur->active = 0;
        TtRec_Write(sCur);
        sCur = 0;
    }
    if (!Bt3TagTeam_Enabled() || !fight) {
        return;
    }
    tick = !(info & 2) && ((info & 1) || st == 2 || st == 3);
    if (!tick) {
        if (sCur != 0 && sCur->active && (info & 2) && sCur->pausedRun < 0xFFFF) {
            sCur->pausedRun++;
        }
        return;
    }
    if (!(info & 1)) { /* the fight's first tick: the roster is reset in this iteration (BtlChars_CheckStart) */
        TtRec *r = &sRec[BattleReplay_IsActive() ? 1 : 0];
        if (sCur != 0 && sCur->active) {
            sCur->active = 0;
            TtRec_Write(sCur);
        }
        r->count = 0;
        r->active = 1;
        r->stopped = r->endReason = r->truncated = r->haveHeader = 0;
        r->playback = BattleReplay_IsActive() != 0;
        r->number = ++sNumber;
        r->pausedRun = 0;
        sCur = r;
        if (sPlayMode == 1 && sPlayFight == 0 && !BattleReplay_IsActive()) { /* (part 150) the recording's fight starts */
            sPlayFight = 1;
            r->playback = 1;
            sPlayTick = 0;
            if (memcmp(Battle_GetSetup(), sPlay + 2952, TTREC_SETUP_SIZE) != 0) {
                int k = 0;
                while (k < TTREC_SETUP_SIZE && ((unsigned char *)Battle_GetSetup())[k] == sPlay[2952 + k]) {
                    k++;
                }
                printf("bt3: ttrec: playback REFUSED: this fight's battle setup is not the recording's (first difference at byte "
                       "0x%X): start the run with the recording's match%c", k, 10);
                sPlayStopped = 1; sPlayEnd = 0;
            } else {
                int f;
                for (f = 0; f < TTREC_FIGHTERS; f++) {
                    int ctrl = Bt3Match_Active() ? (Bt3Match_Present(f) ? (Bt3Match_Pad(f) >= 0 ? Bt3Match_Pad(f) : 9) : -1) : -2;
                    if (ctrl != (int)get32(sPlay + 120 + f * 40 + 4)) {
                        printf("bt3: ttrec: playback REFUSED: slot %d's controller is %d, the recording's %d%c", f, ctrl,
                               (int)get32(sPlay + 120 + f * 40 + 4), 10);
                        sPlayStopped = 1; sPlayEnd = 0;
                        break;
                    }
                }
            }
            if (!sPlayStopped) { /* the recording's generators at its first tick */
                int k;
                gPortRandNext = (unsigned long long)get32(sPlay + 440) | (unsigned long long)get32(sPlay + 444) << 32;
                gPortVu0R = get32(sPlay + 448);
                gRandIndex = (int32_t)get32(sPlay + 452);
                for (k = 0; k < TTREC_MT_N; k++) {
                    gRandState[k] = get32(sPlay + 456 + k * 4);
                }
                memcpy(sShadowMt, gRandState, sizeof(sShadowMt));
                sShadowIdx = gRandIndex;
                sShadowDraws = 0;
            }
        } else if (sPlayFight == 1) {
            sPlayFight = 2; /* (a later fight of the run is not played) */
        }
        if (r->playback && sSeed && sRec[0].haveHeader && BattleReplay_IsActive()) { /* (testing, R0) the fight's generators at its first tick */
            gPortRandNext = sRec[0].rand0;
            gPortVu0R = sRec[0].vu0;
            memcpy(gRandState, sRec[0].mt, sizeof(sRec[0].mt));
            gRandIndex = (int32_t)sRec[0].mtIndex;
        }
        r->rand0 = gPortRandNext;
        r->vu0 = gPortVu0R;
        r->mtIndex = (uint32_t)gRandIndex;
        memcpy(r->mt, gRandState, sizeof(r->mt));
        r->mtBase = gPortMtDraws;
    }
    if (sCur == 0 || !sCur->active || sCur->stopped) {
        return;
    }
    if (sCur->playback && sPlayMode == 1 && sPlayFight == 1 && !sPlayStopped) { /* (part 150) the recorded tick's generators */
        sPlayTick = sCur->count;
        if (sPlayTick >= sPlayCount) {
            sPlayStopped = 1;
            printf("bt3: ttrec: playback: the recording ends at tick %d%s; the fight goes on without it%c", sPlayCount,
                   (get32(sPlay + 24) & 4) ? " (a truncated recording)" : "", 10);
        } else {
            TtRec_PlayGenerators();
        }
    }
    if (sCur->playback && sForce && BattleReplay_IsActive() && sCur->count < sRec[0].count) { /* (testing, R0) the fight's rand() / VU0 R at this tick */
        const unsigned char *t = sRec[0].buf + sCur->count * TTREC_TICK;
        gPortRandNext = (unsigned long long)(t[16] | t[17] << 8 | t[18] << 16 | (uint32_t)t[19] << 24) |
                        (unsigned long long)(t[20] | t[21] << 8 | t[22] << 16 | (uint32_t)t[23] << 24) << 32;
        gPortVu0R = (uint32_t)(t[24] | t[25] << 8 | t[26] << 16 | (uint32_t)t[27] << 24);
        if (sForce == 2 && sCur->count < TTREC_TEST_MT_TICKS) { /* (=2: the twister too) */
            memcpy(gRandState, sTestMt[sCur->count], sizeof(sTestMt[0]));
            gRandIndex = (int32_t)sTestMtIndex[sCur->count];
        }
    }
    if (!sCur->playback && sForce == 2 && sCur->count < TTREC_TEST_MT_TICKS) { /* (testing) the fight's twister kept */
        memcpy(sTestMt[sCur->count], gRandState, sizeof(sTestMt[0]));
        sTestMtIndex[sCur->count] = (uint32_t)gRandIndex;
    }
    sPendRand = gPortRandNext;
    sPendVu0 = gPortVu0R;
    sPendMtIndex = (uint32_t)gRandIndex;
    sPendMtHash = TtRec_MtHash();
    sPendMtDraws = gPortMtDraws - sCur->mtBase;
    sTick = 1;
}

/* After the fighters' inputs were sampled (battle.c, phase 2): the tick's record. */
void Bt3TtRec_AfterInput(void) {
    unsigned char *t;
    int f, active = 0, clock;
    sPhase = 1;
    if (!sTick || sCur == 0 || !TtRec_On()) {
        return;
    }
    if (!sCur->haveHeader) {
        TtRec_TakeHeader(sCur);
    }
    t = sCur->buf + sCur->count * TTREC_TICK;
    memset(t, 0, TTREC_TICK);
    clock = BtlSeq_PortClockSeconds();
    sViewClock = clock; /* (part 151: the viewer's line) */
    put32(t, (uint32_t)sCur->count);
    put32(t + 4, (uint32_t)BtlChar_GetFrame());
    t[8] = (unsigned char)BtlSeq_GetState();
    t[9] = (unsigned char)(BtlChars_PortRecInfo() | (BattleReplay_IsActive() ? 0x10 : 0));
    put16(t + 12, sCur->pausedRun);
    put16(t + 14, (uint32_t)clock);
    put32(t + 16, (uint32_t)sPendRand);
    put32(t + 20, (uint32_t)(sPendRand >> 32));
    put32(t + 24, sPendVu0);
    put32(t + 28, sPendMtIndex);
    put32(t + 32, sPendMtHash);
    put32(t + 36, TtRec_Checksum());
    for (f = 0; f < TTREC_FIGHTERS; f++) {
        unsigned char *x = t + 40 + f * 16;
        put32(x, sIn[f].buttons);
        x[4] = sIn[f].stick[0];
        x[5] = sIn[f].stick[1];
        x[6] = sIn[f].flags;
        /* its target as this tick's input leaves it: a CPU's AI switches targets on its own (bt3_tagteam.c), which its
           buttons do not say (R0: the one thing a replay with every generator forced still got wrong) */
        x[7] = (unsigned char)(f < BtlChar_GetCount() ? Bt3TagTeam_GetOpponent(f) & 0xFF : 0xFF);
        if (sIn[f].flags & 1) {
            active |= 1 << f;
        }
    }
    t[10] = (unsigned char)active;
    put32(t + 136, sPendMtDraws); /* (format 2) the twister's draws since the first tick's top */
    sCur->pausedRun = 0;
    sTickRec = t;
    if (Bt3TtRec_Playing()) {
        TtRec_PlayCompare(t); /* (the fresh samples come later in the tick: they are played as recorded, never decided) */
    }
    sCur->count++;
    /* The cap: this tick is the last one recorded. (A fight decided by then -- a 480 s time-up, decided on the tick before the
       clock reads 480 -- goes on being recorded to its end: its clock no longer moves.) */
    if ((clock >= TTREC_CAP_SECONDS && (BattleResult_GetFlags() & 0x1F) == 0) || sCur->count >= TTREC_MAX_TICKS) {
        sCur->stopped = 1;
        sCur->endReason = sCur->count >= TTREC_MAX_TICKS ? 2 : 1;
        sCur->truncated = (BattleResult_GetFlags() & 0x1F) == 0;
        printf("bt3: ttrec: the recording stops at %d ticks (clock %d s)%s; the fight goes on%c", sCur->count, clock,
               sCur->truncated ? ", before the fight's end: truncated" : "", 10);
        TtRec_Write(sCur);
    }
}

/* A fighter's input record (btl_input.c BtlInput_BuildRecord, when it takes input). A second one in the same tick is the
   pad sampled again after a freeze (btl_char_mgr.c BtlChar_BeginFrame, new mechanics): kept apart, as "fresh". */
void Bt3TtRec_Input(int f, uint32_t buttons, unsigned char *stick, int cpu) {
    if (!sTick || f < 0 || f >= TTREC_FIGHTERS || !TtRec_On()) {
        return;
    }
    if (sPhase == 0) {
        sIn[f].buttons = buttons;
        sIn[f].stick[0] = stick[0];
        sIn[f].stick[1] = stick[1];
        sIn[f].flags |= 1 | (cpu ? 4 : 0);
    } else if (sTickRec != 0) {
        unsigned char *x = sTickRec + 40 + f * 16;
        x[6] |= 8;
        put32(x + 8, buttons);
        x[12] = stick[0];
        x[13] = stick[1];
        sTickRec[11] |= (unsigned char)(1 << f);
    }
}

/* A player's L3 target cycle (btl_input.c): L3 alone is not in the input record. */
void Bt3TtRec_L3(int f) {
    if (!sTick || f < 0 || f >= TTREC_FIGHTERS || !TtRec_On()) {
        return;
    }
    if (sPhase == 0) {
        sIn[f].flags |= 2;
    } else if (sTickRec != 0) {
        sTickRec[40 + f * 16 + 6] |= 0x10;
    }
}
