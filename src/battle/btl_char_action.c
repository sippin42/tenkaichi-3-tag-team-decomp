#include "common.h"
#ifdef PORT
#include "bt3_matchstats.h" /* (part 291: the match summary's attribution hooks, read only) */
#endif
#include "bt3_tagteam.h" /* (part 127: TT_FIGHTER_MAX) */
#include "battle/btl_char_action.h"
#ifdef PORT
#include "bt3_trainer.h" /* (part 213: a training scenario's rules, Bt3Trainer_Rule; the game's own test without one) */
#define BT3T_TRAIN(bit, orig) Bt3Trainer_Rule((bit), (orig))
#else
#define BT3T_TRAIN(bit, orig) (orig)
#endif

/*
 * Fighter action state machine, core part: 0x1E0290..0x1E3158.
 *
 * Action bookkeeping and small queries, movement helpers shared by the handlers, the attack
 * parameter block, the per-frame dispatcher (BtlAct_Update) with its three helpers, and the first
 * five handlers of the table (actions 1..6). The original object continues past 0x1E3158 with the
 * other handlers (its float constants run on), so this is a slice of a larger source file.
 *
 * See include/battle/btl_char_action.h for the handler protocol.
 */

extern f32 atan2f(f32 y, f32 x);
extern void *memset(void *dst, s32 c, u32 n);
extern f32 Mathf_Sin(f32 a);
extern f32 Mathf_Cos(f32 a);
extern f32 Mathf_Asin(f32 x);
extern f32 Vec3_Length(Vec4 *v);
extern void Vec3_Normalize(Vec4 *out, Vec4 *in);
extern f32 Vec3_Dot(Vec4 *a, Vec4 *b);
extern void Vec4_Add(Vec4 *out, Vec4 *a, Vec4 *b);
extern void Vec4_Sub(Vec4 *out, Vec4 *a, Vec4 *b);
extern void Vec4_Scale(Vec4 *out, Vec4 *in, f32 scale);
extern void Vec4_SetZero(Vec4 *v); /* zeroes a vector */

extern s32 Battle_GetMode(void);
extern s32 BattleSide_GetUnk200(s32 side);

extern f32 BtlUtil_WrapAngle(f32 a);
extern s32 BtlUtil_Approach(s32 cur, s32 target, s32 step);
extern f32 BtlUtil_ClampF(f32 v, f32 lo, f32 hi);
extern f32 BtlUtil_MaxF(f32 a, f32 b);
extern s32 BtlUtil_Min(s32 a, s32 b);
extern s32 BtlUtil_Max(s32 a, s32 b);
extern BtlActChr *BtlChar_Get(s32 i);
extern void *BtlChar_GetObj(BtlActChr *chr);
extern BtlActPose *BtlChar_GetPos(BtlActChr *chr);
extern s32 BtlChar_IsFree(BtlActChr *chr);
extern s32 BtlChar_IsDead(BtlActChr *chr);
extern s32 BtlChar_TestMemberUnk70(BtlActChr *chr);
extern s32 BtlChar_FrameMod(s32 n);
extern s32 BtlChar_IsStage4Or27(void);
extern void BtlChar_SetSmallVibration(BtlActChr *chr, f32 seconds);
extern void BtlChar_PlayVoice(BtlActChr *chr, s32 kind);
extern s32 BtlChar_TestFlag(BtlActChr *chr, s32 bit);
extern void BtlChar_SetFlag(BtlActChr *chr, s32 bit);
extern void BtlChar_SetHeldFlag(BtlActChr *chr, s32 bit);
extern void BtlChar_ClearFlag(BtlActChr *chr, s32 bit);
extern s32 BtlInput_IsHeld(BtlActChr *chr, u32 mask);
extern s32 BtlInput_IsPressed(BtlActChr *chr, u32 mask);
extern void ChrCam_EndCut(BtlActChr *chr);

/* Motion layer (0x1C3xxx..0x1C4xxx): purposes inferred from their bodies. */
extern void BtlStat_EndKind3(BtlActChr *chr);
extern void BtlStat_EndKind4(BtlActChr *chr);
extern void BtlStat_Update(BtlActChr *chr);
extern void BtlAnim_Play(BtlActChr *chr, s32 motion, f32 blend); /* start a motion */
extern void BtlAnim_FlushRequest(BtlActChr *chr);
extern void BtlAnim_FlushRequestKeep(BtlActChr *chr);
extern void BtlAnim_FlushSubToMain(BtlActChr *chr);
extern void BtlAnim_PlaySub(BtlActChr *chr, s32 motion);
extern void BtlAnim_SetUnkC8C(BtlActChr *chr, f32 weight);
extern void BtlAnim_SetObjRate(BtlActChr *chr, f32 v);              /* obj + 0xCB8 = v */
extern s32 BtlAnim_GetId(BtlActChr *chr);                      /* chr->motion */
extern s32 BtlAnim_GetPrevId(BtlActChr *chr);                      /* chr + 0x97C */
extern u32 BtlAnim_GetFlags(s32 motion);                          /* roster motion flags */
extern f32 BtlAnim_GetFrame(BtlActChr *chr);                      /* obj + 0xC78 */
extern f32 BtlAnim_GetProgress(BtlActChr *chr);                      /* motion progress 0..1 */
extern f32 BtlAnim_GetObjRate(BtlActChr *chr);                      /* obj + 0xCB8 */
extern s32 BtlAnim_Advance(BtlActChr *chr, s32 arg);             /* motion finished */
extern s32 BtlAnim_AdvanceThen(BtlActChr *chr, s32 motion, f32 blend, s32 arg); /* chain to motion when finished */
extern void BtlAnim_AdvanceLoop(BtlActChr *chr, s32 arg);
extern s32 BtlAnim_PassedFrame(BtlActChr *chr, f32 frame);
extern s32 BtlAnim_IsNew(BtlActChr *chr);

/* Members and gauges (0x1CExxx..0x1CFxxx). */
extern BtlActMember *BtlMember_Get(BtlActChr *chr, s32 member);
extern BtlActMember *BtlMember_GetActive(BtlActChr *chr);            /* active member */
extern BtlActVitals *BtlMember_GetGauge(BtlActChr *chr, s32 member);
extern BtlActVitals *BtlMember_GetActiveGauge(BtlActChr *chr);            /* active member's gauge block */
extern s32 BtlMember_CountAlive(BtlActChr *chr);
extern s32 BtlMember_GetSwitchTarget(BtlActChr *chr);
extern void BtlMember_NextSwitchTarget(BtlActChr *chr);
extern void BtlMember_PrevSwitchTarget(BtlActChr *chr);
extern void BtlMember_AddHealth(BtlActChr *chr, s32 amount);
extern void BtlMember_AddKi(BtlActChr *chr, s32 amount);
extern s32 BtlMember_HasKi(BtlActChr *chr, s32 amount);
extern void BtlMember_SpendKi(BtlActChr *chr, s32 amount, s32 arg);
extern void BtlMember_AddBlast(BtlActChr *chr, s32 amount);
extern void BtlMember_SubMaxPower(BtlActChr *chr, s32 amount);
extern s32 BtlMember_IsKiEmpty(BtlActChr *chr);
extern s32 BtlMember_IsMaxPowerEmpty(BtlActChr *chr);
extern s32 BtlMember_HasAbility(BtlActChr *chr, s32 ability);          /* active member has the ability */
extern s32 BtlMember_HasAbilityOf(BtlActChr *chr, s32 member, s32 ability);
extern void BtlChar_SetFxBit(BtlActChr *chr, s32 bit);             /* request bit at chr + 0x1262 */

extern s32 BtlChars_IsTimeStopped(void);                                 /* roster "time stopped" word */
#ifdef PORT
extern s32 BtlChars_PortTimeStopFor(void *chr); /* (part 55: a connected sequence's change stops only its pair) */
#define BTL_TIMESTOP_FOR(chr) BtlChars_PortTimeStopFor(chr)
#else
#define BTL_TIMESTOP_FOR(chr) BtlChars_IsTimeStopped()
#endif
extern void BtlChar_ApplyRootYaw(BtlActChr *chr);
extern void BtlCharSnd_PlayCommon(BtlActChr *chr, s32 sound);
extern void BtlChar_SetStage(BtlActChr *chr, s32 stage);           /* per-frame stage number */
extern void BtlChar_ClearFlagRange(BtlActChr *chr, s32 first, s32 last); /* clear a range of flags */
extern s32 BtlChar_TestPrevFlag(BtlActChr *chr, s32 bit);
extern void BtlOpp_GetDelta(BtlActChr *chr, Vec4 *out);
extern f32 BtlOpp_GetDistanceXZ(BtlActChr *chr);
extern s32 BtlOpp_GetParamByte2(BtlActChr *chr);
extern s32 BtlOpp_GetPlayer(BtlActChr *chr);
extern void BtlOpp_GetNodePos(BtlActChr *chr, s32 node, Vec4 *out);
extern void BtlMove_SetHeading(BtlActChr *chr, f32 a, f32 b);
extern void BtlMove_Step(BtlActChr *chr, s32 a, s32 b, s32 c, f32 x, f32 y);
extern void BtlMove_ApplyGravity(BtlActChr *chr);
extern void BtlMove_SetLeanX(BtlActChr *chr, f32 speed);
extern void BtlMove_ApplyImpulse(BtlActChr *chr);
extern void BtlMove_UpdateHoverOffset(BtlActChr *chr);
extern void BtlMove_UpdateDefenseTimers(BtlActChr *chr);

extern void BtlSkill_UpdateTimers(BtlActChr *chr);
extern void BtlDecide_QueueAttack(BtlActChr *chr, s32 attack);          /* queue an attack */
extern s32 BtlAct_QueueReaction(BtlActChr *chr, s32 arg);
extern s32 BtlAct_CheckStoryForced(BtlActChr *chr);
extern s32 BtlAct_GetEvasionAttack(BtlActChr *chr);
extern f32 BtlCharApi_GetHeight(s32 objId);
extern f32 BtlCharApi_GetGroundY(s32 objId);
extern void BtlCharApi_GetNodePos(s32 objId, s32 node, Vec4 *out);
extern s32 BtlCharApi_IsInTechnique(s32 objId);
extern u32 BtlParam_GetFlags(BtlActChr *chr);
extern u32 BtlParam_GetFlags2(BtlActChr *chr);                       /* obj->unk91C->unk14 */
extern u32 BtlParam_GetFlags3(BtlActChr *chr);                       /* obj->unk91C->unk18 */
extern s32 BtlParam_GetUnk2(BtlActChr *chr);
extern s32 BtlParam_GetKiRegenLimit(BtlActChr *chr);
extern s32 BtlParam_GetGaugeB(BtlActChr *chr);
extern s32 BtlParam_GetKiRegenRate(BtlActChr *chr);
extern s32 BtlParam_GetKiRecoverRate(BtlActChr *chr);
extern s32 BtlParam_GetBlastGainRate(BtlActChr *chr);
extern s32 BtlParam_GetMaxPowerDrain(BtlActChr *chr);
extern f32 BtlParam_GetGauge99CTime(BtlActChr *chr);
extern s32 BtlParam_GetDashSound(BtlActChr *chr);
extern s32 BtlParam_GetChargeLoopSound(BtlActChr *chr);
extern s32 BtlParam_GetMaxPowerSound(BtlActChr *chr);
extern f32 BtlMoveParam_GetSpeed(BtlActChr *chr, s32 arg);
extern f32 BtlStage_GetTop(void);
extern f32 BtlStage_GetBottom(void);
extern s32 BtlObjAnim_QueryEvent(void *obj, u64 a, s32 b, s32 c);
extern void BtlObj_SetColorMode(void *obj, s32 a, s32 b);
extern void BtlObj_AddPush(void *obj, Vec4 *v, f32 arg);
extern void BtlObj_AddSway(void *obj, f32 a, f32 b);

extern BtlActRoster *gBtlChars;
extern BtlActHandler gBtlActHandlers[BTLACT_COUNT];

/* Requests the action to switch to at the next dispatch (-1 is ignored). */
void BtlAct_Request(BtlActChr *chr, s32 id) {
    if (id != -1) {
        chr->act.request = id;
    }
}

/* Puts an action in a queue slot and empties the slots after it. */
void BtlAct_SetQueue(BtlActChr *chr, u32 slot, s32 id) {
    s32 i;

    if (slot < 4 && id != -1) {
        chr->act.queue[slot] = id;
        for (i = slot + 1; i < 4; i++) {
            chr->act.queue[i] = -1;
        }
    }
}

/* Empties the action queue. */
void BtlAct_ClearQueue(BtlActChr *chr) {
    s32 i;

    for (i = 0; i < 4; i++) {
        chr->act.queue[i] = -1;
    }
}

/* Whether an action is queued. */
s32 BtlAct_HasQueued(BtlActChr *chr) {
    return chr->act.queue[0] != -1;
}

/* Returns the current action id. */
s32 BtlAct_GetCurrent(BtlActChr *chr) {
    return chr->act.current;
}

/* Returns the requested action (-1 = none). */
s32 BtlAct_GetRequested(BtlActChr *chr) {
    return chr->act.request;
}

/* Returns chr + 0x950, a field nothing stores to. */
s32 BtlAct_GetPrev(BtlActChr *chr) {
    return chr->act.prev;
}

/* Returns the first queued action (-1 = none). */
s32 BtlAct_GetQueued(BtlActChr *chr) {
    return chr->act.queue[0];
}

/* Drops the first queued action. */
void BtlAct_PopQueue(BtlActChr *chr) {
    s32 i;

    for (i = 0; i < 3; i++) {
        chr->act.queue[i] = chr->act.queue[i + 1];
    }
    chr->act.queue[3] = -1;
}

/* Whether an action id is a hit reaction (0x105..0x132). */
s32 BtlAct_IsTechniqueId(s32 id) {
    if ((u32)(id - 0x106) < 0x2D) {
        return 1;
    }
    return id == 0x105;
}

/* Class of an action id: 0/1 for 0xFD..0x102, 2..4 for 0x106..0x13B, 4 for 0x105, else -1. */
s32 BtlAct_GetIdClass(BtlActChr *chr, s32 id) {
    if (id == 0x105) {
        return 4;
    }
    if ((u32)(id - 0xFD) < 6) {
        return (id - 0xFD) % 2;
    }
    if ((u32)(id - 0x106) < 0x36) {
        return (id - 0x106) % 3 + 2;
    }
    return -1;
}

/* Class of the current action. */
s32 BtlAct_GetCurrentClass(BtlActChr *chr) {
    return BtlAct_GetIdClass(chr, BtlAct_GetCurrent(chr));
}

/* Class of chr + 0x950. */
s32 BtlAct_GetPrevClass(BtlActChr *chr) {
    return BtlAct_GetIdClass(chr, BtlAct_GetPrev(chr));
}

/* Position 0..4 of a motion inside one of six runs of five motions; 0 for any other motion. */
s32 BtlAct_GetMotionLevel(BtlActChr *chr, s32 motion) {
    if ((u32)(motion - 0x11C) < 5) {
        return motion - 0x11C;
    }
    if ((u32)(motion - 0x13E) < 5) {
        return motion - 0x13E;
    }
    if ((u32)(motion - 0x160) < 5) {
        return motion - 0x160;
    }
    if ((u32)(motion - 0x121) < 5) {
        return motion - 0x121;
    }
    if ((u32)(motion - 0x143) < 5) {
        return motion - 0x143;
    }
    if ((u32)(motion - 0x165) < 5) {
        return motion - 0x165;
    }
    return 0;
}

/* Returns pose + 0xB4 (ground height below the fighter). */
f32 BtlAct_GetGroundY(BtlActChr *chr) {
    return BtlChar_GetPos(chr)->groundY;
}

/* Height above the ground (+Y is down). */
f32 BtlAct_GetHeight(BtlActChr *chr) {
    f32 ground = BtlAct_GetGroundY(chr);

    return ground - BtlChar_GetPos(chr)->pos.y;
}

/* Height as a fraction of the room between the ground (or the stage floor) and the stage ceiling. */
f32 BtlAct_GetHeightRatio(BtlActChr *chr) {
    f32 half;
    f32 top;
    f32 bottom;
    f32 ground;

    BtlActPose *pose;
    f32 y;

    half = BtlCharApi_GetHeight(chr->objId);
    top = BtlStage_GetTop() + half * 0.5f;
    bottom = BtlStage_GetBottom() + half * 0.5f;
    ground = BtlAct_GetGroundY(chr);
    pose = BtlChar_GetPos(chr);
    y = pose->pos.y;
    if (bottom < ground) {
        ground = bottom;
    }
    return (ground - y) / (ground - top);
}

/* Height divided by pose + 0x44: frames until the ground is reached (0 with flag 0xF, 1e6 when not falling). */
f32 BtlAct_GetFramesToGround(BtlActChr *chr) {
    f32 fall;
    f32 height;

    if (BtlChar_TestFlag(chr, 0xF)) {
        return 0.0f;
    }
    fall = BtlChar_GetPos(chr)->unk44;
    if (fall < 0.001f) {
        return 1000000.0f;
    }
    height = BtlAct_GetHeight(chr);
    if (height < 0.0f) {
        return 0.0f;
    }
    return height / fall;
}

/* Yaw of the fighter relative to its camera yaw. */
f32 BtlAct_GetRotYRelCam(BtlActChr *chr) {
    return BtlUtil_WrapAngle(BtlChar_GetPos(chr)->rot.y - chr->camYaw);
}

/* Facing of the fighter relative to its camera yaw. */
f32 BtlAct_GetFacingRelCam(BtlActChr *chr) {
    return BtlUtil_WrapAngle(BtlChar_GetPos(chr)->facing - chr->camYaw);
}

/* Direction of travel relative to the camera yaw. */
f32 BtlAct_GetVelDirRelCam(BtlActChr *chr) {
    BtlActPose *pose = BtlChar_GetPos(chr);

    return BtlUtil_WrapAngle(atan2f(pose->vel.x, pose->vel.z) - chr->camYaw);
}

/* In lock-on, within range of the opponent: scales the speed down by distance unless moving along the line to it. */
f32 BtlAct_ScaleSpeedByApproach(BtlActChr *chr, f32 speed, f32 range) {
    Vec4 to;
    Vec4 dir;
    f32 dist;
    f32 along;

    if (!BtlChar_TestFlag(chr, 5)) {
        return speed;
    }
    BtlOpp_GetDelta(chr, &to);
    to.y = 0.0f;
    dist = Vec3_Length(&to);
    if (dist < 0.01f) {
        dist = 0.01f;
    }
    if (dist < range) {
        Vec3_Normalize(&dir, &BtlChar_GetPos(chr)->vel);
        dir.y = 0.0f;
        along = __builtin_fabsf(Vec3_Dot(&dir, &to) / dist);
        speed = speed * along + speed * (1.0f - along) * (dist / range);
    }
    return speed;
}

/* In lock-on: limits the speed so that `frames` frames of it do not exceed range * distance to the opponent. */
f32 BtlAct_ScaleSpeedByDist(BtlActChr *chr, f32 speed, f32 range, f32 frames) {
    f32 limit;
    f32 travel;
    f32 scale;

    if (!BtlChar_TestFlag(chr, 5)) {
        return speed;
    }
    travel = speed * frames;
    limit = range * BtlOpp_GetDistanceXZ(chr);
    scale = 1.0f;
    if (limit < travel && 0.01f < travel) {
        scale = limit / travel;
    }
    return speed * scale;
}

/* Blends in an up or down motion by the pitch toward the opponent (lock-on only); recalc measures the pitch again. */
void BtlAct_SetPitchMotion(BtlActChr *chr, s32 motionUp, s32 motionDown, s32 recalc) {
    Vec4 own;
    Vec4 other;
    Vec4 dir;
    f32 len;
    f32 t;

    if (!BtlChar_TestFlag(chr, 5)) {
        chr->pitch = 0.0f;
        return;
    }
    if (recalc) {
        BtlCharApi_GetNodePos(chr->objId, 0x11, &own);
        BtlOpp_GetNodePos(chr, 0x11, &other);
        Vec4_Sub(&dir, &other, &own);
        len = Vec3_Length(&dir);
        if (0.0001f < len) {
            Vec4_Scale(&dir, &dir, 1.0f / len);
        }
        dir.y = BtlUtil_ClampF(dir.y, -1.0f, 1.0f);
        chr->pitch = -Mathf_Asin(dir.y);
    }
    t = chr->pitch / 0.78539816f;
    if (t < -1.0f) {
        t = -1.0f;
    }
    if (1.0f < t) {
        t = 1.0f;
    }
    if (t < 0.0f) {
        BtlAnim_SetUnkC8C(chr, -t);
        BtlAnim_PlaySub(chr, motionDown);
    } else {
        BtlAnim_SetUnkC8C(chr, t);
        BtlAnim_PlaySub(chr, motionUp);
    }
}

/* Flag 0x35 -> 1, flag 0x36 -> 0, else the saved value (when asked and valid) or motion flag 0x8000. */
s32 BtlAct_IsAirMotion(BtlActChr *chr, s32 useSaved) {
    if (BtlChar_TestFlag(chr, 0x35)) {
        return 1;
    }
    if (BtlChar_TestFlag(chr, 0x36)) {
        return 0;
    }
    if (useSaved && chr->unkFB0 != 1) {
        return chr->unkFBC;
    }
    if (BtlAnim_GetFlags(BtlAnim_GetId(chr)) & 0x8000) {
        return 1;
    }
    return 0;
}

/* Picks the member to switch to and records its chara, costume and gauge word. */
void BtlAct_PrepareSwitch(BtlActChr *chr) {
    chr->switchMember = BtlMember_GetSwitchTarget(chr);
    chr->switchChara = BtlMember_Get(chr, chr->switchMember)->chara;
    chr->switchCostume = BtlMember_Get(chr, chr->switchMember)->costume;
    chr->switchUnk20 = BtlMember_GetGauge(chr, chr->switchMember)->unk20;
    if (BtlMember_GetGauge(chr, chr->switchMember)->unk30 != 0) {
        chr->unkCE8 = 0x56;
        chr->unkCEC = 0x56;
        chr->unkCF0 = 0x56;
    } else {
        chr->unkCE8 = chr->switchChara;
        chr->unkCEC = chr->switchChara;
        chr->unkCF0 = chr->switchChara;
    }
}

/* Gives the fighter's object a horizontal push of `speed` along a yaw. */
void BtlAct_PushAngle(BtlActChr *chr, f32 angle, f32 speed, f32 arg) {
    Vec4 v;

    v.x = Mathf_Sin(angle) * speed;
    v.y = 0.0f;
    v.z = Mathf_Cos(angle) * speed;
    v.w = 0.0f;
    BtlObj_AddPush(BtlChar_GetObj(chr), &v, arg);
}

/* Gives the fighter's object a push of `speed` along a direction (ignored when the direction is null). */
void BtlAct_PushDir(BtlActChr *chr, Vec4 *dir, f32 speed, f32 arg) {
    Vec4 v;
    f32 len;

    len = Vec3_Length(dir);
    if (!(len < 0.0001f)) {
        Vec4_Scale(&v, dir, 1.0f / len);
        Vec4_Scale(&v, &v, speed);
        BtlObj_AddPush(BtlChar_GetObj(chr), &v, arg);
    }
}

/* Forwards two floats to BtlObj_AddSway on the fighter's object. */
void BtlAct_SetObjUnk(BtlActChr *chr, f32 a, f32 b) {
    BtlObj_AddSway(BtlChar_GetObj(chr), a, b);
}

/* Whether an action id is one of the table-driven attacks (0x70..0xAD). */
s32 BtlAct_IsAttackId(s32 id) {
    return (u32)(id - 0x70) < 0x3E;
}

/* Whether the skill bit an attack record needs is set in the object's skill masks (no bit needed = yes). */
static inline BtlActAttackRec *BtlAct_GetAttackRec(s32 attack) {
    return &gBtlChars->attackTbl[attack];
}

static inline s32 BtlAct_TestSkillLo(BtlActChr *chr, s32 bit) {
    return BtlParam_GetFlags2(chr) & (1 << bit);
}

static inline s32 BtlAct_TestSkillHi(BtlActChr *chr, s32 bit) {
    return BtlParam_GetFlags3(chr) & (1 << bit);
}

s32 BtlAct_TestAttackSkill(BtlActChr *chr, s32 attack) {
    s32 bit = BtlAct_GetAttackRec(attack)->needSkill;

    if (bit >= 0) {
        if ((u32)bit >= 0x20) {
            if (BtlAct_TestSkillHi(chr, bit - 0x20)) {
                return 1;
            }
        } else if (BtlAct_TestSkillLo(chr, bit)) {
            return 1;
        }
        return 0;
    }
    return 1;
}

/* Builds the pending attack parameters from the attack table record of an attack action (0x70..0xAD). */
void BtlAct_PrepareAttack(BtlActChr *chr, s32 id) {
    BtlActAttackRec *rec;
    s32 i;
    f32 v;

    if (BtlAct_IsAttackId(id)) {
        rec = BtlAct_GetAttackRec(id - 0x70);
        if (rec->parts >= 2) {
            chr->nextAttack.motion = rec->motion;
            chr->nextAttack.motion2 = rec->motion + 2;
        } else {
            chr->nextAttack.motion = rec->motion;
            chr->nextAttack.motion2 = -1;
        }
        chr->nextAttack.parts = BtlUtil_Max(rec->parts, 1);
        chr->nextAttack.flags = rec->flags;
        chr->nextAttack.unk1C = rec->unk0 * 10.0f * 0.0092592593f;
        chr->nextAttack.unk9 = rec->unk1;
        if (rec->unkC > 0) {
            v = rec->unkC * 0.1f;
        } else {
            v = 1.0f;
        }
        chr->nextAttack.unk10 = v;
        chr->nextAttack.unk14 = rec->unk8;
        chr->nextAttack.unk18 = 0.0f;
        chr->nextAttack.unk20 = 0;
        /* Camera cut of the attack. With record flag 0x20 the choice depends on which side of the
           fighter its camera sits (camSide < 0, since unk18 was just zeroed): the one place the
           camera pose is read by fighter logic. Otherwise it alternates with the frame counter. */
        if (rec->cutAlt < 0) {
            chr->nextAttack.cut = rec->cut;
        } else {
            if (rec->flags & 0x20) {
                if (chr->camSide < chr->nextAttack.unk18) {
                    chr->nextAttack.cut = rec->cut;
                } else {
                    chr->nextAttack.cut = rec->cutAlt;
                }
            } else {
                chr->nextAttack.cut = BtlChar_FrameMod(2) ? rec->cut : rec->cutAlt;
            }
        }
        if (BtlChar_TestFlag(chr, 6) && !BtlChar_TestMemberUnk70(chr)) {
            for (i = 0; i < 2; i++) {
                if (BtlAct_TestAttackSkill(chr, rec->followAlt[i])) {
                    chr->nextAttack.follow[i] = rec->followAlt[i];
                } else {
                    chr->nextAttack.follow[i] = rec->follow[i];
                }
            }
            chr->attackId = id;
        } else {
            for (i = 0; i < 2; i++) {
                chr->nextAttack.follow[i] = rec->follow[i];
            }
            chr->attackId = id;
        }
    }
}

/* Resets the pending attack parameters to "no attack". */
void BtlAct_ResetAttack(BtlActChr *chr) {
    s32 i;
    chr->nextAttack.motion = -1;
    chr->nextAttack.motion2 = -1;
    chr->nextAttack.parts = 0;
    chr->nextAttack.flags = 0;
    chr->nextAttack.unk1C = 0.0f;
    chr->nextAttack.unk9 = 0;
    chr->nextAttack.unk10 = 1.0f;
    chr->nextAttack.unk14 = 1.0f;
    chr->nextAttack.unk18 = 15.0f;
    chr->nextAttack.unk20 = 0;
    chr->nextAttack.cut = -1;
    for (i = 0; i < 2; i++) {
        chr->nextAttack.follow[i] = -1;
    }
}

/* Makes the pending attack parameters current (called by the attack handlers when they start). */
void BtlAct_LatchAttack(BtlActChr *chr) {
    chr->attack = chr->nextAttack;
}

/* In the powered-up mode (flag 6): whether any of the given skill bits is set in the object's second mask. */
s32 BtlAct_TestPoweredSkill(BtlActChr *chr, u32 mask) {
    if (BtlChar_TestFlag(chr, 6)) {
        return (BtlParam_GetFlags3(chr) & mask) != 0;
    }
    return 0;
}

/* Fills the form-change request with the active member's own chara and costume. */
void BtlAct_SetFormCurrent(BtlActChr *chr) {
    chr->form.unk0 = -1;
    chr->form.chara = BtlMember_GetActive(chr)->chara;
    chr->form.costume = BtlMember_GetActive(chr)->costume;
    chr->form.unk14 = 1;
    chr->form.unkC = 0;
    chr->form.unk10 = 0;
    chr->form.unk24 = -1;
    chr->form.unk2C = -1;
    chr->form.unk28 = 0;
    chr->form.unk18 = -1;
    chr->form.unk1C = -1;
    chr->form.unk20 = -1;
}

/* Fills the form-change request with one of six fixed {chara, costume} pairs, picked by the frame counter. */
void BtlAct_SetFormRandom(BtlActChr *chr) {
    s32 forms[6][2] = { { 1, 0 }, { 0xD, 2 }, { 0x19, 1 }, { 0x1D, 1 }, { 0x18, 0 }, { 0x59, 0 } };
    s32 i = BtlChar_FrameMod(6);

    chr->form.chara = forms[i][0];
    chr->form.costume = forms[i][1];
    chr->form.unk0 = -1;
    chr->form.unkC = 0;
    chr->form.unk10 = 0;
    chr->form.unk24 = -1;
    chr->form.unk2C = -1;
    chr->form.unk28 = 0;
    chr->form.unk14 = 0;
    chr->form.unk18 = -1;
    chr->form.unk1C = -1;
    chr->form.unk20 = -1;
}

/* Counts one at chr + 0xE50 and sets the opponent's + 0xD4C. */
void BtlAct_CountAndMarkOpponent(BtlActChr *chr) {
    chr->unkE50++;
    BtlChar_Get(BtlOpp_GetPlayer(chr))->unkD4C = 1;
}

/* Ends the state held by flag 0x98: clears it, resets the object's sub-state and calls BtlStat_EndKind4. */
void BtlAct_EndFlag98(BtlActChr *chr) {
    void *obj;

    if (BtlChar_TestFlag(chr, 0x98)) {
        obj = BtlChar_GetObj(chr);
        BtlChar_ClearFlag(chr, 0x98);
        BtlObj_SetColorMode(obj, 2, 0);
        BtlStat_EndKind4(chr);
    }
}

/* With flag 0x94: applies the two floats saved at chr + 0xFD0 through BtlMove_SetHeading. */
void BtlAct_ApplyFlag94(BtlActChr *chr) {
    if (BtlChar_TestFlag(chr, 0x94)) {
        BtlMove_SetHeading(chr, chr->unkFD0, chr->unkFD4);
    }
}

/*
 * From here on the code calls the small accessors above as if they were not visible to the compiler
 * (delay slots are filled differently around a call to a function already compiled in the same
 * file). That is evidence of a source file boundary somewhere between BtlAct_GetQueued and
 * BtlAct_CheckForced; until the files are split, the calls go through aliased declarations.
 */
extern s32 BtlAct_GetCurrent_(BtlActChr *chr) __asm__("BtlAct_GetCurrent");
extern s32 BtlAct_GetRequested_(BtlActChr *chr) __asm__("BtlAct_GetRequested");
extern s32 BtlAct_GetPrev_(BtlActChr *chr) __asm__("BtlAct_GetPrev");
extern s32 BtlAct_GetQueued_(BtlActChr *chr) __asm__("BtlAct_GetQueued");
extern void BtlAct_PopQueue_(BtlActChr *chr) __asm__("BtlAct_PopQueue");
extern s32 BtlAct_IsTechniqueId_(s32 id) __asm__("BtlAct_IsTechniqueId");
extern s32 BtlAct_GetCurrentClass_(BtlActChr *chr) __asm__("BtlAct_GetCurrentClass");
extern f32 BtlAct_GetHeight_(BtlActChr *chr) __asm__("BtlAct_GetHeight");
/* BtlAct_Action04 ends on a tail call to BtlChar_SetFlag, which an int function only gets from `return f();`. */
extern s32 BtlChar_SetFlagRet(BtlActChr *chr, s32 bit) __asm__("BtlChar_SetFlag");

/*
 * Forced actions: turns fighter flags raised elsewhere (hits, grabs, scripted events) into action
 * requests. Runs every frame after the current handler's decide phase unless the handler set
 * holdAction on the previous frame. Later tests overwrite earlier requests, so the order below is
 * the priority order, lowest first.
 */
void BtlAct_CheckForced(BtlActChr *chr) {
    BtlActState *act = &chr->act;

    if (chr->holdAction != 0) {
        return;
    }
    if (act->current == 0) {
        BtlAct_Request(chr, 0xB);
    }
    if (BtlChar_IsFree(chr)) {
        if (BtlChar_TestFlag(chr, 0x74)) {
            BtlAct_Request(chr, 0x21);
        }
        if (BtlChar_TestFlag(chr, 0x75)) {
            BtlAct_Request(chr, 0x22);
        }
        if (BtlChar_TestFlag(chr, 0x76)) {
            BtlAct_Request(chr, 0x20);
        }
        if (BtlChar_TestFlag(chr, 0x77)) {
            BtlDecide_QueueAttack(chr, BtlChar_IsStage4Or27() ? 0x7A : 0x79);
            BtlAct_Request(chr, BtlAct_GetQueued_(chr));
        }
    }
    if (BtlChar_TestFlag(chr, 0x7C)) {
        BtlDecide_QueueAttack(chr, BtlAct_GetEvasionAttack(chr));
        BtlAct_Request(chr, BtlAct_GetQueued_(chr));
    }
    if (BtlChar_TestFlag(chr, 0x6D)) {
        BtlAct_Request(chr, 0xC9);
    }
    if (BtlChar_TestFlag(chr, 0x6F)) {
        BtlAct_Request(chr, 0xCA);
    }
    if (BtlChar_TestFlag(chr, 0x68) || BtlChar_TestFlag(chr, 0x69) || BtlChar_TestFlag(chr, 0x6A)) {
        BtlAct_Request(chr, 0x38);
    }
    if (BtlChar_TestFlag(chr, 0x7B)) {
        BtlAct_Request(chr, 0x39);
    }
    if (BtlChar_TestFlag(chr, 0x6B)) {
        if (BtlParam_GetFlags(chr) & 2) {
            BtlAct_Request(chr, 0x3D);
        } else {
            BtlAct_Request(chr, 0x3B);
        }
    }
    if (BtlChar_TestFlag(chr, 0x79)) {
        BtlAct_Request(chr, 0xBD);
    }
    if (BtlAct_QueueReaction(chr, chr->unkFB0)) {
        BtlAct_Request(chr, BtlAct_GetQueued_(chr));
    }
    if (BtlChar_TestFlag(chr, 0x7F)) {
        BtlAct_Request(chr, 0xBE);
    }
    if (BtlChar_TestFlag(chr, 0x61)) {
        BtlAct_Request(chr, 0xFA);
    }
    if (BtlChar_TestFlag(chr, 0x62)) {
        BtlAct_Request(chr, 0xFB);
    }
    if (BtlChar_TestFlag(chr, 0xAA)) {
        BtlAct_Request(chr, BtlAct_GetCurrentClass_(chr) + 0x12E);
    }
#ifdef PORT
    {   /* BT3_TEST_FINISH=<fighter> with BT3_TEST_FINISH_AT=<fight frame> (testing): that fighter is "hit by a finishing
           technique" then (flag 0xAB, action 0x104: an ultimate's victim, whose clothes tear: a model reload) */
        extern char *getenv(const char *name);
        extern int atoi(const char *s);
        extern s32 BtlChar_GetFrame(void);
        static s32 who = -2, at;
        if (who == -2) {
            who = getenv("BT3_TEST_FINISH") != NULL ? atoi(getenv("BT3_TEST_FINISH")) : -1;
            at = getenv("BT3_TEST_FINISH_AT") != NULL ? atoi(getenv("BT3_TEST_FINISH_AT")) : 0;
        }
        if (who >= 0 && *(s32 *)((u8 *)chr + 8) == who && BtlChar_GetFrame() == at) {
            BtlChar_SetFlag(chr, 0xAB);
        }
        {   /* BT3_TEST_FINISH_ON=<action> (with BT3_TEST_FINISH): instead of a frame, the 20th frame of its opponent's
               action <action> (e.g. 0x108 as 264: the ultimate beam's hold), once per such action */
            extern int Bt3TagTeam_GetOpponent(int fighterIndex);
            static s32 on = -2, armed = 1, held;
            if (on == -2) {
                on = getenv("BT3_TEST_FINISH_ON") != NULL ? atoi(getenv("BT3_TEST_FINISH_ON")) : -1;
            }
            if (on >= 0 && who >= 0 && *(s32 *)((u8 *)chr + 8) == who) {
                if (BtlAct_GetCurrent(BtlChar_Get(Bt3TagTeam_GetOpponent(who))) == on) {
                    if (++held == 20 && armed) {
                        armed = 0;
                        BtlChar_SetFlag(chr, 0xAB);
                    }
                } else {
                    held = 0;
                    armed = 1;
                }
            }
        }
    }
    {   /* BT3_TEST_KILL<f>=<fight frame> (testing, f = 0..3): that fighter takes damage enough to be knocked out then
           (the end of a Tag Team fight: a team is out when all its fighters are) */
        extern s32 BtlMember_Damage(void *chr, s32 damage, s32 flags);
        extern s32 BtlChar_GetFrame(void);
        static s32 killAt[TT_FIGHTER_MAX] = {-2, -2, -2, -2, -2, -2}; /* (part 130: BT3_TEST_KILL4 / 5) */
        s32 f = *(s32 *)((u8 *)chr + 8);
        if (f >= 0 && f < TT_FIGHTER_MAX) {
            if (killAt[f] == -2) {
                char name[16] = "BT3_TEST_KILL0";
                name[13] = (char)('0' + f);
                killAt[f] = getenv(name) != NULL ? atoi(getenv(name)) : -1;
            }
            /* (part 136: at the first update ON OR AFTER that frame, once: a fighter whose action update skipped the exact
               frame -- stopped by another fighter's pre-cinematic, frequent in a window -- was never knocked out, and the
               launcher's "2 vs 3" stayed a 3 vs 3) */
            static s32 killDone[TT_FIGHTER_MAX];
            if (killAt[f] >= 0 && BtlChar_GetFrame() < killAt[f]) {
                killDone[f] = 0; /* (a new fight: armed again) */
            }
            if (killAt[f] >= 0 && !killDone[f] && BtlChar_GetFrame() >= killAt[f] && getenv("BT3_TEST_KILL_AFTER_FORM") == NULL) {
                BtlMember_Damage(chr, 1000000, 0);
                killDone[f] = 1;
            }
            {   /* (part 119) BT3_TEST_HIT<f>=<fight frame>[,<frame2>] (testing, the PERFECT rule): that fighter loses
                   BT3_TEST_HIT_AMOUNT health (default 1, exact: no defense, scaling or rounding; any state) then */
                extern char *strchr(const char *s, int c);
                char nt[16] = "BT3_TEST_HIT0";
                const char *v;
                nt[12] = (char)('0' + f);
                v = getenv(nt);
                if (v != NULL && (BtlChar_GetFrame() == atoi(v) ||
                                  (strchr(v, ',') != NULL && BtlChar_GetFrame() == atoi(strchr(v, ',') + 1)))) {
                    BtlMember_Damage(chr, getenv("BT3_TEST_HIT_AMOUNT") != NULL ? atoi(getenv("BT3_TEST_HIT_AMOUNT")) : 1,
                                     0x1C3);
                }
            }
            {   /* (part 94) BT3_TEST_DOWN<f>=<fight frame> (testing): that fighter is knocked out then AND falls (a knock-out
                   reaction: its body lies on the floor, action 0xD8); BT3_TEST_DISINT<f>=<fight frame>: knocked out and
                   disintegrated (action 0xEB, the hidden body of a technique's knock-out); BT3_TEST_BLAST<f>=<points> with
                   BT3_TEST_BLAST_AT=<fight frame> (default 30): its blast stock set to that many skill points then */
                extern void BtlMember_SubBlast(void *chr, s32 amount);
                extern char *strchr(const char *s, int c);
                char name[20] = "BT3_TEST_DOWN0";
                name[13] = (char)('0' + f);
                /* (",<frame2>": once more then, e.g. a second revive of the same fighter) */
                if (getenv(name) != NULL && (BtlChar_GetFrame() == atoi(getenv(name)) ||
                                             (strchr(getenv(name), ',') != NULL && BtlChar_GetFrame() == atoi(strchr(getenv(name), ',') + 1)))) {
                    BtlMember_Damage(chr, 1000000, 0x1C3);
                    if (BtlAct_QueueReaction(chr, 5)) {
                        BtlAct_Request(chr, BtlAct_GetQueued_(chr));
                    }
                }
                {
                    char nd[20] = "BT3_TEST_DISINT0";
                    nd[15] = (char)('0' + f);
                    if (getenv(nd) != NULL && BtlChar_GetFrame() == atoi(getenv(nd))) {
                        BtlMember_Damage(chr, 1000000, 0x1C3);
                        BtlAct_Request(chr, 0xEB);
                    }
                }
                {
                    char nb[20] = "BT3_TEST_BLAST0";
                    nb[14] = (char)('0' + f);
                    if (getenv(nb) != NULL && (BtlChar_GetFrame() ==
                            (getenv("BT3_TEST_BLAST_AT") != NULL ? atoi(getenv("BT3_TEST_BLAST_AT")) : 30) ||
                            (getenv("BT3_TEST_BLAST_AT2") != NULL && BtlChar_GetFrame() == atoi(getenv("BT3_TEST_BLAST_AT2"))))) {
                        BtlMember_SubBlast(chr, 100000000);
                        BtlMember_AddBlast(chr, atoi(getenv(nb)) * 100000);
                    }
                }
            }
            {   /* (part 104) BT3_TEST_HPPCT<f>=<percent> (testing): at the BT3_TEST_BLAST_AT frame (default 30) that fighter's
                   health becomes that percent of its maximum */
                extern void BtlMember_PortGauges(void *chr, s32 *out);
                extern void BtlMember_PortSetHealth(void *chr, s32 health);
                char nh[20] = "BT3_TEST_HPPCT0";
                s32 hg[6];
                nh[14] = (char)('0' + f);
                if (getenv(nh) != NULL && BtlChar_GetFrame() ==
                        (getenv("BT3_TEST_BLAST_AT") != NULL ? atoi(getenv("BT3_TEST_BLAST_AT")) : 30)) {
                    BtlMember_PortGauges(chr, hg);
                    BtlMember_PortSetHealth(chr, hg[1] * atoi(getenv(nh)) / 100 > 0 ? hg[1] * atoi(getenv(nh)) / 100 : 1);
                }
            }
            {   /* BT3_TEST_LOWHP<f>=<fight frame> (testing): that fighter is left with 1500 health then (the next hit, e.g.
                   an ultimate, knocks it out) */
                extern s32 BtlCharApi_GetHp(s32 objId);
                extern int Bt3TagTeam_GetRealObjId(int f);
                char name[16] = "BT3_TEST_LOWHP0";
                s32 hp;
                name[14] = (char)('0' + f);
                if (getenv(name) != NULL && BtlChar_GetFrame() == atoi(getenv(name)) &&
                    (hp = BtlCharApi_GetHp(Bt3TagTeam_GetRealObjId(f))) > 1500) {
                    BtlMember_Damage(chr, hp - 1500, 0);
                }
            }
            {   /* BT3_TEST_KILL_AFTER_FORM=<g> (with the above): the kill waits until fighter g has left its starting
                   form (a transformation finished), tried again every 30 frames */
                extern int Bt3TagTeam_IsOut(int i), Bt3TagTeam_GetRealObjId(int f);
                extern s32 BattleSide_GetMemberChara(s32 side, s32 idx);
                extern void *BtlObj_Get(s32 idx);
                static s32 waitForm = -2;
                s32 now = BtlChar_GetFrame();
                if (waitForm == -2) {
                    waitForm = getenv("BT3_TEST_KILL_AFTER_FORM") != NULL ? atoi(getenv("BT3_TEST_KILL_AFTER_FORM")) : -1;
                }
                if (waitForm >= 0 && waitForm < 4 && killAt[f] >= 0 && now >= killAt[f] && (now - killAt[f]) % 30 == 0 &&
                    !Bt3TagTeam_IsOut(f) &&
                    *(s32 *)((u8 *)BtlObj_Get(Bt3TagTeam_GetRealObjId(waitForm)) + 0xC) !=
                        BattleSide_GetMemberChara(Bt3TagTeam_Side(waitForm), Bt3TagTeam_Member(waitForm))) {
                    BtlMember_Damage(chr, 1000000, 0);
                }
            }
        }
    }
    {   /* BT3_TEST_MAXPOWER=<fighter> (testing): that fighter stays in max power with full blast stock (its ultimate,
           L2 + Down + Triangle, can be forced with BT3_TEST_BTN) */
        extern void BtlMember_SetMaxPower(void *chr, s32 value);
        extern s32 BtlChar_GetFrame(void);
        static s32 mp = -2, mp2;
        if (mp == -2) {
            mp = getenv("BT3_TEST_MAXPOWER") != NULL ? atoi(getenv("BT3_TEST_MAXPOWER")) : -1;
            mp2 = getenv("BT3_TEST_MAXPOWER_ALSO") != NULL ? atoi(getenv("BT3_TEST_MAXPOWER_ALSO")) : -1; /* (a 2nd one) */
        }
        static s32 mpFrom = -2; /* (part 146, BT3_TEST_MAXPOWER_FROM=<fight frame>: only from then on, e.g. in a replay) */
        if (mpFrom == -2) {
            mpFrom = getenv("BT3_TEST_MAXPOWER_FROM") != NULL ? atoi(getenv("BT3_TEST_MAXPOWER_FROM")) : -1;
        }
        if (((mp >= 0 && (*(s32 *)((u8 *)chr + 8) == mp || *(s32 *)((u8 *)chr + 8) == mp2)) ||
             getenv("BT3_TEST_MAXPOWER_ALL") != NULL) && (mpFrom < 0 || BtlChar_GetFrame() >= mpFrom)) { /* (_ALL: every fighter) */
            BtlMember_SetMaxPower(chr, 30000);
            BtlMember_AddBlast(chr, 100000);
            BtlMember_AddKi(chr, 1000000); /* (ki full: no charging needed) */
        }
    }
    {   /* BT3_TEST_NEAR=<fighter> with BT3_TEST_NEAR_EVERY=<n> (testing): from 40 frames before to 160 after every n-th, that fighter
           is set 150 units from its target (a technique that needs reach, e.g. an ultimate, then connects) */
        extern void BtlCtrl_SetPos(s32 player, Vec4 *pos);
        extern s32 BtlChar_GetFrame(void);
        extern void BtlCharApi_GetBasePos(s32 objId, Vec4 *out);
        extern int Bt3TagTeam_GetOpponent(int fighterIndex), Bt3TagTeam_GetRealObjId(int fighterIndex);
        static s32 nr = -2, ne;
        if (nr == -2) {
            nr = getenv("BT3_TEST_NEAR") != NULL ? atoi(getenv("BT3_TEST_NEAR")) : -1;
            ne = getenv("BT3_TEST_NEAR_EVERY") != NULL ? atoi(getenv("BT3_TEST_NEAR_EVERY")) : 400;
        }
        /* (BT3_TEST_NEAR_ALL=1: fighters 0 and 2 both, each next to its own target (=2: fighters 1 and 3): two pairs at
           once, e.g. two connected sequences' cinematics) */
        extern int atoi(const char *s);
        s32 me = *(s32 *)((u8 *)chr + 8);
        if (((nr >= 0 && me == nr) || (getenv("BT3_TEST_NEAR_ALL") != NULL && me % 2 == (atoi(getenv("BT3_TEST_NEAR_ALL")) == 2 ? 1 : 0))) && ne > 200 &&
            (BtlChar_GetFrame() % ne >= ne - 40 || BtlChar_GetFrame() % ne < 160)) {
            Vec4 v;
            s32 nrSaved = nr;
            nr = me;
            /* (BT3_TEST_NEAR_TO=<fighter>: next to that fighter instead of its target, e.g. a knocked-out fighter's
               body next to the one its enemies shoot at) */
            s32 to = getenv("BT3_TEST_NEAR_TO") != NULL ? atoi(getenv("BT3_TEST_NEAR_TO")) : Bt3TagTeam_GetOpponent(nr);
            BtlCharApi_GetBasePos(Bt3TagTeam_GetRealObjId(to), &v);
            v.x += getenv("BT3_TEST_NEAR_DX") != NULL ? (f32)atoi(getenv("BT3_TEST_NEAR_DX")) : 60.0f; /* (_DX: another gap) */
            /* (part 85, _DY=<units>: that much HIGHER (the game's +y is down), held by the warp every frame of the window, but
               only once the fighter is in a technique (actions 0x105..0x132): set in the air before, it falls (action
               0x11) and its technique is not taken) */
            if (chr->act.current >= 0x105 && chr->act.current <= 0x132) {
                v.y -= getenv("BT3_TEST_NEAR_DY") != NULL ? (f32)atoi(getenv("BT3_TEST_NEAR_DY")) : 0.0f;
            }
            { extern void BtlChar_PortWarp(void *c, Vec4 *pos); BtlChar_PortWarp(chr, &v); }
            nr = nrSaved;
        }
        {   /* BT3_TEST_NEAR_ALSO=<fighter> (testing): a second fighter warped at the same times, 60 units on the other side
               of the same fighter (two enemies around one, e.g. for an area wave) */
            static s32 na = -2;
            if (na == -2) {
                na = getenv("BT3_TEST_NEAR_ALSO") != NULL ? atoi(getenv("BT3_TEST_NEAR_ALSO")) : -1;
            }
            if (na >= 0 && nr >= 0 && *(s32 *)((u8 *)chr + 8) == na && ne > 200 &&
                (BtlChar_GetFrame() % ne >= ne - 40 || BtlChar_GetFrame() % ne < 160)) {
                Vec4 v;
                s32 to = getenv("BT3_TEST_NEAR_TO") != NULL ? atoi(getenv("BT3_TEST_NEAR_TO")) : Bt3TagTeam_GetOpponent(nr);
                BtlCharApi_GetBasePos(Bt3TagTeam_GetRealObjId(to), &v);
                v.x -= getenv("BT3_TEST_NEAR_DX") != NULL ? (f32)atoi(getenv("BT3_TEST_NEAR_DX")) : 60.0f;
                if (chr->act.current >= 0x105 && chr->act.current <= 0x132) { /* (part 85, the same _DY) */
                    v.y -= getenv("BT3_TEST_NEAR_DY") != NULL ? (f32)atoi(getenv("BT3_TEST_NEAR_DY")) : 0.0f;
                }
                { extern void BtlChar_PortWarp(void *c, Vec4 *pos); BtlChar_PortWarp(chr, &v); }
            }
        }
    }
    {   /* BT3_TEST_WARP_AT=<c>,<d>,<from>,<to>[,<dx>] (testing, part 198; the staging of P196_AGARRE_AJENO.md): on every fight
           frame in [from, to) fighter c is set dx units (default 60) along +x from fighter d (e.g. next to an enemy in its
           combo while another pair's connected sequence runs) */
        extern s32 BtlChar_GetFrame(void);
        extern void BtlCharApi_GetBasePos(s32 objId, Vec4 *out);
        extern int Bt3TagTeam_GetRealObjId(int fighterIndex);
        extern int sscanf(const char *s, const char *fmt, ...);
        static s32 wc = -2, wd, wf, wt, wx;
        if (wc == -2) {
            const char *p = getenv("BT3_TEST_WARP_AT");
            int a, b, c2, d2, x2 = 60, got;
            wc = -1;
            if (p != NULL && (got = sscanf(p, "%d,%d,%d,%d,%d", &a, &b, &c2, &d2, &x2)) >= 4) {
                wc = a;
                wd = b;
                wf = c2;
                wt = d2;
                wx = got >= 5 ? x2 : 60;
            }
        }
        if (wc >= 0 && *(s32 *)((u8 *)chr + 8) == wc && BtlChar_GetFrame() >= wf && BtlChar_GetFrame() < wt) {
            Vec4 v;
            BtlCharApi_GetBasePos(Bt3TagTeam_GetRealObjId(wd), &v);
            v.x += (f32)wx;
            { extern void BtlChar_PortWarp(void *c, Vec4 *pos); BtlChar_PortWarp(chr, &v); }
        }
    }
    {   /* BT3_TEST_RING=<fighter> (testing, part 164): in the last BT3_TEST_RING_HOLD frames (default 40) of every
           BT3_TEST_RING_EVERY-th (default 400), every other fighter stands on a ring BT3_TEST_RING_R units (default 70) around
           that one, spread by its order; fighters in BT3_TEST_RING_FAR (a bit mask of fighters) stand at BT3_TEST_RING_FARR
           (default 1200) instead (outside an area attack). E.g. an explosive wave with several enemies around.
           BT3_TEST_RING_LINE=1: a row instead of a ring: the k-th of the others not in RING_FAR stands (k + 1) * R units
           along +x from that fighter (enemies lined up for a beam: put the first one, its target, nearest); the RING_FAR
           ones stand side by side FARR units away along +z. */
        extern s32 BtlChar_GetFrame(void);
        extern void BtlCharApi_GetBasePos(s32 objId, Vec4 *out);
        extern int Bt3TagTeam_GetRealObjId(int fighterIndex);
        extern s32 BtlChar_GetCount(void);
        extern int atoi(const char *s);
        static s32 rc = -2, rr, re, rh, rf, rfr, rl;
        static const f32 kCos[6] = {1.0f, 0.5f, -0.5f, -1.0f, -0.5f, 0.5f};
        static const f32 kSin[6] = {0.0f, 0.8660254f, 0.8660254f, 0.0f, -0.8660254f, -0.8660254f};
        s32 me = *(s32 *)((u8 *)chr + 8);
        if (rc == -2) {
            rc = getenv("BT3_TEST_RING") != NULL ? atoi(getenv("BT3_TEST_RING")) : -1;
            rr = getenv("BT3_TEST_RING_R") != NULL ? atoi(getenv("BT3_TEST_RING_R")) : 70;
            re = getenv("BT3_TEST_RING_EVERY") != NULL ? atoi(getenv("BT3_TEST_RING_EVERY")) : 400;
            rh = getenv("BT3_TEST_RING_HOLD") != NULL ? atoi(getenv("BT3_TEST_RING_HOLD")) : 40;
            rf = getenv("BT3_TEST_RING_FAR") != NULL ? atoi(getenv("BT3_TEST_RING_FAR")) : 0;
            rfr = getenv("BT3_TEST_RING_FARR") != NULL ? atoi(getenv("BT3_TEST_RING_FARR")) : 1200;
            rl = getenv("BT3_TEST_RING_LINE") != NULL ? atoi(getenv("BT3_TEST_RING_LINE")) : 0;
        }
        if (rc >= 0 && me != rc && me >= 0 && me < 6 && re > rh && BtlChar_GetFrame() % re >= re - rh) {
            Vec4 v;
            s32 k = me < rc ? me : me - 1; /* (the slot on the ring) */
            f32 r = ((rf >> me) & 1) ? (f32)rfr : (f32)rr;
            BtlCharApi_GetBasePos(Bt3TagTeam_GetRealObjId(rc), &v);
            if (rl) {
                s32 j, rank = 0;
                for (j = 0; j < me; j++) { /* (the order among the others not sent far) */
                    rank += j != rc && !((rf >> j) & 1);
                }
                if ((rf >> me) & 1) {
                    v.x += (f32)(k * 150);
                    v.z += (f32)rfr;
                } else {
                    v.x += (f32)(rr * (rank + 1));
                }
            } else {
                v.x += r * kCos[k % 6];
                v.z += r * kSin[k % 6];
            }
            { extern void BtlChar_PortWarp(void *c, Vec4 *pos); BtlChar_PortWarp(chr, &v); }
        }
    }
    {   /* BT3_TEST_ACTION=<fighter> BT3_TEST_ACTION_ID=<action, decimal> BT3_TEST_ACTION_EVERY=<n> (testing): that action
           is requested every n frames of the fight (e.g. 66 = 0x42, the counter wave) */
        extern s32 BtlChar_GetFrame(void);
        extern void BtlTech_PortArmorDump(void *chr); /* (part 292, BT3_TEST_ARMORDUMP: a read-only data dump) */
        BtlTech_PortArmorDump(chr);
        {   /* BT3_TEST_KIBREAK=<fighter> BT3_TEST_KIBREAK_AT=<fight frame> (testing, part 292): at that frame the fighter's guard
               "breaks" with no ki, as the game's own guard break does (btl_char_hit.c: ki spent to 0, held flag 0xBE: the
               ki-exhausted state). With BT3_TRACE_NEWMECH each fighter's entry into / exit from that state is printed with
               its ki (read only). */
            static s32 kb = -2, kbAt, kbWas[TT_FIGHTER_MAX];
            s32 kme = *(s32 *)((u8 *)chr + 8);
            extern int Bt3NewMech_Trace(void);
            extern int printf(const char *, ...);
            if (kb == -2) {
                kb = getenv("BT3_TEST_KIBREAK") != NULL ? atoi(getenv("BT3_TEST_KIBREAK")) : -1;
                kbAt = getenv("BT3_TEST_KIBREAK_AT") != NULL ? atoi(getenv("BT3_TEST_KIBREAK_AT")) : 300;
            }
            if (kb >= 0 && kme == kb && BtlChar_GetFrame() == kbAt) {
                BtlMember_SpendKi(chr, 1000000, 1);
                BtlChar_SetHeldFlag(chr, 0xBE);
            }
            {   /* (part 292b, testing) BT3_TRACE_KI=<n>: every n fight frames each fighter's ki, health, action and 0xBE */
                static s32 kiEvery = -2;
                if (kiEvery == -2) {
                    kiEvery = getenv("BT3_TRACE_KI") != NULL ? atoi(getenv("BT3_TRACE_KI")) : 0;
                }
                if (kiEvery > 0 && BtlChar_GetFrame() % kiEvery == 0) {
                    printf("bt3: ki: fighter %d ki %d health %d action 0x%X 0xBE %d charge %d gauge %d, fight frame %d%c", (int)kme,
                           (int)BtlMember_GetActiveGauge(chr)->gaugeB, (int)BtlMember_GetActiveGauge(chr)->hp,
                           (int)chr->act.current, BtlChar_TestFlag(chr, 0xBE) != 0, (int)(*(f32 *)((u8 *)chr + 0xD78) * 100.0f),
                           (int)chr->unkD80, (int)BtlChar_GetFrame(), 10);
                }
            }
            if (Bt3NewMech_Trace() && kme >= 0 && kme < TT_FIGHTER_MAX && (BtlChar_TestFlag(chr, 0xBE) != 0) != kbWas[kme]) {
                kbWas[kme] = BtlChar_TestFlag(chr, 0xBE) != 0;
                printf("bt3: newmech: fighter %d %s the ki-exhausted state (0xBE), ki %d, fight frame %d%c", (int)kme,
                       kbWas[kme] ? "ENTERS" : "LEAVES", (int)BtlMember_GetActiveGauge(chr)->gaugeB, (int)BtlChar_GetFrame(), 10);
            }
        }
        static s32 ta = -2, tid, tev;
        if (ta == -2) {
            ta = getenv("BT3_TEST_ACTION") != NULL ? atoi(getenv("BT3_TEST_ACTION")) : -1;
            tid = getenv("BT3_TEST_ACTION_ID") != NULL ? atoi(getenv("BT3_TEST_ACTION_ID")) : 0;
            tev = getenv("BT3_TEST_ACTION_EVERY") != NULL ? atoi(getenv("BT3_TEST_ACTION_EVERY")) : 0;
        }
        {   /* BT3_TEST_FLAG=<fighter> BT3_TEST_FLAG_ID=<flag, decimal> BT3_TEST_FLAG_EVERY=<n> (testing, part 84): that held
               flag is raised every n frames of the fight (e.g. 292 = 0x124: technique slot 4, the ultimate, as the AI asks) */
            static s32 tf = -2, tfid, tfev, tfid2 = -1, tfat = -1;
            if (tf == -2) {
                tf = getenv("BT3_TEST_FLAG") != NULL ? atoi(getenv("BT3_TEST_FLAG")) : -1;
                tfid = getenv("BT3_TEST_FLAG_ID") != NULL ? atoi(getenv("BT3_TEST_FLAG_ID")) : 0;
                tfev = getenv("BT3_TEST_FLAG_EVERY") != NULL ? atoi(getenv("BT3_TEST_FLAG_EVERY")) : 0;
                tfid2 = getenv("BT3_TEST_FLAG_ID2") != NULL ? atoi(getenv("BT3_TEST_FLAG_ID2")) : -1; /* (a second one, e.g. 6: max power) */
                tfat = getenv("BT3_TEST_FLAG_AT") != NULL ? atoi(getenv("BT3_TEST_FLAG_AT")) : -1; /* (the phase; default the last frame) */
            }
            if (tf >= 0 && tfev > 0 && *(s32 *)((u8 *)chr + 8) == tf && BtlChar_GetFrame() % tfev == (tfat >= 0 ? tfat : tfev - 1)) {
                BtlChar_SetHeldFlag(chr, tfid);
                if (tfid2 >= 0) {
                    BtlChar_SetHeldFlag(chr, tfid2);
                }
            }
        }
        static s32 talso = -2; /* (part 77: BT3_TEST_ACTION_ALSO=<fighter>, a second fighter forced the same frame) */
        if (talso == -2) {
            talso = getenv("BT3_TEST_ACTION_ALSO") != NULL ? atoi(getenv("BT3_TEST_ACTION_ALSO")) : -1;
        }
        if (ta >= 0 && tev > 0 && (*(s32 *)((u8 *)chr + 8) == ta || *(s32 *)((u8 *)chr + 8) == talso) &&
            BtlChar_GetFrame() % tev == tev - 1) {
            BtlAct_Request(chr, tid);
            if (getenv("BT3_TEST_NORECOV") != NULL) { /* (testing, part 64: the forced knock-down carries a technique's "no recovery") */
                BtlChar_SetHeldFlag(chr, 0x1D);
            }
        }
    }
#endif
    if (BtlChar_TestFlag(chr, 0xAB)) {
        BtlChar_ClearFlag(chr, 0xAB);
        BtlAct_Request(chr, 0x104);
    }
    if (BtlChar_TestFlag(chr, 0x7D)) {
        BtlAct_Request(chr, 0x41);
    }
    if (BtlChar_TestFlag(chr, 0x7E)) {
        BtlAct_Request(chr, 0x45);
    }
    if (BtlChar_TestFlag(chr, 0x139)) {
        BtlChar_ClearFlag(chr, 0x139);
        BtlAct_Request(chr, 0xB);
    }
    if (BtlChar_TestFlag(chr, 0x13A)) {
        BtlChar_ClearFlag(chr, 0x13A);
        BtlAct_Request(chr, 0xD8);
    }
    if (BtlChar_TestFlag(chr, 0xEF)) {
        BtlAct_Request(chr, 1);
    }
    if (BtlChar_TestFlag(chr, 0xF1)) {
        BtlAct_Request(chr, 2);
    }
    if (BtlChar_TestFlag(chr, 0xF2)) {
        BtlAct_Request(chr, 3);
    }
    if (BtlAct_CheckStoryForced(chr)) {
        BtlAct_Request(chr, BtlAct_GetQueued_(chr));
    }
}

/* What BtlChar_GetObj returns, as far as this file reads it. */
typedef struct BtlActObj {
    /* 0x000 */ u8 unk0[0xA40];
    /* 0xA40 */ u32 flags;
} BtlActObj;

/*
 * Gauges, once per frame after the action's run phase. Nothing happens while time is stopped,
 * outside the fight state (flag 3), during hit-stop (flags 0x125 / 0x126) or under flag 0x128.
 * Uses the motion flags of the current motion: 0x10000 = the motion charges, 0x20000 = second charge.
 */
void BtlAct_UpdateGauges(BtlActChr *chr) {
    s32 tick = 0;
    u32 mflags = BtlAnim_GetFlags(BtlAnim_GetId(chr));
    s32 amount;
    s32 floor;
    s32 i;
    BtlActMember *member;
    BtlActVitals *v;
    s32 cap;

    if (BTL_TIMESTOP_FOR(chr)) {
        return;
    }
    if (!BtlChar_TestFlag(chr, 3)) {
        return;
    }
    if (BtlChar_TestFlag(chr, 0x125)) {
        return;
    }
    if (BtlChar_TestFlag(chr, 0x126)) {
        return;
    }
    if (BtlChar_TestFlag(chr, 0x128)) {
        return;
    }
    if (!BtlChar_TestFlag(chr, 0xBB)) {
        amount = BtlParam_GetMaxPowerDrain(chr);
        if (BtlChar_TestFlag(chr, 0xBC)) {
            amount *= 3;
        } else if (BtlChar_TestFlag(chr, 0xBD)) {
            amount *= 2;
        } else if (BtlMember_HasAbility(chr, 0x42)) {
            amount *= 2;
        } else if (BtlMember_HasAbility(chr, 0x41)) {
            amount = amount * 2 / 3;
        }
        BtlMember_SubMaxPower(chr, amount);
        if (BtlMember_IsMaxPowerEmpty(chr)) {
            BtlChar_ClearFlag(chr, 6);
            BtlStat_EndKind3(chr);
        }
    }
    if (BtlChar_TestFlag(chr, 0x98) && !BtlChar_TestFlag(chr, 0x99) && !BtlCharApi_IsInTechnique(chr->objId)) {
        BtlMember_SpendKi(chr, chr->unkE10, 0);
        if (BtlMember_IsKiEmpty(chr)) {
            BtlAct_EndFlag98(chr);
        }
    }
    if (BtlChar_IsDead(chr)) {
        return;
    }
    if (++chr->secTimer >= 30) {
        chr->secTimer = 0;
        tick = 1;
    }
    if (mflags & 0x10000) {
        if (BtlChar_TestFlag(chr, 0xBE)) {
            amount = BtlParam_GetKiRecoverRate(chr);
            BtlChar_SetFlag(chr, 0xE7);
            if (BtlInput_IsPressed(chr, 0x100000)) {
                amount *= 4;
            }
            BtlMember_AddKi(chr, amount);
            if (BtlMember_HasKi(chr, BtlParam_GetGaugeB(chr))) {
                BtlChar_ClearFlag(chr, 0xBE);
            }
        } else if (!BtlChar_TestFlag(chr, 0x98)) {
            if (!BtlMember_HasKi(chr, BtlParam_GetKiRegenLimit(chr))) {
                BtlMember_AddKi(chr, BtlParam_GetKiRegenRate(chr));
            }
            if (BT3T_TRAIN(BT3T_RULE_KI, Battle_GetMode() == 5 || Battle_GetMode() == 6)) {
                BtlMember_AddKi(chr, 1000);
            }
            if (tick) {
                if (BtlMember_HasAbility(chr, 0x78)) {
                    BtlMember_AddKi(chr, 20000);
                } else if (BtlMember_HasAbility(chr, 0x1F)) {
                    BtlMember_AddKi(chr, 900);
                } else if (BtlMember_HasAbility(chr, 0x1E)) {
                    BtlMember_AddKi(chr, 600);
                }
                if (BtlMember_HasAbility(chr, 0x57)) {
                    BtlMember_AddKi(chr, 300);
                }
                if (BtlChar_TestFlag(chr, 0x11) && BtlMember_HasAbility(chr, 0x5C)) {
                    BtlMember_AddKi(chr, 900);
                }
            }
        }
    }
    if (mflags & 0x20000) {
        BtlMember_AddBlast(chr, BtlParam_GetBlastGainRate(chr));
        if (BT3T_TRAIN(BT3T_RULE_BLAST, Battle_GetMode() == 5 || Battle_GetMode() == 6)) {
            BtlMember_AddBlast(chr, 0xD05);
        }
    }
    BtlStat_Update(chr);
    BtlSkill_UpdateTimers(chr);
    chr->unkD80 -= 400;
    floor = BtlAct_TestPoweredSkill(chr, 1) ? 50000 : 0;
    if (chr->unkE20 > 0) {
        if (floor < chr->unkE20) {
            floor = chr->unkE20;
        }
    }
    if (chr->unkD80 < floor) {
        chr->unkD80 = floor;
    }
    if (BattleSide_GetUnk200(chr->player)) {
        chr->unk99C += (s32)(100000.0f / (BtlParam_GetGauge99CTime(chr) * 30.0f));
        if (BT3T_TRAIN(BT3T_RULE_GAUGE, Battle_GetMode() == 5 || Battle_GetMode() == 6)) {
            chr->unk99C += 0x457;
        }
        if (chr->unk99C > 100000) {
            chr->unk99C = 100000;
        }
    }
    if (BT3T_TRAIN(BT3T_RULE_HEALTH, Battle_GetMode() == 5 || Battle_GetMode() == 6)) {
        if (!BtlChar_TestFlag(chr, 0x95)) {
            BtlMember_AddHealth(chr, 200);
        }
    }
    if (tick) {
        if (BtlMember_HasAbility(chr, 0x1D)) {
            BtlMember_AddHealth(chr, 100);
        } else if (BtlMember_HasAbility(chr, 0x1C)) {
            BtlMember_AddHealth(chr, 50);
        }
        if (BtlChar_TestFlag(chr, 0x11) && BtlMember_HasAbility(chr, 0x5C)) {
            BtlMember_AddHealth(chr, 100);
        }
        /* Members waiting on the bench recover once per second. */
        for (i = 0; i < chr->memberCount; i++) {
            if (i != chr->active) {
                member = BtlMember_Get(chr, i);
                v = &member->vitals;
                if (member->present) {
                    if (v->hp > 0) {
                        cap = (v->hp + 9999) / 10000 * 10000;
                        v->hp = BtlUtil_Min(v->hp + 100, cap);
                        if (BtlMember_HasAbilityOf(chr, i, 0x5F)) {
                            v->hp = BtlUtil_Min(v->hp + 200, cap);
                        }
                        v->gaugeB = BtlUtil_Min(v->gaugeB + 1000, v->gaugeBMax);
                        if (BtlMember_HasAbilityOf(chr, i, 0x60)) {
                            v->gaugeB = BtlUtil_Min(v->gaugeB + 2000, v->gaugeBMax);
                        }
                    }
                }
            }
        }
    }
}

/*
 * Timers and bookkeeping that run every frame after the gauges: flag-held state that lapses when
 * its flag is gone, stun and status countdowns, the last held direction, the action frame counter.
 * Everything after the first block is skipped while time is stopped.
 */
void BtlAct_UpdateTimers(BtlActChr *chr) {
    BtlActObj *obj = BtlChar_GetObj(chr);
    u32 mflags = BtlAnim_GetFlags(BtlAnim_GetId(chr));
    BtlActPose *pose;
    s32 i;
    s32 dir;
    s32 kind;

    BtlMove_ApplyImpulse(chr);
    BtlMove_UpdateHoverOffset(chr);
    BtlMove_UpdateDefenseTimers(chr);
    if (BtlChar_TestFlag(chr, 0x8B)) {
        Vec4_Add(&BtlChar_GetPos(chr)->pos, &BtlChar_GetPos(chr)->pos, &chr->unkF30);
    }
    if (BTL_TIMESTOP_FOR(chr)) {
        return;
    }
    if (!BtlChar_TestFlag(chr, 0x82)) {
        BtlChar_ClearFlag(chr, 0x8A);
    }
    if (!BtlChar_TestFlag(chr, 0x88)) {
        chr->unkD60 = 0;
        if (!(mflags & 2)) {
            BtlChar_ClearFlag(chr, 0x86);
        }
    }
    if (!BtlChar_TestFlag(chr, 0x89)) {
        chr->unkD68 = 0;
        chr->unkD70 = 0;
    }
    if (!BtlChar_TestFlag(chr, 0x95)) {
        chr->unkD40 = 0;
        chr->unkD44 = 0;
        if (chr->unkD48 > 0) {
            chr->unkD48--;
        }
        if (BtlChar_TestPrevFlag(chr, 0x95)) {
            s32 j;

            for (j = 0; j < 0x32; j++) {
                chr->unk1004[j] = 0;
            }
        }
    }
    for (i = 0; i < 0x32; i++) {
        if (chr->unk1036[i] < 100) {
            chr->unk1036[i]++;
        }
    }
    /* Stun: counts down only in a motion with flag 0x10000; mashing (input bit 20) takes 3 more per press. */
    if (chr->unkFE0 > 0) {
        BtlChar_SetFxBit(chr, 0x1A);
        if (mflags & 0x10000) {
            chr->unkFE0--;
            BtlChar_SetSmallVibration(chr, 0.1f);
            BtlChar_SetFlag(chr, 0xE7);
            if (BtlInput_IsPressed(chr, 0x100000)) {
                chr->unkFE0 -= 3;
                if (chr->unkFE0 < 0) {
                    chr->unkFE0 = 0;
                }
            }
        }
        if (BtlChar_IsDead(chr)) {
            chr->unkFE0 = 0;
        }
    }
    if (chr->unkFF8 > 0) {
        chr->unkFF8--;
        BtlChar_SetFlag(chr, 0x93);
        BtlChar_SetFlag(chr, 0x137);
        BtlChar_SetFlag(chr, 0x96);
    }
    chr->unkFFC = BtlUtil_Approach(chr->unkFFC, chr->unkFF8 * 2, 15);
    if (chr->unkFE8 > 0) {
        chr->unkFE8--;
        if (BtlChar_IsDead(chr)) {
            chr->unkFE8 = 0;
        }
    }
    if (chr->unkFE4 > 0) {
        chr->unkFE4--;
        BtlChar_SetFlag(chr, 0x96);
    }
    if (chr->unkDE4 > 0) {
        if (!(mflags & 4)) {
            chr->unkDE4--;
        }
    } else {
        chr->unkDE0 = 0;
    }
    if (!BtlCharApi_IsInTechnique(chr->objId)) {
        if (chr->unkE40 > 0) {
            chr->unkE40--;
        }
    }
    if (chr->unkFF0 > 0) {
        chr->unkFF0--;
        if (!BtlChar_TestFlag(chr, 0x13)) {
            chr->unkFF0 = 0;
        }
    }
    pose = BtlChar_GetPos(chr);
    switch (BtlAct_GetCurrent_(chr)) {
        case 0xF:
        case 0x3E:
        case 0x58:
        case 0xB0:
        case 0xB1:
            pose->unkAC = BtlUtil_MaxF(pose->unkAC, 1.0f);
            break;
        default:
            pose->unkAC = 1.0f;
            break;
    }
    if (!(mflags & 0x810)) {
        BtlChar_ClearFlag(chr, 0x1D);
        BtlChar_ClearFlag(chr, 0x1E);
    }
    /* Member switch on the right stick (input bits 25 / 26) with three or more members. */
#ifdef PORT
    /* (part 79: Tag Team has no member switch, btl_act_j.c BtlAct_CanSwitch: nor the choice of the member it brings in) */
    extern int Bt3TagTeam_Enabled(void);
    if (BattleSide_GetUnk200(chr->player) && Battle_GetMode() != 1 && !BtlChar_TestFlag(chr, 0x134) &&
        BtlMember_CountAlive(chr) >= 3 && !Bt3TagTeam_Enabled()) {
#else
    if (BattleSide_GetUnk200(chr->player) && Battle_GetMode() != 1 && !BtlChar_TestFlag(chr, 0x134) &&
        BtlMember_CountAlive(chr) >= 3) {
#endif
        if (BtlInput_IsPressed(chr, 0x2000000)) {
            BtlMember_PrevSwitchTarget(chr);
            BtlChar_SetFlag(chr, 0xE4);
        }
        if (BtlInput_IsPressed(chr, 0x4000000)) {
            BtlMember_NextSwitchTarget(chr);
            BtlChar_SetFlag(chr, 0xE5);
        }
    }
    switch (BtlAct_GetCurrent_(chr)) {
        case 0x89:
        case 0x8A:
        case 0x8B:
        case 0x8C:
            if (BtlChar_TestFlag(chr, 8)) {
                chr->unkD88++;
            }
            break;
        case 0x2B:
        case 0x2D:
        case 0x2E:
            break;
        default:
            chr->unkD88 = 0;
            break;
    }
    kind = BtlOpp_GetParamByte2(chr);
    if (kind == 4) {
        if (BtlParam_GetUnk2(chr) == kind) {
            BtlAnim_SetObjRate(chr, BtlAnim_GetObjRate(chr) * 2.0f);
        } else {
            BtlAnim_SetObjRate(chr, BtlAnim_GetObjRate(chr) * 3.0f);
        }
    }
    if (!BtlAct_IsTechniqueId_(BtlAct_GetCurrent_(chr))) {
        dir = -1;
        if (!BtlInput_IsHeld(chr, 0x10000)) {
            if (BtlInput_IsHeld(chr, 0x40000)) {
                dir = 2;
            } else if (BtlInput_IsHeld(chr, 0x80000)) {
                dir = 3;
            } else if (BtlInput_IsHeld(chr, 0x20000)) {
                dir = 4;
            }
        }
        chr->unk1590 = dir;
    }
    if (BtlChar_TestFlag(chr, 6) && BtlMember_HasAbility(chr, 0x42)) {
        BtlChar_SetFlag(chr, 0x57);
    }
    if (BtlAnim_GetFlags(BtlAnim_GetId(chr)) & 0x800) {
        if (BtlMember_HasAbility(chr, 0x39)) {
            BtlChar_SetFlag(chr, 0x57);
        }
        if (BtlMember_GetActiveGauge(chr)->unk28 == 0) {
            chr->unk1000 = 0;
        } else if (!(BtlAnim_GetFlags(BtlAnim_GetPrevId(chr)) & 0x800)) {
            chr->unk1000 = 4;
        }
    } else {
        chr->unk1000 = 0;
    }
    if (BtlChar_IsDead(chr) && (obj->flags & 0x40000)) {
        BtlObj_SetColorMode(obj, 2, 0);
    }
    if (Battle_GetMode() == 1 && chr->unk1580 > 0) {
        chr->unk1580--;
        BtlChar_SetFlag(chr, 0x11E);
    }
    chr->actionFrame++;
}

/*
 * The action dispatcher: one call per fighter per frame (first pass of the fighter update).
 *   stage 4:  decide phase of the current action, then the forced-action check;
 *             if an action was requested: leave the old one, switch, reset the per-action state,
 *             pop the queue, enter the new one; otherwise three motion-layer steps;
 *   stage 5:  run phase of the (possibly new) action, then gauges and timers.
 */
#ifdef PORT
/*
 * Part 80, the clash assist (btl_char_flag_clash.c BtlClash_PortUpdateAssist): the assistant's action. It stays in the
 * neutral action 0xB (never a clash action: the other clash slot must not see a second clash) and this replaces that
 * action's handler while it assists:
 *   frames 0..7   vanish (the clash C kit: motion 0xF6, the vanish effect and sound), hidden once the motion is over;
 *   frame 8       reappears beside its teammate (on the side, a little behind), facing the enemy, the vanish effect
 *                 again, and holds its OWN beam power's firing loop (motion SUPER_ANIM(slot, 3), as a beam struggle);
 *   from frame 24 every frame a direction is pressed (input 51, the struggle's mash) counts for the teammate.
 * Requests (hits, inputs, the AI) are dropped meanwhile: everyone in the clash is invulnerable (decision D8; the shield
 * of the sequence also keeps the free enemies' techniques off). When the assist is over it goes back to 0xB.
 * Returns 1 when it ran the fighter's action this frame.
 */
extern void BtlAnim_Request(BtlActChr *chr, s32 motion, f32 blend);
/* (part 89) Per fighter: an action to switch to on its next dispatch, after its current action's own decisions (which
   would overwrite a plain request: the part 84 lesson), -1 none. Game state. */
static s32 sPortForce[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1};
static void BtlRevive_Reset(void); /* (part 94, below) */
static void BtlFuse_Reset(void);   /* (part 95, below) */
static s32 sPortCpuMashStep[TT_FIGHTER_MAX]; /* (part 113) a CPU assistant's mash sequence step (as the AI's seq->step) */
void BtlAct_PortAssistReset(void) { /* (part 90: a new fight) */
    extern void BtlAct_PortSecondVictimReset(void);
    s32 f;
    BtlRevive_Reset();
    BtlFuse_Reset();
    for (f = 0; f < TT_FIGHTER_MAX; f++) { /* (part 130) */
        sPortCpuMashStep[f] = 0; /* (part 113) */
        sPortForce[f] = -1;
    }
    BtlAct_PortSecondVictimReset();
}
void BtlAct_PortForce(s32 f, s32 action) {
    if (f >= 0 && f < TT_FIGHTER_MAX) {
        sPortForce[f] = action;
    }
}

/*
 * Part 90 (user's playtest: as an assistant beside a giant clash fighter standing against the stage's boundary, the
 * user was put UNDER the stage and stayed there). Every position a clash assistant or a cinematic's second victim is
 * put at goes through this: the spot at `dist` to the side (sx, sz) of the anchor (and `back` along (bx, bz)), on the
 * preferred side (*side = +1 / -1); when it is outside the fighters' limit circle (the stage's inner radius less the
 * fighter's own radius and a margin) or has no floor under it, the other side; when neither fits, the preferred one
 * pulled inside the limit. Then the height: never below the floor at that point (+y is down): when the stage's ground
 * probe finds no floor under the spot, it is put on the floor found from above. *side keeps the side used.
 */
extern f32 sqrtf(f32 x);
typedef struct { f32 x, y, z; u8 pad[0x24]; } BtlActPortGround; /* (StgGroundHit, battle/stg_a.h) */
static f32 BtlAct_PortFloorBelow(Vec4 *at) { /* the floor's height at or below `at`, a huge value when none */
    extern s32 BtlStage_ProbeGround(s32 zone, Vec4 *pos, void *out);
    BtlActPortGround g;
    g.y = 1.0e30f;
    BtlStage_ProbeGround(0, at, &g);
    if (g.y >= 1.0e29f && at->y < -7000.0f) { /* (from the top: the probe looks 8000 down; deeper floors, once more) */
        Vec4 lower = *at;
        lower.y = 500.0f;
        g.y = 1.0e30f;
        BtlStage_ProbeGround(0, &lower, &g);
    }
    return g.y;
}

static s32 BtlAct_PortSpotFits(BtlActChr *chr, Vec4 *p, f32 limit) {
    Vec4 top;
    if (sqrtf(p->x * p->x + p->z * p->z) > limit) {
        return 0;
    }
    top = *p;
    top.y = -7500.0f; /* (the probe looks 8000 down) */
    return BtlAct_PortFloorBelow(&top) < 1.0e29f;
}

/* The fighters' limit circle for chr (stage inner radius less its radius); BT3_TEST_SPOT_LIMIT=<units> (testing): a
   smaller one, to see the other side / the pull inside at work on any stage. */
static f32 BtlAct_PortSpotLimit(BtlActChr *chr) {
    extern f32 BtlStage_GetInnerRadius(void);
    extern f32 BtlCharApi_GetRadius(s32 objId);
    extern char *getenv(const char *);
    extern int atoi(const char *s);
    f32 limit = BtlStage_GetInnerRadius() - BtlCharApi_GetRadius(chr->objId);
    if (getenv("BT3_TEST_SPOT_LIMIT") != NULL && (f32)atoi(getenv("BT3_TEST_SPOT_LIMIT")) < limit) {
        limit = (f32)atoi(getenv("BT3_TEST_SPOT_LIMIT"));
    }
    return limit;
}

static s32 sPortSpotHow; /* (testing: 0 its side, 1 the other side, 2 pulled inside) */
void BtlAct_PortSafeSpot(BtlActChr *chr, Vec4 *anchor, f32 sx, f32 sz, f32 dist, f32 bx, f32 bz, f32 back, f32 y, s32 *side,
                         Vec4 *out) {
    extern f32 BtlStage_GetInnerRadius(void);
    extern f32 BtlCharApi_GetRadius(s32 objId);
    Vec4 c[2], top;
    f32 limit = BtlAct_PortSpotLimit(chr) - 20.0f, len, fl;
    s32 k, pick = -1, s0 = *side >= 0 ? 1 : -1;

    for (k = 0; k < 2; k++) {
        f32 s = k == 0 ? (f32)s0 : (f32)-s0;
        c[k].x = anchor->x + sx * dist * s - bx * back;
        c[k].y = y;
        c[k].z = anchor->z + sz * dist * s - bz * back;
        c[k].w = 1.0f;
        if (pick < 0 && BtlAct_PortSpotFits(chr, &c[k], limit)) {
            pick = k;
        }
    }
    sPortSpotHow = pick;
    if (pick < 0) { /* (neither side fits: the preferred one, pulled inside the limit) */
        pick = 0;
        sPortSpotHow = 2;
        len = sqrtf(c[0].x * c[0].x + c[0].z * c[0].z);
        if (len > limit && len > 1.0f) {
            c[0].x *= limit / len;
            c[0].z *= limit / len;
        }
    }
    *side = pick == 0 ? s0 : -s0;
    *out = c[pick];
    fl = BtlAct_PortFloorBelow(out);
    if (fl >= 1.0e29f) { /* (no floor under it: it is below the stage's floor, or off it) */
        top = *out;
        top.y = -7500.0f; /* (the probe looks 8000 down) */
        fl = BtlAct_PortFloorBelow(&top);
        if (fl < 1.0e29f && out->y > fl) {
            out->y = fl;
        }
    }
}

/* BT3_TRACE_ASSIST (testing, part 90): where fighter f was put, its floor and its distance from the stage's centre. */
void BtlAct_PortSpotCheck(BtlActChr *chr, s32 f, const char *what, Vec4 *p) {
    extern char *getenv(const char *);
    extern int printf(const char *, ...);
    extern s32 BtlChar_GetFrame(void);
    extern f32 BtlStage_GetInnerRadius(void);
    extern f32 BtlCharApi_GetRadius(s32 objId);
    Vec4 top;
    f32 fl, r, limit;
    s32 ok;
    if (getenv("BT3_TRACE_ASSIST") == NULL) {
        return;
    }
    top = *p;
    top.y = -7500.0f; /* (the probe looks 8000 down) */
    fl = BtlAct_PortFloorBelow(&top);
    r = sqrtf(p->x * p->x + p->z * p->z);
    limit = BtlAct_PortSpotLimit(chr);
    ok = (fl >= 1.0e29f || p->y <= fl + 1.0f) && r <= limit + 1.0f;
    printf("bt3: assist: CHECK%s fighter %d %s at (%d, %d, %d): top floor %d (%s), %d from the centre, limit %d, fight frame %d%c",
           ok ? "" : " FAILED", (int)f, what, (int)p->x, (int)p->y, (int)p->z, fl >= 1.0e29f ? 99999 : (int)fl,
           fl >= 1.0e29f ? "none" : p->y <= fl + 1.0f ? "above it" : "BELOW it", (int)r, (int)limit, (int)BtlChar_GetFrame(), 10);
}

/* Per fighter: the side its assist / second-victim spot uses (+1 / -1, BtlAct_PortSafeSpot). Game state. */
static s32 sPortSpotSide[TT_FIGHTER_MAX] = {1, 1, 1, 1, 1, 1};

/*
 * Part 87 (the user's design): the LOSING side's assistant in a connection cinematic is a second victim. From the
 * struggle's resolution (btl_char_flag_clash.c BtlClash_PortCineAssists) until the cinematic is over, every frame it
 * plays exactly the victim's animation (the same id at the same frame: btl_char_status_anim.c BtlAnim_PortMirror; the
 * victim's motions of a connection are the caster's, played from its opponent's object -- its target is the caster),
 * with the victim's facing, placed beside the victim: 40 units to its side (the side in frame in the cinematic's shots
 * of the victim), at its height. Its own action is suspended meanwhile (it stays a member of the pair's sequence: its
 * quadrant shows the cinematic as the victim's, btl_cam.c). BT3_TEST_CINE_RIGHT / _BACK / _UP (testing): another offset.
 */
static void BtlAct_PortCineVictim(BtlActChr *chr, s32 f, s32 victim) {
    extern int Bt3TagTeam_GetRealObjId(int f), Bt3TagTeam_SeqPartner(int i), Bt3TagTeam_AssistFrame(int a);
    extern void Bt3TagTeam_AssistTick(int a);
    extern void BtlAnim_PortMirror(void *dst, void *src);
    extern void BtlOpp_PortCopyYaw(void *dst, void *src);
    extern void BtlCharApi_GetBasePos(s32 objId, Vec4 *out);
    extern void BtlChar_PortWarp(void *c, Vec4 *pos);
    extern f32 sqrtf(f32 x);
    extern char *getenv(const char *);
    extern int atoi(const char *s);
    BtlActChr *v = BtlChar_Get(victim);
    s32 caster = Bt3TagTeam_SeqPartner(victim);
    Vec4 vp, cp, d, p;
    f32 len, right = 40.0f, back = 0.0f, up = 0.0f;

    if (getenv("BT3_TEST_CINE_RIGHT") != NULL) {
        right = (f32)atoi(getenv("BT3_TEST_CINE_RIGHT"));
    }
    if (getenv("BT3_TEST_CINE_BACK") != NULL) {
        back = (f32)atoi(getenv("BT3_TEST_CINE_BACK"));
    }
    if (getenv("BT3_TEST_CINE_UP") != NULL) {
        up = (f32)atoi(getenv("BT3_TEST_CINE_UP"));
    }
    chr->act.request = -1;
    BtlChar_SetStage(chr, 4);
    BtlAnim_PortMirror(chr, v);
    BtlOpp_PortCopyYaw(chr, v);
    {   /* (part 89) its torn-clothes model (asked for with the victim's, btl_act_f.c BtlAct_PortSecondVictimTear) is swapped
           in when the victim's is */
        extern void BtlAct_PortSecondVictimSwap(void *chr, s32 victim);
        BtlAct_PortSecondVictimSwap(chr, victim);
    }
    BtlCharApi_GetBasePos(Bt3TagTeam_GetRealObjId(victim), &vp);
    BtlCharApi_GetBasePos(Bt3TagTeam_GetRealObjId(caster >= 0 && caster < TT_FIGHTER_MAX ? caster : victim), &cp);
    d.x = cp.x - vp.x;
    d.z = cp.z - vp.z;
    len = sqrtf(d.x * d.x + d.z * d.z);
    if (len < 1.0f) {
        d.x = 0.0f;
        d.z = 1.0f;
    } else {
        d.x /= len;
        d.z /= len;
    }
    /* (the side (-d.z, d.x), d towards the caster: the one in frame in the cinematic's shots from behind the victim
       pushing the bomb, part 87 screenshots; the other side was hidden by the shot's edge. BT3_TEST_CINE_RIGHT=-40:
       the other side) */
    /* (part 90: a safe spot -- the other side when this one is outside the stage or has no floor; never below the
       floor) */
    {   /* (part 135, 3v3 B2: two losing assistants of one victim) the second one stands on the other side of the victim; with
           one (every 2 vs 2) nothing changes */
        extern int Bt3TagTeam_AssistOf(int a), Bt3TagTeam_AssistCine(int f);
        s32 g;
        for (g = 0; g < f; g++) {
            if (Bt3TagTeam_AssistCine(g) == 2 && Bt3TagTeam_AssistOf(g) == victim) {
                sPortSpotSide[f] = -sPortSpotSide[g];
                break;
            }
        }
    }
    BtlAct_PortSafeSpot(chr, &vp, -d.z, d.x, right, d.x, d.z, back, vp.y - up, &sPortSpotSide[f], &p);
    BtlChar_PortWarp(chr, &p);
    if (Bt3TagTeam_AssistFrame(f) % 30 == 0) {
        BtlAct_PortSpotCheck(chr, f, "second victim", &p);
    }
    if (getenv("BT3_TRACE_ASSIST") != NULL && Bt3TagTeam_AssistFrame(f) % 10 == 0) { /* (testing) */
        extern int printf(const char *, ...);
        extern f32 BtlAnim_GetFrame(BtlActChr *chr);
        Vec4 mn, vn;
        BtlCharApi_GetNodePos(chr->objId, 3, &mn);
        BtlCharApi_GetNodePos(Bt3TagTeam_GetRealObjId(victim), 3, &vn);
        printf("bt3: assist: fighter %d second victim of %d: anim 0x%X frame %d (victim 0x%X frame %d), at (%d, %d, %d) drawn (%d, %d, %d), victim at (%d, %d, %d) drawn (%d, %d, %d)%c",
               (int)f, (int)victim, (int)BtlAnim_GetId(chr), (int)BtlAnim_GetFrame(chr), (int)BtlAnim_GetId(v), (int)BtlAnim_GetFrame(v),
               (int)p.x, (int)p.y, (int)p.z, (int)mn.x, (int)mn.y, (int)mn.z, (int)vp.x, (int)vp.y, (int)vp.z, (int)vn.x, (int)vn.y, (int)vn.z, 10);
    }
    BtlChar_SetFlag(chr, 0x42);
    BtlChar_SetFlag(chr, 0x43);
    BtlChar_SetFlag(chr, 0x44);
    BtlChar_SetFlag(chr, 0x45);
    BtlChar_SetFlag(chr, 0x46);
    BtlChar_SetFlag(chr, 0x134);
    Bt3TagTeam_AssistTick(f);
    BtlChar_SetStage(chr, 5);
    chr->holdAction = 0;
    BtlAct_UpdateGauges(chr);
    BtlAct_UpdateTimers(chr);
}

#define BTL_PORT_ASSIST_ANIM(slot, n) (((slot) < 2 || (slot) > 4 ? 2 : (slot)) * 0x22 + 0xC1 + (n))
static s32 BtlAct_PortAssist(BtlActChr *chr) {
    extern int Bt3TagTeam_Enabled(void), Bt3TagTeam_FighterOfObj(int objId), Bt3TagTeam_GetRealObjId(int f);
    extern int Bt3TagTeam_AssistOf(int a), Bt3TagTeam_AssistFrame(int a), Bt3TagTeam_AssistSlot(int a);
    extern int Bt3TagTeam_AssistEnemy(int a), Bt3TagTeam_AssistTakeOver(int a), Bt3TagTeam_AssistActive(int a);
    extern void Bt3TagTeam_AssistTick(int a);
    extern int Bt3TagTeam_AssistCine(int a);
    extern void BtlClash_PortAssistMash(s32 a);
    extern void BtlCharApi_GetBasePos(s32 objId, Vec4 *out);
    extern void BtlChar_PortWarp(void *c, Vec4 *pos);
    extern void BtlMove_TurnYaw(BtlActChr *chr, s32 mode, f32 maxStep);
    extern s32 BtlInput_IsCmdHeld(BtlActChr *chr, u32 mask);
    extern f32 sqrtf(f32 x);
    s32 f, ally, frame, slot;

    if (!Bt3TagTeam_Enabled()) {
        return 0;
    }
    f = *(s32 *)((u8 *)chr + 8);
    if (f < 0 || f >= TT_FIGHTER_MAX) {
        return 0;
    }
    if (Bt3TagTeam_AssistTakeOver(f)) { /* (the assist ended before its struggle was resolved: back to neutral) */
        if (chr->act.request == -1) {
            BtlAct_Request(chr, 0xB);
        }
        return 0;
    }
    ally = Bt3TagTeam_AssistOf(f);
    if (ally >= 0 && ally < TT_FIGHTER_MAX && Bt3TagTeam_AssistCine(f) == 2) { /* (part 87: the second victim of a connection cinematic) */
        BtlAct_PortCineVictim(chr, f, ally);
        return 1;
    }
    /* (part 81: once its struggle is resolved, Bt3TagTeam_FinishAssist, its own action runs: neutral, or the loss) */
    if (ally < 0 || !Bt3TagTeam_AssistActive(f) || chr->act.current != 0xB || chr->act.request != -1) {
        return 0; /* (not assisting, or the switch to 0xB is still to be made by the dispatcher) */
    }
    chr->act.request = -1;
    frame = Bt3TagTeam_AssistFrame(f);
    slot = Bt3TagTeam_AssistSlot(f);
    BtlChar_SetStage(chr, 4);
    BtlAnim_FlushRequest(chr); /* (the dispatcher's steps of a frame without a new action) */
    BtlAnim_FlushRequestKeep(chr);
    BtlAnim_FlushSubToMain(chr);
    BtlChar_ApplyRootYaw(chr);
    if (frame == 0 || frame == 8) { /* BT3_TRACE_ASSIST (testing, part 81): where it vanishes / reappears */
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        if (getenv("BT3_TRACE_ASSIST") != NULL) {
            Vec4 at;
            BtlCharApi_GetBasePos(chr->objId, &at);
            printf("bt3: assist: fighter %d %s at (%d, %d, %d): teleport effect + sound requested%c", (int)f,
                   frame == 0 ? "vanishes" : "reappears (before the warp)", (int)at.x, (int)at.y, (int)at.z, 10);
        }
    }
    if (frame == 0) {
        BtlAnim_Play(chr, 0xF6, 0.1f);
        BtlChar_SetFxBit(chr, 0xC);
        BtlCharSnd_PlayCommon(chr, 0x20);
    } else if (frame < 8) {
        BtlAnim_Advance(chr, 0);
        if (frame >= 2) {
            BtlChar_SetFlag(chr, 0xB); /* (part 81: hidden from frame 2 on, as the high-speed vanish dodge, btl_act_a.c) */
        }
    } else if (frame == 8) {
        Vec4 a, e, d, p;
        f32 len;
        BtlCharApi_GetBasePos(Bt3TagTeam_GetRealObjId(ally), &a);
        BtlCharApi_GetBasePos(Bt3TagTeam_GetRealObjId(Bt3TagTeam_AssistEnemy(f) >= 0 ? Bt3TagTeam_AssistEnemy(f) : ally), &e);
        d.x = e.x - a.x;
        d.z = e.z - a.z;
        len = sqrtf(d.x * d.x + d.z * d.z);
        if (len < 1.0f) {
            d.x = 0.0f;
            d.z = 1.0f;
        } else {
            d.x /= len;
            d.z /= len;
        }
        /* (beside the teammate: 70 units to its side, 15 behind it, at its height; part 90: the other side when this one
           is outside the stage or has no floor, never below the floor) */
        sPortSpotSide[f] = 1;
        {   /* (part 135, 3v3 B2, user decision 1: every teammate may assist) a second assistant of the same fighter takes the
               side the first one did not; with one assistant (every 2 vs 2) side +1 as before */
            extern int Bt3TagTeam_AssistFrame(int a), Bt3TagTeam_AssistOf(int a);
            extern s32 BtlChar_GetCount(void);
            s32 g;
            for (g = 0; g < TT_FIGHTER_MAX && g < BtlChar_GetCount(); g++) {
                if (g != f && Bt3TagTeam_AssistOf(g) == ally &&
                    (Bt3TagTeam_AssistFrame(g) > 8 || (g < f && Bt3TagTeam_AssistFrame(g) >= 8))) { /* (placed before, or earlier this frame) */
                    sPortSpotSide[f] = -sPortSpotSide[g];
                    break;
                }
            }
        }
        BtlAct_PortSafeSpot(chr, &a, d.z, -d.x, 70.0f, d.x, d.z, 15.0f, a.y, &sPortSpotSide[f], &p);
        BtlChar_PortWarp(chr, &p);
        BtlAct_PortSpotCheck(chr, f, sPortSpotHow == 0 ? "reappears (its side)" : sPortSpotHow == 1 ? "reappears (the OTHER side)" : "reappears (neither side fits: pulled inside)", &p);
        BtlChar_SetFxBit(chr, 0xC);
        BtlCharSnd_PlayCommon(chr, 0x20); /* (part 81: the teleport sound again where it reappears, as the ISO) */
        /* (part 83, D7 / D11: it plays its OWN beam power as the technique does -- start motion, charge loop until
           the technique's effect raises 0xA7 (60 frames at most), fire, firing loop -- with the effect of that
           technique slot started as the technique starts it (BtlSuper_SetStartFx: fx bit 0x3C + slot). Its beam is
           then held at the clash point by eft_det_a.c EftDet_PortAssistBeams, and never hits nor clashes) */
        BtlAnim_Play(chr, BTL_PORT_ASSIST_ANIM(slot, 0), 0.0f);
        if (slot >= 2 && slot <= 4) {
            BtlChar_SetFxBit(chr, 0x3C + slot);
        }
        BtlChar_ClearFlag(chr, 0xA7);
    } else {
        s32 anim = BtlAnim_GetId(chr);
        if (anim == BTL_PORT_ASSIST_ANIM(slot, 0)) {
            BtlAnim_AdvanceThen(chr, BTL_PORT_ASSIST_ANIM(slot, 1), 0.0f, 0);
        } else if (anim == BTL_PORT_ASSIST_ANIM(slot, 1)) {
            BtlAnim_AdvanceLoop(chr, 0);
            if (BtlChar_TestFlag(chr, 0xA7) || frame > 8 + 60) {
                BtlAnim_Request(chr, BTL_PORT_ASSIST_ANIM(slot, 2), 0.0f);
            }
        } else if (anim == BTL_PORT_ASSIST_ANIM(slot, 2)) {
            BtlAnim_AdvanceThen(chr, BTL_PORT_ASSIST_ANIM(slot, 3), 0.0f, 0);
        } else {
            BtlAnim_AdvanceLoop(chr, 0);
        }
        BtlChar_SetFlag(chr, 0xD5); /* (the technique's per-frame firing flags, BtlSuper_SetFiringFlags) */
        BtlChar_SetFlag(chr, 0x127);
        if (frame >= 24 && BtlInput_IsCmdHeld(chr, 0x02000000 /* BTLC_DIR_P: input 51 */)) {
            BtlClash_PortAssistMash(f);
        } else if (frame >= 24) {
            /* (part 105) a CPU assistant with its AI on mashes too: its AI has no rule for the port's assist action and
               sent nothing, so it only shared the loss. (part 113, the user: "as the game's AI mashes in a normal
               struggle") the game's own struggle rule for CPUs (btl_ai_seq.c BtlAiStep_Unk14 kind 2): every frame, with
               the chance of its AI type and level (BtlAi_PortClashRate: the "ahead" or "behind" column by its side's
               score), its mash sequence moves one step on (4 steps); a press -- one count, as a player's press -- every
               second step. The simulation's random generator, as the AI's own roll. */
            extern s32 BtlCharApi_IsInputInjected(s32 objId);
            extern int Bt3Match_NoAi(int f);
            extern s32 BtlAi_PortClashRate(s32 f, s32 ahead);
            extern s32 Bt3TagTeam_AssistEnemy(s32 a);
            if (BtlCharApi_IsInputInjected(chr->objId) && !Bt3Match_NoAi(f) && f >= 0 && f < TT_FIGHTER_MAX) {
                s32 enemy = Bt3TagTeam_AssistEnemy(f), ally = Bt3TagTeam_AssistOf(f);
                extern s32 BtlCharApi_GetClashCountA(s32 objId);
                extern u32 Rand_Range(u32 n);
                extern int Bt3TagTeam_GetRealObjId(int f);
                s32 ahead = ally >= 0 && enemy >= 0 &&
                            BtlCharApi_GetClashCountA(Bt3TagTeam_GetRealObjId(ally)) > BtlCharApi_GetClashCountA(Bt3TagTeam_GetRealObjId(enemy));
                if ((s32)Rand_Range(100) < BtlAi_PortClashRate(f, ahead)) {
                    sPortCpuMashStep[f] = (sPortCpuMashStep[f] + 1) & 3;
                    BtlClash_PortAssistMash(f);
                }
            }
        }
    }
    if (frame >= 8) {
        /* (part 82: once beside its teammate, every frame the same as a fighter of the struggle gets from its own
           action, btl_act_f.c BtlAct_ClashStruggleHandler: its camera's shake (5.0), the controller vibration and the
           per-frame camera / screen flags 0xE6 and 0xD2, so its quadrant shakes and flashes as the two fighters' do) */
        extern void ChrCam_AddShake(BtlActChr *chr, f32 amount, f32 time);
        extern void BtlChar_Vibrate(BtlActChr *chr, f32 amount, f32 time);
        BtlMove_TurnYaw(chr, 2, 3.14159265f);
        BtlChar_SetFlag(chr, 0xBB);
        BtlChar_SetFlag(chr, 0x128);
        BtlChar_SetFxBit(chr, 0x10);
        ChrCam_AddShake(chr, 5.0f, 0.1f);
        BtlChar_SetFlag(chr, 0xE6);
        BtlChar_Vibrate(chr, 1.0f, 0.1f);
        BtlChar_SetFlag(chr, 0xD2);
    }
    BtlMove_Step(chr, 2, 5, 2, 0.0f, 100.0f * 1000.0f / 3600.0f * (1.0f / 30.0f));
    BtlMove_ApplyGravity(chr);
    if (frame >= 8) {
        /* (part 89, user's playtest: the assistant reappeared at its teammate's height, then fell to the floor under
           gravity while its teammate struggled in the air: its beam came from below. From the reappearance on it keeps
           the height of the teammate it assists, every frame (on the ground when the teammate is)) */
        Vec4 me, al, safe;
        BtlCharApi_GetBasePos(chr->objId, &me);
        BtlCharApi_GetBasePos(Bt3TagTeam_GetRealObjId(ally), &al);
        /* (part 90: kept inside the stage and above its floor too, every frame) */
        {
            s32 side = 1;
            BtlAct_PortSafeSpot(chr, &me, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, al.y, &side, &safe);
        }
        if (me.y != safe.y || me.x != safe.x || me.z != safe.z) {
            me = safe;
            me.w = 1.0f;
            BtlChar_PortWarp(chr, &me);
        }
        if (frame % 30 == 8 % 30) {
            BtlAct_PortSpotCheck(chr, f, "assisting", &me);
        }
        {   /* BT3_TRACE_ASSIST (testing): its height and the teammate's, every 30 frames */
            extern char *getenv(const char *);
            extern int printf(const char *, ...);
            if (frame % 30 == 8 % 30 && getenv("BT3_TRACE_ASSIST") != NULL) {
                printf("bt3: assist: fighter %d height %d, its teammate %d's %d, assist frame %d%c", (int)f, (int)me.y, (int)ally, (int)al.y,
                       (int)frame, 10);
            }
        }
    }
    BtlChar_SetFlag(chr, 0x42);
    BtlChar_SetFlag(chr, 0x43);
    BtlChar_SetFlag(chr, 0x44);
    BtlChar_SetFlag(chr, 0x45);
    BtlChar_SetFlag(chr, 0x46);
    BtlChar_SetFlag(chr, 0x134);
    Bt3TagTeam_AssistTick(f);
    BtlChar_SetStage(chr, 5);
    chr->holdAction = 0;
    BtlAct_UpdateGauges(chr);
    BtlAct_UpdateTimers(chr);
    return 1;
}

/*
 * Part 94, the ally revive (the user's design; the ISO's patches 181 / 189 / 195 as the model). A fighter whose teammate
 * (f ^ 2) lies knocked out revives it:
 *   - command: L2 + Down + Circle (L2 + Circle is skill 1, BTLC_CHARGE_GUARD; with Down held and the teammate knocked out
 *     the press belongs to the revive, never to skill 1). Taken where the game takes skill 1 (BtlDecide_Main with mask
 *     0x800000: neutral, moving, charging...; btl_act_h_b.c), free (BtlChar_IsFree) and outside a damage motion;
 *   - the reviver vanishes (the assist's kit: motion 0xF6, effect bit 0xC, sound 0x20; hidden and not hittable for
 *     BT3_REVIVE_TP_FRAMES frames), reappears beside the body (on the side it came from, its radius + the body's +
 *     BT3_REVIVE_GAP; a safe spot, part 90) facing it, and plays its TAUNT (action 0x43's motion 0x185 and voice 0x23,
 *     each character's own; nothing else of the action: its "taunted once" counter, which drives the game's automatic
 *     taunt, is not touched). It stays in action 0x43 and can be hit;
 *   - when the taunt ENDS: the reviver pays BT3_REVIVE_COST, the teammate gets health max / 2, 2 skill points and 3 ki
 *     bars (BtlMember_PortRevive) and gets up by itself (its lying action 0xD8 stands it up once it is alive and free).
 *     Anything that takes the reviver out of action 0x43 before (a hit, a throw, a technique on it, its knock-out, the
 *     end of the fight) cancels it: nothing is paid, nothing given;
 *   - refused (nothing spent, the reason on the player's quadrant for BT3_REVIVE_MSG_FRAMES frames): less than 4 skill
 *     points, a disintegrated body (action 0xEB: hidden, the game's "erased" knock-out), a body still falling, the
 *     reviver busy (a connected sequence, a clash, an assist). Not a revive at all (skill 1 as always): the option off,
 *     no teammate in the slot (2 vs 1 / 1 vs 2 / alone), the teammate alive;
 *   - a CPU (input injected) does not use the command (its skill 1 stays the game's): it revives once it could for
 *     BT3_REVIVE_CPU_DELAY decision frames in a row (the ISO's patch 181 rule).
 * Everything here is game state (src/battle statics), reset per fight (BtlAct_PortAssistReset).
 */
#include "bt3_newmech.h"
s32 BtlFuse_PortMerged(s32 f);                          /* (part 95, below) */
static const char *BtlFuse_Text(s32 f, s32 *warn);      /* (part 95, below) */
static s32 sRevTarget[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1}; /* the teammate fighter f is reviving, -1 none */
static s32 sRevFrame[TT_FIGHTER_MAX];                     /* frames since its revive started */
static s32 sRevStamp[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1};  /* the fight frame its revive was decided (the taunt must start that frame) */
static s32 sRevCpuRun[TT_FIGHTER_MAX], sRevCpuLast[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1};
static s32 sRevMsg[TT_FIGHTER_MAX], sRevMsgUntil[TT_FIGHTER_MAX];      /* a refused press: the reason, shown until that fight frame */
static s32 sRevMsgLeft[TT_FIGHTER_MAX];                   /* (the overlay's copy: frames it is still shown, counted by the fighter) */
static s32 sRevPrompt[TT_FIGHTER_MAX];                    /* 1 while fighter f (a player) can revive now (the HUD prompt) */
static s32 sRevStartX[TT_FIGHTER_MAX], sRevStartZ[TT_FIGHTER_MAX];     /* where it vanished (the side it reappears on) */
#define BTL_REV_OK 1
#define BTL_REV_POINTS 2
#define BTL_REV_GONE 3
#define BTL_REV_FALLING 4
#define BTL_REV_BUSY 5

static s32 BtlRevive_Trace(void) {
    extern char *getenv(const char *);
    static s32 on = -1;
    if (on < 0) {
        on = getenv("BT3_TRACE_REVIVE") != NULL;
    }
    return on;
}

static s32 BtlRevive_Me(BtlActChr *chr) {
    return *(s32 *)((u8 *)chr + 8);
}

/* (trace) a fighter's gauges as text */
static void BtlRevive_Gauges(s32 f, char *out) {
    extern void BtlMember_PortGauges(void *chr, s32 *out);
    extern int sprintf(char *s, const char *fmt, ...);
    s32 g[6];
    BtlMember_PortGauges(BtlChar_Get(f), g);
    sprintf(out, "health %d/%d, ki %d/%d (%d.%d bars), blast %d/%d (%d.%d points)", (int)g[0], (int)g[1], (int)g[2], (int)g[3],
            (int)(g[2] / 20000), (int)(g[2] % 20000 / 2000), (int)g[4], (int)g[5], (int)(g[4] / 100000), (int)(g[4] % 100000 / 10000));
}

/* (part 134) Which of the teammates mates[0..n) a revive is for: a knocked-out one not merged in a fusion; part 135 (user
   decision 2) the one knocked out FIRST (bt3_tagteam.c Bt3TagTeam_DeathKey: the order of the knock-outs, a random draw
   for two in the same frame), else the first in fighter order; -1 none. With 2 a side: the only teammate, as before. */
static s32 BtlRevive_PickBody(const s32 *mates, s32 n) {
    extern int Bt3TagTeam_DeathKey(int f);
    s32 k, best = -1, bestKey = 0, key;
    for (k = 0; k < n; k++) {
        if (BtlChar_IsDead(BtlChar_Get(mates[k])) && !BtlFuse_PortMerged(mates[k])) {
            key = Bt3TagTeam_DeathKey(mates[k]);
            if (best < 0 || (key > 0 && (bestKey == 0 || key < bestKey))) {
                best = mates[k];
                bestKey = key;
            }
        }
    }
    return best;
}

/* Whether fighter f's teammate is a revive matter: 0 not at all (skill 1 as always); else BTL_REV_OK or the reason it is
   refused. *target: the teammate. */
static s32 BtlRevive_Check(s32 f, s32 *target) {
    extern int Bt3TagTeam_Enabled(void), Bt3TagTeam_HasPair(int side), Bt3TagTeam_Absent(int f), Bt3TagTeam_SeqMask(int i);
    extern int Bt3TagTeam_AssistOf(int a), Bt3TagTeam_GetClash(int i), Bt3NewMech_ReviveOn(void);
    extern s32 BtlChar_GetCount(void);
    extern s32 BtlMember_HasBlast(void *chr, s32 amount);
    extern int Bt3TagTeam_Teammates(int f, int *out);
    BtlActChr *body;
    s32 t, k, mates[TT_FIGHTER_MAX], nm;

    *target = -1;
    if (!Bt3TagTeam_Enabled() || !Bt3NewMech_ReviveOn() || f < 0 || f >= TT_FIGHTER_MAX) {
        return 0;
    }
    if (!Bt3TagTeam_HasPair(Bt3TagTeam_Side(f)) /* (part 160) */ || Bt3TagTeam_Absent(f) || BtlChar_IsDead(BtlChar_Get(f))) {
        return 0;
    }
    /* (part 134, 3v3 B1) the teammate to revive: one knocked out (not merged in a fusion: part 95), chosen by
       BtlRevive_PickBody among f's teammates (with 2 a side the only one, f ^ 2) */
    nm = Bt3TagTeam_Teammates(f, mates);
    t = BtlRevive_PickBody(mates, nm);
    if (t < 0) {
        return 0;
    }
    body = BtlChar_Get(t);
    *target = t;
    if (body->act.current == 0xEB || BtlChar_TestFlag(body, 0xB)) {
        return BTL_REV_GONE;
    }
    if (body->act.current != 0xD8 || body->act.request != -1) {
        return BTL_REV_FALLING;
    }
    for (k = 0; k < TT_FIGHTER_MAX; k++) { /* (part 130) */
        if (k != f && sRevTarget[k] == t) {
            return BTL_REV_BUSY;
        }
    }
    if (sRevTarget[f] >= 0 || Bt3TagTeam_SeqMask(f) != 0 || Bt3TagTeam_AssistOf(f) >= 0 || Bt3TagTeam_GetClash(f) >= 0) {
        return BTL_REV_BUSY;
    }
    if (!BtlMember_HasBlast(BtlChar_Get(f), BT3_REVIVE_COST)) {
        return BTL_REV_POINTS;
    }
    return BTL_REV_OK;
}

/* Called by BtlDecide_Main (btl_act_h_b.c) where skill 1 could be taken (mask 0x800000), before it is: 0 not ours (the
   skill check runs as always); 1 the revive was decided (its taunt queued: the decision is taken); 2 the press was ours
   but refused (no skill 1 from it, the decision goes on). */
s32 BtlRevive_PortTry(BtlActChr *chr) {
    extern s32 BtlCharApi_IsInputInjected(s32 objId);
    extern s32 BtlInput_IsCmdHeld(BtlActChr *chr, u32 mask);
    extern s32 BtlChar_GetFrame(void);
    extern int printf(const char *, ...);
    s32 f = BtlRevive_Me(chr), t, why, now = BtlChar_GetFrame(), free;

    if (f < 0 || f >= TT_FIGHTER_MAX) {
        return 0;
    }
    why = BtlRevive_Check(f, &t);
    if (why == 0) {
        return 0;
    }
    free = BtlChar_IsFree(chr) && !(BtlAnim_GetFlags(BtlAnim_GetId(chr)) & 0x10) &&
           !(chr->act.current >= 0xBD && chr->act.current <= 0xCC);
    if (BtlCharApi_IsInputInjected(chr->objId)) { /* (a CPU: the simple rule) */
        /* (part 100) only a CPU whose AI runs decides; one with its AI off (BT3_MATCH_AI=0 / ":noai") never revives
           by itself. BT3_TEST_REVIVE_CPU=<fighter> (TESTING ONLY): that CPU revives by the rule all the same. */
        extern int Bt3Match_NoAi(int f);
        extern char *getenv(const char *);
        extern int atoi(const char *s);
        if (Bt3Match_NoAi(f) && !(getenv("BT3_TEST_REVIVE_CPU") != NULL && atoi(getenv("BT3_TEST_REVIVE_CPU")) == f)) {
            return 0;
        }
        /* (the decision frames it could revive in are counted since its teammate went down, not only in a row: a CPU
           that fights is in a decision with skill 1 allowed only now and then; headless test, part 94: in a row it
           never got there in 2000 frames of a real fight, and spent its points on its own skills meanwhile) */
        if (why == BTL_REV_POINTS || why == BTL_REV_GONE) {
            sRevCpuRun[f] = 0;
            return 0;
        }
        if (why != BTL_REV_OK || !free) {
            return 0;
        }
        if (sRevCpuLast[f] != now) {
            sRevCpuRun[f]++;
            sRevCpuLast[f] = now;
        }
        if (sRevCpuRun[f] < BT3_REVIVE_CPU_DELAY) {
            return 0;
        }
        sRevCpuRun[f] = 0;
    } else {
        if (!BtlInput_IsCmdHeld(chr, 0x4000 /* BTLC_CHARGE_GUARD: L2 + Circle */) || !BtlInput_IsHeld(chr, 0x20 /* BTLB_DOWN */)) {
            return 0;
        }
        if (why != BTL_REV_OK || !free) {
            if (why == BTL_REV_OK) {
                return 2; /* (not free: as skill 1 would not be taken either; nothing to say) */
            }
            if (sRevMsgUntil[f] < now || sRevMsg[f] != why) {
                if (BtlRevive_Trace()) {
                    char g[160];
                    BtlRevive_Gauges(f, g);
                    printf("bt3: revive: fighter %d L2+Down+Circle REFUSED (%s), nothing spent; reviver %s, fight frame %d%c", (int)f,
                           why == BTL_REV_POINTS ? "less than 4 skill points" : why == BTL_REV_GONE ? "the body was disintegrated"
                           : why == BTL_REV_FALLING ? "the body is not down yet" : "busy",
                           g, (int)now, 10);
                }
            }
            sRevMsg[f] = why;
            sRevMsgUntil[f] = now + BT3_REVIVE_MSG_FRAMES;
            sRevMsgLeft[f] = BT3_REVIVE_MSG_FRAMES;
            return 2;
        }
    }
    sRevStamp[f] = now;
    BtlAct_SetQueue(chr, 0, 0x43);
    if (BtlRevive_Trace()) {
        printf("bt3: revive: fighter %d (%s) decides to revive fighter %d, from action 0x%X, fight frame %d%c", (int)f,
               BtlCharApi_IsInputInjected(chr->objId) ? "CPU" : "player", (int)t, (int)chr->act.current, (int)now, 10);
    }
    return 1;
}

/* Action 0x43's enter for a revive (BtlAct_Update): 1 when it is one (the vanish started), 0 a plain taunt. */
static s32 BtlRevive_Enter(BtlActChr *chr) {
    extern s32 BtlChar_GetFrame(void);
    extern void BtlCharApi_GetBasePos(s32 objId, Vec4 *out);
    extern int printf(const char *, ...);
    s32 f = BtlRevive_Me(chr), t, now = BtlChar_GetFrame();
    Vec4 at;

    if (f < 0 || f >= TT_FIGHTER_MAX || sRevStamp[f] != now) {
        if (f >= 0 && f < TT_FIGHTER_MAX) {
            sRevStamp[f] = -1;
        }
        return 0;
    }
    sRevStamp[f] = -1;
    if (BtlRevive_Check(f, &t) != BTL_REV_OK) {
        return 0;
    }
    sRevTarget[f] = t;
    sRevFrame[f] = 0;
    BtlCharApi_GetBasePos(chr->objId, &at);
    sRevStartX[f] = (s32)at.x;
    sRevStartZ[f] = (s32)at.z;
    BtlAnim_Play(chr, 0xF6, 0.1f);
    BtlChar_SetFxBit(chr, 0xC);
    BtlCharSnd_PlayCommon(chr, 0x20);
    if (BtlRevive_Trace()) {
        char g[160];
        BtlRevive_Gauges(f, g);
        printf("bt3: revive: fighter %d TELEPORT starts at (%d, %d, %d) to fighter %d's body; reviver %s, fight frame %d%c", (int)f,
               (int)at.x, (int)at.y, (int)at.z, (int)t, g, (int)now, 10);
    }
    return 1;
}

static void BtlRevive_Clear(s32 f) {
    sRevTarget[f] = -1;
    sRevFrame[f] = 0;
}

/* Action 0x43 left (BtlAct_Update) while a revive runs: cancelled, nothing paid. */
static void BtlRevive_Leave(BtlActChr *chr, s32 next) {
    extern s32 BtlChar_GetFrame(void);
    extern int printf(const char *, ...);
    s32 f = BtlRevive_Me(chr);
    if (f < 0 || f >= TT_FIGHTER_MAX || sRevTarget[f] < 0) {
        return;
    }
    if (BtlRevive_Trace()) {
        char g[160];
        BtlRevive_Gauges(f, g);
        printf("bt3: revive: fighter %d CANCELLED at revive frame %d (the reviver left the taunt for action 0x%X%s): nothing spent, fighter %d stays down; reviver %s, fight frame %d%c",
               (int)f, (int)sRevFrame[f], (int)next, BtlChar_IsDead(chr) ? ", knocked out" : "", (int)sRevTarget[f], g,
               (int)BtlChar_GetFrame(), 10);
    }
    BtlRevive_Clear(f);
}

/* Action 0x43's run for a revive (BtlAct_Update). */
static void BtlRevive_Run(BtlActChr *chr) {
    extern s32 BtlChar_GetFrame(void);
    extern void BtlCharApi_GetBasePos(s32 objId, Vec4 *out);
    extern int Bt3TagTeam_GetRealObjId(int f);
    extern f32 BtlCharApi_GetRadius(s32 objId);
    extern void BtlChar_PortWarp(void *c, Vec4 *pos);
    extern void BtlOpp_PortFacePoint(void *chr, f32 x, f32 z);
    extern s32 BtlMember_HasBlast(void *chr, s32 amount);
    extern void BtlMember_SubBlast(void *chr, s32 amount);
    extern void BtlMember_PortRevive(void *chr, s32 div, s32 ki, s32 blast);
    extern s32 BtlSeq_PortEnded(void);
    extern void BtlMove_Step(BtlActChr *chr, s32 yawMode, s32 pitchMode, s32 dirMode, f32 speed, f32 accel);
    extern int printf(const char *, ...);
    extern char *getenv(const char *);
    extern int atoi(const char *s);
    s32 f = BtlRevive_Me(chr), t = sRevTarget[f], frame = sRevFrame[f]++, why, tt;
    BtlActChr *body = BtlChar_Get(t);
    s32 tpf = BT3_REVIVE_TP_FRAMES;

    if (frame < tpf) {
        if (frame > 0) {
            BtlAnim_Advance(chr, 0);
        }
        if (frame >= 2) {
            BtlChar_SetFlag(chr, 0xB); /* (hidden, as the assist's vanish) */
        }
        BtlChar_SetFlag(chr, 0x42); /* (not hittable while it vanishes, as the assist's vanish) */
        BtlChar_SetFlag(chr, 0x43);
        BtlChar_SetFlag(chr, 0x44);
        BtlChar_SetFlag(chr, 0x45);
        BtlMove_Step(chr, 6, 5, 2, 0.0f, 100.0f * 1000.0f / 3600.0f * (1.0f / 30.0f));
        BtlMove_ApplyGravity(chr);
        return;
    }
    if (frame == tpf) {
        Vec4 b, p;
        f32 dx, dz, len, dist;
        s32 side = 1;
        BtlCharApi_GetBasePos(Bt3TagTeam_GetRealObjId(t), &b);
        dx = (f32)sRevStartX[f] - b.x;
        dz = (f32)sRevStartZ[f] - b.z;
        len = sqrtf(dx * dx + dz * dz);
        if (len < 1.0f) {
            dx = 0.0f;
            dz = 1.0f;
        } else {
            dx /= len;
            dz /= len;
        }
        dist = BtlCharApi_GetRadius(Bt3TagTeam_GetRealObjId(t)) + BtlCharApi_GetRadius(chr->objId) + (f32)BT3_REVIVE_GAP;
        if (getenv("BT3_TEST_REVIVE_GAP") != NULL) { /* (testing: another distance from the body) */
            dist = (f32)atoi(getenv("BT3_TEST_REVIVE_GAP"));
        }
        BtlAct_PortSafeSpot(chr, &b, dx, dz, dist, 0.0f, 0.0f, 0.0f, b.y, &side, &p);
        BtlChar_PortWarp(chr, &p);
        BtlOpp_PortFacePoint(chr, b.x, b.z);
        BtlAct_PortSpotCheck(chr, f, "revive: arrives", &p);
        BtlChar_SetFxBit(chr, 0xC);
        BtlCharSnd_PlayCommon(chr, 0x20);
        BtlAnim_Play(chr, 0x185, 0.0f); /* (the taunt: each character's own) */
        BtlChar_PlayVoice(chr, 0x23);
        if (BtlRevive_Trace()) {
            printf("bt3: revive: fighter %d ARRIVES at (%d, %d, %d) beside fighter %d's body at (%d, %d, %d) (%d units, %s), facing it; TAUNT starts (motion 0x185), fight frame %d%c",
                   (int)f, (int)p.x, (int)p.y, (int)p.z, (int)t, (int)b.x, (int)b.y, (int)b.z, (int)dist,
                   side > 0 ? "the side it came from" : "the other side", (int)BtlChar_GetFrame(), 10);
        }
    } else {
        s32 done = BtlAnim_Advance(chr, 0);
        {   /* BT3_TEST_REVIVE_HIT=<n> (testing): the reviver is hit at revive frame n (a stagger, 1000 damage);
               BT3_TEST_REVIVE_KO=<n>: knocked out then (its team's last fighter standing: the fight ends) */
            extern s32 BtlMember_Damage(void *chr, s32 damage, s32 flags);
            if (getenv("BT3_TEST_REVIVE_HIT") != NULL && frame == atoi(getenv("BT3_TEST_REVIVE_HIT"))) {
                BtlMember_Damage(chr, 1000, 0x1C3);
                if (BtlAct_QueueReaction(chr, 5)) {
                    BtlAct_Request(chr, BtlAct_GetQueued_(chr));
                }
                if (BtlRevive_Trace()) {
                    printf("bt3: revive: TEST fighter %d hit during its taunt (revive frame %d)%c", (int)f, (int)frame, 10);
                }
                return;
            }
            if (getenv("BT3_TEST_REVIVE_KO") != NULL && frame == atoi(getenv("BT3_TEST_REVIVE_KO"))) {
                BtlMember_Damage(chr, 1000000, 0x1C3);
                if (BtlAct_QueueReaction(chr, 5)) {
                    BtlAct_Request(chr, BtlAct_GetQueued_(chr));
                }
                if (BtlRevive_Trace()) {
                    printf("bt3: revive: TEST fighter %d knocked out during its taunt (revive frame %d)%c", (int)f, (int)frame, 10);
                }
                return;
            }
        }
        if (done) {
            sRevTarget[f] = -1; /* (BtlRevive_Check: not "busy" with its own revive) */
            why = BtlRevive_Check(f, &tt);
            if (why == BTL_REV_OK && tt == t && BtlChar_TestFlag(chr, 3) && !BtlSeq_PortEnded()) {
                char g0[160], g1[160], g2[160];
                BtlRevive_Gauges(f, g0);
                BtlRevive_Gauges(t, g1);
                BtlMember_SubBlast(chr, BT3_REVIVE_COST);
                BtlMember_PortRevive(body, BT3_REVIVE_HEALTH_DIV, BT3_REVIVE_GRANT_KI, BT3_REVIVE_GRANT_BLAST);
                Bt3MatchStats_Revive(f, t); /* (part 291: the revive done, the reviver's; reads only) */
                if (BtlRevive_Trace()) {
                    BtlRevive_Gauges(t, g2);
                    printf("bt3: revive: fighter %d's TAUNT ENDED at revive frame %d: fighter %d REVIVED; reviver before %s; revived before %s%c",
                           (int)f, (int)frame, (int)t, g0, g1, 10);
                    BtlRevive_Gauges(f, g0);
                    printf("bt3: revive: after: reviver %s; revived %s; fight frame %d%c", g0, g2, (int)BtlChar_GetFrame(), 10);
                    {
                        extern int Bt3TagTeam_GetOpponent(int fighterIndex), Bt3TagTeam_IsTeamOut(int team);
                        printf("bt3: revive: opponents now 0->%d 1->%d 2->%d 3->%d; team %d out %d%c", Bt3TagTeam_GetOpponent(0),
                               Bt3TagTeam_GetOpponent(1), Bt3TagTeam_GetOpponent(2), Bt3TagTeam_GetOpponent(3), (int)Bt3TagTeam_Team(t),
                               Bt3TagTeam_IsTeamOut(Bt3TagTeam_Team(t)), 10); /* (part 160) */
                    }
                }
            } else if (BtlRevive_Trace()) {
                printf("bt3: revive: fighter %d's taunt ended but the revive no longer holds (check %d, fight state %d, fight over %d): nothing spent%c",
                       (int)f, (int)why, (int)BtlChar_TestFlag(chr, 3), (int)BtlSeq_PortEnded(), 10);
            }
            BtlRevive_Clear(f);
            BtlAct_Request(chr, 0xB);
            return;
        }
    }
    BtlMove_Step(chr, 6, 5, 2, 0.0f, 100.0f * 1000.0f / 3600.0f * (1.0f / 30.0f));
    BtlMove_ApplyGravity(chr);
    if (BtlChar_TestFlag(chr, 0x11)) {
        BtlChar_SetHeldFlag(chr, 0xE);
    }
    if (BtlRevive_Trace() && frame % 15 == 0) { /* (its facing: the model's, the heading's and the way to the body, degrees) */
        Vec4 b;
        BtlActPose *pose = BtlChar_GetPos(chr);
        BtlCharApi_GetBasePos(Bt3TagTeam_GetRealObjId(t), &b);
        printf("bt3: revive: fighter %d revive frame %d: model yaw %d, heading %d, to the body %d (degrees), motion 0x%X%c", (int)f,
               (int)frame, (int)(pose->rot.y * 57.3f), (int)(pose->facing * 57.3f),
               (int)(atan2f(b.x - pose->pos.x, b.z - pose->pos.z) * 57.3f), (int)BtlAnim_GetId(chr), 10);
    }
    /* (the body must still be there: revived by nobody else, not taken away) */
    if (!BtlChar_IsDead(body) || body->act.current != 0xD8) {
        if (BtlRevive_Trace()) {
            printf("bt3: revive: fighter %d stops: fighter %d's body is no longer down (action 0x%X): nothing spent%c", (int)f, (int)t,
                   (int)body->act.current, 10);
        }
        BtlRevive_Clear(f);
        BtlAct_Request(chr, 0xB);
    }
}

/* Per frame, before a fighter's action (BtlAct_Update): the player's prompt. */
static void BtlRevive_Frame(BtlActChr *chr) {
    extern s32 BtlCharApi_IsInputInjected(s32 objId);
    s32 f = BtlRevive_Me(chr), t;
    if (f < 0 || f >= TT_FIGHTER_MAX) {
        return;
    }
    sRevPrompt[f] = sRevTarget[f] < 0 && BtlChar_TestFlag(chr, 3) && !BtlCharApi_IsInputInjected(chr->objId) &&
                    BtlRevive_Check(f, &t) == BTL_REV_OK;
    if (sRevMsgLeft[f] > 0) {
        sRevMsgLeft[f]--;
    }
    if (BtlRevive_Trace()) { /* (every 60 frames while its teammate is down: why it can or cannot revive) */
        extern s32 BtlChar_GetFrame(void);
        extern int printf(const char *, ...);
        s32 why = BtlRevive_Check(f, &t);
        if (why != 0 && BtlChar_GetFrame() % 60 == 0) {
            char g[160];
            BtlRevive_Gauges(f, g);
            printf("bt3: revive: fighter %d (%s) teammate %d down: check %d, action 0x%X, free %d, CPU run %d; %s, fight frame %d%c", (int)f,
                   BtlCharApi_IsInputInjected(chr->objId) ? "CPU" : "player", (int)t, (int)why, (int)chr->act.current,
                   (int)BtlChar_IsFree(chr), (int)sRevCpuRun[f], g, (int)BtlChar_GetFrame(), 10);
        }
    }
}

/* (the overlay, gs/ui.cpp through bt3_tagteam.c) the text to show in fighter f's quadrant, NULL none; *warn 1 for a refusal. */
const char *BtlRevive_PortText(s32 f, s32 *warn) {
    *warn = 0;
    if (f < 0 || f >= TT_FIGHTER_MAX) { /* (only this file's statics: the overlay asks at any time, in a fight or not) */
        return NULL;
    }
    {   /* (part 95) the fusion's texts first */
        const char *fuse = BtlFuse_Text(f, warn);
        if (fuse != NULL) {
            return fuse;
        }
    }
    if (sRevMsgLeft[f] > 0 && sRevMsg[f] > BTL_REV_OK) {
        *warn = 1;
        switch (sRevMsg[f]) {
            case BTL_REV_POINTS:
                return "REVIVE: 4 SKILL POINTS NEEDED";
            case BTL_REV_GONE:
                return "REVIVE: THE BODY WAS DISINTEGRATED";
            case BTL_REV_FALLING:
                return "REVIVE: NOT DOWN YET";
            default:
                return "REVIVE: NOT NOW";
        }
    }
    if (sRevPrompt[f]) {
        return "L2 + DOWN + CIRCLE  REVIVE";
    }
    {   /* (part 274, testing) BT3_TEST_REVIVE_PROMPT=<fighter>: that fighter's prompt shown all the time (its placement on
           the screen checked with captures); reads only, writes nothing of the fight */
        extern char *getenv(const char *);
        extern int atoi(const char *);
        extern s32 BtlChar_GetFrame(void);
        if (getenv("BT3_TEST_REVIVE_PROMPT") != NULL && atoi(getenv("BT3_TEST_REVIVE_PROMPT")) == f && gBtlChars != NULL &&
            BtlChar_GetFrame() > 60) { /* (in a fight only: the overlay asks between fights too) */
            return "L2 + DOWN + CIRCLE  REVIVE";
        }
    }
    return NULL;
}

/* 1 while fighter f revives its teammate (other code: a reviver is busy). */
s32 BtlRevive_PortActive(s32 f) {
    return f >= 0 && f < TT_FIGHTER_MAX && sRevTarget[f] >= 0;
}

static void BtlRevive_Reset(void) {
    s32 f;
    for (f = 0; f < TT_FIGHTER_MAX; f++) { /* (part 130: 4 / 5 too) */
        sRevTarget[f] = -1;
        sRevFrame[f] = 0;
        sRevStamp[f] = -1;
        sRevCpuRun[f] = 0;
        sRevCpuLast[f] = -1;
        sRevMsg[f] = 0;
        sRevMsgUntil[f] = 0;
        sRevMsgLeft[f] = 0;
        sRevPrompt[f] = 0;
    }
}

/*
 * Parts 95 / 96, the teammate fusion (the user's design; MATCH_SETUP_MODES.md "Teammate fusion (parts 95 / 96)").
 *   - only a pair the game fuses (the fighter's own fusion table, the rows of the skill list's Transformation page:
 *     "Fusion [Gotenks]" ...): for any other pair nothing at all -- no command, no AI, no prompt;
 *   - ask: the game's command of the row, HOLD R3 + Left / Up / Right (row 0 / 1 / 2; inputs 104..106,
 *     BtlAct_CheckFusionInput), with the row allowed as the game allows it (btl_act_j.c BtlAct_PortFusionRow: the row
 *     exists, the teammate's character is one of its partners, its blast cost, the transformation refusals). The
 *     request goes to the teammate (whoever asks first controls the fusion); its own quadrant shows the game's command
 *     row (hud_a.c: the same icons as the skill list: the yellow arrow, "+", R3 being pressed) and it accepts with THE
 *     SAME command (same direction + R3 held) within BT3_FUSION_ASK_FRAMES; a CPU teammate accepts by itself after
 *     BT3_FUSION_CPU_ACCEPT frames when it is free;
 *   - the fusion: the game's own fusion action (0xF1 the dance / 0xF2 Potara: the teammate's model as the extra object
 *     doing its half, everybody stopped, full screen: the Tag Team rule for 0xEC..0xF8) into the row's character; the
 *     teammate fighter vanishes ("merged": hidden in action 0xEB with no health: nothing targets, hits or counts it, its
 *     quadrant watches the fused fighter); the row's blast cost is paid by the game's action;
 *   - fused: health = the two fighters' initial health summed (full; kept through a transformation of the fused
 *     fighter: the game's health ratio over the summed maximum), ki full, the lone fighter's armour and buffs raised
 *     further (Bt3TagTeam_BuffRank + BtlFuse_PortRank), fast ki (BT3_FUSION_KI_PER_FRAME every frame, and charging
 *     ranks); lasts BT3_FUSION_FRAMES fight frames (1 minute);
 *   - defusion: once it is free after the minute, the change back to the initiator's own character (action 0xEC) under
 *     the game's torn-clothes white flash on the whole screen (eft_q.c EftFlash_PortStartAll), held until the model
 *     swap and released then; both fighters stand with their full initial health, the teammate beside the initiator;
 *     then both keep the debuff ranks (BT3_FUSION_DEBUFF_*) until the match ends;
 *   - once per team and fight ("fight again" resets it); never while either fighter is in a sequence, a clash, an assist,
 *     a revive, a model change, or knocked out; a CPU asks when its team is losing (BtlFuse_CpuWants).
 * Game state (src/battle statics), reset per fight (BtlAct_PortAssistReset).
 */
#define BTL_FUSE_NONE 0
#define BTL_FUSE_ASKING 1
#define BTL_FUSE_CHANGING 2
#define BTL_FUSE_FUSED 3
#define BTL_FUSE_UNCHANGING 4
static s32 sFuseState[TT_FIGHTER_MAX], sFusePartner[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1}, sFuseLeft[TT_FIGHTER_MAX], sFuseSeen[TT_FIGHTER_MAX], sFuseRow[TT_FIGHTER_MAX], sFuseAction[TT_FIGHTER_MAX];
static s32 sFuseUsed[2], sFuseMerged[TT_FIGHTER_MAX], sFuseDebuff[TT_FIGHTER_MAX], sFuseInitMax[TT_FIGHTER_MAX], sFuseChara[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1}; /* (part 130: 6) */
static s32 sFuseSum[TT_FIGHTER_MAX];         /* the fused fighter's summed health maximum (kept through its transformations) */
static s32 sFuseOrig[TT_FIGHTER_MAX][3];     /* the initiator's character, costume, variant before (to change back) */
static s32 sFuseSwapped[TT_FIGHTER_MAX];     /* defusion: the model is back (the flash released) */
static s32 sFuseAccepted[TT_FIGHTER_MAX];    /* frames the partner's command row plays the game's "accepted" animation */
static s32 sFuseMsg[TT_FIGHTER_MAX], sFuseMsgLeft[TT_FIGHTER_MAX];
/* (part 104, the user: at the defusion each fighter is back as it was when the fusion was accepted) the photo taken at
   BtlFuse_Start, per fighter (the initiator and its teammate): health, its maximum, ki, blast stock, and the row's blast
   cost the initiator's action pays (0 for the teammate); sFuseSnapOn[f] 1 while it holds a photo. */
static s32 sFuseSnap[TT_FIGHTER_MAX][5], sFuseSnapOn[TT_FIGHTER_MAX];
#define BTL_FUSE_MSG_USED 1
#define BTL_FUSE_MSG_PARTNER 2
#define BTL_FUSE_MSG_BUSY 3
#define BTL_FUSE_MSG_NOANSWER 4
#define BTL_FUSE_MSG_ROW 5

static s32 BtlFuse_Trace(void) {
    extern char *getenv(const char *);
    static s32 on = -1;
    if (on < 0) {
        on = getenv("BT3_TRACE_FUSION") != NULL;
    }
    return on;
}

s32 BtlFuse_PortMerged(s32 f) {
    return f >= 0 && f < TT_FIGHTER_MAX && sFuseMerged[f];
}
/* (btl_char_mgr.c BtlChar_OnModelLoaded) 1 while fighter f's fusion action runs: no reserve-member merge */
s32 BtlFuse_PortChanging(s32 f) {
    return f >= 0 && f < TT_FIGHTER_MAX && sFuseState[f] == BTL_FUSE_CHANGING;
}
/* (part S1, battle_load.c: the partner object of the dance wears its teammate's skin) while fighter f's fusion action runs,
   the teammate whose model plays its half of the dance; -1 otherwise. Reading only. */
s32 BtlFuse_PortPartnerOf(s32 f) {
    return f >= 0 && f < TT_FIGHTER_MAX && sFuseState[f] == BTL_FUSE_CHANGING ? sFusePartner[f] : -1;
}
/* (part 103, bt3_tagteam.c: a CPU does not change its target meanwhile) 1 while fighter f's team fusion is asked, danced or
   undone (f or its teammate in ASKING / CHANGING / UNCHANGING). */
s32 BtlFuse_PortBusy(s32 f) {
    extern int Bt3TagTeam_Teammates(int f, int *out);
    s32 n, k, mates[TT_FIGHTER_MAX], nm;
    if (f < 0 || f >= TT_FIGHTER_MAX) {
        return 0;
    }
    nm = Bt3TagTeam_Teammates(f, mates); /* (part 134: f and every teammate; with 2 a side f and f ^ 2) */
    for (n = 0; n <= nm; n++) {
        k = n == 0 ? f : mates[n - 1];
        if (sFuseState[k] == BTL_FUSE_ASKING || sFuseState[k] == BTL_FUSE_CHANGING || sFuseState[k] == BTL_FUSE_UNCHANGING) {
            return 1;
        }
    }
    return 0;
}

/* Rank bonus of fighter f for kind (as Bt3TagTeam_BuffRank: 0 melee damage, 1 defence, 2 speed, 3 beam supers, 4 ki
   charge), from the fusion: fused, on top of the armour's ranks; after it, the debuff. */
int BtlFuse_PortRank(int f, int kind) {
    static const int kFused[5] = {BT3_FUSION_RANK_MELEE, BT3_FUSION_RANK_DEFENCE, BT3_FUSION_RANK_SPEED, BT3_FUSION_RANK_BEAM,
                                  BT3_FUSION_RANK_KI};
    static const int kDebuff[5] = {BT3_FUSION_DEBUFF_MELEE, BT3_FUSION_DEBUFF_DEFENCE, 0, BT3_FUSION_DEBUFF_BEAM, 0};
    if (f < 0 || f >= TT_FIGHTER_MAX || kind < 0 || kind > 4) {
        return 0;
    }
    if (sFuseState[f] == BTL_FUSE_FUSED) {
        extern int Bt3NewMech_FusionBuffs(void);
        return Bt3NewMech_FusionBuffs() ? kFused[kind] : 0; /* (part 108: "Buffs off") */
    }
    return sFuseDebuff[f] ? kDebuff[kind] : 0;
}

/* (part 97, hud_a.c Hud_PortDrawFusionTimer) frames of fusion left for fighter f while fused, -1 otherwise. Reads
   this file's statics only (the HUD asks it at any time). */
s32 BtlFuse_PortTimer(s32 f) {
    extern int Bt3NewMech_FusionFrames(void);
    if (Bt3NewMech_FusionFrames() == 0) {
        return -1; /* (part 108: no limit, no countdown) */
    }
    return f >= 0 && f < TT_FIGHTER_MAX && sFuseState[f] == BTL_FUSE_FUSED ? sFuseLeft[f] : -1;
}

/* (hud_a.c, the partner's quadrant) the row a teammate asks fighter f to answer (0 Left, 1 Up, 2 Right), -1 none;
   *accepted: 1 for the frames the game's "accepted" animation plays. */
s32 BtlFuse_PortPrompt(s32 f, s32 *accepted) {
    s32 k;
    *accepted = f >= 0 && f < TT_FIGHTER_MAX && sFuseAccepted[f] > 0;
    for (k = 0; k < TT_FIGHTER_MAX && f >= 0 && f < TT_FIGHTER_MAX; k++) { /* (part 134: 6) */
        if (sFuseState[k] == BTL_FUSE_ASKING && sFusePartner[k] == f) {
            return sFuseRow[k];
        }
    }
    return -1;
}

static void BtlFuse_Say(s32 f, s32 msg) {
    if (f >= 0 && f < TT_FIGHTER_MAX) {
        sFuseMsg[f] = msg;
        sFuseMsgLeft[f] = BT3_REVIVE_MSG_FRAMES;
    }
}

/* Why fighter f cannot take part in a fusion now (0: it can): knocked out / absent / merged, or busy. */
static s32 BtlFuse_Unfit(s32 f) {
    extern int Bt3TagTeam_SeqMask(int i), Bt3TagTeam_AssistOf(int a), Bt3TagTeam_GetClash(int i), Bt3TagTeam_Absent(int f);
    extern s32 BtlAct_PortChangeBusyOf(void *chr);
    BtlActChr *c = BtlChar_Get(f);
    if (Bt3TagTeam_Absent(f) || BtlChar_IsDead(c) || sFuseMerged[f]) {
        return BTL_FUSE_MSG_PARTNER;
    }
    if (Bt3TagTeam_SeqMask(f) != 0 || Bt3TagTeam_AssistOf(f) >= 0 || Bt3TagTeam_GetClash(f) >= 0 || BtlRevive_PortActive(f) ||
        BtlAct_PortChangeBusyOf(c) || (c->act.current >= 0xEC && c->act.current <= 0xF8)) {
        return BTL_FUSE_MSG_BUSY;
    }
    return 0;
}

/* (part 134, 3v3 B1) The teammate fighter f would fuse with: row 0..2 -> the first teammate (fighter order) whose current
   character is one of that row's partners; row -1 -> the first teammate the game fuses f with on any row; -1 none (Tag
   Team / the option off, no such teammate). With 2 a side: f ^ 2 when the pair fuses, as before. */
static s32 BtlFuse_Mate(s32 f, s32 row) {
    extern int Bt3TagTeam_Enabled(void), Bt3TagTeam_HasPair(int side), Bt3NewMech_FusionOn(void);
    extern int Bt3TagTeam_Teammates(int f, int *out);
    extern void BtlAct_PortFormNow(void *chr, s32 *out);
    extern s32 BtlAct_PortPairFuses(void *chr, s32 partnerChara);
    extern s32 BtlAct_PortRowHasPartner(void *chr, s32 index, s32 partnerChara);
    s32 mates[TT_FIGHTER_MAX], nm, k, pf[3];
    if (!Bt3TagTeam_Enabled() || !Bt3NewMech_FusionOn() || f < 0 || f >= TT_FIGHTER_MAX || !Bt3TagTeam_HasPair(Bt3TagTeam_Side(f)) /* (part 160) */) {
        return -1;
    }
    /* (part 137) the part-135 switch-off of fusion in a 3 vs 3 is gone: the crash after a 3 vs 3 fusion was the object
       table (12) filled by six fighters plus a 7-model rush technique, not the fusion (btl_obj.c BtlObj_PortInitExtra). */
    nm =Bt3TagTeam_Teammates(f, mates);
    {   /* (part 140, D1: the human's fusion with two teammates) when two teammates fit (a team holding two forms of one
           character), the first one FREE to fuse now (BtlFuse_Unfit 0: standing, not merged, not busy) is the one asked,
           so a knocked-out or busy first teammate does not refuse a fusion the other could make; none free: the first
           that fits, for the refusal as before. With 2 a side (one teammate) nothing changes. */
        s32 pass, first = -1;
        for (pass = 0; pass < 2; pass++) {
            for (k = 0; k < nm; k++) {
                BtlAct_PortFormNow(BtlChar_Get(mates[k]), pf);
                if (row < 0 ? BtlAct_PortPairFuses(BtlChar_Get(f), pf[0]) : BtlAct_PortRowHasPartner(BtlChar_Get(f), row, pf[0])) {
                    if (nm < 2 || pass == 1 || BtlFuse_Unfit(mates[k]) == 0) {
                        return mates[k];
                    }
                    if (first < 0) {
                        first = mates[k];
                    }
                }
            }
            if (first < 0) {
                break; /* (no teammate fits: none) */
            }
        }
    }
    return -1;
}

/* 1 when fighter f and a teammate are a pair the game fuses (any row of f's table) and Tag Team / the option allow it. */
static s32 BtlFuse_PairFuses(s32 f) {
    return BtlFuse_Mate(f, -1) >= 0;
}

/* (part 134) the teammate of f asking f for a fusion now, -1 none; and whether any teammate's fusion is in progress. */
static s32 BtlFuse_AskerOf(s32 f) {
    extern int Bt3TagTeam_Teammates(int f, int *out);
    s32 mates[TT_FIGHTER_MAX], nm = Bt3TagTeam_Teammates(f, mates), k;
    for (k = 0; k < nm; k++) {
        if (sFuseState[mates[k]] == BTL_FUSE_ASKING && sFusePartner[mates[k]] == f) {
            return mates[k];
        }
    }
    return -1;
}
static s32 BtlFuse_MateBusy(s32 f) {
    extern int Bt3TagTeam_Teammates(int f, int *out);
    s32 mates[TT_FIGHTER_MAX], nm = Bt3TagTeam_Teammates(f, mates), k;
    for (k = 0; k < nm; k++) {
        if (sFuseState[mates[k]] != BTL_FUSE_NONE) {
            return mates[k] + 1;
        }
    }
    return 0;
}

/* Fighter f may ask its teammate for row `row` now: 0 yes, else the reason (BTL_FUSE_MSG_*); -1 not a fusion matter
   (a pair the game does not fuse, the teammate asking already, itself out). *mate: the teammate asked (part 134). */
static s32 BtlFuse_CanAsk(s32 f, s32 row, s32 *mate) {
    extern void BtlAct_PortFormNow(void *chr, s32 *out);
    extern s32 BtlAct_PortFusionRow(void *chr, s32 index, s32 partnerChara, s32 needBlast);
    s32 t = BtlFuse_Mate(f, row), why, pf[3];
    if (t < 0) {
        t = BtlFuse_Mate(f, -1); /* (no teammate for this row: the pair's own refusal below, as before) */
    }
    *mate = t;
    if (t < 0) {
        return -1;
    }
    if (BtlFuse_AskerOf(f) >= 0) {
        return -1; /* (its teammate asked first: this input answers it, BtlFuse_PortInput) */
    }
    if (sFuseUsed[Bt3TagTeam_Team(f)] /* (part 160: one per team) */ || sFuseState[f] != BTL_FUSE_NONE || BtlFuse_MateBusy(f)) {
        return BTL_FUSE_MSG_USED;
    }
    why = BtlFuse_Unfit(f);
    if (why == BTL_FUSE_MSG_PARTNER) {
        return -1; /* (itself out) */
    }
    if (why != 0) {
        return why;
    }
    why = BtlFuse_Unfit(t);
    if (why != 0) {
        return why;
    }
    BtlAct_PortFormNow(BtlChar_Get(t), pf);
    if (BtlAct_PortFusionRow(BtlChar_Get(f), row, pf[0], 1) < 0) {
        return BTL_FUSE_MSG_ROW; /* (no such row for this pair, or its blast cost, as the game refuses it) */
    }
    return 0;
}

/* A CPU asks when its team is losing: its health or its teammate's under half and the enemies' total above theirs, after
   the first 20 s of the fight; the row: the first the game allows. BT3_TEST_FUSE_CPU=<fighter> (testing): that CPU asks
   as soon as it can (from frame 300). Returns the row, -1 none. */
static s32 BtlFuse_CpuWants(s32 f) {
    extern int Bt3Match_NoAi(int f);
    extern s32 BtlChar_GetFrame(void);
    extern void BtlMember_PortGauges(void *chr, s32 *out);
    extern int Bt3TagTeam_TeamHealth(int team);
    extern char *getenv(const char *);
    extern int atoi(const char *s);
    s32 a[6], b[6], row, want, mate, low;
    if (!BtlFuse_PairFuses(f)) {
        return -1;
    }
    if (getenv("BT3_TEST_FUSE_CPU") != NULL) { /* (TESTING ONLY: forced, AI on or off) */
        want = atoi(getenv("BT3_TEST_FUSE_CPU")) == f && BtlChar_GetFrame() >= 300;
    } else if (Bt3Match_NoAi(f)) { /* (part 100: a CPU with its AI off decides nothing by itself) */
        want = 0;
    } else {
        /* (part 134: its own health or any fusing teammate's under half; with 2 a side f ^ 2's, as before) */
        extern int Bt3TagTeam_Teammates(int f, int *out);
        s32 mates[TT_FIGHTER_MAX], nm = Bt3TagTeam_Teammates(f, mates), k;
        BtlMember_PortGauges(BtlChar_Get(f), a);
        low = a[0] * 2 < a[1];
        for (k = 0; k < nm; k++) {
            BtlMember_PortGauges(BtlChar_Get(mates[k]), b);
            if (b[0] * 2 < b[1]) {
                low = 1;
            }
        }
        want = BtlChar_GetFrame() >= 600 && low && Bt3TagTeam_TeamHealth(Bt3TagTeam_Team(f)) < Bt3TagTeam_TeamHealth(Bt3TagTeam_Team(f) ^ 1) /* (part 160) */;
    }
    for (row = 0; want && row < 3; row++) {
        s32 why = BtlFuse_CanAsk(f, row, &mate);
        if (why == 0) {
            return row;
        }
        if (getenv("BT3_TEST_FUSE_CPU") != NULL && BtlFuse_Trace() && BtlChar_GetFrame() % 120 == 0) { /* (testing, part 135) */
            extern int printf(const char *, ...);
            printf("bt3: fusion: TEST CPU fighter %d row %d refused (%d), teammate %d, unfit %d / %d, fight frame %d%c", (int)f, (int)row,
                   (int)why, (int)mate, (int)BtlFuse_Unfit(f), mate >= 0 ? (int)BtlFuse_Unfit(mate) : -1, (int)BtlChar_GetFrame(), 10);
        }
    }
    return -1;
}

static void BtlFuse_Start(s32 f);

/* The fusion input (HOLD R3 + Left / Up / Right: dir 0 / 1 / 2, -1 none) or a CPU's turn, from BtlAct_CheckFusionInput
   (btl_act_j.c) when the fighter is free to decide: asks, or answers its teammate's request. Always 0 (no action queued
   here). */
s32 BtlFuse_PortInput(BtlActChr *chr, s32 dir) {
    extern s32 BtlCharApi_IsInputInjected(s32 objId);
    extern s32 BtlChar_GetFrame(void);
    extern int printf(const char *, ...);
    s32 f = BtlRevive_Me(chr), t, why, cpu, row;
    if (f < 0 || f >= TT_FIGHTER_MAX) {
        return 0;
    }
    t = BtlFuse_AskerOf(f); /* (part 134: the teammate asking f; with 2 a side f ^ 2) */
    cpu = BtlCharApi_IsInputInjected(chr->objId);
    if (t >= 0) { /* (its teammate asks: the answer) */
        s32 wait = BT3_FUSION_CPU_ACCEPT;
        {   /* BT3_TEST_FUSE_CPU_ACCEPT=<frames> (TESTING ONLY): a CPU teammate answers after that many frames, its AI on or
               off. (part 100) Without it, a CPU with its AI off (":noai") never accepts by itself. */
            extern char *getenv(const char *);
            extern int atoi(const char *s);
            extern int Bt3Match_NoAi(int f);
            if (getenv("BT3_TEST_FUSE_CPU_ACCEPT") != NULL) {
                wait = atoi(getenv("BT3_TEST_FUSE_CPU_ACCEPT"));
            } else if (cpu && Bt3Match_NoAi(f)) {
                wait = 1000000;
            }
        }
        if ((!cpu && dir == sFuseRow[t]) || (cpu && sFuseLeft[t] <= BT3_FUSION_ASK_FRAMES - wait)) {
            if (BtlFuse_Unfit(f) == 0 && BtlFuse_Unfit(t) == 0) {
                if (BtlFuse_Trace()) {
                    printf("bt3: fusion: fighter %d (%s) ACCEPTS fighter %d's fusion (row %d, the same command), fight frame %d%c", (int)f,
                           cpu ? "CPU" : "player", (int)t, (int)sFuseRow[t], (int)BtlChar_GetFrame(), 10);
                }
                sFuseAccepted[f] = 2;
                BtlFuse_Start(t);
            }
        } else if (!cpu && dir >= 0 && BtlFuse_Trace()) {
            printf("bt3: fusion: fighter %d pressed row %d's command, not the asked row %d: no answer, fight frame %d%c", (int)f, (int)dir,
                   (int)sFuseRow[t], (int)BtlChar_GetFrame(), 10);
        }
        return 0;
    }
    /* (part 99, the bug seen on the 4-quadrant test: the requester kept pressing R3 + the direction while its request
       waited; each press was taken as a NEW request and refused "already used by your team", and that message showed
       when the request was accepted, over the dance. A fusion of its team in progress -- asked, changing, fused,
       defusing, for either fighter -- takes every fusion input silently; "already used" is only for a new request after
       the team's fusion is over.) */
    t = BtlFuse_MateBusy(f) - 1; /* (part 134: a teammate whose fusion is in progress, -1 none) */
    if (sFuseState[f] != BTL_FUSE_NONE || t >= 0) {
        if (!cpu && dir >= 0 && BtlFuse_Trace()) {
            static s32 lastIgnored[TT_FIGHTER_MAX] = {-100, -100, -100, -100, -100, -100};
            if (BtlChar_GetFrame() - lastIgnored[f] > 1) {
                printf("bt3: fusion: fighter %d's R3 + direction IGNORED: its team's fusion is in progress (state %d / %d), no notice, fight frame %d%c",
                       (int)f, (int)sFuseState[f], (int)(t >= 0 ? sFuseState[t] : 0), (int)BtlChar_GetFrame(), 10);
            }
            lastIgnored[f] = BtlChar_GetFrame();
        }
        return 0;
    }
    row = cpu ? BtlFuse_CpuWants(f) : dir;
    if (row < 0) {
        return 0;
    }
    why = BtlFuse_CanAsk(f, row, &t); /* (part 134: t = the teammate asked) */
    if (why < 0) {
        if (!cpu && BtlFuse_Trace()) {
            printf("bt3: fusion: fighter %d's R3 + direction ignored: not a pair the game fuses (or not a fusion matter now), fight frame %d%c",
                   (int)f, (int)BtlChar_GetFrame(), 10);
        }
        return 0;
    }
    if (why > 0) {
        if (!cpu) {
            if (sFuseMsgLeft[f] == 0 && BtlFuse_Trace()) {
                printf("bt3: fusion: fighter %d's request (row %d) REFUSED (%s), fight frame %d%c", (int)f, (int)row,
                       why == BTL_FUSE_MSG_USED ? "already used by its team" : why == BTL_FUSE_MSG_PARTNER ? "teammate not available"
                       : why == BTL_FUSE_MSG_ROW ? "the game does not allow this row now (row / partner / blast cost)" : "busy",
                       (int)BtlChar_GetFrame(), 10);
            }
            BtlFuse_Say(f, why);
        }
        return 0;
    }
    sFuseState[f] = BTL_FUSE_ASKING;
    sFusePartner[f] = t;
    sFuseRow[f] = row;
    sFuseLeft[f] = BT3_FUSION_ASK_FRAMES;
    if (BtlFuse_Trace()) {
        printf("bt3: fusion: fighter %d (%s) ASKS fighter %d (%s) for fusion row %d (%s + R3), fight frame %d%c", (int)f, cpu ? "CPU" : "player",
               (int)t, BtlCharApi_IsInputInjected(BtlChar_Get(t)->objId) ? "CPU" : "player", (int)row,
               row == 0 ? "LEFT" : row == 1 ? "UP" : "RIGHT", (int)BtlChar_GetFrame(), 10);
    }
    return 0;
}

static void BtlFuse_Start(s32 f) {
    extern void BtlAct_PortFormNow(void *chr, s32 *out);
    extern s32 BtlAct_PortFusionRow(void *chr, s32 index, s32 partnerChara, s32 needBlast);
    extern s32 BtlAct_PortFusionForm(void *chr, s32 index, s32 partnerCostume);
    extern s32 BtlAct_PortFusionCost(void *chr, s32 index);
    extern void BtlMember_PortSetHealth(void *chr, s32 health);
    extern s32 BtlChar_GetFrame(void);
    extern int printf(const char *, ...);
    s32 t = sFusePartner[f], pf[3], chara, action;
    BtlActChr *c = BtlChar_Get(f), *p = BtlChar_Get(t);

    BtlAct_PortFormNow(c, sFuseOrig[f]);
    BtlAct_PortFormNow(p, pf);
    chara = BtlAct_PortFusionRow(c, sFuseRow[f], pf[0], 1);
    if (chara < 0) { /* (no longer allowed: e.g. its points spent meanwhile) */
        sFuseState[f] = BTL_FUSE_NONE;
        sFusePartner[f] = -1;
        BtlFuse_Say(f, BTL_FUSE_MSG_ROW);
        return;
    }
    sFuseChara[f] = chara;
    {   /* (part 112) the fusion's time and buffs as F1 says NOW (a change made during the fight counts for this fusion) */
        extern void Bt3NewMech_FusionRefresh(void);
        extern int Bt3NewMech_FusionFrames(void), Bt3NewMech_FusionBuffs(void);
        Bt3NewMech_FusionRefresh();
        if (BtlFuse_Trace()) {
            printf("bt3: fusion: rules for this fusion: time %d frames (0 = no limit), buffs %s, fight frame %d%c",
                   Bt3NewMech_FusionFrames(), Bt3NewMech_FusionBuffs() ? "on" : "off", (int)BtlChar_GetFrame(), 10);
        }
    }
    {   /* (part 104) the photo of both, before anything is spent or merged */
        extern void BtlMember_PortGauges(void *chr, s32 *out);
        s32 k, w, g[6];
        for (k = 0; k < 2; k++) {
            w = k == 0 ? f : t;
            BtlMember_PortGauges(BtlChar_Get(w), g);
            sFuseSnap[w][0] = g[0];
            sFuseSnap[w][1] = g[1];
            sFuseSnap[w][2] = g[2];
            sFuseSnap[w][3] = g[4];
            sFuseSnap[w][4] = k == 0 ? BtlAct_PortFusionCost(c, sFuseRow[f]) : 0;
            sFuseSnapOn[w] = 1;
            if (BtlFuse_Trace()) {
                printf("bt3: fusion: PHOTO fighter %d (%s): health %d/%d, ki %d, blast %d (cost to pay %d), fight frame %d%c", (int)w,
                       k == 0 ? "initiator" : "teammate", (int)g[0], (int)g[1], (int)g[2], (int)g[4], (int)sFuseSnap[w][4],
                       (int)BtlChar_GetFrame(), 10);
            }
        }
    }
    sFuseMsgLeft[f] = sFuseMsgLeft[t] = 0; /* (part 99: no earlier notice left over the dance) */
    action = BtlAct_PortFusionForm(c, sFuseRow[f], pf[1]);
    sFuseAction[f] = action;
    BtlAct_PortForce(f, action);
    sFuseState[f] = BTL_FUSE_CHANGING;
    sFuseSeen[f] = 0;
    sFuseLeft[f] = 0;
    sFuseUsed[Bt3TagTeam_Team(f)] /* (part 160: one per team) */ = 1;
    /* the teammate: merged (its model plays its half of the dance as the action's extra object; the fighter itself
       vanishes: no health, hidden, out of everything) */
    BtlMember_PortSetHealth(p, 0);
    BtlAct_PortForce(t, 0xEB);
    sFuseMerged[t] = 1;
    if (BtlFuse_Trace()) {
        printf("bt3: fusion: START fighter %d (character %d) + fighter %d (character %d, costume %d), row %d -> character %d, the game's action 0x%X (%s), blast cost %d; fighter %d merged (hidden), fight frame %d%c",
               (int)f, (int)sFuseOrig[f][0], (int)t, (int)pf[0], (int)pf[1], (int)sFuseRow[f], (int)chara, (int)action,
               action == 0xF1 ? "the fusion dance" : "Potara", (int)BtlAct_PortFusionCost(c, sFuseRow[f]), (int)t, (int)BtlChar_GetFrame(), 10);
    }
}

/* (part 104, replacing parts 95 / 96's "both back with their full initial health") fighter w at the defusion: its
   health, health maximum, ki and blast stock of the photo (BtlFuse_Start), the initiator's blast less the row's cost its
   action paid (at least 0); nothing the fused fighter gained or lost carries over. The ki is restored too (the user's
   rule for health and points, applied to the ki: the fused fighter's full-and-fast ki is the fusion's, not its own). The
   photo's health is kept within 1 .. its maximum; an invalid photo (none, a health of 0 or less, a maximum of 0) falls back
   to the fight's initial health (the old rule), and the trace says so. The debuff is kept (sFuseDebuff). */
static void BtlFuse_Restore(s32 w, BtlActChr *chr) {
    extern void BtlMember_PortGauges(void *chr, s32 *out);
    extern void BtlMember_PortFuse(void *chr, s32 healthMax, s32 health, s32 ki);
    extern void BtlMember_SubBlast(void *chr, s32 amount);
    extern s32 BtlChar_GetFrame(void);
    extern int printf(const char *, ...);
    s32 g[6], max, hp, ki, blast, bad = 0;
    BtlMember_PortGauges(chr, g);
    max = sFuseSnapOn[w] && sFuseSnap[w][1] > 0 ? sFuseSnap[w][1] : sFuseInitMax[w];
    hp = sFuseSnap[w][0];
    if (!sFuseSnapOn[w] || hp <= 0 || max <= 0) {
        bad = 1;
        max = sFuseInitMax[w] > 0 ? sFuseInitMax[w] : g[1];
        hp = max;
    } else if (hp > max) {
        hp = max;
    }
    ki = sFuseSnapOn[w] ? sFuseSnap[w][2] : g[2];
    blast = sFuseSnapOn[w] ? sFuseSnap[w][3] - sFuseSnap[w][4] : g[4];
    if (blast < 0) {
        blast = 0;
    }
    BtlMember_PortFuse(chr, max, hp, ki);
    BtlMember_SubBlast(chr, 100000000);
    BtlMember_AddBlast(chr, blast);
    {   /* (fusefix) the match summary: this change of gauges is the defusion's, not damage taken / ki or blast spent (reads only) */
        s32 now[6];
        BtlMember_PortGauges(chr, now);
        Bt3MatchStats_FuseRestore(chr, g, now);
    }
    if (BtlFuse_Trace()) {
        BtlMember_PortGauges(chr, g);
        printf("bt3: fusion: RESTORE fighter %d%s: health %d/%d, ki %d, blast %d (photo: health %d/%d, ki %d, blast %d, cost %d), fight frame %d%c",
               (int)w, bad ? " (INVALID photo: the initial health instead)" : "", (int)g[0], (int)g[1], (int)g[2], (int)g[4],
               (int)sFuseSnap[w][0], (int)sFuseSnap[w][1], (int)sFuseSnap[w][2], (int)sFuseSnap[w][3], (int)sFuseSnap[w][4],
               (int)BtlChar_GetFrame(), 10);
    }
    sFuseSnapOn[w] = 0;
}

/* Fusion bookkeeping, once a frame per fighter (BtlAct_Update, before its action). */
static void BtlFuse_Frame(BtlActChr *chr) {
    extern void BtlMember_PortGauges(void *chr, s32 *out);
    extern void BtlMember_PortFuse(void *chr, s32 healthMax, s32 health, s32 ki);
    extern void Bt3TagTeam_SetBuffExtra(int f, int v);
    extern void BtlAct_PortSetForm(void *chr, s32 chara, s32 costume, s32 variant);
    extern void BtlAct_PortFormNow(void *chr, s32 *out);
    extern void BtlCharApi_GetBasePos(s32 objId, Vec4 *out);
    extern void BtlChar_PortWarp(void *c, Vec4 *pos);
    extern s32 BtlChar_GetFrame(void);
    extern int Bt3TagTeam_SeqMask(int i);
    extern s32 BtlAct_PortChangeBusyOf(void *chr);
    extern void EftFlash_PortStartAll(void);
    extern void EftFlash_PortRelease(void);
    extern int printf(const char *, ...);
    s32 f = BtlRevive_Me(chr), t, g[6], now[3];

    if (f < 0 || f >= TT_FIGHTER_MAX) {
        return;
    }
    {   /* BT3_DUMP_FUSION=1 (testing, part 135): at fight frame 2, each fighter's fusion table (its current character's rows:
           result character, sequence, cost, partner characters), for the 3 vs 3 check "can two teammates both be a row's
           partner". Reading only. */
        extern char *getenv(const char *);
        extern s32 BtlParam_GetUnkB4(void *chr, s32 n), BtlParam_GetUnkB1(void *chr, s32 n), BtlParam_GetUnkBA(void *chr, s32 n, s32 m);
        extern s32 BtlParam_GetCostAE(void *chr, s32 n);
        s32 r, m;
        if (BtlChar_GetFrame() == 2 && getenv("BT3_DUMP_FUSION") != NULL) {
            BtlAct_PortFormNow(chr, now);
            for (r = 0; r < 3; r++) {
                if (BtlParam_GetUnkB4(chr, r) != 0xFF) {
                    printf("bt3: fusiondump: character %d row %d -> %d seq %d cost %d partners", (int)now[0], (int)r,
                           (int)BtlParam_GetUnkB4(chr, r), (int)BtlParam_GetUnkB1(chr, r), (int)(BtlParam_GetCostAE(chr, r) / 100000));
                    for (m = 0; m < 4; m++) {
                        printf(" %d", (int)BtlParam_GetUnkBA(chr, r, m));
                    }
                    printf("%c", 10);
                }
            }
            printf("bt3: fusiondump: character %d done%c", (int)now[0], 10);
        }
    }
    if (sFuseInitMax[f] == 0) { /* (the fight's initial health: its first frame) */
        BtlMember_PortGauges(chr, g);
        sFuseInitMax[f] = g[1];
    }
    if (sFuseMsgLeft[f] > 0) {
        sFuseMsgLeft[f]--;
    }
    if (sFuseAccepted[f] > 0) {
        sFuseAccepted[f]--;
    }
    t = sFusePartner[f];
    switch (sFuseState[f]) {
    case BTL_FUSE_ASKING:
        if (--sFuseLeft[f] <= 0 || BtlFuse_Unfit(f) == BTL_FUSE_MSG_PARTNER || BtlFuse_Unfit(t) == BTL_FUSE_MSG_PARTNER) {
            if (BtlFuse_Trace()) {
                printf("bt3: fusion: fighter %d's request EXPIRED (no answer, or one of them is out), fight frame %d%c", (int)f,
                       (int)BtlChar_GetFrame(), 10);
            }
            BtlFuse_Say(f, BTL_FUSE_MSG_NOANSWER);
            sFuseState[f] = BTL_FUSE_NONE;
            sFusePartner[f] = -1;
        }
        break;
    case BTL_FUSE_CHANGING:
    case BTL_FUSE_UNCHANGING:
        if (sFuseState[f] == BTL_FUSE_UNCHANGING && !sFuseSwapped[f]) {
            BtlAct_PortFormNow(chr, now);
            if (now[0] == sFuseOrig[f][0]) { /* (the model swap back: the flash's hold ends now) */
                sFuseSwapped[f] = 1;
                EftFlash_PortRelease();
                if (BtlFuse_Trace()) {
                    printf("bt3: fusion: fighter %d's model swapped back to character %d under the flash, fight frame %d%c", (int)f,
                           (int)now[0], (int)BtlChar_GetFrame(), 10);
                }
            }
        }
        if (chr->act.current == (sFuseState[f] == BTL_FUSE_CHANGING ? sFuseAction[f] : 0xEC)) {
            sFuseSeen[f] = 1;
            break;
        }
        if (!sFuseSeen[f] && sFuseLeft[f]++ < 30) {
            break; /* (the forced action not taken yet) */
        }
        if (sFuseState[f] == BTL_FUSE_CHANGING) {
            BtlMember_PortGauges(chr, g);
            sFuseSum[f] = sFuseInitMax[f] + sFuseInitMax[t];
            BtlMember_PortFuse(chr, sFuseSum[f], sFuseSum[f], g[3]);
            {   /* (part 108) "Buffs off": no armour + ranks of the lone fighter's kit either */
                extern int Bt3NewMech_FusionBuffs(void);
                Bt3TagTeam_SetBuffExtra(f, Bt3NewMech_FusionBuffs());
            }
            sFuseState[f] = BTL_FUSE_FUSED;
            {   /* (part 108) the fight's fusion time (30 s by default, 60 s, or no limit = 0) */
                extern int Bt3NewMech_FusionFrames(void);
                sFuseLeft[f] = Bt3NewMech_FusionFrames();
            }
            {   /* BT3_TEST_FUSE_FRAMES=<n> (testing): a shorter fusion */
                extern char *getenv(const char *);
                extern int atoi(const char *s);
                if (getenv("BT3_TEST_FUSE_FRAMES") != NULL) {
                    sFuseLeft[f] = atoi(getenv("BT3_TEST_FUSE_FRAMES"));
                }
            }
            if (BtlFuse_Trace()) {
                char s0[160];
                BtlAct_PortFormNow(chr, now);
                BtlRevive_Gauges(f, s0);
                printf("bt3: fusion: fighter %d FUSED as character %d (action 0x%X done, saw it %d): %s; ranks melee %+d defence %+d speed %+d beam %+d ki %+d over the armour's; %d frames, fight frame %d%c",
                       (int)f, (int)now[0], (int)sFuseAction[f], (int)sFuseSeen[f], s0, BtlFuse_PortRank(f, 0), BtlFuse_PortRank(f, 1),
                       BtlFuse_PortRank(f, 2), BtlFuse_PortRank(f, 3), BtlFuse_PortRank(f, 4), (int)sFuseLeft[f], (int)BtlChar_GetFrame(), 10);
            }
        } else {
            Vec4 a, d;
            BtlActChr *p = BtlChar_Get(t);
            s32 side = 1;
            if (!sFuseSwapped[f]) {
                EftFlash_PortRelease();
            }
            BtlFuse_Restore(f, chr);
            BtlFuse_Restore(t, p);
            BtlCharApi_GetBasePos(chr->objId, &a);
            BtlAct_PortSafeSpot(p, &a, 1.0f, 0.0f, 80.0f, 0.0f, 0.0f, 0.0f, a.y, &side, &d);
            BtlChar_PortWarp(p, &d);
            BtlChar_SetFxBit(p, 0xC);
            BtlCharSnd_PlayCommon(p, 0x20);
            BtlAct_PortForce(t, 0xB);
            sFuseMerged[t] = 0;
            {   /* (part 109, the user: with "Buffs off" no debuff either -- the fusion is only the summed health and the time) */
                extern int Bt3NewMech_FusionBuffs(void);
                sFuseDebuff[f] = sFuseDebuff[t] = Bt3NewMech_FusionBuffs() != 0;
            }
            sFuseState[f] = BTL_FUSE_NONE;
            sFusePartner[f] = -1;
            if (BtlFuse_Trace()) {
                char s0[160], s1[160];
                BtlRevive_Gauges(f, s0);
                BtlRevive_Gauges(t, s1);
                printf("bt3: fusion: DEFUSED: fighter %d %s; fighter %d back at (%d, %d, %d) %s; both debuffed (melee %+d defence %+d beam %+d) until the match ends, fight frame %d%c",
                       (int)f, s0, (int)t, (int)d.x, (int)d.y, (int)d.z, s1, BtlFuse_PortRank(f, 0), BtlFuse_PortRank(f, 1),
                       BtlFuse_PortRank(f, 3), (int)BtlChar_GetFrame(), 10);
            }
        }
        break;
    case BTL_FUSE_FUSED:
        if (BtlChar_IsDead(chr)) {
            break; /* (knocked out while fused: its team is out, the fight ends) */
        }
        BtlMember_PortGauges(chr, g);
        if (g[1] != sFuseSum[f] && g[1] > 0 && !(chr->act.current >= 0xEC && chr->act.current <= 0xF8)) {
            /* (part 96: a transformation of the fused fighter reloaded its parameters -- its own health maximum, the
               health kept as a ratio of it: the same ratio of the summed maximum) */
            s32 h = (s32)((f32)g[0] * (f32)sFuseSum[f] / (f32)g[1] + 0.5f);
            if (BtlFuse_Trace()) {
                printf("bt3: fusion: fighter %d transformed while fused: health %d/%d -> %d/%d (the summed maximum kept), buffs and %d frames left kept, fight frame %d%c",
                       (int)f, (int)g[0], (int)g[1], (int)h, (int)sFuseSum[f], (int)sFuseLeft[f], (int)BtlChar_GetFrame(), 10);
            }
            BtlMember_PortFuse(chr, sFuseSum[f], h, g[2]);
        }
        {   /* (part 108: the fast ki is one of the buffs) */
            extern int Bt3NewMech_FusionBuffs(void);
            if (Bt3NewMech_FusionBuffs()) {
                BtlMember_AddKi(chr, BT3_FUSION_KI_PER_FRAME);
            }
        }
        {   /* (part 108: no limit -- fused until the fight ends) */
            extern int Bt3NewMech_FusionFrames(void);
            if (Bt3NewMech_FusionFrames() == 0) {
                break;
            }
        }
        if (sFuseLeft[f] > 0) {
            sFuseLeft[f]--;
            if (BtlFuse_Trace() && sFuseLeft[f] % 300 == 0) {
                char s0[160];
                BtlRevive_Gauges(f, s0);
                printf("bt3: fusion: fighter %d fused, %d s left: %s, fight frame %d%c", (int)f, (int)(sFuseLeft[f] / 30), s0,
                       (int)BtlChar_GetFrame(), 10);
            }
            break;
        }
        /* (the minute is over: defused as soon as it is free -- neutral or moving, not in a sequence or a model change) */
        if (!BtlChar_IsFree(chr) || Bt3TagTeam_SeqMask(f) != 0 || BtlAct_PortChangeBusyOf(chr) ||
            !(chr->act.current == 0xB || (chr->act.current >= 0xC && chr->act.current <= 0x1E))) {
            break;
        }
        Bt3TagTeam_SetBuffExtra(f, 0);
        EftFlash_PortStartAll();
        if (BtlFuse_Trace()) {
            printf("bt3: fusion: fighter %d's minute is over: DEFUSION starts (back to character %d), the torn-clothes white flash on the whole screen held until the swap, fight frame %d%c",
                   (int)f, (int)sFuseOrig[f][0], (int)BtlChar_GetFrame(), 10);
        }
        sFuseState[f] = BTL_FUSE_UNCHANGING;
        sFuseSeen[f] = 0;
        sFuseLeft[f] = 0;
        sFuseSwapped[f] = 0;
        BtlAct_PortSetForm(chr, sFuseOrig[f][0], sFuseOrig[f][1], sFuseOrig[f][2]);
        BtlAct_PortForce(f, 0xEC);
        break;
    }
}

/* (the overlay, through BtlRevive_PortText) fusion text for fighter f, NULL none (the partner's prompt is the game's
   command row, hud_a.c, not a text). */
static const char *BtlFuse_Text(s32 f, s32 *warn) {
    static char buf[48];
    extern int sprintf(char *s, const char *fmt, ...);
    *warn = 0;
    if (sFuseState[f] == BTL_FUSE_ASKING) {
        return "FUSION: WAITING FOR YOUR PARTNER";
    }
    (void)buf; /* (part 97: the fused countdown is the game-font timer of hud_a.c, BtlFuse_PortTimer) */
    if (sFuseMsgLeft[f] > 0 && sFuseMsg[f] > 0) {
        *warn = 1;
        switch (sFuseMsg[f]) {
            case BTL_FUSE_MSG_USED:
                return "FUSION: ALREADY USED BY YOUR TEAM";
            case BTL_FUSE_MSG_PARTNER:
                return "FUSION: YOUR PARTNER CANNOT FUSE";
            case BTL_FUSE_MSG_NOANSWER:
                return "FUSION: NO ANSWER";
            case BTL_FUSE_MSG_ROW:
                return "FUSION: NOT AVAILABLE (SKILL POINTS?)";
            default:
                return "FUSION: NOT NOW";
        }
    }
    return NULL;
}

static void BtlFuse_Reset(void) {
    s32 f;
    for (f = 0; f < TT_FIGHTER_MAX; f++) { /* (part 130: every fighter's entry, 4 / 5 too) */
        sFuseState[f] = BTL_FUSE_NONE;
        sFusePartner[f] = -1;
        sFuseLeft[f] = sFuseSeen[f] = sFuseMerged[f] = sFuseDebuff[f] = sFuseInitMax[f] = 0;
        sFuseRow[f] = sFuseAction[f] = sFuseSum[f] = sFuseSwapped[f] = sFuseAccepted[f] = 0;
        sFuseChara[f] = -1;
        sFuseMsg[f] = sFuseMsgLeft[f] = 0;
        sFuseSnapOn[f] = 0; /* (part 104: "fight again" clears the photo) */
        sFuseSnap[f][0] = sFuseSnap[f][1] = sFuseSnap[f][2] = sFuseSnap[f][3] = sFuseSnap[f][4] = 0;
    }
    sFuseUsed[0] = sFuseUsed[1] = 0;
    {
        extern void Bt3TagTeam_SetBuffExtra(int f, int v);
        for (f = 0; f < TT_FIGHTER_MAX; f++) {
            Bt3TagTeam_SetBuffExtra(f, 0);
        }
    }
}
#endif

void BtlAct_Update(BtlActChr *chr) {
    BtlActState *act = &chr->act;
    BtlActHandler *tbl = gBtlActHandlers;

#ifdef PORT
    if (BtlAct_PortAssist(chr)) { /* (part 80: the clash assistant's action) */
        return;
    }
    BtlRevive_Frame(chr); /* (part 94) */
    BtlFuse_Frame(chr);   /* (part 95) */
#endif
    BtlChar_SetStage(chr, 4);
    if (tbl[act->current] != NULL) {
        tbl[act->current](chr, BTLACT_PHASE_DECIDE);
    }
    BtlAct_CheckForced(chr);
#ifdef PORT
    {   /* (part 89) an action forced by the port (BtlAct_PortForce), after the action's own decisions */
        s32 f = *(s32 *)((u8 *)chr + 8);
        if (f >= 0 && f < TT_FIGHTER_MAX && sPortForce[f] >= 0) {
            act->request = sPortForce[f];
            sPortForce[f] = -1;
        }
    }
#endif
    if (act->request != -1) {
#ifdef PORT
        s32 portOld = act->current;
        if (portOld == 0x43) { /* (part 94: a revive's taunt left before its end: cancelled) */
            BtlRevive_Leave(chr, act->request);
        }
#endif
        if (tbl[act->current] != NULL) {
            tbl[act->current](chr, BTLACT_PHASE_LEAVE);
        }
        BtlChar_ApplyRootYaw(chr);
        act->current = act->request;
        act->request = -1;
        memset(chr->work, 0, sizeof(chr->work));
        chr->actionFrame = 0;
        chr->unkD78 = 0;
        chr->unkD7C = 0;
        chr->unkD84 = 0;
        chr->unkDEC = 0;
        if (!BtlChar_TestFlag(chr, 0xDD)) {
            ChrCam_EndCut(chr);
        }
        BtlAct_PopQueue_(chr);
        BtlChar_ClearFlagRange(chr, 0x81, 0x84);
        BtlChar_ClearFlagRange(chr, 0x5B, 0x5D);
        BtlChar_ClearFlagRange(chr, 0xDD, 0xDD);
        chr->unkF48 = 0;
        BtlChar_SetFlag(chr, 8);
        BtlAct_ApplyFlag94(chr);
#ifdef PORT
        if (act->current == 0x43 && BtlRevive_Enter(chr)) { /* (part 94: the taunt of a revive) */
        } else
#endif
        if (tbl[act->current] != NULL) {
            tbl[act->current](chr, BTLACT_PHASE_ENTER);
        }
#ifdef PORT
        if (portOld >= 0x139 && portOld <= 0x13B && (act->current < 0x139 || act->current > 0x13B)) {
            /* (part 89) the victim of a connection cinematic leaves it: its second victim takes the same next action in
               this frame (dispatched again now when it was already this frame, a lower fighter index) */
            extern int Bt3TagTeam_AssistCine(int a), Bt3TagTeam_AssistOf(int a);
            extern void BtlClash_PortSecondVictimEnd(s32 a, s32 m);
            extern void BtlClash_PortCineVictimLeft(s32 m);
            s32 me = *(s32 *)((u8 *)chr + 8), a2;
            BtlClash_PortCineVictimLeft(me); /* (part 93: D5 on the cinematic's damage, before a second victim copies it) */
            extern s32 BtlChar_GetCount(void);
            for (a2 = 0; a2 < BtlChar_GetCount() && a2 < TT_FIGHTER_MAX && me >= 0 && me < TT_FIGHTER_MAX; a2++) { /* (part 137: fighters 4 / 5 too) */
                if (Bt3TagTeam_AssistCine(a2) == 2 && Bt3TagTeam_AssistOf(a2) == me) {
                    BtlClash_PortSecondVictimEnd(a2, me);
                    if (a2 < me) {
                        BtlAct_Update(BtlChar_Get(a2));
                    }
                }
            }
        }
#endif
    } else {
        BtlAnim_FlushRequest(chr);
        BtlAnim_FlushRequestKeep(chr);
        BtlAnim_FlushSubToMain(chr);
        BtlChar_ApplyRootYaw(chr);
    }
    BtlChar_SetStage(chr, 5);
    chr->holdAction = 0;
#ifdef PORT
    if (act->current == 0x43 && BtlRevive_PortActive(BtlRevive_Me(chr))) { /* (part 94: the revive's teleport and taunt) */
        BtlRevive_Run(chr);
    } else
#endif
    if (gBtlActHandlers[act->current] != NULL) {
        gBtlActHandlers[act->current](chr, BTLACT_PHASE_RUN);
    }
    BtlAct_UpdateGauges(chr);
    BtlAct_UpdateTimers(chr);
}

/* Action 1 (forced by flag 0xEF): plays motions 0x180 -> 0x181 in place; flag 0xF0 ends it (to action 0xB). */
s32 BtlAct_Action01(BtlActChr *chr, s32 phase) {
    void *obj;
    f32 frameA;
    f32 frameB;
    f32 frame;

    if (phase == BTLACT_PHASE_ENTER) {
        BtlAnim_Play(chr, 0x180, 0.0f);
    }
    if (phase == BTLACT_PHASE_RUN) {
        switch (BtlAnim_GetId(chr)) {
            case 0x180:
                BtlAnim_AdvanceThen(chr, 0x181, 0.0f, 0);
                break;
            case 0x181:
                BtlAnim_AdvanceLoop(chr, 0);
                break;
        }
        BtlMove_Step(chr, 6, 6, 7, 0.0f, 0.9259258f);
        BtlMove_ApplyGravity(chr);
        obj = BtlChar_GetObj(chr);
        frameA = BtlObjAnim_QueryEvent(obj, 0x200, 0, 0);
        frameB = BtlObjAnim_QueryEvent(obj, 0x400, 0, 0);
        frame = BtlAnim_GetFrame(chr);
        if (0.0f <= frameA && frameA < frame && (frameB < 0.0f || frame < frameB)) {
            BtlChar_SetFxBit(chr, 7);
            BtlCharSnd_PlayCommon(chr, BtlParam_GetChargeLoopSound(chr));
        }
        if (0.0f <= frameB && BtlAnim_PassedFrame(chr, frameB)) {
            BtlChar_SetFxBit(chr, 7);
            BtlChar_SetFxBit(chr, 0x41);
            BtlCharSnd_PlayCommon(chr, BtlParam_GetMaxPowerSound(chr));
        }
    }
    if (phase == BTLACT_PHASE_DECIDE) {
        if (BtlChar_TestFlag(chr, 0xF0)) {
            BtlAct_Request(chr, 0xB);
        }
    }
}

/* Action 2 (forced by flag 0xF1): motions 0x182 -> 0x183, hit-stop level 2 (flag 0x125) held every frame. */
s32 BtlAct_Action02(BtlActChr *chr, s32 phase) {
    BtlActObj *obj;

    if (phase == BTLACT_PHASE_ENTER) {
        obj = BtlChar_GetObj(chr);
        BtlAnim_Play(chr, 0x182, 0.15f);
        BtlChar_SetFlag(chr, 0xF3);
        BtlChar_SetFlag(chr, 0x24);
        BtlChar_GetPos(chr)->unk98 = 0.0f;
        BtlChar_GetPos(chr)->unk9C = 0.0f;
        chr->unkFE0 = 0;
        if (obj->flags & 0x40000) {
            BtlObj_SetColorMode(obj, 2, 0);
        }
    }
    if (phase == BTLACT_PHASE_RUN) {
        switch (BtlAnim_GetId(chr)) {
            case 0x182:
                BtlAnim_AdvanceThen(chr, 0x183, 0.0f, 0);
                break;
            case 0x183:
                BtlAnim_AdvanceLoop(chr, 0);
                break;
        }
        BtlMove_Step(chr, 6, 6, 7, 0.0f, 0.9259258f);
        BtlMove_ApplyGravity(chr);
        BtlChar_SetFlag(chr, 0x42);
        BtlChar_SetFlag(chr, 0x43);
        BtlChar_SetFlag(chr, 0x44);
        BtlChar_SetFlag(chr, 0x45);
        BtlChar_SetFlag(chr, 0x46);
        BtlChar_SetFlag(chr, 0x125);
        BtlChar_SetFlag(chr, 0xBB);
        BtlChar_SetFlag(chr, 0x3F);
        BtlChar_SetFlag(chr, 0x12A);
        BtlChar_SetFxBit(chr, 0x3B);
    }
}

/* Action 3 (forced by flag 0xF2): motion 0x184 with the same held flags as action 2. */
s32 BtlAct_Action03(BtlActChr *chr, s32 phase) {
    if (phase == BTLACT_PHASE_ENTER) {
        BtlAnim_Play(chr, 0x184, 0.15f);
        BtlChar_SetFlag(chr, 0xF3);
        BtlChar_SetFlag(chr, 0x24);
        BtlChar_GetPos(chr)->unk98 = 0.0f;
        BtlChar_GetPos(chr)->unk9C = 0.0f;
        chr->unkFF8 = 0;
        chr->unkFFC = 0;
    }
    if (phase == BTLACT_PHASE_RUN) {
        BtlAnim_Advance(chr, 0);
        BtlMove_Step(chr, 6, 6, 7, 0.0f, 0.9259258f);
        BtlMove_ApplyGravity(chr);
        BtlChar_SetFlag(chr, 0x42);
        BtlChar_SetFlag(chr, 0x43);
        BtlChar_SetFlag(chr, 0x44);
        BtlChar_SetFlag(chr, 0x45);
        BtlChar_SetFlag(chr, 0x46);
        BtlChar_SetFlag(chr, 0x125);
        BtlChar_SetFlag(chr, 0xBB);
        BtlChar_SetFlag(chr, 0x3F);
        BtlChar_SetFlag(chr, 0x12A);
        BtlChar_SetFxBit(chr, 0x14);
        BtlChar_SetFxBit(chr, 0x3B);
    }
}

/*
 * Action 4: a motion played on request (motion, blend and end mode at chr + 0x1550). It sets holdAction
 * every frame, so forced actions cannot interrupt it; flag 0xFA restarts it and flag 0xFB ends it.
 */
s32 BtlAct_Action04(BtlActChr *chr, s32 phase) {
    s32 motion;
    f32 blend;
    BtlActPose *pose;

    if (phase == BTLACT_PHASE_ENTER) {
        motion = chr->unk1550;
        blend = chr->unk1554;
        if (BtlAct_GetPrev_(chr) != 4) {
            blend = 0.0f;
        }
        BtlAnim_Play(chr, motion, blend);
        BtlChar_GetPos(chr)->unk98 = 0.0f;
        BtlChar_GetPos(chr)->unk9C = 0.0f;
        BtlChar_SetFlag(chr, 0x29);
        BtlAct_EndFlag98(chr);
        BtlChar_ClearFlag(chr, 0xBE);
        chr->unkFE0 = 0;
        BtlChar_ClearFlag(chr, 0xFA);
    }
    if (phase == BTLACT_PHASE_RUN) {
        switch (chr->unk1558) {
            case 0:
                BtlAnim_Advance(chr, 0);
                break;
            case 1:
                BtlAnim_AdvanceLoop(chr, 0);
                break;
        }
        Vec4_SetZero(&BtlChar_GetPos(chr)->unk70);
        chr->holdAction = 1;
        BtlChar_SetFlag(chr, 0x3F);
        BtlChar_SetFlag(chr, 0x128);
        BtlChar_SetFlag(chr, 0x42);
        BtlChar_SetFlag(chr, 0x43);
        BtlChar_SetFlag(chr, 0x44);
        BtlChar_SetFlag(chr, 0x45);
        BtlChar_SetFlag(chr, 0x46);
        if (BtlChar_TestFlag(chr, 0xFE)) {
            BtlChar_SetFxBit(chr, 0x13);
        }
        if (BtlChar_TestFlag(chr, 0xFF)) {
            BtlChar_SetFxBit(chr, 0x14);
        }
        if (BtlChar_TestFlag(chr, 0x100)) {
            BtlChar_SetFlag(chr, 0x30);
        }
        if (BtlChar_TestFlag(chr, 0x101)) {
            BtlChar_SetFxBit(chr, 7);
            BtlCharSnd_PlayCommon(chr, BtlParam_GetChargeLoopSound(chr));
        }
        if (BtlChar_TestFlag(chr, 0x102)) {
            BtlChar_ClearFlag(chr, 0x102);
            BtlChar_ClearFlag(chr, 0x101);
            BtlChar_SetFxBit(chr, 7);
            BtlChar_SetFxBit(chr, 8);
            BtlCharSnd_PlayCommon(chr, BtlParam_GetMaxPowerSound(chr));
        }
        if (5.0f < BtlAct_GetHeight_(chr)) {
            BtlChar_SetFxBit(chr, 0x3A);
        } else {
            BtlChar_SetFxBit(chr, 0x3B);
        }
        chr->unk1580 = 3;
    }
    if (phase == BTLACT_PHASE_DECIDE) {
        if (BtlChar_TestFlag(chr, 0xFA)) {
            BtlAct_Request(chr, 4);
        }
        if (BtlChar_TestFlag(chr, 0xFB)) {
            if (BtlAnim_GetFlags(chr->unk1550) & 0x800) {
                BtlAct_Request(chr, 0xD8);
            } else {
                BtlAct_Request(chr, 0xB);
            }
            if (BtlAct_CheckStoryForced(chr)) {
                BtlAct_Request(chr, BtlAct_GetQueued_(chr));
            }
        }
    }
    if (phase == BTLACT_PHASE_LEAVE) {
        if (BtlAct_GetRequested_(chr) != 4) {
            if (BtlAct_GetHeight_(chr) < 5.0f) {
                BtlChar_SetHeldFlag(chr, 0xF);
                pose = BtlChar_GetPos(chr);
                pose->pos.y = BtlCharApi_GetGroundY(chr->objId);
                BtlChar_ClearFlag(chr, 0xE);
            } else {
                BtlChar_SetHeldFlag(chr, 0xE);
            }
            BtlChar_ClearFlag(chr, 0xFE);
            BtlChar_ClearFlag(chr, 0xFF);
            BtlChar_ClearFlag(chr, 0x101);
            BtlChar_ClearFlag(chr, 0x102);
            BtlChar_ClearFlag(chr, 0x100);
            return BtlChar_SetFlagRet(chr, 0x37);
        }
    }
}

/* Actions 5 and 6: motions 0x18 -> 0x19 (moving) -> 0x1A (stopping, then action 0xB); flag 0x47 or 0x48 by action. */
s32 BtlAct_Action05(BtlActChr *chr, s32 phase) {
    f32 rate;
    s32 moving;
    s32 flag;

    if (phase == BTLACT_PHASE_ENTER) {
        BtlAnim_Play(chr, 0x18, 0.15f);
        BtlChar_PlayVoice(chr, 0x24);
        BtlChar_SetHeldFlag(chr, 0xE);
    }
    if (phase == BTLACT_PHASE_RUN) {
        rate = 0.0f;
        moving = 1;
        flag = 1;
        switch (BtlAnim_GetId(chr)) {
            case 0x18:
                BtlAnim_AdvanceThen(chr, 0x19, 0.2f, 0);
                rate = BtlAnim_GetProgress(chr);
                moving = 0;
                break;
            case 0x19:
                BtlAnim_AdvanceLoop(chr, 0);
                if (BtlAnim_IsNew(chr)) {
                    BtlCharSnd_PlayCommon(chr, BtlParam_GetDashSound(chr));
                    BtlChar_SetFlag(chr, 0xD1);
                    if (BtlAct_GetHeight_(chr) < 20.0f) {
                        BtlChar_SetFxBit(chr, 0x35);
                    }
                }
                rate = 1.0f;
                moving = 1;
                break;
            case 0x1A:
                if (BtlAnim_Advance(chr, 0)) {
                    BtlAct_Request(chr, 0xB);
                    BtlChar_GetPos(chr)->unk98 = rate;
                }
                moving = 0;
                rate = 1.0f - BtlAnim_GetProgress(chr);
                flag = 0;
                break;
        }
        if (moving) {
            BtlMove_Step(chr, 2, 1, 3, BtlMoveParam_GetSpeed(chr, 6), 10000.0f);
            BtlMove_ApplyGravity(chr);
            BtlChar_SetFlag(chr, 9);
            BtlChar_SetFlag(chr, 0x50);
            BtlChar_SetFlag(chr, 0x51);
            BtlChar_SetFxBit(chr, 4);
            BtlChar_SetFxBit(chr, 9);
            BtlChar_SetFxBit(chr, 0x3A);
        } else {
            BtlMove_Step(chr, flag ? 2 : 6, 6, 7, 0.0f, 0.9259258f);
            BtlMove_ApplyGravity(chr);
        }
        BtlMove_SetLeanX(chr, BtlChar_GetPos(chr)->speed * rate);
        BtlChar_SetFlag(chr, 0x42);
        BtlChar_SetFlag(chr, 0x43);
        BtlChar_SetFlag(chr, 0x44);
        BtlChar_SetFlag(chr, 0x45);
        BtlChar_SetFlag(chr, 0x46);
        switch (BtlAct_GetCurrent_(chr)) {
            case 5:
                BtlChar_SetFlag(chr, 0x47);
                break;
            case 6:
                BtlChar_SetFlag(chr, 0x48);
                break;
        }
    }
}

#ifdef PORT
/* BT3_TRACE_POS (part 138, testing; called from headless.c's BT3_TRACE_ANIM line): every fighter's action and position
   (x y z, whole units), all six in a 3 vs 3. */
void BtlChar_PortTracePos(void) {
    extern void BtlCharApi_GetBasePos(s32 objId, Vec4 *out);
    extern int Bt3TagTeam_GetRealObjId(int f);
    extern s32 BtlChar_GetCount(void);
    extern int printf(const char *, ...);
    s32 k;
    Vec4 p;
    for (k = 0; k < BtlChar_GetCount(); k++) {
        BtlCharApi_GetBasePos(Bt3TagTeam_GetRealObjId(k), &p);
        printf(" || f%d act %x pos %d %d %d", (int)k, (int)BtlAct_GetCurrent(BtlChar_Get(k)), (int)p.x, (int)p.y, (int)p.z);
    }
}
#endif