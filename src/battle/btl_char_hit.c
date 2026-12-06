#include "common.h"
#ifdef PORT
#include "bt3_matchstats.h" /* (part 291: the match summary's attribution hooks, read only) */
#endif
#include "bt3_tagteam.h" /* (part 127: TT_FIGHTER_MAX) */
#include "battle/btl_char_hit.h"
#ifdef PORT
#include "bt3_zcounter2.h"
#include "bt3_gameplay_rules.h"
#ifdef PORT
#include "bt3_newmech.h"
extern s32 BtlChar_GetFrame(void);
#endif
#include "bt3_trainer.h" /* (part 206, testing: BT3_TRAINER; read-only observer calls) */
#endif

/* Fighter hit resolution, 0x1C7B30-0x1CA6D0. The frame flow and the structures are in battle/btl_char_hit.h.
 *
 * Reading guide (everything below is what the matching C does; what the numbers mean in game terms is inferred):
 *
 * Attack record (0x30 bytes, fighter object + 0x920, indexed by the attack id BtlAtk_GetId; accessors at
 * 0x20D210..0x20DF60 are not decompiled, the offsets were read from their disassembly):
 *   +0x00 u32 flags (BtlAtk_GetFlags)      +0x04 u16 damage (BtlAtk_GetDamage)   +0x06 u16 guard damage (BtlAtk_GetGuardDamage)
 *   +0x08 u16 ki the defender pays on guard result 1 (BtlAtk_GetGuardKiCost)        +0x0A u16 ki gain (BtlAtk_GetKiGain)
 *   +0x10 u16 gain of fighter + 0xD80 (BtlAtk_GetUnk10)
 *   +0x12 u8 push speed on hit (BtlAtk_GetPushOnHit)    +0x13 u8 push speed on guard (BtlAtk_GetPushOnGuard)
 *   +0x15, +0x16 s8 launch angles (BtlAtk_GetLaunchAngleA, BtlAtk_GetLaunchAngleB)
 *   +0x17, +0x18 u8 shake power / time on hit (BtlAtk_GetShakePower, BtlAtk_GetShakeTime)
 *   +0x19, +0x1A u8 shake power / time on guard (BtlAtk_GetShakePowerB, BtlAtk_GetShakeTimeB)
 *   +0x1B..+0x1F, +0x21, +0x22 s8 reaction ids by defender state (BtlAtk_GetReaction..BtlAtk_GetReactionG)
 *   +0x20 s8 -> HitReact.unk4 (BtlAtk_GetReactionSub)     +0x23 s8 -> effect bit 0x1D on the defender (BtlAtk_GetHitFxKind)
 *   +0x26 s8 priority for trades (BtlAtk_GetPriority)
 *   +0x27..+0x2A s8 guard results (BtlAtk_GetGuardKindB, BtlAtk_GetGuardKindC, BtlAtk_GetGuardKindA, BtlAtk_GetGuardKindE; BtlAtk_GetBestGuardKind mixes)
 *   +0x2B s8 0 / 1 -> defender flag 0x66 / 0x67 on guard (BtlAtk_GetGuardFlagSel)
 *   +0x2C s8 armour levels the attack ignores (BtlAtk_GetUnk2C)
 *
 * Attack flags tested here (BtlAtk_GetFlags): 1 first hit can be evaded by level, 2 ignored by animation flag 0x200,
 * 4 can be absorbed by armour, 8 hits without facing the opponent, 0x10 can be timed-guarded, 0x20 BtlMove_AimVerticalAtOpponent,
 * 0x40 / 0x400000 defender held flags 0xE / 0x1E, 0x100 turns the defender, 0x200 attacker held flag 0x86,
 * 0x400 no hurt voice, 0x800 shakes the attacker's camera too, 0x1000 launch "back" value, 0x4000 throw that
 * parameter bit 0x4000 refuses, 0x10000..0x40000 effect bits 0x25..0x27, 0x80000 no effect bit 0x1B,
 * 0x100000 the level evasion costs 20000 ki, 0x200000 turn uses the attacker's pitch, 0x800000 two-way side step,
 * 0x1000000 defender flag 0x78, 0x2000000 no defender scale, 0x4000000 needs one more level to evade,
 * 0x8000000 no back-hit bonus, 0x10000000 push direction is towards the opponent instead of the facing.
 *
 * Random draws: only BtlChar_FrameMod (frame counter % n), four sites: the side-step direction in
 * BtlHit_CheckDodge (% 2 or % 3) and in BtlHit_CheckRush (% 2, twice). No BtlChar_Rand, rand() or Rand_* call.
 *
 * Health is changed in two places only, both through BtlMember_Damage (0x1CE630): guard damage in BtlHit_TestHit
 * (flags 0xC) and hit damage in BtlHit_ApplyHit.
 */

/* Fighter accessors and flags. */
extern s32 BtlChar_GetCount(void);
#ifdef PORT
/* (match setup, BT3_MATCH: a fighter absent from the fight (bt3_tagteam.c Bt3TagTeam_Absent) takes part in no test) */
extern int Bt3TagTeam_Absent(int f);
/* (part 198: also a fighter of a running connected sequence while another pair's sequence freezes, btl_char_mgr.c
   BtlChars_PortForeignSeqSkip; 0 on every other frame) */
extern s32 gBtlCollPortSkip;
#define HIT_ABSENT(i) (Bt3TagTeam_Absent(i) || ((i) >= 0 && (i) < 32 && ((gBtlCollPortSkip >> (i)) & 1)))
#else
#define HIT_ABSENT(i) 0
#endif
extern HitChr *BtlChar_Get(s32 i);
extern HitPose *BtlChar_GetPos(HitChr *chr);
extern HitObj *BtlChar_GetObj(HitChr *chr);
extern s32 BtlChar_IsFree(HitChr *chr);
extern s32 BtlChar_TestMemberUnk70(HitChr *chr);                 /* active member's gauge + 0x30 != 0 */
extern s32 BtlChar_TestFlag(HitChr *chr, s32 flag);
extern void BtlChar_SetFlag(HitChr *chr, s32 flag);
extern void BtlChar_SetHeldFlag(HitChr *chr, s32 flag);
extern void BtlChar_ClearFlag(HitChr *chr, s32 flag);
extern void BtlChar_SetFxBit(HitChr *chr, s32 bit);              /* one-frame effect / sound request bit */
extern s32 BtlChar_FrameMod(s32 n);                              /* frame counter % n */
extern void BtlChar_PlayVoice(HitChr *chr, s32 kind);
extern void BtlChar_Vibrate(HitChr *chr, f32 power, f32 seconds);
extern void BtlChar_AddStageTimer(f32 seconds);
extern void BtlChar_RaiseFirstClash(HitChr *chr);
extern void BtlCharSnd_PlayCommon(HitChr *chr, s32 id);
extern void ChrCam_AddShake(HitChr *chr, f32 power, f32 seconds);
extern s32 BtlInput_IsHeld(HitChr *chr, u32 mask);
extern s32 BtlInput_IsCmdHeld(HitChr *chr, u32 mask);
extern s32 BtlOpp_GetPlayer(HitChr *chr);                        /* the opponent's player index */
extern f32 BtlOpp_GetYaw(HitChr *chr);                           /* yaw of the direction to the opponent */
extern f32 BtlOpp_GetYawFromFacing(HitChr *chr);                 /* the same relative to the own facing */
extern s32 BtlMove_IsBlockedByOpponent(HitChr *chr);                           /* flags 0x5E / 0x5F and a height test: the bodies touch */
extern void BtlMove_SetImpulseYaw(HitChr *chr, f32 yaw, f32 speed);      /* push: velocity (sin yaw, 0, cos yaw) * speed */
extern void BtlMove_AimVerticalAtOpponent(HitChr *chr, s32 arg);

/* Animation state, action, team member. */
extern s32 BtlAnim_GetId(HitChr *chr);                           /* fighter + 0x974 */
extern u32 BtlAnim_GetFlags(s32 id);                             /* roster table 0, 0 when out of range */
extern s32 BtlAct_GetCurrent(HitChr *chr);
extern s32 BtlAct_GetCurrentClass(HitChr *chr);
extern s32 BtlAct_TestPoweredSkill(HitChr *chr, s32 mask);       /* flag 6 and parameter word & mask */
extern s32 BtlColl_GetGuardKind(HitChr *chr);                   /* animation ids 0xEC..0xF7 -> 1..5: used here as the guard kind */
extern s32 BtlColl_IsGuarding(HitChr *chr);                      /* that kind is 1..4 */
extern s32 BtlColl_StartThrow(HitChr *a, HitChr *b, s32 tech, u32 flags);
extern HitMember *BtlMember_GetActive(HitChr *chr);
extern HitGauge *BtlMember_GetActiveGauge(HitChr *chr);
extern void BtlMember_Damage(HitChr *chr, s32 amount, s32 flags);
extern void BtlMember_AddKi(HitChr *chr, s32 amount);
extern s32 BtlMember_HasKi(HitChr *chr, s32 amount);
extern s32 BtlMember_SpendKi(HitChr *chr, s32 amount, s32 force);
extern s32 BtlMember_IsKiEmpty(HitChr *chr);
extern void BtlMember_AddBlast(HitChr *chr, s32 amount);
extern s32 BtlMember_HasAbility(HitChr *chr, s32 ability);

/* The attacker's current attack and its record (see the table above). */
extern s32 BtlAtk_GetId(HitChr *chr);
extern s32 BtlAtk_GetFlags(HitChr *chr);
extern s32 BtlAtk_GetPriority(HitChr *chr);
extern s32 BtlAtk_GetDamage(HitChr *chr);
extern s32 BtlAtk_GetGuardDamage(HitChr *chr);
extern s32 BtlAtk_GetKiGain(HitChr *chr);
extern s32 BtlAtk_GetGuardKiCost(HitChr *chr);
extern s32 BtlAtk_GetUnk10(HitChr *chr);
extern s32 BtlAtk_GetReaction(HitChr *chr);
extern s32 BtlAtk_GetReactionB(HitChr *chr);
extern s32 BtlAtk_GetReactionC(HitChr *chr);
extern s32 BtlAtk_GetReactionD(HitChr *chr);
extern s32 BtlAtk_GetReactionE(HitChr *chr);
extern s32 BtlAtk_GetReactionSub(HitChr *chr);
extern s32 BtlAtk_GetReactionF(HitChr *chr);
extern s32 BtlAtk_GetReactionG(HitChr *chr);
extern f32 BtlAtk_GetPushOnHit(HitChr *chr);
extern f32 BtlAtk_GetPushOnGuard(HitChr *chr);
extern f32 BtlAtk_GetLaunchAngleA(HitChr *chr);
extern f32 BtlAtk_GetLaunchAngleB(HitChr *chr);
extern f32 BtlAtk_GetShakePower(HitChr *chr);
extern f32 BtlAtk_GetShakeTime(HitChr *chr);
extern f32 BtlAtk_GetShakePowerB(HitChr *chr);
extern f32 BtlAtk_GetShakeTimeB(HitChr *chr);
extern s32 BtlAtk_GetHitFxKind(HitChr *chr);
extern s32 BtlAtk_GetGuardKindA(HitChr *chr);
extern s32 BtlAtk_GetGuardKindB(HitChr *chr);
extern s32 BtlAtk_GetGuardKindC(HitChr *chr);
extern s32 BtlAtk_GetBestGuardKind(HitChr *chr);
extern s32 BtlAtk_GetGuardKindE(HitChr *chr);
extern s32 BtlAtk_GetGuardFlagSel(HitChr *chr);
extern s32 BtlAtk_GetUnk2C(HitChr *chr);

/* The fighter's parameter block (object + 0x91C). */
extern s32 BtlParam_GetFlags(HitChr *chr);                           /* flags, + 0x10 */
extern u32 BtlParam_GetFlags2(HitChr *chr);                           /* flags, + 0x14 */
extern s32 BtlParam_GetUnk2(HitChr *chr);                           /* byte + 2 */
extern f32 BtlParam_GetHitReactScale(HitChr *chr);                           /* float + 0x60 */
extern u32 BtlSuper_GetFlags(HitChr *chr, s32 tech);                 /* technique flags */
extern s32 BtlSkill_GetFrames(HitChr *chr, s32 dir);

/* Model objects and maths. */
extern f32 BtlCharApi_GetHeight(s32 objId);                             /* body size, obj + 0xFF4 */
extern f32 BtlCharApi_GetRadius(s32 objId);                             /* body radius */
extern void BtlCharApi_GetNodePos(s32 objId, s32 node, Vec4 *out);       /* world position of a model node */
extern s32 BtlObjAnim_QueryEvent(HitObj *obj, u64 a, s32 b, s32 c);
extern void Vec4_Sub(Vec4 *dst, Vec4 *a, Vec4 *b);
extern f32 Vec3_Length(Vec4 *v);
extern f32 BtlUtil_WrapAngle(f32 a);
extern f32 BtlUtil_LengthXZ(Vec4 *v);
extern s32 BtlUtil_Clamp(s32 v, s32 lo, s32 hi);

/* 1 when the attacker's facing yaw is within 90 degrees of the defender's model yaw (rot.y + unk64): both look the
 * same way, so an attacker that is facing the defender stands behind it. */
s32 BtlHit_IsFromBehind(HitChr *atk, HitChr *def) {
    HitPose *pd = BtlChar_GetPos(def);
    f32 ang = BtlUtil_WrapAngle(pd->rot.y + BtlChar_GetPos(def)->unk64);

    ang = BtlUtil_WrapAngle(ang - BtlChar_GetPos(atk)->yaw);
    if (__builtin_fabsf(ang) < 1.5707963f) {
        return 1;
    }
    return 0;
}

/* Voice kind 0..4 (BtlChar_PlayVoice) for the reaction id 1..49 a hit gives the defender; 0 for anything else. */
s32 BtlHit_GetVoiceKind(s32 reaction) {
    switch (reaction) {
    case 1: case 2: case 3: case 4: case 11: case 14: case 20: case 21: case 22:
    case 31: case 32: case 33: case 34: case 37: case 43: case 44: case 45: case 46: case 49:
        return 0;
    case 5: case 6: case 7: case 8: case 9: case 10: case 29: case 30: case 35: case 36:
    case 42: case 47: case 48:
        return 1;
    case 15: case 16: case 17: case 19:
        return 2;
    case 18: case 40: case 41:
        return 3;
    case 12: case 13: case 23: case 24: case 25: case 26: case 27: case 28: case 38: case 39:
        return 4;
    }
    return 0;
}

/* Number of the current hit of the attack: the model's hit counter (obj + 0xCAD) while the model has active hit
 * volumes (work + 0x18020 & 0xF000000), else the count of frames flag 0x65 ("contact by proximity") has been up,
 * else -1. */
s32 BtlHit_GetHitNo(HitChr *chr) {
    HitObj *obj = BtlChar_GetObj(chr);

    if (obj->work->unk18020 & 0xF000000) {
        return obj->hitNo;
    }
    if (BtlChar_TestFlag(chr, 0x65)) {
        return chr->status.contact;
    }
    return -1;
}

/* The effects of a hit that was guarded or deflected. result: 0 plain guard, 1 flag-0x40 guard, 2..4 the three timed
 * guards (flags 0x68..0x6A), 5 guard that costs the defender ki, 6 guard that pushes the attacker back and gives the
 * defender half a blast stock, 7 / 8 the same with hit-stop and a voice / flag 0x7B. No health is touched here. */
void BtlHit_ApplyGuard(HitChr *atk, HitChr *def, u32 result) {
    f32 scale;
    f32 power;
    f32 time;
    HitPose *pose;

#ifdef PORT
    {   /* (part 292b, testing; read only) BT3_TRACE_KI: each guard result, with the guard kind and the defender's ki */
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        if (getenv("BT3_TRACE_KI") != NULL) {
            printf("bt3: guard: fighter %d guards fighter %d's attack 0x%X: result %d (guard kind %d), ki %d, fight frame %d%c",
                   (int)def->side, (int)atk->side, (int)BtlAtk_GetId(atk), (int)result, (int)BtlColl_GetGuardKind(def),
                   (int)BtlMember_GetActiveGauge(def)->ki, (int)BtlChar_GetFrame(), 10);
        }
    }
#endif
    if (BtlAtk_GetFlags(atk) & 0x10000) {
        BtlChar_SetFxBit(atk, 0x25);
    }
    if (BtlAtk_GetFlags(atk) & 0x20000) {
        BtlChar_SetFxBit(atk, 0x26);
    }
    if (BtlAtk_GetFlags(atk) & 0x40000) {
        BtlChar_SetFxBit(atk, 0x27);
    }
    BtlChar_ClearFlag(atk, 0x8A);
    BtlChar_SetHeldFlag(atk, 0x5D);
#ifdef PORT
    Bt3MatchStats_Guard(atk, def, (s32)result); /* (part 291: timed guards 2..4, the counter Z 8; reads only) */
#endif
    switch (result) {
    case 1:
        BtlChar_SetFxBit(atk, 0x22);
        break;
    case 0:
    case 2:
    case 3:
    case 4:
        BtlChar_SetFxBit(atk, 0x1C);
        break;
    case 5:
        BtlChar_SetFlag(atk, 0x6C);
        BtlChar_SetHeldFlag(atk, 0x86);
        atk->unkD80 += 50000;
        if (atk->unkD80 > 100000) {
            atk->unkD80 = 100000;
        }
        break;
    case 6:
        BtlChar_SetFxBit(atk, 0x21);
        BtlChar_SetFlag(atk, 0x6F);
        break;
    case 7:
        BtlChar_SetFxBit(atk, 0x24);
        BtlChar_SetFlag(atk, 0x6F);
        atk->stopLen = 2;
        atk->stopDelay = 1;
        break;
    case 8:
        BtlChar_SetFxBit(atk, 0x21);
        BtlChar_SetFlag(atk, 0x6F);
        atk->stopLen = 2;
        atk->stopDelay = 1;
        break;
    }
    scale = 1.0f;
    switch (result) {
    case 0:
    case 1:
        break;
    case 2:
        BtlChar_SetFlag(def, 0x68);
        break;
    case 3:
        BtlChar_SetFlag(def, 0x69);
        break;
    case 4:
        BtlChar_SetFlag(def, 0x6A);
        break;
    case 5:
        BtlChar_SetFxBit(def, 0x20);
        BtlChar_SetFlag(def, 0x6D);
        BtlMember_SpendKi(def, BtlAtk_GetGuardKiCost(atk), 0);
        if (BtlMember_IsKiEmpty(def)) {
            BtlChar_SetHeldFlag(def, 0xBE);
        }
        scale = 0.5f;
        break;
    case 6:
        BtlChar_SetFlag(def, 0x6E);
        BtlMember_AddBlast(def, 50000);
        scale = 0.5f;
        break;
    case 7:
        BtlChar_SetFlag(def, 0x70);
        BtlChar_PlayVoice(def, 0x12);
        def->stopLen = 3;
        def->stopDelay = 0;
        break;
    case 8:
        BtlChar_SetFlag(def, 0x7B);
        def->stopLen = 3;
        def->stopDelay = 0;
#ifdef PORT
        {   /* (part 63, the PS2 mod's patch 78: the counter Z answers the fighter that struck: they target each other before the
               counter's action starts, so its vanishing attack goes to that fighter, bt3_tagteam.c) */
            extern void Bt3TagTeam_CounterPair(int def, int atk, int kind);
            Bt3TagTeam_CounterPair(def->side, atk->side, 0);
        }
        if (Bt3NewMech_Get()->zcKiGain > 0) { /* (part 62, mechanic 4: each counter Z gives its fighter 1 bar of ki) */
            s32 before = BtlMember_GetActiveGauge(def)->ki;
            BtlMember_AddKi(def, Bt3NewMech_Get()->zcKiGain);
            if (Bt3NewMech_Trace()) {
                extern int printf(const char *, ...);
                printf("bt3: newmech: fighter %d's counter Z on fighter %d: ki %d -> %d, fight frame %d%c", (int)def->side,
                       (int)atk->side, (int)before, (int)BtlMember_GetActiveGauge(def)->ki, (int)BtlChar_GetFrame(), 10);
            }
        } else if (Bt3NewMech_Trace()) {
            extern int printf(const char *, ...);
            printf("bt3: newmech: fighter %d's counter Z on fighter %d (no ki given), fight frame %d%c", (int)def->side,
                   (int)atk->side, (int)BtlChar_GetFrame(), 10);
        }
#endif
        break;
    }
    pose = BtlChar_GetPos(atk);
    BtlMove_SetImpulseYaw(def, pose->yaw, BtlAtk_GetPushOnGuard(atk) * scale);
    switch (BtlAtk_GetGuardFlagSel(atk)) {
    case 0:
        BtlChar_SetFlag(def, 0x66);
        break;
    case 1:
        BtlChar_SetFlag(def, 0x67);
        break;
    }
    power = BtlAtk_GetShakePowerB(atk);
    time = BtlAtk_GetShakeTimeB(atk);
    if (BtlAtk_GetFlags(atk) & 0x800) {
        ChrCam_AddShake(atk, power, time);
    }
    ChrCam_AddShake(def, power, time);
    BtlChar_Vibrate(atk, power * 0.5f, time * 0.5f);
    BtlChar_Vibrate(def, power * 0.5f, time * 0.5f);
}

#ifdef PORT
/* Tag Team (playtest 2026-11-09b C1/C2, owner's rule R9; the PS2 mod's patches 39/41): an area wave by proximity (attacker
   flag 0x4A, the full ki charge; 0x4B, the escape / counter wave) reaches every ENEMY within its range, whoever is
   targeted, and never an ally. The original tested only the opponent and, through "contact" (0x65), hit the target.
   sPortNearMask[a]: bit b = enemy fighter b was within a's wave range this frame (game state). */
static s32 sPortNearMask[TT_FIGHTER_MAX];
static s32 sPortAreaMain[TT_FIGHTER_MAX] = {-1, -1, -1, -1, -1, -1}; /* (this frame's wave hit: the fighter that took its main hit, -1 none) */
extern int Bt3TagTeam_Enabled(void), Bt3TagTeam_IsOut(int i), Bt3TagTeam_IsShielded(int who, int by);
extern int Bt3TagTeam_Foes(int a, int b); /* (part 125) */
#define BTLHIT_PORT_AREA() (Bt3TagTeam_Enabled() && BtlChar_GetCount() > 2)
#endif

/* Attacker flags 0x4A / 0x4B: raise "contact" (0x65) when the opponent's node 3 is within 5 (0x4A) or 2 (0x4B)
 * body sizes, clamped to 20..150. Always returns 0. */
s32 BtlHit_CheckNear(HitChr *a, HitChr *b) {
    Vec4 pa;
    Vec4 pb;
    Vec4 d;
    f32 range;

    if (BtlChar_TestFlag(b, 0x42)) {
        return 0;
    }
#ifdef PORT
    if (BTLHIT_PORT_AREA() && (!Bt3TagTeam_Foes(a->side, b->side) || Bt3TagTeam_IsOut(b->side))) {
        return 0; /* (an ally, or a knocked-out fighter: not reached) */
    }
#endif
    if (BtlChar_TestFlag(a, 0x4A)) {
        range = BtlCharApi_GetHeight(a->objId) * 5.0f;
    } else if (BtlChar_TestFlag(a, 0x4B)) {
        range = BtlCharApi_GetHeight(a->objId) * 2.0f;
    } else {
        return 0;
    }
    if (range < 20.0f) {
        range = 20.0f;
    }
    if (150.0f < range) {
        range = 150.0f;
    }
    BtlCharApi_GetNodePos(a->objId, 3, &pa);
    BtlCharApi_GetNodePos(b->objId, 3, &pb);
    Vec4_Sub(&d, &pa, &pb);
    if (Vec3_Length(&d) < range) {
        BtlChar_SetFlag(a, 0x65);
#ifdef PORT
        if (BTLHIT_PORT_AREA() && a->side >= 0 && a->side < TT_FIGHTER_MAX && b->side >= 0 && b->side < TT_FIGHTER_MAX) { /* (part 130) */
            sPortNearMask[a->side] |= 1 << b->side;
            return 0; /* (0x4B is cleared once every enemy was tested, BtlHit_CheckProximityAll) */
        }
#endif
        if (BtlChar_TestFlag(a, 0x4B)) {
            BtlChar_ClearFlag(a, 0x4B);
        }
    }
    return 0;
}

/* Bit index of the active member's model form: costume * 2 + (variant != 0). The original inlined a helper here. */
static inline s32 BtlHit_FormIndex(s32 n, HitGauge *g) {
    return n * 2 + (g->variant != 0);
}

/* Attacker flags 0x4C / 0x4D (direction 0 / 1): a grab attempt within 100 units. Fails against flag 0x42, a form
 * whose parameter bit (0x1000000 << form) is set, flag 0x137, or from behind (animation flag 0x800: when 0x8000 is
 * set). On success fills the defender's reaction block (reaction 9, or 0xE with animation flag 0x800). */
s32 BtlHit_CheckGrab(HitChr *a, HitChr *b) {
    Vec4 pa;
    Vec4 pb;
    Vec4 d;
    s32 dir;
    s32 n;
    f32 range;
    u32 flags;
    s32 t;
    HitGauge *g;
    s32 is800;

    if (BtlChar_TestFlag(b, 0x42)) {
        return 0;
    }
#ifdef PORT
    {   /* (6b: a grab only takes an enemy, and its target first: BtlHit_CheckProximityAll tries every ordered pair) */
        extern int Bt3TagTeam_Enabled(void);
        extern int Bt3TagTeam_GetOpponent(int fighterIndex);
        extern int Bt3TagTeam_IsOut(int fighterIndex);
        if (Bt3TagTeam_Enabled()) {
            s32 tg = Bt3TagTeam_GetOpponent(a->side);
            if (!Bt3TagTeam_Foes(a->side, b->side)) { /* (part 125: the free-for-all has no allies) */
                return 0;
            }
            if (b->side != tg && !Bt3TagTeam_IsOut(tg)) {
                Vec4 pt;
                extern s32 BtlChar_GetObjId(s32 i);
                BtlCharApi_GetNodePos(a->objId, 3, &pa);
                BtlCharApi_GetNodePos(BtlChar_GetObjId(tg), 3, &pt);
                Vec4_Sub(&d, &pa, &pt);
                if (Vec3_Length(&d) <= 100.0f) {
                    return 0; /* (the target is in reach too: it is the one grabbed) */
                }
            }
        }
    }
#endif
    dir = -1;
    if (BtlChar_TestFlag(a, 0x4C)) {
        dir = 0;
    }
    if (BtlChar_TestFlag(a, 0x4D)) {
        dir = 1;
    }
    if (dir < 0) {
        return 0;
    }
    BtlChar_ClearFlag(a, 0x4C);
    BtlChar_ClearFlag(a, 0x4D);
    n = BtlMember_GetActive(b)->costume;
    n = BtlHit_FormIndex(n, BtlMember_GetActiveGauge(b));
    if (BtlParam_GetFlags(b) & (0x1000000 << n)) {
        return 0;
    }
    if (BtlChar_TestFlag(b, 0x137)) {
        return 0;
    }
    range = 100.0f;
    BtlCharApi_GetNodePos(a->objId, 3, &pa);
    BtlCharApi_GetNodePos(b->objId, 3, &pb);
    Vec4_Sub(&d, &pa, &pb);
    if (range < Vec3_Length(&d)) {
        return 0;
    }
    flags = BtlAnim_GetFlags(BtlAnim_GetId(b));
    is800 = flags & 0x800;
    t = flags & 0x8000;
    if (!is800) {
        t = BtlHit_IsFromBehind(a, b);
    }
    if (t) {
        t = 0;
        goto end;
    }
    t = BtlSkill_GetFrames(a, dir);
    b->react.back = 0;
    b->react.unk48 = t;
    b->react.yaw = BtlChar_GetPos(a)->yaw;
    BtlChar_PlayVoice(b, 0);
    if (is800) {
        b->react.reaction = 0xE;
    } else {
        b->react.reaction = 9;
    }
    BtlChar_ClearFlag(b, 5);
#ifdef PORT
    {   /* (6b: the grab pairs its two fighters as each other's target and starts a connected sequence: the victim's
           side of the throw takes its animations from its own opponent, Bt3TagTeam_SetPair) */
        extern void Bt3TagTeam_SetPair(int a, int b);
        Bt3TagTeam_SetPair(a->side, b->side);
    }
#endif
    t = 1;
end:
    return t;
}

/* Returns 1. No caller found. */
s32 BtlHit_Stub(void) {
    return 1;
}

/* Attacker flag 0x4F: raise "contact" (0x65) when BtlMove_IsBlockedByOpponent says so or the two bodies overlap (flat distance
 * below 1.2 * both radii and the height difference inside 1.2 * both body sizes). Returns whether it did. */
s32 BtlHit_CheckTouch(HitChr *a, HitChr *b) {
    Vec4 d;
    f32 h[2];
    f32 k;
    s32 hit;
    f32 dist;
    HitPose *pb;

    if (BtlChar_TestFlag(b, 0x42)) {
        return 0;
    }
    if (!BtlChar_TestFlag(a, 0x4F)) {
        return 0;
    }
    k = 1.2f;
    hit = BtlMove_IsBlockedByOpponent(a) != 0;
    pb = BtlChar_GetPos(b);
    Vec4_Sub(&d, &pb->pos, &BtlChar_GetPos(a)->pos);
    dist = BtlUtil_LengthXZ(&d);
    dist -= BtlCharApi_GetRadius(a->objId) * k;
    dist -= BtlCharApi_GetRadius(b->objId) * k;
    if (dist < 0.0f) {
        h[0] = BtlCharApi_GetHeight(a->objId) * k;
        h[1] = BtlCharApi_GetHeight(b->objId) * k;
        if (-h[0] < d.y && d.y < h[1]) {
            hit = 1;
        }
    }
    if (hit) {
        BtlChar_SetFlag(a, 0x65);
        BtlChar_ClearFlag(a, 0x4F);
    }
    return hit;
}

/* 1 when the attack cannot touch the defender at all: attacker flag 0xBA, defender flag 0x42 (0x43 for attack 0x55),
 * or attack 0x56 from behind (or against animation flags 0x800 + 0x8000). */
s32 BtlHit_IsVoid(HitChr *atk, HitChr *def) {
    s32 k = BtlAtk_GetId(atk);
    s32 behind;
    u32 flags;

    if (BtlChar_TestFlag(atk, 0xBA)) {
        return 1;
    }
    if (k == 0x55) {
        if (BtlChar_TestFlag(def, 0x43)) {
            return 1;
        }
    } else {
        if (BtlChar_TestFlag(def, 0x42)) {
            return 1;
        }
    }
    behind = BtlHit_IsFromBehind(atk, def);
    flags = BtlAnim_GetFlags(BtlAnim_GetId(def));
    if (BtlAtk_GetId(atk) == 0x56) {
        if (flags & 0x800) {
            if (flags & 0x8000) {
                return 1;
            }
        }
        if (behind) {
            return 1;
        }
    }
    return 0;
}

#ifdef PORT
/* Part 62, "New mechanics" (port/src/bt3_newmech.c; the design of the PS2 ISO's patch 121 B + the no-ki dodge block, gated
   as its patches 155 / 157 / 277): */

/* A vanish war's blow: the evasion attacks 0x89..0x8C (BtlAct_GetEvasionAttack, after a counter Z or a paid vanish) with the
   charged flag 0x100000 (the ISO's test: action 0x89..0x8C + 0x100000). */
static s32 BtlHit_PortWarBlow(HitChr *atk) {
    return (u32)(BtlAct_GetCurrent(atk) - 0x89) <= 3 && (BtlAtk_GetFlags(atk) & 0x100000) != 0;
}

/* Mechanic 2: the defender answers a war blow with Up + Square (its counter-Z window open, +0x1070 > 0) and no Circle in time
   (the Circle dodge of BtlHit_CheckDodge would not take it), on the blow's first hit, while not already in an animation the
   original counter Z takes (flags 0x31: there the original path does it). It becomes a real counter Z (BtlHit_CheckGuard). */
static s32 BtlHit_PortWarCounter(HitChr *atk, HitChr *def) {
    s32 lvl;
    u32 flags;

    if (!Bt3NewMech_Get()->warZCounter || !BtlHit_PortWarBlow(atk) || def->unk1070 <= 0 || BtlChar_GetObj(atk)->hitNo != 0) {
        return 0;
    }
    flags = BtlAtk_GetFlags(atk);
    lvl = def->unk1068 - ((flags & 0x4000000) ? 1 : 0);
    if (lvl > 0 && (flags & 1) && BtlHit_GetHitNo(atk) == 0) {
        return 0; /* (Circle in time: the vanish, as the original) */
    }
    if (BtlAnim_GetFlags(BtlAnim_GetId(def)) & 0x31) {
        return 0;
    }
    return 1;
}

/* Mechanic 3: a Circle dodge needs the vanish's ki (1 bar) against a war blow or a Dragon Homing blow (X 0x53..0x57,
   Triangle 0x5A..0x5D). Without it the Circle does nothing and the blow lands. */
static s32 BtlHit_PortDodgeNeedsKi(HitChr *atk, HitChr *def) {
    s32 act;

    if (!Bt3NewMech_Get()->vanishNeedsKi || BtlMember_HasKi(def, Bt3NewMech_Get()->vanishKi)) {
        return 0;
    }
    act = BtlAct_GetCurrent(atk);
    return BtlHit_PortWarBlow(atk) || (u32)(act - 0x53) <= 4 || (u32)(act - 0x5A) <= 3;
}

/* Test hooks (testing only, read once): BT3_TEST_ZC=<f> fighter f presses Up + Square just in time for every blow it gets,
   BT3_TEST_DODGE=<f> the same with Circle, BT3_TEST_NOKI=<f> fighter f has no ki whenever it is hit. */
static void BtlHit_PortTestDefender(HitChr *def) {
    extern char *getenv(const char *name);
    extern int atoi(const char *s);
    static s32 zc = -2, dodge = -2, noKi = -2;
    if (zc == -2) {
        zc = getenv("BT3_TEST_ZC") != NULL ? atoi(getenv("BT3_TEST_ZC")) : -1;
        dodge = getenv("BT3_TEST_DODGE") != NULL ? atoi(getenv("BT3_TEST_DODGE")) : -1;
        noKi = getenv("BT3_TEST_NOKI") != NULL ? atoi(getenv("BT3_TEST_NOKI")) : -1;
    }
    {   /* (part entren15, round 3) the training menu's "Afterimage bug vs Z Counter" practice: its rival counters every
           blow (port/src/bt3_trainer.c Bt3Trainer_AutoZc: 0 in any other fight) */
        extern int Bt3Trainer_AutoZc(void *def);
        if ((def->side == zc || Bt3Trainer_AutoZc(def)) && def->unk1070 <= 0) {
            def->unk1070 = 1;
        }
    }
    if (def->side == dodge && def->unk1068 <= 0) {
        def->unk1068 = 4;
    }
    if (def->side == noKi) {
        BtlMember_GetActiveGauge(def)->ki = 0;
    }
}
#endif

/* Automatic evasion. With the defender free, not flagged 0x5A and in an animation with flags 0xB1 (or flag 0x200000
 * with the hit counter condition / flag 0x60): the attack is avoided when the defender's level (+0x1068) beats the
 * attack and it is its first hit, or a counter at +0xE00 / +0xE04 is left (one is used up), or flags 0x56 / 0x57 are
 * up. The side step is chosen by held direction, else by BtlChar_FrameMod. A second path (flag 0x4E and parameter
 * bit 0x80, frontal, attack id below 11) answers with flags 0x7D / 0x7E and costs the attacker 2000 ki. */
s32 BtlHit_CheckDodge(HitChr *atk, HitChr *def) {
    u32 flags;
    u32 st;
    s32 lvl;
    s32 half;
    s32 on;
    s32 done;
    s32 strike;
    s32 free;
    s32 counted;
    s32 paid;
    s32 dir;

#ifdef PORT
    BtlHit_PortTestDefender(def);
#endif
    if (!BtlChar_IsFree(def)) {
        return 0;
    }
    if (BtlChar_TestFlag(def, 0x5A)) {
        return 0;
    }
#ifdef PORT
    if (BtlHit_PortWarCounter(atk, def)) {
        return 0; /* (part 62, mechanic 2: no dodge of any kind; BtlHit_CheckGuard makes it a counter Z) */
    }
#endif
    st = BtlAnim_GetFlags(BtlAnim_GetId(def));
    on = 0;
    if (st & 0xB1) {
        on = 1;
    }
    if (st & 0x200000) {
        s32 d = BtlChar_GetObj(def)->hitNo;
        d ^= ~BtlChar_GetObj(def)->unkCAC;
        if (d == 0) {
            on = 1;
        }
        if (BtlChar_TestFlag(def, 0x60)) {
            on = 1;
        }
    }
    if (on) {
        flags = BtlAtk_GetFlags(atk);
        done = 0;
        strike = 0;
        free = 0;
        counted = 0;
        paid = 0;
        lvl = def->unk1068;
        half = 0;
        if (flags & 0x4000000) {
            half = 1;
        }
        lvl -= half;
#ifdef PORT
        if (lvl > 0 && (flags & 1) && BtlHit_GetHitNo(atk) == 0 && BtlHit_PortDodgeNeedsKi(atk, def)) {
            /* (part 62, mechanic 3: the Circle does nothing without 1 bar against a war / Dragon Homing blow) */
            if (Bt3NewMech_Trace()) {
                extern int printf(const char *, ...);
                printf("bt3: newmech: fighter %d's Circle refused, no ki (%d) against fighter %d's action 0x%X, fight frame %d%c",
                       (int)def->side, (int)BtlMember_GetActiveGauge(def)->ki, (int)atk->side, (int)BtlAct_GetCurrent(atk),
                       (int)BtlChar_GetFrame(), 10);
            }
            lvl = 0;
        }
#endif
        if (lvl > 0 && (flags & 1) && BtlHit_GetHitNo(atk) == 0) {
            BtlChar_SetFlag(def, 0x12C);
            done = 1;
            free = 1;
            if (flags & 0x100000) {
                paid = BtlMember_HasKi(def, 20000) != 0;
            }
        }
#ifdef PORT
        if ((flags & 1) && BtlHit_GetHitNo(atk) == 0) { /* (part 206: a blow the melee vanish could take; read only) */
            Bt3Trainer_Contact(BT3T_VANISH, atk, def, done, half);
        }
#endif
        if (!done) {
            if (def->dodges > 0) {
                def->dodges--;
                done = 1;
                counted = 1;
            }
            if (def->dodgesB > 0) {
                def->dodgesB--;
                done = 1;
                strike = 1;
                counted = 1;
            }
            if (BtlChar_TestFlag(def, 0x56)) {
                done = 1;
                counted = 1;
            }
            if (BtlChar_TestFlag(def, 0x57)) {
                done = 1;
            }
        }
        if (done) {
#ifdef PORT
            Bt3MatchStats_Evade(atk, def); /* (part 291: the blow was dodged; reads only) */
            if (Bt3NewMech_Trace()) { /* (testing: every dodge of a war / Dragon Homing blow) */
                s32 a = BtlAct_GetCurrent(atk);
                if (BtlHit_PortWarBlow(atk) || (u32)(a - 0x53) <= 4 || (u32)(a - 0x5A) <= 3) {
                    extern int printf(const char *, ...);
                    printf("bt3: newmech: fighter %d dodged fighter %d's action 0x%X (paid %d, ki %d), fight frame %d%c", (int)def->side,
                           (int)atk->side, (int)a, (int)paid, (int)BtlMember_GetActiveGauge(def)->ki, (int)BtlChar_GetFrame(), 10);
                }
            }
            if (free) { /* (part 63: a Circle vanish / dodge answers the fighter that struck: they target each other, bt3_tagteam.c) */
                extern void Bt3TagTeam_CounterPair(int def, int atk, int kind);
                Bt3TagTeam_CounterPair(def->side, atk->side, 1);
            }
#endif
            if (paid) {
                BtlChar_SetFlag(def, 0x7C);
                BtlMember_SpendKi(def, 20000, 0);
            } else if (strike) {
                BtlChar_SetFlag(def, 0x77);
            } else {
                if (flags & 0x800000) {
                    dir = BtlChar_FrameMod(2);
                    if (BtlInput_IsHeld(def, 0x40)) {
                        dir = 0;
                    }
                    if (BtlInput_IsHeld(def, 0x80)) {
                        dir = 1;
                    }
                } else {
                    dir = BtlChar_FrameMod(3);
                    if (BtlInput_IsHeld(def, 0x40)) {
                        dir = 0;
                    }
                    if (BtlInput_IsHeld(def, 0x80)) {
                        dir = 1;
                    }
                    if (BtlInput_IsHeld(def, 0x20)) {
                        dir = 2;
                    }
                }
                switch (dir) {
                case 0:
                    BtlChar_SetFlag(def, 0x74);
                    break;
                case 1:
                    BtlChar_SetFlag(def, 0x75);
                    break;
                case 2:
                    BtlChar_SetFlag(def, 0x76);
                    break;
                }
                if (flags & 0x1000000) {
                    BtlChar_SetFlag(def, 0x78);
                }
            }
            if (free && BtlMember_HasAbility(def, 0x21)) {
                BtlMember_AddBlast(def, 100000);
            }
            if (counted) {
                switch (def->unkE0C) {
                case 0:
                    BtlChar_SetFlag(def, 0xDE);
                    break;
                case 1:
                    BtlChar_SetFlag(def, 0xDF);
                    break;
                }
            }
            return 1;
        }
    }
    if (BtlChar_TestFlag(def, 0x4E) && (BtlParam_GetFlags2(def) & 0x80) && BtlParam_GetUnk2(atk) != 4 &&
        !BtlHit_IsFromBehind(atk, def) && (u32)BtlAtk_GetId(atk) < 0xB) {
        BtlChar_SetFlag(def, 0x7D);
        BtlChar_SetFlag(atk, 0x7E);
        if (BtlChar_GetObj(atk)->hitNo == 0) {
            BtlMember_SpendKi(atk, 2000, 0);
        }
        return 1;
    }
    return 0;
}

/* 1 when the defender's animation has flag 0x200 and the attack has flag 2: the hit is ignored. */
s32 BtlHit_CheckArmor(HitChr *atk, HitChr *def) {
    s32 ret;

    if (!(BtlAnim_GetFlags(BtlAnim_GetId(def)) & 0x200)) {
        return 0;
    }
    ret = 0;
    if (BtlAtk_GetFlags(atk) & 2) {
        ret = 1;
    }
    return ret;
}

/* Defender flag 0x59 or 0x53: the attacker gets flag 0x6F (pushed back) and the hit is ignored. */
s32 BtlHit_CheckRepel(HitChr *atk, HitChr *def) {
    if (BtlChar_TestFlag(def, 0x59) || BtlChar_TestFlag(def, 0x53)) {
        BtlChar_SetFlag(atk, 0x6F);
        return 1;
    }
    return 0;
}

/* Guard resolution. *full is 0 only for the level-based counter (reaction 8), which takes no chip damage. Returns 1
 * when the hit was guarded in some way (BtlHit_ApplyGuard has run), 0 when it goes through. */
s32 BtlHit_CheckGuard(HitChr *atk, HitChr *def, s32 *full) {
    s32 guard;
    s32 res;

    *full = 1;
    if (!BtlChar_IsFree(def)) {
        return 0;
    }
    guard = BtlColl_GetGuardKind(def);
#ifdef PORT
    if (BtlHit_PortWarCounter(atk, def)) {
        /* (part 62, mechanic 2: Up + Square against a vanish war's blow = the real counter Z, the fighter's own counter
           (flag 0x7B -> action 0x39), not a vanish; the war's damage escalation starts again for both: +0xD88) */
        if (Bt3NewMech_Trace()) {
            extern int printf(const char *, ...);
            printf("bt3: newmech: fighter %d's counter Z against fighter %d's war blow (action 0x%X, escalation %d + %d), fight frame %d%c",
                   (int)def->side, (int)atk->side, (int)BtlAct_GetCurrent(atk), (int)atk->unkD88, (int)def->unkD88,
                   (int)BtlChar_GetFrame(), 10);
        }
        atk->unkD88 = 0;
        def->unkD88 = 0;
        BtlHit_ApplyGuard(atk, def, 8);
        *full = 0;
        Bt3Trainer_Contact(BT3T_ZC, atk, def, 1, 0); /* (part 206: read only) */
        return 1;
    }
#endif
    if (BtlChar_GetObj(atk)->hitNo == 0 && (BtlAnim_GetFlags(BtlAnim_GetId(def)) & 0x31) && def->unk1070 > 0) {
        BtlHit_ApplyGuard(atk, def, 8);
        *full = 0;
#ifdef PORT
        Bt3Trainer_Contact(BT3T_ZC, atk, def, 1, 0); /* (part 206: the counter Z, guard result 8; read only) */
#endif
        return 1;
    }
#ifdef PORT
    if (BtlChar_GetObj(atk)->hitNo == 0 && (BtlAnim_GetFlags(BtlAnim_GetId(def)) & 0x31)) {
        Bt3Trainer_Contact(BT3T_ZC, atk, def, 0, 0); /* (part 206: a blow the counter Z could take, window closed) */
    }
#endif
    if (guard != 6) {
        if (BtlHit_IsFromBehind(atk, def)) {
            return 0;
        }
    }
    if (BtlChar_TestFlag(def, 0x40) && (u32)BtlAtk_GetId(atk) < 0xB) {
        BtlHit_ApplyGuard(atk, def, 1);
        return 1;
    }
    if (BtlChar_TestFlag(def, 0x41) && (BtlAtk_GetFlags(atk) & 0x10) && BtlInput_IsCmdHeld(def, 0x10)) {
        if (BtlInput_IsHeld(def, 0x10)) {
            switch (BtlAtk_GetGuardKindB(atk)) {
            case 0:
            case 2:
                BtlHit_ApplyGuard(atk, def, 2);
                return 1;
            }
        } else if (BtlInput_IsHeld(def, 0x20)) {
            switch (BtlAtk_GetGuardKindC(atk)) {
            case 0:
            case 2:
                BtlHit_ApplyGuard(atk, def, 3);
                return 1;
            }
        } else {
            switch (BtlAtk_GetGuardKindA(atk)) {
            case 0:
            case 2:
                BtlHit_ApplyGuard(atk, def, 4);
                return 1;
            }
        }
    }
    if (guard == 0) {
        return 0;
    }
    res = 0;
    switch (guard) {
    case 1:
        res = BtlAtk_GetGuardKindA(atk);
        break;
    case 2:
        res = BtlAtk_GetGuardKindB(atk);
        break;
    case 3:
        res = BtlAtk_GetGuardKindC(atk);
        break;
    case 5:
        res = BtlAtk_GetGuardKindE(atk);
        break;
    case 4:
        res = BtlAtk_GetBestGuardKind(atk);
        break;
    case 6:
        res = 0;
        break;
    }
    if (res == 3) {
        return 0;
    }
    switch (res) {
    case 0:
        BtlHit_ApplyGuard(atk, def, 0);
        break;
    case 1:
        BtlHit_ApplyGuard(atk, def, 5);
        break;
    case 2:
        BtlHit_ApplyGuard(atk, def, 6);
        break;
    case 4:
        BtlHit_ApplyGuard(atk, def, 7);
        break;
    }
    return 1;
}

/* Attack 0x55 only (a throw): 1 when it fails. Against parameter byte 4, or parameter bit 0x4000 with attack flag
 * 0x4000, the attacker gets flag 0x7A; a free defender in a 0x31 animation that is facing the attacker and has a
 * level at +0x1078 also gets 0x79 (the break). */
s32 BtlHit_CheckThrowBreak(HitChr *atk, HitChr *def) {
    u32 st;

    if (BtlAtk_GetId(atk) != 0x55) {
        return 0;
    }
    if (BtlParam_GetUnk2(def) == 4) {
        BtlChar_SetFlag(atk, 0x7A);
        BtlCharSnd_PlayCommon(def, 0x44);
        BtlChar_PlayVoice(atk, 0);
        return 1;
    }
    if ((BtlParam_GetFlags(def) & 0x4000) && (BtlAtk_GetFlags(atk) & 0x4000)) {
        BtlChar_SetFlag(atk, 0x7A);
        BtlCharSnd_PlayCommon(def, 0x44);
        BtlChar_PlayVoice(atk, 0);
        return 1;
    }
    if (!BtlChar_IsFree(def)) {
        return 0;
    }
    st = BtlAnim_GetFlags(BtlAnim_GetId(def));
    if ((st & 0x31) && !(st & 0x800) && !BtlHit_IsFromBehind(atk, def) && def->unk1078 > 0) {
        BtlChar_SetFlag(atk, 0x7A);
        BtlChar_SetFlag(def, 0x79);
        BtlCharSnd_PlayCommon(def, 0x44);
        BtlChar_PlayVoice(atk, 0);
        BtlChar_PlayVoice(def, 0x11);
#ifdef PORT
        Bt3Trainer_Contact(BT3T_THROW, atk, def, 1, 0); /* (part 206: the throw break; read only) */
        Bt3MatchStats_ThrowBreak(atk, def); /* (part 291; reads only) */
#endif
        return 1;
    }
#ifdef PORT
    if ((st & 0x31) && !(st & 0x800) && !BtlHit_IsFromBehind(atk, def)) {
        Bt3Trainer_Contact(BT3T_THROW, atk, def, 0, 0); /* (part 206: a throw the break could stop, window closed) */
    }
#endif
    return 0;
}

/* Start of the hit step for one fighter: reaction id back to 1, and "this hit was handled" (0x60) is dropped when
 * the model's hit counter changed. A counter that ends without having been handled raises held flag 0x5C. */
void BtlHit_BeginFrame(HitChr *chr) {
    HitStatus *st = &chr->status;
    HitReact *react = &chr->react;
    HitObj *obj = BtlChar_GetObj(chr);

    react->reaction = 1;
    if (BtlChar_TestFlag(chr, 0x2B)) {
        BtlChar_ClearFlag(chr, 0x60);
    }
    if (obj->hitNo >= 0) {
        if (st->lastHitNo != obj->hitNo) {
            BtlChar_ClearFlag(chr, 0x60);
        }
    } else {
        if (st->lastHitNo >= 0) {
            if (!BtlChar_TestFlag(chr, 0x60) && !BtlChar_TestFlag(chr, 0x2B) && obj->hitNo == ~obj->unkCAC) {
                BtlChar_SetHeldFlag(chr, 0x5C);
            }
        }
        BtlChar_ClearFlag(chr, 0x60);
    }
    st->lastHitNo = obj->hitNo;
}

/* Two fighters that both carry flag 0x47 (or a 0x47 / 0x48 mix) and touch: both get flag 0x61 (0x62 for a mix),
 * hit-stop and the "struck" flags 0x44..0x46. Returns 1, which ends the hit step for this frame. */
s32 BtlHit_CheckClash(void) {
    s32 i;

    for (i = 0; i < BtlChar_GetCount(); i++) {
        HitChr *a = BtlChar_Get(i);
        HitChr *b = BtlChar_Get(BtlOpp_GetPlayer(a));

#ifdef PORT
        if (HIT_ABSENT(i) || HIT_ABSENT(BtlOpp_GetPlayer(a))) {
            continue;
        }
        /* Tag Team (playtest 2026-11-09b, as the PS2 mod): a clash of blows only between two fighters that target
           each other. Fighter 1 rushing at fighter 0 while 0 rushed at 1 but targeted 3 started a clash whose pair
           the clash code (pairs by target) never formed: fighter 1 stayed in the clash action. */
        {
            extern int Bt3TagTeam_Enabled(void);
            if (Bt3TagTeam_Enabled() && BtlOpp_GetPlayer(b) != i) {
                if (BtlChar_TestFlag(a, 3) && BtlChar_TestFlag(a, 0x47) && BtlChar_TestFlag(b, 0x47) &&
                    BtlMove_IsBlockedByOpponent(a)) {
                    extern char *getenv(const char *);
                    extern int printf(const char *, ...);
                    if (getenv("BT3_TRACE_SEQ") != NULL) { /* (testing) */
                        printf("bt3: clash: fighters %d and %d not targeting each other: no clash%c", (int)i,
                               (int)BtlOpp_GetPlayer(a), 10);
                    }
                }
                continue;
            }
        }
#endif
        if (BtlChar_TestFlag(a, 3)) {
            s32 same = 0;
            s32 mixed;

            if (BtlChar_TestFlag(a, 0x47) && BtlChar_TestFlag(b, 0x47)) {
                same = 1;
            }
            mixed = 0;
            if (BtlChar_TestFlag(a, 0x48) && BtlChar_TestFlag(b, 0x48)) {
                mixed = 1;
            }
            if (BtlChar_TestFlag(a, 0x47) && BtlChar_TestFlag(b, 0x48)) {
                mixed = 1;
            }
            if (BtlChar_TestFlag(a, 0x48) && BtlChar_TestFlag(b, 0x47)) {
                mixed = 1;
            }
            if ((same || mixed) && (BtlMove_IsBlockedByOpponent(a) || BtlMove_IsBlockedByOpponent(b))) {
#ifdef PORT
                {   /* (playtest 2026-11-09c: the pair of this clash, for the clash code's slots) */
                    extern void Bt3TagTeam_SetClash(int a, int b);
                    Bt3TagTeam_SetClash(i, BtlOpp_GetPlayer(a));
                }
#endif
                if (same) {
                    BtlChar_SetFlag(a, 0x61);
                    BtlChar_SetFlag(b, 0x61);
                    a->stopLen = 6;
                    b->stopLen = 6;
                    a->stopDelay = 0;
                    b->stopDelay = 0;
                    BtlCharSnd_PlayCommon(a, 0x4F);
                    BtlCharSnd_PlayCommon(b, 0x4B);
                } else {
                    BtlChar_SetFlag(a, 0x62);
                    BtlChar_SetFlag(b, 0x62);
                    a->stopLen = 2;
                    b->stopLen = 2;
                    a->stopDelay = 0;
                    b->stopDelay = 0;
                    BtlCharSnd_PlayCommon(a, 0x4F);
                    BtlCharSnd_PlayCommon(b, 0x4B);
                    BtlChar_SetFxBit(a, 0x2C);
                }
                BtlChar_SetFlag(a, 0x44);
                BtlChar_SetFlag(a, 0x45);
                BtlChar_SetFlag(a, 0x46);
                BtlChar_SetFlag(b, 0x44);
                BtlChar_SetFlag(b, 0x45);
                BtlChar_SetFlag(b, 0x46);
                return 1;
            }
        }
    }
    return 0;
}

/* Contact of a rushing attack (attacker flag 0x49, touching). In order: miss (0x63) against flag 0x42 or animation
 * flag 0x800; bounce (0x64 + 0x129); throw break; automatic evasion (level or counters); guard from the front
 * (attacker 0x6F, defender loses 20000 ki); else BtlColl_StartThrow, whose non-zero result ends the hit step. */
s32 BtlHit_CheckRush(void) {
    s32 i;

    for (i = 0; i < BtlChar_GetCount(); i++) {
        HitChr *a = BtlChar_Get(i);
        HitChr *b = BtlChar_Get(BtlOpp_GetPlayer(a));
        u32 st;
        s32 tech;
        u32 tf;
        s32 flag;

#ifdef PORT
        if (HIT_ABSENT(i) || HIT_ABSENT(BtlOpp_GetPlayer(a))) {
            continue;
        }
#endif
        if (!BtlChar_TestFlag(a, 0x49)) {
            continue;
        }
        if (!BtlMove_IsBlockedByOpponent(a)) {
            continue;
        }
        BtlAnim_GetFlags(BtlAnim_GetId(a));
        st = BtlAnim_GetFlags(BtlAnim_GetId(b));
        tech = BtlAct_GetCurrentClass(a);
        tf = BtlSuper_GetFlags(a, tech);
        if (BtlChar_TestFlag(b, 0x42) || (st & 0x800)) {
            goto miss;
        }
        if (BtlChar_TestFlag(b, 0x49) && BtlChar_TestFlag(b, 0xA5) && !BtlChar_TestFlag(a, 0xA5)) {
            goto miss;
        }
        if ((BtlParam_GetUnk2(b) == 4 && !(tf & 0x8000000)) || BtlChar_TestFlag(b, 0x59)) {
            BtlChar_SetFlag(a, 0x64);
            BtlChar_SetFlag(a, 0x129);
            continue;
        }
        if (BtlChar_IsFree(b) && b->unk107C > 0) {
            if (BtlChar_TestFlag(a, 0xA5)) {
                if ((st & 0x31) && !BtlHit_IsFromBehind(a, b)) {
                    BtlChar_SetFlag(a, 0x7A);
                    BtlChar_SetFlag(b, 0x79);
                    BtlCharSnd_PlayCommon(b, 0x44);
                    BtlChar_PlayVoice(a, 0);
                    BtlChar_PlayVoice(b, 0x11);
#ifdef PORT
                    Bt3Trainer_Contact(BT3T_RUSH, a, b, 1, 0); /* (part 206: the rush technique broken; read only) */
                    Bt3MatchStats_ThrowBreak(a, b); /* (part 291: the rush technique's catch broken; reads only) */
#endif
                    continue;
                }
            } else {
                if ((st & 0xB1) && !BtlChar_TestFlag(b, 0x5A)) {
                    BtlChar_SetFlag(a, 0x63);
                    if (BtlChar_FrameMod(2)) {
                        flag = 0x74;
                    } else {
                        flag = 0x75;
                    }
                    BtlChar_SetFlag(b, flag);
                    if (BtlMember_HasAbility(b, 0x22)) {
                        BtlMember_AddBlast(b, 100000);
                    }
#ifdef PORT
                    Bt3Trainer_Contact(BT3T_RUSH, a, b, 1, 0); /* (part 206: the rush dodged; read only) */
                    Bt3MatchStats_Evade(a, b); /* (part 291; reads only) */
#endif
                    continue;
                }
            }
        }
#ifdef PORT
        if (BtlChar_IsFree(b) && (BtlChar_TestFlag(a, 0xA5) ? (st & 0x31) && !BtlHit_IsFromBehind(a, b)
                                                     : (st & 0xB1) && !BtlChar_TestFlag(b, 0x5A))) {
            Bt3Trainer_Contact(BT3T_RUSH, a, b, 0, 0); /* (part 206: a rush the dodge could take, window closed) */
        }
#endif
        if (BtlChar_IsFree(b) && !BtlChar_TestFlag(b, 0x5A)) {
            s32 n0 = 0;
            s32 n1 = 0;

            if (b->dodges > 0) {
                n0 = 1;
            }
            if (b->dodgesB > 0) {
                n1 = 1;
            }

            if ((n0 || n1) && (st & 0xB1)) {
                if (n0) {
                    b->dodges--;
                }
                if (n1) {
                    b->dodgesB--;
                }
                BtlChar_SetFlag(a, 0x63);
                if (n0) {
                    if (BtlChar_FrameMod(2)) {
                        flag = 0x74;
                    } else {
                        flag = 0x75;
                    }
                    BtlChar_SetFlag(b, flag);
                }
                if (n1) {
                    BtlChar_SetFlag(b, 0x77);
                }
#ifdef PORT
                Bt3MatchStats_Evade(a, b); /* (part 291: the rush avoided by a dodge counter; reads only) */
#endif
                switch (b->unkE0C) {
                case 0:
                    BtlChar_SetFlag(b, 0xDE);
                    break;
                case 1:
                    BtlChar_SetFlag(b, 0xDF);
                    break;
                }
                continue;
            }
        }
        if (BtlColl_IsGuarding(b) && !BtlHit_IsFromBehind(a, b) && !(tf & 1) && !BtlChar_TestFlag(a, 0xA5)) {
            BtlChar_SetFlag(a, 0x6F);
            BtlChar_SetFlag(a, 0x129);
            BtlChar_SetFxBit(b, 0x20);
            BtlChar_SetFlag(b, 0x6D);
            BtlCharSnd_PlayCommon(a, 0x42);
            BtlChar_SetFlag(b, 0x94);
            b->react.turnYaw = BtlUtil_WrapAngle(BtlChar_GetPos(a)->yaw + 3.14159265f);
            b->react.turnPitch = 0;
            BtlMember_SpendKi(b, 20000, 0);
            if (BtlMember_IsKiEmpty(b)) {
                BtlChar_SetHeldFlag(b, 0xBE);
            }
            continue;
        }
        if (!BtlChar_TestFlag(a, 3)) {
        miss:
            BtlChar_SetFlag(a, 0x63);
            continue;
        }
        if (BtlColl_StartThrow(a, b, tech, tf)) {
            return 1;
        }
    }
    return 0;
}

/* Every ordered pair of fighters: the three proximity tests. */
void BtlHit_CheckProximityAll(void) {
    s32 i;
    s32 j;
#ifdef PORT
    sPortNearMask[0] = sPortNearMask[1] = sPortNearMask[2] = sPortNearMask[3] = 0;
    sPortAreaMain[0] = sPortAreaMain[1] = sPortAreaMain[2] = sPortAreaMain[3] = -1;
#endif

    for (i = 0; i < BtlChar_GetCount(); i++) {
        for (j = 0; j < BtlChar_GetCount(); j++) {
#ifdef PORT
            if (HIT_ABSENT(i) || HIT_ABSENT(j)) {
                continue;
            }
#endif
            if (i != j) {
                HitChr *a = BtlChar_Get(i);
                HitChr *b = BtlChar_Get(j);

                BtlHit_CheckNear(a, b);
                BtlHit_CheckGrab(a, b);
                BtlHit_CheckTouch(a, b);
            }
        }
    }
#ifdef PORT
    if (BTLHIT_PORT_AREA()) {
        for (i = 0; i < BtlChar_GetCount() && i < TT_FIGHTER_MAX; i++) {
            HitChr *a = BtlChar_Get(i);
            if (sPortNearMask[i] != 0 && BtlChar_TestFlag(a, 0x4B)) {
                BtlChar_ClearFlag(a, 0x4B); /* (the escape wave fires once, on all it reached) */
            }
        }
    }
#endif
}

/* Does this fighter's attack connect this frame? Needs an attack id, active hit volumes or "contact" (0x65), and
 * the opponent within 90 degrees of the facing (or attack flag 8). Marks the hit handled (0x60), then runs the
 * avoid / guard / throw-break tests in order; if none applies the opponent is stored as the pending target. */
void BtlHit_TestHit(HitChr *chr) {
#ifdef PORT
    /* The native dispatcher has already established this contact pair. */
    if (Bt3Gameplay_ZCounter2Enabled()) {
        Bt3ZCounter2_BeforeHit(chr);
    }
#endif
    HitStatus *st = &chr->status;
    HitObj *obj = BtlChar_GetObj(chr);
    s32 full;

    if (BtlChar_TestFlag(chr, 0x60)) {
        return;
    }
    if (BtlAtk_GetId(chr) == -1) {
        return;
    }
    if ((obj->work->unk18020 & 0xF000000) || BtlChar_TestFlag(chr, 0x65)) {
        s32 ok = 0;
        s32 oppIdx = BtlOpp_GetPlayer(chr);
        HitChr *opp;
#ifdef PORT
        s32 areaOther = 0; /* (the victim of a proximity wave is not the target: it is reached all round) */
        if (BTLHIT_PORT_AREA() && !(obj->work->unk18020 & 0xF000000) && chr->side >= 0 && chr->side < TT_FIGHTER_MAX &&
            sPortNearMask[chr->side] != 0 && !(sPortNearMask[chr->side] & (1 << oppIdx))) {
            s32 k;
            for (k = 0; k < TT_FIGHTER_MAX; k++) {
                if (sPortNearMask[chr->side] & (1 << k)) {
                    oppIdx = k; /* (the target is not in range: the first enemy that is) */
                    areaOther = 1;
                    break;
                }
            }
        }
#endif
#ifdef PORT
        if (Bt3TagTeam_Enabled() && (obj->work->unk18020 & 0xF000000) && chr->side >= 0 && chr->side < TT_FIGHTER_MAX) {
            /* Part 52 (owner's bug: fighter 0 targeting 1 hit fighter 3 standing in front of it, and the blow went to 1):
               the strike volumes' contact (BtlBodyHit_Update, hit-flag bits 0x18.. = the defender's object) says whom the
               blow really touched; the target is used only when it is one of them. Else the nearest enemy touched (alive).
               Not for proximity waves / contact (flag 0x65), which keep the area rules above. */
            s32 hitMask = (s32)((obj->work->unk18020 >> 24) & 0xF), b, f, best = -1, tgtHit = 0;
            f32 bestDist = 0.0f;
            extern char *getenv(const char *);
            static s32 off = -1;
            if (off < 0) {
                off = getenv("BT3_NO_HITFIX") != NULL; /* (testing: the old behaviour, for comparison) */
            }
            if (getenv("BT3_TEST_WRONGTARGET") != NULL) { /* (testing: the target is the OTHER enemy, as a player who locked on the far one) */
                s32 o;
                for (o = 0; o < 4; o++) {
                    if (Bt3TagTeam_Foes(o, chr->side) && o != oppIdx) {
                        oppIdx = o;
                        break;
                    }
                }
            }
            if (BtlChar_GetCount() > 4) { /* (part 130: objects 4 / 5 do not fit the word's 4 bits: the exact objects, eft_det_a.c) */
                extern s32 BtlBodyHit_PortTouched(s32 objId);
                hitMask = BtlBodyHit_PortTouched(chr->objId);
            }
            for (b = 0; b < (BtlChar_GetCount() > 4 ? 12 : 4) && !off; b++) {
                if (hitMask & (1 << b)) {
                    f = Bt3TagTeam_FighterOfObj(b);
                    if (f >= 0 && f < TT_FIGHTER_MAX && Bt3TagTeam_Foes(f, chr->side) && !Bt3TagTeam_IsOut(f)) {
                        Vec4 d;
                        f32 dist;
                        Vec4_Sub(&d, &BtlChar_GetPos(BtlChar_Get(f))->pos, &BtlChar_GetPos(chr)->pos);
                        dist = BtlUtil_LengthXZ(&d);
                        if (f == oppIdx) {
                            tgtHit = 1;
                        }
                        if (best < 0 || dist < bestDist) {
                            best = f;
                            bestDist = dist;
                        }
                    }
                }
            }
            if (!off && !tgtHit && best >= 0) {
                if (getenv("BT3_TRACE_HITS") != NULL) { /* (testing) */
                    extern int printf(const char *, ...);
                    printf("bt3: hit: fighter %d's blow touched %d, not its target %d%c", (int)chr->side, (int)best, (int)oppIdx, 10);
                }
                oppIdx = best; /* (the blow's real victim, not the target) */
                areaOther = 1;
            }
        }
#endif
        opp = BtlChar_Get(oppIdx);
#ifdef PORT
        {   /* (6b: a fighter in a connected sequence with someone else cannot be hit) */
            extern int Bt3TagTeam_IsShielded(int who, int by);
            if (Bt3TagTeam_IsShielded(oppIdx, chr->side)) {
                return;
            }
        }
#endif

        if (__builtin_fabsf(BtlOpp_GetYawFromFacing(chr)) < 1.5707963f) {
            ok = 1;
        }
        if (BtlAtk_GetFlags(chr) & 8) {
            ok = 1;
        }
#ifdef PORT
        if (areaOther) {
            ok = 1;
        }
#endif
        if (ok) {
#ifdef PORT
            if (BTLHIT_PORT_AREA() && !(obj->work->unk18020 & 0xF000000) && chr->side >= 0 && chr->side < TT_FIGHTER_MAX &&
                (sPortNearMask[chr->side] & ~(1 << oppIdx)) != 0) {
                sPortAreaMain[chr->side] = oppIdx; /* (BtlHit_PortApplyArea: the others in range) */
            }
#endif
            BtlChar_SetHeldFlag(chr, 0x60);
            if (BtlHit_IsVoid(chr, opp) || BtlHit_CheckDodge(chr, opp) || BtlHit_CheckArmor(chr, opp) ||
                BtlHit_CheckRepel(chr, opp)) {
                BtlChar_SetHeldFlag(chr, 0x5C);
            } else if (BtlHit_CheckGuard(chr, opp, &full)) {
                if (full) {
#ifdef PORT
                    Bt3MatchStats_DmgBy(chr, BT3MS_BYACT); /* (part 291: the striker's guard chip) */
#endif
                    BtlMember_Damage(opp, BtlAtk_GetGuardDamage(chr), 0xC);
                }
            } else if (!BtlHit_CheckThrowBreak(chr, opp)) {
                st->target = oppIdx;
            }
        }
    }
    if (BtlChar_TestFlag(chr, 0x65)) {
        chr->status.contact++;
    }
}

/* Two fighters that hit each other in the same frame: the higher attack priority wins and the other hit is
 * dropped; equal priorities cancel both (spark effect, camera shake, vibration, held flag 0x5D). */
void BtlHit_ResolveTrades(void) {
    s32 i;
    s32 j;

    for (i = 0; i < BtlChar_GetCount(); i++) {
        for (j = i + 1; j < BtlChar_GetCount(); j++) {
            HitChr *a = BtlChar_Get(i);
            HitChr *b = BtlChar_Get(j);
            HitStatus *sa = &a->status;
            HitStatus *sb = &b->status;
#ifdef PORT
            if (HIT_ABSENT(i) || HIT_ABSENT(j)) {
                continue;
            }
#endif

#ifdef PORT
            /* (targets are fighter indices, BtlOpp_GetPlayer: +8, the same as +0 for fighters 0/1) */
            if (sa->target == b->side && sb->target == a->side) {
#else
            if (sa->target == b->player && sb->target == a->player) {
#endif
                s32 pa = BtlAtk_GetPriority(a);
                s32 pb = BtlAtk_GetPriority(b);

                if (pa > pb) {
                    sb->target = -1;
                } else if (pa < pb) {
                    sa->target = -1;
                } else {
                    sa->target = -1;
                    sb->target = -1;
                    BtlChar_SetFxBit(a, 0x22);
                    BtlChar_SetFxBit(b, 0x22);
                    ChrCam_AddShake(a, 2.0f, 0.3f);
                    ChrCam_AddShake(b, 2.0f, 0.3f);
                    BtlChar_Vibrate(a, 1.0f, 0.1f);
                    BtlChar_Vibrate(b, 1.0f, 0.1f);
                    BtlChar_SetHeldFlag(a, 0x5D);
                    BtlChar_SetHeldFlag(b, 0x5D);
                }
            }
        }
    }
}

#ifdef PORT
void BtlHit_ApplyHit(HitChr *atk);
/* A proximity wave that reached several enemies (sPortNearMask): the hit of the one chosen above (its target, or the
   first enemy in range) is applied by BtlHit_ApplyHit; every other enemy in range gets the same hit, unless it avoids
   or guards it (the same tests as BtlHit_TestHit) or is in someone else's connected sequence. */
static void BtlHit_PortApplyArea(HitChr *atk) {
    extern char *getenv(const char *);
    extern int printf(const char *, ...);
    s32 me = atk->side;
    s32 keep = atk->status.target;
    s32 k, full;

    if (!BTLHIT_PORT_AREA() || me < 0 || me >= TT_FIGHTER_MAX || sPortAreaMain[me] < 0) {
        return;
    }
    for (k = 0; k < TT_FIGHTER_MAX && k < BtlChar_GetCount(); k++) { /* (part 130) */
        HitChr *def;
        if (k == sPortAreaMain[me] || !(sPortNearMask[me] & (1 << k)) || Bt3TagTeam_IsOut(k) ||
            Bt3TagTeam_IsShielded(k, me)) {
            continue;
        }
        def = BtlChar_Get(k);
        if (getenv("BT3_TRACE_HITS") != NULL) { /* (testing) */
            printf("bt3: area wave of fighter %d also reaches fighter %d%c", (int)me, (int)k, 10);
        }
        if (BtlHit_IsVoid(atk, def) || BtlHit_CheckDodge(atk, def) || BtlHit_CheckArmor(atk, def) ||
            BtlHit_CheckRepel(atk, def)) {
            continue;
        }
        if (BtlHit_CheckGuard(atk, def, &full)) {
            if (full) {
                Bt3MatchStats_DmgBy(atk, BT3MS_BYACT); /* (part 291: the wave owner's guard chip) */
                BtlMember_Damage(def, BtlAtk_GetGuardDamage(atk), 0xC);
            }
            continue;
        }
        if (BtlHit_CheckThrowBreak(atk, def)) {
            continue;
        }
        atk->status.target = k;
        BtlHit_ApplyHit(atk);
    }
    atk->status.target = keep;
    sPortAreaMain[me] = -1;
}
#endif

/* Applies the pending hit of one attacker to its target: picks the reaction from the attack record by the
 * defender's animation flags (or a "does not flinch" reaction 2 from the armour level comparison), fills the
 * defender's reaction block, shakes cameras and pads, then takes health with BtlMember_Damage and gives the attacker
 * its ki and gauge gains. */
void BtlHit_ApplyHit(HitChr *atk) {
    s32 drain = 0;
    s32 launch = 0;
    HitChr *def;
    HitObj *dobj;
    s32 kind;
    s32 af;
    s32 state;
    u32 st;
    f32 yaw;
    s32 back;
    s32 react;
    f32 power;
    f32 time;
    f32 a;
    f32 b;

    if (atk->status.target < 0) {
        return;
    }
#ifdef PORT
    {   /* (testing, BT3_TRACE_HITS: every applied hit) */
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        extern s32 BtlChar_GetFrame(void);
        if (getenv("BT3_TRACE_HITS") != NULL) {
            printf("bt3: hit: fighter %d hits %d (attack %d) at fight frame %d%c", (int)atk->side, (int)atk->status.target,
                   (int)BtlAtk_GetId(atk), (int)BtlChar_GetFrame(), 10);
        }
    }
    {   /* (part 103: who hit whom, for the CPU's change of target, bt3_tagteam.c Bt3TagTeam_NoteHit) */
        extern void Bt3TagTeam_NoteHit(int atk, int def);
        Bt3TagTeam_NoteHit((int)atk->side, (int)atk->status.target);
    }
#endif
    def = BtlChar_Get(atk->status.target);
    dobj = BtlChar_GetObj(def);
    kind = BtlAtk_GetId(atk);
    af = BtlAtk_GetFlags(atk);
    state = BtlAnim_GetId(def);
    st = BtlAnim_GetFlags(state);
    if (af & 0x10000000) {
        yaw = BtlOpp_GetYaw(atk);
#ifdef PORT
        if (Bt3TagTeam_Enabled() && atk->status.target != BtlOpp_GetPlayer(atk)) {
            /* (Tag Team, the PS2 mod's patch 42: a wave's push away from its owner, towards the fighter it reached,
               not towards the owner's target; playtest 2026-11-09d #2) */
            extern float atan2f(float y, float x);
            Vec4 d;
            Vec4_Sub(&d, &BtlChar_GetPos(def)->pos, &BtlChar_GetPos(atk)->pos);
            if (__builtin_fabsf(d.x) >= 0.0001f || __builtin_fabsf(d.z) >= 0.0001f) {
                yaw = atan2f(d.x, d.z);
            }
        }
#endif
    } else {
        yaw = BtlChar_GetPos(atk)->yaw;
    }
    back = BtlHit_IsFromBehind(atk, def);
    if (st & 0x1000) {
        react = BtlAtk_GetReactionD(atk);
    } else if (st & 0x2000) {
        react = BtlAtk_GetReactionE(atk);
    } else if ((st & 0x4000) || BtlAct_GetCurrent(def) == 0xDF) {
        react = BtlAtk_GetReactionC(atk);
    } else if ((u32)(state - 0xAE) < 2 || (st & 0x200)) {
        react = BtlAtk_GetReactionG(atk);
    } else {
        s32 lvl = 0;

        if (BtlParam_GetFlags(def) & 4) {
            lvl = 1;
        }
        if (BtlParam_GetFlags(def) & 8) {
            lvl--;
        }
        if (BtlParam_GetFlags(atk) & 4) {
            lvl--;
        }
        if (BtlParam_GetFlags(atk) & 8) {
            lvl++;
        }
        if (BtlAct_TestPoweredSkill(def, 0x40)) {
            lvl++;
        }
        if (def->unkE14 > 0) {
            lvl++;
        }
        if (BtlMember_HasAbility(def, 0x46)) {
            lvl++;
        }
        if (BtlAct_TestPoweredSkill(atk, 0x100)) {
            lvl--;
        }
        if (BtlMember_HasAbility(atk, 0x47)) {
            lvl--;
        } else if (BtlMember_HasAbility(atk, 0x70)) {
            if (BtlChar_TestFlag(atk, 6)) {
                lvl--;
            }
        }
        lvl -= BtlAtk_GetUnk2C(atk);
#ifdef PORT
        {   /* (Tag Team, part 76, the PS2 mod's patch 183: against the lone fighter of a 1 vs 2 a hit's armour-break value
               counts 10 less, so no character breaks its armour) */
            extern int Bt3TagTeam_BuffArmorBreakCut(int f);
            lvl += Bt3TagTeam_BuffArmorBreakCut(atk->status.target);
            if (Bt3TagTeam_BuffArmorBreakCut(atk->status.target) != 0) { /* BT3_TRACE_BUFF (testing): each hit on it */
                extern char *getenv(const char *);
                extern int printf(const char *, ...);
                extern s32 BtlChar_GetFrame(void);
                if (getenv("BT3_TRACE_BUFF") != NULL) {
                    printf("bt3: buff: fight frame %d: fighter %d hits the lone fighter %d, attack %d armourable %d, armour level %d: %s%c",
                           (int)BtlChar_GetFrame(), (int)atk->side, (int)atk->status.target, (int)kind, (af & 4) != 0, (int)lvl,
                           lvl > 0 && (af & 4) ? "ABSORBED (no flinch, 2000 ki)" : "not absorbed", 10);
                }
            }
        }
        {   /* (part 292b, New mechanics' armour rule, the owner's balance point 1: an attacker of the DP table -- DP 6 or
               more, port/src/bt3_newmech.c kArmorMover -- does not count the victim's own ARMOR bit, so its plain blows
               move it; anyone else: the original level; off: 0) */
            s32 cut = Bt3NewMech_ArmorCut(def, atk);
            lvl -= cut;
            if (Bt3NewMech_Trace() && (af & 4) && (BtlParam_GetFlags(def) & 4)) { /* BT3_TRACE_NEWMECH: each such hit */
                extern int printf(const char *, ...);
                printf("bt3: newmech: armour: fighter %d hits %d, attack 0x%X (break %d), armour level %d (cut %d), ki %d: %s, fight frame %d%c",
                       (int)atk->side, (int)atk->status.target, (int)kind, (int)BtlAtk_GetUnk2C(atk), (int)lvl, (int)cut,
                       (int)BtlMember_GetActiveGauge(def)->ki, lvl > 0 ? "ABSORBED (no flinch)" : "moved",
                       (int)BtlChar_GetFrame(), 10);
            }
        }
#endif
        if (lvl > 0 && (af & 4)) {
            react = 2;
            if (BtlParam_GetFlags(def) & 4) {
                drain = 1;
            }
        } else if (st & 0x800) {
            react = BtlAtk_GetReactionB(atk);
        } else if (st & 0x100) {
            if (back || (BtlObjAnim_QueryEvent(dobj, 1, 0, 3) && dobj->hitNo == ~dobj->unkCAC)) {
                react = BtlAtk_GetReaction(atk);
            } else {
                react = BtlAtk_GetReactionF(atk);
            }
        } else {
            react = BtlAtk_GetReaction(atk);
        }
    }
    if (react == 1) {
        BtlChar_SetHeldFlag(atk, 0x5C);
        return;
    }
#ifdef PORT
    Bt3MatchStats_Blow(atk, def); /* (part 291: the blow connected; light / heavy; reads only) */
#endif
    if (react == 0x14) {
        if (BtlParam_GetFlags(atk) & 0x200) {
            react = 0x25;
        }
    }
    switch (react) {
    case 0x14:
    case 0x15:
    case 0x16:
    case 0x25:
    case 0x31:
        launch = 1;
        break;
    default:
        if (def->unkE18 > 0) {
            react = 2;
        }
        break;
    }
    def->react.reaction = react;
    if (react != 2) {
        def->react.unk4 = BtlAtk_GetReactionSub(atk);
        if (BtlChar_TestMemberUnk70(atk)) {
            def->react.unk4 = 0x13;
        }
        def->react.silent = (af >> 10) & 1;
        if (react == 0x14) {
            def->react.scale = 1.0f;
        } else if (af & 0x2000000) {
            def->react.scale = atk->unkD78;
        } else {
            def->react.scale = atk->unkD78 * BtlParam_GetHitReactScale(def);
        }
        if (af & 0x40) {
            BtlChar_SetHeldFlag(def, 0xE);
        }
        if (af & 0x400000) {
            BtlChar_SetHeldFlag(def, 0x1E);
        }
        if (def->react.silent == 0) {
            BtlChar_PlayVoice(def, BtlHit_GetVoiceKind(def->react.reaction));
        }
    } else {
        def->react.unk38 = 3;
#ifdef PORT
        if (drain && Bt3NewMech_KiShield(def)) {
            /* (part 292, New mechanics, the user's balance point 3: an ARMOR-bit fighter in the ki-exhausted state of a broken
               guard, flag 0xBE, pays no ki for a hit its armour absorbs, so it can get out of that state; off: 2000) */
            drain = 0;
            if (Bt3NewMech_Trace()) {
                extern int printf(const char *, ...);
                printf("bt3: newmech: armour: fighter %d absorbs attack 0x%X in the ki-exhausted state (0xBE): no ki taken (ki %d), fight frame %d%c",
                       (int)def->side, (int)kind, (int)BtlMember_GetActiveGauge(def)->ki, (int)BtlChar_GetFrame(), 10);
            }
        }
#endif
        if (drain) {
            BtlMember_SpendKi(def, 2000, 0);
        }
    }
    if (BtlAtk_GetHitFxKind(atk)) {
        BtlChar_SetFxBit(def, 0x1D);
    }
    power = BtlAtk_GetShakePower(atk);
    time = BtlAtk_GetShakeTime(atk);
    if (af & 0x800) {
        ChrCam_AddShake(atk, power, time);
    }
    ChrCam_AddShake(def, power, time);
    BtlChar_Vibrate(atk, power * 0.5f, time * 0.5f);
    BtlChar_Vibrate(def, power * 0.5f, time * 0.5f);
    if (!(af & 0x80000)) {
        BtlChar_SetFxBit(atk, 0x1B);
    }
    if (af & 0x10000) {
        BtlChar_SetFxBit(atk, 0x25);
    }
    if (af & 0x20000) {
        BtlChar_SetFxBit(atk, 0x26);
    }
    if (af & 0x40000) {
        BtlChar_SetFxBit(atk, 0x27);
    }
    BtlChar_ClearFlag(atk, 0x8A);
    BtlChar_SetHeldFlag(atk, 0x5B);
#ifdef PORT
    if ((u32)(BtlAct_GetCurrent(atk) - 0xB4) <= 2) {
        /* (6b: the grab dash (0xB4..0xB6, the Throw) caught def: the two become each other's target in a connected
           sequence, so the thrown fighter's side (0xB8 / 0xBA / 0xBC) takes its animations and position from its
           thrower, Bt3TagTeam_SetPair) */
        extern void Bt3TagTeam_SetPair(int a, int b);
        Bt3TagTeam_SetPair(atk->side, def->side);
    }
#endif
    if (st & 2) {
        BtlChar_SetFlag(atk, 0x71);
    }
    if (af & 0x200) {
        BtlChar_SetHeldFlag(atk, 0x86);
    }
    if (af & 0x20) {
        BtlMove_AimVerticalAtOpponent(atk, 0);
    }
    if (react == 0x31) {
        BtlChar_SetFlag(atk, 0x7F);
    }
    if (react != 2) {
        if (launch) {
            f32 la = BtlAtk_GetLaunchAngleA(atk);
            f32 lb = BtlAtk_GetLaunchAngleB(atk);

            def->react.back = (af >> 12) & 1;
            if (BtlChar_TestMemberUnk70(atk) && kind == 0x55) {
                def->react.back = 0;
                la = 0.0f;
                lb = -0.78539807f;
            }
            def->react.yaw = yaw;
            def->react.launchA = la;
            def->react.launchB = lb;
            def->react.turnYaw = 0.0f;
            def->react.turnPitch = 0.0f;
            BtlChar_SetFlag(atk, 0x44);
            BtlChar_SetFlag(def, 0x44);
            BtlChar_SetFlag(atk, 0x45);
            BtlChar_SetFlag(def, 0x45);
            BtlChar_SetFlag(atk, 0x46);
            BtlChar_SetFlag(def, 0x46);
        } else {
            def->react.back = back;
            def->react.yaw = yaw;
            BtlMove_SetImpulseYaw(def, def->react.yaw, BtlAtk_GetPushOnHit(atk));
            if (af & 0x100) {
                BtlChar_SetFlag(def, 0x94);
                a = BtlAtk_GetLaunchAngleA(atk);
                b = BtlAtk_GetLaunchAngleB(atk);
                if (af & 0x200000) {
                    a = 0.0f;
                    b = BtlChar_GetPos(atk)->unk90;
                }
                if (def->react.back) {
                    def->react.turnYaw = BtlUtil_WrapAngle(def->react.yaw + a);
                    def->react.turnPitch = b;
                } else {
                    def->react.turnYaw = BtlUtil_WrapAngle(BtlUtil_WrapAngle(def->react.yaw + a) + 3.14159265f);
                    def->react.turnPitch = -b;
                }
            }
            def->react.launchA = 0.0f;
            def->react.launchB = 0.0f;
        }
    }
    if (kind == 0x55) {
        s32 v = (BtlParam_GetFlags(atk) >> 19) & 1;

        atk->react.unk10 = v;
        def->react.unk10 = v;
    } else {
        atk->react.unk10 = 0;
        def->react.unk10 = 0;
    }
    switch (react) {
    case 0x14:
    case 0x16:
    case 0x25:
        def->react.damage = BtlAtk_GetDamage(atk);
        break;
    default: {
        s32 type = 0;
        s32 dmg = BtlAtk_GetDamage(atk);

        switch (kind) {
        case 0x75:
        case 0x76:
        case 0x77:
        case 0x78:
            dmg += dmg * BtlUtil_Clamp(atk->unkD88 + def->unkD88 - 1, 0, 5) / 5;
            break;
        default:
            if (def->react.back) {
                if (!(af & 0x8000000) && !(st & 0x800)) {
                    dmg += dmg / 5;
                }
            }
            break;
        }
        switch (kind) {
        case 0x43: case 0x44: case 0x45: case 0x46: case 0x47:
            type = 0x8000000;
            break;
        case 0x3E: case 0x3F: case 0x40: case 0x41: case 0x42:
            type = 0x4000000;
            break;
        case 0x61: case 0x62:
            type = 0x200000 + atk->unkE0C;
            break;
        }
#ifdef PORT
        Bt3MatchStats_DmgBy(atk, BT3MS_BYACT); /* (part 291: the striker's) */
#endif
        BtlMember_Damage(def, dmg, type);
        break;
    }
    }
    if (!BtlChar_TestFlag(atk, 0x98)) {
        BtlMember_AddKi(atk, BtlAtk_GetKiGain(atk));
    }
    atk->unkD80 += BtlAtk_GetUnk10(atk);
    if (atk->unkD80 > 100000) {
        atk->unkD80 = 100000;
    }
    BtlChar_RaiseFirstClash(atk);
    BtlChar_AddStageTimer(BtlAtk_GetShakeTime(atk) * 2.0f);
}

/*
 * Tail of the object, 0x1CA520..0x1CA6D0: the per-frame collision step and the guard kind of the current
 * animation. These four functions are part of this translation unit in the original: BtlColl_Update only compiles
 * to the original bytes with BtlHit_CheckProximityAll defined above it, and the functions from 0x1CAEF0 on
 * (src/battle/btl_char_coll_b.c) only match when BtlColl_GetGuardKind is NOT defined in theirs.
 */

/* The per-frame fighter-against-fighter step, run by BtlChars_UpdateCollision when nobody is frozen (after the
 * effect scene's hit detection, BtlBodyHit_Update): guard-direction bookkeeping per fighter, then the clash test, the
 * rush test (each ends the step when it fires), the proximity test, per fighter the hit test, the trade
 * resolution, and per fighter the hit application. */
void BtlColl_Update(void) {
    s32 i;
    HitChr *chr;

    for (i = 0; i < BtlChar_GetCount(); i++) {
#ifdef PORT
        if (HIT_ABSENT(i)) {
            continue;
        }
#endif
        BtlHit_BeginFrame(BtlChar_Get(i));
    }
    if (BtlHit_CheckClash()) {
        return;
    }
    if (!BtlHit_CheckRush()) {
        BtlHit_CheckProximityAll();
        for (i = 0; i < BtlChar_GetCount(); i++) {
            chr = BtlChar_Get(i);
            BtlColl_UpdateFrozen(chr);
#ifdef PORT
            if (HIT_ABSENT(i)) {
                continue;
            }
#endif
            BtlHit_TestHit(chr);
        }
        BtlHit_ResolveTrades();
        for (i = 0; i < BtlChar_GetCount(); i++) {
#ifdef PORT
            if (HIT_ABSENT(i)) {
                continue;
            }
#endif
            BtlHit_ApplyHit(BtlChar_Get(i));
#ifdef PORT
            BtlHit_PortApplyArea(BtlChar_Get(i));
#endif
        }
    }
}

/* All the collision step does for a fighter while somebody is frozen (also run before each hit test): no target. */
void BtlColl_UpdateFrozen(HitChr *chr) {
    chr->status.target = -1;
}

/* Guard kind of the fighter's current animation (ids 0xEC..0xF7): 1..5, or 0 when it is not a guard animation. */
s32 BtlColl_GetGuardKind(HitChr *chr) {
    switch (BtlAnim_GetId(chr)) {
    case 0xEF:
    case 0xF0:
        return 1;
    case 0xF1:
    case 0xF2:
        return 2;
    case 0xF3:
    case 0xF4:
        return 3;
    case 0xEC:
    case 0xF5:
        return 4;
    case 0xF7:
        return 5;
    case 0xED:
    case 0xEE:
    case 0xF6:
        return 0;
    }
    return 0;
}

/* Whether the guard kind is 1..4. */
s32 BtlColl_IsGuarding(HitChr *chr) {
    s32 kind = BtlColl_GetGuardKind(chr);

    switch (kind) {
    case 1 ... 4:
        return 1;
    }
    return 0;
}
