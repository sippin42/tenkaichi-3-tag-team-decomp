#include "common.h"
#include "battle/battle.h"
#include "battle/battle_setup.h"
#include "battle/btl_char_mgr.h"
#include "battle/btl_scene.h"
#include "battle/btl_seq.h"
#include "sys/common.h"
#include "sys/heap.h"
#include "sys/save.h"
#ifdef PORT
#include "bt3_zcounter2.h"
#include "bt3_gameplay_rules.h"
#include "bt3_tagteam.h"
#include <stdlib.h>
extern int Port_NetSession(void);
extern int Port_NetActive(void);
extern int Port_Setting(const char *name, int def);
#endif

/*
 * Fighter manager, 0x1C0058..0x1C2FF0: the roster (gBtlChars), the per-fighter reset and the whole-roster
 * phases of a battle frame. Layouts: include/battle/btl_char_mgr.h.
 *
 * Lifecycle
 *   BtlChar_AllocAll(n)   Battle_Init, n = 2: the manager, n fighters of 0x1600 bytes and two side arrays, all
 *                         zeroed; caches six table pointers of common file 2; BtlChar_ResetAll(); BtlCharSnd_Init().
 *   BtlChar_ResetAll()    Battle_Restart, and BtlChars_CheckStart when the fight starts: releases what the
 *                         fighters hold, zeroes the manager's counters and every fighter, then per fighter
 *                         side / pad / index, BtlChar_BindObject, BtlChar_Reset.
 *   BtlChar_FreeAll()     Battle_Term.
 *
 * One frame (the callers are Battle_Loop and Battle_Update, src/battle/battle.c). "per fighter" means a loop
 * over the roster in index order, and every per-fighter body does nothing while the fighter is frozen
 * (chr->freeze > 0, BtlChar_IsFrozen).
 *
 *   1. BtlChars_CheckStart      before Pad_Update, paused or not. The first frame the sequence is in Ready or
 *                               Fight: BtlChar_ResetAll() (except in mode 1) and set BTL_CHARS_STARTED.
 *   2. BtlChars_SampleInput     skipped under PAUSE / LOADING. per fighter: stage 2, BtlInput_Sample.
 *   3. BtlChars_UpdateInput     skipped under PAUSE; under LOADING only BtlChars_ClearObjFlag2.
 *        frame counter          if started and BtlChars_IsTimeStopped() == 0: frame++, unk1C counts down
 *        BtlChars_CheckRoundReset
 *        BtlChars_UpdateFreeze  decides who is frozen this frame
 *        BtlCharSnd_ClearRequests          empties the manager's sound request list at +0xA0
 *        per fighter            BtlChar_BeginFrame: stage 3, previous-frame copies, per-frame clears,
 *                               BtlInput_Update, re-reads of member bonus / ability
 *        BtlChars_Snapshot(0)       snapshot 0 of every fighter's position
 *        BtlChars_UpdateSightFlag          two-fighter test that sets held flag 0xBA on both
 *        per fighter            BtlChar_UpdateSeqFlags: held flags 1..4 from the sequence state, 0x135
 *   4. BtlChars_UpdateMain      skipped under PAUSE / LOADING.
 *        per fighter            BtlChar_UpdateMotion: BtlMove_UpdateAction (the action state machine: BtlAct_Update
 *                               sets stages 4 and 5 itself), seven placement requests (BtlChar_PlaceRestart..), then
 *                               pose -> object, animation (BtlObjAnim_SamplePose, BtlObjAnim_UpdateEvents), matrices
 *                               (BtlObjPose_CalcMatrices), object -> pose
 *        per fighter            BtlChar_UpdateStage6: stage 6, BtlOpp_MirrorFlags, BtlPartner_Update
 *        BtlChars_UpdateHold          fighter against fighter push-out
 *        BtlChars_Snapshot(1)
 *        per fighter            BtlChar_UpdateStage7: stage 7, BtlMove_PushOut, BtlMove_ApplyOrbit, matrices
 *        BtlChars_Snapshot(2)
 *        per fighter            BtlChar_UpdateStage8: stage 8, BtlMove_ClampToStage (stage queries), matrices,
 *                               StgCol_UpdateFighter / StgGround_UpdateFighter on the object
 *        BtlChars_Snapshot(3)
 *        per fighter            BtlChar_UpdateStage9: stage 9, BtlColl_UpdateGround, matrices
 *        BtlChars_Snapshot(4)
 *        per fighter            BtlChar_UpdateCamera: ChrCam_StartCut, ChrCam_UpdateDemo, ChrCam_UpdateInput,
 *                               then the object's final placement, BtlChar_UpdateHead, matrices, BtlFx_UpdateAll
 *        BtlReplay_UpdateViewer, BtlFx_UpdateRoster, BtlMembers_UpdateQueuedDamage (gauges), BtlChars_UpdateCollision (hits)
 *        per fighter            BtlChar_UpdateStage10: stage 10, BtlPartner_UpdateEvents, BtlFx_UpdateAfterHits
 *        BtlClash_Update
 *      (Battle_Update then runs the effect scene: BtlScene_Update, EftDet_Update, BtlScene_PostUpdate)
 *   5. BtlChars_PostScene       skipped under PAUSE / LOADING. per fighter: BtlChar_PostScene (ChrCam_Update,
 *                               low-health state, the vector pushed onto the opponent).
 *      (Battle_Update: BtlScene_CheckStageChange, loader polls, stage, both cameras, BtlCam_UpdateOverride)
 *   6. BtlChars_EndFrame        skipped under LOADING. BtlChange_Update() runs even when paused; the rest is
 *                               skipped under PAUSE:
 *        per fighter            BtlChar_UpdateLate
 *        BtlChars_UpdateObjFlag2
 *        BtlCharSnd_PlayRequests          plays the sound request list at +0xA0
 *        per fighter            BtlChar_EndFrame: stage 11, BtlChar_RaiseEvents, BtlChar_UpdateVibration,
 *                               stage 12
 *        BtlChars_Snapshot(5)
 *
 * What the callees named func_XXXXXXXX do is from a first read of their code, not from matching C:
 *   BtlChar_SetStage(chr, n) sets the stage byte chr+0x1084 = n and moves the flag bits queued "for stage n"
 *                        from the pending arrays into the live ones (BtlChar_PromoteFlags)
 *   BtlChar_IsFlagRaised(chr, f) flag f went 0 -> 1 this frame;   BtlChar_IsFlagDropped(chr, f) went 1 -> 0
 *   BtlChar_SetFrameBits(chr, m) chr->frameBits |= m
 *   BtlAct_GetCurrent(chr)   chr->action;  BtlAct_GetCurrentClass(chr) a class number of the action
 *   BtlMember_Get(chr, n) &chr->members[n]; BtlMember_GetActive(chr) the current member; BtlMember_GetActiveGauge(chr) its gauge
 *   BtlMember_GetActiveIndex(chr)   chr->curMember; BtlMember_SetActiveIndex(chr, n) sets it; BtlMember_CountAlive(chr) members with health
 *   BtlMember_GetHealthRatio(chr)   health / healthMax of the current member; BtlMember_GetTeamHealthRatio(chr) the same over the team
 *   BtlMember_HasAbility(chr, n) the current member has ability bit n
 *   BtlMember_LoadParams(chr, member, init, variant, health)  loads a member's parameters
 *   BtlMember_AddHealth(chr, n) adds n health, clamped to the maximum
 *   BtlOpp_GetPlayer(chr)   the opponent's roster index (1 for side 0, else 0)
 *   BtlChars_IsTimeStopped()      gBtlChars + 0x274: non-zero while time is stopped
 *   BtlChar_PoseToObj(chr, f) writes the pose (position, rotation matrix) into the BtlObj
 *   BtlChar_ObjToPose(chr)   reads position / rotation back from the BtlObj into the pose
 *   BtlObjAnim_SamplePose, BtlObjAnim_UpdateEvents, BtlObjPose_CalcMatrices, BtlObjBody_Warp, BtlObjHit_BuildVolumes, BtlObj_SetColorPreset, BtlObj_BindCommonTables,
 *   BtlObj_SaveNodePositions, BtlObj_SetMoveVec, BtlObj_InitChains, BtlObj_UpdateChains   BtlObj (model / skeleton) updates
 *   BtlChars_Snapshot(n)     per fighter BtlChar_Snapshot(chr, &pose, &pose + 0x10, n): position snapshot n
 *   BtlParam_GetUnkAD(chr)   byte 0xAD of the object's parameter block (BtlObj + 0x91C)
 *   BtlAtk_GetId(chr)   id of the technique in use
 *   Vec4_SetZero(v)     zeroes a Vec4
 * BtlChar_GetObj / BtlChar_GetPos / BtlChar_IsFrozen / BtlUtil_Clamp / BtlUtil_Max and the ChrCam_ / BtlReplay_
 * names come from config/symbols (btl_replay.txt, btl_char_cam.txt); they are declared here with this
 * module's own view of the fighter.
 */

extern void *memset(void *dst, s32 c, u32 n);

extern s32 BtlChar_GetCount(void);
extern BtlMgrChr *BtlChar_Get(s32 idx);
extern void BtlChar_SetFlag(BtlMgrChr *chr, s32 flag);
extern s32 BtlChar_TestFlag(BtlMgrChr *chr, s32 flag);
extern void BtlChar_SetHeldFlag(BtlMgrChr *chr, s32 flag);
extern void BtlChar_ClearFlag(BtlMgrChr *chr, s32 flag);
extern void BtlInput_Init(BtlMgrChr *chr);
extern void BtlInput_Sample(BtlMgrChr *chr);
extern void BtlInput_Update(BtlMgrChr *chr);
extern void BtlInput_Stub(BtlMgrChr *chr);
extern s32 BtlInput_IsPressed(BtlMgrChr *chr, u32 mask);
extern s32 BtlCtrl_CanAct(s32 side);

extern void Vec4_SetZero(void *vec);
extern void BtlBodyHit_Update(void);
extern void StgGround_UpdateFighter(BtlMgrObj *obj);
extern void StgCol_UpdateFighter(BtlMgrObj *obj, s32 arg1, s32 arg2);
extern void BtlStat_ClearFrameMods(BtlMgrChr *chr);
extern void BtlStat_Reset(BtlMgrChr *chr);
extern void BtlStat_SetFrameMod(BtlMgrChr *chr, s32 idx, s32 val, s32 add);
extern void BtlAnim_Play(BtlMgrChr *chr, s32 arg1, f32 arg2);
extern void BtlAnim_FlushRequest(BtlMgrChr *chr);
extern void BtlAnim_SetObjRate(BtlMgrChr *chr, f32 rate);
extern void BtlAnim_SetRate(BtlMgrChr *chr, f32 rate);
extern s32 BtlAnim_GetId(BtlMgrChr *chr);
extern s32 BtlAnim_GetFlags(s32 idx);
extern void ChrCam_UpdateInput(BtlMgrChr *chr);
extern void ChrCam_Update(BtlMgrChr *chr);
extern void ChrCam_UpdateDemo(BtlMgrChr *chr);
extern void ChrCam_StartCut(BtlMgrChr *chr);
extern void BtlColl_Update(void);
extern void BtlColl_UpdateFrozen(BtlMgrChr *chr);
extern void BtlColl_UpdateGround(BtlMgrChr *chr);
extern void BtlColl_ClearActionBits(BtlMgrChr *chr);
extern void BtlMember_LoadParams(BtlMgrChr *chr, s32 member, s32 init, f32 health, s32 variant);
extern BtlMgrMember *BtlMember_Get(BtlMgrChr *chr, s32 idx);
extern BtlMgrMember *BtlMember_GetActive(BtlMgrChr *chr);
extern BtlMgrGauge *BtlMember_GetActiveGauge(BtlMgrChr *chr);
extern void BtlMember_SetActiveIndex(BtlMgrChr *chr, s32 member);
extern s32 BtlMember_CountAlive(BtlMgrChr *chr);
extern s32 BtlMember_GetActiveIndex(BtlMgrChr *chr);
extern s32 BtlMember_GetSwitchTarget(BtlMgrChr *chr);
extern void BtlMember_AddHealth(BtlMgrChr *chr, s32 amount);
extern f32 BtlMember_GetHealthRatio(BtlMgrChr *chr);
extern f32 BtlMember_GetTeamHealthRatio(BtlMgrChr *chr);
extern s32 BtlMember_HasAbility(BtlMgrChr *chr, s32 ability);
extern void BtlMembers_UpdateQueuedDamage(void);
extern void BtlFx_UpdateObjEvents(BtlMgrChr *chr);
extern void BtlFx_UpdateAll(BtlMgrChr *chr);
extern void BtlFx_UpdateAfterHits(BtlMgrChr *chr);
extern void BtlFx_UpdatePostScene(BtlMgrChr *chr);
extern void BtlFx_UpdateLate(BtlMgrChr *chr);
extern void BtlFx_UpdateRoster(void);
extern void BtlPartner_Release(BtlMgrChr *chr);
extern void BtlPartner_Update(BtlMgrChr *chr);
extern void BtlPartner_UpdateEvents(BtlMgrChr *chr);
extern void BtlChange_Reset(void);
extern void BtlChange_Update(void);
extern s32 BtlChars_IsTimeStopped(void);
#ifdef PORT
extern s32 BtlChars_PortTimeStopFor(void *chr); /* (part 55: a connected sequence's change stops only its pair) */
#define BTL_TIMESTOP_FOR(chr) BtlChars_PortTimeStopFor(chr)
#else
#define BTL_TIMESTOP_FOR(chr) BtlChars_IsTimeStopped()
#endif
extern void BtlChar_ResetLook(BtlMgrChr *chr);
extern void BtlChar_UpdateLookOffset(BtlMgrChr *chr);
extern void BtlChar_SetLookEnabled(BtlMgrChr *chr, s32 arg1);
extern void BtlChar_UpdateHead(BtlMgrChr *chr);
extern void BtlChar_ObjToPose(BtlMgrChr *chr);
extern void BtlChar_PoseToObj(BtlMgrChr *chr, s32 arg1);
extern void BtlChar_UpdateLean(BtlMgrChr *chr);
extern void BtlChar_PlaceAtStart(BtlMgrChr *chr);
extern void BtlChar_PlaceRestart(BtlMgrChr *chr);
extern void BtlChar_PlaceCenter(BtlMgrChr *chr);
extern void BtlChar_PlaceRelative(BtlMgrChr *chr);
extern void BtlChar_PlaceOnPath(BtlMgrChr *chr);
extern void BtlChar_PlaceCenterHigh(BtlMgrChr *chr);
extern void BtlChar_PlaceSaved(BtlMgrChr *chr);
extern void BtlChar_PlaceWarp(BtlMgrChr *chr);
extern void BtlChars_UpdateHold(void);
extern void BtlChar_ClearSnapshots(BtlMgrChr *chr);
extern void BtlChars_Snapshot(s32 pass);
extern void BtlChar_GetSnapDelta(BtlMgrChr *chr, void *vec, s32 arg2, s32 arg3);
extern void BtlChar_GetMoveSince(BtlMgrChr *chr, void *vec, s32 arg2);
extern void BtlReplay_Rewind(BtlMgrChr *chr);
extern void BtlReplay_ResetViewer(void);
extern void BtlReplay_UpdateViewer(void);
extern void BtlClash_Update(void);
extern void BtlCharSnd_Init(void);
extern void BtlCharSnd_ClearRequests(void);
extern void BtlCharSnd_PlayRequests(void);
extern void BtlCharSnd_PlayTechSounds(BtlMgrChr *chr);
extern void BtlChar_SetStage(BtlMgrChr *chr, s32 stage);
extern void BtlChar_ClearFlagRange(BtlMgrChr *chr, s32 first, s32 last);
extern s32 BtlChar_IsFlagRaised(BtlMgrChr *chr, s32 flag);
extern s32 BtlChar_IsFlagDropped(BtlMgrChr *chr, s32 flag);
extern void BtlChar_UpdateLockOn(BtlMgrChr *chr);
extern void BtlChars_UpdateSightFlag(void);
extern void BtlChar_SetFrameBits(BtlMgrChr *chr, u64 bits);
extern s32 BtlOpp_GetPlayer(BtlMgrChr *chr);
extern void BtlOpp_MirrorFlags(BtlMgrChr *chr);
extern s32 BtlUtil_Clamp(s32 val, s32 lo, s32 hi);
extern s32 BtlUtil_Max(s32 a, s32 b);
extern BtlMgrObj *BtlChar_GetObj(BtlMgrChr *chr);
extern BtlMgrPose *BtlChar_GetPos(BtlMgrChr *chr);
extern s32 BtlChar_IsFrozen(BtlMgrChr *chr);
#ifdef PORT
/* (match setup, BT3_MATCH: the record of a fighter absent from the fight is never updated, Bt3TagTeam_Absent) */
#define BTLMGR_STOPPED(chr) (BtlChar_IsFrozen(chr) || Bt3TagTeam_Absent((chr)->index))
#else
#define BTLMGR_STOPPED(chr) BtlChar_IsFrozen(chr)
#endif
extern s32 BtlChar_TestMemberUnk70(BtlMgrChr *chr);
extern void BtlChar_UpdateVibration(BtlMgrChr *chr);
extern void BtlChar_StopVoiceOnFlag(BtlMgrChr *chr);
extern void BtlChar_TickVoiceTimers(BtlMgrChr *chr);
extern void BtlMove_UpdateAnimVoice(BtlMgrChr *chr);
extern void BtlMove_UpdateAction(BtlMgrChr *chr);
extern void BtlMove_ClampToStage(BtlMgrChr *chr);
extern void BtlMove_ApplyOrbit(BtlMgrChr *chr);
extern void BtlMove_PushOut(BtlMgrChr *chr);
extern void BtlAct_ClearQueue(BtlMgrChr *chr);
extern s32 BtlAct_GetCurrent(BtlMgrChr *chr);
extern s32 BtlAct_GetCurrentClass(BtlMgrChr *chr);
extern s32 BtlCharApi_EnteredTechnique(s32 objId);
extern s32 BtlCharApi_IsSkillStart(s32 objId);
extern s32 BtlCharApi_IsChanging(s32 objId);
extern s32 BtlAtk_GetId(BtlMgrChr *chr);
extern s32 BtlParam_GetUnk0(BtlMgrChr *chr);
extern s32 BtlParam_GetUnkAD(BtlMgrChr *chr);
extern s32 BtlParam_GetAuraKind(BtlMgrChr *chr);
extern s32 BtlParam_GetUnk70(BtlMgrChr *chr);
extern s32 BtlParam_GetUnk72(BtlMgrChr *chr);
extern void BtlObjAnim_SamplePose(BtlMgrObj *obj);
extern void BtlObjAnim_UpdateEvents(BtlMgrObj *obj);
extern void BtlObjBody_Warp(BtlMgrObj *obj, void *vec);
extern void BtlObjHit_BuildVolumes(BtlMgrObj *obj);
extern void BtlObjPose_CalcMatrices(BtlMgrObj *obj);
extern void BtlObj_SetColorPreset(BtlMgrObj *obj, s32 arg1, s32 arg2);
extern void BtlObj_BindCommonTables(BtlMgrObj *obj);
extern void BtlObj_SaveNodePositions(BtlMgrObj *obj, s32 arg1);
extern void BtlObj_SetMoveVec(BtlMgrObj *obj, void *vec);
extern void BtlObj_InitChains(BtlMgrObj *obj);
extern void BtlObj_UpdateChains(BtlMgrObj *obj);

/* The word of the object's +0x1660 block that mirrors BtlChar_TestMemberUnk70(). */
#define OBJ_WORD_18028(obj) (*(s32 *)((obj)->unk1660 + 0x18028))

/* A table inside a data file: the header word gives its byte offset. */
#define FILE_TABLE(file, word) ((u32 *)(file) + ((u32 *)(file))[word] / 4)

/* Binds the fighter to its side's object and clears the state that belongs to the old object. */
void BtlChar_BindObject(BtlMgrChr *chr) {
    BtlMgrObj *obj;
    s32 i;

#ifdef PORT
    /* Phase 1 sub-step 4 (PHASE1_PLAN.md): BattleSide.objId only ever held one fighter's object per side.
       index >= 2 (only reachable with Tag Team on) is the side's 2nd simultaneous fighter, whose object
       was created separately in Battle_Load (battle_work.c) into Bt3TagTeam's own slot-2 storage. */
    if (Bt3TagTeam_Enabled() && chr->index >= 2) {
        chr->objId = Bt3TagTeam_GetSlot2ObjId(chr->index); /* (part 130: per fighter, 2..5) */
    } else {
        chr->objId = BattleSide_GetObjId(chr->side);
    }
#else
    chr->objId = BattleSide_GetObjId(chr->side);
#endif
    obj = BtlChar_GetObj(chr);
    chr->unk980 = -1;
    for (i = 0; i < 3; i++) {
        if (obj->file[i] != NULL) {
            chr->objTbl[i] = FILE_TABLE(obj->file[i], 3);
        }
    }
    BtlChar_ClearFlag(chr, 0xBE);
    BtlChar_ClearFlagRange(chr, 0x98, 0x99);
    BtlObj_InitChains(obj);
    memset(chr->unkE00, 0, 0x40);
    BtlStat_Reset(chr);
    OBJ_WORD_18028(obj) = 0;
}

#ifdef PORT
/* Phase 1 sub-step 4 (PHASE1_PLAN.md): the real object id BtlChar_BindObject bound fighter i to --
 * needed by Bt3TagTeam_GetRealObjId (port/src/bt3_tagteam.c), which callers outside this file use
 * instead of assuming a fighter's object id equals its own index (only true for fighters 0/1). */
s32 BtlChar_GetObjId(s32 i) {
    return BtlChar_Get(i)->objId;
}
#endif

#ifdef PORT
/* Phase 1 sub-step 6b (PHASE1_PLAN.md): the roster member a fighter's member slot `idx` comes from. With a Tag Team
   pair on the side (bt3_tagteam.c: Bt3TagTeam_RosterIndex), fighters 2 / 3 play roster member 1 in their slot 0;
   every other case is the vanilla identity. */
#define BTLCHAR_ROSTER(chr, idx) ((idx) + Bt3TagTeam_RosterIndex((chr)->index))
#else
#define BTLCHAR_ROSTER(chr, idx) (idx)
#endif

/* Copies one member's seven bonus levels from the battle setup. */
void BtlChar_CopyMemberBonus(BtlMgrChr *chr, s32 idx) {
    BtlMgrMember *dst = &chr->members[idx];
    BattleMember *src = BattleSide_GetMember(chr->side, BTLCHAR_ROSTER(chr, idx));

    dst->bonus[0] = src->bonus[1];
    dst->bonus[1] = src->bonus[2];
    dst->bonus[2] = src->bonus[3];
    dst->bonus[3] = src->bonus[4];
    dst->bonus[4] = src->bonus[5];
    dst->bonus[5] = src->bonus[6];
    dst->bonus[6] = src->bonus[7];
}

/* Copies every member's bonus levels. */
void BtlChar_CopyAllBonus(BtlMgrChr *chr) {
    s32 i;

    for (i = 0; i < chr->memberCount; i++) {
        BtlChar_CopyMemberBonus(chr, i);
    }
}

/* Copies one member's four ability words from the battle setup. */
void BtlChar_CopyMemberAbility(BtlMgrChr *chr, s32 idx) {
    BtlMgrMember *dst = &chr->members[idx];
    BattleMember *src = BattleSide_GetMember(chr->side, BTLCHAR_ROSTER(chr, idx));
    s32 i;

    for (i = 0; i < 4; i++) {
        dst->ability[i] = src->ability[i];
    }
}

/* Copies every member's ability words. */
void BtlChar_CopyAllAbility(BtlMgrChr *chr) {
    s32 i;

    for (i = 0; i < chr->memberCount; i++) {
        BtlChar_CopyMemberAbility(chr, i);
    }
}

/* Resets one fighter from its side of the battle setup. */
void BtlChar_Reset(BtlMgrChr *chr) {
    s32 side = chr->side;
    s32 i;
    BtlMgrObj *obj;
    BattleMember *m;
    BtlMgrMember *mem;
    BattleResult *res;

    BtlChar_SetStage(chr, BTL_CHR_STAGE_RESET);
    chr->optA = BattleSide_GetOptionA(side);
    chr->optBOff = BattleSide_GetOptionB(side) == 0;
#ifdef PORT
    {   /* (part 288) a session of 4 in the session mode: each fighter its own player's camera type and screen shake (the
           side's pair is only 2), the same on every copy (port/src/gs/net.c Port_NetFighterOptions) */
        extern int Port_NetFighterOptions(int f, int *camera, int *shake);
        int camera, shake;
        if (Port_NetFighterOptions(chr->index, &camera, &shake)) {
            chr->optA = camera;
            chr->optBOff = shake == 0;
        }
    }
#endif
    chr->padFlagA = (gSaveData->flags & (2 << chr->pad)) != 0;
    chr->unk1590 = -1;
    chr->unk1594 = -1;
    BtlInput_Init(chr);
    BtlAct_ClearQueue(chr);
    chr->injectOn = BattleSide_IsCpu(side);
#ifdef PORT
    /* Phase 1 sub-step 6b: a side's real 2nd fighter is a CPU ally while the game reads 2 pads (its pad is still
       the side's: a 4-pad stage only has to give it its own pad and drop this). */
    if (Bt3TagTeam_RosterIndex(chr->index) != 0) {
        chr->injectOn = 1;
    }
    if (Bt3TagTeam_Enabled() && chr->index >= 0 && chr->index < TT_FIGHTER_MAX && !Port_NetActive() && !Port_NetSession()) { /* (part 130: 4 / 5) */
        /* Test controllers (F1 > Controls, playtest 2026-11-09f #0, a TESTING tool): test_pad_actor0..3 = 0 or 1 makes
           that fighter a human on controller 1 / 2 (the game's pads 0 / 1: two fighters on one controller obey it at
           once), 9 a CPU; -1 (the default) as the game set it (fighters 0 / 1 from the menus, 2 / 3 CPU). Read when
           the fighter is reset (a fight's start); never online. */
        extern int Port_Setting(const char *name, int def);
        char key[20] = "test_pad_actor0";
        s32 tp;
        key[14] = (char)('0' + chr->index);
        tp = Port_Setting(key, -1);
        {   /* (the match setup, BT3_MATCH, port/src/bt3_match.c: each slot's controller, a CPU otherwise) */
            extern int Bt3Match_Active(void), Bt3Match_Pad(int f);
            if (Bt3Match_Active()) {
                tp = Bt3Match_Pad(chr->index) >= 0 ? Bt3Match_Pad(chr->index) : 9;
            }
        }
        if (tp >= 0 && tp <= 3) { /* (part 122: controllers 3 / 4 too) */
            chr->injectOn = 0;
            chr->pad = tp;
        } else if (tp == 9) {
            chr->injectOn = 1;
        }
    }
    {   /* (part 266) a session of 4 copies: each of fighters 0..3 is its slot's human on the game's pad of that slot (the
           match setup's, port_ttmenu.c PortTt_TeamBattle); the block above is never online. A player who leaves in the
           fight hands his fighter to the CPU later (src/menu/port_netend.c PortNetEnd_FightFrame). */
        extern int Port_NetMeshCopies(void), Bt3Match_Active(void), Bt3Match_Pad(int f);
        if (Port_NetMeshCopies() == 4 && Bt3Match_Active() && chr->index >= 0 && chr->index < 4 && Bt3Match_Pad(chr->index) >= 0) {
            chr->injectOn = 0;
            chr->pad = Bt3Match_Pad(chr->index);
        }
    }
    {   /* BT3_TEST_HUMAN0=1 (testing, headless): fighter 0 reads its pad even where the side is the CPU's (the
           attract demo): with BT3_TEST_L3 a human's target cycling can be tested in a fight */
        static s32 human0 = -1;
        if (human0 < 0) {
            human0 = getenv("BT3_TEST_HUMAN0") != NULL;
        }
        if (human0 && chr->index == 0) {
            chr->injectOn = 0;
        }
    }
#endif
    BtlChar_PlaceAtStart(chr);
    BtlReplay_Rewind(chr);
    BtlChar_ResetLook(chr);
    BtlChar_SetHeldFlag(chr, 5);
    obj = BtlChar_GetObj(chr);
    BtlChar_PoseToObj(chr, 1);
    BtlAnim_Play(chr, 0, 0.0f);
    BtlObjAnim_SamplePose(obj);
    BtlObjPose_CalcMatrices(obj);
    chr->memberCount = BattleSide_GetMemberCount(side);
#ifdef PORT
    /* Phase 1 sub-step 6b: with a Tag Team pair each fighter has exactly its own member, no reserves */
    if (Bt3TagTeam_HasPair(side)) {
        chr->memberCount = 1;
    }
#endif
    chr->unk1300 = BattleSide_GetUnk1FC(side);
    chr->unkCF4 = BattleSide_GetUnk200(side);
    BtlChar_CopyAllBonus(chr);
    BtlChar_CopyAllAbility(chr);
    for (i = 0; i < chr->memberCount; i++) {
        mem = &chr->members[i];
        mem->present = 1;
        mem->chara = BattleSide_GetMemberChara(side, BTLCHAR_ROSTER(chr, i));
        mem->costume = BattleSide_GetMemberCostume(side, BTLCHAR_ROSTER(chr, i));
        mem->cpuLevel = BattleSide_GetMember(side, BTLCHAR_ROSTER(chr, i))->cpuLevel;
        mem->aiType = BattleSide_GetMember(side, BTLCHAR_ROSTER(chr, i))->aiType;
        m = BattleSide_GetMember(side, BTLCHAR_ROSTER(chr, i));
        BtlMember_LoadParams(chr, i, 1, m->health, BattleSide_GetMemberVariant(side, BTLCHAR_ROSTER(chr, i)));
    }
#ifdef PORT
    {   /* (part 141, testing) BT3_TRACE_ZITEM=1: what each fighter took from its member's Z Items at its reset */
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        static int zt = -1;
        if (zt < 0) {
            zt = getenv("BT3_TRACE_ZITEM") != NULL;
        }
        if (zt && chr->memberCount > 0) {
            extern s32 BtlParam_CanFly(void *chr); /* (1 unless parameter flag 0x1000 without ability 0x36, the flight item) */
            mem = &chr->members[0];
            printf("bt3: zitem: fighter %d (team %d, member %d) chara %d bonus %d %d %d %d %d %d %d ability %08x %08x"
                   " %08x %08x aiType %d canFly %d%c", (int)chr->index, (int)side, (int)BTLCHAR_ROSTER(chr, 0), (int)mem->chara,
                   (int)mem->bonus[0], (int)mem->bonus[1], (int)mem->bonus[2], (int)mem->bonus[3], (int)mem->bonus[4],
                   (int)mem->bonus[5], (int)mem->bonus[6], (unsigned)mem->ability[0], (unsigned)mem->ability[1],
                   (unsigned)mem->ability[2], (unsigned)mem->ability[3], (int)mem->aiType, (int)BtlParam_CanFly(chr), 10);
        }
    }
#endif
    chr->unk99C = 0;
    if (BtlMember_HasAbility(chr, 0x1B)) {
        chr->unk99C = 100000;
    }
    res = BattleResult_GetPtr();
    res->unk1C[chr->side] = 0;
    res->unk24[chr->side] = 0;
    if (BtlMember_GetActiveGauge(chr)->unk20 != 0) {
        BtlChar_GetObj(chr)->flags |= 0x40000000;
    }
}

/* Applies the form change of the current action once the new model is loaded. */
void BtlChar_OnModelLoaded(BtlMgrChr *chr) {
    BtlMgrObj *obj;
    BtlMgrMember *m;
    BtlMgrGauge *g;
    BtlMgrMember *other;
    BtlMgrGauge *og;
    f32 ratio;
    s32 i;

    BtlChar_BindObject(chr);
    obj = BtlChar_GetObj(chr);
    BtlChar_SetFlag(chr, 0x12B);
    BtlAnim_FlushRequest(chr);
    BtlObjAnim_SamplePose(obj);
    BtlChar_PoseToObj(chr, 1);
    BtlObjPose_CalcMatrices(obj);
    switch (BtlAct_GetCurrent(chr)) {
    case 0xEC:
    case 0xED:
    case 0xEE:
    case 0xEF:
    case 0xF0:
        /* transformation: keep the health ratio */
        m = BtlMember_GetActive(chr);
        m->chara = chr->newChara;
        g = &m->gauge;
        m->costume = chr->newCostume;
        g->unk20 = chr->new20;
        ratio = BtlMember_GetHealthRatio(chr);
        BtlMember_LoadParams(chr, BtlMember_GetActiveIndex(chr), 0, 0.0f, 0);
        g->health = (f32)g->healthMax * ratio + 0.5f;
        if (BtlParam_GetUnkAD(chr) & 1) {
            g->health += 5000;
        }
        if (BtlParam_GetUnkAD(chr) & 2) {
            g->health += 10000;
        }
        if (BtlParam_GetUnkAD(chr) & 4) {
            g->ki = g->kiMax;
        }
        g->health = BtlUtil_Clamp(g->health, 1, g->healthMax);
        g->blast = BtlUtil_Clamp(g->blast, 0, g->blastMax);
        break;
    case 0xF3:
    case 0xF4:
    case 0xF5:
    case 0xF6:
    case 0xF7:
    case 0xF8:
        /* switch to another team member */
        BtlMember_SetActiveIndex(chr, chr->nextMember);
        BtlMember_GetSwitchTarget(chr);
        chr->unk99C = 0;
        g = &BtlMember_GetActive(chr)->gauge;
        if (BtlMember_HasAbility(chr, 0x43)) {
            BtlChar_SetHeldFlag(chr, 6);
            g->unk1C = 30000;
            g->ki = g->kiMax;
        } else {
            BtlChar_ClearFlag(chr, 6);
            g->unk1C = 0;
        }
        if (BtlMember_HasAbility(chr, 0x61)) {
            g->blast = g->blastMax;
        }
        if (BtlChar_TestMemberUnk70(chr)) {
            BtlObj_BindCommonTables(obj);
        }
        break;
    case 0xF1:
    case 0xF2:
        /* fusion: merge the partner member into the current one */
        m = BtlMember_GetActive(chr);
        g = &m->gauge;
        other = BtlMember_Get(chr, chr->fusionMember);
#ifdef PORT
        {   /* (part 96) a Tag Team teammate fusion: the partner is another fighter, not a reserve member -- no merge here
               (its health and the rest: btl_char_action.c BtlFuse_Frame) */
            extern s32 BtlFuse_PortChanging(s32 f);
            if (BtlFuse_PortChanging(*(s32 *)((u8 *)chr + 8))) {
                other = NULL;
            }
        }
#endif
        if (other != NULL) {
            og = &other->gauge;
            m->bonus[0] = BtlUtil_Clamp(m->bonus[0] + other->bonus[0], -20, 40);
            m->bonus[1] = BtlUtil_Clamp(m->bonus[1] + other->bonus[1], -20, 40);
            m->bonus[2] = BtlUtil_Clamp(m->bonus[2] + other->bonus[2], -20, 40);
            m->bonus[3] = BtlUtil_Clamp(m->bonus[3] + other->bonus[3], -20, 40);
            m->bonus[4] = BtlUtil_Clamp(m->bonus[4] + other->bonus[4], -20, 40);
            m->bonus[5] = BtlUtil_Clamp(m->bonus[5] + other->bonus[5], -20, 40);
            m->bonus[6] = BtlUtil_Clamp(m->bonus[6] + other->bonus[6], -20, 40);
            for (i = 0; i < 4; i++) {
                m->ability[i] |= other->ability[i];
            }
            g->health += og->health;
            g->healthMax += og->healthMax;
            g->blastMax = gBtlChars->tbl[4][m->chara * 4 + 3] * 100000;
            if (BtlParam_GetUnkAD(chr) & 1) {
                g->health += 5000;
            }
            if (BtlParam_GetUnkAD(chr) & 2) {
                g->health += 10000;
            }
            if (BtlParam_GetUnkAD(chr) & 4) {
                g->ki = g->kiMax;
            }
            if (BtlParam_GetUnkAD(chr) & 8) {
                BtlChar_SetHeldFlag(chr, 6);
                g->unk1C = 30000;
                g->ki = g->kiMax;
            }
            g->health = BtlUtil_Clamp(g->health, 1, g->healthMax);
            g->blast = BtlUtil_Clamp(g->blast, 0, g->blastMax);
            other->present = 0;
            og->health = 0;
        }
        g->unk34 = 1;
        m->chara = chr->newChara;
        m->costume = chr->newCostume;
        g->unk20 = chr->new20;
        break;
    case 0x104:
    case 0x106:
    case 0x107:
    case 0x108:
    case 0x12D:
    case 0x12E:
    case 0x12F:
    case 0x139:
    case 0x13A:
    case 0x13B:
        m = BtlMember_GetActive(chr);
        m->chara = chr->newChara;
        g = &m->gauge;
        m->costume = chr->newCostume;
        g->unk20 = chr->new20;
        if (BtlChar_TestFlag(chr, 0xA6)) {
            g->unk30 = 1;
            BtlObj_BindCommonTables(obj);
            BtlMember_LoadParams(chr, BtlMember_GetActiveIndex(chr), 0, 0.0f, 0);
            g->health = g->healthMax;
        }
        break;
    }
    BtlObj_SetColorPreset(obj, BtlParam_GetAuraKind(chr), -1);
    if (BtlMember_GetActiveGauge(chr)->unk20 != 0) {
        obj->flags |= 0x40000000;
    } else {
        obj->flags &= ~0x40000000;
    }
}

/* Clears the pose block and the per-stage state after a stage change. */
void BtlChar_OnStageLoaded(BtlMgrChr *chr) {
    BtlMgrObj *obj = BtlChar_GetObj(chr);

    memset(&chr->pose, 0, 0x2D0);
    BtlChar_PlaceAtStart(chr);
    BtlChar_ClearFlag(chr, 0xE);
    BtlChar_SetHeldFlag(chr, 0xF);
    chr->unk15D4[0] = 0;
    chr->unk15D4[1] = 0;
    chr->unk15D4[2] = 0;
    chr->unk15D4[3] = 0;
    chr->unk15D4[4] = 0;
    BtlChar_ResetLook(chr);
    BtlChar_PoseToObj(chr, 1);
    if ((BtlAnim_GetFlags(BtlAnim_GetId(chr)) & 0x10) || chr->unkFB0 >= 3) {
        BtlChar_SetHeldFlag(chr, 0x13A);
    } else {
        BtlChar_SetHeldFlag(chr, 0x139);
    }
    chr->unkFB0 = 1;
    BtlAnim_Play(chr, 0, 0.0f);
    BtlObjAnim_SamplePose(obj);
    BtlObjPose_CalcMatrices(obj);
}

/* Puts the fighter back to the round start action (0xF9) with its timers cleared. */
void BtlChar_ResetRound(BtlMgrChr *chr) {
    s32 prev;

    if (chr->unk1330 != 0) {
        BtlPartner_Release(chr);
    }
    BtlChar_ClearFlag(chr, 0xE);
    BtlChar_SetHeldFlag(chr, 0xF);
    BtlChar_SetHeldFlag(chr, 5);
    BtlChar_ClearFlag(chr, 0x125);
    BtlChar_PlaceAtStart(chr);
    chr->prevAction = chr->action;
    chr->action = 0xF9;
    chr->unk94C = -1;
    BtlAct_ClearQueue(chr);
    chr->unkFB0 = 1;
    chr->unkD58 = 0.5f;
    chr->unkD5C = 500.0f;
    chr->freezeNext = 0;
    chr->freezeDelay = 0;
    chr->freeze = 0;
    BtlChar_ResetLook(chr);
    if (Battle_GetMode() == 3 && chr->side == 0) {
        BtlMember_AddHealth(chr, 10000);
    }
}

/* Resets the work area of the fighter's object. */
void BtlChar_ResetObjWork(BtlMgrChr *chr) {
    BtlObj_InitChains(BtlChar_GetObj(chr));
}

#ifdef PORT
/* Phase 1 sub-step 6 (PHASE1_PLAN.md): BtlChars_UpdateFreeze's own level[] was a 2-element local
   array, but every loop in it already ran to BtlChar_GetCount() -- up to 4 with Tag Team on,
   reading/writing level[2]/level[3] past the end of it. Pure stack buffer overflow (not a
   shared-struct offset issue like every other bug this phase found), undetectable by those
   audits, and never caught by BT3_SYNCTEST because that function runs every frame regardless of
   combat: the garbage past the array made its `max` spuriously nonzero from the first frame,
   latching every fighter's freeze forever (ChrCam_Update returns immediately on a frozen fighter)
   -- exactly the first live playtest's symptom (all 4 cameras static at a zeroed pose). Recomputed
   here instead of stored in a grown array: resizing level[] itself, however done (an unconditional
   size 4, extra scalars for slots 2/3, renaming or dropping the unrelated `bytes` pointer-cast
   variable), made the build tool's own ptr32.transform type-check fail with the same spurious
   "redefinition of 'bytes'" error every time, for reasons that didn't trace back to any of those
   specific changes. This sidesteps it by never touching level[]'s declaration at all. */
static s32 BtlChars_GetHitStopLevel(BtlMgrChr *chr) {
    if (BtlChar_TestFlag(chr, 0x125)) {
        /* Part 59 (owner's softlock: Genkidama connecting, and another fighter transforms during its connection cinematic).
           The transformation's pre-cinematic stopped everyone else, the connected pair too, but its model change waited in
           the change queue behind the pair's own (the victim's torn clothes), which only the pair's cinematic finishes: both
           waited for ever. A pre-cinematic whose fighter waits in the queue behind another fighter's change stops nobody
           until its turn comes (the fighter loops its wind-up meanwhile); then it stops everyone, as the rule says. */
        extern s32 BtlChange_PortWaitsBehind(s32 who);
        if (Bt3TagTeam_Enabled() && BtlChange_PortWaitsBehind(*(s32 *)((u8 *)chr + 8))) {
            return 0;
        }
        return 2;
    }
    if (BtlChar_TestFlag(chr, 0x126)) {
        return 1;
    }
    return 0;
}
#endif

/* Decides which fighters are frozen (hit-stop) and counts the freeze timers down. */
void BtlChars_UpdateFreeze(void) {
    s32 level[2];
    s32 i;
    s32 max;
    u8 *bytes;
    BtlMgrChr *chr;
#ifdef PORT
    s32 preFrozen = 0; /* (part 59: fighters stopped by a pre-cinematic this frame) */
#endif

    max = 0;
    bytes = (u8 *)level;
    memset(bytes, 0, sizeof(level));
    for (i = 0; i < BtlChar_GetCount(); i++) {
        chr = BtlChar_Get(i);
#ifdef PORT
        {
            s32 lv = BtlChars_GetHitStopLevel(chr);
            if (i < 2) {
                level[i] = lv;
            }
            if (max < lv) {
                max = lv;
            }
        }
#else
        if (BtlChar_TestFlag(chr, 0x125)) {
            level[i] = 2;
        } else if (BtlChar_TestFlag(chr, 0x126)) {
            level[i] = 1;
        }
        if (max < level[i]) {
            max = level[i];
        }
#endif
    }
    if (max > 0) {
        for (i = 0; i < BtlChar_GetCount(); i++) {
            chr = BtlChar_Get(i);
            chr->freezeNext = 1;
            chr->freezeDelay = 0;
        }
        for (i = 0; i < BtlChar_GetCount(); i++) {
            chr = BtlChar_Get(i);
#ifdef PORT
            if (max == (i < 2 ? level[i] : BtlChars_GetHitStopLevel(chr))) {
#else
            if (max == level[i]) {
#endif
                chr->freezeNext = 0;
                chr->freezeDelay = 0;
                if (max >= 2) {
                    break;
                }
            }
            if (BtlChar_TestFlag(chr, 0x127)) {
                if (max == 1) {
                    chr->freezeNext = 0;
                    chr->freezeDelay = 0;
                }
            }
        }
    }
#ifdef PORT
    if (max > 0 && Bt3TagTeam_Enabled()) {
        /* Phase 1, sub-step 6b (owner's rule): a connected sequence's cinematic (a rush or throw that connected) stops
           only its two fighters; the others fight on. A technique's pre-cinematic (no connection yet) still stops
           everyone, as the original. */
        s32 m = -1;
        for (i = 0; i < BtlChar_GetCount() && m < 0; i++) {
            if (BtlChars_GetHitStopLevel(BtlChar_Get(i)) == max && Bt3TagTeam_SeqMask(i) != 0) { /* (part 79: or assisting) */
                m = i;
            }
        }
        /* Part 54 (owner, correcting part 50): a FULL-SCREEN pre-cinematic (a power's, level 2 hit-stop of a fighter that is in no
           connected sequence) stops EVERYONE else, always, including another pair's running connection cinematic (the
           owner's example: fighter 0 rushing at 1 and fighter 2's power with its pre-cinematic on 3: 0 and 1 kept running).
           The fighter that does it is the one not stopped (the first such in fighter order, as the original's queue). */
        s32 pre = -1;
        for (i = 0; i < BtlChar_GetCount() && pre < 0 && max >= 2; i++) {
            if (BtlChars_GetHitStopLevel(BtlChar_Get(i)) == max && Bt3TagTeam_SeqMask(i) == 0) {
                pre = i;
            }
        }
        if (pre >= 0) {
            for (i = 0; i < BtlChar_GetCount(); i++) {
                chr = BtlChar_Get(i);
                chr->freezeNext = i == pre ? 0 : 1;
                chr->freezeDelay = 0;
                if (i != pre && i < TT_FIGHTER_MAX) { /* (part 130: 4 / 5 too) */
                    preFrozen |= 1 << i;
                }
            }
        } else if (m >= 0) {
            for (i = 0; i < BtlChar_GetCount(); i++) {
                if (i != m && !Bt3TagTeam_InSeqWith(m, i)) { /* (part 79: every member of m's sequence stays stopped) */
                    chr = BtlChar_Get(i);
                    chr->freezeNext = 0;
                    chr->freezeDelay = 0;
                }
                /* (part 83, user's playtest of the clash assist: the losing fighter and its losing assistant are both in
                   their loss action 0x104, both at this level-2 hit-stop: the console runs one hit-stop at a time, so the
                   second loser stayed stopped until the first one's loss was over and the two losses ran one after the
                   other. A member of m's sequence that is itself in 0x104 at the same level is not stopped: both run
                   together.) */
                if (i != m && i < TT_FIGHTER_MAX && Bt3TagTeam_InSeqWith(m, i) && BtlChars_GetHitStopLevel(BtlChar_Get(i)) == max &&
                    BtlAct_GetCurrent(BtlChar_Get(i)) == 0x104 && BtlAct_GetCurrent(BtlChar_Get(m)) == 0x104) {
                    chr = BtlChar_Get(i);
                    chr->freezeNext = 0;
                    chr->freezeDelay = 0;
                }
            }
        }
    }
#endif
#ifdef PORT
    {   /* (Tag Team final scenes: the fighter whose scene plays is not stopped by the other's pose) */
        extern BtlMgrChr *sPortWinShow;
        for (i = 0; i < BtlChar_GetCount(); i++) {
            chr = BtlChar_Get(i);
            if (chr == sPortWinShow) {
                chr->freezeNext = 0;
                chr->freezeDelay = 0;
                /* (part 68: its voice is not paused with the stopped fighters either, Adx_PortFreezeAudio below: the
                   partner's line of a final scene (Krillin's defeat line) started and was paused at once, unheard) */
                if (i < TT_FIGHTER_MAX) {
                    preFrozen &= ~(1 << i);
                }
            }
        }
    }
    {   /* (testing, BT3_TRACE_SEQ: who is frozen next frame while a level 2 hit-stop runs, every 10th fight frame) */
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        extern s32 BtlChar_GetFrame(void);
        if (max >= 2 && Bt3TagTeam_Enabled() && getenv("BT3_TRACE_SEQ") != NULL) {
            s32 mask = 0;
            for (i = 0; i < BtlChar_GetCount() && i < TT_FIGHTER_MAX; i++) { /* (part 130: 6 in a 3 vs 3) */
                if (BtlChar_Get(i)->freezeNext != 0 || BtlChar_Get(i)->freeze > 0) {
                    mask |= 1 << i;
                }
            }
            printf("bt3: freeze: mask %d (max level %d) at fight frame %d", (int)mask, (int)max, (int)BtlChar_GetFrame());
            {   /* (part 60, testing: what a cinematic does while stopped: the demo camera's time, each fighter's motion frame) */
                extern f32 DemoCam_GetTime(void);
                extern s32 DemoCam_IsActive(void);
                extern int Bt3TagTeam_GetRealObjId(int f);
                extern int BtlObj_PortAnimId(int id), BtlObj_PortAnimFrameMilli(int id);
                s32 k;
                printf(" demo %d t %d |", (int)DemoCam_IsActive(), (int)(DemoCam_GetTime() * 1000.0f));
                for (k = 0; k < BtlChar_GetCount() && k < TT_FIGHTER_MAX; k++) {
                    s32 o = Bt3TagTeam_GetRealObjId(k);
                    printf(" %d:%x/%d", (int)k, (unsigned)BtlObj_PortAnimId(o), (int)BtlObj_PortAnimFrameMilli(o));
                }
            }
            printf("%c", 10);
        }
    }
#endif
#ifdef PORT
    {   /* (part 59: the sounds of the fighters a pre-cinematic stops are paused with them, src/sys/adx.c; presentation only) */
        extern void Adx_PortFreezeAudio(s32 frozen, s32 fighters);
        if (Bt3TagTeam_Enabled()) {
            Adx_PortFreezeAudio(preFrozen, BtlChar_GetCount());
        }
    }
#endif
    for (i = 0; i < BtlChar_GetCount(); i++) {
        chr = BtlChar_Get(i);
        if (chr->freeze > 0) {
            s32 v = chr->freeze - 1;

            if (v < 0) {
                v = 0;
            }
            chr->freeze = v;
        }
        if (chr->freezeNext != 0) {
            if (chr->freezeDelay != 0) {
                chr->freezeDelay--;
            } else {
                chr->freeze = chr->freezeNext;
                chr->freezeNext = 0;
            }
        }
    }
}

#ifdef PORT
/* (part 68) 1 when fighter i is outside the connected sequence (a throw) of fighter `found` and has an object of its own:
   Tag Team on, `found` in a sequence, i neither it nor its partner, i's object not theirs (a fighter without a pair
   shares its leader's object). */
static s32 BtlChars_PortOutsideThrow(s32 i, s32 found) {
    s32 p;
    BtlMgrObj *o;

    if (!Bt3TagTeam_Enabled() || found < 0 || found >= TT_FIGHTER_MAX || i >= TT_FIGHTER_MAX) { /* (part 130) */
        return 0;
    }
    p = Bt3TagTeam_SeqPartner(found);
    if (p < 0 || i == found || i == p) {
        return 0;
    }
    o = BtlChar_GetObj(BtlChar_Get(i));
    return o != BtlChar_GetObj(BtlChar_Get(found)) && o != BtlChar_GetObj(BtlChar_Get(p));
}
#endif

/* Sets bit 1 of every fighter object's flags: for the fighter with flag 0x12A only, or for all without one. */
void BtlChars_UpdateObjFlag2(void) {
    s32 i;
    s32 found = -1;
    BtlMgrChr *chr;

    for (i = 0; i < BtlChar_GetCount(); i++) {
#ifdef PORT
        {   /* (part 60: a transformation waiting behind another fighter's change does not hide the others yet) */
            extern s32 BtlChange_PortWaitsBehind(s32 who);
            if (Bt3TagTeam_Enabled() && BtlChange_PortWaitsBehind(i)) {
                continue;
            }
        }
#endif
        if (BtlChar_TestFlag(BtlChar_Get(i), 0x12A)) {
            found = i;
            break;
        }
    }
#ifdef PORT
    {   /* (Tag Team final scenes, btl_seq.c: the fighter whose scene plays is the one shown, not the first with 0x12A) */
        extern BtlMgrChr *sPortWinShow;
        if (sPortWinShow != NULL) {
            for (i = 0; i < BtlChar_GetCount(); i++) {
                if (BtlChar_Get(i) == sPortWinShow) {
                    found = i;
                }
            }
        }
    }
#endif
#ifdef PORT
    {   /* BT3_TRACE_KIBLAST (testing, part 69): who holds flag 0x12A and what each fighter's object bit 1 becomes, on every
           change while any fighter is in a connected sequence or has 0x12A */
        extern int printf(const char *, ...);
        extern int fflush(void *f);
        static s32 on = -1, lastKey = -1;
        if (on < 0) {
            on = getenv("BT3_TRACE_KIBLAST") != NULL;
        }
        if (on) {
            s32 k, key = (found + 1) & 7, seq = 0;
            for (k = 0; k < BtlChar_GetCount() && k < 4; k++) {
                key |= (BtlChar_TestFlag(BtlChar_Get(k), 0x12A) ? 1 : 0) << (3 + k);
                key |= (Bt3TagTeam_SeqPartner(k) & 7) << (7 + 3 * k);
                seq |= Bt3TagTeam_SeqPartner(k) >= 0;
            }
            if (key != lastKey && (seq || found >= 0)) {
                printf("bt3: kiblast: frame %d flag2: found %d, 0x12A of fighters %d%d%d%d, partners %d %d %d %d%c",
                       (int)gBtlChars->frame, (int)found, (key >> 3) & 1, (key >> 4) & 1, (key >> 5) & 1, (key >> 6) & 1,
                       Bt3TagTeam_SeqPartner(0), Bt3TagTeam_SeqPartner(1), Bt3TagTeam_SeqPartner(2), Bt3TagTeam_SeqPartner(3), 10);
                fflush((void *)0);
            }
            lastKey = key;
        }
    }
#endif
    if (found < 0) {
        for (i = 0; i < BtlChar_GetCount(); i++) {
            chr = BtlChar_Get(i);
#ifdef PORT
            if (Bt3TagTeam_Absent(i)) { /* (match setup: an absent fighter's record shares its leader's object) */
                continue;
            }
#endif
            if (BtlChar_TestFlag(chr, 0x30) || BtlChar_TestFlag(chr, 0xB)) {
                BtlChar_GetObj(chr)->flags &= ~2;
            } else {
                BtlChar_GetObj(chr)->flags |= 2;
            }
        }
    } else {
        for (i = 0; i < BtlChar_GetCount(); i++) {
            chr = BtlChar_Get(i);
#ifdef PORT
            if (Bt3TagTeam_Absent(i)) {
                continue;
            }
#endif
            if (i == found
#ifdef PORT
                /* (part 68: a throw (flag 0x12A) between two fighters showed only the thrower's things: with Tag Team the
                   others fight on, and their plain ki blasts, which draw only while their fighter's object has bit 1,
                   vanished for as long as the throw lasted (they still hit). A fighter outside the throw's connected
                   sequence, with an object of its own, keeps its own bit.) */
                || BtlChars_PortOutsideThrow(i, found)
#endif
            ) {
                if (BtlChar_TestFlag(chr, 0x30) || BtlChar_TestFlag(chr, 0xB)) {
                    BtlChar_GetObj(chr)->flags &= ~2;
                } else {
                    BtlChar_GetObj(chr)->flags |= 2;
                }
            } else {
                BtlChar_GetObj(chr)->flags &= ~2;
            }
        }
    }
}

/* Clears bit 1 of every fighter object's flags. */
void BtlChars_ClearObjFlag2(void) {
    s32 i;

    for (i = 0; i < BtlChar_GetCount(); i++) {
        BtlChar_GetObj(BtlChar_Get(i))->flags &= ~2;
    }
}

#ifdef PORT
/* (part 198) Fighters left out of this frame's fighter-against-fighter step while another pair's connected sequence
   runs, one bit per fighter (btl_char_hit.c HIT_ABSENT, eft_det_a.c BtlBodyHit_Update). Set and cleared inside
   BtlChars_UpdateCollision only: always 0 between frames, never part of the saved state. */
s32 gBtlCollPortSkip = 0;

/* (part 198, P196_AGARRE_AJENO.md) Tag Team: the fighters a frozen connected sequence leaves out of the step, or 0 for
   the original rule (no step at all while somebody is frozen). Non-zero only when every frozen fighter is frozen by a
   connected sequence (Bt3TagTeam_SeqMask != 0: not a pre-cinematic, not a plain hit-stop) and two enemies outside every
   connected sequence are left to fight: then the result is the members of every running sequence (the frozen pair and
   its sequence's fighter that runs the cinematic, and the fighters of a second sequence too: they kept the original
   rule, no step during their sequence). An absent fighter (match setup) is in no test anyway and not looked at.
   BT3_NO_FOREIGNGRAB_HIT=1 (testing): always 0, the old rule. BT3_TRACE_FGHIT=1 (testing): a line per frame where it
   is (or, with BT3_NO_FOREIGNGRAB_HIT, would be) non-zero. */
static s32 BtlChars_PortForeignSeqSkip(void) {
    static s32 off = -1, trace;
    s32 i, j, n = BtlChar_GetCount() < TT_FIGHTER_MAX ? BtlChar_GetCount() : TT_FIGHTER_MAX;
    s32 frozen = 0, seq = 0;

    if (off < 0) {
        off = getenv("BT3_NO_FOREIGNGRAB_HIT") != NULL && atoi(getenv("BT3_NO_FOREIGNGRAB_HIT")) != 0;
        trace = getenv("BT3_TRACE_FGHIT") != NULL;
    }
    if ((off && !trace) || !Bt3TagTeam_Enabled() || BtlChar_GetCount() > TT_FIGHTER_MAX) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        if (Bt3TagTeam_Absent(i)) {
            continue;
        }
        if (BtlChar_IsFrozen(BtlChar_Get(i))) {
            if (Bt3TagTeam_SeqMask(i) == 0) {
                return 0; /* (a pre-cinematic, a hit-stop: everyone else stopped, the original rule) */
            }
            frozen |= 1 << i;
        }
        seq |= Bt3TagTeam_SeqMask(i);
    }
    if (frozen == 0) {
        return 0;
    }
    if (trace) {   /* (two connected sequences at once: each one's members) */
        s32 first = 0;
        for (i = 0; i < n; i++) {
            s32 m = Bt3TagTeam_Absent(i) ? 0 : Bt3TagTeam_SeqMask(i);
            if (m != 0 && first == 0) {
                first = m;
            } else if (m != 0 && m != first) {
                extern int printf(const char *, ...);
                extern s32 BtlChar_GetFrame(void);
                printf("bt3: fghit: fight frame %d: two connected sequences 0x%x and 0x%x, frozen 0x%x%c", (int)BtlChar_GetFrame(),
                       (unsigned)first, (unsigned)m, (unsigned)frozen, 10);
                break;
            }
        }
    }
    for (i = 0; i < n; i++) {
        if ((seq >> i) & 1 || Bt3TagTeam_Absent(i) || Bt3TagTeam_IsOut(i)) {
            continue;
        }
        for (j = i + 1; j < n; j++) {
            if (!((seq >> j) & 1) && !Bt3TagTeam_Absent(j) && !Bt3TagTeam_IsOut(j) && Bt3TagTeam_Foes(i, j)) {
                if (trace) {
                    extern int printf(const char *, ...);
                    extern s32 BtlChar_GetFrame(void);
                    printf("bt3: fghit: fight frame %d: frozen 0x%x, fighters 0x%x of connected sequences left out, %s%c",
                           (int)BtlChar_GetFrame(), (unsigned)frozen, (unsigned)seq,
                           off ? "no step (BT3_NO_FOREIGNGRAB_HIT, the old rule)" : "the step runs for the others", 10);
                }
                return off ? 0 : seq;
            }
        }
    }
    return 0;
}
#endif

/* Runs the fighter-against-fighter pass, or the per-fighter fallback while somebody is frozen. */
void BtlChars_UpdateCollision(void) {
    s32 i;
    s32 nobodyFrozen = 1;

#ifdef PORT
    {   /* (part 198, P196_AGARRE_AJENO.md: in Tag Team a connected sequence (a rush / throw / technique that connected)
           stops only its own fighters, the others fight on (sub-step 6b), but the original rule below ran no step at all
           while anybody was frozen: the others' blows touched with no damage, measured 5 frames in a 3 vs 3 and 44 frames
           of a 2 vs 2 COM fight. Now the step runs for the others, with every fighter of a running sequence left out as
           an absent fighter is: those keep exactly the original frozen frame (no target, no test), and they are shielded
           from the others anyway (Bt3TagTeam_IsShielded). No hit-stop of its own for such a blow (the user's choice).) */
        s32 skip = BtlChars_PortForeignSeqSkip();
        if (skip != 0) {
            for (i = 0; i < BtlChar_GetCount(); i++) {
                if ((skip >> i) & 1) {
                    BtlColl_UpdateFrozen(BtlChar_Get(i)); /* (as the frozen frame: also when a clash / rush ends the step early) */
                }
            }
            gBtlCollPortSkip = skip;
            BtlBodyHit_Update();
            BtlColl_Update();
            gBtlCollPortSkip = 0;
            return;
        }
    }
#endif
    for (i = 0; i < BtlChar_GetCount(); i++) {
        if (BtlChar_IsFrozen(BtlChar_Get(i))) {
            nobodyFrozen = 0;
            break;
        }
    }
    if (nobodyFrozen) {
        BtlBodyHit_Update();
        BtlColl_Update();
    } else {
        for (i = 0; i < BtlChar_GetCount(); i++) {
            BtlColl_UpdateFrozen(BtlChar_Get(i));
        }
    }
}

/* Raises this frame's battle events for one fighter. */
void BtlChar_RaiseEvents(BtlMgrChr *chr) {
    BtlMgrGauge *g = BtlMember_GetActiveGauge(chr);
    s32 lost = g->healthMax - g->health;
    s32 tech;

    if (lost >= 70000) {
        BtlEvent_Raise(chr->side, 0x1C);
    } else if (lost >= 60000) {
        BtlEvent_Raise(chr->side, 0x1B);
    } else if (lost >= 50000) {
        BtlEvent_Raise(chr->side, 0x1A);
    } else if (lost >= 40000) {
        BtlEvent_Raise(chr->side, 0x19);
    } else if (lost >= 30000) {
        BtlEvent_Raise(chr->side, 0x18);
    } else if (lost >= 20000) {
        BtlEvent_Raise(chr->side, 0x17);
    } else if (lost >= 10000) {
        BtlEvent_Raise(chr->side, 0x16);
    }
    if (g->ki == g->kiMax) {
        BtlEvent_Raise(chr->side, 0x1D);
    }
    if (g->blast == g->blastMax) {
        BtlEvent_Raise(chr->side, 0x1E);
    }
    if (BtlChar_IsFlagRaised(chr, 6)) {
        BtlEvent_Raise(chr->side, 0x1F);
    }
    if (BtlCharApi_EnteredTechnique(chr->objId)) {
        switch (BtlAct_GetCurrentClass(chr)) {
        case 2:
            BtlEvent_Raise(chr->side, 0x26);
            break;
        case 3:
            BtlEvent_Raise(chr->side, 0x27);
            break;
        case 4:
            BtlEvent_Raise(chr->side, 0x28);
            break;
        }
    }
    if (BtlCharApi_IsSkillStart(chr->objId)) {
        switch (BtlAct_GetCurrentClass(chr)) {
        case 0:
            BtlEvent_Raise(chr->side, 0x24);
            break;
        case 1:
            BtlEvent_Raise(chr->side, 0x25);
            break;
        }
    }
    if (BtlChar_TestFlag(chr, 8)) {
        switch (BtlAct_GetCurrent(chr)) {
        case 0x130:
        case 0x131:
        case 0x132:
            BtlEvent_Raise(chr->side, 0x14);
            break;
        case 0x89:
        case 0x8A:
        case 0x8B:
        case 0x8C:
            BtlEvent_Raise(chr->side, 0x42);
            break;
        case 0x41:
            BtlEvent_Raise(chr->side, 0x44);
            break;
        case 0x42:
            BtlEvent_Raise(chr->side, 0x45);
            break;
        case 0x19:
            if (chr->unkD68 > 0) {
                BtlEvent_Raise(chr->side, 0x31);
            }
            break;
        case 0xFA:
        case 0xFC:
            BtlEvent_Raise(chr->side, 0x15);
            break;
        case 0x43:
            BtlEvent_Raise(chr->side, 0x21);
            break;
        }
    }
    if (BtlChar_IsFlagRaised(chr, 0x5B)) {
        tech = BtlAtk_GetId(chr);
        switch (tech) {
        case 0x00:
        case 0x01:
        case 0x02:
        case 0x03:
        case 0x04:
        case 0x05:
        case 0x06:
        case 0x07:
        case 0x08:
        case 0x09:
        case 0x0A:
            BtlEvent_Raise(chr->side, 0x3D);
            break;
        case 0x67:
        case 0x68:
        case 0x69:
        case 0x6A:
        case 0x6B:
            BtlEvent_Raise(chr->side, 0x34);
            break;
        case 0x3E:
        case 0x3F:
        case 0x40:
        case 0x41:
        case 0x42:
            BtlEvent_Raise(chr->side, 0x3E);
            BtlChar_SetFrameBits(chr, 0x20);
            if (chr->unkD70 > 0) {
                BtlChar_SetFrameBits(chr, 0x100000);
            }
            break;
        case 0x43:
        case 0x44:
        case 0x45:
        case 0x46:
            BtlEvent_Raise(chr->side, 0x32);
            BtlChar_SetFrameBits(chr, 0x20);
            if (chr->unkD68 > 0) {
                BtlChar_SetFrameBits(chr, 0x100000);
            }
            break;
        case 0x55:
            BtlEvent_Raise(chr->side, 0x33);
            break;
        case 0x23:
        case 0x25:
        case 0x27:
            BtlEvent_Raise(chr->side, 0x40);
            break;
        case 0x29:
        case 0x2B:
        case 0x2D:
            BtlEvent_Raise(chr->side, 0x56);
            break;
        case 0x8A:
            BtlEvent_Raise(chr->side, 0x3F);
            break;
        case 0x53:
            BtlEvent_Raise(chr->side, 0x4B);
            BtlChar_SetFrameBits(chr, 0x80000);
            break;
        case 0x10:
        case 0x52:
        case 0x58:
        case 0x60:
        case 0x65:
        case 0x6F:
        case 0x72:
        case 0x74:
        case 0x7B:
        case 0x7D:
        case 0x90:
        case 0x92:
            BtlEvent_Raise(chr->side, 0x4B);
            break;
        case 0x75:
        case 0x76:
        case 0x77:
        case 0x78:
            BtlChar_SetFrameBits(chr, 0x2000000);
            break;
        }
        switch (tech) {
        case 0x1D:
        case 0x3E:
        case 0x67:
            BtlEvent_Raise(chr->side, 0x37);
            break;
        case 0x1E:
        case 0x3F:
        case 0x68:
            BtlEvent_Raise(chr->side, 0x38);
            break;
        case 0x1F:
        case 0x40:
        case 0x69:
            BtlEvent_Raise(chr->side, 0x39);
            break;
        case 0x20:
        case 0x41:
        case 0x6A:
            BtlEvent_Raise(chr->side, 0x3A);
            break;
        case 0x21:
        case 0x42:
        case 0x6B:
            BtlEvent_Raise(chr->side, 0x3B);
            break;
        }
    }
    if (BtlChar_TestFlag(chr, 0x70)) {
        BtlEvent_Raise(chr->side, 0x43);
    }
    if (BtlChar_IsFlagRaised(chr, 0xBE)) {
        BtlEvent_Raise(chr->side, 0x23);
    }
    if (BtlChar_TestFlag(chr, 0xBF)) {
        BtlEvent_Raise(chr->side, 0x47);
    }
    if (BtlChar_TestFlag(chr, 0xC1)) {
        BtlEvent_Raise(chr->side, 0x46);
        BtlChar_SetFrameBits(chr, 0x800000);
    }
    if (BtlChar_TestFlag(chr, 0x6C)) {
        BtlEvent_Raise(chr->side, 0x57);
    }
    if (BtlChar_TestFlag(chr, 3)) {
        BattleResult *res = BattleResult_GetPtr();
        s32 opp = Bt3TagTeam_Side(BtlOpp_GetPlayer(chr)); /* (the opponent's team: BtlOpp_GetPlayer gives its fighter; part 160: its side) */

        if (res->unk1C[opp] < chr->unkD40) {
            res->unk1C[opp] = chr->unkD40;
        }
        if (res->unk24[opp] < chr->unkD44) {
            res->unk24[opp] = chr->unkD44;
        }
#ifdef PORT
        extern int Bt3TagTeam_Ffa(void); /* (part 125: the free-for-all's time up: always its rule) */
        if (Bt3TagTeam_Enabled() && (Bt3TagTeam_HasPair(chr->side) || Bt3TagTeam_Ffa())) {
            /* (6b: a Tag Team time up is won by the team with more total health, its fighters summed; the console's
               ratio of one fighter's members would be overwritten by the team's other fighter) */
            extern int Bt3TagTeam_TeamHealth(int team);
            res->health[chr->side] = (f32)Bt3TagTeam_TeamHealth(chr->side);
        } else
#endif
        res->health[chr->side] = BtlMember_GetTeamHealthRatio(chr) * 100.0f;
        if (BtlMember_GetActiveGauge(chr)->health == 1) {
            if (BtlMember_CountAlive(BtlChar_Get(BtlOpp_GetPlayer(chr))) <= 0) {
                BtlEvent_Raise(chr->side, 0x54);
            }
        }
    }
    if (BtlInput_IsPressed(chr, 0x2000) && BtlCtrl_CanAct(chr->side)) {
        BtlEvent_Raise(chr->side, 0x50);
    }
    if (BtlChar_TestFlag(chr, 7)) {
        BtlEvent_Raise(chr->side, 0x49);
    }
    if (BtlChar_IsFlagRaised(chr, 0x84)) {
        BtlChar_SetFrameBits(chr, 0x4000000);
    }
    if (BtlChar_IsFlagRaised(chr, 0xA4)) {
        BtlChar_SetFrameBits(chr, 0x1000000);
    }
#ifdef PORT
    {   /* (part 206, testing: BT3_TRAINER, port/src/bt3_trainer.c) the tick's look at the fighters; changes nothing */
        extern void Bt3Trainer_Tick(void *chr);
        Bt3Trainer_Tick(chr);
    }
    {   /* (part 276) the match summary's counters, per fighter (port/src/bt3_matchstats.c, game state); reads only */
        extern void Bt3MatchStats_Tick(void *chr, int objId);
        Bt3MatchStats_Tick(chr, chr->objId);
    }
#endif
}

/* When any fighter raised flag 0xF9, resets every fighter for the next round and the 0x2000 effect tasks. */
void BtlChars_CheckRoundReset(void) {
    s32 i;
    s32 any = 0;

    for (i = 0; i < BtlChar_GetCount(); i++) {
        if (BtlChar_TestFlag(BtlChar_Get(i), 0xF9)) {
            any = 1;
            break;
        }
    }
    if (any) {
        for (i = 0; i < BtlChar_GetCount(); i++) {
#ifdef PORT
            if (Bt3TagTeam_Absent(i)) { /* (match setup: an absent fighter is never reset) */
                continue;
            }
#endif
            BtlChar_ResetRound(BtlChar_Get(i));
        }
        BtlScene_Reset(BTL_SCENE_RESET_2000);
    }
}

/* Re-reads the bonus levels of each member whose request flag (0x103 + n) is set. */
void BtlChar_ApplyBonusRequests(BtlMgrChr *chr) {
    s32 i;

    for (i = 0; i < BTL_CHR_MEMBER_MAX; i++) {
        if (BtlChar_TestFlag(chr, i + 0x103)) {
            BtlChar_CopyMemberBonus(chr, i);
            BtlChar_ClearFlag(chr, i + 0x103);
        }
    }
}

/* Re-reads the ability words of each member whose request flag (0x108 + n) is set. */
void BtlChar_ApplyAbilityRequests(BtlMgrChr *chr) {
    s32 i;

    for (i = 0; i < BTL_CHR_MEMBER_MAX; i++) {
        if (BtlChar_TestFlag(chr, i + 0x108)) {
            BtlChar_CopyMemberAbility(chr, i);
            BtlChar_ClearFlag(chr, i + 0x108);
        }
    }
}

/* Phase 2 body: builds this frame's input record from the pad. */
void BtlChar_SampleInput(BtlMgrChr *chr) {
    if (!BTLMGR_STOPPED(chr)) {
        BtlChar_SetStage(chr, BTL_CHR_STAGE_SAMPLE);
        BtlInput_Sample(chr);
    }
}

/* Phase 3 body: keeps last frame's values, clears the per-frame state and consumes the input record. */
#ifdef PORT
/* (part 107, new mechanics 7, bt3_newmech.c Bt3NewMech_FreshAfterFreeze) sPortWasStopped[i]: fighter i was stopped on
   the frame before (its pad not sampled on this one's phase 2). sPortFresh[i]: its pad was sampled again on this frame
   (BtlChar_PortFreshNow, read by btl_char_move.c's Circle window). Game state. */
static s32 sPortWasStopped[8], sPortFresh[8];
s32 BtlChar_PortFreshNow(s32 i) {
    return i >= 0 && i < 8 ? sPortFresh[i] : 0;
}
#endif
void BtlChar_BeginFrame(BtlMgrChr *chr) {
    if (BTLMGR_STOPPED(chr)) {
#ifdef PORT
        if (chr->index >= 0 && chr->index < 8) {
            sPortWasStopped[chr->index] = 1;
        }
#endif
        BtlInput_Stub(chr);
        return;
    }
#ifdef PORT
    if (chr->index >= 0 && chr->index < 8) {
        sPortFresh[chr->index] = 0;
    }
    if (chr->index >= 0 && chr->index < 8 && sPortWasStopped[chr->index]) {
        extern int Bt3NewMech_FreshAfterFreeze(void), Bt3NewMech_Trace(void);
        extern s32 BtlInput_PortNewlyHeld(void *chr);
        sPortWasStopped[chr->index] = 0;
        /* (only when the live pad holds a button the stale record does not: a button pressed during the freeze and still
           held. A press made on the freeze's first tick and already let go keeps the stale record, which sees it: that
           way of dodging stays as the original) */
        extern s32 Bt3TtRec_PlayFresh(s32 f); /* (part 150: a recording played back says it, not the live pad / AI) */
        s32 playFresh = Bt3TtRec_PlayFresh(chr->index);
        if (playFresh >= 0 ? playFresh : (Bt3NewMech_FreshAfterFreeze() && BtlInput_PortNewlyHeld(chr))) {
            if (Bt3NewMech_Trace()) {
                extern int printf(const char *, ...);
                printf("bt3: newmech: fighter %d unfrozen at fight frame %d holding a new button: its pad sampled again%c",
                       (int)chr->index, (int)gBtlChars->frame, 10);
            }
            BtlInput_Sample(chr);
            sPortFresh[chr->index] = 1;
        }
    }
#endif
    BtlChar_SetStage(chr, BTL_CHR_STAGE_INPUT);
    chr->prevPose = chr->pose;
#ifdef PORT
    {   /* BT3_OBJ_CHECK (testing): a fighter without an object */
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        static s32 said, on = -1;
        if (on < 0) {
            on = getenv("BT3_OBJ_CHECK") != NULL;
        }
        if (!said && on && BtlChar_GetObj(chr) == NULL) {
            said = 1;
            printf("bt3: objects: fighter %d (objId %d, side %d) has no object at fight frame %d%c", (int)chr->index,
                   (int)chr->objId, (int)chr->side, (int)gBtlChars->frame, 10);
        }
    }
#endif
    BtlChar_ObjToPose(chr);
    BtlChar_GetPos(chr)->unkA0 = 0;
    BtlChar_GetPos(chr)->unkA4 = 0;
    BtlChar_ClearSnapshots(chr);
    chr->prevAction = chr->action;
    chr->prev964 = chr->unk964;
    chr->prev974 = chr->unk974;
    BtlAnim_SetObjRate(chr, 1.0f);
    BtlAnim_SetRate(chr, 1.0f);
    chr->unkD4C = 0;
    chr->unkD50 = 0;
    BtlChar_SetLookEnabled(chr, 0);
    BtlChar_TickVoiceTimers(chr);
    BtlColl_ClearActionBits(chr);
    chr->prev1262 = chr->unk1262;
    memset(&chr->unk1262, 0, sizeof(chr->unk1262));
    if (BtlChar_TestFlag(chr, 6)) {
        chr->unkD6C = BtlParam_GetUnk70(chr);
        chr->unkD74 = BtlParam_GetUnk72(chr);
    } else {
        chr->unkD6C = 1;
        chr->unkD74 = 1;
    }
    if (BtlMember_HasAbility(chr, 1)) {
        chr->unkD6C += 2;
    } else if (BtlMember_HasAbility(chr, 0)) {
        chr->unkD6C += 1;
    }
    if (BtlMember_HasAbility(chr, 3)) {
        chr->unkD74 += 2;
    } else if (BtlMember_HasAbility(chr, 2)) {
        chr->unkD74 += 1;
    }
    chr->frameBits = 0;
    chr->unk1590 = -1;
    chr->unk1594 = -1;
    BtlInput_Update(chr);
    BtlChar_ApplyBonusRequests(chr);
    BtlChar_ApplyAbilityRequests(chr);
}

/* Phase 3 body: sets the held flag of the sequence state (1 intro, 2 ready, 3 fight, 4 after) and flag 0x135. */
void BtlChar_UpdateSeqFlags(BtlMgrChr *chr) {
    if (BTLMGR_STOPPED(chr)) {
        return;
    }
    BtlChar_ClearFlag(chr, 1);
    BtlChar_ClearFlag(chr, 2);
    BtlChar_ClearFlag(chr, 3);
    BtlChar_ClearFlag(chr, 4);
    switch (BtlSeq_GetState()) {
    case 0:
    case 1:
        BtlChar_SetHeldFlag(chr, 1);
        break;
    case 2:
        BtlChar_SetHeldFlag(chr, 2);
        break;
    case 3:
        BtlChar_SetHeldFlag(chr, 3);
        break;
    case 4:
    case 5:
    case 6:
        BtlChar_SetHeldFlag(chr, 4);
        break;
    }
    BtlChar_UpdateLockOn(chr);
    if (BTL_TIMESTOP_FOR(chr)) {
        BtlChar_SetHeldFlag(chr, 0x135);
    } else {
        BtlChar_ClearFlag(chr, 0x135);
    }
    if (BtlChar_IsFlagDropped(chr, 0x135)) {
        BtlChar_ResetObjWork(chr);
    }
    if (!BtlChar_TestFlag(chr, 0xAF)) {
        BtlChar_ClearFlag(chr, 0x80);
    }
}

/* Phase 4 body 1: seven BtlChar_PlaceRestart.. passes, then pose -> object, object update, object -> pose. */
void BtlChar_UpdateMotion(BtlMgrChr *chr) {
    BtlMgrObj *obj = BtlChar_GetObj(chr);

    if (BTLMGR_STOPPED(chr)) {
        return;
    }
    BtlMove_UpdateAction(chr);
    if (BtlChar_TestFlag(chr, 0x2B)) {
        BtlObj_SaveNodePositions(obj, 1);
    } else {
        BtlObj_SaveNodePositions(obj, 0);
    }
    BtlChar_PlaceRestart(chr);
    BtlChar_PlaceCenter(chr);
    BtlChar_PlaceRelative(chr);
    BtlChar_PlaceOnPath(chr);
    BtlChar_PlaceCenterHigh(chr);
    BtlChar_PlaceSaved(chr);
    BtlChar_PlaceWarp(chr);
    BtlChar_PoseToObj(chr, 1);
    BtlObjAnim_SamplePose(obj);
    BtlObjAnim_UpdateEvents(obj);
    BtlChar_UpdateLean(chr);
    BtlFx_UpdateObjEvents(chr);
    BtlObjPose_CalcMatrices(obj);
    BtlChar_ObjToPose(chr);
    BtlChar_UpdateLookOffset(chr);
}

/* Phase 4 body 2 (stage 6). */
void BtlChar_UpdateStage6(BtlMgrChr *chr) {
    if (!BTLMGR_STOPPED(chr)) {
        BtlChar_SetStage(chr, BTL_CHR_STAGE_6);
        BtlOpp_MirrorFlags(chr);
        BtlPartner_Update(chr);
    }
}

/* Phase 4 body 3 (stage 7). */
void BtlChar_UpdateStage7(BtlMgrChr *chr) {
    BtlMgrObj *obj = BtlChar_GetObj(chr);

    if (!BTLMGR_STOPPED(chr)) {
        BtlChar_SetStage(chr, BTL_CHR_STAGE_7);
        BtlMove_PushOut(chr);
        BtlMove_ApplyOrbit(chr);
        BtlChar_PoseToObj(chr, 0);
        BtlObjPose_CalcMatrices(obj);
        BtlChar_ObjToPose(chr);
    }
}

/* Phase 4 body 4 (stage 8). */
void BtlChar_UpdateStage8(BtlMgrChr *chr) {
    BtlMgrObj *obj;
    s32 flag = 1;
    s32 started;

    obj = BtlChar_GetObj(chr);
    if (BTLMGR_STOPPED(chr)) {
        return;
    }
    BtlChar_SetStage(chr, BTL_CHR_STAGE_8);
    BtlMove_ClampToStage(chr);
    BtlChar_PoseToObj(chr, 0);
    BtlObjPose_CalcMatrices(obj);
    if (BtlChar_TestFlag(chr, 0x55)) {
        BtlObjBody_Warp(obj, chr->unk1310);
        flag = 0;
    }
    started = 0;
    if (gBtlChars->flags & BTL_CHARS_STARTED) {
        started = 1;
    }
    if (BTL_TIMESTOP_FOR(chr)) {
        started = 0;
    }
    StgCol_UpdateFighter(obj, flag, BtlCharApi_IsChanging(chr->objId) ? 0 : started);
    StgGround_UpdateFighter(obj);
    BtlChar_ObjToPose(chr);
}

/* Phase 4 body 5 (stage 9). */
void BtlChar_UpdateStage9(BtlMgrChr *chr) {
    BtlMgrObj *obj = BtlChar_GetObj(chr);

    if (!BTLMGR_STOPPED(chr)) {
        BtlChar_SetStage(chr, BTL_CHR_STAGE_9);
        BtlColl_UpdateGround(chr);
        BtlChar_PoseToObj(chr, 0);
        BtlObjPose_CalcMatrices(obj);
    }
}

/* Phase 4 body 6: the fighter's own camera, then the object's final placement. */
void BtlChar_UpdateCamera(BtlMgrChr *chr) {
    BtlMgrObj *obj = BtlChar_GetObj(chr);

    if (!BTLMGR_STOPPED(chr)) {
        ChrCam_StartCut(chr);
        ChrCam_UpdateDemo(chr);
        ChrCam_UpdateInput(chr);
        BtlObj_SetMoveVec(obj, BtlChar_GetPos(chr)->unk30);
        BtlObj_UpdateChains(obj);
        BtlChar_UpdateHead(chr);
        BtlObjPose_CalcMatrices(obj);
        BtlFx_UpdateAll(chr);
        BtlObjHit_BuildVolumes(obj);
    }
}

/* Phase 4 body 7 (stage 10). */
void BtlChar_UpdateStage10(BtlMgrChr *chr) {
    if (!BTLMGR_STOPPED(chr)) {
        BtlChar_SetStage(chr, BTL_CHR_STAGE_10);
        BtlPartner_UpdateEvents(chr);
        BtlFx_UpdateAfterHits(chr);
    }
}

/* Phase 5 body: after the effect scene: low-health state and the vector pushed onto the opponent. */
void BtlChar_PostScene(BtlMgrChr *chr) {
    BtlMgrChr *opp;

    if (BTLMGR_STOPPED(chr)) {
        return;
    }
    BtlChar_ObjToPose(chr);
    ChrCam_Update(chr);
    BtlFx_UpdatePostScene(chr);
    if (BtlMember_GetActiveGauge(chr)->health < 10000) {
        BtlMember_GetActiveGauge(chr)->lowHealth = 1;
        if (!(BtlParam_GetUnk0(chr) & 0x80) && chr->unkE14 <= 0 && chr->unkE18 <= 0 && !BtlChar_TestFlag(chr, 6)) {
            BtlMember_GetActiveGauge(chr)->lowHealthIdle = 1;
        } else {
            BtlMember_GetActiveGauge(chr)->lowHealthIdle = 0;
        }
    } else {
        BtlMember_GetActiveGauge(chr)->lowHealthIdle = 0;
        BtlMember_GetActiveGauge(chr)->lowHealth = 0;
    }
    opp = BtlChar_Get(BtlOpp_GetPlayer(chr));
    if (BtlChar_TestFlag(chr, 0x97)) {
        if (!BtlChar_TestFlag(chr, 0x30)) {
            BtlChar_GetSnapDelta(chr, opp->unkF30, 1, 4);
        } else {
            Vec4_SetZero(opp->unkF30);
        }
    } else {
        Vec4_SetZero(opp->unkF30);
    }
}

/* Phase 6 body 1: late per-fighter updates and the status-table penalty while gauge.unk30 is on. */
void BtlChar_UpdateLate(BtlMgrChr *chr) {
    BtlMgrObj *obj = BtlChar_GetObj(chr);

    if (BTLMGR_STOPPED(chr)) {
        return;
    }
    BtlFx_UpdateLate(chr);
    BtlChar_StopVoiceOnFlag(chr);
    BtlCharSnd_PlayTechSounds(chr);
    BtlMove_UpdateAnimVoice(chr);
    BtlStat_ClearFrameMods(chr);
    if (BtlChar_TestMemberUnk70(chr)) {
        OBJ_WORD_18028(obj) = 1;
        BtlStat_SetFrameMod(chr, 0, -10, 1);
        BtlStat_SetFrameMod(chr, 1, -10, 1);
        BtlStat_SetFrameMod(chr, 2, -10, 1);
        BtlStat_SetFrameMod(chr, 3, -10, 1);
    } else {
        OBJ_WORD_18028(obj) = 0;
    }
}

/* Phase 6 body 2 (stages 11, 12): final pose vectors and the frame's battle events. */
void BtlChar_EndFrame(BtlMgrChr *chr) {
    BtlMgrPose *pose = BtlChar_GetPos(chr);

    if (BTLMGR_STOPPED(chr)) {
        return;
    }
    BtlChar_SetStage(chr, BTL_CHR_STAGE_EVENTS);
    if (!BtlChar_TestFlag(chr, 0x24)) {
        BtlChar_GetSnapDelta(chr, pose->unk30, 0, 1);
        BtlChar_GetMoveSince(chr, pose->unk40, 0);
    } else {
        Vec4_SetZero(pose->unk30);
        Vec4_SetZero(pose->unk40);
    }
    BtlChar_RaiseEvents(chr);
    BtlChar_UpdateVibration(chr);
    BtlChar_SetStage(chr, BTL_CHR_STAGE_END);
}

/* Allocates the roster for `count` fighters and resets it. */
void BtlChar_AllocAll(s32 count) {
    gBtlChars = Heap_Alloc(sizeof(BtlCharMgr), 0x20, 0, HEAP_ANY);
    memset(gBtlChars, 0, sizeof(BtlCharMgr));
    gBtlChars->chars = Heap_Alloc(count * 0x1600, 0x20, 0, HEAP_ANY);
    memset(gBtlChars->chars, 0, count * 0x1600);
    gBtlChars->unk8 = Heap_Alloc(count * 0x34, 0x20, 0, HEAP_ANY);
    memset(gBtlChars->unk8, 0, count * 0x34);
    gBtlChars->unkC = Heap_Alloc(count * 0x34, 0x20, 0, HEAP_ANY);
    memset(gBtlChars->unkC, 0, count * 0x34);
    gBtlChars->count = count;
    gBtlChars->tbl[0] = FILE_TABLE(gCommonRes->data[0], 3);
    gBtlChars->tbl[1] = FILE_TABLE(gCommonRes->data[0], 5);
    gBtlChars->tbl[2] = FILE_TABLE(gCommonRes->data[0], 6);
    gBtlChars->tbl[3] = FILE_TABLE(gCommonRes->data[0], 7);
    gBtlChars->tbl[4] = FILE_TABLE(gCommonRes->data[0], 8);
    gBtlChars->tbl[5] = FILE_TABLE(gCommonRes->data[0], 9);
    BtlChar_ResetAll();
    BtlCharSnd_Init();
#ifdef PORT
    /* F1 > Tech: the community's fixes of the game's mechanics (port/src/bt3_*.c), for this fight, as set when it
       starts; never online (both sides would have to agree: they keep the game's own rules) */
    Bt3Gameplay_EndMatch();
    if (!Port_NetSession() && !Port_NetActive()) {
        struct Bt3GameplayRules rules = Bt3Gameplay_MakeRules(Port_Setting("tech_zcounter2", 0) != 0,
                                                              Port_Setting("tech_bombardment", 0) != 0, BT3_GAMEPLAY_OFFLINE);
        if (rules.flags != 0) {
            Bt3Gameplay_BeginMatch(&rules, BT3_GAMEPLAY_OFFLINE);
        }
    }
    {   /* Part 62: the Tag Team "New mechanics" option for this fight (port/src/bt3_newmech.c), taken once, kept in the game state */
        extern void Bt3NewMech_BeginFight(void);
        Bt3NewMech_BeginFight();
    }
#endif
}

/* Frees the roster. */
void BtlChar_FreeAll(void) {
#ifdef PORT
    Bt3Gameplay_EndMatch();
#endif
    Heap_Free(gBtlChars->unkC);
    Heap_Free(gBtlChars->unk8);
    Heap_Free(gBtlChars->chars);
    Heap_Free(gBtlChars);
    gBtlChars = NULL;
}

/* Zeroes the manager's state and every fighter, then sets each fighter up from the battle setup. */
void BtlChar_ResetAll(void) {
    s32 i;
    BtlMgrChr *chr;
    s32 pad;

#ifdef PORT
    Bt3ZCounter2_Reset();
    {   /* (part 276) a new fight: the match summary's counters start again (port/src/bt3_matchstats.c) */
        extern void Bt3MatchStats_Reset(void);
        Bt3MatchStats_Reset();
    }
#endif

    for (i = 0; i < BtlChar_GetCount(); i++) {
        BtlPartner_Release(BtlChar_Get(i));
    }
    gBtlChars->frame = 0;
    gBtlChars->unk18 = 0;
    gBtlChars->flags = 0;
    gBtlChars->unk1C = 0;
    memset(gBtlChars->unkA0, 0, 0x90);
    memset(gBtlChars->unk138, 0, 0x140);
    /* Phase 1 sub-step 5 (PHASE1_PLAN.md): unk40 grew (see btl_char_mgr.h) to cover Tag Team's
       extra clash slots -- sizeof instead of the original literal 0x60, so the grown part (slot
       1's clash state) actually gets cleared on a reset too, instead of keeping stale garbage
       across battle restarts. */
    memset(gBtlChars->unk40, 0, sizeof(gBtlChars->unk40));
#ifdef PORT
    {   /* (part 130) the third clash slot of a 3 vs 3, beside the roster (btl_char_flag_clash.c) */
        extern void BtlClash_PortReset3(void);
        BtlClash_PortReset3();
    }
#endif
    gBtlChars->unk130 = 0;
    memset(gBtlChars->chars, 0, BtlChar_GetCount() * 0x1600);
#ifdef PORT
    Bt3TagTeam_ResetTargets(); /* (6b: no target chosen by a player yet) */
#endif
    BtlChange_Reset();
    BtlReplay_ResetViewer();
    for (i = 0; i < BtlChar_GetCount(); i++) {
        chr = BtlChar_Get(i);
        /* Phase 1 sub-step 2 (bt3_tagteam.c): side stays the real 0/1 team -- everything that
           indexes a 2-sized per-side array (BattleSetup.sides[2], BattleSide_GetPad, the camera
           per-side options, BattleResult's per-side totals, ...) keeps working unmodified. index
           becomes the fighter's own true 0..3 identity: it was write-only and read nowhere in the
           whole src/battle tree before this change (verified), so repurposing it is safe. Slots 2
           and 3 (i>=2, only reachable with Tag Team on) share side 0/1's own pad and lead member
           for now -- a real 2nd controller / distinct character per side is sub-step 4's concern
           (AI team-awareness), not this one. */
        chr->side = Bt3TagTeam_Side(i); /* (part 160: S[f], the side table) */
        chr->index = i;
        pad = BattleSide_GetPad(Bt3TagTeam_Side(i));
        chr->index = i;
        chr->pad = pad;
        BtlChar_BindObject(chr);
#ifdef PORT
        if (Bt3TagTeam_Absent(i)) { /* (match setup: no fighter in this slot; its cleared record stays as it is) */
            continue;
        }
#endif
        BtlChar_Reset(chr);
    }
}

/* Loader callback: a side's new character model is ready. */
void BtlChars_OnModelLoaded(s32 side) {
    BtlMgrChr *chr = BtlChar_Get(side);

    if (chr != NULL) {
        BtlChar_OnModelLoaded(chr);
    }
}

/* Loader callback: a new stage is ready. */
void BtlChars_OnStageLoaded(void) {
    s32 i;

    for (i = 0; i < BtlChar_GetCount(); i++) {
#ifdef PORT
        if (Bt3TagTeam_Absent(i)) { /* (match setup: an absent fighter is never updated) */
            continue;
        }
#endif
        BtlChar_OnStageLoaded(BtlChar_Get(i));
    }
}

/* Phase 2: samples the pads into every fighter's input record. */
void BtlChars_SampleInput(void) {
    s32 i;

    if (Battle_GetWork()->flags & BATTLE_FLAG_PAUSE) {
        return;
    }
    if (Battle_GetWork()->flags & BATTLE_FLAG_LOADING) {
        return;
    }
    for (i = 0; i < BtlChar_GetCount(); i++) {
        BtlChar_SampleInput(BtlChar_Get(i));
    }
}

#ifdef PORT
/* (part 149, the Tag Team replay recorder, port/src/bt3_ttrec.c) Read-only facts of the fight for the recorder:
   bit 0 the roster started (BTL_CHARS_STARTED), bit 1 paused, bit 2 a stage job loads, bit 3 time stopped. */
s32 BtlChars_PortRecInfo(void) {
    s32 r = 0;
    if (gBtlChars == NULL) {
        return 0;
    }
    if (gBtlChars->flags & BTL_CHARS_STARTED) {
        r |= 1;
    }
    if (Battle_GetWork()->flags & BATTLE_FLAG_PAUSE) {
        r |= 2;
    }
    if (Battle_GetWork()->flags & BATTLE_FLAG_LOADING) {
        r |= 4;
    }
    if (BtlChars_IsTimeStopped()) {
        r |= 8;
    }
    return r;
}

/* (part 149) Fighter i's controller as the fight uses it: its pad (bits 0..7), 0x100 its input comes from the AI, 0x200 the
   save's per-pad flag (padFlagA). -1 when there is no such fighter. */
s32 BtlChar_PortRecCtrl(s32 i) {
    BtlMgrChr *chr;
    if (gBtlChars == NULL || i < 0 || i >= BtlChar_GetCount()) {
        return -1;
    }
    chr = BtlChar_Get(i);
    return (chr->pad & 0xFF) | (chr->injectOn ? 0x100 : 0) | (chr->padFlagA ? 0x200 : 0);
}

/* (part 266) Fighter i's input from now on comes from the AI (a player of a session of 4 left in the fight: the CPU takes
   his fighter, src/menu/port_netend.c). 1 when it was a player's until now. Game state (the fighter's own field). */
s32 BtlChar_PortToCpu(s32 i) {
    BtlMgrChr *chr;
    if (gBtlChars == NULL || i < 0 || i >= BtlChar_GetCount()) {
        return 0;
    }
    chr = BtlChar_Get(i);
    if (chr->injectOn) {
        return 0;
    }
    {
        extern void BtlCharApi_SetInjectedInput(s32 objId, u32 buttons, f32 x, f32 y);
        chr->injectOn = 1;
        BtlCharApi_SetInjectedInput(chr->objId, 0, 0.0f, 0.0f); /* (nothing held until its AI sends) */
    }
    return 1;
}

/* (part 149) The roster's own generator (BtlChar_Rand, roster +0x18): for the recorder's checksum. */
u32 BtlChars_PortRecRand(void) {
    return gBtlChars != NULL ? (u32)gBtlChars->unk18 : 0;
}
#endif

/* Phase 1: resets the roster the first frame the sequence reaches Ready or Fight; returns 1 when it did. */
s32 BtlChars_CheckStart(void) {
    s32 ret = 0;

    if (BtlSeq_GetState() == 2 || BtlSeq_GetState() == 3) {
        if (!(gBtlChars->flags & BTL_CHARS_STARTED)) {
            if (Battle_GetMode() != 1) {
                BtlChar_ResetAll();
                ret = 1;
            }
        }
        gBtlChars->flags |= BTL_CHARS_STARTED;
    }
    return ret;
}

/* Phase 3: frame counter, round reset, hit-stop, then input and per-frame clears for every fighter. */
void BtlChars_UpdateInput(void) {
    s32 i;

    if (Battle_GetWork()->flags & BATTLE_FLAG_PAUSE) {
        return;
    }
    if (Battle_GetWork()->flags & BATTLE_FLAG_LOADING) {
        BtlChars_ClearObjFlag2();
        return;
    }
    if ((gBtlChars->flags & BTL_CHARS_STARTED) && !BtlChars_IsTimeStopped()) {
        gBtlChars->frame++;
        gBtlChars->frame &= 0x3FFFFFFF;
        gBtlChars->unk1C = BtlUtil_Max(gBtlChars->unk1C - 1, 0);
#ifdef PORT
        {   /* BT3_TRACE_PADS=<n> (testing): every n fight frames, each fighter's controller (-1 CPU), held buttons and action */
            extern char *getenv(const char *);
            extern int atoi(const char *);
            extern int printf(const char *, ...);
            static s32 every = -2;
            if (every == -2) {
                every = getenv("BT3_TRACE_PADS") != NULL ? atoi(getenv("BT3_TRACE_PADS")) : 0;
            }
            if (every > 0 && gBtlChars->frame % every == 0) {
                s32 k;
                printf("pads f%d:", (int)gBtlChars->frame);
                for (k = 0; k < BtlChar_GetCount(); k++) {
                    BtlMgrChr *c = BtlChar_Get(k);
                    printf(" [%d pad %d act 0x%X]", (int)k, c->injectOn ? -1 : (int)c->pad, (int)BtlAct_GetCurrent(c));
                }
                printf("%c", 10);
            }
        }
#endif
#ifdef PORT
        {   /* BT3_HEAP_CHECK (testing): the heap walked once a fight frame (src/sys/heap.c) */
            extern void Port_HeapCheck(const char *where);
            Port_HeapCheck("fight frame");
        }
#endif
#ifdef PORT
        {   /* (Tag Team: a demo camera left playing with no sequence is stopped, bt3_tagteam.c) */
            extern void Bt3TagTeam_DemoCamGuard(void);
            Bt3TagTeam_DemoCamGuard();
        }
#endif
    }
    BtlChars_CheckRoundReset();
    BtlChars_UpdateFreeze();
    BtlCharSnd_ClearRequests();
    for (i = 0; i < BtlChar_GetCount(); i++) {
        BtlChar_BeginFrame(BtlChar_Get(i));
    }
    BtlChars_Snapshot(0);
    BtlChars_UpdateSightFlag();
    for (i = 0; i < BtlChar_GetCount(); i++) {
        BtlChar_UpdateSeqFlags(BtlChar_Get(i));
    }
}

/* Phase 4: the simulation proper, as seven passes over the roster. */
void BtlChars_UpdateMain(void) {
    s32 i;

    if (Battle_GetWork()->flags & BATTLE_FLAG_PAUSE) {
        return;
    }
#ifdef PORT
    Bt3TagTeam_UpdateSequences(); /* (6b: connected sequences: target lock, invulnerability) */
    {
        extern void Bt3TagTeam_UpdateSpectators(void);
        Bt3TagTeam_UpdateSpectators(); /* (6b: a knocked-out fighter's quadrant watches another fighter) */
    }
#endif
    if (Battle_GetWork()->flags & BATTLE_FLAG_LOADING) {
        return;
    }
#ifdef PORT
    /* (part 130, BT3_HEAP_CHECK: the game heap walked after each phase, to name the one that damages it) */
#define MGR_HCHECK(s) do { extern void Port_HeapCheck(const char *where); Port_HeapCheck(s); } while (0)
#else
#define MGR_HCHECK(s)
#endif
    for (i = 0; i < BtlChar_GetCount(); i++) {
        BtlChar_UpdateMotion(BtlChar_Get(i));
    }
    MGR_HCHECK("UpdateMotion");
    for (i = 0; i < BtlChar_GetCount(); i++) {
        BtlChar_UpdateStage6(BtlChar_Get(i));
    }
    MGR_HCHECK("UpdateStage6");
    BtlChars_UpdateHold();
    BtlChars_Snapshot(1);
    for (i = 0; i < BtlChar_GetCount(); i++) {
        BtlChar_UpdateStage7(BtlChar_Get(i));
    }
    MGR_HCHECK("UpdateStage7");
    BtlChars_Snapshot(2);
    for (i = 0; i < BtlChar_GetCount(); i++) {
        BtlChar_UpdateStage8(BtlChar_Get(i));
    }
    MGR_HCHECK("UpdateStage8");
    BtlChars_Snapshot(3);
    for (i = 0; i < BtlChar_GetCount(); i++) {
        BtlChar_UpdateStage9(BtlChar_Get(i));
    }
    MGR_HCHECK("UpdateStage9");
    BtlChars_Snapshot(4);
    for (i = 0; i < BtlChar_GetCount(); i++) {
        BtlChar_UpdateCamera(BtlChar_Get(i));
    }
    MGR_HCHECK("UpdateCamera");
    BtlReplay_UpdateViewer();
    BtlFx_UpdateRoster();
    MGR_HCHECK("BtlFx_UpdateRoster");
    BtlMembers_UpdateQueuedDamage();
    BtlChars_UpdateCollision();
    MGR_HCHECK("UpdateCollision");
    for (i = 0; i < BtlChar_GetCount(); i++) {
        BtlChar_UpdateStage10(BtlChar_Get(i));
    }
    MGR_HCHECK("UpdateStage10");
    BtlClash_Update();
}

/* Phase 5: per-fighter pass after the effect scene. */
void BtlChars_PostScene(void) {
    s32 i;

    if (Battle_GetWork()->flags & BATTLE_FLAG_PAUSE) {
        return;
    }
    if (Battle_GetWork()->flags & BATTLE_FLAG_LOADING) {
        return;
    }
    for (i = 0; i < BtlChar_GetCount(); i++) {
        BtlChar_PostScene(BtlChar_Get(i));
    }
}

/* Phase 6: late updates, object flags, queued requests and the frame's battle events. */
void BtlChars_EndFrame(void) {
    s32 i;

    if (Battle_GetWork()->flags & BATTLE_FLAG_LOADING) {
        return;
    }
    BtlChange_Update();
    if (Battle_GetWork()->flags & BATTLE_FLAG_PAUSE) {
        return;
    }
    for (i = 0; i < BtlChar_GetCount(); i++) {
        BtlChar_UpdateLate(BtlChar_Get(i));
    }
    BtlChars_UpdateObjFlag2();
    BtlCharSnd_PlayRequests();
    for (i = 0; i < BtlChar_GetCount(); i++) {
        BtlChar_EndFrame(BtlChar_Get(i));
    }
    BtlChars_Snapshot(5);
}
