/* Training menu, part T1 (part 206, TRAINING_MENU_RECON.md section 6): a READ-ONLY technique validator.
 *
 * Testing only for now: BT3_TRAINER=<technique id> (counter_z, vanish_melee, dodge_super, throw_break, rush_dodge,
 * deflect) in a 1 vs 1 fight (BT3_MATCH with slots 2 / 3 none, or a battle mode 6 fight). Fighter 0 = the trainee,
 * fighter 1 = the dummy. Each attempt gives one line on stdout and the same text on screen (gs/ui.cpp):
 *   "bt3: trainer: <id> OK|EARLY n|LATE n|LOCKOUT n|FREEZE, press tick P contact tick C window L"
 * Unset: every hook returns at once, nothing is printed or drawn.
 *
 * The hooks only READ the fighters (no flag, input query, generator or HUD call): placed after the original
 * statements of src/battle/btl_char_move.c (BtlMove_UpdateDefenseTimers), btl_char_hit.c (BtlHit_CheckDodge,
 * BtlHit_CheckGuard, BtlHit_CheckThrowBreak, BtlHit_CheckRush), btl_char_coll_b.c (BtlColl_TryDodge, BtlColl_TryDeflect)
 * and btl_char_mgr.c (end of BtlChar_RaiseEvents). The validator's own variables are NOT game state (bt3_trainer is not
 * in make_state.py's PORT_STATE): not saved, not restored, not compared by SYNCTEST / rollback; skipped while gPortResim;
 * never online. */
#ifndef BT3_TRAINER_H
#define BT3_TRAINER_H

#ifdef __cplusplus
extern "C" {
#endif

/* The techniques = the defence windows of BtlMove_UpdateDefenseTimers (fighter fields). */
enum {
    BT3T_VANISH = 0, /* vanish_melee  +0x1068 */
    BT3T_SUPER,      /* dodge_super   +0x106C */
    BT3T_ZC,         /* counter_z     +0x1070 */
    BT3T_DEFLECT,    /* deflect       +0x1074 */
    BT3T_THROW,      /* throw_break   +0x1078 */
    BT3T_RUSH,       /* rush_dodge    +0x107C */
    BT3T_COUNT
};

/* End of BtlMove_UpdateDefenseTimers: `circle` = its `on` (fresh Circle with lock-on), `vanishLen` = the melee vanish
   window the health gives now (2 / 3 / 4). */
void Bt3Trainer_Windows(void *chr, int circle, int vanishLen);
/* A blow of `atk` reached `def` where technique `tech` could have answered it (the game's own test, minus the window);
   ok = the game answered it through the window. `shrink` = ticks the attack takes off the window (the melee vanish's
   attack flag 0x4000000: 1), else 0. atk may be NULL (a ki blast: deflect). */
void Bt3Trainer_Contact(int tech, void *atk, void *def, int ok, int shrink);
/* End of BtlChar_RaiseEvents (every unfrozen fighter, once a tick). */
void Bt3Trainer_Tick(void *chr);
/* (part 217) the training menu's technique for the next fight (an id as BT3_TRAINER's); NULL = BT3_TRAINER again. */
void Bt3Trainer_Select(const char *id);
/* The last attempt's line for the screen (any thread); 0 when there is none to show. */
int PortTrainer_Text(char *out, int size);

#ifdef __cplusplus
}
#endif
#endif
