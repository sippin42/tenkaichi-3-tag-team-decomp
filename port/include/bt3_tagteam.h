#ifndef BT3_TAGTEAM_H
#define BT3_TAGTEAM_H

#ifdef __cplusplus
extern "C" {
#endif

/* Phase 1, sub-step 1 (PHASE1_PLAN.md): scaffolding for the local 4-fighter "Tag Team" mode.
 *
 * This flag exists and can be read, but as of this commit NOTHING reads it: every system still
 * behaves exactly as the unmodified decomp does, with this flag ON or OFF. Later sub-steps gate
 * their own changes on Bt3TagTeam_Enabled() one at a time (fighter-array lifecycle, targeting, AI,
 * clash resolution, camera/HUD), each re-verified against BT3_SYNCTEST with the flag OFF before
 * moving to the next, so "1v1 stays identical to vanilla" is checkable from this first commit on,
 * not retrofitted once Phase 1 is done.
 *
 * Deliberately NOT merged into bt3_gameplay_rules.h's rollback-synced ruleset yet (that struct's
 * BT3_RULE_* bits are optional competitive-integrity tweaks within a fixed 2-fighter match; Tag
 * Team changes the match's own shape -- fighter count, array sizes). Whether/how this joins that
 * same rollback-synced, replay-aware, match-boundary-gated machinery is a decision for whichever
 * later sub-step first needs it to survive rollback or be negotiated online, not this one. */
int Bt3TagTeam_Enabled(void);

/* Phase 1, sub-step 2: how many fighters BtlChar_AllocAll should create -- 2 (vanilla) or 4 (Tag
 * Team). Single source of truth so every later sub-step that needs "how many fighters" reads this
 * instead of its own hardcoded 2/4. */
int Bt3TagTeam_FighterCount(void);

/* Phase 1, sub-step 3: real opponent resolution for up to 4 fighters, replacing the original
 * binary (player==0 ? fighter[1] : fighter[0]) OPPONENT() macro in btl_char_flag_opp.c. Takes and
 * returns a true fighter index (chr->index, 0..3), not a BtlFlagChr* -- the caller does the
 * BtlChar_Get(). With Tag Team off this always returns 1 - fighterIndex, byte-identical to the
 * original macro's behavior for the only 2 indices that exist then (0 and 1).
 *
 * Current policy (documented, not the final word -- see PHASE1_PLAN.md sub-step 3): prefer the
 * same-slot fighter on the other side (0<->1, 2<->3) if it's alive; otherwise the other side's
 * other fighter if that one is alive; otherwise the same-slot one anyway (a dead rival is still a
 * valid pointer for callers that don't check -- avoids ever resolving to no one). No manual
 * player-driven target cycling yet (the PS2 mod's own L3 cycle is the reference design for that,
 * deliberately deferred: this commit is auto-targeting only). No distance-based "nearest rival"
 * tie-break yet either -- same-slot preference is a simpler, deterministic stand-in. */
int Bt3TagTeam_GetOpponent(int fighterIndex);
int Bt3TagTeam_Foes(int a, int b); /* (part 125: enemies; any two fighters in the free-for-all) */
/* (part 127, SIX_ACTORS_RECON.md A1) the most fighters the port's per-fighter state is sized for: 6 (the 3 vs 3).
   (part 130, A2) A 3 vs 3 of the match setup really has 6 (Bt3TagTeam_RealFighterCount); every other fight 2 or 4.
   Bt3TagTeam_FighterCount stays 4 (the 4-fighter mode of the views). Views stay 4 (a view is not a fighter). */
#define TT_FIGHTER_MAX 6
int Bt3TagTeam_Ffa(void);
/* (part 160, MV1 of MANY_VS_ONE_RECON.md) The team table, built once per fight from the match setup and fixed for it:
   Team(f) = who is an enemy / a teammate, Side(f) = the game's chr->side (per-side data), Member(f) = the roster entry of
   that side fighter f plays; FighterAt(t, m) = member m of team t. Identity of the old parity rule for every fight that
   exists today (Team = Side = f % 2, Member = f / 2); out of 0..TT_FIGHTER_MAX - 1 the old formulas. */
void Bt3TagTeam_BuildTeams(void);
int Bt3TagTeam_Team(int f);
int Bt3TagTeam_Side(int f);
int Bt3TagTeam_Member(int f);
int Bt3TagTeam_FighterAt(int t, int m);
/* (part 162, MV2) An uneven table (1 vs 5 / 1 vs 4 / BT3_TEAMS: team B takes slots 2 / 4 as its members 3 / 4): 1 then;
   each team's size; the character / costume of a side's member 3 / 4; the clash slots' anchors and count. */
int Bt3TagTeam_Uneven(void);
int Bt3TagTeam_TeamSize(int t);
int Bt3TagTeam_MemberChara(int side, int m);
int Bt3TagTeam_MemberCostume(int side, int m);
int Bt3TagTeam_ClashAnchor(int slot);
int Bt3TagTeam_ClashSlots(int parityCount);
int Bt3TagTeam_HasTeammate(int f); /* (part 126: the partner mini HUD) */
int Bt3TagTeam_Teammates(int f, int *out); /* (part 134: f's present teammates in fighter order; returns the count) */
int Bt3TagTeam_IsTeammate(int a, int b);   /* (part 134) */
void Bt3TagTeam_CycleTarget(int fighterIndex); /* the player's L3: next living enemy (6b) */
void Bt3TagTeam_ResetTargets(void);
void Bt3TagTeam_SetPair(int a, int b);          /* a and b take each other as target, connected sequence (6b) */
void Bt3TagTeam_UpdateSequences(void);          /* once a frame: ends finished sequences */
int Bt3TagTeam_IsShielded(int who, int by);
int Bt3TagTeam_SeqMask(int i);                  /* part 79: members of i's connected sequence (pair + assistants), bits; 0 none */
int Bt3TagTeam_InSeqWith(int a, int b);         /* part 79: b is another member of a's connected sequence */
int Bt3TagTeam_AssistOf(int i);                 /* part 79: who i assists in a clash, -1 none (always -1 until P2) */
void Bt3TagTeam_StartAssist(int a, int ally, int enemy, int slot); /* part 80: the clash assist's state */
void Bt3TagTeam_EndAssist(int a);
int Bt3TagTeam_AssistFrame(int a);
void Bt3TagTeam_AssistTick(int a);
int Bt3TagTeam_AssistSlot(int a);
int Bt3TagTeam_AssistEnemy(int a);
int Bt3TagTeam_AssistTakeOver(int a);
void Bt3TagTeam_FinishAssist(int a);              /* part 81 */
int Bt3TagTeam_AssistActive(int a);
void Bt3TagTeam_SetAssistCine(int a, int role, int hp); /* part 85: the assistant inside a connection cinematic */
int Bt3TagTeam_AssistCine(int a);
int Bt3TagTeam_AssistCineHp(int a);
void Bt3TagTeam_SetAssistPrompt(int f, int on);    /* part 83 */
int Bt3TagTeam_AssistPromptView(int v);
int Bt3TagTeam_SeqPartner(int i);             /* partner in a connected sequence, -1 none */     /* `who` is in a sequence with someone other than `by` */             /* no chosen targets (a new battle) */
int Bt3TagTeam_FighterOfObj(int objId); /* fighter index of a battle object, -1 for none (6b) */
int Bt3TagTeam_IsOut(int fighterIndex);  /* fighter is out of the fight (6b) */

/* Phase 1, sub-step 4 cont'd: per-side model-load slot and battle-object id for the 2nd simultaneous
 * fighter (member[1] of that side's roster). BattleSide.modelSlot/objId (battle.h) only ever held one
 * fighter's values per side -- that struct is cleared, filled and copied whole elsewhere at its exact
 * vanilla size, so this is kept as separate storage here rather than growing it (see PHASE1_PLAN.md).
 * side is 0 or 1. Meaningless (and left at 0) with Tag Team off. */
int Bt3TagTeam_GetSlot2ModelSlot(int f);          /* (part 130: f = fighter 2..5) */
void Bt3TagTeam_SetSlot2ModelSlot(int f, int slot);
int Bt3TagTeam_GetSlot2ObjId(int f);
void Bt3TagTeam_SetSlot2ObjId(int f, int objId);

/* Phase 1, sub-step 4 cont'd: the AI subsystem (btl_ai_cond.c's AiThink_ResetSide, found live -- real
 * crash, not hypothetical) calls BtlObj_Get(fighterIndex) directly, assuming a fighter's object id
 * equals its own 0..3 index. True for fighters 0/1 by construction (BtlChar_BindObject gives them
 * BattleSide's single objId, which IS their index); false for fighters 2/3, whose real object id is
 * whatever BtlChar_BindObject actually bound them to (possibly shared with 0/1, see
 * Bt3TagTeam_GetSlot2ObjId) -- calling BtlObj_Get(2) or BtlObj_Get(3) directly can hit an id nothing
 * was ever created at. This looks up the real id through the fighter struct instead of assuming it.
 * With Tag Team off, returns fighterIndex unchanged -- byte-identical to every caller's original code.
 * Likely needed by more than this one call site (btl_ai_act.c/btl_ai_seq.c not yet audited for the same
 * pattern -- see PHASE1_PLAN.md sub-step 4), so centralized here rather than fixed inline per-caller. */
int Bt3TagTeam_GetRealObjId(int fighterIndex);

/* Phase 1, sub-step 6b: 4 real, distinct fighters locally.
 * The 2nd simultaneous fighter of a side is its roster member 1, from the versus "Team" select (limited to 2 per
 * side with Tag Team on) or from the settings hook below, which overrides member 1 when the battle is set up
 * (BattleSetup_FinishEx): tagteam_p1_char2=<character id>, tagteam_p1_costume2=<n> (and p2_ for side 1);
 * -1 / absent = no override. Bt3TagTeam_Char2 / _Costume2 read them (-1 / 0 with Tag Team off).
 * Bt3TagTeam_HasPair(side): Tag Team on and the side has 2 roster members, i.e. fighter side + 2 is a real,
 * distinct fighter (else it still shares the side's object, as before 6b).
 * Bt3TagTeam_RosterIndex(fighter): the roster member a fighter plays: 1 for fighters 2 / 3 of a side with a pair,
 * else 0. With a pair every fighter has exactly that one member (no reserves). */
int Bt3TagTeam_Char2(int side);
int Bt3TagTeam_Costume2(int side);
int Bt3TagTeam_HasPair(int side);
int Bt3TagTeam_RosterIndex(int fighterIndex);
/* (part 130, SIX_ACTORS_RECON.md A2: the 3 vs 3) Bt3TagTeam_RealFighterCount: the fighters the fight really allocates
 * (6 in a 3 vs 3 of the match setup, else Bt3TagTeam_FighterCount; FighterCount stays the "4-fighter mode" switch).
 * Char3 / Costume3: a side's member 2 (fighter side + 4). HasMember(f): fighter f plays a roster member of its own
 * (member f / 2; for 2 / 3 = HasPair). RosterIndex is f / 2 for such a fighter. The slot-2 storage
 * (Get/SetSlot2ModelSlot / ObjId) takes a FIGHTER 2..5 since part 130 (was a side). */
int Bt3TagTeam_RealFighterCount(void);
int Bt3TagTeam_Char3(int side);
int Bt3TagTeam_Costume3(int side);
int Bt3TagTeam_HasMember(int f);
int Bt3TagTeam_TraceSix(void);

/* Match setup (BT3_MATCH, port/src/bt3_match.c, tagteam_pc_port/MATCH_SETUP_MODES.md): fighter f (2 / 3) has no slot
 * in this fight (2 vs 1, 1 vs 2): its record is inert. 0 in every fight without the match setup. */
int Bt3TagTeam_Absent(int f);
/* Screen layout of the Tag Team views (presentation; derived only from the fight's fixed setup, the same on every
 * machine). Bt3TagTeam_ViewLayout(v): the VIEW_LAYOUT_* of view v in split screen (quadrant, or a full-height half for
 * the one fighter of a side of one), -1 for a view not shown (an absent fighter's). Bt3TagTeam_ViewIsHalf(v): 1 for a
 * full-height half. Bt3TagTeam_ViewRectGs(v, ...): its rectangle in GS coordinates (0x7000.. / 0x7200.., 16 per px). */
int Bt3TagTeam_ViewLayout(int v);
int Bt3TagTeam_ViewShown(int v);
int Bt3TagTeam_ViewIsHalf(int v);
int Bt3TagTeam_ViewIsFull(int v);
int Bt3TagTeam_ViewCol(int v);
void Bt3TagTeam_ViewRectGs(int v, int *x0, int *y0, int *x1, int *y1);
int Bt3TagTeam_ObjInQuadrant(int objId);

/* Part 76: the lone fighter of a 1 vs 2 (the PS2 mod's comeback armour and rank buffs, bt3_tagteam.c): whether fighter
 * f has them, its rank bonus per kind (0 melee, 1 defence, 2 speed, 3 beam supers, 4 active ki charge) and how much less
 * a hit's armour-break value counts against it. All 0 for everyone outside a Tag Team 1 vs 2. */
int Bt3TagTeam_Buffed(int f);
int Bt3TagTeam_BuffRank(int f, int kind);
int Bt3TagTeam_BuffArmorBreakCut(int f);

#ifdef __cplusplus
}
#endif
#endif
