#include "common.h"
#include "battle/btl_ai_mgr.h"
#include "battle/battle.h"
#include "battle/btl_seq.h"
#include "sys/heap.h"
#include "sys/rand.h"
#ifdef PORT
#include "bt3_tagteam.h"
#endif
#ifdef PORT
/* (part 100, ROADMAP §2 "the AI reacts to objId ^ 1 while its sight / distance follow its real target"): with Tag Team the
   AI's opponent reads take the object of the fighter's own target (bt3_tagteam.c BtlAi_PortOpp); objId ^ 1 otherwise,
   as the original. After a fusion the rival whose objId ^ 1 was the absorbed (hidden, no health) fighter kept reading
   that one's place and state while it chased the fused fighter: it pushed forward and acted on the wrong fighter. */
extern int BtlAi_PortOpp(int objId);
#define AI_OPP(o) BtlAi_PortOpp(o)
#else
#define AI_OPP(o) ((o) ^ 1)
#endif

/*
 * CPU opponent manager and the "move" action: 0x1BB128..0x1BC8A8.
 *
 * gBtlAi is one heap block holding the AI data pointer, three values shared by both sides (distance between
 * the fighters, their radius sum, the line-of-sight test) and one 0x520-byte controller per side.
 *
 * BtlAiMgr_Update is the frame entry (Battle_Loop, after Battle_UpdateWork, before the fighters sample
 * input). It does nothing while the battle is paused (flag 0x100), an object load job runs (0x1000), the
 * stage is not ready, or the sequence is not in state 2 (Ready) or 3 (Fight). Otherwise it refreshes the
 * shared values, counts the frame, and for each of the first two fighters that takes AI input
 * (fighter +0x1278) and has parameters, runs four passes that live outside this file: BtlAiSense_Update,
 * AiThink_Think, BtlAi_RunSeq, BtlAi_SendInput.
 *
 * The second half of the file (0x1BB730..) is one "action": a table of four phase functions
 * (gBtlAiMovePhases = {Init, Start, Run, End}) indexed by act.phase and called by the dispatcher
 * BtlAiMove_Dispatch. It moves the fighter to a target computed from the opponent's position: straight when the
 * stage does not block the way, otherwise along a path from StgNav_FindPath. Its only output is the side's
 * virtual pad, through BtlAiPad_Clear / BtlAiPad_Set (AI button bits: BTLAI_BTN_* in the header).
 *
 * Randomness: Rand_Range (the shared MT19937) once in BtlAiMove_PickDir (once per start of the action) and
 * twice in BtlAiMove_CalcTarget when the move type is 4. Outside the simulation state this file reads only
 * battle flags 0x100 / 0x1000, BtlStage_IsReady and the sequence state, all in BtlAiMgr_Update. No pad,
 * sound or file state.
 */

extern void *memset(void *dst, s32 c, u32 n);

extern void Vec3_Add(BtlAiVec *dst, BtlAiVec *a, BtlAiVec *b);
extern void Vec3_Sub(BtlAiVec *dst, BtlAiVec *a, BtlAiVec *b);
extern void Vec4_Scale(BtlAiVec *dst, BtlAiVec *src, f32 k);
extern void Vec3_Normalize(BtlAiVec *dst, BtlAiVec *src);
extern f32 Vec3_Length(BtlAiVec *v);
extern f32 Vec3_Dot(BtlAiVec *a, BtlAiVec *b);
extern void Vec4_SetZero(BtlAiVec *v);                         /* v = (0, 0, 0, 0) */
extern void Vec3_RotateY(BtlAiVec *dst, BtlAiVec *src, f32 angle); /* rotate about Y */
extern f32 Mathf_Cos(f32 angle);                        /* cos */
extern f32 Mathf_Sin(f32 angle);                        /* sin */

extern s32 BtlStage_IsReady(void);
extern s32 BtlChar_GetCount(void);
extern BtlAiMgrChr *BtlChar_Get(s32 side);
extern s32 BtlChar_IsStage4Or27(void);                        /* Battle_GetStage() is 4 or 27 */

/* Fighter accessors by object id (0x204xxx..0x208xxx, not decompiled). */
extern void BtlCharApi_GetPos(s32 objId, BtlAiVec *out);       /* position: transform +0 plus +0x20, or object +0x970 */
extern f32 BtlCharApi_GetHeight(s32 objId);                   /* object +0xFF4 (height), 10.0 without object */
extern f32 BtlCharApi_GetGroundY(s32 objId);                   /* fighter transform +0xB4 */
extern f32 BtlCharApi_GetSpeed(s32 objId);                   /* fighter transform +0x98 */
extern f32 BtlCharApi_GetRadius(s32 objId);                   /* body radius: object +0x91C->+0xC, or +0xFF0 * constant */
extern void BtlCharApi_GetVelocity(s32 objId, BtlAiVec *out);       /* fighter transform +0x30 */
extern s32 BtlCharApi_IsClose(s32 objId);                   /* BtlChar_TestFlag(chr, 0x13) */
extern s32 BtlCharApi_TestFlag0F(s32 objId);                   /* BtlChar_TestFlag(chr, 0xF) */
extern s32 BtlCharApi_GetUnk974(s32 objId);                   /* fighter +0x974: current state id */
extern s32 BtlCharApi_IsInputInjected(s32 objId);                   /* fighter +0x1278: input comes from the AI */

/* Stage (0x23Fxxx / 0x242xxx, not decompiled). */
extern f32 BtlStage_GetRadius(void);                        /* stage limit: first float of the stage's +0x40 block */
extern f32 BtlStage_GetInnerRadius(void);                        /* the same - 100 */
extern f32 BtlStage_GetTop(void);                        /* second float of that block */
extern void BtlStage_GetStartPlace(s32 objId, BtlAiVec *out, BtlAiVec *out2, s32 arg);

/* Other AI code. */
extern s32 StgCol_TraceSegment(BtlAiSegment *seg);           /* stage line test; fills the BtlAiHit block */
extern BtlAiHit *StgCol_GetHit(void);
extern void StgNav_FindPath(BtlAiVec *from, BtlAiVec *to, BtlAiMovePath *path);
extern void BtlAiSeq_Reset(BtlAiSeq *act);           /* clears the action state */
extern s32 AiThink_FindBasicColumn(s32 button, s32 arg);
extern void AiThink_BuildTotals(BtlAiWork *s);
extern void AiThink_Think(BtlAiWork *s);
extern void AiThink_BindData(s32 arg);                    /* binds the AI data section of gCommonRes */
extern void AiThink_ResetSide(s32 side, s32 arg);          /* resets one side's controller from its fighter */
extern void BtlAiPad_Clear(BtlAiOutput *out, s32 keep); /* clears the virtual pad */
/* Writes the virtual pad. hold / press / once are AI button bits (BTLAI_BTN_*): hold is passed on every
   frame, press only for a button not marked 1 in the output's per-button word, once only for a button not
   yet marked 2 (and marks it). x, y are averaged with the previous stick. The parameter order is the one
   that makes every call here match. */
extern void BtlAiPad_Set(BtlAiWork *s, s32 hold, s32 press, s32 once, s16 special, f32 x, f32 y);

/* The divisions by 10 in BtlAiMove_Start are real divide instructions with 10 in a register, reloaded for
   each one: that is what a constant passed to an inlined helper gives (a literal gives a multiply). */
static inline s32 BtlAiMove_Div(s32 a, s32 b) {
    return a / b;
}

static inline s32 BtlAiMove_Mod(s32 a, s32 b) {
    return a % b;
}
extern void BtlAiSense_Update(BtlAiWork *s);

extern BtlAi *gBtlAi;

/* (part 130) The AI work slots a fight uses: its real fighter count (6 in a 3 vs 3), never more than the block has. */
extern int Bt3TagTeam_RealFighterCount(void);
#define BTLAI_PORT_COUNT (Bt3TagTeam_RealFighterCount() < PORT_TAGTEAM_AI_MAX ? Bt3TagTeam_RealFighterCount() : PORT_TAGTEAM_AI_MAX)

/* Frees what the block owns, rebinds the shared AI data and resets both sides from their fighters. */
void BtlAiMgr_Reset(void) {
    BtlAiWork *s;
    s32 i;

    if (gBtlAi->flags & 1) {
        if (gBtlAi->data != NULL) {
            Heap_Free(gBtlAi->data);
            gBtlAi->data = NULL;
        }
    }
    for (s = gBtlAi->work; s != &gBtlAi->work[BTLAI_PORT_COUNT]; s++) {
        if (s->flags & 1) {
            if (s->param != NULL) {
                Heap_Free(s->param);
                s->param = NULL;
            }
        }
    }
    AiThink_BindData(0);
    for (i = 0; i < BTLAI_PORT_COUNT; i++) {
        AiThink_ResetSide(i, 0);
    }
}

/* Resets one side's controller from its fighter. */
void BtlAiMgr_ResetSide(s32 side) {
    AiThink_ResetSide(side, 0);
}

/* Allocates the manager block if needed and resets it. */
void BtlAiMgr_Init(void) {
    if (gBtlAi == NULL) {
        memset(gBtlAi = Heap_Alloc(sizeof(BtlAi), 0x20, 0, 2), 0, sizeof(BtlAi));
    }
    BtlAiMgr_Reset();
}

/* Frees what the block owns, then the block. */
void BtlAiMgr_Term(void) {
    BtlAiWork *s;

    if (gBtlAi->flags & 1) {
        if (gBtlAi->data != NULL) {
            Heap_Free(gBtlAi->data);
            gBtlAi->data = NULL;
        }
    }
    for (s = gBtlAi->work; s != &gBtlAi->work[BTLAI_PORT_COUNT]; s++) {
        if (s->flags & 1) {
            if (s->param != NULL) {
                Heap_Free(s->param);
                s->param = NULL;
            }
        }
    }
    if (gBtlAi != NULL) {
        Heap_Free(gBtlAi);
        gBtlAi = NULL;
    }
}

/* Fills the side's 14 per-button rates from its aiType table. */
void BtlAiMgr_BuildRates(BtlAiWork *s) {
    u8 *tbl = gBtlAi->data->profile[s->type];
    s32 i;

    for (i = 0; i < 14; i++) {
        s32 r;

        s->plan.rate[i] = 0;
        r = AiThink_FindBasicColumn(i, 3);
        if (r != -1) {
            s->plan.rate[i] = BtlAi_GetPairRate(s, i, r, (s8 *)tbl + 4, (s8 *)tbl + 0x2C4, 0);
        }
    }
}

/* Returns a side's aiType. */
s32 BtlAiMgr_GetType(s32 side) {
    return gBtlAi->work[side].type;
}

/* Sets a side's aiType, rebuilds what depends on it and clears the side's work and action state. */
void BtlAiMgr_SetType(s32 side, s32 aiType) {
    BtlAiWork *s = &gBtlAi->work[side];

    s->type = aiType;
    BtlAiMgr_BuildRates(s);
    AiThink_BuildTotals(s);
    memset(s->plan.scratch, 0, 0x188);
    BtlAiSeq_Reset(&s->seq);
}

/* Returns a side's CPU level. */
s32 BtlAiMgr_GetLevel(s32 side) {
    return gBtlAi->work[side].level;
}

/* Sets a side's CPU level, rebuilds what depends on it and clears the side's work and action state. */
void BtlAiMgr_SetLevel(s32 side, s32 cpuLevel) {
    BtlAiWork *s = &gBtlAi->work[side];

    s->level = cpuLevel;
    BtlAiMgr_BuildRates(s);
    AiThink_BuildTotals(s);
    memset(s->plan.scratch, 0, 0x188);
    BtlAiSeq_Reset(&s->seq);
}

/* Returns 1 when the battle sequence is in neither state 2 (Ready) nor 3 (Fight): the AI does not run. */
s32 BtlAiMgr_IsIdleState(void) {
    s32 state = BtlSeq_GetState();

    if (state == 2 || state == 3) {
        return 0;
    }
    return 1;
}

#ifdef PORT
/* Phase 1, sub-step 6b: the same for one fighter and its own opponent (objects oa, ob). The AI reads dist, sight
   and radiusSum as "me and my opponent"; with Tag Team they were fighters 0/1's for all four, so fighter 2/3's
   AI measured its moves, approaches and ranges by the other pair's gap. */
static void BtlAiMgr_UpdateSightPair(s32 oa, s32 ob) {
    BtlAiVec a;
    BtlAiVec b;
    BtlAiVec d;
    BtlAiSegment seg;

    BtlCharApi_GetPos(oa, &a);
    a.y -= BtlCharApi_GetHeight(oa) * 0.5f;
    BtlCharApi_GetPos(ob, &b);
    b.y -= BtlCharApi_GetHeight(ob) * 0.5f;
    Vec3_Sub(&d, &a, &b);
    gBtlAi->dist = Vec3_Length(&d);
    gBtlAi->radiusSum = BtlCharApi_GetRadius(oa) + BtlCharApi_GetRadius(ob);
    seg.from = a;
    seg.to = b;
    gBtlAi->sight = 0;
    if (StgCol_TraceSegment(&seg)) {
        gBtlAi->sight |= BTLAI_SIGHT_BLOCKED;
        if (StgCol_GetHit()->id != -1) {
            gBtlAi->sight |= BTLAI_SIGHT_BLOCKED_ID;
        }
    }
}
#endif

/* Measures the distance between the two fighters' centres and tests whether the stage blocks the line. */
void BtlAiMgr_UpdateSight(void) {
    BtlAiVec a;
    BtlAiVec b;
    BtlAiVec d;
    BtlAiSegment seg;

    BtlCharApi_GetPos(0, &a);
    a.y -= BtlCharApi_GetHeight(0) * 0.5f;
    BtlCharApi_GetPos(1, &b);
    b.y -= BtlCharApi_GetHeight(1) * 0.5f;
    Vec3_Sub(&d, &a, &b);
    gBtlAi->dist = Vec3_Length(&d);
    seg.from = a;
    seg.to = b;
    gBtlAi->sight = 0;
    if (StgCol_TraceSegment(&seg)) {
        gBtlAi->sight |= BTLAI_SIGHT_BLOCKED;
        if (StgCol_GetHit()->id != -1) {
            gBtlAi->sight |= BTLAI_SIGHT_BLOCKED_ID;
        }
    }
}

/* Returns the number of frames the AI has run. */
s32 BtlAiMgr_GetFrame(void) {
    return gBtlAi->frame;
}

/* Frame entry: runs both sides' controllers while the fight is live. */
void BtlAiMgr_Update(void) {
    s32 i;

    if (gBtlAi == NULL) {
        return;
    }
    if (Battle_GetWork()->flags & 0x100) {
        return;
    }
    if (Battle_GetWork()->flags & 0x1000) {
        return;
    }
    if (!BtlStage_IsReady()) {
        return;
    }
    if (BtlAiMgr_IsIdleState()) {
        return;
    }
    BtlAiMgr_UpdateSight();
    gBtlAi->frame++;
#ifdef PORT
    {   /* (part 266) a session of 4: a player who left hands his fighter to the CPU (src/menu/port_netend.c) */
        extern void PortNetEnd_FightFrame(void);
        PortNetEnd_FightFrame();
    }
    {   /* (part 103, the user's Q3) a target knocked out / absorbed / absent is replaced and kept, for every fighter */
        extern void Bt3TagTeam_PinTargets(void);
        Bt3TagTeam_PinTargets();
    }
#endif
    for (i = 0; i < BtlChar_GetCount() && i < BTLAI_PORT_COUNT; i++) {
        BtlAiWork *s = &gBtlAi->work[i];

        /* Phase 1 sub-step 4 (PHASE1_PLAN.md): BtlCharApi_IsInputInjected takes a real object id
           (BtlChar_FindByObjId internally), not this loop's work-array index -- identical for
           fighters 0/1 (objId == index there), but fighter 2/3's real object id can be their own
           (distinct 2nd character) or shared with 0/1 (no 2nd pick yet, see battle_load.c), neither
           of which is guaranteed to equal the raw index 2/3 itself. Passing the index directly made
           this always return 0 for fighter 2/3 -- a silent "the AI never runs for this fighter"
           failure (no crash, which is why SYNCTEST alone didn't catch it), exactly the PS2 mod's own
           historical "zero visible input" bug this sub-step's acceptance bar explicitly names.
           s->objId is already the right value: set once by AiThink_ResetSide (btl_ai_cond.c). */
#ifdef PORT
        {   /* (match setup: an absent fighter has no AI; its work would drive its leader's object, which it shares) */
            extern int Bt3TagTeam_Absent(int f), Bt3Match_NoAi(int f);
            if (Bt3TagTeam_Absent(i)) {
                continue;
            }
            if (Bt3Match_NoAi(i)) { /* (testing, BT3_MATCH_AI=0 / :noai: this CPU gets no input) */
                continue;
            }
        }
#endif
        if (BtlCharApi_IsInputInjected(s->objId) && s->param != NULL) {
#ifdef PORT
            if (Bt3TagTeam_Enabled()) {
                extern void Bt3TagTeam_AiRetarget(int i);
                Bt3TagTeam_AiRetarget(i); /* (part 103: the CPU's own change of target, AI_TARGET_SWITCH.md) */
                BtlAiMgr_UpdateSightPair(s->objId, Bt3TagTeam_GetRealObjId(Bt3TagTeam_GetOpponent(i)));
            }
#endif
            BtlAiSense_Update(s);
            AiThink_Think(s);
            BtlAi_RunSeq(s);
            BtlAi_SendInput(s);
#ifdef PORT
            {   /* (part 105) while this CPU assists its teammate's beam struggle, its AI's buttons are not sent: the AI has
                   no rule for the port's assist action and its presses (a guard, a dash) could take the fighter out of it;
                   the assistant's mash is its own (btl_char_action.c BTL_ASSIST_CPU_MASH_EVERY) */
                extern int Bt3TagTeam_AssistActive(int a);
                extern void BtlCharApi_SetInjectedInput(s32 objId, u32 buttons, f32 x, f32 y);
                if (Bt3TagTeam_Enabled() && Bt3TagTeam_AssistActive(i)) {
                    BtlCharApi_SetInjectedInput(s->objId, 0, 0.0f, 0.0f);
                }
            }
            {   /* (part 102, testing: BT3_TRACE_AITARGET, the CPU's target changes and counts) */
                extern void Bt3TagTeam_AiTargetObserve(int i, int aiObj);
                Bt3TagTeam_AiTargetObserve(i, s->objId);
            }
#endif
        }
#ifdef PORT
        {   /* BT3_TRACE_AI (testing, part 73): every 60 AI frames, each fighter's AI: run or not and what it sends */
            extern char *getenv(const char *);
            extern int printf(const char *, ...);
            extern s32 BtlChar_GetFrame(void);
            static s32 on = -1;
            if (on < 0) {
                on = getenv("BT3_TRACE_AI") != NULL;
            }
            {   /* (part 75) per fighter: stretches of more than 120 AI frames with no input at all, the longest, and the
                   share of frames with UP held; summed up every 600 AI frames */
                static s32 streak[4], stalls[4], longest[4], ups[4], frames[4];
                if (on && i < 4) {
                    s32 none = s->out.buttons == 0 && s->out.stickX == 0.0f && s->out.stickY == 0.0f;
                    frames[i]++;
                    ups[i] += (s->out.buttons & 0x10) != 0;
                    if (none) {
                        streak[i]++;
                        if (streak[i] > longest[i]) {
                            longest[i] = streak[i];
                        }
                    } else {
                        if (streak[i] > 120) {
                            stalls[i]++;
                        }
                        streak[i] = 0;
                    }
                    if (gBtlAi->frame % 600 == 0) {
                        printf("bt3: ai: summary frame %d fighter %d: stalls>120 %d (now %d frames without input), longest %d, UP held %d of %d frames%c",
                               (int)BtlChar_GetFrame(), (int)i, (int)(stalls[i] + (streak[i] > 120)), (int)streak[i],
                               (int)longest[i], (int)ups[i], (int)frames[i], 10);
                    }
                }
            }
            {   /* BT3_TRACE_AIDIR=1 (testing, part 100: "the AI sometimes keeps pushing forward"): a CPU whose AI
                   sends the SAME direction (d-pad bits or the stick's quadrant) for more than 90 AI frames in a row is
                   reported (at 90, then every 300 while it lasts) with what it was doing: its action, its target (the
                   port's opponent) and whether that one is down / hidden, the object the AI's own opponent reads use (the
                   raw objId ^ 1 of the original, and the AI_OPP object since part 100) and whether that one is down /
                   hidden, the distance and sight. To stdout (game code: no host pointers kept). Reads the state only. */
                static s32 aiDirOn = -1, run[4], last[4];
                if (aiDirOn < 0) {
                    aiDirOn = getenv("BT3_TRACE_AIDIR") != NULL;
                }
                if (aiDirOn && i < 4) {
                    s32 key = (s32)(s->out.buttons & 0xF0) | (s->out.stickX > 0.5f ? 0x100 : 0) | (s->out.stickX < -0.5f ? 0x200 : 0) |
                              (s->out.stickY > 0.5f ? 0x400 : 0) | (s->out.stickY < -0.5f ? 0x800 : 0);
                    run[i] = key != 0 && key == last[i] ? run[i] + 1 : 0;
                    last[i] = key;
                    if (run[i] == 90 || (run[i] > 90 && (run[i] - 90) % 300 == 0)) {
                        extern int Bt3TagTeam_FighterOfObj(int objId), Bt3TagTeam_IsOut(int i);
                        extern s32 BtlAct_GetCurrent(void *chr);
                        extern s32 BtlChar_TestFlag(void *chr, s32 bit);
                        extern int sprintf(char *s, const char *fmt, ...);
                        char line[400];
                        s32 opp = Bt3TagTeam_GetOpponent(i), raw = Bt3TagTeam_FighterOfObj(s->objId ^ 1);
                        sprintf(line, "bt3: aidir: fight frame %d fighter %d (obj %d) holds direction 0x%X for %d AI frames: action 0x%X; target %d (out %d, hidden %d); the original's raw opponent obj %d = fighter %d (out %d, hidden %d); the AI's opponent obj now %d; dist %d sight %d\n",
                                (int)BtlChar_GetFrame(), (int)i, (int)s->objId, (unsigned)key, (int)run[i], (int)BtlAct_GetCurrent((void *)BtlChar_Get(i)),
                                (int)opp, opp >= 0 ? Bt3TagTeam_IsOut(opp) : -1, opp >= 0 ? (int)BtlChar_TestFlag((void *)BtlChar_Get(opp), 0xB) : -1,
                                (int)(s->objId ^ 1), (int)raw, raw >= 0 ? Bt3TagTeam_IsOut(raw) : -1,
                                raw >= 0 ? (int)BtlChar_TestFlag((void *)BtlChar_Get(raw), 0xB) : -1, (int)AI_OPP(s->objId), (int)gBtlAi->dist, (int)gBtlAi->sight);
                        printf("%s", line);
                    }
                }
            }
            {   /* BT3_TRACE_AICINE=<n> (testing, part 142): every n AI frames (0 = 10) while any fighter has flag 0x128 (a
                   grab, a connected rush / ultimate, a clash...), each CPU's AI output and its fighter's action / position,
                   with its own flag 0x128, hit-stop / pre-cinematic stop and connected-sequence mask. Reads the state only. */
                extern int atoi(const char *s);
                static s32 every = -2;
                if (every == -2) {
                    every = getenv("BT3_TRACE_AICINE") != NULL ? atoi(getenv("BT3_TRACE_AICINE")) : -1;
                    if (every == 0) {
                        every = 10;
                    }
                }
                if (every > 0 && gBtlAi->frame % every == 0) {
                    extern s32 BtlCharApi_AnyHasFlag128(void);
                    extern s32 BtlChar_TestFlag(void *chr, s32 bit);
                    extern s32 BtlChar_IsFrozen(void *chr);
                    extern s32 BtlAct_GetCurrent(void *chr);
                    extern int Bt3TagTeam_SeqMask(int i);
                    if (BtlCharApi_AnyHasFlag128()) {
                        BtlAiVec p;
                        void *c = (void *)BtlChar_Get(i);
                        BtlCharApi_GetPos(s->objId, &p);
                        printf("bt3: aicine: frame %d fighter %d cpu %d flag128 %d frozen %d seq 0x%x action 0x%X buttons 0x%x stick %d %d pos %d %d %d%c",
                               (int)BtlChar_GetFrame(), (int)i, (int)BtlCharApi_IsInputInjected(s->objId),
                               (int)BtlChar_TestFlag(c, 0x128), (int)BtlChar_IsFrozen(c), (unsigned)Bt3TagTeam_SeqMask(i),
                               (unsigned)BtlAct_GetCurrent(c), (unsigned)s->out.buttons, (int)(s->out.stickX * 100),
                               (int)(s->out.stickY * 100), (int)p.x, (int)p.y, (int)p.z, 10);
                    }
                }
            }
            if (on && gBtlAi->frame % 60 == 0) {
                printf("bt3: ai: frame %d fighter %d obj %d injected %d param %d buttons 0x%x stick %d %d opp %d | level %d type %d depth %d phase %d step %d timer %d flags 0x%x ruleSet %d cooldown %d dist %d sight %d%c",
                       (int)BtlChar_GetFrame(), (int)i, (int)s->objId, (int)BtlCharApi_IsInputInjected(s->objId),
                       s->param != NULL, (unsigned)s->out.buttons, (int)(s->out.stickX * 100), (int)(s->out.stickY * 100),
                       Bt3TagTeam_GetOpponent(i), (int)s->level, (int)s->type, (int)s->seq.depth, (int)s->seq.phase,
                       (int)s->seq.step, (int)s->seq.timer, (unsigned)s->seq.flags, (int)s->seq.ruleSet,
                       (int)s->plan.cooldown, (int)gBtlAi->dist, (int)gBtlAi->sight, 10);
            }
        }
#endif
    }
}

/* Picks at random one of the directions the stage limits allow: 0 always; in mode 2 also 1 when a fighter
   is above the upper limit and 2 when one is below its own limit; 3 / 4 for the two sides, dropped when
   the fighter is near the stage edge and that side leads outwards. */
s32 BtlAiMove_PickDir(BtlAiWork *s, s32 mode) {
    BtlAiVec pos;
    BtlAiVec opp;
    BtlAiVec d;
    BtlAiVec out;
    BtlAiVec r;
    struct {
        s32 v[8];
    } cand;
    typeof(cand) *list;
    s32 n = 1;
    f32 top = BtlStage_GetTop() + 20.0f;
    f32 rad = BtlStage_GetInnerRadius() - 100.0f;

    BtlCharApi_GetPos(s->objId, &pos);
    BtlCharApi_GetPos(AI_OPP(s->objId), &opp);
    list = &cand;
    list->v[0] = 0;
    if (mode == 2) {
        if (top < pos.y || top < opp.y) {
            cand.v[1] = 1;
            n = 2;
        }
        if (pos.y < BtlCharApi_GetGroundY(s->objId) - 20.0f || opp.y < BtlCharApi_GetGroundY(AI_OPP(s->objId)) - 20.0f) {
            list->v[n++] = 2;
        }
    }
    if (rad < Vec3_Length(&pos)) {
        Vec3_Sub(&d, &opp, &pos);
        d.y = 0.0f;
        Vec3_Normalize(&d, &d);
        Vec3_Normalize(&out, &pos);
        if (0.0f < Vec3_Length(&d) && 0.0f < Vec3_Length(&out)) {
            if (0.0f < Vec3_Dot(&out, &d)) {
                goto both;
            }
            Vec3_RotateY(&r, &d, -1.0471975f);
            Vec3_Normalize(&r, &r);
            if (0.0f < Vec3_Dot(&out, &r)) {
                list->v[n++] = 3;
            }
            Vec3_RotateY(&r, &d, 1.0471975f);
            Vec3_Normalize(&r, &r);
            if (0.0f < Vec3_Dot(&out, &r)) {
                list->v[n++] = 4;
            }
        }
    } else {
    both:
        list->v[n++] = 3;
        list->v[n++] = 4;
    }
    return list->v[Rand_Range(n)];
}

/* Computes the move target from the opponent's position and the move type, clamps it to the stage limit,
   and sets the three "blocked" flags from stage line tests. */
void BtlAiMove_CalcTarget(BtlAiWork *s) {
    BtlAiVec pos;
    BtlAiVec opp;
    BtlAiVec a;
    BtlAiVec dir;
    BtlAiVec ahead;
    BtlAiVec tmp;
    BtlAiSegment seg;
    BtlAiSeq *act = &s->seq;
    BtlAiMoveWork *m = &s->move;
    f32 rad = BtlStage_GetRadius();
    s32 special = BtlChar_IsStage4Or27();
    f32 reach;

    BtlCharApi_GetPos(s->objId, &pos);
    a = pos;
    BtlCharApi_GetPos(AI_OPP(s->objId), &opp);
    a.y = pos.y;
    Vec3_Sub(&dir, &a, &opp);
    Vec3_Normalize(&dir, &dir);
    Vec4_Scale(&a, &dir, m->dist[m->type]);
    if (special != 0 && (u32)m->type >= 2) {
        Vec4_SetZero(&m->target);
        m->target.y = pos.y;
    } else if (m->type == 4) {
        BtlStage_GetStartPlace(s->objId, &m->target, &tmp, 0);
        m->target.y -= 20.0f;
        m->target.x = (s32)(Rand_Range(400) - 200);
        m->target.z = (s32)(Rand_Range(400) - 200);
    } else {
        Vec3_Add(&m->target, &opp, &a);
    }
    pos.y -= BtlCharApi_GetHeight(s->objId) * 0.5f;
    act->flags &= ~(BTLAI_ACT_BLOCKED | BTLAI_ACT_BLOCKED_ID);
    if (rad < Vec3_Length(&m->target)) {
        Vec4_Scale(&a, &dir, rad - Vec3_Length(&pos));
        Vec3_Add(&m->target, &pos, &a);
    }
    seg.from = pos;
    seg.to = m->target;
    if (StgCol_TraceSegment(&seg)) {
        act->flags |= BTLAI_ACT_BLOCKED;
        if (StgCol_GetHit()->id != -1) {
            act->flags |= BTLAI_ACT_BLOCKED_ID;
        }
    }
    reach = BtlCharApi_GetRadius(s->objId);
    reach += BtlCharApi_GetSpeed(s->objId) * 3.0f;
    BtlCharApi_GetVelocity(s->objId, &dir);
    Vec3_Normalize(&dir, &dir);
    Vec4_Scale(&a, &dir, reach);
    Vec3_Add(&ahead, &pos, &a);
    if (rad < Vec3_Length(&ahead)) {
        Vec4_Scale(&a, &dir, rad - Vec3_Length(&pos));
        Vec3_Add(&ahead, &pos, &a);
    }
    act->flags &= ~BTLAI_ACT_BLOCKED_AHEAD;
    ahead.y = pos.y;
    seg.from = pos;
    seg.to = ahead;
    if (StgCol_TraceSegment(&seg)) {
        act->flags |= BTLAI_ACT_BLOCKED_AHEAD;
    }
}

/* Returns 1 when the fighter is within 20 units, or within five times fighter transform +0x98, of a point.
   The height difference counts only for move type 1 with flat == 0. */
s32 BtlAiMove_IsNear(BtlAiWork *s, BtlAiVec *p, s32 flat) {
    BtlAiVec pos;
    BtlAiVec d;
    BtlAiMoveWork *m = &s->move;
    f32 len;

    BtlCharApi_GetPos(s->objId, &pos);
    Vec3_Sub(&d, &pos, p);
    if (m->type != 1 || flat != 0) {
        d.y = 0.0f;
    }
    len = Vec3_Length(&d);
    if (len < 20.0f) {
        return 1;
    }
    if (len < BtlCharApi_GetSpeed(s->objId) * 5.0f) {
        return 1;
    }
    return 0;
}

/* Builds the path from the fighter to the target. Returns 1 when the path is empty. */
s32 BtlAiMove_BuildPath(BtlAiWork *s) {
    BtlAiVec pos;
    BtlAiVec d;
    BtlAiMovePath *path = &s->move.path;
    BtlAiMoveWork *m = &s->move;

    BtlCharApi_GetPos(s->objId, &pos);
    StgNav_FindPath(&pos, &s->move.target, path);
#ifdef PORT
    {   /* BT3_TRACE_AI (testing, part 73): each path asked of the stage graph */
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        extern s32 BtlChar_GetFrame(void), StgNav_IsReady(void), StgNav_PortDebug(s32 *ready, s32 *count);
        extern void StgNav_PortCheckGraph(void);
        extern s32 Battle_GetStage(void);
        static s32 on = -1, said, checked = -1;
        if (on < 0) {
            on = getenv("BT3_TRACE_AI") != NULL;
        }
        if (on && checked != Battle_GetStage()) { /* (once per stage: the graph against the stage's collision) */
            checked = Battle_GetStage();
            StgNav_PortCheckGraph();
        }
        if (on && said < 300) {
            s32 rd = -9, cnt = -9, bind = StgNav_PortDebug(&rd, &cnt);
            said++;
            printf("bt3: ai: frame %d obj %d path of %d points (graph ready %d / %d, nodes %d, bind %d) from %d %d %d to %d %d %d%c",
                   (int)BtlChar_GetFrame(), (int)s->objId, (int)path->count, (int)StgNav_IsReady(), (int)rd, (int)cnt,
                   (int)bind, (int)pos.x, (int)pos.y, (int)pos.z, (int)s->move.target.x, (int)s->move.target.y,
                   (int)s->move.target.z, 10);
        }
    }
#endif
    m->pathTimer = 60;
    if (path->count > 0) {
        Vec3_Sub(&d, (BtlAiVec *)&path->pts[path->count - 1], &pos);
        m->remain = Vec3_Length(&d);
        return 0;
    }
    m->remain = 0.0f;
    return 1;
}

/* Decides what the run phase does this frame: 0 recompute the target, 1 arrived, 2 head straight for the
   target, 3 follow the path, 4 wait (fighter state 0x1F..0x22). */
s32 BtlAiMove_Check(BtlAiWork *s) {
    BtlAiVec pos;
    BtlAiVec opp;
    BtlAiVec d;
    BtlAiSegment seg;
    s32 skip = 0;
    BtlAiMoveWork *m = &s->move;
    BtlAiSeq *act = &s->seq;
    BtlAiMovePath *path = &s->move.path;
    s32 state = BtlCharApi_GetUnk974(s->objId);

    if (m->pathTimer > 0) {
        m->pathTimer--;
    }
    if (act->flags & BTLAI_ACT_PATH) {
        if (!(act->flags & BTLAI_ACT_BLOCKED)) {
            return 0;
        }
        if (path->count == 0) {
            return 0;
        }
        BtlCharApi_GetPos(s->objId, &pos);
        if (path->count >= 2) {
            seg.from = pos;
            *(BtlAiMovePoint *)&seg.to = path->pts[path->count - 2];
            skip = StgCol_TraceSegment(&seg) == 0;
        }
        if (skip || BtlAiMove_IsNear(s, (BtlAiVec *)&path->pts[path->count - 1], 1)) {
            path->count--;
            m->stuckTimer = 0;
            if (path->count == 0) {
                return 1;
            }
            if ((u32)(state - 0x1F) < 4) {
                return 4;
            }
            Vec3_Sub(&d, (BtlAiVec *)&path->pts[path->count - 1], &pos);
            m->remain = Vec3_Length(&d);
        }
        if (m->pathTimer == 0) {
            BtlCharApi_GetPos(AI_OPP(s->objId), &opp);
            Vec3_Sub(&d, &opp, (BtlAiVec *)path);
            if (50.0f < Vec3_Length(&d)) {
                if (BtlAiMove_BuildPath(s)) {
                    return 0;
                }
            }
        }
        return 3;
    }
    if (BtlAiMove_IsNear(s, &m->target, 0)) {
        if (!(gBtlAi->sight & BTLAI_SIGHT_BLOCKED)) {
            return 1;
        }
    }
    if (!(act->flags & BTLAI_ACT_BLOCKED)) {
        return 2;
    }
    if ((act->flags & BTLAI_ACT_BLOCKED_ID) && m->mode == 2) {
        return 2;
    }
    return BtlAiMove_BuildPath(s) ? 0 : 3;
}

/* Writes the virtual pad to move toward a point: stick direction relative to chr->yaw (clamped to -1..1),
   ASCEND / DESCEND from the height difference, DASH held (fighter flags 0x13 and 0xF both clear) or pressed.
   While fighter flag 0x13 is set, CHARGE is added for move types 2..4 and the stick is reduced to its
   dominant axis. Within dist[2] of the point (kind 1, types 0 and 1) the stick is released and UP held. */
void BtlAiMove_Steer(BtlAiWork *s, BtlAiVec *to, s32 kind) {
    BtlAiVec pos;
    BtlAiVec d;
    BtlAiVec opp;
    s32 *volatile flags; /* volatile: the original kept this pointer in a stack slot and stored it between two loads */
    s32 cls;
    s32 hold = 0;
    BtlAiMoveWork *m = &s->move;
    s32 press = 0;
    BtlAiMgrChr *chr = BtlChar_Get(s->objId);
    BtlAiActTable *tbl;
    s32 side;
    BtlAi *mgr;
    s32 fly;
    f32 dy;
    f32 len;
    f32 yaw;
    f32 x;
    f32 y;

    mgr = gBtlAi;
    side = s->objId;
    flags = &s->seq.flags;
    tbl = mgr->data->act;
    cls = tbl->actClass[BtlCharApi_GetUnk974(side)];
    fly = BtlCharApi_TestFlag0F(s->objId);
    BtlCharApi_GetPos(s->objId, &pos);
    BtlCharApi_GetPos(AI_OPP(s->objId), &opp);
    dy = to->y - pos.y;
    Vec3_Sub(&d, to, &pos);
    d.y = d.w = 0.0f;
    len = Vec3_Length(&d);
    if (len < BtlCharApi_GetRadius(s->objId)) {
        len = BtlCharApi_GetRadius(s->objId);
    }
    Vec3_Normalize(&d, &d);
    yaw = chr->yaw;
    x = Mathf_Cos(yaw) * d.x - Mathf_Sin(yaw) * d.z;
    y = -(Mathf_Sin(yaw) * d.x + Mathf_Cos(yaw) * d.z);
    if (1.0f < x) {
        x = 1.0f;
    } else if (x < -1.0f) {
        x = -1.0f;
    }
    if (1.0f < y) {
        y = 1.0f;
    } else if (y < -1.0f) {
        y = -1.0f;
    }
    if (BtlCharApi_IsClose(s->objId) || fly != 0) {
        press = BTLAI_BTN_DASH;
    } else {
        hold = BTLAI_BTN_DASH;
    }
    if (kind == 0) {
        if (dy < -30.0f) {
            if (fly == 0 || !(pos.y < opp.y)) {
                hold |= BTLAI_BTN_ASCEND;
            }
        } else if (30.0f < dy) {
            hold |= BTLAI_BTN_DESCEND;
        }
    }
    if (*flags & BTLAI_ACT_BLOCKED_AHEAD) {
        if (!(hold & BTLAI_BTN_DESCEND)) {
            hold |= BTLAI_BTN_ASCEND;
        }
    }
    if (cls == 11) {
        press &= ~BTLAI_BTN_DASH;
    }
    if (BtlCharApi_TestFlag0F(s->objId) && !BtlCharApi_TestFlag0F(AI_OPP(s->objId))) {
        if (pos.y > opp.y) {
            hold |= BTLAI_BTN_ASCEND;
        }
    }
    if (len < m->dist[2] && kind == 1 && (u32)m->type < 2) {
        y = 0.0f;
        hold |= BTLAI_BTN_UP;
        x = y;
    }
    if (BtlCharApi_IsClose(s->objId)) {
        if (!(hold & BTLAI_BTN_ASCEND)) {
            if ((u32)m->type >= 2) {
                hold |= BTLAI_BTN_CHARGE;
            }
            if (((x < 0.0f) ? -x : x) > ((y < 0.0f) ? -y : y)) {
                y = 0.0f;
            } else {
                x = 0.0f;
            }
        }
    }
    BtlAiPad_Set(s, hold, press, 0, 0, x, y);
}

/* Virtual pad for move type 0 on a clear line: no stick, DASH held (plus CHARGE in mode 2, ASCEND when
   blocked ahead), stick Y -1 in state class 10. */
void BtlAiMove_Hold(BtlAiWork *s) {
    BtlAiMoveWork *m = &s->move;
    BtlAiSeq *act = &s->seq;
    f32 y = 0.0f;
    f32 x;
    BtlAiActTable *tbl = gBtlAi->data->act;
    s32 hold;
    s32 cls;
    s32 state = BtlCharApi_GetUnk974(s->objId);

    hold = BTLAI_BTN_DASH;
    if (m->mode == 2) {
        hold = BTLAI_BTN_DASH | BTLAI_BTN_CHARGE;
    }
    if (act->flags & BTLAI_ACT_BLOCKED_AHEAD) {
        hold |= BTLAI_BTN_ASCEND;
    }
    cls = tbl->actClass[state];
    x = y;
    if (cls == 10) {
        y = -1.0f;
    }
    BtlAiPad_Set(s, hold, 0, 0, 0, x, y);
}

/* Phase 0 of the move action: goes to phase 1 at once. */
void BtlAiMove_Init(BtlAiWork *s) {
    s->seq.phase = 1;
    BtlAiMove_Start(s);
}

/* Phase 1: reads mode and type from the action entry, picks a direction, computes the target, then runs. */
void BtlAiMove_Start(BtlAiWork *s) {
    BtlAiSeq *act = &s->seq;
    BtlAiMoveWork *m = &s->move;
    BtlAiSeqEntry *e = &act->stack[act->depth - 1];
    s32 v;

    v = BtlAiMove_Div(e->arg, 10);
    BtlAiPad_Clear(&s->out, 0);
    if (v == 1) {
        goto set;
    }
    if (v == 2) {
    set:
        m->mode = v;
    }
    v = BtlAiMove_Mod(e->arg, 10);
    m->type = v;
    m->dir = BtlAiMove_PickDir(s, m->mode);
    m->remain = gBtlAi->dist;
    act->flags &= ~BTLAI_ACT_PATH;
    m->stuckTimer = 0;
    BtlAiMove_CalcTarget(s);
    act->phase = 2;
    BtlAiMove_Run(s);
}

/* Phase 2: acts on BtlAiMove_Check and ends the action when asked to, after 61 frames without progress, or
   (type 4) once the fighters are further apart than dist[1]. */
void BtlAiMove_Run(BtlAiWork *s) {
    BtlAiMoveWork *m = &s->move;
    BtlAiSeq *act = &s->seq;
    BtlAiMovePath *path = &s->move.path;

    switch (BtlAiMove_Check(s)) {
    case 0:
        BtlAiMove_CalcTarget(s);
        act->phase = 1;
        break;
    case 1:
        act->phase = 3;
        break;
    case 2:
        act->flags &= ~BTLAI_ACT_PATH;
        BtlAiPad_Clear(&s->out, 1);
        if (m->type == 0) {
            BtlAiMove_Hold(s);
        } else {
            BtlAiMove_Steer(s, &m->target, 1);
        }
        break;
    case 3:
        act->flags |= BTLAI_ACT_PATH;
        BtlAiMove_Steer(s, (BtlAiVec *)&path->pts[path->count - 1], 0);
        break;
    case 4:
        BtlAiPad_Set(s, 0, 0, BTLAI_BTN_ASCEND, 0, 0.0f, 0.0f);
        break;
    }
    if (m->flags & 1) {
        act->phase = 3;
        m->flags &= ~1;
    }
    if (++m->stuckTimer > 60) {
        act->phase = 3;
    }
    if (m->type == 4) {
        if (gBtlAi->dist < m->dist[1]) {
            act->phase = 3;
        }
    }
}

/* Phase 3: releases the pad (pressing DASH in state class 10, holding ASCEND in states 0x1F..0x22), and
   pops the action once the fighter is in state class 0. */
void BtlAiMove_End(BtlAiWork *s) {
    BtlAiSeq *act = &s->seq;
    BtlAiActTable *tbl = gBtlAi->data->act;
    s32 state = BtlCharApi_GetUnk974(s->objId);
    s32 cls = tbl->actClass[state];

    BtlAiPad_Clear(&s->out, 1);
    if (cls == 10) {
        BtlAiPad_Set(s, 0, BTLAI_BTN_DASH, 0, 0, 0.0f, 0.0f);
    }
    if ((u32)(state - 0x1F) < 4) {
        BtlAiPad_Set(s, BTLAI_BTN_ASCEND, 0, 0, 0, 0.0f, 0.0f);
    }
    if (cls == 0) {
        act->depth--;
    }
}
