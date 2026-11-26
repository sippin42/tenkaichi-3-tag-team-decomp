#include "common.h"
#ifdef PORT
#include "bt3_matchstats.h" /* (part 291: the match summary's attribution hooks, read only) */
#endif
#include "battle/btl_char_flag.h"
#ifdef PORT
#include "bt3_tagteam.h"
#endif

/*
 * Clash sequences between the two fighters: 0x1D8750..0x1D9A20.
 *
 * BtlClash_Update runs once per frame after the per-fighter passes. While roster +0x40 is 0 it looks
 * for both fighters being in a clash action at once and starts the matching sequence:
 *   A (states 1..5)   both in actions 0x130..0x132
 *   B (states 6..8)   both in action 0xFA
 *   C (states 9..11)  both in action 0xFB (then 0xFC)
 * The sequences drive the fighter camera, voices and the flags that tell the action code who won.
 *
 * Phase 1 sub-step 5 (PHASE1_PLAN.md): vanilla's clashState/clashA/clashB/clashC and every "both
 * fighters" check here are singular/hardcoded to fighters 0 and 1 because only one pair could ever
 * exist. With up to 4 fighters, up to PORT_TAGTEAM_CLASH_MAX (2) disjoint pairs can be clashing at
 * the same moment (e.g. 0-1 and 2-3) -- the same architectural gap patch 58 fixed on the PS2 mod
 * side of this project (BattleActor::FUN_001d9888 hardcoded to GetOperate(0)/GetOperate(1), which
 * soft-locked the game whenever a clash didn't involve exactly actors 0 and 1). Every function
 * below now takes a "slot" (which of the up to 2 candidate pairs) and ClashPair resolves it to the
 * pair's two real fighter indices; BtlClash_Update loops every slot instead of running one
 * hardcoded sequence. Flag OFF: ClashSlotCount returns 1 and ClashPair(0) always resolves to (0,1)
 * -- byte-identical to the original single-pair code path.
 *
 * A second, separate conflation fixed throughout: several calls here (BtlCharApi_IsInClashA and
 * other BtlCharApi_Get.../Is... helpers) take a real battle-object id, not a fighter index -- vanilla's
 * "player" values of 0/1 happen to be both at once (sub-step 4's finding, btl_ai_cond.c), so this
 * was never visible before. Fighter 2/3's real object id can differ from their own index (shared
 * with 0/1 until a real 2nd character exists, see battle_load.c), so every such call is routed
 * through Bt3TagTeam_GetRealObjId -- a no-op (returns its argument) with Tag Team off.
 */
#ifdef PORT
/* Resolves slot's two real fighter indices (lo < hi). Slot 0 is always (0, 0's real opponent);
   slot 1 (only reachable with Tag Team on) is (2, 2's real opponent). With Tag Team off this is
   never called for slot != 0, and slot 0 always resolves to (0, 1). */
static void ClashPair(s32 slot, s32 *lo, s32 *hi) {
    extern int Bt3TagTeam_GetClash(int i);
    s32 a = Bt3TagTeam_ClashAnchor(slot); /* (part 130: slot 2 anchored on fighter 4; part 160: member slot of team A, team table;
                                             part 162: of the smaller team with an uneven table, bt3_tagteam.c) */
    s32 b = Bt3TagTeam_Enabled() ? Bt3TagTeam_GetOpponent(a) : 1;
    /* (playtest 2026-11-09c: the fighter it is actually clashing with, when it is in a clash: a beam struggle or a clash
       of blows with an enemy that is not its target, e.g. 0 against 3 while 0 targets 1) */
    if (Bt3TagTeam_Enabled() && Bt3TagTeam_GetClash(a) >= 0) {
        b = Bt3TagTeam_GetClash(a);
    }

    *lo = a < b ? a : b;
    *hi = a < b ? b : a;
}

/* (part 130) the third clash slot of a 3 vs 3 (btl_char_flag.h BtlPortClash3); cleared with the roster (BtlChar_ResetAll). */
BtlPortClash3 gPortClash3;
void BtlClash_PortReset3(void) {
    extern void *memset(void *dst, s32 c, u32 n);
    memset(&gPortClash3, 0, sizeof(gPortClash3));
}
/* (part 130) a clash slot's blocks, wherever they live (slot 2: the side-car) */
s32 *BtlClash_PortState(s32 slot) {
    extern BtlFlagRoster *gBtlChars;
    if (slot >= 0 && slot < PORT_TAGTEAM_CLASH_MAX) {
        return &gBtlChars->clashState[slot];
    }
    return &gPortClash3.clashState;
}
BtlClashA *BtlClash_PortA(s32 slot) {
    extern BtlFlagRoster *gBtlChars;
    if (slot >= 0 && slot < PORT_TAGTEAM_CLASH_MAX) {
        return &gBtlChars->clashA[slot];
    }
    return &gPortClash3.clashA;
}
BtlClashB *BtlClash_PortB(s32 slot) {
    extern BtlFlagRoster *gBtlChars;
    if (slot >= 0 && slot < PORT_TAGTEAM_CLASH_MAX) {
        return &gBtlChars->clashB[slot];
    }
    return &gPortClash3.clashB;
}
BtlClashC *BtlClash_PortC(s32 slot) {
    extern BtlFlagRoster *gBtlChars;
    if (slot >= 0 && slot < PORT_TAGTEAM_CLASH_MAX) {
        return &gBtlChars->clashC[slot];
    }
    return &gPortClash3.clashC;
}
/* (part 130) clash slot `slot`'s clash C block (btl_act_e.c) */
void *BtlClash_PortClashC(s32 slot) {
    return BtlClash_PortC(slot);
}

/* How many of the up to PORT_TAGTEAM_CLASH_MAX slots are real candidate pairs this frame: 1
   without Tag Team (vanilla: always slot 0, pair (0,1)), 2 with it. */
static s32 ClashSlotCount(void) {
    return Bt3TagTeam_Enabled() ? Bt3TagTeam_ClashSlots(BtlChar_GetCount() > 4 ? 3 : 2) : 1; /* (part 130: 3 only when fighter 4
                                                                    exists; part 162: one per member of the smaller team with an uneven table) */
}

/* (part 130) the clash slot whose pair holds fighter f (ClashPair), -1 none */
s32 BtlClash_PortSlotOfFighter(s32 f) {
    s32 slot, lo, hi;
    for (slot = 0; slot < ClashSlotCount(); slot++) {
        ClashPair(slot, &lo, &hi);
        if (f == lo || f == hi) {
            return slot;
        }
    }
    return -1;
}
#else
static void ClashPair(s32 slot, s32 *lo, s32 *hi) {
    (void)slot;
    *lo = 0;
    *hi = 1;
}

static s32 ClashSlotCount(void) {
    return 1;
}
#endif

extern f32 atan2f(f32 y, f32 x);
extern f32 sinf(f32 x);
extern f32 cosf(f32 x);
extern f32 Mathf_Asin(f32 x);
extern void Vec3_Normalize(Vec4 *dst, Vec4 *src);
extern void Vec4_Lerp(Vec4 *dst, Vec4 *a, Vec4 *b, f32 t); /* a + (b - a) * t */
extern f32 BtlUtil_WrapAngle(f32 a);
extern f32 BtlUtil_ClampF(f32 v, f32 lo, f32 hi);
extern BtlFlagChr *BtlChar_Get(s32 i);
extern BtlFlagPose *BtlChar_GetPos(BtlFlagChr *chr);
extern s32 BtlChar_FrameMod(s32 n);
extern u32 BtlChar_Rand(void);
extern void BtlChar_PlayVoice(BtlFlagChr *chr, s32 kind);
extern s32 Battle_GetMode(void);
extern void ChrCam_SetCut(BtlFlagChr *chr, Vec4 *vecA, Vec4 *vecADelta, Vec4 *vecB, Vec4 *vecBDelta, Vec4 *vecC,
                          Vec4 *vecCDelta, s32 unk88, f32 valA, f32 valADelta, f32 valB, f32 valBDelta, f32 valC,
                          f32 valCDelta, s32 unk8C, s32 unk90, s32 unk94, s32 time, s32 flags);
extern void ChrCam_RequestCut(BtlFlagChr *chr, s32 arg1, s32 arg2);
extern void ChrCam_EndCut(BtlFlagChr *chr);
extern s32 BtlCharApi_IsInClashA(s32 objId);                                  /* action id in 0x130..0x132 */
extern s32 BtlAct_GetCurrent(BtlFlagChr *chr);                            /* action id */
extern s32 BtlAct_GetCurrentClass(BtlFlagChr *chr);                            /* class of the technique in use (0..4), or -1 */
extern void BtlAct_CountAndMarkOpponent(BtlFlagChr *chr);                           /* chr->clashCountB++, opponent +0xD4C = 1 */
extern f32 BtlCharApi_GetHeight(s32 objId);                                  /* height */
extern void BtlCharApi_GetNodePos(s32 objId, s32 node, Vec4 *out);            /* world position of a model node */
extern f32 EftStruggle_GetCamDist(s32 side, s32 type);
extern f32 EftStruggle_GetMidDist(void);
extern void EftStruggle_End(s32 objId);
extern s32 BtlStage_GetPathCount(void);                                       /* number of stage paths */
extern BtlClashPath *BtlStage_GetPath(s32 n);                            /* stage path n */
extern s32 BtlSuper_IsThrow(BtlFlagChr *chr, s32 cls);
extern s32 BtlSuper_GetFlags(BtlFlagChr *chr, s32 cls);                   /* attribute word of the technique */
extern s32 BtlSuper_GetDamage(BtlFlagChr *chr, s32 cls, s32 arg2, s32 arg3); /* damage of the technique */
extern void BtlColl_StartThrow(BtlFlagChr *chr, BtlFlagChr *target, s32 cls, s32 attr);
extern void BtlMember_Damage(BtlFlagChr *chr, s32 damage, s32 flags);    /* applies damage */

extern BtlFlagRoster *gBtlChars;
extern Vec4 D_002EC2A0; /* zero vector */

typedef struct BtlClashProgress {
    /* 0x00 */ u8 unk0[0x3C];
    /* 0x3C */ s32 unk3C; /* difficulty */
} BtlClashProgress;
extern BtlClashProgress *gProgress;

/* 1 while slot's pair are both in actions 0x130..0x132. */
s32 BtlClash_BothInClashA(s32 slot) {
    s32 lo, hi;

    ClashPair(slot, &lo, &hi);
    if (BtlCharApi_IsInClashA(BtlChar_Get(lo)->objId) && BtlCharApi_IsInClashA(BtlChar_Get(hi)->objId)) {
        return 1;
    }
    return 0;
}

/* Raises held flag 0xC3 on a fighter that is in actions 0x130..0x132. player is a real fighter index. */
void BtlClash_HoldClashA(s32 player) {
    BtlFlagChr *chr = BtlChar_Get(player);

    if (BtlCharApi_IsInClashA(chr->objId)) {
        BtlChar_SetHeldFlag(chr, 0xC3);
    }
}

/* 1 while slot's pair are both in action 0xFA. */
s32 BtlClash_BothInActionFA(s32 slot) {
    s32 lo, hi;
    s32 action;

    ClashPair(slot, &lo, &hi);
    action = BtlAct_GetCurrent(BtlChar_Get(lo));
    if (action != 0xFA) {
        return 0;
    }
    return BtlAct_GetCurrent(BtlChar_Get(hi)) == action;
}

/* Raises flag 0xBF on a fighter still in action 0xFA (ends it). player is a real fighter index. */
void BtlClash_EndActionFA(s32 player) {
    BtlFlagChr *chr = BtlChar_Get(player);

    if (BtlAct_GetCurrent(chr) == 0xFA) {
        BtlChar_SetFlag(chr, 0xBF);
    }
}

/* 1 while slot's pair are both in action 0xFB. */
s32 BtlClash_BothInActionFB(s32 slot) {
    s32 lo, hi;
    s32 action;

    ClashPair(slot, &lo, &hi);
    action = BtlAct_GetCurrent(BtlChar_Get(lo));
    if (action != 0xFB) {
        return 0;
    }
    return BtlAct_GetCurrent(BtlChar_Get(hi)) == action;
}

/* 1 while slot's pair are both in action 0xFC. */
s32 BtlClash_BothInActionFC(s32 slot) {
    s32 lo, hi;
    s32 action;

    ClashPair(slot, &lo, &hi);
    action = BtlAct_GetCurrent(BtlChar_Get(lo));
    if (action != 0xFC) {
        return 0;
    }
    return BtlAct_GetCurrent(BtlChar_Get(hi)) == action;
}

/* Raises flag 0xC6 on a fighter still in action 0xFC (ends it). player is a real fighter index. */
void BtlClash_EndActionFC(s32 player) {
    BtlFlagChr *chr = BtlChar_Get(player);

    if (BtlAct_GetCurrent(chr) == 0xFC) {
        BtlChar_SetFlag(chr, 0xC6);
    }
}

/* Clash A camera: a one-frame cut orbiting one fighter (type 0 wide, 1 from the side, 2 close on
   node 0x30). player is a real fighter index; isLo is 1 when player is the clashing pair's lower-
   indexed member (decides which side of the orbit this fighter's camera favors -- cosmetic only). */
void BtlClash_SetOrbitCut(s32 player, s32 isLo, s32 type) {
    Vec4 d;
    BtlFlagChr *chr;
    s32 nodeA = 3;
    s32 nodeB = 0x11;
    f32 pitch;
    f32 yaw;
    f32 dist;
    s32 objId;

    chr = BtlChar_Get(player);
    objId = chr->objId; /* already the real object id -- see BtlChar_BindObject, btl_char_mgr.c */
    pitch = 0.0f;
    BtlOpp_GetDelta(chr, &d);
    yaw = 0.0f;
    dist = 0.0f;
    Vec3_Normalize(&d, &d);
    switch (type) {
    case 0:
        if (isLo) {
            dist = 2.4f;
        } else {
            dist = -2.4f;
        }
        pitch = 0.0f;
        yaw = BtlUtil_WrapAngle(BtlChar_GetPos(chr)->yaw - dist);
        dist = BtlCharApi_GetHeight(objId);
        dist += EftStruggle_GetCamDist(objId, type);
        break;
    case 1:
        if (isLo) {
            dist = 0.5f;
        } else {
            dist = -0.5f;
        }
        pitch = 0.0f;
        yaw = BtlUtil_WrapAngle(BtlChar_GetPos(chr)->yaw - dist);
        dist = BtlCharApi_GetHeight(objId);
        dist += EftStruggle_GetCamDist(objId, type);
        break;
    case 2:
        dist = 3.14159265f;
        nodeA = 0x30;
        nodeB = 0x30;
        yaw = BtlUtil_WrapAngle(BtlChar_GetPos(chr)->yaw - dist);
        pitch = Mathf_Asin(d.y) - 0.2f;
        dist = BtlCharApi_GetHeight(objId) * 0.4f;
        dist += EftStruggle_GetCamDist(objId, type);
        break;
    }
    ChrCam_SetCut(chr, &D_002EC2A0, &D_002EC2A0, &D_002EC2A0, &D_002EC2A0, &D_002EC2A0, &D_002EC2A0, nodeA, yaw, 0.0f,
                  pitch, 0.0f, dist, 0.0f, nodeA, nodeB, nodeB, 1, 0x45);
}

/* Clash A camera: a one-frame cut around the point between the fighters, swinging with the
   balance. lo/hi are the clashing pair's real fighter indices. */
void BtlClash_SetMidCut(s32 lo, s32 hi, Vec4 *mid, f32 bias) {
    Vec4 d;
    Vec4 look;
    Vec4 a;
    Vec4 b;
    BtlFlagChr *chr = BtlChar_Get(lo);
    f32 ang = 1.5707963f;
    f32 half;
    f32 base;
    f32 yaw;
    f32 pitch;

    BtlOpp_GetDelta(chr, &d);
    half = 0.5f;
    ang = bias * ang;
    base = 50.0f;
    Vec3_Normalize(&d, &d);
    BtlCharApi_GetNodePos(BtlChar_Get(lo)->objId, 0x11, &a);
    ang = ang * half;
    BtlCharApi_GetNodePos(BtlChar_Get(hi)->objId, 0x11, &b);
    Vec4_Lerp(&look, &b, &a, bias * 0.6f + half);
    ang = ang + -1.5707963f;
    yaw = BtlUtil_WrapAngle(atan2f(d.x, d.z) + ang);
    pitch = -Mathf_Asin(d.y);
    pitch *= bias;
    ChrCam_SetCut(chr, mid, &D_002EC2A0, mid, &D_002EC2A0, &look, &D_002EC2A0, -1, yaw, 0.0f, pitch, 0.0f,
                  EftStruggle_GetMidDist() + base, 0.0f, -1, -1, -1, 1, 0x45);
}

/* Clash C camera: a one-frame cut placed at the first point of a stage path, looking along its
   angles. holder is a real fighter index (whichever of the clashing pair holds the camera cut). */
void BtlClash_SetPathCut(s32 holder, s32 n) {
    Vec4 pos;
    Vec4 look;
    BtlClashPath *path = BtlStage_GetPath(n);

    if (path != NULL) {
        f32 *p = path->points;

        pos.x = p[0];
        pos.y = p[1];
        pos.z = p[2];
        pos.w = 1.0f;
        look.x = pos.x + sinf(p[5]);
        look.y = pos.y - sinf(p[4]);
        look.z = pos.z + cosf(p[5]);
        look.w = 1.0f;
        ChrCam_SetCut(BtlChar_Get(holder), &pos, &D_002EC2A0, &pos, &D_002EC2A0, &look, &D_002EC2A0, -1, 0.0f, 0.0f, 0.0f,
                      0.0f, 0.0f, 0.0f, -1, -1, -1, 1, 0x45);
    }
}

#ifdef PORT
/* BT3_TEST_CLASHFIX_OLD=1 (testing, part 79): the two orientation fixes of P0 off (struggle point and end camera as
   before), to compare */
static s32 BtlClash_PortOldFix(void) {
    extern char *getenv(const char *);
    static s32 old = -1;
    if (old < 0) {
        old = getenv("BT3_TEST_CLASHFIX_OLD") != NULL;
    }
    return old;
}

/* (Tag Team, playtest 2026-11-09g #3: the balance of the clash slot that fighter object objId is in, for its beam
   struggle (eft_r.c); the console's single clash balance is slot 0's) */
f32 BtlClash_PortBiasOf(s32 objId) {
    extern int Bt3TagTeam_FighterOfObj(int objId);
    s32 f = Bt3TagTeam_FighterOfObj(objId), slot, lo, hi;
    for (slot = 0; slot < ClashSlotCount(); slot++) {
        ClashPair(slot, &lo, &hi);
        if (f == lo || f == hi) {
            /* (part 79, P0: the slot's bias is lo's point of view -- lead > 0 = lo winning. The struggle puts its team-0
               fighter in rec[0] and reads the bias for it, so when that fighter is the pair's hi (pair 1-2: lo = 1 is
               team 1) the sign is flipped. Pairs 0-x and 2-3 have lo = team 0: unchanged.) */
            return f == lo || BtlClash_PortOldFix() ? BTL_CLASH_A(gBtlChars, slot)->bias : -BTL_CLASH_A(gBtlChars, slot)->bias; /* (part 130: slot 2 too) */
        }
    }
    return gBtlChars->clashA[0].bias;
}
#endif

#ifdef PORT
/* (part 81) The clash assist's resolution helpers (below, with the assist): the number of fighters assisting either of
   a clash's two fighters, and what the assistants get when it is resolved. */
static s32 BtlClash_PortAssistCount(s32 lo, s32 hi);
static void BtlClash_PortResolveAssists(s32 won, s32 lost, s32 damage, s32 flags);
static void BtlClash_PortCineAssists(s32 won, s32 lost);
void BtlClash_PortSecondVictimEnd(s32 a, s32 m);

/* (part 82, the supervisor's rule, one rule for every orbit cut of the struggle: the intro orbits, the camera behind
   the side that is losing ground, the leading side's face close-up, the end orbit) A one-frame orbit cut on fighter x of
   the clash and the SAME cut on every fighter assisting x (once it has reappeared): the clash's two fighters see the
   cut of the pair (a view without a cut of its own shows its partner's), the assistants the cut of the assistants
   (an assistant's view prefers another assistant's cut, else the pair's): btl_cam.c BtlCam_UpdateView, the same
   view selection for every cut. Presentation only (camera cuts). */
/* (part 82) Per clash slot: the struggle's roar was started a second time (an assisted struggle, below). Game state. */
static s32 sPortRoarAgain[PORT_TAGTEAM_CLASH_SLOTS]; /* (part 130: 3) */

static void BtlClash_PortRoleCut(s32 x, s32 isLo, s32 type) {
    s32 a;
    BtlClash_SetOrbitCut(x, isLo, type);
    if (!Bt3TagTeam_Enabled()) {
        return;
    }
    for (a = 0; a < TT_FIGHTER_MAX && a < BtlChar_GetCount(); a++) {
        if (Bt3TagTeam_AssistActive(a) && Bt3TagTeam_AssistOf(a) == x && Bt3TagTeam_AssistFrame(a) > 8) {
            BtlClash_SetOrbitCut(a, isLo, type);
        }
    }
}
#define BTL_CLASH_ORBIT(x, isLo, type) BtlClash_PortRoleCut(x, isLo, type)
#else
#define BTL_CLASH_ORBIT(x, isLo, type) BtlClash_SetOrbitCut(x, isLo, type)
#endif

/* Squashes the clash balance into -0.8..0.8: x / (|x| + 1) with x = lead / 20. */
f32 BtlClash_CalcBias(s32 lead) {
    f32 x = lead * 0.05f;

    return BtlUtil_ClampF(x / (__builtin_fabsf(x) + 1.0f), -0.8f, 0.8f);
}

/* Clash A, one frame. Returns the next state (0 when it is over). lo/hi are the clashing pair's
   real fighter indices (lo is always this pair's team-0 member, hi its team-1 member, by
   ClashPair's construction). */
s32 BtlClash_UpdateA(s32 state, s32 lo, s32 hi, s32 slot) {
    Vec4 a;
    Vec4 b;
    BtlFlagRoster *roster = gBtlChars;
    BtlFlagChr *chr0 = BtlChar_Get(lo);
    BtlFlagChr *chr1 = BtlChar_Get(hi);
    s32 count0 = chr0->clashCountA;
    BtlClashA *c = BTL_CLASH_A(roster, slot); /* (part 130: slot 2 is the side-car) */
    s32 count1 = chr1->clashCountA;

    switch (state) {
    case 1:
        c->timer = 0;
        c->lead = 0;
        state++;
        BtlCharSnd_PlayStream(chr0, 0x8D30);
#ifdef PORT
        if (slot >= 0 && slot < PORT_TAGTEAM_CLASH_SLOTS) {
            sPortRoarAgain[slot] = 0;
        }
#endif
        break;
    case 2:
        if (c->timer == 0) {
            BtlChar_PlayVoice(chr0, 0x14);
        }
        if (c->timer == 0x1E) {
            BtlChar_PlayVoice(chr1, 0x14);
        }
        if (c->timer < 0x1E) {
            BTL_CLASH_ORBIT(lo, 1, 0);
        } else if (c->timer < 0x3C) {
            BTL_CLASH_ORBIT(hi, 0, 0);
        } else {
            if (count1 < count0) {
                c->lead++;
            }
            if (count0 < count1) {
                c->lead--;
            }
            if (c->bias < -0.64f) {
                BTL_CLASH_ORBIT(lo, 1, 1);
            } else if (0.64f < c->bias) {
                BTL_CLASH_ORBIT(hi, 0, 1);
            } else {
                BtlClash_SetMidCut(lo, hi, &c->mid, c->bias);
            }
        }
#ifdef PORT
        /* (part 82, user's playtest: the sound of an assisted struggle stopped half-way. Cause, by the sound trace
           (BT3_SND_VERBOSE=1: "player 3: start .../32744.bin: 1 ch, 24000 Hz, 5.0 s, loop 0" at the struggle's start,
           "stop player 3 at 5.0 s, status 5" = it ran out): the struggle's roar 0x8D30 is ONE one-shot stream of 5.0 s
           = 150 fight frames, started once in state 1 and never repeated; the console's struggle (106 + 16 + 7..17
           frames) ends within it, the assisted one (212 + ...) does not. As the ISO's patch 177: when an assisted
           struggle passes the frame where an unassisted one would have ended (105), the roar is started once more (the
           same channel: it replaces the copy that is ending), so from there it sounds as a console struggle does.) */
        if (slot >= 0 && slot < PORT_TAGTEAM_CLASH_SLOTS && !sPortRoarAgain[slot] && c->timer >= 0x69 &&
            BtlClash_PortAssistCount(lo, hi) > 0) {
            extern char *getenv(const char *);
            extern int printf(const char *, ...);
            extern s32 BtlChar_GetFrame(void);
            sPortRoarAgain[slot] = 1;
            BtlCharSnd_PlayStream(chr0, 0x8D30);
            if (getenv("BT3_TRACE_ASSIST") != NULL) {
                printf("bt3: assist: clash %d: the struggle's roar 0x8D30 started again at struggle frame %d (assisted), fight frame %d%c",
                       (int)slot, (int)c->timer, (int)BtlChar_GetFrame(), 10);
            }
        }
#endif
        c->timer++;
#ifdef PORT
        /* (part 81, decision D4 as the ISO's patch 176: an assisted struggle lasts double, 0x6A -> 0xD4 frames) */
        if (c->timer >= (BtlClash_PortAssistCount(lo, hi) > 0 ? 0xD4 : 0x6A)) {
#else
        if (c->timer >= 0x6A) {
#endif
            c->timer = 0;
            state++;
        }
        break;
    case 3:
        if (c->timer == 0) {
            if (c->lead == 0) {
                c->lead = BtlChar_FrameMod(2) ? 1 : -1;
            }
            if (c->lead > 0) {
                BtlChar_PlayVoice(chr0, 0x15);
            } else {
                BtlChar_PlayVoice(chr1, 0x15);
            }
        }
        if (c->lead > 0) {
            BTL_CLASH_ORBIT(lo, 1, 2);
        } else {
            BTL_CLASH_ORBIT(hi, 0, 2);
        }
        c->timer++;
        if (c->timer >= 0x10) {
            c->timer = 0;
            state++;
        }
        break;
    case 4:
        if (c->lead > 0) {
            c->lead += 4;
        } else {
            c->lead -= 4;
        }
        BtlClash_SetMidCut(lo, hi, &c->mid, c->bias);
        if (__builtin_abs(c->lead) >= 0x47) {
            c->timer = 0;
            state++;
        }
        break;
    case 5:
        if (c->timer == 0) {
            BtlFlagChr *winner;
            BtlFlagChr *loser;
            s32 flags = 0;
            s32 cls;
            s32 loserCls;
            s32 damage;

            winner = chr0;
            loser = chr1;
            if (!(c->lead > 0)) {
                if (c->lead < 0) {
                    winner = chr1;
                    loser = chr0;
                } else if (BtlChar_FrameMod(2) == 0) {
                    winner = chr1;
                    loser = chr0;
                }
            }
            cls = BtlAct_GetCurrentClass(winner);
            loserCls = BtlAct_GetCurrentClass(loser);
            BtlChar_SetHeldFlag(winner, 0xC1);
            BtlChar_SetHeldFlag(winner, 0xC3);
            BtlChar_SetHeldFlag(loser, 0xC2);
#ifdef PORT
            Bt3MatchStats_Clash(winner, loser); /* (part 291: the beam struggle's winner and loser; reads only) */
#endif
            if (BtlSuper_IsThrow(winner, cls)) {
                BtlColl_StartThrow(winner, loser, cls, BtlSuper_GetFlags(winner, cls));
                BtlChar_SetHeldFlag(winner, 0xA0);
#ifdef PORT
                {
                    extern void EftStruggle_PortSetPair(s32 objA, s32 objB);
                    EftStruggle_PortSetPair(winner->objId, loser->objId);
                }
                {   /* (part 93, the user's decision 1: decision D5 for the connection cinematics too) */
                    extern void BtlClash_PortCineArm(s32 lost, s32 n);
                    BtlClash_PortCineArm(winner == chr0 ? hi : lo, BtlClash_PortAssistCount(lo, hi));
                }
                BtlClash_PortCineAssists(winner == chr0 ? lo : hi, winner == chr0 ? hi : lo); /* (part 85) */
#endif
                EftStruggle_End(winner->objId);
            } else {
                damage = BtlSuper_GetDamage(winner, cls, 0, 1);
                damage += BtlSuper_GetDamage(loser, loserCls, 0, 1) / 2;
                switch (cls) {
                case 2:
                    flags = 0x800000;
                    break;
                case 3:
                    flags = 0x1000000;
                    break;
                case 4:
                    flags = 0x2000000;
                    break;
                }
#ifdef PORT
                /* (part 81, decision D5: every assistant in the clash -- either side -- adds 50 % of this initial damage:
                   one assistant x1.5, one on each side x2) */
                {   /* BT3_TRACE_ASSIST (testing) */
                    extern char *getenv(const char *);
                    extern int printf(const char *, ...);
                    s32 n = BtlClash_PortAssistCount(lo, hi);
                    if (getenv("BT3_TRACE_ASSIST") != NULL) {
                        printf("bt3: assist: clash %d resolved: initial damage %d, %d assistant(s) -> %d to fighter %d%c", (int)slot,
                               (int)damage, (int)n, (int)(damage * (2 + n) / 2), (int)(loser == chr0 ? lo : hi), 10);
                    }
                }
                damage = damage * (2 + BtlClash_PortAssistCount(lo, hi)) / 2;
                Bt3MatchStats_DmgBySlot(winner, cls); /* (part 291: the struggle's winner's technique) */
#endif
                BtlMember_Damage(loser, damage, flags);
                BtlChar_PlayVoice(loser, 0x16);
                BtlCharSnd_PlayStream(loser, 0x8D31);
#ifdef PORT
                {
                    extern void EftStruggle_PortSetPair(s32 objA, s32 objB);
                    EftStruggle_PortSetPair(winner->objId, loser->objId);
                }
                BtlClash_PortResolveAssists(winner == chr0 ? lo : hi, winner == chr0 ? hi : lo, damage, flags);
#endif
                EftStruggle_End(-1);
            }
            BtlChar_RaiseFirstClash(winner);
            c->winner = winner->player;
#ifdef PORT
            {   /* BT3_TRACE_SEQ (testing, part 79): who won the clash of blows and around whom the end camera orbits */
                extern char *getenv(const char *);
                extern int printf(const char *, ...);
                if (getenv("BT3_TRACE_SEQ") != NULL) {
                    s32 cam = c->winner == (BtlClash_PortOldFix() ? 0 : chr0->player) ? hi : lo;
                    s32 won = winner == chr0 ? lo : hi;
                    printf("bt3: clash %d: %d-%d won by fighter %d (side %d, lead %d), end camera orbits %d (the %s)%c", (int)slot,
                           (int)lo, (int)hi, (int)won, (int)c->winner, (int)c->lead, (int)cam, cam == won ? "WINNER" : "loser", 10);
                }
            }
#endif
        }
#ifdef PORT
        /* (part 79, P0: the end camera orbits the loser. winner is the winner's side (its `player`, 0 / 1); the console
           compared it with side 0 -- its lo's. For pair 1-2 lo is fighter 1, side 1: when fighter 2 won the camera
           orbited fighter 2, the winner. Compared with lo's own side: unchanged for every pair whose lo is side 0.) */
        if (c->winner == (BtlClash_PortOldFix() ? 0 : chr0->player)) {
#else
        if (c->winner == 0) {
#endif
            BTL_CLASH_ORBIT(hi, 0, 0);
        } else {
            BTL_CLASH_ORBIT(lo, 1, 0);
        }
        c->lead = 0;
        state = 0;
        break;
    }
    c->bias = BtlClash_CalcBias(c->lead);
    BtlCharApi_GetNodePos(chr0->objId, 0x11, &a);
    BtlCharApi_GetNodePos(chr1->objId, 0x11, &b);
    Vec4_Lerp(&c->mid, &b, &a, c->bias * 0.5f + 0.5f);
    return state;
}

/* Clash B, one frame. Returns the next state (0 when it is over). lo/hi: see BtlClash_UpdateA. */
s32 BtlClash_UpdateB(s32 state, s32 lo, s32 hi, s32 slot) {
    BtlClashB *c = BTL_CLASH_B(gBtlChars, slot);
    BtlFlagChr *chr0 = BtlChar_Get(lo);
    BtlFlagChr *chr1 = BtlChar_Get(hi);

    switch (state) {
    case 6:
        c->timer = 0;
        state = 7;
        ChrCam_RequestCut(chr0, 1, 6);
        break;
    case 7:
        if (c->timer == 0) {
            BtlChar_PlayVoice(chr0, 0x18);
        }
        if (c->timer == 0xF) {
            BtlChar_PlayVoice(chr1, 0x18);
        }
        c->timer++;
        if (c->timer >= 0x4C) {
            c->timer = 0;
            state = 8;
        }
        if (!BtlClash_BothInActionFA(slot)) {
            state = 0;
            BtlClash_EndActionFA(lo);
            BtlClash_EndActionFA(hi);
        }
        break;
    case 8:
        if (c->timer == 0) {
            s32 win;
            BtlFlagChr *winner;
            BtlFlagChr *loser;

            if (chr1->clashCountB < chr0->clashCountB) {
                win = 0;
            } else if (chr0->clashCountB < chr1->clashCountB) {
                win = 1;
            } else {
                win = BtlChar_FrameMod(2) == 0;
            }
            winner = win == 0 ? chr0 : chr1;
            loser = win == 0 ? chr1 : chr0;
            BtlChar_SetFlag(winner, 0xBF);
            BtlChar_SetFlag(loser, 0xC0);
#ifdef PORT
            Bt3MatchStats_Clash(winner, loser); /* (part 291: the clash of blows' winner and loser; reads only) */
#endif
            BtlChar_PlayVoice(winner, 0x19);
            BtlChar_RaiseFirstClash(winner);
            ChrCam_EndCut(chr0);
            c->winner = win;
        }
        c->timer++;
        if (!BtlClash_BothInActionFA(slot)) {
            state = 0;
        }
        break;
    }
    return state;
}

/* Clash C, one frame: every exchange moves the pair to a random point of a random stage path.
   lo/hi: see BtlClash_UpdateA. */
s32 BtlClash_UpdateC(s32 state, s32 lo, s32 hi, s32 slot) {
    BtlClashC *c = BTL_CLASH_C(gBtlChars, slot);
    BtlFlagChr *chr0 = BtlChar_Get(lo);
    BtlFlagChr *chr1 = BtlChar_Get(hi);
    BtlClashPath *path;
    BtlFlagChr *winner;
    BtlFlagChr *loser;

    switch (state) {
    case 9:
        c->count = 0;
        c->path = (BtlChar_Rand() >> 2) % (u32)(BtlStage_GetPathCount() - 1) + 1;
        c->hold = (BtlChar_Rand() >> 2) % 10 < 7 ? 2 : 1;
        path = BtlStage_GetPath(c->path);
        if (path != NULL) {
            c->point = (BtlChar_Rand() >> 2) % (u32)(path->end - path->first) + path->first;
        } else {
            c->point = 0;
        }
        c->prevPick = -1;
        c->pick = (BtlChar_Rand() >> 2) & 3;
        if (Battle_GetMode() == 1) {
            c->level = gProgress->unk3C;
        } else {
            c->level = 1;
        }
        state++;
        break;
    case 10:
        if (BtlClash_BothInActionFC(slot)) {
            BtlClash_SetPathCut(lo, c->path);
        }
        if (BtlChar_TestFlag(chr0, 0xC4) && BtlChar_TestFlag(chr1, 0xC4)) {
            if (chr0->unkE58 >= 0) {
                BtlAct_CountAndMarkOpponent(chr0);
            } else {
                BtlAct_CountAndMarkOpponent(chr1);
            }
            c->count++;
            if (c->count >= 7 && chr0->clashCountB != chr1->clashCountB) {
                if (chr1->clashCountB < chr0->clashCountB) {
                    winner = chr0;
                    loser = chr1;
                } else {
                    winner = chr1;
                    loser = chr0;
                }
                BtlChar_SetFlag(winner, 0xC7);
                state++;
                BtlChar_SetFlag(loser, 0xC8);
#ifdef PORT
                Bt3MatchStats_Clash(winner, loser); /* (part 291: the chase clash's winner and loser; reads only) */
#endif
            } else {
                c->hold--;
                if (c->hold <= 0) {
                    s32 prev = c->path;
                    s32 n = (BtlChar_Rand() >> 2) % (u32)(BtlStage_GetPathCount() - 2);
                    c->path = n + 1;
                    if (c->path >= prev) {
                        c->path = n + 2;
                    }
                    c->hold = (BtlChar_Rand() >> 2) % 10 < 7 ? 2 : 1;
                    c->point = 0;
                    path = BtlStage_GetPath(c->path);
                    if (path != NULL) {
                        c->point = (BtlChar_Rand() >> 2) % (u32)(path->end - path->first) + path->first;
                    }
                } else {
                    path = BtlStage_GetPath(c->path);
                    if (path != NULL) {
                        s32 prev = c->point;
                        c->point = (BtlChar_Rand() >> 2) % (u32)(path->end - path->first - 1) + path->first;
                        if (c->point >= prev) {
                            c->point++;
                        }
                    } else {
                        c->point = 0;
                    }
                }
                c->prevPick = c->pick;
                c->pick = (BtlChar_Rand() >> 2) & 3;
                BtlChar_SetFlag(chr0, 0xC5);
                BtlChar_SetFlag(chr1, 0xC5);
            }
        }
        if (!BtlClash_BothInActionFB(slot) && !BtlClash_BothInActionFC(slot)) {
            state = 0;
            BtlClash_EndActionFC(lo);
            BtlClash_EndActionFC(hi);
        }
        break;
    case 11:
        if (!BtlClash_BothInActionFC(slot)) {
            state = 0;
        }
        break;
    }
    return state;
}

/* Runs one slot's clash sequence for one frame: starts one when its pair both enter a clash
   action, then steps it. */
static void BtlClash_UpdateSlot(s32 slot) {
    s32 *state = &BTL_CLASH_STATE(gBtlChars, slot);
    s32 lo, hi;

    ClashPair(slot, &lo, &hi);
#ifdef PORT
    /* (part 261) a pair with a fighter the fight does not have (match setup slot "none", Bt3TagTeam_Absent: 1 vs 1,
       1 vs 2 ...) never starts a clash. Such a fighter's record shares its leader's object (btl_char_mgr.c), so it
       looked "in a clash action" whenever its leader was: in a 1 vs 1 slot 1 = (1, 2) started a phantom clash on
       fighter 1 next to the real 0-1 one and, when it resolved first, let fighter 1 out of the real one with no winner.
       Absent is 0 for every fighter that exists: fights with all their fighters are unchanged. */
    if (*state == 0 && (Bt3TagTeam_Absent(lo) || Bt3TagTeam_Absent(hi))) {
        return;
    }
#endif
    if (*state == 0) {
        if (BtlClash_BothInClashA(slot)) {
            *state = 1;
        }
        if (BtlClash_BothInActionFA(slot)) {
            *state = 6;
        }
        if (BtlClash_BothInActionFB(slot)) {
            *state = 9;
        }
#ifdef PORT
        if (*state != 0) { /* BT3_TRACE_SEQ (testing): a clash starts */
            extern char *getenv(const char *);
            extern int printf(const char *, ...);
            extern s32 BtlChar_GetFrame(void);
            if (getenv("BT3_TRACE_SEQ") != NULL) {
                printf("bt3: clash %d: fighters %d-%d, kind %d, fight frame %d%c", (int)slot, (int)lo, (int)hi, (int)*state,
                       (int)BtlChar_GetFrame(), 10);
            }
        }
#endif
    }
    switch (*state) {
    case 0:
#ifdef PORT
        /* (Tag Team, playtest 2026-11-09d: an idle slot let out ITS pair from their clash actions every frame. With two
           slots one fighter can be in both pairs (0 clashing with 3 in slot 0, and 3 the target of 2 in slot 1): the
           idle slot 1 then cut fighter 3's clash with 0 the frame after it started, just before the quicktime. With Tag
           Team the fighters left in a clash action without a running clash are let out once, after every slot has run,
           in BtlClash_Update.) */
        if (Bt3TagTeam_Enabled()) {
            break;
        }
#endif
        BtlClash_HoldClashA(lo);
        BtlClash_HoldClashA(hi);
        BtlClash_EndActionFA(lo);
        BtlClash_EndActionFA(hi);
        break;
    case 1:
    case 2:
    case 3:
    case 4:
    case 5:
        *state = BtlClash_UpdateA(*state, lo, hi, slot);
        if (!BtlClash_BothInClashA(slot)) {
            BtlClash_HoldClashA(lo);
            BtlClash_HoldClashA(hi);
            *state = 0;
        }
        break;
    case 6:
    case 7:
    case 8:
        *state = BtlClash_UpdateB(*state, lo, hi, slot);
        break;
    case 9:
    case 10:
    case 11:
        *state = BtlClash_UpdateC(*state, lo, hi, slot);
        break;
    }
#ifdef PORT
    {   /* BT3_TRACE_SEQ (testing): a slot's state changes */
        static s32 prevState[8];
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        extern s32 BtlChar_GetFrame(void);
        if (slot < 8 && prevState[slot] != *state && getenv("BT3_TRACE_SEQ") != NULL) {
            printf("bt3: clash %d: %d-%d state %d -> %d (actions 0x%X 0x%X), fight frame %d%c", (int)slot, (int)lo, (int)hi,
                   (int)prevState[slot], (int)*state, (int)BtlAct_GetCurrent(BtlChar_Get(lo)),
                   (int)BtlAct_GetCurrent(BtlChar_Get(hi)), (int)BtlChar_GetFrame(), 10);
        }
        if (slot < 8) {
            prevState[slot] = *state;
        }
    }
    if (*state != 0 && Bt3TagTeam_Enabled()) {
        /* Tag Team (playtest 2026-11-09, owner's rule): a clash (a beam struggle above all) is a connected sequence of
           its two fighters, like a throw: its cameras only in their quadrants (the full-screen priority of their cuts
           is dropped, btl_cam.c), the freeze only on them (BtlChars_UpdateFreeze), nobody else can hit them, targets
           locked. Renewed every frame of the clash; it ends with its minimum hold once the clash is over. */
        extern void Bt3TagTeam_SetPair(int a, int b);
        Bt3TagTeam_SetPair(lo, hi);
    }
#endif
}

#ifdef PORT
/*
 * Part 80: the clash assist (user's decisions, ROADMAP_NEXT.md "CLASH ASSIST"), core for humans.
 * A fighter whose teammate is in a running beam struggle (clash A, states 1..4, both fighters in a struggle of beam
 * techniques) presses L3+R3 and, when eligible, pays 3 ki bars, vanishes, reappears beside its teammate and holds its
 * OWN beam power's firing pose facing the enemy; every frame it mashes (input 51, a direction) counts in full for its
 * teammate's score (clashPower). It is a member of the pair's connected sequence (sAssistOf): stopped with it,
 * shielded, its view shows the clash. It is NOT in a clash action (0x130..0x132 / 0xFA..0xFC): the other clash slot
 * cannot see a second, phantom clash. It is let go when the struggle ends (the resolution rules are part 81).
 * Only in Tag Team fights of 4; eligibility is by team (the teammate f ^ 2).
 */
extern s32 BtlSuper_GetType(BtlFlagChr *chr, s32 slot);
extern s32 BtlMember_HasKi(BtlFlagChr *chr, s32 amount);
extern s32 BtlMember_SpendKi(BtlFlagChr *chr, s32 amount, s32 force);
extern s32 BtlInput_IsPressed(BtlFlagChr *chr, u32 mask);
extern s32 BtlChar_IsFree(BtlFlagChr *chr);
extern s32 BtlChar_IsFrozen(BtlFlagChr *chr);
extern void BtlAct_Request(BtlFlagChr *chr, s32 id);
extern s32 BtlCharApi_IsInTechnique(s32 objId);
extern s32 BtlCharApi_IsInSkill(s32 objId);
extern s32 BtlCharApi_IsInRushSequence(s32 objId);
extern s32 BtlCharApi_HasCamPriority(s32 objId);
extern void BtlCharApi_GetBasePos(s32 objId, Vec4 *out);

#define BTL_ASSIST_KI 60000 /* 3 bars */

/* 1 when technique type t is an energy technique (the game's own classes: 0, 1, 7 normal energy, 2, 3 chargeable
   energy, 9 energy after a teleport; 4, 6 rushes, 8 assault, 10 throw). */
static s32 BtlClash_PortIsEnergyType(s32 t) {
    return t == 0 || t == 1 || t == 2 || t == 3 || t == 7 || t == 9;
}

/* A technique slot (2..4) of the fighter's skill tree whose technique is a beam power that can start a beam struggle:
   an energy technique whose own effect data says it clashes head-on (eft_g.c EftShot_PortCanStruggle: the very test
   EftHit_ClashTech makes when two shots meet); the first one, -1 none. */
s32 BtlClash_PortBeamSlot(BtlFlagChr *chr) {
    extern s32 EftShot_PortCanStruggle(s32 objId, s32 slot);
    s32 s;
    for (s = 2; s <= 4; s++) {
        if (BtlClash_PortIsEnergyType(BtlSuper_GetType(chr, s)) && EftShot_PortCanStruggle(chr->objId, s) == 1) {
            return s;
        }
    }
    return -1;
}

/* 1 when the fighter is in a beam struggle: a clash A action of an energy technique (not a rush clash). */
static s32 BtlClash_PortInBeamStruggle(BtlFlagChr *chr) {
    s32 cls;
    if (!BtlCharApi_IsInClashA(chr->objId)) {
        return 0;
    }
    cls = BtlAct_GetCurrentClass(chr);
    if (cls < 2 || cls > 4) {
        return 0;
    }
    return BtlClash_PortIsEnergyType(BtlSuper_GetType(chr, cls));
}

/* The running beam struggle fighter f is in (its slot, the other fighter), -1 none. */
static s32 BtlClash_PortStruggleOf(s32 f, s32 *enemy) {
    s32 slot, lo, hi;
    for (slot = 0; slot < ClashSlotCount(); slot++) {
        s32 st = BTL_CLASH_STATE(gBtlChars, slot);
        ClashPair(slot, &lo, &hi);
        if (st >= 1 && st <= 5 && (f == lo || f == hi) && BtlClash_PortInBeamStruggle(BtlChar_Get(lo)) &&
            BtlClash_PortInBeamStruggle(BtlChar_Get(hi))) {
            *enemy = f == lo ? hi : lo;
            return slot;
        }
    }
    return -1;
}

static s32 BtlClash_PortAssistTrace(void) {
    extern char *getenv(const char *);
    static s32 on = -1;
    if (on < 0) {
        on = getenv("BT3_TRACE_ASSIST") != NULL;
    }
    return on;
}

/* Why fighter t may not join its teammate's struggle now (0 = it may). */
static const char *BtlClash_PortAssistRefusal(s32 t) {
    BtlFlagChr *chr = BtlChar_Get(t);
    s32 obj = chr->objId, act = BtlAct_GetCurrent(chr);
    if (Bt3TagTeam_Absent(t) || Bt3TagTeam_IsOut(t) || !BtlChar_IsFree(chr)) {
        return "not free (out, down or in a reaction)";
    }
    if (Bt3TagTeam_AssistOf(t) >= 0 || Bt3TagTeam_SeqMask(t) != 0) {
        return "already in a sequence";
    }
    if (BtlCharApi_IsInClashA(obj) || (act >= 0xFA && act <= 0xFC) || BtlCharApi_IsInTechnique(obj) || BtlCharApi_IsInSkill(obj) ||
        BtlCharApi_IsInRushSequence(obj) || BtlCharApi_HasCamPriority(obj) || BtlChar_IsFrozen(chr)) {
        return "busy (technique, skill, clash, cinematic or stopped)";
    }
    if (BtlClash_PortBeamSlot(chr) < 0) {
        return "no beam power that starts a struggle";
    }
    if (!BtlMember_HasKi(chr, BTL_ASSIST_KI)) {
        return "less than 3 ki bars";
    }
    return NULL;
}

/* BT3_TEST_ASSIST=<fighter> (and BT3_TEST_ASSIST_ALSO=<fighter>) (testing): that fighter presses L3+R3 every frame. */
static s32 BtlClash_PortTestAssist(s32 t) {
    extern char *getenv(const char *);
    extern s32 atoi(const char *);
    static s32 a = -2, b;
    if (a == -2) {
        a = getenv("BT3_TEST_ASSIST") != NULL ? atoi(getenv("BT3_TEST_ASSIST")) : -1;
        b = getenv("BT3_TEST_ASSIST_ALSO") != NULL ? atoi(getenv("BT3_TEST_ASSIST_ALSO")) : -1;
    }
    return t >= 0 && (t == a || t == b);
}

/* (part 105, ROADMAP_MASTER phase B: the CPU helps its teammate in a beam struggle) A CPU with its AI on (and the option
   `assist_cpu`, bt3_newmech.c) joins its teammate's struggle as a player would with L3 + R3 -- the same eligibility
   (BtlClash_PortAssistRefusal: free, not in a sequence, technique, skill, clash or cinematic, a beam power, 3 ki bars),
   the same cost and the same assist -- when:
   - it has been able to for BTL_ASSIST_CPU_DELAY frames in a row (a reaction time; the same 0.5 s as a CPU's fusion
     answer). Alternative (the PS2 mod's patch 184): at once, the first frame it is free and able;
   - its teammate is not ahead in the struggle (its score is not above the enemy's): a struggle it can lose. Alternative
     (patch 184): always;
   - it is not asking for / answering / dancing a fusion, nor reviving (the locks of the other CPU decisions);
   - its last CPU assist started BTL_ASSIST_CPU_COOLDOWN frames ago or more (once per struggle in practice).
   No random draw (the patch had none either). Its streak and its last assist are game state (this file's statics),
   reset per fight (BtlClash_PortAssistReset). BT3_TRACE_ASSIST prints each decision. */
#define BTL_ASSIST_CPU_DELAY 15     /* 0.5 s */
#define BTL_ASSIST_CPU_COOLDOWN 300 /* 10 s */
static s32 sCpuAssistFrom[TT_FIGHTER_MAX], sCpuAssistSeen[TT_FIGHTER_MAX] = {-10, -10, -10, -10, -10, -10}, sCpuAssistLast[TT_FIGHTER_MAX] = {-100000, -100000, -100000, -100000, -100000, -100000};
static s32 BtlClash_PortAssistTrace(void);
static s32 BtlClash_PortCpuAssist(s32 t, s32 f, s32 enemy) {
    extern s32 BtlCharApi_IsInputInjected(s32 objId);
    extern int Bt3Match_NoAi(int f), Bt3NewMech_AssistCpuOn(void);
    extern s32 BtlFuse_PortBusy(s32 f), BtlRevive_PortActive(s32 f);
    extern s32 BtlChar_GetFrame(void);
    extern int printf(const char *, ...);
    s32 now = BtlChar_GetFrame(), mine, theirs;
    if (!Bt3NewMech_AssistCpuOn() || !BtlCharApi_IsInputInjected(BtlChar_Get(t)->objId) || Bt3Match_NoAi(t) ||
        BtlFuse_PortBusy(t) || BtlRevive_PortActive(t) || now - sCpuAssistLast[t] < BTL_ASSIST_CPU_COOLDOWN) {
        return 0;
    }
    if (sCpuAssistSeen[t] != now - 1) { /* (a new streak of frames it could assist) */
        sCpuAssistFrom[t] = now;
    }
    sCpuAssistSeen[t] = now;
    if (now - sCpuAssistFrom[t] < BTL_ASSIST_CPU_DELAY) {
        return 0;
    }
    mine = BtlChar_Get(f)->clashCountA;
    theirs = enemy >= 0 && enemy < BtlChar_GetCount() ? BtlChar_Get(enemy)->clashCountA : 0;
    if (mine > theirs) {
        return 0; /* (its teammate is ahead: not needed now; asked again every frame) */
    }
    sCpuAssistLast[t] = now;
    if (BtlClash_PortAssistTrace()) {
        printf("bt3: assist: CPU fighter %d decides to assist %d (able for %d frames, score %d vs %d), fight frame %d%c", (int)t, (int)f,
               (int)(now - sCpuAssistFrom[t]), (int)mine, (int)theirs, (int)now, 10);
    }
    return 1;
}

/* Fighter a's assist mash this frame (btl_char_action.c, its assist action): counts for the teammate it assists. */
void BtlClash_PortAssistMash(s32 a) {
    s32 m = Bt3TagTeam_AssistOf(a);
    if (m >= 0 && m < BtlChar_GetCount()) {
        BtlChar_Get(m)->clashCountA++;
    }
}

/* (part 81) The number of fighters assisting fighter lo or fighter hi right now. */
static s32 BtlClash_PortAssistCount(s32 lo, s32 hi) {
    s32 j, n = 0;
    if (!Bt3TagTeam_Enabled()) {
        return 0;
    }
    for (j = 0; j < TT_FIGHTER_MAX && j < BtlChar_GetCount(); j++) {
        if (Bt3TagTeam_AssistActive(j) && (Bt3TagTeam_AssistOf(j) == lo || Bt3TagTeam_AssistOf(j) == hi)) {
            n++;
        }
    }
    return n;
}

/* (part 81, the user's rule: the assistants share the end of the clash with the fighter they helped) A beam struggle
   between won and lost is resolved (state 5, the frame the loser gets its loss flag 0xC2): the losing side's assistant
   gets EXACTLY what the losing fighter gets, at the same time: the same damage (D5: the whole amount, as the ISO's patch
   171 -- each participant of the losing side takes it in full) with the same flags, the same voice, and the loss action
   0x104 (the white flash, the torn-clothes model reload when its costume is still undamaged, the backwards fall, then
   0xD9), requested now so it starts the same frame as the loser's (the loser requests it from its flag next frame). The
   winning side's assistant goes back to its neutral action. Both stay members of the pair's sequence until it ends
   (bt3_tagteam.c Bt3TagTeam_FinishAssist / AssistBusy): stopped with the pair, in the torn-clothes stop of the pair
   (BtlChange_PortPairMask), shielded. */
/* (part 84, testing) Fight frame a losing assistant was given its loss, -1 none: BT3_TRACE_ASSIST checks it reaches 0x104. */
static s32 sPortLossAt[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1};
static void BtlClash_PortAssistLoss(s32 a, s32 damage, s32 flags);

static void BtlClash_PortResolveAssists(s32 won, s32 lost, s32 damage, s32 flags) {
    extern s32 BtlChar_GetFrame(void);
    extern int printf(const char *, ...);
    s32 a;
    if (!Bt3TagTeam_Enabled()) {
        return;
    }
    for (a = 0; a < TT_FIGHTER_MAX && a < BtlChar_GetCount(); a++) {
        s32 m = Bt3TagTeam_AssistOf(a);
        BtlFlagChr *chr = BtlChar_Get(a);
        if (!Bt3TagTeam_AssistActive(a) || (m != won && m != lost)) {
            continue;
        }
        Bt3TagTeam_FinishAssist(a);
        if (m == lost) {
            Bt3MatchStats_DmgBySlot(BtlChar_Get(won), BtlAct_GetCurrentClass(BtlChar_Get(won))); /* (part 291: the winner's) */
            BtlClash_PortAssistLoss(a, damage, flags);
        } else {
            BtlAct_Request(chr, 0xB);
        }
        if (BtlClash_PortAssistTrace()) {
            printf("bt3: assist: fighter %d (assisting %d) %s the clash: %s, fight frame %d%c", (int)a, (int)m,
                   m == lost ? "LOSES" : "wins", m == lost ? "same damage, loss action 0x104" : "back to neutral",
                   (int)BtlChar_GetFrame(), 10);
            if (m == lost) {
                printf("bt3: assist: damage %d to fighter %d and to its assistant %d%c", (int)damage, (int)lost, (int)a, 10);
            }
        }
    }
}

/* The losing side's assistant a: the damage (with the loser's flags), the voice, and the loss action 0x104. */
static void BtlClash_PortAssistLoss(s32 a, s32 damage, s32 flags) {
    extern s32 BtlChar_GetFrame(void);
    extern int printf(const char *, ...);
    extern s32 BtlCharApi_GetHp(s32 objId);
    BtlFlagChr *chr = BtlChar_Get(a);
    s32 hp0 = BtlCharApi_GetHp(chr->objId), got;
    got = ((s32 (*)(BtlFlagChr *, s32, s32))BtlMember_Damage)(chr, damage, flags);
    if (BtlClash_PortAssistTrace()) {
        printf("bt3: assist: fighter %d health %d -> %d (damage applied %d of %d)%c", (int)a, (int)hp0,
               (int)BtlCharApi_GetHp(chr->objId), (int)got, (int)damage, 10);
    }
    BtlChar_PlayVoice(chr, 0x16);
    BtlChar_SetHeldFlag(chr, 0xC2);
    /* (part 84, user's playtest: sometimes the losing assistant took the damage but no fall / torn clothes. Cause,
       reproduced with the assistant pressing Triangle at the end (BT3_TEST_BTN2 mask 4): the plain request of 0x104 was
       overwritten the next frame by its neutral action's own request (a ki blast, 0xAE) before the dispatcher served it.
       The loss is now forced as the game forces a finishing technique's loss: held flag 0xAB, turned into 0x104 by
       BtlAct_CheckForced AFTER the action's own decisions.) */
    BtlChar_SetHeldFlag(chr, 0xAB);
    BtlAct_Request(chr, 0x104);
    if (a >= 0 && a < TT_FIGHTER_MAX) {
        sPortLossAt[a] = BtlChar_GetFrame();
    }
}

/* (part 87, the user's design, replacing part 85's) The struggle was won by a power that starts a connection cinematic
   (the branch above: BtlColl_StartThrow, the winner 0x12F, the loser 0x13B). Every assist ends now (its beam and the
   rest of its effects removed at once: eft_det_a.c EftDet_PortAssistCleanup, from Bt3TagTeam_FinishAssist):
   - the WINNING side's assistant leaves the sequence altogether: back to its neutral action, free to move (control /
     AI back) while the cinematic plays, outside it;
   - the LOSING side's assistant stays a member of the pair's sequence as a second victim: it plays the victim's
     animations beside it (btl_char_action.c BtlAct_PortCineVictim) and its quadrant shows the cinematic as the
     victim's (btl_cam.c). When the cinematic is over (the winner out of its technique actions) it takes the damage the
     loser took in it (the loser's health at the resolution minus its health then) and the loss 0x104, the same frame
     the loser falls (BtlClash_PortUpdateAssist). */
static void BtlClash_PortCineAssists(s32 won, s32 lost) {
    extern s32 BtlChar_GetFrame(void);
    extern int printf(const char *, ...);
    extern s32 BtlCharApi_GetHp(s32 objId);
    s32 a;
    if (!Bt3TagTeam_Enabled()) {
        return;
    }
    for (a = 0; a < TT_FIGHTER_MAX && a < BtlChar_GetCount(); a++) {
        s32 m = Bt3TagTeam_AssistOf(a);
        if (!Bt3TagTeam_AssistActive(a) || (m != won && m != lost)) {
            continue;
        }
        Bt3TagTeam_FinishAssist(a);
        if (m == won) {
            Bt3TagTeam_EndAssist(a);
            BtlAct_Request(BtlChar_Get(a), 0xB);
        } else {
            Bt3TagTeam_SetAssistCine(a, 2, BtlCharApi_GetHp(BtlChar_Get(lost)->objId));
        }
        if (BtlClash_PortAssistTrace()) {
            printf("bt3: assist: fighter %d (assisting %d): the struggle becomes the connection cinematic of %d on %d: %s, fight frame %d%c",
                   (int)a, (int)m, (int)won, (int)lost, m == won ? "assist over, out of the sequence, free (neutral)" : "second victim beside the victim",
                   (int)BtlChar_GetFrame(), 10);
        }
    }
}

/* (part 89) The end of a connection cinematic for its second victim a (victim m has left its part of the cinematic,
   0x139..0x13B, into its next action): the damage the victim took in the cinematic, the victim's held landing flags,
   and the victim's next action (forced after its own decisions); a victim knocked out (0xEB) gives a standing second
   victim the cinematic's knockdown 0xD5. Called from the victim's dispatch the frame it leaves (btl_char_action.c),
   or from BtlClash_PortUpdateAssist as a fallback. */
/* (per second victim: its victim reached its part of the cinematic; game state) */
static s32 sPortCineSeen[TT_FIGHTER_MAX];

/* (part 93, the user's decision 1) Decision D5 -- every assistant of the clash, either side, adds +50 % -- applied to a
   connection cinematic's damage too, as the normal resolution applies it to the struggle's damage (BtlClash_UpdateA
   state 5). The cinematic deals its own damage on its hit events; when the victim leaves its part of the cinematic
   (btl_char_action.c, the victim's dispatch) the damage it took in it is known: the victim then takes that x n / 2 more
   (n assistants), exactly, and a second victim takes the whole (cinematic + D5), as the losing assistant of a normal
   clash takes the whole amount. Per victim: the assistants counted at the resolution (0 none) and its health then. */
static s32 sPortCineN[TT_FIGHTER_MAX], sPortCineHp0[TT_FIGHTER_MAX];

void BtlClash_PortCineArm(s32 lost, s32 n) {
    extern s32 BtlCharApi_GetHp(s32 objId);
    extern int printf(const char *, ...);
    extern s32 BtlChar_GetFrame(void);
    if (lost < 0 || lost >= TT_FIGHTER_MAX) {
        return;
    }
    sPortCineN[lost] = n;
    sPortCineHp0[lost] = BtlCharApi_GetHp(BtlChar_Get(lost)->objId);
    if (n > 0 && BtlClash_PortAssistTrace()) {
        printf("bt3: assist: connection cinematic on %d with %d assistant(s): its damage x%d/2 (D5), health now %d, fight frame %d%c", (int)lost,
               (int)n, (int)(2 + n), (int)sPortCineHp0[lost], (int)BtlChar_GetFrame(), 10);
    }
}

void BtlClash_PortCineVictimLeft(s32 m) {
    extern s32 BtlCharApi_GetHp(s32 objId);
    extern int printf(const char *, ...);
    extern s32 BtlChar_GetFrame(void);
    s32 took, extra, hp;
    if (m < 0 || m >= TT_FIGHTER_MAX || sPortCineN[m] <= 0) {
        return;
    }
    hp = BtlCharApi_GetHp(BtlChar_Get(m)->objId);
    took = sPortCineHp0[m] - hp;
    extra = took > 0 ? took * sPortCineN[m] / 2 : 0;
    if (extra > 0) {
        Bt3MatchStats_DmgByLast(m, 0); /* (part 291: the cinematic's extra, its owner's: the last foe that hit m, other) */
        ((s32 (*)(BtlFlagChr *, s32, s32))BtlMember_Damage)(BtlChar_Get(m), extra, 0x1C3 /* exact, no defense / scaling / halving */);
    }
    if (BtlClash_PortAssistTrace()) {
        printf("bt3: assist: connection cinematic on %d over: it took %d in the cinematic, D5 with %d assistant(s) adds %d: %d in all (x%d/2), health %d -> %d, fight frame %d%c",
               (int)m, (int)took, (int)sPortCineN[m], (int)extra, (int)(took + extra), (int)(2 + sPortCineN[m]), (int)hp,
               (int)BtlCharApi_GetHp(BtlChar_Get(m)->objId), (int)BtlChar_GetFrame(), 10);
    }
    sPortCineN[m] = 0;
}

static s32 sPortLowDone; /* (testing, BT3_TEST_LOWHP) */
void BtlClash_PortAssistReset(void) { /* (part 90: a new fight) */
    s32 f;
    sPortLowDone = 0;
    for (f = 0; f < TT_FIGHTER_MAX; f++) { /* (part 130) */
        sCpuAssistFrom[f] = 0; /* (part 105) */
        sCpuAssistSeen[f] = -10;
        sCpuAssistLast[f] = -100000;
        sPortCineN[f] = 0; /* (part 93) */
        sPortCineSeen[f] = 0;
        sPortLossAt[f] = -1;
    }
}

void BtlClash_PortSecondVictimEnd(s32 a, s32 m) {
    extern s32 BtlChar_GetFrame(void);
    extern int printf(const char *, ...);
    extern s32 BtlCharApi_GetHp(s32 objId);
    extern void BtlAct_PortForce(s32 f, s32 action);
    extern void BtlAct_PortSecondVictimClear(s32 f);
    s32 w = Bt3TagTeam_SeqPartner(m), va = BtlAct_GetCurrent(BtlChar_Get(m)), took, k;
    static const s32 kCopy[] = {0x1D, 0x1E, 0x33, 0x35};
    if (a < 0 || a >= TT_FIGHTER_MAX || Bt3TagTeam_AssistCine(a) != 2) {
        return;
    }
    sPortCineSeen[a] = 0;
    took = Bt3TagTeam_AssistCineHp(a) - BtlCharApi_GetHp(BtlChar_Get(m)->objId);
    Bt3TagTeam_SetAssistCine(a, 0, 0);
    BtlAct_PortSecondVictimClear(a);
    if (BtlClash_PortAssistTrace()) {
        printf("bt3: assist: connection cinematic of %d on %d over: second victim %d LOSES: the loser took %d, the same to it, the victim's next action 0x%X, fight frame %d%c",
               (int)w, (int)m, (int)a, (int)took, (int)va, (int)BtlChar_GetFrame(), 10);
    }
    {
        BtlFlagChr *chr = BtlChar_Get(a);
        s32 hp0 = BtlCharApi_GetHp(chr->objId);
        if (took > 0) {
            Bt3MatchStats_DmgByLast(m, 0); /* (part 291: the second victim's share, the owner of m's cinematic, other) */
            ((s32 (*)(BtlFlagChr *, s32, s32))BtlMember_Damage)(chr, took, 0);
        }
        if (BtlClash_PortAssistTrace()) {
            printf("bt3: assist: fighter %d health %d -> %d%c", (int)a, (int)hp0, (int)BtlCharApi_GetHp(chr->objId), 10);
        }
        for (k = 0; k < 4; k++) {
            if (BtlChar_TestFlag(BtlChar_Get(m), kCopy[k])) {
                BtlChar_SetHeldFlag(chr, kCopy[k]);
            }
        }
        /* (a victim knocked out by the cinematic goes to its knock-out action 0xEB: a second victim still standing
           takes the cinematic's knockdown 0xD5 instead) */
        BtlAct_PortForce(a, va == 0xEB && BtlCharApi_GetHp(chr->objId) > 0 ? 0xD5 : va < 0x139 || va > 0x13B ? va : 0xD5);
        sPortLossAt[a] = -1;
    }
}

/* Once a frame, after the slots ran: ends the assists whose struggle is over, then lets the teammates of fighters in a
   running beam struggle join on L3+R3. */
static void BtlClash_PortUpdateAssist(void) {
    extern s32 BtlChar_GetFrame(void);
    extern int printf(const char *, ...);
    static const char *sLastRefusal[TT_FIGHTER_MAX];
    static s32 sPromptWas[TT_FIGHTER_MAX], sPromptOn; /* (testing: the prompt trace) */
    s32 a, f, enemy;

    if (!Bt3TagTeam_Enabled() || Bt3TagTeam_FighterCount() != 4 || BtlChar_GetCount() < 4) {
        return;
    }
    {   /* BT3_TEST_LOWHP=<fighter mask> BT3_TEST_LOWHP_TO=<health> (testing, part 91): at fight frame 10 those fighters'
           health drops to that (default 1500), so a clash loss knocks them out */
        extern char *getenv(const char *);
        extern s32 atoi(const char *);
        extern s32 BtlCharApi_GetHp(s32 objId);
        if (BtlChar_GetFrame() >= 10 && getenv("BT3_TEST_LOWHP") != NULL && !sPortLowDone) {
            sPortLowDone = 1;
            s32 mask = atoi(getenv("BT3_TEST_LOWHP")), to = getenv("BT3_TEST_LOWHP_TO") != NULL ? atoi(getenv("BT3_TEST_LOWHP_TO")) : 1500;
            for (a = 0; a < TT_FIGHTER_MAX && a < BtlChar_GetCount(); a++) { /* (part 134: 6) */
                if ((mask >> a) & 1) {
                    extern void BtlMember_PortSetHealth(void *chr, s32 health);
                    extern int printf(const char *, ...);
                    BtlMember_PortSetHealth(BtlChar_Get(a), to);
                    printf("bt3: test: fighter %d health set to %d, fight frame %d%c", (int)a, (int)BtlCharApi_GetHp(BtlChar_Get(a)->objId),
                           (int)BtlChar_GetFrame(), 10);
                }
            }
        }
    }
    for (a = 0; a < TT_FIGHTER_MAX && a < BtlChar_GetCount(); a++) { /* (part 134: 6) */
        s32 m = Bt3TagTeam_AssistOf(a);
        if (m >= 0 && Bt3TagTeam_AssistCine(a) == 2) { /* (part 87: a second victim, until the cinematic is over) */
            s32 va = BtlAct_GetCurrent(BtlChar_Get(m));
            /* (part 89: over when the victim leaves its part of the cinematic (0x139..0x13B): the second victim takes the
               victim's next action -- its landing / knockdown, as the cinematic's own end gives it -- with the same held
               flags, and the damage the victim took; not the clash loss 0x104) */
            if (va >= 0x139 && va <= 0x13B) {
                sPortCineSeen[a] = 1;
            }
            if ((!sPortCineSeen[a] || (va >= 0x139 && va <= 0x13B)) && Bt3TagTeam_AssistFrame(a) <= 2400) {
                continue;
            }
            sPortCineSeen[a] = 0;
            BtlClash_PortSecondVictimEnd(a, m);
            continue;
        }
        if (m < 0 || !Bt3TagTeam_AssistActive(a)) {
            continue; /* (a resolved assist stays a member of the pair's sequence until it ends: bt3_tagteam.c) */
        }
        /* (the struggle ended without its resolution -- cut short -- or a safety: back to neutral, no loss) */
        if (BtlClash_PortStruggleOf(m, &enemy) < 0 || Bt3TagTeam_IsOut(a) || Bt3TagTeam_AssistFrame(a) > 1800) {
            if (BtlClash_PortAssistTrace()) {
                printf("bt3: assist: fighter %d stops assisting %d (struggle over), %d frames, fight frame %d%c", (int)a, (int)m,
                       Bt3TagTeam_AssistFrame(a), (int)BtlChar_GetFrame(), 10);
            }
            Bt3TagTeam_FinishAssist(a);
            BtlAct_Request(BtlChar_Get(a), 0xB);
        }
    }
    for (a = 0; a < TT_FIGHTER_MAX && a < BtlChar_GetCount(); a++) { /* (part 84, testing: did the losing assistant reach its loss action?) */
        if (sPortLossAt[a] >= 0) {
            if (BtlAct_GetCurrent(BtlChar_Get(a)) == 0x104) {
                if (BtlClash_PortAssistTrace()) {
                    printf("bt3: assist: CHECK fighter %d entered its loss action 0x104 %d frame(s) after losing, fight frame %d%c", (int)a,
                           (int)(BtlChar_GetFrame() - sPortLossAt[a]), (int)BtlChar_GetFrame(), 10);
                }
                sPortLossAt[a] = -1;
            } else if (BtlChar_GetFrame() - sPortLossAt[a] > 10) {
                if (BtlClash_PortAssistTrace()) {
                    printf("bt3: assist: CHECK FAILED fighter %d never entered 0x104 (action 0x%X), fight frame %d%c", (int)a,
                           (int)BtlAct_GetCurrent(BtlChar_Get(a)), (int)BtlChar_GetFrame(), 10);
                }
                sPortLossAt[a] = -1;
            }
        }
    }
    for (f = 0; f < TT_FIGHTER_MAX && f < BtlChar_GetCount(); f++) { /* (part 134: 6) */
        Bt3TagTeam_SetAssistPrompt(f, 0); /* (part 83: set again below while eligible) */
    }
    sPromptOn = 0;
    for (f = 0; f < TT_FIGHTER_MAX && f < BtlChar_GetCount(); f++) {
        /* (part 134, 3v3 B1: every teammate of a struggling fighter may join, in fighter order; with 2 a side the one
           teammate f ^ 2, as before) */
        extern int Bt3TagTeam_Teammates(int f, int *out);
        s32 mates[TT_FIGHTER_MAX], nm = Bt3TagTeam_Teammates(f, mates), k, t, slot = BtlClash_PortStruggleOf(f, &enemy);
        for (k = 0; k < nm; k++) {
        const char *why;
        t = mates[k];
        if (slot < 0 || BTL_CLASH_STATE(gBtlChars, slot) > 4) {
            sLastRefusal[t] = NULL;
            continue;
        }
        why = BtlClash_PortAssistRefusal(t);
        if (why == NULL) { /* (part 162, MV2, the user's decision Q7: at most 2 assistants for one struggling fighter -- the
                              two assist spots that exist, btl_char_action.c; never reached with 3 a side: 2 teammates) */
            s32 g, n = 0;
            for (g = 0; g < TT_FIGHTER_MAX && g < BtlChar_GetCount(); g++) {
                if (g != t && Bt3TagTeam_AssistOf(g) == f) {
                    n++;
                }
            }
            if (n >= 2) {
                why = "two teammates already assist it";
            }
        }
        if (why != NULL) {
            if (BtlClash_PortAssistTrace() && why != sLastRefusal[t] && Bt3TagTeam_AssistOf(t) != f) {
                printf("bt3: assist: fighter %d cannot assist %d: %s, fight frame %d%c", (int)t, (int)f, why,
                       (int)BtlChar_GetFrame(), 10);
            }
            sLastRefusal[t] = why;
            continue;
        }
        sLastRefusal[t] = NULL;
        Bt3TagTeam_SetAssistPrompt(t, 1); /* (part 83: the HUD prompt) */
        if (BtlClash_PortAssistTrace() && !sPromptWas[t]) {
            printf("bt3: assist: prompt \"L3 + R3  ASSIST\" shown for fighter %d (its teammate %d struggles), fight frame %d%c", (int)t,
                   (int)f, (int)BtlChar_GetFrame(), 10);
        }
        sPromptOn |= 1 << t;
        if (BtlInput_IsPressed(BtlChar_Get(t), 0x8000 /* BTLB_L3R3 */) || BtlClash_PortTestAssist(t) ||
            BtlClash_PortCpuAssist(t, f, enemy)) { /* (part 105: a CPU by itself) */
            BtlFlagChr *chr = BtlChar_Get(t);
            s32 beam = BtlClash_PortBeamSlot(chr);
            BtlMember_SpendKi(chr, BTL_ASSIST_KI, 1);
            Bt3TagTeam_StartAssist(t, f, enemy, beam);
            BtlAct_Request(chr, 0xB);
            if (BtlClash_PortAssistTrace()) {
                printf("bt3: assist: fighter %d joins %d against %d (clash %d, state %d), beam slot %d (type %d), fight frame %d%c",
                       (int)t, (int)f, (int)enemy, (int)slot, (int)BTL_CLASH_STATE(gBtlChars, slot), (int)beam,
                       (int)BtlSuper_GetType(chr, beam), (int)BtlChar_GetFrame(), 10);
            }
        }
        } /* (part 134: the teammates' loop) */
    }
    for (f = 0; f < TT_FIGHTER_MAX; f++) {
        sPromptWas[f] = (sPromptOn >> f) & 1;
    }
    if (BtlClash_PortAssistTrace() && BtlChar_GetFrame() % 15 == 0) {
        s32 slot, lo, hi;
        for (slot = 0; slot < ClashSlotCount(); slot++) {
            ClashPair(slot, &lo, &hi);
            if (BTL_CLASH_STATE(gBtlChars, slot) >= 1 && BTL_CLASH_STATE(gBtlChars, slot) <= 5) {
                printf("bt3: assist: clash %d: technique slot %d type %d / slot %d type %d, beam struggle %d %d%c", (int)slot,
                       (int)BtlAct_GetCurrentClass(BtlChar_Get(lo)), (int)BtlSuper_GetType(BtlChar_Get(lo), BtlAct_GetCurrentClass(BtlChar_Get(lo))),
                       (int)BtlAct_GetCurrentClass(BtlChar_Get(hi)), (int)BtlSuper_GetType(BtlChar_Get(hi), BtlAct_GetCurrentClass(BtlChar_Get(hi))),
                       (int)BtlClash_PortInBeamStruggle(BtlChar_Get(lo)), (int)BtlClash_PortInBeamStruggle(BtlChar_Get(hi)), 10);
                printf("bt3: assist: clash %d state %d: score %d (fighter %d%s) vs %d (fighter %d%s), lead %d, fight frame %d%c",
                       (int)slot, (int)BTL_CLASH_STATE(gBtlChars, slot), (int)BtlChar_Get(lo)->clashCountA, (int)lo,
                       BtlClash_PortAssistCount(lo, lo) > 0 ? ", assisted" : "", (int)BtlChar_Get(hi)->clashCountA, (int)hi,
                       BtlClash_PortAssistCount(hi, hi) > 0 ? ", assisted" : "", (int)BTL_CLASH_A(gBtlChars, slot)->lead,
                       (int)BtlChar_GetFrame(), 10);
            }
        }
    }
}
#endif

/* Runs the clash sequences: one slot without Tag Team (vanilla, pair (0,1)), up to
   PORT_TAGTEAM_CLASH_MAX independent slots with it -- so two disjoint pairs (e.g. 0-1 and 2-3) can
   clash and resolve at the same moment instead of one hardcoded pair leaving the other stuck. */
void BtlClash_Update(void) {
    s32 slot;
#ifdef PORT
    {   /* BT3_TEST_CLASH=<a> BT3_TEST_CLASH_B=<b> BT3_TEST_CLASH_EVERY=<n> (testing): every n fight frames fighters a and
           b start a clash of blows, as if both rushes had met (BtlHit_CheckClash: flag 0x61 on both, the pair recorded) */
        extern char *getenv(const char *);
        extern s32 atoi(const char *);
        extern s32 BtlChar_GetFrame(void);
        extern void Bt3TagTeam_SetClash(int a, int b);
        static s32 ta = -2, tb, te, tf;
        if (ta == -2) {
            ta = getenv("BT3_TEST_CLASH") != NULL ? atoi(getenv("BT3_TEST_CLASH")) : -1;
            tb = getenv("BT3_TEST_CLASH_B") != NULL ? atoi(getenv("BT3_TEST_CLASH_B")) : -1;
            te = getenv("BT3_TEST_CLASH_EVERY") != NULL ? atoi(getenv("BT3_TEST_CLASH_EVERY")) : 0;
            /* (part 126b) BT3_TEST_CLASH_C=1: the vanishing exchange instead (clash C, flag 0x62: actions 0xFB / 0xFC) */
            tf = getenv("BT3_TEST_CLASH_C") != NULL ? 0x62 : 0x61;
        }
        if (ta >= 0 && tb >= 0 && te > 0 && BtlChar_GetFrame() % te == te - 1 && ta < BtlChar_GetCount() && tb < BtlChar_GetCount()) {
            Bt3TagTeam_SetClash(ta, tb);
            BtlChar_SetFlag(BtlChar_Get(ta), tf);
            BtlChar_SetFlag(BtlChar_Get(tb), tf);
        }
    }
#endif

    for (slot = 0; slot < ClashSlotCount(); slot++) {
        BtlClash_UpdateSlot(slot);
    }
#ifdef PORT
    if (Bt3TagTeam_Enabled()) {
        /* Tag Team (playtest 2026-11-09b): a safe exit. A fighter in a clash action (A 0x130..0x132, B 0xFA) whose
           slot is not running a clash with it (its pair changed: a new target, the other fighter left) is let out
           the way the idle slot lets its own pair out (case 0 above), so nobody stays in a clash animation alone. */
        s32 f, lo, hi, in;
        extern void Bt3TagTeam_UpdateClash(int i, int inClash);
        for (f = 0; f < BtlChar_GetCount() && f < TT_FIGHTER_MAX; f++) {
            s32 act = BtlAct_GetCurrent(BtlChar_Get(f));
            Bt3TagTeam_UpdateClash(f, (act >= 0xFA && act <= 0xFC) || BtlCharApi_IsInClashA(BtlChar_Get(f)->objId));
            in = 0;
            for (slot = 0; slot < ClashSlotCount(); slot++) {
                ClashPair(slot, &lo, &hi);
                if (BTL_CLASH_STATE(gBtlChars, slot) != 0 && (f == lo || f == hi)) {
                    in = 1;
                }
            }
            if (!in) {
                if (BtlAct_GetCurrent(BtlChar_Get(f)) == 0xFA || BtlCharApi_IsInClashA(BtlChar_Get(f)->objId)) {
                    extern char *getenv(const char *);
                    extern int printf(const char *, ...);
                    if (getenv("BT3_TRACE_SEQ") != NULL) { /* (testing) */
                        extern s32 BtlChar_GetFrame(void);
                        printf("bt3: clash: fighter %d let out of a clash action of no clash (action 0x%X, fight frame %d)%c",
                               (int)f, (int)BtlAct_GetCurrent(BtlChar_Get(f)), (int)BtlChar_GetFrame(), 10);
                    }
                }
                BtlClash_HoldClashA(f);
                BtlClash_EndActionFA(f);
            }
        }
        BtlClash_PortUpdateAssist(); /* (part 80) */
        {   /* BT3_TEST_BEAMSCAN=1 (testing, part 80): at fight frame 1 prints each fighter's technique types (slots 2..4)
               and the beam slot the assist would use (-1: it cannot assist), then ends the program */
            extern char *getenv(const char *);
            extern int printf(const char *, ...);
            extern void exit(int);
            extern s32 BtlChar_GetFrame(void);
            if (BtlChar_GetFrame() == 1 && getenv("BT3_TEST_BEAMSCAN") != NULL) {
                for (f = 0; f < BtlChar_GetCount() && f < TT_FIGHTER_MAX; f++) {
                    BtlFlagChr *c = BtlChar_Get(f);
                    printf("bt3: beamscan: fighter %d types %d %d %d beam slot %d%c", (int)f, (int)BtlSuper_GetType(c, 2),
                           (int)BtlSuper_GetType(c, 3), (int)BtlSuper_GetType(c, 4), (int)BtlClash_PortBeamSlot(c), 10);
                    {
                        extern s32 EftShot_PortCanStruggle(s32 objId, s32 slot);
                        printf("bt3: beamscan: fighter %d object %d struggle %d %d %d cinematic %d %d %d%c", (int)f, (int)c->objId,
                               (int)EftShot_PortCanStruggle(c->objId, 2), (int)EftShot_PortCanStruggle(c->objId, 3),
                               (int)EftShot_PortCanStruggle(c->objId, 4), (int)BtlSuper_IsThrow(c, 2), (int)BtlSuper_IsThrow(c, 3), (int)BtlSuper_IsThrow(c, 4), 10);
                    }
                }
                exit(0);
            }
        }
    }
#endif
}
