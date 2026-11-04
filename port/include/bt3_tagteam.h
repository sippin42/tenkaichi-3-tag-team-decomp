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

#ifdef __cplusplus
}
#endif
#endif
