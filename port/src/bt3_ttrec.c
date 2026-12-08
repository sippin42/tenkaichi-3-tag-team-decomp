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
 * (part 180, TAS S2, the user's decision 10) No cap for a fight recorded while the Lab tools are on (gs/tas.c PortTas_On):
 * its buffer grows as needed (TtRec_Room), its header says cap 0, and it is also written, when it is left, to its own folder
 * <BT3_SAVES or saves>/lab_movies/ (never one of the Data Center's 20 slots). A recording whose header says cap 0 is played
 * back without the cap too. With the tools off nothing of this runs.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "port_release.h"

#define TTREC_FIGHTERS 6
#define TTREC_VERSION 2 /* (part 150: 2 adds the twister's draw count per tick; 1 is refused) */
/* (part 192) Format 3 = format 2 + the fight's team table in the header (an uneven table: 1 vs 5, 1 vs 4, 2 vs 4,
   BT3_TEAMS): per fighter slot[f][8] = the match layout's team of slot f (0 A, 1 B, -1 no fighter: what
   Bt3Match_SetRuntimeTeams takes) and slot[f][9] = 0x1000000 | team | side << 8 | member << 16 (the table the fight was
   played with, Bt3TagTeam_Team / _Side / _Member, checked at a playback's first tick); header flag 0x80. Only a fight
   with an uneven table is written as format 3: every other fight is written exactly as before (format 2, those words 0),
   so the files of the parity rule and the tests that compare their bytes are unchanged. Both formats are played. */
#define TTREC_VERSION_TEAMS 3
#define TTREC_VERSION_OK(v) ((v) == TTREC_VERSION || (v) == TTREC_VERSION_TEAMS)
#define TTREC_CAP_SECONDS 480
#define TTREC_MAX_TICKS (TTREC_CAP_SECONDS * 30 * 2) /* 480 s at 30 ticks a second, twice over for frozen time */
#define TTREC_TICK 140
#define TTREC_MT_N 624

/* the game's and the port's functions read here (all read only) */
extern int Bt3TagTeam_Enabled(void), Bt3TagTeam_Ffa(void), Bt3TagTeam_Absent(int f), Bt3TagTeam_RealFighterCount(void);
extern int Bt3TagTeam_Uneven(void); /* (part 162) */
extern int Bt3TagTeam_Team(int f), Bt3TagTeam_Side(int f), Bt3TagTeam_Member(int f); /* (part 192) */
extern int Bt3Match_TeamOf(int f);
extern int Bt3TagTeam_GetOpponent(int f);
extern int Bt3Match_Active(void), Bt3Match_FromEnv(void), Bt3Match_Present(int f), Bt3Match_Pad(int f), Bt3Match_IsHuman(int f);
extern int Bt3Match_Chara(int f), Bt3Match_Costume(int f), Bt3Match_NoAi(int f), Bt3Match_CpuSetting(void);
extern int Bt3NewMech_On(void), Bt3NewMech_ReviveOn(void), Bt3NewMech_FusionOn(void), Bt3NewMech_AssistCpuOn(void);
extern int Bt3NewMech_FusionFrames(void), Bt3NewMech_FusionBuffs(void), Bt3NewMech_LoneBuffs(void);
extern int Bt3Gameplay_MatchActive(void);
extern int Port_Setting(const char *name, int def);
extern int Port_NetActive(void), Port_NetSession(void);
extern int PortTas_On(void); /* (part 180) gs/tas.c: the Lab tools are on (never online) */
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
    int32_t resFlags, resReason, clockEnd; /* (part 154) the fight's result and clock when the recording was closed */
    int cap;             /* (part 180) ticks buf has room for (TTREC_MAX_TICKS: the static buffer; more: grown, Lab tools) */
    int nocap;           /* (part 180) recorded with the Lab tools on: no 480 s cap, header cap 0, a copy in lab_movies */
    int rerecords;       /* (part 180) saved states loaded into this recording's timeline (text line lab_rerecords=N) */
} TtRec;

static unsigned char sBuf[2][TTREC_MAX_TICKS * TTREC_TICK];
static int sRerecMax, sRerecPre; /* (part 180) re-records in this battle; those made before the fight's first tick */

/* (part 180) Room for `ticks` ticks in r's buffer: the static one first, then the C library's (host memory, never the
   game's state), only for a recording without the cap. 1 when there is room. */
static int TtRec_Room(TtRec *r, int ticks) {
    unsigned char *p;
    int cap;
    if (ticks <= r->cap) {
        return 1;
    }
    cap = r->cap + r->cap / 2;
    cap = cap < ticks ? ticks : cap;
    if (r->buf == sBuf[0] || r->buf == sBuf[1]) {
        p = (unsigned char *)malloc((size_t)cap * TTREC_TICK);
        if (p != 0) {
            memcpy(p, r->buf, (size_t)r->cap * TTREC_TICK);
        }
    } else {
        p = (unsigned char *)realloc(r->buf, (size_t)cap * TTREC_TICK);
    }
    if (p == 0) {
        printf("bt3: ttrec: no memory for %d ticks%c", ticks, 10);
        return 0;
    }
    r->buf = p;
    r->cap = cap;
    return 1;
}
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
        /* (part 154, R4) every Tag Team fight is recorded, in memory: "View Replay Data" plays it in the viewer and "Save
           Replay Data" keeps it in a Tag Team slot of the Data Center. Its own file only with BT3_TTREC (testing). */
        sOn = 1;
        if (d != 0 && d[0] != 0) {
            strncpy(sDir, d, sizeof(sDir) - 1);
            sDir[sizeof(sDir) - 1] = 0;
        }
        sSeed = getenv("BT3_TEST_RPL_SEED") != 0 && getenv("BT3_TEST_RPL_SEED")[0] == '1';
        sForce = getenv("BT3_TEST_RPL_FORCE") != 0 ? atoi(getenv("BT3_TEST_RPL_FORCE")) : 0;
        sRec[0].buf = sBuf[0];
        sRec[1].buf = sBuf[1];
        sRec[0].cap = sRec[1].cap = TTREC_MAX_TICKS;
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
static unsigned char sPlayFixed[TTREC_PLAY_MAX];
static unsigned char *sPlay = sPlayFixed; /* (part 180: a longer recording, made without the cap, gets a larger buffer) */
static size_t sPlayCap = TTREC_PLAY_MAX;
static int sPlayMode;    /* 0 none, 1 a recording to play, -1 refused */
static int sPlayInit;
static int sPlayStopped;  /* refused at the start, the end of the recording, or a mismatch with another build's recording */
static int sPlayFight;    /* the fight being played was started (only the run's first Tag Team fight is played) */
static int sPlayCount, sPlayHsize, sPlayOtherBuild, sPlayOos = -1, sPlayBad;
static int sPlayTick;     /* the tick being played */
static int sPlayEnd = -1; /* ticks played when the playback stopped before the recording's end */
static uint32_t sShadowMt[TTREC_MT_N], sShadowDraws;
static int32_t sShadowIdx;
static char sPlayEnv[8][48];
static int sPlayN;        /* (part 154) the bytes of the recording in sPlay */
static int sPlayFromDc;   /* (part 154) it was chosen in the Data Center's Tag Team page */
static int sPlayAgain;    /* (part 166) "Fight Again" was picked in the viewer: 1 picked, 2 the battle restarted (viewer off) */
static int sViewF, sViewFast, sViewClock, sViewInit, sViewEvery, sViewFrames; /* (the viewer, below) */
static int sViewHide;     /* (part 187) SELECT hid the viewer's line (for the rest of the run: not reset by a new replay) */
static int sViewSide;     /* (part 192) the followed fighter's side (the team table: 1 vs 5 has team B on fighters 2 / 4) */
static int sPlayEndSaid;  /* (part 192) the end pause was announced (once per playback) */
static int sBattleNo, sRec0Battle = -1, sCanSave; /* (part 154) battles left; the one sRec[0] was recorded in; it may be saved */
static int sDcOn;         /* (part 154) the Data Center's replay list is up (its overlay, gs/ui.cpp) */
static int sTasNoRec;     /* (part 174) a TAS state was loaded in this battle: nothing is recorded until it is left */

static uint32_t get32(const unsigned char *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* (part 180) Room for n bytes in sPlay (a recording without the cap can be longer than the static buffer). */
static void TtRec_PlayRoom(size_t n) {
    unsigned char *p;
    if (n <= sPlayCap) {
        return;
    }
    p = (unsigned char *)malloc(n);
    if (p == 0) {
        printf("bt3: ttrec: playback: no memory for %u bytes%c", (unsigned)n, 10);
        return;
    }
    memcpy(p, sPlay, sPlayCap);
    if (sPlay != sPlayFixed) {
        free(sPlay);
    }
    sPlay = p;
    sPlayCap = n;
}

/* (part 180) Reads a recording file into sPlay (made larger first when the file is); the bytes read. */
static int TtRec_PlayRead(FILE *fp) {
    long size = -1;
    if (fseek(fp, 0, SEEK_END) == 0) {
        size = ftell(fp);
    }
    fseek(fp, 0, SEEK_SET);
    if (size > 0) {
        TtRec_PlayRoom((size_t)size);
    }
    return (int)fread(sPlay, 1, sPlayCap, fp);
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
static int TtRec_PlayParse(int n, const char *what);
void Bt3TtRec_PlayInit(void) {
    const char *path;
    FILE *fp;
    int n;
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
    n = TtRec_PlayRead(fp);
    fclose(fp);
    TtRec_PlayParse(n, path);
}

/* (part 154) The rules of the recording in sPlay as temporary environment overrides of this run (bt3_newmech.c reads them
   first; never the user's settings), and their removal (an empty value is "not set" there) once its fight is over. */
static const char *const kPlayEnvNames[7] = {"BT3_NEW_MECH", "BT3_REVIVE", "BT3_FUSION", "BT3_ASSIST_CPU", "BT3_FUSION_TIME",
                                             "BT3_FUSION_BUFFS", "BT3_LONE_BUFFS"};
static int sPlayEnvKept; /* the run's own values of those variables are kept in sPlayEnvWas (put back afterwards) */
static char sPlayEnvWas[7][40];
static int sPlayEnvHad[7];

static void TtRec_PlayRules(void) {
    const unsigned char *rules = sPlay + 360;
    if (!sPlayEnvKept) {
        int k;
        for (k = 0; k < 7; k++) {
            const char *v = getenv(kPlayEnvNames[k]);
            sPlayEnvHad[k] = v != 0;
            snprintf(sPlayEnvWas[k], sizeof(sPlayEnvWas[k]), "%s", v != 0 ? v : "");
        }
        sPlayEnvKept = 1;
    }
    TtRec_PlayEnv(0, "BT3_NEW_MECH", (int)get32(rules));
    TtRec_PlayEnv(1, "BT3_REVIVE", (int)get32(rules + 4));
    TtRec_PlayEnv(2, "BT3_FUSION", (int)get32(rules + 8));
    TtRec_PlayEnv(3, "BT3_ASSIST_CPU", (int)get32(rules + 12));
    TtRec_PlayEnv(4, "BT3_FUSION_TIME", get32(rules + 16) == 1800 ? 60 : get32(rules + 16) == 0 ? 0 : 30);
    TtRec_PlayEnv(5, "BT3_FUSION_BUFFS", (int)get32(rules + 20));
    TtRec_PlayEnv(6, "BT3_LONE_BUFFS", (int)get32(rules + 24));
}

static void TtRec_PlayRulesClear(void) {
    int k;
    if (getenv("BT3_TTREC_PLAY") != 0 || !sPlayEnvKept) {
        return; /* (the test harness: its overrides stay for the run; or nothing was overridden) */
    }
    for (k = 0; k < 7; k++) { /* (the run's own value back; "NAME=" where it had none: an empty value is "not set" there) */
        snprintf(sPlayEnv[k], sizeof(sPlayEnv[k]), "%s=%s", kPlayEnvNames[k], sPlayEnvHad[k] ? sPlayEnvWas[k] : "");
        putenv(sPlayEnv[k]);
    }
    sPlayEnvKept = 0;
}

/* Gets the playback of sPlay (n bytes read) ready for the next Tag Team fight: the checks of format 2 (an older one is
   refused, another build's played with a warning, decision 4), the rules, the state. 1 when it will be played. */
static int TtRec_PlayParse(int n, const char *what) {
    int ver;
    sPlayMode = -1;
    if (n < TTREC_HEADER_FIXED + 4 || memcmp(sPlay, "BT3TTRP", 8) != 0) {
        printf("bt3: ttrec: playback: %s is not a Tag Team recording%c", what, 10);
        return 0;
    }
    ver = (int)get32(sPlay + 8);
    if (!TTREC_VERSION_OK(ver) || get32(sPlay + 16) != TTREC_TICK) {
        printf("bt3: ttrec: playback: %s has format %d, this build plays formats %d and %d only: REFUSED%c", what, ver, TTREC_VERSION,
               TTREC_VERSION_TEAMS, 10);
        return 0;
    }
    sPlayHsize = (int)get32(sPlay + 12);
    sPlayCount = (int)get32(sPlay + 20);
    if (sPlayHsize < TTREC_HEADER_FIXED + 4 || sPlayHsize + sPlayCount * TTREC_TICK > n) {
        printf("bt3: ttrec: playback: %s is cut short: REFUSED%c", what, 10);
        return 0;
    }
    sPlayOtherBuild = strncmp((const char *)sPlay + 56, TtRec_Build(), 64) != 0;
    if (sPlayOtherBuild) {
        printf("bt3: ttrec: playback: WARNING: recorded by another build (\"%.64s\", this is \"%s\"): it stops at the first "
               "difference%c", (const char *)sPlay + 56, TtRec_Build(), 10);
    }
    TtRec_PlayRules();
    sPlayN = n;
    sPlayAgain = 0;
    sViewInit = 0; /* (the viewer starts afresh: fighter 0 followed, 1x) */
    sViewF = 0;
    sViewFast = 0;
    sViewFrames = 0;
    sPlayMode = 1;
    sPlayFight = 0;
    sPlayStopped = 0;
    sPlayOos = -1;
    sPlayBad = 0;
    sPlayEnd = -1;
    sPlayTick = 0;
    sPlayEndSaid = 0;
    printf("bt3: ttrec: playback of %s: %d ticks, %d fighters, flags 0x%X%s%c", what, sPlayCount, (int)get32(sPlay + 48),
           get32(sPlay + 24), (get32(sPlay + 24) & 4) ? " (truncated recording)" : "", 10);
    if (ver == TTREC_VERSION_TEAMS) { /* (part 192) */
        int f;
        printf("bt3: ttrec: playback: the recording's team table (format 3):");
        for (f = 0; f < TTREC_FIGHTERS; f++) {
            uint32_t t = get32(sPlay + 120 + f * 40 + 36);
            if ((int)get32(sPlay + 120 + f * 40 + 32) < 0) {
                printf(" %d=-", f);
            } else {
                printf(" %d=%c%d", f, ((t >> 8) & 0xFF) ? 'B' : 'A', (int)((t >> 16) & 0xFF));
            }
        }
        printf("%c", 10);
    }
    return 1;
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

/* ---- The replay viewer (part 151, R3; part 153: the game's own pause, R2 for 2x) ----
   While a recording is played back (BT3_TTREC_PLAY): ONE full-screen view following ONE fighter (decision 6), drawn as
   presentation only (btl_cam.c BtlCam_PortViewerDraw: the fight keeps its own views); the followed fighter switched among
   every fighter of the fight with L1 / R1 or Left / Right of controller 1 (fighters not in the fight skipped); R2 toggles 2x
   (the blanks' pace, plat_stub.c Port_SpeedMilli, decision 7); START is the game's own pause, with the pause menu of the
   game's "View Replay" (hud_0.c PauseMenu_GetMenu: part 153, the user's choice; the viewer's buttons are not read while
   it is open); a line at the bottom of the picture says which fighter is followed, the fight's time, and "OUT OF SYNC"
   when a tick did not match the recording (decision 10; gs/ui.cpp). None of it is the game's state (a pc_ file outside
   make_state.py's PORT_STATE) and none of it is read by the fight. Testing (headless): BT3_TEST_VIEW_EVERY=<n> the next
   fighter every n battle frames, BT3_TEST_VIEW_FAST=1 2x from the start. */
int Bt3TtRec_ViewerOn(void) {
    return sPlayMode == 1 && sPlayFight != 2 && sPlayAgain != 2;
}

/* (part 166, the user: "Fight Again" in the replay's pause fights again with the same configuration, as the game's own
   Fight Again does) battle_load.c BattleResult_Set, a restart reason (0x8000: "Fight Again" of a pause or result menu).
   The battle restarts as for any Fight Again (same battle setup, match slots and rules: nothing of them is touched); what
   is added is that a recording being played in the viewer is over from the restart on (Bt3TtRec_LoopTop: state 0), not
   from the new fight's first tick: before, its loading and entrance scenes still had the viewer (the "REPLAY" line with
   the replay's frozen clock, R2 = 2x, L1 / R1, START = the replay's pause menu). The playback's own end (its summary,
   rules, recording) is unchanged. */
void Bt3TtRec_FightAgain(void) {
    if (sPlayMode == 1 && sPlayFight != 2 && sPlayAgain == 0) {
        sPlayAgain = 1;
    }
}

int Bt3TtRec_ViewerFighter(void) {
    return sViewF;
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

/* Once a battle frame (battle.c, after the pads were read): the viewer's buttons (not while the game is paused: its pause
   menu has the pad then). */
void Bt3TtRec_ViewerKeys(void) {
    extern int Pad_IsPressed(int pad, unsigned mask);
    if (!Bt3TtRec_ViewerOn()) {
        return;
    }
    if (!sViewInit) {
        const char *e = getenv("BT3_TEST_VIEW_EVERY");
        sViewInit = 1;
        sViewEvery = e != 0 ? atoi(e) : 0;
        sViewFast = getenv("BT3_TEST_VIEW_FAST") != 0 && getenv("BT3_TEST_VIEW_FAST")[0] == '1';
        if (BtlChar_GetCount() > 0 && Bt3TagTeam_Absent(sViewF)) {
            TtRec_ViewerStep(1);
        }
    }
    sViewSide = Bt3TagTeam_Side(sViewF);
    if (BtlChars_PortRecInfo() & 2) { /* (the game's pause) */
        return;
    }
    sViewFrames++;
    if (Pad_IsPressed(0, 0x800 | 0x20)) { /* PAD_R1 | PAD_RIGHT: the next fighter */
        TtRec_ViewerStep(1);
    } else if (Pad_IsPressed(0, 0x400 | 0x80)) { /* PAD_L1 | PAD_LEFT: the previous one */
        TtRec_ViewerStep(-1);
    } else if (sViewEvery > 0 && sViewFrames % sViewEvery == 0) {
        TtRec_ViewerStep(1);
    }
    if (Pad_IsPressed(0, 0x200)) { /* PAD_R2: 2x / 1x (part 153, the user: R2, not SELECT) */
        sViewFast = !sViewFast;
    }
    if (Pad_IsPressed(0, 0x1)) { /* PAD_SELECT: the line below hidden / shown (part 187, the user: a button to hide the replay's
                                    controls line, SELECT; kept for the rest of the run) */
        sViewHide = !sViewHide;
    }
    sViewSide = Bt3TagTeam_Side(sViewF);
}
/* The line the viewer shows (gs/ui.cpp, the window's thread: plain numbers only). 0 when there is no viewer. */
int Bt3TtRec_ViewerText(char *text, int size, int *oosTick) {
    int s = sViewClock;
    /* (part 154: not over the menus nor the loading: sViewInit is set by the battle loop, on the game's thread) */
    if (!Bt3TtRec_ViewerOn() || sDcOn || !sViewInit) {
        return 0;
    }
    if (sViewHide) { /* (part 187) SELECT hid the line: nothing of it (the red "OUT OF SYNC" line still shows) */
        text[0] = 0;
    } else {
        snprintf(text, (size_t)size, "REPLAY   Fighter %d (team %c)   %d:%02d%s   L1 / R1: fighter   START: pause   R2: 2x   SELECT: hide",
                 sViewF, sViewSide ? 'B' : 'A', s / 60, s % 60, sViewFast ? "   2x" : ""); /* (part 192: the table's side) */
    }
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
        if (Bt3TagTeam_Uneven()) { /* (part 192, format 3) the team table: the match layout's team and the table itself */
            s[8] = Bt3Match_Present(f) ? Bt3Match_TeamOf(f) : -1;
            s[9] = 0x1000000 | (Bt3TagTeam_Team(f) & 0xFF) | (Bt3TagTeam_Side(f) & 0xFF) << 8 | (Bt3TagTeam_Member(f) & 0xFF) << 16;
        }
    }
    if (Bt3TagTeam_Uneven()) {
        r->flags |= 0x80; /* (part 192) an uneven team table (format 3) */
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

/* (part 154) The file's header of recording r into h (TTREC_HEADER_FIXED + 4 + TTREC_TEXT_MAX bytes at most); its size. */
/* (part 180) 1 when recording r has no 480 s cap: made with the Lab tools on, or the playback of such a recording. */
static int TtRec_NoCap(const TtRec *r) {
    return r->nocap || (r->playback && sPlayMode == 1 && get32(sPlay + 32) == 0);
}

static int TtRec_Header(TtRec *r, unsigned char *h) {
    char build[64], text[TTREC_TEXT_MAX];
    unsigned char *p;
    int f, k, textPad, resultFlags = r->resFlags, resultReason = r->resReason, textLen = r->textLen;

    memcpy(text, r->text, (size_t)textLen);
    if (r->rerecords > 0 && textLen < TTREC_TEXT_MAX - 40) { /* (part 180) re-records: one more line of the text block */
        textLen += snprintf(text + textLen, (size_t)(TTREC_TEXT_MAX - textLen), "lab_rerecords=%d\n", r->rerecords);
    }
    textPad = (textLen + 3) & ~3;
    memset(h, 0, TTREC_HEADER_FIXED + 4 + textPad);
    memcpy(h, "BT3TTRP", 8);
    put32(h + 8, (r->flags & 0x80) ? TTREC_VERSION_TEAMS : TTREC_VERSION); /* (part 192: 3 only with an uneven team table) */
    put32(h + 12, (uint32_t)(TTREC_HEADER_FIXED + 4 + textPad));
    put32(h + 16, TTREC_TICK);
    put32(h + 20, (uint32_t)r->count);
    put32(h + 24, (uint32_t)(r->flags | (r->truncated ? 4 : 0) | ((resultFlags & 0x1F) != 0 ? 8 : 0) | (r->playback ? 0x10 : 0)));
    put32(h + 28, (uint32_t)r->endReason);
    put32(h + 32, TtRec_NoCap(r) ? 0 : TTREC_CAP_SECONDS); /* (part 180: 0 = recorded without the cap) */
    put32(h + 36, (uint32_t)r->clockEnd);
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
    put32(p, (uint32_t)textLen);
    memcpy(p + 4, text, (size_t)textLen);
    return TTREC_HEADER_FIXED + 4 + textPad;
}

static void Bt3TtRec_TestSave(TtRec *r);
static void TtRec_LabMovie(TtRec *r, const unsigned char *h, int hsize);
static void TtRec_Write(TtRec *r) {
    static unsigned char h[TTREC_HEADER_FIXED + TTREC_TEXT_MAX + 4];
    char path[512];
    int hsize, resultFlags, resultReason;
    FILE *fp;

    if (!r->haveHeader) {
        return;
    }
    r->resFlags = resultFlags = BattleResult_GetFlags();
    r->resReason = resultReason = BattleResult_GetReason();
    r->clockEnd = BtlSeq_PortClockSeconds();
    hsize = TtRec_Header(r, h);
    if (!r->playback) {
        Bt3TtRec_TestSave(r); /* (testing: BT3_TEST_TTSAVE_SLOT) */
        if (r->nocap && r->count > 0) {
            TtRec_LabMovie(r, h, hsize); /* (part 180) a recording made with the Lab tools on: its own folder */
        }
    }
    if (r->playback && sPlayMode == 1 && sPlayFight == 1) { /* (part 150) the playback's outcome */
        const unsigned char *rh = sPlay;
        printf("bt3: ttrec: playback summary: %d of %d recorded ticks played, %s; result recorded 0x%X / 0x%X, now 0x%X / 0x%X%s%c",
               sPlayEnd >= 0 ? sPlayEnd : r->count < sPlayCount ? r->count : sPlayCount, sPlayCount,
               sPlayOos < 0 ? "every tick identical" : "OUT OF SYNC", get32(rh + 40), get32(rh + 44), resultFlags, resultReason,
               sPlayOos < 0 ? "" : " (see the first difference above)", 10);
        if (sPlayOos >= 0) {
            printf("bt3: ttrec: playback: first difference at tick %d, %d ticks differ%c", sPlayOos, sPlayBad, 10);
        }
        if (!r->active) { /* (part 154) the playback's fight is over: its result screens follow, its rules go */
            sPlayFight = 3;
            TtRec_PlayRulesClear();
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
    fwrite(h, 1, (size_t)hsize, fp);
    fwrite(r->buf, TTREC_TICK, (size_t)r->count, fp);
    fclose(fp);
    printf("bt3: ttrec: wrote %s: %d ticks, %d bytes, %d fighters, end reason %d%s, clock %d s, result 0x%X / 0x%X%c", path, r->count,
           hsize + r->count * TTREC_TICK, r->fighterCount, r->endReason, r->truncated ? " (truncated)" : "",
           r->clockEnd, resultFlags, resultReason, 10);
}

/* (part 154) The first byte where two battle setups differ, -1 when they are the same; the loader's own words of each
   member (BattleMember data / buf[2], include/battle/battle.h: heap blocks given at every battle's load, which a setup read
   from a file brings stale, as the game's own replays do) are not compared: they differ from one run to the next. */
static int TtRec_SetupDiff(const unsigned char *a, const unsigned char *b) {
    int k;
    for (k = 0; k < TTREC_SETUP_SIZE; k++) {
        if (k >= 0xC0 && k < 0xC0 + 2 * 0x270) {
            int inSide = (k - 0xC0) % 0x270;
            if (inSide >= 4 && inSide < 4 + 5 * 0x64 && (inSide - 4) % 0x64 >= 0x58) {
                continue;
            }
        }
        if (a[k] != b[k]) {
            return k;
        }
    }
    return -1;
}

/* (part 192, the user: "deberia abrirte el menu de pausa como lo hace el juego en las replays normales") 1 when the viewer
   plays a recording that has nothing more to play while its fight goes on: its last recorded tick was played (a truncated
   recording: the 480 s cap, a cut Lab movie), or the playback stopped at a difference (a recording of another build) or
   was refused at its first tick. Before, the fight then went on live with the players' fighters standing (part 187). */
static int TtRec_PlayOver(void) {
    static int off = -1;
    if (off < 0) { /* (testing) BT3_TEST_NO_ENDPAUSE=1: as before part 192 (the fight goes on live, the players standing) */
        off = getenv("BT3_TEST_NO_ENDPAUSE") != 0 && getenv("BT3_TEST_NO_ENDPAUSE")[0] == '1';
    }
    return !off && sPlayMode == 1 && sPlayFight == 1 && sPlayAgain == 0 && Bt3TtRec_ViewerOn() && !BattleReplay_IsActive() &&
           (sPlayStopped || (sCur != 0 && sCur->playback && sCur->count >= sPlayCount));
}

/* (part 192) The fight state's iteration after the recording's end, at the loop's top (before anything of the iteration
   runs, so no live fight frame is played): the replay's own pause menu opens on controller 1, as START opens it (hud_0.c
   PauseMenu_GetMenu: "Continue Replay / End Replay" for a Data Center replay, the "View Replay" pause after a fight). Its
   items leave as they always do; "Continue Replay" closes it and it opens again at the next iteration: there is nothing
   to continue. */
static void TtRec_EndPause(void) {
    extern int PauseMenu_PortOpen(int pad); /* src/battle/hud_0.c: 1 when it opened it now */
    if (!sPlayStopped) {
        sPlayStopped = 1;
        printf("bt3: ttrec: playback: the recording ends at tick %d%s; the fight goes on without it%c", sPlayCount,
               (get32(sPlay + 24) & 4) ? " (a truncated recording)" : "", 10);
    }
    if (PauseMenu_PortOpen(0) && !sPlayEndSaid) {
        sPlayEndSaid = 1;
        printf("bt3: ttrec: viewer: the recording is over (%d of %d ticks played): the replay's pause menu is open (Continue "
               "Replay opens it again)%c", sCur != 0 && sCur->playback ? sCur->count : 0, sPlayCount, 10);
    }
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
    if (sPlayAgain == 1 && st == 0) {
        sPlayAgain = 2; /* (part 166) the restart of "Fight Again": the viewer is over */
        printf("bt3: ttrec: Fight Again: the replay viewer ends with the restart; a new fight with the same setup%c", 10);
    }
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
    /* (part 192) A fight of an uneven team table (1 vs 5 / 1 vs 4 / 2 vs 4 / BT3_TEAMS) is recorded too (part 162 left it
       out: the header had no team table): its header stores the table (format 3, TtRec_TakeHeader). */
    if (st == 3 && TtRec_PlayOver()) {
        TtRec_EndPause(); /* (part 192) the recording is over before the fight: the replay's pause menu */
        info = BtlChars_PortRecInfo();
    }
    tick = !(info & 2) && ((info & 1) || st == 2 || st == 3);
    if (!tick) {
        if (sCur != 0 && sCur->active && (info & 2) && sCur->pausedRun < 0xFFFF) {
            sCur->pausedRun++;
        }
        return;
    }
    if (!(info & 1) && sTasNoRec) {
        return; /* (part 174) a TAS state was loaded in this battle: no recording until the battle is left (Bt3TtRec_TasLoaded) */
    }
    if (!(info & 1)) { /* the fight's first tick: the roster is reset in this iteration (BtlChars_CheckStart) */
        /* (part 154) a playback is recorded in sRec[1]: sRec[0] keeps the last fight played, "Save Replay Data"'s source */
        TtRec *r = &sRec[BattleReplay_IsActive() || (sPlayMode == 1 && sPlayFight == 0) ? 1 : 0];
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
        if (r == &sRec[0]) {
            sRec0Battle = sBattleNo; /* (part 154: the battle whose fight "Save Replay Data" keeps) */
        }
        if (sPlayMode == 1 && sPlayFight == 0 && !BattleReplay_IsActive()) { /* (part 150) the recording's fight starts */
            sPlayFight = 1;
            r->playback = 1;
            sPlayTick = 0;
            if (TtRec_SetupDiff((const unsigned char *)Battle_GetSetup(), sPlay + 2952) >= 0) {
                int k = TtRec_SetupDiff((const unsigned char *)Battle_GetSetup(), sPlay + 2952);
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
                /* (part 192) the team table: format 3's must be this fight's; format 2 was recorded with the parity rule */
                for (f = 0; f < TTREC_FIGHTERS && !sPlayStopped; f++) {
                    uint32_t want = get32(sPlay + 8) == TTREC_VERSION_TEAMS ? get32(sPlay + 120 + f * 40 + 36) : 0;
                    uint32_t now = Bt3TagTeam_Uneven() ? 0x1000000 | (Bt3TagTeam_Team(f) & 0xFF) | (Bt3TagTeam_Side(f) & 0xFF) << 8 |
                                                          (Bt3TagTeam_Member(f) & 0xFF) << 16 : 0;
                    if (want != now) {
                        printf("bt3: ttrec: playback REFUSED: fighter %d's team / side / member is 0x%06X, the recording's 0x%06X "
                               "(0 = the parity rule): another team table%c", f, now & 0xFFFFFF, want & 0xFFFFFF, 10);
                        sPlayStopped = 1; sPlayEnd = 0;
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
        } else if (sPlayFight == 1 || sPlayFight == 3) {
            sPlayFight = 2; /* (a later fight of the run is not played: "Fight Again" after a replay is a fight) */
            sPlayAgain = 0;
            TtRec_PlayRulesClear();
        }
        if (r->playback && sSeed && sRec[0].haveHeader && BattleReplay_IsActive()) { /* (testing, R0) the fight's generators at its first tick */
            gPortRandNext = sRec[0].rand0;
            gPortVu0R = sRec[0].vu0;
            memcpy(gRandState, sRec[0].mt, sizeof(sRec[0].mt));
            gRandIndex = (int32_t)sRec[0].mtIndex;
        }
        r->nocap = !r->playback && PortTas_On(); /* (part 180) the Lab tools on: no cap, a copy in lab_movies */
        r->rerecords = r->playback ? 0 : sRerecPre; /* (part 180) states loaded before this first tick (into the intro) */
        if (!r->playback) {
            sRerecPre = 0;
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
    if (!sCur->nocap && !sCur->playback && PortTas_On()) {
        sCur->nocap = 1; /* (part 180) the Lab tools turned on during the fight: no cap from now on */
    }
    if (sCur->count >= sCur->cap && !TtRec_Room(sCur, sCur->count + 1)) {
        /* (part 180; only without the cap: with it the recording stops at the static buffer's end, below) */
        sCur->stopped = 1;
        sCur->endReason = 2;
        sCur->truncated = (BattleResult_GetFlags() & 0x1F) == 0;
        printf("bt3: ttrec: the recording stops at %d ticks (no memory for more); the fight goes on%c", sCur->count, 10);
        TtRec_Write(sCur);
        return;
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
    if (!TtRec_NoCap(sCur) && /* (part 180: not without the cap, the Lab tools) */
        ((clock >= TTREC_CAP_SECONDS && (BattleResult_GetFlags() & 0x1F) == 0) || sCur->count >= TTREC_MAX_TICKS)) {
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

/* ---- The Data Center's Tag Team replays and "View / Save Replay Data" (part 154, R4) ----
   The user's decisions (tagteam_pc_port/REPLAYS_RECON.md, 2026-11-19): 20 slots of Tag Team recordings in a folder of their
   own (<BT3_SAVES or saves>/tagteam_replays/slot_NN.bt3r, this file's format 2: never the game's card files, never McFlow);
   saving over a slot replaces it (no delete). The game's 7 replay slots, their files and their format are not touched.
   - "View Replay Data" after a Tag Team fight (battle_load.c BattleResult_Set, reason 0x10000): that fight's recording
     (sRec[0], kept in memory for every Tag Team fight) is played back in the viewer, not the game's two-track replay (which
     does not replay a Tag Team fight, R0). The battle restarts as for "Fight Again" and the recording drives it.
   - "Save Replay Data" after a Tag Team fight: the replay list opens on the Tag Team page (menu_za_d.c) and the slot
     chosen gets sRec[0].
   - The Data Center's Tag Team page: a slot chosen is read into sPlay, its fight set up (the battle setup and the 6-slot
     match setup of its header) and the battle started; its pause and result menus are the game's for a replay loaded
     from the Data Center (hud_0.c: gPauseMenuReplayPlay), which go back to the replay list. */
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define TTREC_MKDIR(p) _mkdir(p)
#else
#define TTREC_MKDIR(p) mkdir(p, 0755)
#endif
#define TTREC_SLOTS 20
extern void Bt3Match_SetRuntime(const int *ctrl, const int *chara, const int *costume, int level);
extern void Bt3Match_SetRuntimeFfa(int on), Bt3Match_ClearRuntime(void);
extern void Battle_ClearWork(void), BattleReplay_SetActive(int active);
static int sDcPage, sDcSlot, sDcLock, sDcSave;
static struct {
    int state;         /* 0 empty, 1 a recording this build plays, 2 a file it cannot play */
    char line[112];    /* what the slot holds (the overlay's line) */
} sDcInfo[TTREC_SLOTS];

static void TtRec_SlotPath(int slot, char *out, size_t size, int make) {
    const char *root = getenv("BT3_SAVES") != 0 ? getenv("BT3_SAVES") : "saves";
    char dir[480];
    snprintf(dir, sizeof(dir), "%s/tagteam_replays", root);
    if (make) {
        TTREC_MKDIR(root);
        TTREC_MKDIR(dir);
    }
    snprintf(out, size, "%s/slot_%02d.bt3r", dir, slot + 1);
}

/* (part 180, TAS S2) A recording made with the Lab tools on (no cap) is also written, when it is left, to
   <BT3_SAVES or saves>/lab_movies/movie_<date>_<time>_<number>.bt3r (this format 2; never a Data Center slot). Each time
   a fight is left with the tools on gives one file: a fight left, a state of it loaded and the fight left again gives two
   (the timeline as it was each time). */
#include <time.h>
static void TtRec_LabMovie(TtRec *r, const unsigned char *h, int hsize) {
    const char *root = getenv("BT3_SAVES") != 0 ? getenv("BT3_SAVES") : "saves";
    char dir[480], stamp[32], path[560], tmp[570];
    time_t now = time(0);
    struct tm *tm = localtime(&now);
    FILE *fp;
    int k, ok;
    snprintf(dir, sizeof(dir), "%s/lab_movies", root);
    TTREC_MKDIR(root);
    TTREC_MKDIR(dir);
    if (tm == 0 || strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", tm) == 0) {
        snprintf(stamp, sizeof(stamp), "%u", (unsigned)now);
    }
    for (k = 1; k < 100; k++) { /* (another file of the same second and number: a suffix) */
        if (k == 1) {
            snprintf(path, sizeof(path), "%s/movie_%s_%03d.bt3r", dir, stamp, r->number);
        } else {
            snprintf(path, sizeof(path), "%s/movie_%s_%03d_%d.bt3r", dir, stamp, r->number, k);
        }
        fp = fopen(path, "rb");
        if (fp == 0) {
            break;
        }
        fclose(fp);
    }
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    fp = fopen(tmp, "wb");
    if (fp == 0) {
        printf("bt3: ttrec: cannot write %s%c", tmp, 10);
        return;
    }
    ok = fwrite(h, 1, (size_t)hsize, fp) == (size_t)hsize && fwrite(r->buf, TTREC_TICK, (size_t)r->count, fp) == (size_t)r->count;
    ok = fclose(fp) == 0 && ok;
    if (!ok || rename(tmp, path) != 0) {
        remove(tmp);
        printf("bt3: ttrec: writing the Lab movie %s failed%c", path, 10);
        return;
    }
    printf("bt3: ttrec: Lab movie written: %s, %d ticks, %d bytes, re-records %d%c", path, r->count, hsize + r->count * TTREC_TICK,
           r->rerecords, 10);
}

/* 1 when the battle just left had a Tag Team fight recorded (sRec[0]): "Save Replay Data" saves it in a Tag Team slot. */
int Bt3TtRec_CanSave(void) {
    return sCanSave && sRec[0].haveHeader && sRec[0].count > 0;
}

/* Writes recording r into Tag Team slot `slot` (0..19), replacing what it held. 1 when written. */
static int TtRec_SaveTo(TtRec *r, int slot) {
    static unsigned char h[TTREC_HEADER_FIXED + TTREC_TEXT_MAX + 4];
    char path[512], tmp[520];
    int hsize, ok;
    FILE *fp;
    if (slot < 0 || slot >= TTREC_SLOTS || !r->haveHeader || r->count <= 0 || r->active) {
        return 0;
    }
    TtRec_SlotPath(slot, path, sizeof(path), 1);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    hsize = TtRec_Header(r, h);
    fp = fopen(tmp, "wb");
    if (fp == 0) {
        printf("bt3: ttrec: cannot write %s%c", tmp, 10);
        return 0;
    }
    ok = fwrite(h, 1, (size_t)hsize, fp) == (size_t)hsize && fwrite(r->buf, TTREC_TICK, (size_t)r->count, fp) == (size_t)r->count;
    ok = fclose(fp) == 0 && ok;
    if (ok) {
        remove(path); /* (Windows: rename does not replace) */
        ok = rename(tmp, path) == 0;
    }
    if (!ok) {
        remove(tmp);
        printf("bt3: ttrec: saving Tag Team slot %d failed (%s)%c", slot + 1, path, 10);
        return 0;
    }
    printf("bt3: ttrec: Tag Team replay saved in slot %d: %s, %d ticks, %d bytes%c", slot + 1, path, r->count,
           hsize + r->count * TTREC_TICK, 10);
    return 1;
}

/* The Tag Team page's confirm in save mode (menu_za_d.c). */
int Bt3TtRec_SaveSlot(int slot) {
    if (!Bt3TtRec_CanSave()) {
        return 0;
    }
    return TtRec_SaveTo(&sRec[0], slot);
}

/* (testing) BT3_TEST_TTSAVE_SLOT=<1..20>: each Tag Team fight played is saved in that slot once it is over. */
static void Bt3TtRec_TestSave(TtRec *r) {
    const char *e = getenv("BT3_TEST_TTSAVE_SLOT");
    if (e != 0 && e[0] != 0 && !r->active && r == &sRec[0]) {
        TtRec_SaveTo(r, atoi(e) - 1);
    }
}

/* Reads slot `slot`'s header for the list: the chips (10: team A's fighters 0 / 2 / 4, then team B's 1 / 3 / 5; 0xA4 the
   game's empty member) and the overlay's line. 0 empty, 1 a recording this build plays, 2 a file it cannot play. */
int Bt3TtRec_ScanSlot(int slot, int *chara10) {
    static unsigned char h[TTREC_HEADER_FIXED + 4 + TTREC_TEXT_MAX]; /* (part 180: and the text block, for lab_rerecords) */
    char path[512], rerec[32];
    FILE *fp;
    int n, k, f, players = 0, cpus = 0, sideN[2] = {0, 0}, clock, win, ffa;
    if (slot < 0 || slot >= TTREC_SLOTS) {
        return 0;
    }
    for (k = 0; k < 10; k++) {
        chara10[k] = 0xA4;
    }
    sDcInfo[slot].state = 0;
    sDcInfo[slot].line[0] = 0;
    TtRec_SlotPath(slot, path, sizeof(path), 0);
    fp = fopen(path, "rb");
    if (fp == 0) {
        return 0;
    }
    n = (int)fread(h, 1, sizeof(h), fp);
    fclose(fp);
    if (n < TTREC_HEADER_FIXED + 4 || memcmp(h, "BT3TTRP", 8) != 0 || !TTREC_VERSION_OK((int)get32(h + 8)) || get32(h + 16) != TTREC_TICK) {
        sDcInfo[slot].state = 2;
        snprintf(sDcInfo[slot].line, sizeof(sDcInfo[slot].line), "Format %d: this version cannot play it",
                 n >= 12 && memcmp(h, "BT3TTRP", 8) == 0 ? (int)get32(h + 8) : 0);
        return 2;
    }
    for (f = 0; f < TTREC_FIGHTERS; f++) {
        const unsigned char *s = h + 120 + f * 40;
        int chara = (int)get32(s + 12), side = f & 1, member = f / 2;
        if (!get32(s)) {
            continue;
        }
        if (get32(h + 8) == TTREC_VERSION_TEAMS) { /* (part 192) format 3: the fight's own team table (1 vs 5: B on 2 / 4) */
            side = (int)((get32(s + 36) >> 8) & 0xFF) != 0;
            member = (int)((get32(s + 36) >> 16) & 0xFF);
            member = member < 0 || member > 4 ? 4 : member;
        }
        sideN[side]++;
        if (get32(s + 8)) {
            players++;
        } else {
            cpus++;
        }
        chara10[side * 5 + member] = chara >= 0 && chara < 0xA4 ? chara : 0xA4;
    }
    {   /* (part 155) the chips from the header's battle setup, as the game's own replays have them (its sides' members in
           order: member m of side s is fighter s + 2 m). The match setup's characters above are only a fallback: a fight of
           the Tag Team menu leaves the leaders' (fighters 0 / 1) at -1 there, the team select giving them in the setup. */
        const unsigned char *setup = h + 2952;
        int s, m;
        for (s = 0; s < 2; s++) {
            const unsigned char *side = setup + 0xC0 + s * 0x270;
            int count = (int)get32(side);
            if (count < 1 || count > 5) {
                continue;
            }
            for (m = 0; m < 5; m++) {
                int f = s + 2 * m, chara = (int)get32(side + 4 + m * 0x64);
                int here = m < count && (f >= TTREC_FIGHTERS || get32(h + 120 + f * 40) != 0);
                if (get32(h + 8) == TTREC_VERSION_TEAMS) { /* (part 192) format 3: member m of side s by the header's table */
                    int g;
                    for (g = 0, here = 0; g < TTREC_FIGHTERS; g++) {
                        uint32_t t = get32(h + 120 + g * 40 + 36);
                        here |= m < count && get32(h + 120 + g * 40) != 0 && (int)((t >> 8) & 0xFF) == s && (int)((t >> 16) & 0xFF) == m;
                    }
                }
                chara10[s * 5 + m] = here && chara >= 0 && chara < 0xA4 ? chara : 0xA4;
            }
        }
    }
    clock = (int)get32(h + 36);
    win = (int)get32(h + 40);
    ffa = get32(h + 388) != 0;
    rerec[0] = 0;
    {   /* (part 180, decision 9) the re-records of a recording made with the Lab tools (its text block's lab_rerecords=N) */
        int len = (int)get32(h + TTREC_HEADER_FIXED), i;
        const char *key = "lab_rerecords=";
        len = len < 0 ? 0 : len > n - (TTREC_HEADER_FIXED + 4) ? n - (TTREC_HEADER_FIXED + 4) : len;
        for (i = 0; i + 14 < len; i++) {
            const char *t = (const char *)h + TTREC_HEADER_FIXED + 4 + i;
            if ((i == 0 || t[-1] == '\n') && memcmp(t, key, 14) == 0) {
                int v = atoi(t + 14);
                if (v > 0) {
                    snprintf(rerec, sizeof(rerec), "   %d re-record%s", v, v == 1 ? "" : "s");
                }
                break;
            }
        }
    }
    snprintf(sDcInfo[slot].line, sizeof(sDcInfo[slot].line), "%s %d vs %d   %d player%s, %d COM   %d:%02d   %s%s%s",
             ffa ? "Free-for-all" : "Tag Team", sideN[0], sideN[1], players, players == 1 ? "" : "s", cpus, clock / 60,
             clock % 60, ffa ? ((win & 0x1F) ? "Finished" : "Not finished") :
             (win & 1) ? "Team A won" : (win & 2) ? "Team B won" : (win & 4) ? "Draw" : "Not finished", rerec,
             strncmp((const char *)h + 56, TtRec_Build(), 64) != 0 ? "   (another version)" : "");
    sDcInfo[slot].state = 1;
    return 1;
}

/* The Tag Team page's confirm (menu_za_d.c): slot `slot` is read and its fight set up; the battle that follows plays it in
   the viewer. 1 when it will be played. */
static int TtRec_LoadPath(const char *path, const char *what, int exact);
int Bt3TtRec_LoadSlot(int slot) {
    char path[512], what[64];
    if (slot < 0 || slot >= TTREC_SLOTS || !TtRec_On()) {
        return 0;
    }
    TtRec_SlotPath(slot, path, sizeof(path), 0);
    snprintf(what, sizeof(what), "Tag Team slot %d", slot + 1);
    return TtRec_LoadPath(path, what, 0);
}

/* (part 183, TAS S3) This build's name in a recording's header (bytes 56..119): a Lab movie or a saved state of another
   build is refused (gs/tas.c). */
const char *Bt3TtRec_BuildId(void) {
    static char id[64];
    static volatile int ready;
    if (!ready) { /* (asked by the window's thread too: its own copy, written once) */
        snprintf(id, sizeof(id), "release %d %s %s", PORT_RELEASE, __DATE__, __TIME__);
        ready = 1;
    }
    return id;
}

/* (part 183, TAS S3: "Open movie" of the Lab panel, gs/ui.cpp + gs/tas.c) The Data Center's replay list asks, each frame it
   takes input (menu_za_d.c): a Lab movie chosen in the panel is read and its fight set up as a Tag Team slot's is, and the
   battle that follows plays it in the viewer. 1 = it will be played (the list is left as for a slot); 0 = nothing chosen;
   -1 = refused (the message is on the screen: another build's movie, a damaged file). */
int Bt3TtRec_LabMovieTake(void) {
    extern int PortTas_MovieTake(char *path, int size);
    extern void PortTas_Say(const char *text);
    char path[512];
    if (!PortTas_MovieTake(path, (int)sizeof(path))) {
        return 0;
    }
    if (!TtRec_On()) {
        return -1;
    }
    return TtRec_LoadPath(path, "the Lab movie", 1) ? 1 : -1;
}

/* Reads recording `path` and sets its fight up (the Data Center's slots; part 183: a Lab movie, exact = 1: only one of
   this build is played, else refused with the message on the screen). 1 when it will be played. */
static int TtRec_LoadPath(const char *path, const char *what, int exact) {
    extern void PortTas_Say(const char *text);
    FILE *fp;
    int n, f, matched = 0;
    int ctrl[TTREC_FIGHTERS], chara[TTREC_FIGHTERS], costume[TTREC_FIGHTERS];
    fp = fopen(path, "rb");
    if (fp == 0) {
        if (exact) {
            PortTas_Say("The movie file cannot be read: not played");
        }
        return 0;
    }
    n = TtRec_PlayRead(fp);
    fclose(fp);
    if (exact && (n < TTREC_HEADER_FIXED + 4 || memcmp(sPlay, "BT3TTRP", 8) != 0 || !TTREC_VERSION_OK((int)get32(sPlay + 8)) ||
                  get32(sPlay + 16) != TTREC_TICK || (int)get32(sPlay + 12) + (int)get32(sPlay + 20) * TTREC_TICK > n)) {
        printf("bt3: ttrec: %s %s is not a whole recording of this format: refused%c", what, path, 10);
        PortTas_Say("The movie file is damaged or of another format: not played");
        return 0;
    }
    if (exact && strncmp((const char *)sPlay + 56, TtRec_Build(), 64) != 0) {
        printf("bt3: ttrec: %s %s was recorded by another build (\"%.64s\", this is \"%s\"): refused (a movie plays exactly only "
               "with the build and rules it was recorded with)%c", what, path, (const char *)sPlay + 56, TtRec_Build(), 10);
        PortTas_Say("This movie was recorded with another version of the game: it would not play the same. Not played");
        return 0;
    }
    if (!TtRec_PlayParse(n, what)) {
        sPlayMode = 0;
        if (exact) {
            PortTas_Say("The movie file is damaged or of another format: not played");
        }
        return 0;
    }
    for (f = 0; f < TTREC_FIGHTERS; f++) {
        const unsigned char *s = sPlay + 120 + f * 40;
        ctrl[f] = (int)get32(s + 4);
        chara[f] = (int)get32(s + 12);
        costume[f] = (int)get32(s + 16);
        matched |= ctrl[f] != -2;
    }
    if (matched) { /* the fight's 6 slots (the Tag Team menu's, or a test's BT3_MATCH) */
        Bt3Match_SetRuntime(ctrl, chara, costume, (int)get32(sPlay + 424));
        Bt3Match_SetRuntimeFfa((int)get32(sPlay + 388));
        if (get32(sPlay + 8) == TTREC_VERSION_TEAMS) { /* (part 192) format 3: the fight's team layout (1 vs 5, 1 vs 4, 2 vs 4) */
            extern void Bt3Match_SetRuntimeTeams(const int *team);
            int team[TTREC_FIGHTERS];
            for (f = 0; f < TTREC_FIGHTERS; f++) {
                team[f] = (int)get32(sPlay + 120 + f * 40 + 32);
            }
            Bt3Match_SetRuntimeTeams(team);
        }
        {   /* (part 192) the fight's team table from that layout: a replay loaded here does not go through the battle setup's
               BattleSetup_FinishEx (its setup is the header's), where a fight's table is built; with the parity rule this
               gives the identity table it already had */
            extern void Bt3TagTeam_BuildTeams(void);
            if (get32(sPlay + 8) == TTREC_VERSION_TEAMS || Bt3TagTeam_Uneven()) { /* (format 2 with the parity table: untouched) */
                Bt3TagTeam_BuildTeams();
            }
        }
    } else if (!Bt3TagTeam_Enabled()) { /* (a Tag Team fight of the setting alone: it needs the setting on) */
        printf("bt3: ttrec: playback: %s was a Tag Team fight without a match setup: turn Tag Team on to play it%c", what, 10);
        if (exact) {
            PortTas_Say("This movie needs the Tag Team setting on: not played");
        }
        TtRec_PlayRulesClear();
        sPlayMode = 0;
        return 0;
    }
    Battle_ClearWork(); /* (as the game's own load does, McFlow mode 6) */
    memcpy(Battle_GetSetup(), sPlay + 2952, TTREC_SETUP_SIZE);
    BattleReplay_SetActive(0);
    sPlayFromDc = 1;
    return 1;
}

/* "View Replay Data" (battle_load.c BattleResult_Set): 1 when the fight to show is a Tag Team one, armed here. */
int Bt3TtRec_ArmViewReplay(void) {
    if (!TtRec_On() || (getenv("BT3_TTREC_PLAY") != 0 && sPlayMode != 1)) {
        return 0;
    }
    if (sCur != 0 && sCur->active) {
        sCur->active = 0;
        TtRec_Write(sCur);
        sCur = 0;
    }
    if (sPlayMode == 1 && sPlayFight != 2) { /* the fight shown was a recording: the same recording again */
        int fromDc = sPlayFromDc;
        if (!TtRec_PlayParse(sPlayN, "the replay")) {
            return 0;
        }
        sPlayFromDc = fromDc;
        return 1;
    }
    if (sRec[0].haveHeader && sRec[0].count > 0 && sRec0Battle == sBattleNo) { /* the fight just played */
        int hsize;
        TtRec_PlayRoom((size_t)(TTREC_HEADER_FIXED + 4 + TTREC_TEXT_MAX) + (size_t)sRec[0].count * TTREC_TICK); /* (part 180) */
        hsize = TtRec_Header(&sRec[0], sPlay);
        memcpy(sPlay + hsize, sRec[0].buf, (size_t)sRec[0].count * TTREC_TICK);
        if (!TtRec_PlayParse(hsize + sRec[0].count * TTREC_TICK, "the fight just played")) {
            return 0;
        }
        sPlayFromDc = 0;
        return 1;
    }
    return 0;
}

/* 1 while the viewer shows a recording chosen in the Data Center (hud_0.c: the game's pause menu for such a replay). */
int Bt3TtRec_FromDataCenter(void) {
    return sPlayFromDc && Bt3TtRec_ViewerOn();
}

/* The battle is left (battle.c Battle_Main): its fight can be saved; the viewer and the recording's rules end with it. */
void Bt3TtRec_BattleEnd(void) {
    if (sCur != 0 && sCur->active && TtRec_On()) {
        sCur->active = 0;
        TtRec_Write(sCur);
        sCur = 0;
    }
    sCanSave = sRec[0].haveHeader && sRec[0].count > 0 && sRec0Battle == sBattleNo && !sTasNoRec;
    if (sTasNoRec) {
        printf("bt3: ttrec: the battle is left: recording again from the next fight (a saved state had been loaded in this one)%c", 10);
    }
    sTasNoRec = 0;
    sRerecMax = sRerecPre = 0; /* (part 180) */
    sBattleNo++;
    sViewInit = 0; /* (the viewer's line is not shown over what follows) */
    if (sPlayMode != 0 && getenv("BT3_TTREC_PLAY") == 0) {
        sPlayMode = 0;
        sPlayFight = 0;
        TtRec_PlayRulesClear();
        if (sPlayFromDc) {
            Bt3Match_ClearRuntime();
            printf("bt3: ttrec: the Data Center's Tag Team replay is over%c", 10);
        }
    }
    sPlayFromDc = 0;
    sPlayAgain = 0;
}

/* The replay list's state (menu_za_d.c, each frame it is drawn; active 0 when it is left). */
void Bt3TtRec_DcSet(int active, int page, int slot, int lock, int save) {
    sDcOn = active;
    sDcPage = page;
    sDcSlot = slot;
    sDcLock = lock;
    sDcSave = save;
}

/* 1 while the replay list is up (gs/ui.cpp). */
int Bt3TtRec_DcOn(void) {
    return sDcOn;
}

/* (part 183) 1 while the replay list is up to play replays (not to save one): a Lab movie chosen now plays at once. */
int Bt3TtRec_DcPlayList(void) {
    return sDcOn && !sDcSave;
}

/* The replay list's overlay (gs/ui.cpp, the window's thread): the page's title, the slot's line, the buttons. 0 when the
   list is not up. */
int Bt3TtRec_DcText(char *title, int tsize, char *line, int lsize, char *keys, int ksize) {
    int slot = sDcSlot;
    if (!sDcOn) {
        return 0;
    }
    slot = slot < 0 ? 0 : slot >= TTREC_SLOTS ? TTREC_SLOTS - 1 : slot;
    if (!sDcPage) {
        title[0] = 0;
        line[0] = 0;
        snprintf(keys, (size_t)ksize, "%s", sDcLock ? "" : "L1 / R1: Tag Team replays");
        return 1;
    }
    snprintf(title, (size_t)tsize, "TAG TEAM REPLAYS   slot %d / %d", slot + 1, TTREC_SLOTS);
    snprintf(line, (size_t)lsize, "%s", sDcInfo[slot].state != 0 ? sDcInfo[slot].line : "Empty");
    if (sDcSave) {
        snprintf(keys, (size_t)ksize, "%s", sDcInfo[slot].state != 0 ? "Save here: replaces this replay" : "Save here");
    } else {
        snprintf(keys, (size_t)ksize, "%s", "L1 / R1: original replays");
    }
    return 1;
}

/* (part 166, testing: BT3_TEST_PAUSE_PICK, hud_0.c PauseMenu_PortTestFightStart) A fight's configuration at the start of
   its fight state, one line: the battle setup (a hash without the loader's per-load words, as TtRec_SetupDiff; then its
   mode, music, time limit, stage and both sides' first members), the 6 match slots (controller, character, costume), the
   team table and the gameplay rules. Two fights with the same configuration print the same line. */
void Bt3TtRec_TestLogConfig(int fight) {
    const unsigned char *s = (const unsigned char *)Battle_GetSetup();
    extern int Bt3TagTeam_Team(int f);
    uint32_t h = 2166136261u;
    int k, f;
    for (k = 0; k < TTREC_SETUP_SIZE; k++) {
        if (k >= 0xC0 && k < 0xC0 + 2 * 0x270) {
            int inSide = (k - 0xC0) % 0x270;
            if (inSide >= 4 && inSide < 4 + 5 * 0x64 && (inSide - 4) % 0x64 >= 0x58) {
                continue;
            }
        }
        h = (h ^ s[k]) * 16777619u;
    }
    printf("bt3: test: fight %d config: setup %08X (mode %d music %d time %d stage %d) slots", fight, h, (int)get32(s + 8),
           (int)get32(s + 12), (int)get32(s + 16), (int)get32(s + 0x1C));
    for (f = 0; f < TTREC_FIGHTERS; f++) {
        printf(" %d:%d/%d/%d/t%d%s", f, Bt3Match_Active() ? (Bt3Match_Present(f) ? Bt3Match_Pad(f) : -1) : -2, Bt3Match_Chara(f),
               Bt3Match_Costume(f), Bt3TagTeam_Team(f), Bt3TagTeam_Absent(f) ? "-" : "");
    }
    printf(" fighters %d tagteam %d ffa %d uneven %d rules %d %d %d %d %d %d %d cpu %d%c", BtlChar_GetCount(), Bt3TagTeam_Enabled(),
           Bt3TagTeam_Ffa(), Bt3TagTeam_Uneven(), Bt3NewMech_On(), Bt3NewMech_ReviveOn(), Bt3NewMech_FusionOn(), Bt3NewMech_AssistCpuOn(),
           Bt3NewMech_FusionFrames(), Bt3NewMech_FusionBuffs(), Bt3NewMech_LoneBuffs(), Bt3Match_CpuSetting(), 10);
}

/* ---- TAS savestates, S1 (part 174, tagteam_pc_port/TAS_SAVESTATES_RECON.md) ----
   (part 180: since S2 a slot carries a copy of the recorder, Bt3TtRec_TasSave / TasLoad below; this is left for a state
   loaded without one: gs/tas.c's BT3_TAS_TEST_BLANK experiment, or no memory for the copy.)
   The recorder is not the game's state. So a TAS state loaded in a battle without a copy of the recorder ends that
   battle's recording: the fight being recorded is dropped (never written, never offered by "View / Save Replay Data"), the
   fight recorded before it in this battle too (a Fight Again's earlier fight: the timeline it records is not the one
   played now), and nothing is recorded again until the battle is left. A replay played back is never touched. */
static void TtRec_DropBattle(int quiet);
void Bt3TtRec_TasLoaded(void) {
    TtRec_DropBattle(0);
}
/* (part 213) The training scenario runner (bt3_trainer.c) put its own snapshot back (a cycle's restart): the same as a
   TAS state loaded without a copy of the recorder, without the line (a scenario's fight is never a replay). */
void Bt3TtRec_TrainerLoaded(void) {
    TtRec_DropBattle(1);
}
/* (part 213) The fighters' checksum of the recorder's ticks (TtRec_Checksum), for the scenario runner's clips. */
uint32_t Bt3TtRec_TickChecksum(void) {
    return TtRec_Checksum();
}
static void TtRec_DropBattle(int quiet) {
    int dropped = 0;
    if (sCur != 0 && sCur->active && !sCur->playback) {
        dropped = sCur->count;
    }
    if (sCur == 0 || !sCur->playback) {
        if (sCur == &sRec[0] || sRec0Battle == sBattleNo) {
            sRec[0].active = 0;
            sRec[0].haveHeader = 0;
            sRec[0].count = 0;
            sRec0Battle = -1;
        }
        sCur = 0;
        sTick = 0;
        sTickRec = 0;
    }
    if (!quiet && (!sTasNoRec || dropped)) {
        printf("bt3: ttrec: a saved state was loaded: this battle's Tag Team recording is dropped (%d ticks; not saved, not "
               "offered by View / Save Replay Data) and nothing is recorded until the battle is left)%c",
               dropped, 10);
    }
    sTasNoRec = 1;
}

/* 1 while a replay is played back (the Tag Team viewer / Data Center, or the game's own): no TAS save then (part 180: a
   load only through Bt3TtRec_TasCheck, read only). */
int Bt3TtRec_TasReplay(void) {
    return sPlayMode == 1 || BattleReplay_IsActive() != 0;
}

/* ---- TAS savestates, S2: the movie (part 180, tagteam_pc_port/TAS_SAVESTATES_RECON.md 5.6) ----
   The recorder is still not the game's state (no hash, no rollback): a TAS slot (gs/tas.c) keeps a copy of it next to the
   game's state, taken at the slot's save (the top of a battle iteration: whole ticks), and puts it back at the slot's load:
   - while a fight is recorded (the normal case): a load is a RE-RECORD: sRec[0] becomes the slot's recording, cut at the
     slot's tick (what was recorded after it is dropped), and goes on from there; its re-record count goes up by one (a line
     lab_rerecords=N of the text block: format 2 unchanged). The recording of the fight as finally played is the one
     "View / Save Replay Data", BT3_TTREC and the Lab movie file get. A slot taken before the fight's first tick (or with
     no recording of this battle) holds no recording: its load drops the recording in progress and the next first tick
     starts a new one, as when a fight starts.
   - while a Tag Team replay is played (the viewer / Data Center / BT3_TTREC_PLAY: read only): saving stays refused (S1);
     a load only when the slot's recorded ticks are a beginning of the replay (each tick's checksum, byte 36, equal); then
     the replay goes on from the slot's tick exactly (its recording, tick number and twister brought back with the slot);
     else it is refused with a message (the user's decision 6). The game's own replay: still no saving or loading.
   Slot layout: TtTasSlot, then the recording's ticks (count x TTREC_TICK). */
typedef struct {
    int movie;         /* the slot holds this battle's recording (rec + its ticks) */
    int cur;           /* that recording was going on (its fight in progress) */
    int tasNoRec;
    int shadowOk;      /* the twister at the slot's tick (for a replay going on from it), as a playback keeps it */
    uint32_t shadowMt[TTREC_MT_N], shadowDraws;
    int32_t shadowIdx;
    TtRec rec;         /* (rec.buf / rec.cap not used) */
} TtTasSlot;

static TtRec *TtRec_TasMovie(void) {
    if (sRec0Battle == sBattleNo && sRec[0].haveHeader && !sRec[0].playback) {
        return &sRec[0];
    }
    return 0;
}

/* The bytes a slot's copy of the recorder takes now (gs/tas.c do_save, before Bt3TtRec_TasSave). */
size_t Bt3TtRec_TasSize(void) {
    TtRec *m;
    TtRec_On();
    m = TtRec_TasMovie();
    return sizeof(TtTasSlot) + (m != 0 ? (size_t)m->count * TTREC_TICK : 0);
}

/* A slot's save (gs/tas.c do_save, at the top of a battle iteration; never while a replay plays): the recorder into buf
   (Bt3TtRec_TasSize bytes). Nothing of the recorder changes. */
void Bt3TtRec_TasSave(void *buf) {
    TtTasSlot *s = (TtTasSlot *)buf;
    TtRec *m = TtRec_TasMovie();
    memset(s, 0, sizeof(*s));
    s->tasNoRec = sTasNoRec;
    if (m == 0) {
        return;
    }
    s->movie = 1;
    s->rec = *m;
    s->rec.buf = 0;
    s->cur = sCur == m && m->active;
    memcpy(s + 1, m->buf, (size_t)m->count * TTREC_TICK);
    if (s->cur) { /* the twister at this tick's top: as recorded for it (its draws since the first tick's top) */
        s->shadowOk = 1;
        memcpy(s->shadowMt, gRandState, sizeof(s->shadowMt));
        s->shadowIdx = gRandIndex;
        s->shadowDraws = gPortMtDraws - m->mtBase;
    }
}

/* Before a slot is loaded (gs/tas.c act): 1 = it may be; 0 = refused, with the message in text. buf may be 0 (a slot
   without a copy of the recorder). */
int Bt3TtRec_TasCheck(const void *buf, int slotNo, char *text, int size) {
    const TtTasSlot *s = (const TtTasSlot *)buf;
    const unsigned char *ticks;
    int k;
    if (BattleReplay_IsActive()) {
        snprintf(text, (size_t)size, "No saving or loading of states while a replay plays");
        return 0;
    }
    if (sPlayMode != 1) {
        return 1; /* (recording: any state of this fight is a re-record) */
    }
    if (sPlayFight == 2 || (sPlayStopped && sPlayEnd >= 0)) { /* (a later fight; a replay refused or stopped at a difference) */
        snprintf(text, (size_t)size, "No loading of states: this replay is not playing");
        return 0;
    }
    if (s == 0 || !s->movie || s->rec.count <= 0 || s->rec.count > sPlayCount) {
        snprintf(text, (size_t)size, "Slot %d holds a state of another replay or fight: not loaded", slotNo);
        return 0;
    }
    ticks = (const unsigned char *)(s + 1);
    for (k = 0; k < s->rec.count; k++) {
        if (get32(ticks + k * TTREC_TICK + 36) != get32(sPlay + sPlayHsize + k * TTREC_TICK + 36)) {
            printf("bt3: ttrec: slot %d's recording is not this replay's from tick %d on (of its %d)%c", slotNo, k, s->rec.count, 10);
            snprintf(text, (size_t)size, "Slot %d holds a state of another replay or fight: not loaded", slotNo);
            return 0;
        }
    }
    return 1;
}

/* After a slot was loaded (gs/tas.c after_load, the game's state already back): the recorder from the slot. 1 = a
   re-record, 2 = a replay goes on from the slot (read only), 0 = no room (the recording is dropped, as Bt3TtRec_TasLoaded). */
int Bt3TtRec_TasLoad(const void *buf) {
    const TtTasSlot *s = (const TtTasSlot *)buf;
    const unsigned char *ticks = (const unsigned char *)(s + 1);
    TtRec *r;
    unsigned char *b;
    int cap, number;
    TtRec_On();
    sTick = 0;
    sTickRec = 0;
    sPhase = 0;
    if (sPlayMode == 1) { /* read only (Bt3TtRec_TasCheck: the slot's ticks begin this replay) */
        r = &sRec[1];
        if (!TtRec_Room(r, s->rec.count)) {
            Bt3TtRec_TasLoaded();
            return 0;
        }
        b = r->buf;
        cap = r->cap;
        number = r->number;
        *r = s->rec;
        r->buf = b;
        r->cap = cap;
        r->number = number;
        r->playback = 1;
        r->nocap = 0;
        r->rerecords = 0;
        memcpy(b, ticks, (size_t)s->rec.count * TTREC_TICK);
        if (s->cur) {
            r->active = 1;
            r->stopped = r->endReason = r->truncated = 0;
            sCur = r;
            if (sPlayFight == 3) {
                TtRec_PlayRules(); /* (the replay's fight had ended: its rules again) */
            }
            sPlayFight = 1;
        } else {
            r->active = 0;
            sCur = 0;
            if (sPlayFight == 1) {
                TtRec_PlayRulesClear();
            }
            sPlayFight = 3;
        }
        if (s->shadowOk) {
            memcpy(sShadowMt, s->shadowMt, sizeof(sShadowMt));
            sShadowIdx = s->shadowIdx;
            sShadowDraws = s->shadowDraws;
        }
        sPlayStopped = 0;
        sPlayOos = -1;
        sPlayBad = 0;
        sPlayEnd = -1;
        sPlayTick = r->count;
        printf("bt3: ttrec: a saved state was loaded during the replay: it goes on from tick %d of %d%s%c", r->count, sPlayCount,
               s->cur ? "" : " (the fight's end)", 10);
        return 2;
    }
    /* recording: a re-record */
    sRerecMax = (s->movie && s->rec.rerecords > sRerecMax ? s->rec.rerecords : sRerecMax) + 1;
    sTasNoRec = s->tasNoRec;
    if (!s->movie) {
        if (sCur == &sRec[0] || sRec0Battle == sBattleNo) {
            sRec[0].active = 0;
            sRec[0].haveHeader = 0;
            sRec[0].count = 0;
            sRec0Battle = -1;
        }
        sCur = 0;
        sRerecPre = sRerecMax;
        printf("bt3: ttrec: a saved state was loaded (re-record %d): it holds no recording of this battle; the recording "
               "starts again at the fight's first tick%c", sRerecMax, 10);
        return 1;
    }
    r = &sRec[0];
    if (!TtRec_Room(r, s->rec.count)) {
        Bt3TtRec_TasLoaded();
        return 0;
    }
    b = r->buf;
    cap = r->cap;
    *r = s->rec;
    r->buf = b;
    r->cap = cap;
    r->playback = 0;
    r->nocap = 1;
    r->rerecords = sRerecMax;
    memcpy(b, ticks, (size_t)s->rec.count * TTREC_TICK);
    if (s->cur) {
        r->active = 1;
        r->stopped = r->endReason = r->truncated = 0;
        sCur = r;
    } else {
        r->active = 0;
        sCur = 0;
    }
    sRec0Battle = sBattleNo;
    sRerecPre = 0;
    printf("bt3: ttrec: a saved state was loaded (re-record %d): the recording goes on from tick %d%s%c", sRerecMax, r->count,
           s->cur ? "" : " (the fight's end: recorded as it was then)", 10);
    return 1;
}

/* The battle's number (counted at each battle left): a TAS slot remembers the battle it was taken in. */
int Bt3TtRec_BattleNo(void) {
    return sBattleNo;
}

/* What a fight is set up with outside the game's state (the port's match setup and settings) and its battle setup, as one
   number: a TAS slot of a fight with another number is not loaded (S1: no overrides yet). The battle setup without the
   loader's per-load words (as TtRec_SetupDiff), the 6 match slots, the team rules and the settings / environment lines of a
   recording's text block. */
static unsigned TtRec_ConfigKeyEx(int trainer);
unsigned Bt3TtRec_ConfigKey(void) {
    return TtRec_ConfigKeyEx(0);
}

/* (part 222, training menu B2) The key a training clip is recorded and played with (port/src/bt3_trainer.c): the same,
   without the settings lines that cannot change a training technique's fight: the sound volumes ("effects",
   "stage_sounds"), the drawing ("frame_skip") and the pace ("game_speed"), and the two the technique's fight sets itself
   whatever the setting says ("new_mechanics": always off there, the clip checks it on its own; "tagteam": the fight is
   always the match setup's 1 vs 1, and whether Tag Team is on is still in the key, Bt3TagTeam_Enabled). So a player's
   volume or speed setting does not refuse the menu's clips. */
unsigned Bt3TtRec_ConfigKeyTrainer(void) {
    return TtRec_ConfigKeyEx(1);
}

static unsigned TtRec_ConfigKeyEx(int trainer) {
    static TtRec t;
    static const char *const kSkip[] = {"effects=", "stage_sounds=", "frame_skip=", "game_speed=", "new_mechanics=", "tagteam="};
    const unsigned char *s = (const unsigned char *)Battle_GetSetup();
    uint32_t h = 2166136261u;
    int k, f;
    for (k = 0; k < TTREC_SETUP_SIZE; k++) {
        if (k >= 0xC0 && k < 0xC0 + 2 * 0x270) {
            int inSide = (k - 0xC0) % 0x270;
            if (inSide >= 4 && inSide < 4 + 5 * 0x64 && (inSide - 4) % 0x64 >= 0x58) {
                continue;
            }
        }
        h = (h ^ s[k]) * 16777619u;
    }
    for (f = 0; f < TTREC_FIGHTERS; f++) {
        h = fnv(h, (uint32_t)(Bt3Match_Active() ? (Bt3Match_Present(f) ? Bt3Match_Pad(f) : -1) : -2));
        h = fnv(h, (uint32_t)Bt3Match_Chara(f));
        h = fnv(h, (uint32_t)Bt3Match_Costume(f));
        h = fnv(h, (uint32_t)Bt3Match_NoAi(f));
        h = fnv(h, (uint32_t)Bt3TagTeam_Absent(f));
    }
    h = fnv(h, (uint32_t)(Bt3TagTeam_Enabled() | Bt3TagTeam_Ffa() << 1 | Bt3TagTeam_Uneven() << 2 | Bt3Match_FromEnv() << 3));
    h = fnv(h, (uint32_t)Bt3Match_CpuSetting());
    TtRec_Text(&t);
    for (k = 0; k < t.textLen; k++) {
        if (trainer && (k == 0 || t.text[k - 1] == '\n')) { /* (a line the trainer's key leaves out: up to its end) */
            int j, skip = 0;
            for (j = 0; j < (int)(sizeof(kSkip) / sizeof(kSkip[0])); j++) {
                if (strncmp(t.text + k, kSkip[j], strlen(kSkip[j])) == 0) {
                    skip = 1;
                }
            }
            if (skip) {
                while (k < t.textLen && t.text[k] != '\n') {
                    k++;
                }
                continue;
            }
        }
        h = (h ^ (unsigned char)t.text[k]) * 16777619u;
    }
    if (trainer && getenv("BT3_TRAINER_KEYDUMP") != NULL) { /* (part texto16, testing) what the training key was made of */
        printf("trainer keydump: key %08X text [", (unsigned)h);
        for (k = 0; k < t.textLen; k++) {
            printf("%c", t.text[k] == '\n' ? ';' : t.text[k]);
        }
        printf("] setup:");
        for (k = 0; k < TTREC_SETUP_SIZE; k++) {
            printf("%s%02X", k % 32 == 0 ? "\ntrainer keydump setup " : "", s[k]);
        }
        printf("\ntrainer keydump slots:");
        for (f = 0; f < TTREC_FIGHTERS; f++) {
            printf(" [%d %d %d %d %d]", Bt3Match_Active() ? (Bt3Match_Present(f) ? Bt3Match_Pad(f) : -1) : -2, Bt3Match_Chara(f),
                   Bt3Match_Costume(f), Bt3Match_NoAi(f), Bt3TagTeam_Absent(f));
        }
        printf(" flags %d cpu %d%c", Bt3TagTeam_Enabled() | Bt3TagTeam_Ffa() << 1 | Bt3TagTeam_Uneven() << 2 | Bt3Match_FromEnv() << 3,
               Bt3Match_CpuSetting(), 10);
    }
    return h;
}

/* (part 188, Lab savestates anywhere: tagteam_pc_port/TAS_SAVESTATES_RECON.md section 13) A Lab state taken outside a
   battle's iterations (the menus, a battle's loading, another mode's fight: gs/tas.c, at the top of a blank) holds no
   recording; its load leaves the battle being played, if any, as "Return to the menus" would, but without writing it:
   the fight being recorded is dropped (its timeline is not the one played now), the battle counter goes on (a slot of
   the battle that was left is no longer "this battle"), the re-records and the "no recording" mark of that battle end,
   no replay of it is offered to save, and the Data Center list's overlay is off until the list (if the state is in it)
   is drawn again. A replay played back is never touched (gs/tas.c refuses such a load while one plays). */
void Bt3TtRec_TasLeave(void) {
    int dropped = 0;
    if (sCur != 0 && sCur->active && !sCur->playback) {
        dropped = sCur->count;
    }
    if (sCur == 0 || !sCur->playback) {
        if (sCur == &sRec[0] || sRec0Battle == sBattleNo) {
            sRec[0].active = 0;
            sRec[0].haveHeader = 0;
            sRec[0].count = 0;
        }
        sRec0Battle = -1;
        sCur = 0;
    }
    sTick = 0;
    sTickRec = 0;
    sPhase = 0;
    sTasNoRec = 0;
    sRerecMax = sRerecPre = 0;
    sCanSave = 0;
    sBattleNo++;
    sViewInit = 0;
    sDcOn = 0;
    if (dropped > 0) {
        printf("bt3: ttrec: a saved state of the menus was loaded: the fight being recorded is dropped (%d ticks; not saved, "
               "not offered by View / Save Replay Data); the next fight records from its first tick%c", dropped, 10);
    }
}

/* (part 188) 1 when a slot's copy of the recorder (Bt3TtRec_TasSave's) holds a recording of its battle. */
int Bt3TtRec_TasMovieIn(const void *buf) {
    return buf != 0 && ((const TtTasSlot *)buf)->movie != 0;
}
