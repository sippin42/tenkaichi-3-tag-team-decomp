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
    BT3T_STEP,       /* step (part entren15): X's step that makes a blow miss; no window field: judged by its outcome
                        (Bt3Trainer_Tick, below) around the clip's own press */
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

/* ---- Part T2 (part 213): the scenario runner (TRAINING_MENU_RECON.md section 6 T2 and "T2 / parte 213") ----
 * A scenario = a clip file of our own (never disc data): the rules and start conditions it was recorded with, the T1
 * validator id, the generators and fight frame at its tick 0 (the fight's first Fight tick) and per tick the input
 * record of every fighter (the bt3_ttrec.c layout, 16 bytes) and the fighters' checksum. Testing gate for now (T3 adds
 * the menu): BT3_TRAINER_SCENARIO=<file>, BT3_TRAINER_MODE=watch|try|rec, BT3_TRAINER_DEV=1 (F8 marks a clip's loop
 * start / end in any fight), BT3_TRAINER_REC=<start>:<end> (the same marks without a key, headless),
 * BT3_TRAINER_RULES / BT3_TRAINER_START (only when recording), BT3_TRAINER_SLOW=<percent> (WATCH),
 * BT3_TRAINER_CYCLES=<n> (tests: exit after cycle n; BT3_STOP_BLANKS cannot end a looping scenario). Unset: every hook
 * returns at once (or returns the game's own value). */
enum {
    BT3T_RULE_KI = 1,        /* +1000 ki a tick (btl_char_action.c) */
    BT3T_RULE_BLAST = 2,     /* +0xD05 blast a tick */
    BT3T_RULE_GAUGE = 4,     /* +0x457 on gauge +0x99C a tick */
    BT3T_RULE_HEALTH = 8,    /* +200 health a tick */
    BT3T_RULE_NOKO = 16,     /* damage never takes the last point of health (btl_char_member.c) */
    BT3T_RULE_SUPERLOCK = 32, /* techniques with flag 0x2000 ignore their lock (btl_act_j.c) */
    BT3T_RULES_TRAINING = 63, /* battle modes 5 / 6: all of them */
    BT3T_RULE_NOTAUNT = 64   /* (part 220) no idle taunt (action 0x43 of the neutral state, btl_act_d.c): every clip
                                recorded from now on has it unless BT3_TRAINER_RULES says -notaunt / none */
};
/* (part 220) 1 = the idle taunt is not requested (a scenario whose clip has BT3T_RULE_NOTAUNT, or a recording with it). */
int Bt3Trainer_NoTaunt(void *chr); /* (BT3_TRACE_TAUNT=1, testing: a line when an idle taunt is asked or not) */
/* The game's training rule `bit`: `orig` (its own test, battle mode 5 or 6) unless a scenario sets the rules. */
int Bt3Trainer_Rule(int bit, int orig);
/* Top of each battle iteration (src/battle/battle.c, after Port_TasLoopTop). May not return (a cycle's restart). */
void Bt3Trainer_LoopTop(void);
/* btl_input.c, an active fighter's record, before the Tag Team replay's: 1 = buttons / stick are the clip's. */
int Bt3Trainer_Input(int f, unsigned int *buttons, unsigned char *stick);
/* btl_input.c, beside Bt3TtRec_Input: the record as the fight uses it (clip recording). */
void Bt3Trainer_RecInput(int f, unsigned int buttons, unsigned char *stick);
/* Queries for T3 and the button viewer (read only, any time; 0 = nothing). */
int Bt3Trainer_ClipInput(int f, unsigned int *buttons, unsigned char *stick); /* the clip's record of f at this tick */
int Bt3Trainer_LastVerdict(int *kind, int *n, int *press, int *contact, int *len); /* the verdict count; kind: 0 OK, 1 EARLY, 2 LATE, 3 LOCKOUT, 4 FREEZE */
int Bt3Trainer_ScenarioInfo(int *mode, int *cycle, int *tick, int *loopStart, int *ticks); /* 1 playing; mode 1 watch, 2 try */
void Bt3Trainer_SetSlow(int percent); /* WATCH's slow motion (10..100; 100 = off): the blanks' pace only */
int PortTrainer_SpeedPercent(void);   /* plat_stub.c Port_SpeedMilli */
int PortTrainer_DevKey(void);         /* the window's F8 (gs_gl.c / gs_gpu.c): 1 = taken (BT3_TRAINER_DEV=1) */
int PortTrainer_Status(char *out, int size); /* the scenario's testing line (gs/ui.cpp) */
/* Part B0 (part 219): BT3_TRAINER_BOX=x,y,w,h (the 512 x 448 picture): 1 and the box while a scenario plays in WATCH with it
   set (drawing only: src/battle/battle.c / btl_cam.c BtlCam_PortBoxDraw); BoxDrawing = 1 while the box is drawn (no HUD). */
int Bt3Trainer_Box(int *x, int *y, int *w, int *h);
void Bt3Trainer_BoxSetDrawing(int on);
int Bt3Trainer_BoxDrawing(void);
/* Part B1 (part 220): the technique's page around the box (src/battle/port_trainpage.c). PageOn = the box is shown (the
   page with it: no pause, battle.c / hud_e_d.c); PageHidden = the page is on but the clip's loop has not started yet (its
   lead-in, the fight's intro and "Ready? Fight": the box is drawn empty and the blanks run fast, PortTrainer_SpeedPercent);
   ClipInputAt = the record the clip gives fighter f at clip tick t (the fresh sample when the tick has one);
   PageTech = the technique whose texts the page shows (BT3_TRAINER_PAGE, else the clip's validator id; NULL none). */
int Bt3Trainer_PageOn(void);
int Bt3Trainer_PageHidden(void);
int Bt3Trainer_ClipInputAt(int f, int t, unsigned int *buttons);
const char *Bt3Trainer_PageTech(void);
/* (part 220, the user's feedback) the page is silent (gs/snd_adx.c, gs/snd_se.c: gain 0) and its lead-in shows no picture
   after the page's first one (gs/gs_draw.c frame skip). Any thread. */
int PortTrainer_Quiet(void);
int PortTrainer_HideFrame(void);
int PortTrainer_Shown(void);                /* a trainer line may be up (gs/ui.cpp draws a frame for it) */
/* Part B2 (part 222): the training menu's technique fight (src/menu/port_trainmenu.c). MenuScenario(id) before the fight:
   the technique's built-in clip (bt3_trainer_clips.c) in WATCH on its page; 1 = it will show, 0 = no clip (or the
   environment's testing scenario wins); NULL after the fight = off. PadGate(socket, read) from plat_stub.c
   scePad2Read: the game gets idle controllers under a page; the menu's page reads its buttons there: Cross = the same
   loop in TRY at full screen with sound, Triangle = leave the fight for the technique list; in TRY Triangle = back to
   the page (each at the next fight tick's top, Bt3Trainer_LoopTop). */
int Bt3Trainer_MenuScenario(const char *id);
/* Part 223: no "Ready" / "Fight!" in a menu technique's fight (hud_d_b.c, drawing); TryPause = its practice runs (the
   pause's short form, hud_0.c; the practice's drawing, battle.c); TryRestart = the pause's "Reset standing position"
   (the loop again from its start); TryOk / TryCue = the practice's "Success!" and timing cue (port_trainpage.c). */
int PortTrainer_NoNotice(void);
int Bt3Trainer_TryPause(void);
void Bt3Trainer_TryRestart(void);
void Bt3Trainer_TryWatch(void); /* (part vermas102) the pause's "Watch Again": back to the technique's page (WATCH) */
int Bt3Trainer_TryOk(int *age);
int Bt3Trainer_TryVerdict(int *kind, int *age); /* (part 226) */
int Bt3Trainer_RecState(int *state, int *tick, const char **saved); /* (part 232) the recording mode notice */
int PortTrainer_RetryKey(void); /* (part 234) F7 while recording: the loop's start again */
int PortTrainer_SwitchKey(void); /* (part 236) F6 before the start mark: the pad drives the other fighter */
int PortTrainer_Pad2Key(void); /* (part trainer15) F5 while no take runs: controller 2 drives fighter 1 (on / off) */
int PortTrainer_RestartKey(void); /* (part trainer15) F10: the recording again from the fight's first tick */
int Bt3Trainer_PadFor(int f); /* (part trainer15) btl_input.c: the controller fighter f reads instead of its own, -1 none */
int Bt3Trainer_RecStatus(char *out, int size); /* (part trainer15) the recording window's status line */
int Bt3Trainer_Student(void);           /* (part 235) the clip's student fighter (0 / 1) */
int Bt3Trainer_RecDrivesStudent(void);  /* (part 235) while recording: the pad drives the student in this pass */
int Bt3Trainer_TryCue(unsigned int *buttons, int *ticksTo);
/* (part entren15) the menu technique's cue buttons (BTLB_*; 0 = the first new press of the loop, as before): every new
   press of those buttons by the student in the loop is cued in its turn. Set before the fight (port_trainmenu.c). */
void Bt3Trainer_MenuCue(unsigned int mask);
/* (part entren15, round 3) the menu technique's practice rules (1 = the rival counters every blow: A16; 2 = the student's
   first Square of the loop is the clip's: I01), set before the fight; AutoZc = 1 when fighter `def` counters the blow
   it gets now (src/battle/btl_char_hit.c BtlHit_PortTestDefender). */
void Bt3Trainer_MenuTry(int mode);
int Bt3Trainer_AutoZc(void *def);
void PortTrainer_PadGate(int socket, unsigned char *data);

#ifdef __cplusplus
}
#endif
#endif
