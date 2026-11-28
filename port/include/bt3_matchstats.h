/* The match summary's attribution hooks (part M2 = 291; port/src/bt3_matchstats.c, game state). Each one is a single
 * READ-ONLY line in the game's code at the point the game decides something (who dealt a damage, a guard's result, a
 * dodge, a grab broken, a clash's winner, a revive): they only count, in this file's state, and never change the fight.
 * The damage's owner is set by the caller right before its BtlMember_Damage and taken (and cleared) by that function on
 * entry: a BtlMember_Damage without one (own costs / recoils, test hooks, ...) is nobody's. */
#ifndef BT3_MATCHSTATS_H
#define BT3_MATCHSTATS_H

#define BT3MS_BYACT 0 /* the kind by the attacker's current action (melee, or the technique it is in) */
#define BT3MS_DM 1    /* melee */
#define BT3MS_DK 2    /* ki blast */
#define BT3MS_D2 3    /* Blast 2 */
#define BT3MS_DU 4    /* Ultimate */
#define BT3MS_DX 5    /* other */

void Bt3MatchStats_DmgBy(void *attacker, int kind);
void Bt3MatchStats_DmgBySlot(void *attacker, int slot);
void Bt3MatchStats_DmgByIdx(int f, int kind);
void Bt3MatchStats_DmgByLast(int f, int window);
void Bt3MatchStats_DmgEnter(void *victim);
void Bt3MatchStats_DmgExit(void *victim, int lost);
void Bt3MatchStats_Blow(void *attacker, void *victim);
void Bt3MatchStats_Guard(void *attacker, void *defender, int result);
void Bt3MatchStats_Evade(void *attacker, void *defender);
void Bt3MatchStats_ThrowBreak(void *attacker, void *defender);
void Bt3MatchStats_Clash(void *winner, void *loser);
void Bt3MatchStats_Revive(int f, int t);
void Bt3MatchStats_FuseRestore(void *chr, const int *was, const int *now); /* (fusefix) the defusion's gauges: not counted */

#endif
