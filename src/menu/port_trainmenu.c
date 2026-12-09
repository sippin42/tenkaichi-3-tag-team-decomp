#include "common.h"
#include "menu/menu_h.h"
#include "menu/menu_i.h"
#include "sys/pad.h"
#include "menu/port_screen.h"
#include "menu/tbo_art.h"
#include "menu/port_trainmenu.h"

#ifdef PORT
#include "../../port/src/port_host.h"
/*
 * PC only, part 217: training menu T3 (TRAINING_MENU_RECON.md section 6 "T3", the user's decisions of 2026-11-22 /
 * 2026-11-23 and "T3 / parte 217"). The entry to the expanded training menu, in the game's own style (the port's kit
 * window as TAG TEAM OPTIONS, Menu-font lines, the game's message window for the text; no ImGui, no new pictures):
 *   - Ultimate Training's top menu (Train_Input level 0, the movie taking input): Square opens "Advanced techniques";
 *   - three folders, Basic / Intermediate / Advanced (the user: only a way to sort the list, the rules are the same);
 *     Up / Down move, Cross enters, Triangle goes back / closes; the cursor is remembered per folder;
 *   - a folder lists its techniques (name + a "cleared" mark, empty until T5 keeps the progress); an empty folder
 *     shows "Nothing here yet";
 *   - Cross on a technique sets up a battle mode 6 fight as Train_Leave sets up a lesson's (BattleSetup_SetRule / SetSide
 *     / SetMember / Finish) with the technique's characters and stage, result 1; the fight runs the T1 validator of the
 *     technique (Bt3Trainer_Select, port/src/bt3_trainer.c) and the technique + "page mode" are kept for the fight
 *     (PortTrn_BattleTechnique: parts B0-B3 read them). After the fight the training screen opens again on the list,
 *     the cursor on the technique (the pause's "character select" leads back here; "main menu" to the main menu).
 *   - (part 222, B2) a technique with a clip (built into the program: port/src/bt3_trainer_clips.c from
 *     port/assets/trainer/<id>.clip) opens its PAGE instead (parts B0 / B1: the clip in WATCH in a box, the texts, the
 *     button viewer, silent): Cross = the same loop at full screen to practise (TRY, the pad drives fighter 0, sound
 *     back), Triangle in TRY = the page again, Triangle on the page = this list again, the cursor on the technique
 *     (port/src/bt3_trainer.c Bt3Trainer_MenuScenario / PortTrainer_PadGate). Without a clip: the fight above.
 * Nothing here is game state (a menu, before any fight) and nothing is written to the game's save. With Square never
 * pressed the training screen is the game's. The original lessons are not touched (decision 12).
 *
 * Testing only: BT3_TRACE_TRAINMENU=1 prints each step; BT3_TRAINMENU_EMPTY=<folder 0..2> hides that folder's techniques
 * (to see an empty folder); BT3_TRAINMENU_CLEARED=<bit mask of table rows> shows the "cleared" mark (T5 keeps the real
 * progress).
 */

extern char *getenv(const char *);
extern int atoi(const char *);
extern int printf(const char *, ...);
extern void Port_SettingText(const char *name, const char *def, char *out, int size);
extern void MsgWin_PortDrawString(u16 *str);
extern void PortA11y_Say(const char *text, int flags);
extern void Bt3Trainer_Select(const char *id); /* port/src/bt3_trainer.c (part 217) */
extern int Bt3Trainer_MenuScenario(const char *id); /* port/src/bt3_trainer.c (part 222, B2) */
extern void Bt3Trainer_MenuCue(u32 mask); /* port/src/bt3_trainer.c (part entren15) */

/* ============================================================================================ the texts (decision 10)
   Every visible line, by identifier, one column per language: English now; a Spanish column is added by filling `es`
   (NULL = the English line), no code changes. The language is the menus' (the menu_lang setting: "es..." = Spanish). */
enum {
    TRN_TX_TITLE,
    TRN_TX_PROMPT,
    TRN_TX_FOLDER0,
    TRN_TX_FOLDER1,
    TRN_TX_FOLDER2,
    TRN_TX_SAY_FOLDER0,
    TRN_TX_SAY_FOLDER1,
    TRN_TX_SAY_FOLDER2,
    TRN_TX_EMPTY,
    TRN_TX_SAY_EMPTY,
    TRN_TX_CLEARED,
    TRN_TX_ENTER,
    TRN_TX_START,
    TRN_TX_BACK,
    TRN_TX_CLOSE,
    /* (part entren15, the owner's decision of 2026-12-06: the six techniques of part 217 and the recording of part 246
       left the menu with their texts; the 40 below are the list) */
    /* (part 223) the technique's page and practice */
    TRN_TX_PAGE_TRY,
    TRN_TX_PAGE_BACK,
    TRN_TX_PAUSE_BACK,
    TRN_TX_PAUSE_WATCH, /* (part vermas102) */
    TRN_TX_SUCCESS,
    TRN_TX_EARLY, /* (part 226) */
    TRN_TX_LATE,
    TRN_TX_REC_TITLE, /* (part 232: the recording mode) */
    TRN_TX_REC_WAIT,
    TRN_TX_REC_STARTED,
    TRN_TX_REC_SAVED,
    TRN_TX_REC_FAILED,
    TRN_TX_REC_TITLE2, /* (part 234: retry, pass 2) */
    TRN_TX_REC_RUN2,
    TRN_TX_REC_SAVED1,
    TRN_TX_VIEWER_P1, /* (part 234: the page's two button viewers) */
    TRN_TX_VIEWER_P2,
    TRN_TX_REC_YOU1, /* (part 235: who the pad drives, the student first in the viewers) */
    TRN_TX_REC_OPP1,
    TRN_TX_REC_YOU2,
    TRN_TX_REC_OPP2,
    TRN_TX_VIEWER_YOU,
    TRN_TX_VIEWER_OPP,
    TRN_TX_REC_POS_YOU, /* (part 236: the positioning before the start mark) */
    TRN_TX_REC_POS_OPP,
    TRN_TX_PAGE_HIDE_OPP, /* (part 247: the page's Square) */
    TRN_TX_PAGE_SHOW_OPP,
    TRN_TX_PAGE_SPEED, /* (part 248: the page's Circle) */
    TRN_TX_PAGE_RESTART, /* (part entren15, round 3: the practice's L1 + R1) */
    /* (part entren15) the 40 techniques of the owner's MECANICAS.md: name, page text, note "with New mechanics" */
    TRN_TX_N_FAST_DRAGON_DASH, /* (B01) */
    TRN_TX_S_FAST_DRAGON_DASH,
    TRN_TX_M_FAST_DRAGON_DASH,
    TRN_TX_N_SAFE_COMBOS, /* (B02) */
    TRN_TX_S_SAFE_COMBOS,
    TRN_TX_M_SAFE_COMBOS,
    TRN_TX_N_SAFE_STEP, /* (B03) */
    TRN_TX_S_SAFE_STEP,
    TRN_TX_M_SAFE_STEP,
    TRN_TX_N_ENDLESS_GIANT_THROW, /* (B04) */
    TRN_TX_S_ENDLESS_GIANT_THROW,
    TRN_TX_M_ENDLESS_GIANT_THROW,
    TRN_TX_N_RISE_AND_DROP, /* (B05) */
    TRN_TX_S_RISE_AND_DROP,
    TRN_TX_M_RISE_AND_DROP,
    TRN_TX_N_DROP_AND_RISE, /* (B06) */
    TRN_TX_S_DROP_AND_RISE,
    TRN_TX_M_DROP_AND_RISE,
    TRN_TX_N_SECOND_PUSH_BEHIND, /* (B07) */
    TRN_TX_S_SECOND_PUSH_BEHIND,
    TRN_TX_M_SECOND_PUSH_BEHIND,
    TRN_TX_N_DODGE_TIMING_PLUS1, /* (B08) */
    TRN_TX_S_DODGE_TIMING_PLUS1,
    TRN_TX_M_DODGE_TIMING_PLUS1,
    TRN_TX_N_DODGE_TIMING_0, /* (B09) */
    TRN_TX_S_DODGE_TIMING_0,
    TRN_TX_M_DODGE_TIMING_0,
    TRN_TX_N_SEMI_CUT_COMBO, /* (B10) */
    TRN_TX_S_SEMI_CUT_COMBO,
    TRN_TX_M_SEMI_CUT_COMBO,
    TRN_TX_N_SEMI_VS_TELEPORT, /* (B11) */
    TRN_TX_S_SEMI_VS_TELEPORT,
    TRN_TX_M_SEMI_VS_TELEPORT,
    TRN_TX_N_SEMI_VS_DRAGON_DASH, /* (B12) */
    TRN_TX_S_SEMI_VS_DRAGON_DASH,
    TRN_TX_M_SEMI_VS_DRAGON_DASH,
    TRN_TX_N_SEMI_VS_RUSH, /* (B13) */
    TRN_TX_S_SEMI_VS_RUSH,
    TRN_TX_M_SEMI_VS_RUSH,
    TRN_TX_N_STEP_DODGE_COMBOS, /* (B14) */
    TRN_TX_S_STEP_DODGE_COMBOS,
    TRN_TX_M_STEP_DODGE_COMBOS,
    TRN_TX_N_STEP_DODGE_CHASERS, /* (B15) */
    TRN_TX_S_STEP_DODGE_CHASERS,
    TRN_TX_M_STEP_DODGE_CHASERS,
    TRN_TX_N_DRAGON_DASH_CANCEL, /* (I01) */
    TRN_TX_S_DRAGON_DASH_CANCEL,
    TRN_TX_M_DRAGON_DASH_CANCEL,
    TRN_TX_N_WAVE_RETURN_NORMAL, /* (I02) */
    TRN_TX_S_WAVE_RETURN_NORMAL,
    TRN_TX_M_WAVE_RETURN_NORMAL,
    TRN_TX_N_WAVE_PUNISH, /* (I03) */
    TRN_TX_S_WAVE_PUNISH,
    TRN_TX_M_WAVE_PUNISH,
    TRN_TX_N_BIG_WAVE_RETURN, /* (I04) */
    TRN_TX_S_BIG_WAVE_RETURN,
    TRN_TX_M_BIG_WAVE_RETURN,
    TRN_TX_N_KIBLAST_FLANKING, /* (I05) */
    TRN_TX_S_KIBLAST_FLANKING,
    TRN_TX_M_KIBLAST_FLANKING,
    TRN_TX_N_FLANKING_VARIANT, /* (I06) */
    TRN_TX_S_FLANKING_VARIANT,
    TRN_TX_M_FLANKING_VARIANT,
    TRN_TX_N_BASIC_CHIPPING, /* (I07) */
    TRN_TX_S_BASIC_CHIPPING,
    TRN_TX_M_BASIC_CHIPPING,
    TRN_TX_N_KID_BUU_POKE, /* (I08) */
    TRN_TX_S_KID_BUU_POKE,
    TRN_TX_M_KID_BUU_POKE,
    TRN_TX_N_SLIDE, /* (A01) */
    TRN_TX_S_SLIDE,
    TRN_TX_M_SLIDE,
    TRN_TX_N_AIR_SLIDE, /* (A02) */
    TRN_TX_S_AIR_SLIDE,
    TRN_TX_M_AIR_SLIDE,
    TRN_TX_N_SLIDE_BROLY, /* (A03) */
    TRN_TX_S_SLIDE_BROLY,
    TRN_TX_M_SLIDE_BROLY,
    TRN_TX_N_SPEED_BOOST, /* (A04) */
    TRN_TX_S_SPEED_BOOST,
    TRN_TX_M_SPEED_BOOST,
    TRN_TX_N_MAGNET_BREAK, /* (A05) */
    TRN_TX_S_MAGNET_BREAK,
    TRN_TX_M_MAGNET_BREAK,
    TRN_TX_N_REVERSE_CHIPPING, /* (A06) */
    TRN_TX_S_REVERSE_CHIPPING,
    TRN_TX_M_REVERSE_CHIPPING,
    TRN_TX_N_REVERSE_CHIPPING_SMALL, /* (A07) */
    TRN_TX_S_REVERSE_CHIPPING_SMALL,
    TRN_TX_M_REVERSE_CHIPPING_SMALL,
    TRN_TX_N_REVERSE_CHIPPING_BIG, /* (A08) */
    TRN_TX_S_REVERSE_CHIPPING_BIG,
    TRN_TX_M_REVERSE_CHIPPING_BIG,
    TRN_TX_N_MAGNET_BREAK_CHIPPING, /* (A09) */
    TRN_TX_S_MAGNET_BREAK_CHIPPING,
    TRN_TX_M_MAGNET_BREAK_CHIPPING,
    TRN_TX_N_CHIPPING_BOUNCE, /* (A10) */
    TRN_TX_S_CHIPPING_BOUNCE,
    TRN_TX_M_CHIPPING_BOUNCE,
    TRN_TX_N_RING, /* (A11) */
    TRN_TX_S_RING,
    TRN_TX_M_RING,
    TRN_TX_N_RING_POWER, /* (A12) */
    TRN_TX_S_RING_POWER,
    TRN_TX_M_RING_POWER,
    TRN_TX_N_COMBINED_CHIPPING, /* (A13) */
    TRN_TX_S_COMBINED_CHIPPING,
    TRN_TX_M_COMBINED_CHIPPING,
    TRN_TX_N_FLANKING_BROLY, /* (A14) */
    TRN_TX_S_FLANKING_BROLY,
    TRN_TX_M_FLANKING_BROLY,
    TRN_TX_N_DODGE_TIMING_MINUS1, /* (A15) */
    TRN_TX_S_DODGE_TIMING_MINUS1,
    TRN_TX_M_DODGE_TIMING_MINUS1,
    TRN_TX_N_AFTERIMAGE_BUG_ZC, /* (A16) */
    TRN_TX_S_AFTERIMAGE_BUG_ZC,
    TRN_TX_M_AFTERIMAGE_BUG_ZC,
    TRN_TX_N_AFTERIMAGE_BUG_L1, /* (A17) */
    TRN_TX_S_AFTERIMAGE_BUG_L1,
    TRN_TX_M_AFTERIMAGE_BUG_L1,
    TRN_TX_COUNT
};

static const struct {
    s32 id;
    const char *key; /* its id in the translation catalogs: "training/<key>" */
    const char *en;  /* the English line (the catalog's "original") */
} kTrnText[TRN_TX_COUNT] = {
    {TRN_TX_TITLE, "title", "Advanced techniques"},
    {TRN_TX_PROMPT, "prompt", "Advanced techniques"},
    {TRN_TX_FOLDER0, "folder_basic", "Basic"},
    {TRN_TX_FOLDER1, "folder_intermediate", "Intermediate"},
    {TRN_TX_FOLDER2, "folder_advanced", "Advanced"},
    {TRN_TX_SAY_FOLDER0, "say_folder_basic", "Techniques to begin with."},
    {TRN_TX_SAY_FOLDER1, "say_folder_intermediate", "For players who know the basics."},
    {TRN_TX_SAY_FOLDER2, "say_folder_advanced", "The hardest techniques."},
    {TRN_TX_EMPTY, "empty", "Nothing here yet"},
    {TRN_TX_SAY_EMPTY, "say_empty", "Nothing here yet.|Techniques will be added later."},
    {TRN_TX_CLEARED, "cleared", "Cleared"},
    {TRN_TX_ENTER, "enter", "Enter"},
    {TRN_TX_START, "start", "Practice"},
    {TRN_TX_BACK, "back", "Back"},
    {TRN_TX_CLOSE, "close", "Close"},
    {TRN_TX_PAGE_TRY, "page_try", "Try"},
    {TRN_TX_PAGE_BACK, "page_back", "Back"},
    {TRN_TX_PAUSE_BACK, "pause_back", "Return to Training Menu"},
    {TRN_TX_PAUSE_WATCH, "pause_watch", "Watch Again"}, /* (part vermas102) */
    {TRN_TX_SUCCESS, "success", "Success!"},
    {TRN_TX_EARLY, "too_early", "Too early"},
    {TRN_TX_LATE, "too_late", "Too late"},
    {TRN_TX_REC_TITLE, "rec_title", "Recording: fighter 1"},
    {TRN_TX_REC_WAIT, "rec_wait", "F5: controller 2 drives the opponent (on / off).|F6: control the other fighter.|F8: start recording here."}, /* (part trainer15: F5) */
    {TRN_TX_REC_STARTED, "rec_started", "Loop start marked. F8: mark where it ends.|F7: try again from the start."},
    {TRN_TX_REC_SAVED, "rec_saved", "Clip saved. The technique's page plays it now.|F7: record it again (same start). F10: again from the fight's start."}, /* (part trainer15: F7 / F10) */
    {TRN_TX_REC_FAILED, "rec_failed", "The clip could not be saved."},
    {TRN_TX_REC_TITLE2, "rec_title2", "Recording pass 2: fighter 2"},
    {TRN_TX_REC_RUN2, "rec_run2", "The other fighter repeats pass 1. It ends where pass 1 ended.|F7: try again from the start."},
    {TRN_TX_REC_SAVED1, "rec_saved1", "Clip saved. F8: record the other fighter over it (pass 2).|F7: record it again (same start). F10: again from the fight's start."}, /* (part trainer15) */
    {TRN_TX_VIEWER_P1, "viewer_p1", "Fighter 1"},
    {TRN_TX_VIEWER_P2, "viewer_p2", "Fighter 2"},
    {TRN_TX_REC_YOU1, "rec_you1", "Recording (1 of 2): you"},
    {TRN_TX_REC_OPP1, "rec_opp1", "Recording (1 of 2): opponent"},
    {TRN_TX_REC_YOU2, "rec_you2", "Recording (2 of 2): you"},
    {TRN_TX_REC_OPP2, "rec_opp2", "Recording (2 of 2): opponent"},
    {TRN_TX_VIEWER_YOU, "viewer_you", "You"},
    {TRN_TX_VIEWER_OPP, "viewer_opp", "Opponent"},
    {TRN_TX_REC_POS_YOU, "rec_pos_you", "Positioning: you"},
    {TRN_TX_REC_POS_OPP, "rec_pos_opp", "Positioning: opponent"},
    {TRN_TX_PAGE_HIDE_OPP, "page_hide_opp", "Hide opponent"},
    {TRN_TX_PAGE_SHOW_OPP, "page_show_opp", "Show opponent"},
    {TRN_TX_PAGE_SPEED, "page_speed", "Replay speed"},
    {TRN_TX_PAGE_RESTART, "page_restart", "Restart (in Try)"},
    /* (part entren15) the owner's 40 techniques (tagteam_pc_port/entrenamientos/mecanicas/MECANICAS.md: the section's
       title, "Title (EN)", "Texto del juego (ES)" / "Game text (EN)"; the game's own names where it has them,
       PARTE_entren15.md lists every change), and the note "with New mechanics" read from bt3_newmech.c */
    {TRN_TX_N_FAST_DRAGON_DASH, "name_fast_dragon_dash", "Fast Dragon Dash"},
    {TRN_TX_S_FAST_DRAGON_DASH, "say_fast_dragon_dash", "Cancel the Dragon Dash animation with a very short double R1 and chain the Dragon Dash right away: you reach the rival faster, without the animation that gives away your approach."},
    {TRN_TX_M_FAST_DRAGON_DASH, "nm_fast_dragon_dash", "With New mechanics (ranked): no change."},
    {TRN_TX_N_SAFE_COMBOS, "name_safe_combos", "Safe combos"},
    {TRN_TX_S_SAFE_COMBOS, "say_safe_combos", "Triangle combos ending in Kiai Cannon, Flying Kick or Blaster Wave cannot be dodged with Circle; Heavy Finish and Rolling Hammer can. Mixed with slow Square hits, they reset the combo."},
    {TRN_TX_M_SAFE_COMBOS, "nm_safe_combos", "With New mechanics (ranked): no change."},
    {TRN_TX_N_SAFE_STEP, "name_safe_step", "Safe step"},
    {TRN_TX_S_SAFE_STEP, "say_safe_step", "In a combo with Kiai Cannon or Blaster Wave, use X + Triangle instead of continuing with Square. If your character does not do the \"sway\" (leaning the head back), the rival can neither guard nor dodge. It extends combos."},
    {TRN_TX_M_SAFE_STEP, "nm_safe_step", "With New mechanics (ranked): no change."},
    {TRN_TX_N_ENDLESS_GIANT_THROW, "name_endless_giant_throw", "Endless Giant Throw"},
    {TRN_TX_S_ENDLESS_GIANT_THROW, "say_endless_giant_throw", "With the rival face up on the ground (or after a Ground Slash), stand next to him: Up + Triangle grabs his foot and throws him. If you chain it with powers of fewer than 10 hits, he cannot recover. Double L1 or a Z Counter stops it."},
    {TRN_TX_M_ENDLESS_GIANT_THROW, "nm_endless_giant_throw", "With New mechanics (ranked): after a Giant Throw the rival can get up with Circle even with fewer than 10 hits, so the loop does not work."},
    {TRN_TX_N_RISE_AND_DROP, "name_rise_and_drop", "Rise and drop"},
    {TRN_TX_S_RISE_AND_DROP, "say_rise_and_drop", "After the Flying Kick, rise with R1 toward one side and drop with R2 toward the same side: you get behind the rival without taking much of a counter."},
    {TRN_TX_M_RISE_AND_DROP, "nm_rise_and_drop", "With New mechanics (ranked): no change."},
    {TRN_TX_N_DROP_AND_RISE, "name_drop_and_rise", "Drop and rise"},
    {TRN_TX_S_DROP_AND_RISE, "say_drop_and_rise", "It is Rise and drop reversed: drop first, then rise. While rising you can fire R1 + Triangle (a Ki blast volley) to get behind the rival. It is ideal for characters that cannot fly."},
    {TRN_TX_M_DROP_AND_RISE, "nm_drop_and_rise", "With New mechanics (ranked): no change."},
    {TRN_TX_N_SECOND_PUSH_BEHIND, "name_second_push_behind", "Second push and getting behind"},
    {TRN_TX_S_SECOND_PUSH_BEHIND, "say_second_push_behind", "If you use a semi-charged hit or a Triangle combo in the first string and finish with Square, the rival is pushed farther. Fire a Ki blast, fly with X, cancel with R1/R2 and turn with Forward + Square: you end up behind him."},
    {TRN_TX_M_SECOND_PUSH_BEHIND, "nm_second_push_behind", "With New mechanics (ranked): no change."},
    {TRN_TX_N_DODGE_TIMING_PLUS1, "name_dodge_timing_plus1", "Timing +1 dodge"},
    {TRN_TX_S_DODGE_TIMING_PLUS1, "say_dodge_timing_plus1", "The magnet is the melee area: the zone around the rival where characters move slower. If the power starts farther away than its edge, dodge with Circle a little before it connects. Chasing supers are always +1."},
    {TRN_TX_M_DODGE_TIMING_PLUS1, "nm_dodge_timing_plus1", "With New mechanics (ranked): no change."},
    {TRN_TX_N_DODGE_TIMING_0, "name_dodge_timing_0", "Timing 0 dodge"},
    {TRN_TX_S_DODGE_TIMING_0, "say_dodge_timing_0", "If the power starts with an activation animation, or it is a rushing attack, and you are near or inside the magnet, hold Circle during the animation and it dodges by itself. It does not work on chasing or chargeable supers."},
    {TRN_TX_M_DODGE_TIMING_0, "nm_dodge_timing_0", "With New mechanics (ranked): the -1 powers become timing 0, so holding Circle also works against them."},
    {TRN_TX_N_SEMI_CUT_COMBO, "name_semi_cut_combo", "Semi-charged hit to cut a combo"},
    {TRN_TX_S_SEMI_CUT_COMBO, "say_semi_cut_combo", "A semi-charged hit (Square held for a moment) has armor. Use it in the middle of the rival's combo to cut it off and take the advantage."},
    {TRN_TX_M_SEMI_CUT_COMBO, "nm_semi_cut_combo", "With New mechanics (ranked): no change."},
    {TRN_TX_N_SEMI_VS_TELEPORT, "name_semi_vs_teleport", "Semi-charged hit vs teleport"},
    {TRN_TX_S_SEMI_VS_TELEPORT, "say_semi_vs_teleport", "If the rival teleports behind you with Square + Circle + direction, a semi-charged hit at that moment stops him and gives you the advantage."},
    {TRN_TX_M_SEMI_VS_TELEPORT, "nm_semi_vs_teleport", "With New mechanics (ranked): no change."},
    {TRN_TX_N_SEMI_VS_DRAGON_DASH, "name_semi_vs_dragon_dash", "Semi-charged hit vs Dragon Dash"},
    {TRN_TX_S_SEMI_VS_DRAGON_DASH, "say_semi_vs_dragon_dash", "If the rival attacks you with a Dragon Dash, release a semi-charged hit right as he reaches you: you stop him and take the advantage."},
    {TRN_TX_M_SEMI_VS_DRAGON_DASH, "nm_semi_vs_dragon_dash", "With New mechanics (ranked): no change."},
    {TRN_TX_N_SEMI_VS_RUSH, "name_semi_vs_rush", "Semi-charged hit vs rushing attack"},
    {TRN_TX_S_SEMI_VS_RUSH, "say_semi_vs_rush", "A rushing super against your guard leaves both fighters stunned and pushed apart. The semi-charged hit beats normal Square hits thanks to its armor: whoever starts the combo first takes the advantage."},
    {TRN_TX_M_SEMI_VS_RUSH, "nm_semi_vs_rush", "With New mechanics (ranked): no change."},
    {TRN_TX_N_STEP_DODGE_COMBOS, "name_step_dodge_combos", "Step dodge in combos"},
    {TRN_TX_S_STEP_DODGE_COMBOS, "say_step_dodge_combos", "Chargeable Triangle combos (Heavy Finish, Rolling Hammer, Kiai Cannon, Blaster Wave and Rush Ki Wave) can be dodged with X (a step) inside the magnet, right before the hit. The Flying Kick cannot."},
    {TRN_TX_M_STEP_DODGE_COMBOS, "nm_step_dodge_combos", "With New mechanics (ranked): no change."},
    {TRN_TX_N_STEP_DODGE_CHASERS, "name_step_dodge_chasers", "Step dodge vs chasers"},
    {TRN_TX_S_STEP_DODGE_CHASERS, "say_step_dodge_chasers", "With less than 1 ki bar, dodging a chasing super with Circle is risky: if you miss, your guard breaks. Use the step (X) right before it connects: it is easier and risk-free."},
    {TRN_TX_M_STEP_DODGE_CHASERS, "nm_step_dodge_chasers", "With New mechanics (ranked): no change."},
    {TRN_TX_N_DRAGON_DASH_CANCEL, "name_dragon_dash_cancel", "Dragon Dash cancel"},
    {TRN_TX_S_DRAGON_DASH_CANCEL, "say_dragon_dash_cancel", "Send the rival flying with a Hyper Smash (Square + direction at full charge) and follow the clip's sequence to stop the Dragon Dash right behind him. Your character needs enough speed."},
    {TRN_TX_M_DRAGON_DASH_CANCEL, "nm_dragon_dash_cancel", "With New mechanics (ranked): no change."},
    {TRN_TX_N_WAVE_RETURN_NORMAL, "name_wave_return_normal", "Wave return"},
    {TRN_TX_S_WAVE_RETURN_NORMAL, "say_wave_return_normal", "After the rival's Explosive Wave, recover with X + direction, cancel the flight with R1/R2 and correct with the opposite one in a short arc until you end up behind him before he can move."},
    {TRN_TX_M_WAVE_RETURN_NORMAL, "nm_wave_return_normal", "With New mechanics (ranked): no change."},
    {TRN_TX_N_WAVE_PUNISH, "name_wave_punish", "Wave punish"},
    {TRN_TX_S_WAVE_PUNISH, "say_wave_punish", "Same as the wave return, but without entering the magnet: recover, cancel and fire a beam super right away. The rival is still in his animation and cannot dodge. You need ki."},
    {TRN_TX_M_WAVE_PUNISH, "nm_wave_punish", "With New mechanics (ranked): no change."},
    {TRN_TX_N_BIG_WAVE_RETURN, "name_big_wave_return", "Big wave return"},
    {TRN_TX_S_BIG_WAVE_RETURN, "say_big_wave_return", "Some characters have a bigger Explosive Wave with more reach. Make the same arc as the wave return, but wider, so the second hit does not land."},
    {TRN_TX_M_BIG_WAVE_RETURN, "nm_big_wave_return", "With New mechanics (ranked): no change."},
    {TRN_TX_N_KIBLAST_FLANKING, "name_kiblast_flanking", "Ki blast flanking"},
    {TRN_TX_S_KIBLAST_FLANKING, "say_kiblast_flanking", "Fly toward the rival with X and fire a Ki blast volley with Triangle. Halfway through the volley, deflect with Circle, make an arc and fire another volley: you end up behind him."},
    {TRN_TX_M_KIBLAST_FLANKING, "nm_kiblast_flanking", "With New mechanics (ranked): no change."},
    {TRN_TX_N_FLANKING_VARIANT, "name_flanking_variant", "Flanking variant"},
    {TRN_TX_S_FLANKING_VARIANT, "say_flanking_variant", "Same as Flanking, but at the end of the arc fire a charged Ki blast (it stuns better), then R1 + Triangle to cancel and continue with Square from behind."},
    {TRN_TX_M_FLANKING_VARIANT, "nm_flanking_variant", "With New mechanics (ranked): no change."},
    {TRN_TX_N_BASIC_CHIPPING, "name_basic_chipping", "Basic chipping"},
    {TRN_TX_S_BASIC_CHIPPING, "say_basic_chipping", "Chipping is zoning with Ki blasts: you limit the rival and move more freely. Fly, cancel with R1/R2 depending on his height, close in with Forward and always fire Ki blasts facing him so you do not turn around."},
    {TRN_TX_M_BASIC_CHIPPING, "nm_basic_chipping", "With New mechanics (ranked): no change."},
    {TRN_TX_N_KID_BUU_POKE, "name_kid_buu_poke", "Kid Buu poke"},
    {TRN_TX_S_KID_BUU_POKE, "say_kid_buu_poke", "Right next to the rival: drop with R2, fly at him with X + a charged Triangle (not at full charge) and repeat while circling him. The stun keeps him still; watch the timing so you do not knock him down."},
    {TRN_TX_M_KID_BUU_POKE, "nm_kid_buu_poke", "With New mechanics (ranked): no change."},
    {TRN_TX_N_SLIDE, "name_slide", "Slide"},
    {TRN_TX_S_SLIDE, "say_slide", "From the ground, inside the magnet: R1 (a jump) canceled at once with X + a side direction and then R2 with an arc toward the same side. You end up behind the rival."},
    {TRN_TX_M_SLIDE, "nm_slide", "With New mechanics (ranked): no change."},
    {TRN_TX_N_AIR_SLIDE, "name_air_slide", "Air slide"},
    {TRN_TX_S_AIR_SLIDE, "say_air_slide", "Fly at the rival with X + Forward and, just before entering his magnet, cancel with R1 or R2 toward one side. Arc toward that side and forward, correcting your height with R1/R2, until you are behind him. Finish with Forward + Square to hit without turning."},
    {TRN_TX_M_AIR_SLIDE, "nm_air_slide", "With New mechanics (ranked): no change."},
    {TRN_TX_N_SLIDE_BROLY, "name_slide_broly", "Slide with Broly"},
    {TRN_TX_S_SLIDE_BROLY, "say_slide_broly", "The Slide with Broly, a big character with more limited movement. Practice it to see how the timings change."},
    {TRN_TX_M_SLIDE_BROLY, "nm_slide_broly", "With New mechanics (ranked): no change."},
    {TRN_TX_N_SPEED_BOOST, "name_speed_boost", "Speed boost"},
    {TRN_TX_S_SPEED_BOOST, "say_speed_boost", "Flight has inertia: alternate X + Left and X + Right without cutting the flight and you will go faster and faster. It lets you escape chasers or supers, stall, or switch characters."},
    {TRN_TX_M_SPEED_BOOST, "nm_speed_boost", "With New mechanics (ranked): no change."},
    {TRN_TX_N_MAGNET_BREAK, "name_magnet_break", "Magnet break"},
    {TRN_TX_S_MAGNET_BREAK, "say_magnet_break", "Fly at the rival and charge a Ki blast until it stuns him without knocking him down; when it explodes, fly to one side and correct with R1/R2. You break out of the magnet, where you move slower, and get behind him."},
    {TRN_TX_M_MAGNET_BREAK, "nm_magnet_break", "With New mechanics (ranked): no change."},
    {TRN_TX_N_REVERSE_CHIPPING, "name_reverse_chipping", "Reverse chipping"},
    {TRN_TX_S_REVERSE_CHIPPING, "say_reverse_chipping", "After the push from the 5 Squares: drop backward with R2, fire a quick Ki blast (Triangle + Forward), fly under the rival and cancel with R1 + Forward: you end up behind him."},
    {TRN_TX_M_REVERSE_CHIPPING, "nm_reverse_chipping", "With New mechanics (ranked): no change."},
    {TRN_TX_N_REVERSE_CHIPPING_SMALL, "name_reverse_chipping_small", "Reverse chipping, small characters"},
    {TRN_TX_S_REVERSE_CHIPPING_SMALL, "say_reverse_chipping_small", "Reverse Chipping with a small character (Kid Buu): the moves are the same, but size changes the magnet and the timings."},
    {TRN_TX_M_REVERSE_CHIPPING_SMALL, "nm_reverse_chipping_small", "With New mechanics (ranked): no change."},
    {TRN_TX_N_REVERSE_CHIPPING_BIG, "name_reverse_chipping_big", "Reverse chipping, big characters"},
    {TRN_TX_S_REVERSE_CHIPPING_BIG, "say_reverse_chipping_big", "Reverse Chipping with a big character (Broly): the magnet and the body size change, so you have to adjust the timings."},
    {TRN_TX_M_REVERSE_CHIPPING_BIG, "nm_reverse_chipping_big", "With New mechanics (ranked): no change."},
    {TRN_TX_N_MAGNET_BREAK_CHIPPING, "name_magnet_break_chipping", "Magnet break with chipping"},
    {TRN_TX_S_MAGNET_BREAK_CHIPPING, "say_magnet_break_chipping", "Widen the arc of the Magnet Break to reach the edge of the magnet from behind the rival, chip with Triangles from there and return behind him with flight, cancel and correction."},
    {TRN_TX_M_MAGNET_BREAK_CHIPPING, "nm_magnet_break_chipping", "With New mechanics (ranked): no change."},
    {TRN_TX_N_CHIPPING_BOUNCE, "name_chipping_bounce", "Chipping bounce variant"},
    {TRN_TX_S_CHIPPING_BOUNCE, "say_chipping_bounce", "The Bounce: fly forward, cancel with R1, fly backward, cancel and fire Ki blasts (with Forward so you do not turn). Then finish the Reverse Chipping. It confuses the rival."},
    {TRN_TX_M_CHIPPING_BOUNCE, "nm_chipping_bounce", "With New mechanics (ranked): no change."},
    {TRN_TX_N_RING, "name_ring", "Ring"},
    {TRN_TX_S_RING, "say_ring", "The Ring: overshoot with the deflect and circle the rival firing well-timed charged Ki blasts while he stays stunned. With a speed boost first and a single Ki blast, cancel and get behind him."},
    {TRN_TX_M_RING, "nm_ring", "With New mechanics (ranked): no change."},
    {TRN_TX_N_RING_POWER, "name_ring_power", "Ring with power"},
    {TRN_TX_S_RING_POWER, "say_ring_power", "Ring variant: after a speed boost, fire 3 semi-charged Ki blasts while circling and cancel with R1/R2 to leave the magnet. Fire a -1 power at once on the stunned rival."},
    {TRN_TX_M_RING_POWER, "nm_ring_power", "With New mechanics (ranked): the -1 powers become timing 0."},
    {TRN_TX_N_COMBINED_CHIPPING, "name_combined_chipping", "Combined chipping"},
    {TRN_TX_S_COMBINED_CHIPPING, "say_combined_chipping", "All together: Reverse Chipping, Bounce, Magnet Break with a semi-charged Ki blast and the Magnet Break variant to get behind the rival."},
    {TRN_TX_M_COMBINED_CHIPPING, "nm_combined_chipping", "With New mechanics (ranked): no change."},
    {TRN_TX_N_FLANKING_BROLY, "name_flanking_broly", "Flanking with Broly"},
    {TRN_TX_S_FLANKING_BROLY, "say_flanking_broly", "Flanking with a big character, very hard. Once you are behind the rival, use Broly's second power (L2 + Up + Triangle): it is a grab, so it has no step back."},
    {TRN_TX_M_FLANKING_BROLY, "nm_flanking_broly", "With New mechanics (ranked): no change."},
    {TRN_TX_N_DODGE_TIMING_MINUS1, "name_dodge_timing_minus1", "Timing -1 dodge"},
    {TRN_TX_S_DODGE_TIMING_MINUS1, "say_dodge_timing_minus1", "-1 powers must be dodged before the animation starts. Inside the magnet, dodge halfway through the step back; at the edge there is no step back: you have to guess."},
    {TRN_TX_M_DODGE_TIMING_MINUS1, "nm_dodge_timing_minus1", "With New mechanics (ranked): the -1 powers become timing 0: hold Circle during their animation, as in the Timing 0 dodge."},
    {TRN_TX_N_AFTERIMAGE_BUG_ZC, "name_afterimage_bug_zc", "Afterimage bug vs Z Counter"},
    {TRN_TX_S_AFTERIMAGE_BUG_ZC, "say_afterimage_bug_zc", "In a Vanish war, activate Afterimage (L2 + Circle) instead of dodging: it cancels your animation and the rival is left stunned. Fire a -1 power right away (timing 0 powers can still be dodged)."},
    {TRN_TX_M_AFTERIMAGE_BUG_ZC, "nm_afterimage_bug_zc", "With New mechanics (ranked): the -1 powers become timing 0, so the rival can dodge the follow-up by holding Circle."},
    {TRN_TX_N_AFTERIMAGE_BUG_L1, "name_afterimage_bug_l1", "Afterimage bug with double L1"},
    {TRN_TX_S_AFTERIMAGE_BUG_L1, "say_afterimage_bug_l1", "If the rival uses the Emergency Blaster Wave (double L1), activate Afterimage to cancel the push animation and fire a power right away: even timing 0 powers cannot be dodged."},
    {TRN_TX_M_AFTERIMAGE_BUG_L1, "nm_afterimage_bug_l1", "With New mechanics (ranked): no change."},
};

/* (part 227, the user: "que vaya agregando todos los textos ... en un diccionario ... por las traducciones") The line in
   the chosen language: the port's own translation catalog (translations/port/<locale>.json, the project's one
   mechanism: docs/port/translations.md; the language is the menus', the menu_lang setting chosen in the first-run
   language screen or F1), entry "training/<key>", looked up by that id (port/src/gs/menu_translation.c); an entry left
   as its English, empty or missing = the English line here. The text is UTF-8 (PortTrn_Utf16 for the game's 16-bit
   strings). The English entries are in port/translations/port/en.json. */
extern int Port_TrLine(const char *original, char *out, int size); /* port/src/gs/menu_translation.c */
static char sTrnTr[TRN_TX_COUNT][320] PORT_HOST; /* (part 230: this PC's language, not the game's state) */

static const char *TrnT(s32 id) {
    char key[64];
    const char *k;
    s32 n = 0;

    if (id < 0 || id >= TRN_TX_COUNT) {
        return "";
    }
    for (k = "training/"; *k != 0; k++) {
        key[n++] = *k;
    }
    for (k = kTrnText[id].key; *k != 0 && n < 63; k++) {
        key[n++] = *k;
    }
    key[n] = 0;
    if (Port_TrLine(key, sTrnTr[id], sizeof(sTrnTr[id]))) {
        return sTrnTr[id];
    }
    return kTrnText[id].en;
}

/* (part 227) A UTF-8 line (a translation's accents) into the game's 16-bit letters: 2- and 3-byte sequences decoded,
   at most `len` bytes (-1: to its end); returns the letters written (d[n] = 0). */
s32 PortTrn_Utf16(const char *s, s32 len, u16 *d, s32 max) {
    s32 i, n = 0;

    for (i = 0; (len < 0 || i < len) && s[i] != 0 && n < max - 1; i++) {
        u32 c = (u8)s[i];
        if (c >= 0xC0 && c < 0xE0 && s[i + 1] != 0) {
            c = ((c & 0x1F) << 6) | ((u8)s[i + 1] & 0x3F);
            i++;
        } else if (c >= 0xE0 && c < 0xF0 && s[i + 1] != 0 && s[i + 2] != 0) {
            c = ((c & 0x0F) << 12) | (((u8)s[i + 1] & 0x3F) << 6) | ((u8)s[i + 2] & 0x3F);
            i += 2;
        }
        d[n++] = (u16)c;
    }
    d[n] = 0;
    return n;
}

/* ============================================================================================ the techniques
   THE TABLE (the only place): T4 / T5 add rows. Columns: internal id, folder (0 Basic, 1 Intermediate, 2 Advanced),
   name and short text (text ids above), the fight's characters (side 0 = the trainee, the pad; side 1 = the dummy, the
   CPU; ids of the character table) and stage, the T1 validator id (bt3_trainer.c: counter_z, vanish_melee, dodge_super,
   throw_break, rush_dodge, deflect, step; NULL none).
   (part entren15) The list is the owner's 40 mechanics (MECANICAS.md), each folder in its order; the six provisional
   techniques of part 217 and the recording of part 246 were taken out at the owner's decision (2026-12-06). */
#define TRN_FOLDERS 3

typedef struct TrnTech {
    const char *id;
    s32 folder;
    s32 name;
    s32 say;
    s32 nm; /* (part 220) the note "with New mechanics" of the technique's page (decision 7) */
    u8 chara[2];
    u8 stage;
    const char *validator;
    u32 cue; /* (part entren15) the buttons whose clip presses the practice cues one by one (0: its first press, as before) */
    u8 recorder; /* (part entren15) 1 = its clip comes from the clip recorder: its fight is set up as that one (PortTrn_Leave) */
    u8 tryMode;  /* (part entren15, round 3) its practice's own rule: 1 the rival counters every blow, 2 the first Square is the clip's (Bt3Trainer_MenuTry) */
} TrnTech;

#define TRN_CUE_CIRCLE 0x00000001u /* (part entren15) BTLB_GUARD (include/battle/btl_input.h): Circle */
#define TRN_CUE_CROSS 0x00000002u  /* BTLB_DASH: Cross (X), the step */

static const TrnTech kTrnTech[] = {
    /* id  folder  name  say  nm (part 220)  chara (trainee, dummy)  stage  validator  cue  recorder */
    /* (part entren15) the owner's 40 techniques, each level in MECANICAS.md's order: trainee and
       dummy, stage and clip as recorded (ia_mecanicas_datos/clips.csv, checked against the recording launchers);
       the timed dodges with their validator and the button whose clip presses are cued (Bt3Trainer_MenuCue) */
    {"fast_dragon_dash", 0, TRN_TX_N_FAST_DRAGON_DASH, TRN_TX_S_FAST_DRAGON_DASH, TRN_TX_M_FAST_DRAGON_DASH, {2, 32}, 17, NULL, 0, 1}, /* B01 */
    {"safe_combos", 0, TRN_TX_N_SAFE_COMBOS, TRN_TX_S_SAFE_COMBOS, TRN_TX_M_SAFE_COMBOS, {41, 101}, 6, NULL, 0, 1}, /* B02 */
    {"safe_step", 0, TRN_TX_N_SAFE_STEP, TRN_TX_S_SAFE_STEP, TRN_TX_M_SAFE_STEP, {41, 101}, 6, NULL, 0, 1}, /* B03 */
    {"endless_giant_throw", 0, TRN_TX_N_ENDLESS_GIANT_THROW, TRN_TX_S_ENDLESS_GIANT_THROW, TRN_TX_M_ENDLESS_GIANT_THROW, {51, 145}, 8, NULL, 0, 1}, /* B04 */
    {"rise_and_drop", 0, TRN_TX_N_RISE_AND_DROP, TRN_TX_S_RISE_AND_DROP, TRN_TX_M_RISE_AND_DROP, {107, 41}, 20, NULL, 0, 1}, /* B05 */
    {"drop_and_rise", 0, TRN_TX_N_DROP_AND_RISE, TRN_TX_S_DROP_AND_RISE, TRN_TX_M_DROP_AND_RISE, {107, 41}, 20, NULL, 0, 1}, /* B06 */
    {"second_push_behind", 0, TRN_TX_N_SECOND_PUSH_BEHIND, TRN_TX_S_SECOND_PUSH_BEHIND, TRN_TX_M_SECOND_PUSH_BEHIND, {117, 36}, 7, NULL, 0, 1}, /* B07 */
    {"dodge_timing_plus1", 0, TRN_TX_N_DODGE_TIMING_PLUS1, TRN_TX_S_DODGE_TIMING_PLUS1, TRN_TX_M_DODGE_TIMING_PLUS1, {96, 39}, 29, "dodge_super", TRN_CUE_CIRCLE, 1}, /* B08 */
    {"dodge_timing_0", 0, TRN_TX_N_DODGE_TIMING_0, TRN_TX_S_DODGE_TIMING_0, TRN_TX_M_DODGE_TIMING_0, {96, 39}, 29, "dodge_super", TRN_CUE_CIRCLE, 1}, /* B09 */
    {"semi_cut_combo", 0, TRN_TX_N_SEMI_CUT_COMBO, TRN_TX_S_SEMI_CUT_COMBO, TRN_TX_M_SEMI_CUT_COMBO, {38, 52}, 0, NULL, 0, 1}, /* B10 */
    {"semi_vs_teleport", 0, TRN_TX_N_SEMI_VS_TELEPORT, TRN_TX_S_SEMI_VS_TELEPORT, TRN_TX_M_SEMI_VS_TELEPORT, {38, 52}, 0, NULL, 0, 1}, /* B11 */
    {"semi_vs_dragon_dash", 0, TRN_TX_N_SEMI_VS_DRAGON_DASH, TRN_TX_S_SEMI_VS_DRAGON_DASH, TRN_TX_M_SEMI_VS_DRAGON_DASH, {38, 52}, 0, NULL, 0, 1}, /* B12 */
    {"semi_vs_rush", 0, TRN_TX_N_SEMI_VS_RUSH, TRN_TX_S_SEMI_VS_RUSH, TRN_TX_M_SEMI_VS_RUSH, {38, 52}, 0, NULL, 0, 1}, /* B13 */
    {"step_dodge_combos", 0, TRN_TX_N_STEP_DODGE_COMBOS, TRN_TX_S_STEP_DODGE_COMBOS, TRN_TX_M_STEP_DODGE_COMBOS, {94, 1}, 2, "step", TRN_CUE_CROSS, 1}, /* B14 */
    {"step_dodge_chasers", 0, TRN_TX_N_STEP_DODGE_CHASERS, TRN_TX_S_STEP_DODGE_CHASERS, TRN_TX_M_STEP_DODGE_CHASERS, {94, 1}, 2, "step", TRN_CUE_CROSS, 1}, /* B15 */
    {"dragon_dash_cancel", 1, TRN_TX_N_DRAGON_DASH_CANCEL, TRN_TX_S_DRAGON_DASH_CANCEL, TRN_TX_M_DRAGON_DASH_CANCEL, {6, 117}, 1, NULL, 0, 1, 2}, /* I01: the Hyper Smash is the clip's in the practice (round 3) */
    {"wave_return_normal", 1, TRN_TX_N_WAVE_RETURN_NORMAL, TRN_TX_S_WAVE_RETURN_NORMAL, TRN_TX_M_WAVE_RETURN_NORMAL, {108, 16}, 6, NULL, 0, 1}, /* I02 */
    {"wave_punish", 1, TRN_TX_N_WAVE_PUNISH, TRN_TX_S_WAVE_PUNISH, TRN_TX_M_WAVE_PUNISH, {41, 107}, 13, NULL, 0, 1}, /* I03 */
    {"big_wave_return", 1, TRN_TX_N_BIG_WAVE_RETURN, TRN_TX_S_BIG_WAVE_RETURN, TRN_TX_M_BIG_WAVE_RETURN, {101, 41}, 9, NULL, 0, 1}, /* I04 */
    {"kiblast_flanking", 1, TRN_TX_N_KIBLAST_FLANKING, TRN_TX_S_KIBLAST_FLANKING, TRN_TX_M_KIBLAST_FLANKING, {41, 106}, 0, NULL, 0, 1}, /* I05 */
    {"flanking_variant", 1, TRN_TX_N_FLANKING_VARIANT, TRN_TX_S_FLANKING_VARIANT, TRN_TX_M_FLANKING_VARIANT, {107, 33}, 6, NULL, 0, 1}, /* I06 */
    {"basic_chipping", 1, TRN_TX_N_BASIC_CHIPPING, TRN_TX_S_BASIC_CHIPPING, TRN_TX_M_BASIC_CHIPPING, {117, 5}, 18, NULL, 0, 1}, /* I07 */
    {"kid_buu_poke", 1, TRN_TX_N_KID_BUU_POKE, TRN_TX_S_KID_BUU_POKE, TRN_TX_M_KID_BUU_POKE, {117, 5}, 18, NULL, 0, 1}, /* I08 */
    {"slide", 2, TRN_TX_N_SLIDE, TRN_TX_S_SLIDE, TRN_TX_M_SLIDE, {51, 116}, 1, NULL, 0, 1}, /* A01 */
    {"air_slide", 2, TRN_TX_N_AIR_SLIDE, TRN_TX_S_AIR_SLIDE, TRN_TX_M_AIR_SLIDE, {16, 54}, 17, NULL, 0, 1}, /* A02 */
    {"slide_broly", 2, TRN_TX_N_SLIDE_BROLY, TRN_TX_S_SLIDE_BROLY, TRN_TX_M_SLIDE_BROLY, {133, 41}, 19, NULL, 0, 1}, /* A03 */
    {"speed_boost", 2, TRN_TX_N_SPEED_BOOST, TRN_TX_S_SPEED_BOOST, TRN_TX_M_SPEED_BOOST, {15, 23}, 22, NULL, 0, 1}, /* A04 */
    {"magnet_break", 2, TRN_TX_N_MAGNET_BREAK, TRN_TX_S_MAGNET_BREAK, TRN_TX_M_MAGNET_BREAK, {107, 4}, 6, NULL, 0, 1}, /* A05 */
    {"reverse_chipping", 2, TRN_TX_N_REVERSE_CHIPPING, TRN_TX_S_REVERSE_CHIPPING, TRN_TX_M_REVERSE_CHIPPING, {107, 52}, 34, NULL, 0, 1}, /* A06 */
    {"reverse_chipping_small", 2, TRN_TX_N_REVERSE_CHIPPING_SMALL, TRN_TX_S_REVERSE_CHIPPING_SMALL, TRN_TX_M_REVERSE_CHIPPING_SMALL, {117, 5}, 18, NULL, 0, 1}, /* A07 */
    {"reverse_chipping_big", 2, TRN_TX_N_REVERSE_CHIPPING_BIG, TRN_TX_S_REVERSE_CHIPPING_BIG, TRN_TX_M_REVERSE_CHIPPING_BIG, {133, 41}, 19, NULL, 0, 1}, /* A08 */
    {"magnet_break_chipping", 2, TRN_TX_N_MAGNET_BREAK_CHIPPING, TRN_TX_S_MAGNET_BREAK_CHIPPING, TRN_TX_M_MAGNET_BREAK_CHIPPING, {107, 4}, 6, NULL, 0, 1}, /* A09 */
    {"chipping_bounce", 2, TRN_TX_N_CHIPPING_BOUNCE, TRN_TX_S_CHIPPING_BOUNCE, TRN_TX_M_CHIPPING_BOUNCE, {117, 5}, 18, NULL, 0, 1}, /* A10 */
    {"ring", 2, TRN_TX_N_RING, TRN_TX_S_RING, TRN_TX_M_RING, {107, 33}, 6, NULL, 0, 1}, /* A11 */
    {"ring_power", 2, TRN_TX_N_RING_POWER, TRN_TX_S_RING_POWER, TRN_TX_M_RING_POWER, {107, 33}, 6, NULL, 0, 1}, /* A12 */
    {"combined_chipping", 2, TRN_TX_N_COMBINED_CHIPPING, TRN_TX_S_COMBINED_CHIPPING, TRN_TX_M_COMBINED_CHIPPING, {107, 52}, 34, NULL, 0, 1}, /* A13 */
    {"flanking_broly", 2, TRN_TX_N_FLANKING_BROLY, TRN_TX_S_FLANKING_BROLY, TRN_TX_M_FLANKING_BROLY, {133, 41}, 19, NULL, 0, 1}, /* A14 */
    {"dodge_timing_minus1", 2, TRN_TX_N_DODGE_TIMING_MINUS1, TRN_TX_S_DODGE_TIMING_MINUS1, TRN_TX_M_DODGE_TIMING_MINUS1, {88, 107}, 6, "dodge_super", TRN_CUE_CIRCLE, 1}, /* A15 */
    {"afterimage_bug_zc", 2, TRN_TX_N_AFTERIMAGE_BUG_ZC, TRN_TX_S_AFTERIMAGE_BUG_ZC, TRN_TX_M_AFTERIMAGE_BUG_ZC, {88, 107}, 6, NULL, 0, 1, 1}, /* A16: Cell counters automatically in the practice (round 3) */
    {"afterimage_bug_l1", 2, TRN_TX_N_AFTERIMAGE_BUG_L1, TRN_TX_S_AFTERIMAGE_BUG_L1, TRN_TX_M_AFTERIMAGE_BUG_L1, {88, 107}, 6, NULL, 0, 1}, /* A17 */
};
#define TRN_TECHS ((s32)(sizeof(kTrnTech) / sizeof(kTrnTech[0])))

/* The "cleared" mark of a technique: the field is here, the progress itself comes with T5 (the port's settings file,
   never the game's save: decision 8). Until then nothing is cleared (BT3_TRAINMENU_CLEARED: testing only). */
static s32 TrnCleared(s32 t) {
    static s32 mask = -1;
    if (mask < 0) {
        mask = getenv("BT3_TRAINMENU_CLEARED") != NULL ? atoi(getenv("BT3_TRAINMENU_CLEARED")) & 0x7FFFFFFF : 0;
    }
    return t < 31 && ((mask >> t) & 1);
}

/* ============================================================================================ state */
#define TRN_ROWS 8 /* list rows shown at once (a longer list scrolls) */

enum { TRN_CLOSED, TRN_FOLDERS_UP, TRN_LIST_UP };

static s32 sTrnOpen;                 /* TRN_ */
static s32 sTrnFolder;               /* cursor of the folder list */
static s32 sTrnCur[TRN_FOLDERS];     /* cursor of each folder's list (remembered) */
static s32 sTrnTop[TRN_FOLDERS];     /* first row shown */
static s32 sTrnChosen = -1;          /* the technique left for (table row), -1 none */
static s32 sTrnBattle = -1;          /* the fight was set up for this technique (until the menus start again) */
static s32 sTrnPage;                 /* "page mode" asked for that fight (part B1) */
static s32 sTrnBack;                 /* back from a technique's fight: open the list again */
static s32 sTrnPortLine;             /* the message window shows our line */
static s32 sTrnTrace = -1;
static s32 sTrnEmpty = -2;           /* (testing) folder shown empty */
static s32 sTrnInputSeen;            /* (testing trace) the movie took input once on this screen */
static s32 sTrnHeldBack;           /* (part 226) the buttons held when the list came back are ignored until let go */

static s32 TrnTrace(void) {
    if (sTrnTrace < 0) {
        sTrnTrace = getenv("BT3_TRACE_TRAINMENU") != NULL;
    }
    return sTrnTrace;
}

/* The techniques of folder f, in table order: their rows in `out` (may be NULL); returns how many. */
static s32 TrnList(s32 f, s32 *out, s32 max) {
    s32 n = 0;
    s32 t;

    if (sTrnEmpty == -2) {
        sTrnEmpty = getenv("BT3_TRAINMENU_EMPTY") != NULL ? atoi(getenv("BT3_TRAINMENU_EMPTY")) : -1;
    }
    if (f == sTrnEmpty) {
        return 0;
    }
    for (t = 0; t < TRN_TECHS; t++) {
        if (kTrnTech[t].folder == f) {
            if (out != NULL && n < max) {
                out[n] = t;
            }
            n++;
        }
    }
    return n;
}

static s32 TrnCurTech(void) {
    s32 rows[64];
    s32 n = TrnList(sTrnFolder, rows, 64);
    s32 c = sTrnCur[sTrnFolder];

    return n > 0 && c >= 0 && c < n && c < 64 ? rows[c] : -1;
}

static void TrnKeepVisible(s32 f) {
    if (sTrnCur[f] < sTrnTop[f]) {
        sTrnTop[f] = sTrnCur[f];
    } else if (sTrnCur[f] >= sTrnTop[f] + TRN_ROWS) {
        sTrnTop[f] = sTrnCur[f] - TRN_ROWS + 1;
    }
    if (sTrnTop[f] < 0) {
        sTrnTop[f] = 0;
    }
}

static void TrnSayNow(void) { /* the screen reader: what the cursor is on */
    if (sTrnOpen == TRN_FOLDERS_UP) {
        PortA11y_Say(TrnT(TRN_TX_FOLDER0 + sTrnFolder), 1);
    } else if (sTrnOpen == TRN_LIST_UP) {
        s32 t = TrnCurTech();
        PortA11y_Say(t >= 0 ? TrnT(kTrnTech[t].name) : TrnT(TRN_TX_EMPTY), 1);
    }
}

/* The game's guide stops talking while the window is up (its lines are not ours). */
static void TrnHush(void) {
    if (gTrain->voiceLine >= 0) {
        Voice_StopWithLip();
        gTrain->voiceLine = -1;
    }
}

/* ============================================================================================ the screen's hooks */
/* Train_Update, its first call (the screen was just built, the top menu set up). */
void PortTrn_Started(void) {
    s32 back = sTrnBack;

    sTrnBack = 0;
    sTrnChosen = -1;
    sTrnPortLine = 0;
    sTrnOpen = TRN_CLOSED;
    sTrnInputSeen = 0;
    if (TrnTrace()) { /* (testing: when, and the game heap's use: entering / leaving many times must not grow it) */
        extern unsigned gPortVBlanks;
        extern long Port_PadPlayPos(void);
        extern s32 Heap_GetUsedSize(void), Heap_GetFreeSize(void);
        extern void Port_HeapCheck(const char *where);
        Port_HeapCheck("training screen start");
        printf("bt3: trainmenu: training screen started (level %d, blank %u, pad frame %ld, heap used %d free %d)%c",
               (int)gTrain->level, gPortVBlanks, (Port_PadPlayPos() - 16) / 72, (int)Heap_GetUsedSize(),
               (int)Heap_GetFreeSize(), 10);
    }
    sTrnHeldBack = back; /* (part 226) back from a technique's fight: buttons still held from it are not the list's */
    if (back && gTrain->level == TRAIN_LV_TOP) {
        sTrnOpen = TRN_LIST_UP;
        if (TrnTrace()) {
            printf("bt3: trainmenu: back from the fight: folder %d, technique %d%c", (int)sTrnFolder, (int)TrnCurTech(), 10);
        }
    }
}

/* Train_Input, once the movie takes input and the screen is not being left. */
s32 PortTrn_Input(void) {
    Pad *pad = &gPad[0];

    if (!sTrnInputSeen && TrnTrace()) {
        extern unsigned gPortVBlanks; extern long Port_PadPlayPos(void);
        sTrnInputSeen = 1;
        printf("bt3: trainmenu: the screen takes input (level %d, blank %u, pad frame %ld)%c", (int)gTrain->level, gPortVBlanks, (Port_PadPlayPos() - 16) / 72, 10);
    }
    if (sTrnHeldBack) { /* (part 226, the user: what was pressed on the page or in the pause must not reach the list) */
        if (pad->gameHeld & (PADG_CROSS | PADG_TRIANGLE | PADG_START)) {
            return sTrnOpen != TRN_CLOSED;
        }
        sTrnHeldBack = 0;
    }
    if (sTrnOpen == TRN_CLOSED && gTrain->level == TRAIN_LV_TOP && !sTrnBack) {
        /* (part entren15, testing) BT3_TRAINMENU_PICK=<technique id>: the first time the screen takes input, that
           technique is chosen as Square, its folder and Cross would choose it (its fight, its page), so a test reaches a
           technique's page without stepping through the list. Unset (always for a player): nothing. */
        static s32 picked PORT_HOST;
        /* (part texto16) copied by the port (bt3_trainer.c Port_EnvCopy): a getenv pointer kept in this file's 32-bit
           pointers was cut on Linux (the environment lies above 4 GB there: the hook crashed in PortTrn_Input) */
        extern int Port_EnvCopy(const char *name, char *out, int size);
        char want[64];
        if (!picked && Port_EnvCopy("BT3_TRAINMENU_PICK", want, (int)sizeof(want)) && want[0] != 0) {
            s32 t, k, j;
            picked = 1;
            for (t = 0; t < TRN_TECHS; t++) {
                for (k = 0; kTrnTech[t].id[k] != 0 && kTrnTech[t].id[k] == want[k]; k++) {
                }
                if (kTrnTech[t].id[k] == 0 && want[k] == 0) {
                    s32 rows[64];
                    s32 n = TrnList(kTrnTech[t].folder, rows, 64);
                    sTrnFolder = kTrnTech[t].folder;
                    for (j = 0; j < n && j < 64; j++) {
                        if (rows[j] == t) {
                            sTrnCur[sTrnFolder] = j;
                        }
                    }
                    TrnKeepVisible(sTrnFolder);
                    sTrnOpen = TRN_LIST_UP;
                    sTrnChosen = t;
                    gTrain->result = 1;
                    gTrain->flags |= TRAIN_LEAVING;
                    Flash_GotoLabel(&gTrain->flash[0], "fl_cancel_1", 1);
                    printf("bt3: trainmenu: BT3_TRAINMENU_PICK=%s: technique %d chosen (folder %d, row %d)%c", want, (int)t,
                           (int)sTrnFolder, (int)sTrnCur[sTrnFolder], 10);
                    return 1;
                }
            }
            printf("bt3: trainmenu: BT3_TRAINMENU_PICK=%s: no such technique%c", want, 10);
        }
    }
    if (sTrnOpen == TRN_CLOSED) {
        if (gTrain->level != TRAIN_LV_TOP || !(pad->gamePressed & PADG_SQUARE)) {
            return 0;
        }
        sTrnOpen = TRN_FOLDERS_UP;
        TrnHush();
        Snd_PlaySe(1, 1);
        gTrain->idle = 0;
        if (TrnTrace()) {
            printf("bt3: trainmenu: opened (folder %d)%c", (int)sTrnFolder, 10);
        }
        PortA11y_Say(TrnT(TRN_TX_TITLE), 1);
        PortA11y_Say(TrnT(TRN_TX_FOLDER0 + sTrnFolder), 0);
        return 1;
    }
    TrnHush();
    gTrain->idle = 0;
    if (sTrnOpen == TRN_FOLDERS_UP) {
        if (Ps_Move(&sTrnFolder, TRN_FOLDERS)) {
            TrnSayNow();
        } else if (pad->gamePressed & PADG_CROSS) {
            sTrnOpen = TRN_LIST_UP;
            Snd_PlaySe(1, 1);
            if (TrnTrace()) {
                printf("bt3: trainmenu: folder %d entered (%d techniques, cursor %d)%c", (int)sTrnFolder,
                       (int)TrnList(sTrnFolder, NULL, 0), (int)sTrnCur[sTrnFolder], 10);
            }
            TrnSayNow();
        } else if (pad->gamePressed & PADG_TRIANGLE) {
            sTrnOpen = TRN_CLOSED;
            Snd_PlaySe(1, 2);
            Voice_PlayWithSubtitle(gTrain->subtitlesA, TRAIN_VOICE_BASE_A, gTrain->sel[0] + 2); /* (as the class menu's
                                                                                                   way back says it) */
            gTrain->voiceLine = gTrain->sel[0] + 2;
            if (TrnTrace()) {
                printf("bt3: trainmenu: closed%c", 10);
            }
        }
        return 1;
    }
    /* TRN_LIST_UP */
    {
        s32 n = TrnList(sTrnFolder, NULL, 0);
        s32 t;

        if (n > 0 && Ps_Move(&sTrnCur[sTrnFolder], n)) {
            TrnKeepVisible(sTrnFolder);
            TrnSayNow();
        } else if (pad->gamePressed & PADG_CROSS) {
            t = TrnCurTech();
            if (t < 0) {
                Snd_PlaySe(1, 7); /* (an empty folder: the game's "cannot") */
                return 1;
            }
            sTrnChosen = t;
            gTrain->result = 1;
            gTrain->flags |= TRAIN_LEAVING;
            Flash_GotoLabel(&gTrain->flash[0], "fl_cancel_1", 1); /* (the top menu's way out, as free practice leaves) */
            Snd_PlaySe(1, 1);
            if (TrnTrace()) {
                printf("bt3: trainmenu: technique %d (%s) chosen: to its fight%c", (int)t, kTrnTech[t].id, 10);
            }
        } else if (pad->gamePressed & PADG_TRIANGLE) {
            sTrnOpen = TRN_FOLDERS_UP;
            Snd_PlaySe(1, 2);
            if (TrnTrace()) {
                printf("bt3: trainmenu: back to the folders%c", 10);
            }
            TrnSayNow();
        }
    }
    return 1;
}

/* (part entren15) A long text with no '|' of its own (the owner's techniques' page texts, up to ~260 letters): wrapped
   into the message window's lines here, at most TRN_MSG_LINES; when it does not fit, it ends at the last full sentence
   that fits (the page shows all of it), or with "..." when not even the first one does. `d` holds the letters (no
   0xFEFF), n of them; returns the new count. */
#define TRN_MSG_LINES 3
#define TRN_MSG_MAX 400
extern s32 Font_GetWidth(u16 *str);
extern s32 MsgWin_PortLineRoom(s32 right);
extern void Font_PushStyle(void);
extern void Font_PopStyle(void);
extern void Font_SetScale(f32 scale);
extern void Font_SetScaleXY(f32 x, f32 y);
static s32 TrnWrapIn(u16 *d, s32 n, s32 room);
static s32 TrnWrap(u16 *d, s32 n) {
    s32 i;

    for (i = 0; i < n; i++) {
        if (d[i] == 10) {
            return n; /* (a text with its own lines: as it is) */
        }
    }
    /* (measured at the window's own size, 1: the style left by whatever was drawn before is not the window's; a text
       measured smaller ran out of the window on the right) */
    Font_PushStyle();
    Font_SetScale(1.0f);
    Font_SetScaleXY(1.0f, 1.0f);
    {   /* (before the window's first picture its line's x is not known yet, MsgWin_PortLineRoom then counts from 40: the
           room the window has at rest, its line at x 108, is the most a line gets) */
        s32 room = MsgWin_PortLineRoom(470);
        n = TrnWrapIn(d, n, room > 362 || room <= 0 ? 362 : room);
    }
    Font_PopStyle();
    return n;
}
static s32 TrnWrapIn(u16 *d, s32 n, s32 room) {
    static u16 line[TRN_MSG_MAX] PORT_HOST;
    s32 start = 0, lines = 1, i, lastSpace = -1, lastStop = -1;

    for (i = 0; i < n; i++) {
        s32 k;
        if (d[i] == ' ') {
            lastSpace = i;
        }
        for (k = start; k <= i; k++) {
            line[k - start] = d[k];
        }
        line[i - start + 1] = 0;
        if (Font_GetWidth(line) > room && lastSpace > start) {
            if (lines == TRN_MSG_LINES) { /* (too long: cut) */
                if (lastStop > 0) {
                    return lastStop + 1;
                }
                n = lastSpace;
                line[n - start] = 0;
                while (n > start && Font_GetWidth(line) > room - 12) {
                    n--;
                    line[n - start] = 0;
                }
                d[n++] = '.';
                d[n++] = '.';
                d[n++] = '.';
                return n;
            }
            d[lastSpace] = 10;
            start = lastSpace + 1;
            lines++;
            lastSpace = -1;
        }
        if ((d[i] == '.' || d[i] == ':' || d[i] == ';') && (i + 1 >= n || d[i + 1] == ' ')) {
            lastStop = d[i] == '.' ? i : lastStop; /* (only a full stop ends the window's text) */
        }
    }
    return n;
}

/* A line of ours in the message window ('|' a new line), as the Tag Team menu writes its own (port_ttmenu.c). */
static void TrnSay(const char *s) {
    static u16 buf[2][TRN_MSG_MAX] PORT_HOST; /* (part 230: the window's line in this PC's language: PORT_HOST, all three; part entren15: 400) */
    static s32 cur PORT_HOST;
    static const char *last PORT_HOST;
    s32 n = 1;
    s32 i;

    if (s != last) {
        cur = !cur;
        last = s;
        buf[cur][0] = 0xFEFF;
        n += PortTrn_Utf16(s, -1, buf[cur] + 1, TRN_MSG_MAX - 8); /* (part 227: a translation's accents) */
        for (i = 1; i < n; i++) {
            if (buf[cur][i] == '|') {
                buf[cur][i] = 10;
            }
        }
        n = 1 + TrnWrap(buf[cur] + 1, n - 1); /* (part entren15) */
        buf[cur][n] = 0;
    }
    MsgWin_PortDrawString(buf[cur]);
    sTrnPortLine = 1;
}

/* Train_Draw, the message window. */
s32 PortTrn_Msg(void) {
    const char *say = NULL;

    if (sTrnOpen == TRN_FOLDERS_UP) {
        say = TrnT(TRN_TX_SAY_FOLDER0 + sTrnFolder);
    } else if (sTrnOpen == TRN_LIST_UP) {
        s32 t = TrnCurTech();
        say = t >= 0 ? TrnT(kTrnTech[t].say) : TrnT(TRN_TX_SAY_EMPTY);
    }
    if (say != NULL) {
        TrnSay(say);
        return 1;
    }
    if (sTrnPortLine) { /* (the game's text again) */
        sTrnPortLine = 0;
        MsgWin_SetText(gTrain->msgText[0]);
    }
    return 0;
}

/* A line in the Menu font as the Tag Team options draw theirs: gold under the cursor (style 1), grey (4), cyan (3), else
   the menu's white; the plain kit text where the labels cannot be written. */
static void TrnLine(f32 x, f32 y, const char *s, f32 scale, f32 width, s32 style, s32 a) {
    u32 top, bottom, line;

    switch (style) {
    case 1:
        top = Ps_Rgba(0xFF, 0xEC, 0xB8, a);
        bottom = Ps_Rgba(0xFF, 0x94, 0x30, a);
        line = Ps_Rgba(0x5C, 0x24, 0x08, a);
        break;
    case 3:
        top = Ps_Rgba(0xD0, 0xFC, 0xFF, a);
        bottom = Ps_Rgba(0x70, 0xE0, 0xFF, a);
        line = Ps_Rgba(0x08, 0x28, 0x50, a);
        break;
    case 4:
        top = Ps_Rgba(0xB0, 0xB0, 0xBC, a);
        bottom = Ps_Rgba(0x84, 0x84, 0x96, a);
        line = Ps_Rgba(0x30, 0x30, 0x44, a);
        break;
    default:
        top = Ps_Rgba(0xFF, 0xFF, 0xFF, a);
        bottom = Ps_Rgba(0xE4, 0xD8, 0xFF, a);
        line = Ps_Rgba(0x40, 0x14, 0x64, a);
        break;
    }
    Ps_TextEx(x, y, (char *)s, scale, width, top, bottom, line);
}

static void TrnText(f32 x, f32 mid, const char *s, f32 k, f32 width, s32 style) {
    s32 kind = style == 1 ? 4 : 3;
    u32 tint = style == 4 ? 0x333333 : PS_PLAIN;

    if (Ps_LabelXY(x, mid, (char *)s, k, k, width, kind, tint, 0x80) < 0.0f) {
        TrnLine(x, Ps_TextTop(mid, 0.9f * k), s, 0.9f * k, width, style, 0x80);
    }
}

/* A button's picture and its word, from the left at x; returns where the next one starts. */
static f32 TrnPrompt(f32 x, f32 y, s32 kind, const char *word) {
    f32 size = 21.0f;
    f32 bw = Ps_ButtonW(kind, size);
    f32 w;

    Ps_Icon(Ps_ButtonPic(kind), x + bw * 0.5f, y, size, 0x80);
    w = Ps_Label(x + bw + 5.0f, y, (char *)word, 0.7f, 0.0f, 3, PS_PLAIN, 0x80);
    if (w < 0.0f) {
        TrnLine(x + bw + 5.0f, Ps_TextTop(y, 0.8f), word, 0.8f, 0.0f, 0, 0x80);
        w = Ps_TextWidth((char *)word, 0.8f);
    }
    return x + bw + 5.0f + w + 16.0f;
}

/* How wide TrnPrompt draws a button and its word (without drawing it), as Ps_Label measures a label. */
static f32 TrnPromptW(s32 kind, const char *word) {
    extern int PortTbo_TextId(const char *text, int kind);
    extern int PortTbo_TextInfo(int id, int what);
    extern int PortTbo_LabelCap(int kind);
    s32 id = PortTbo_TextId(word, 3);
    f32 w = id >= 0 ? (f32)PortTbo_TextInfo(id, 0) * (f32)PortTbo_LabelCap(3) * 0.7f / 1000.0f : Ps_TextWidth((char *)word, 0.8f);

    return Ps_ButtonW(kind, 21.0f) + 5.0f + w;
}

/* Train_Draw, at its end (after the screen's own page): the window, or the Square prompt on the top menu. */
void PortTrn_Overlay(void) {
    s32 i;

    Ps_PageIdentity();
    Ps_Align(0);
    if (sTrnOpen == TRN_CLOSED) {
        if (gTrain->level == TRAIN_LV_TOP && !(gTrain->flags & TRAIN_LEAVING) && (gTrain->flash[0].flags & MFLASH_PAD)) {
            /* (the message window's lower right, as Battle Settings' Square: its right end at 488, whatever the language) */
            TrnPrompt(488.0f - TrnPromptW(1, TrnT(TRN_TX_PROMPT)), 418.0f, 1, TrnT(TRN_TX_PROMPT));
        }
        return;
    }
    /* (part 223, the user: "podemos sacar el fondo oscuro ese con opacidad detrás del recuadro de advance techniques?":
       no dimming behind the window any more) */
    Ps_Panel(TBO_KIT_WINDOW, 64.0f, 44.0f, 448.0f, 322.0f, 0x80);
    if (sTrnOpen == TRN_FOLDERS_UP) {
        Ps_HeadingKind(84.0f, Ps_TextTop(68.0f, 1.2f), (char *)TrnT(TRN_TX_TITLE), 1.2f, 340.0f, 0x80, 5);
        {   /* (part 227: the row's height added up, no integer to float conversion: the compiler made the loop's
               counter an unsigned 64-bit one, whose conversion the game's code takes from a stub) */
            f32 y = 112.0f;
            for (i = 0; i < TRN_FOLDERS; i++, y += 30.0f) {
                TrnText(90.0f, y, TrnT(TRN_TX_FOLDER0 + i), 0.8f, 330.0f, i == sTrnFolder ? 1 : 0);
            }
        }
        {
            f32 x = TrnPrompt(90.0f, 300.0f, 0, TrnT(TRN_TX_ENTER));
            TrnPrompt(x, 300.0f, 2, TrnT(TRN_TX_CLOSE));
        }
        return;
    }
    /* TRN_LIST_UP: the folder's name as the heading, its techniques below */
    {
        s32 rows[64];
        s32 n = TrnList(sTrnFolder, rows, 64);
        s32 f = sTrnFolder;
        f32 y;

        Ps_HeadingKind(84.0f, Ps_TextTop(68.0f, 1.2f), (char *)TrnT(TRN_TX_FOLDER0 + f), 1.2f, 260.0f, 0x80, 5);
        if (n == 0) {
            TrnText(90.0f, 112.0f, TrnT(TRN_TX_EMPTY), 0.7f, 330.0f, 4);
        }
        if (n > 0) { /* (part entren15) where the cursor is, "3 / 17", at the heading's right */
            char count[16];
            s32 c = 0, v, d;
            for (v = sTrnCur[f] + 1, d = 100; d > 0; d /= 10) {
                if (v >= d || d == 1 || c > 0) {
                    count[c++] = (char)('0' + v / d % 10);
                }
            }
            count[c++] = ' ';
            count[c++] = '/';
            count[c++] = ' ';
            for (v = n, d = 100; d > 0; d /= 10) {
                if (v >= d || d == 1 || count[c - 1] != ' ') {
                    count[c++] = (char)('0' + v / d % 10);
                }
            }
            count[c] = 0;
            Ps_Align(2);
            TrnText(426.0f, 70.0f, count, 0.7f, 0.0f, 3);
            Ps_Align(0);
        }
        TrnKeepVisible(f);
        y = 104.0f - 24.0f; /* (part 227: added up, as the folders' rows above) */
        for (i = 0; i < TRN_ROWS && sTrnTop[f] + i < n && sTrnTop[f] + i < 64; i++) {
            s32 k = sTrnTop[f] + i;
            s32 t = rows[k];

            y += 24.0f;
            /* (part entren15: the owner's long titles get the row's whole width when no "cleared" mark is beside them) */
            TrnText(90.0f, y, TrnT(kTrnTech[t].name), 0.7f, TrnCleared(t) ? 240.0f : 330.0f, k == sTrnCur[f] ? 1 : 0);
            if (TrnCleared(t)) {
                Ps_Align(2);
                TrnText(426.0f, y, TrnT(TRN_TX_CLEARED), 0.6f, 90.0f, 3);
                Ps_Align(0);
            }
        }
        if (sTrnTop[f] > 0) { /* (more rows above / below) */
            Ps_Align(1);
            TrnText(256.0f, 90.0f, "^", 0.6f, 0.0f, 1);
            Ps_Align(0);
        }
        if (sTrnTop[f] + TRN_ROWS < n) {
            Ps_Align(1);
            TrnText(256.0f, 104.0f + (f32)TRN_ROWS * 24.0f - 8.0f, "v", 0.6f, 0.0f, 1);
            Ps_Align(0);
        }
        {
            f32 x = 90.0f;
            if (n > 0) {
                x = TrnPrompt(x, 310.0f, 0, TrnT(TRN_TX_START));
            }
            TrnPrompt(x, 310.0f, 2, TrnT(TRN_TX_BACK));
        }
    }
}

/* Train_Leave: a technique was chosen: its battle mode 6 fight, set up as Train_Leave sets up a lesson's. */
s32 PortTrn_Leave(void) {
    const TrnTech *tech;
    u16 items[8];
    s32 bgm;
    s32 i;

    if (sTrnChosen < 0 || sTrnChosen >= TRN_TECHS || gTrain->result != 1) {
        sTrnChosen = -1;
        return 0;
    }
    tech = &kTrnTech[sTrnChosen];
    {   /* (part entren15, the owner's decision: "el menu de entrenamiento debe forzar durante el entrenamiento la
           configuración") from here to the end of the technique's fight the clips' settings are read, not the player's
           (port/src/plat_settings.c kTrainForce); nothing is stored */
        extern void Port_SettingsTrainingForce(int on);
        Port_SettingsTrainingForce(1);
    }
    memset(items, 0, sizeof(items));
    bgm = gTrain->tbl.lessons[0].bgm; /* (the music of the first lesson's battle: the training's own) */
    Battle_ClearWork();
    if (tech->recorder) {
        /* (part entren15) a clip of the clip recorder (mode_trainer15.cmd: BT3_MATCH's versus fight, src/battle/view_b_c.c
           Demo_PortSetupMatch) plays in the fight it was recorded in: screen 1, battle mode 0, music 8, announcer 4. In
           free practice (mode 6) three of the owner's 40 clips do not repeat (measured: Supreme Kai's start places differ
           at the first tick; two of Rocky Area's leave the clip later); with these values all 40 repeat every tick. The
           training rules are the clip's own (Bt3Trainer_Rule), as when it was recorded. */
        BattleSetup_SetRule(1, 0, 8, 0, 4, tech->stage, 0);
    } else {
        BattleSetup_SetRule(0, 6, bgm, 0, 1, tech->stage, 0); /* battle mode 6 (free practice), no time limit */
    }
    {   /* (part texto16, the owner: "entro a cualquier entrenamiento y en lugar de mostrarme la pantalla de entrenamiento me
           pone una pelea con los personajes del entrenamiento") The characters a side may turn into (tested before a
           transformation or a fusion) came from the player's save: a save with more characters unlocked (F1 > Cheats >
           Unlock everything, or the game played further) made another fight than the clips', so its key differed
           ("scenario REFUSED") and the fight ran without the page. Every technique's fight now has the same ones, a new
           save's (what the 40 clips were checked and keyed with: measured, the key of a new save is the clips'), whatever
           this player's save says. The save is not touched. */
        static const u64 kTrnNewSaveBits[8] = {0xFFBFFFBFFEFFF87Full, 0xFEFFBFFDFFFFE61Full, 0x1DFFFFull, 0, 0, 0, 0, 0};
        u64 bits[8];
        s32 b;
        for (b = 0; b < 8; b++) {
            bits[b] = kTrnNewSaveBits[b];
        }
        BattleSetup_SetSide(0, 0, 0, 1, 1, 1, 0, bits); /* side 0: pad 0 */
        BattleSetup_SetSide(1, 2, 1, 1, 1, 1, 0, bits); /* side 1: the CPU */
    }
    for (i = 0; i < 2; i++) {
        BattleSetup_SetMember(i, 0, tech->chara[i], 0, 0, -1, 100.0f, items); /* (CPU level -1 = off: the dummy stands) */
    }
    {   /* Always a 1 vs 1, whatever the Tag Team settings say: the fight is the match setup's (bt3_match.c, as the Tag Team
           menu's fights are) with slot 0 = pad 0, slot 1 = the CPU and no partner slots, so the settings' partners
           (tagteam_pN_char2) are not added (BattleSetup_Finish) and the T1 validator sees a 1 vs 1; the same fight for
           every player (part T2's clips are keyed on the fight's set-up). Cleared again after the fight. */
        extern void Bt3Match_SetRuntime(const int *ctrl, const int *chara, const int *costume, int level);
        static const int ctrl[6] = {0, 9, -1, -1, -1, -1}; /* (pad number, 9 the CPU, -1 none) */
        static const int none[6] = {-1, -1, -1, -1, -1, -1}; /* (the leaders are the setup's members 0) */
        static const int costume[6] = {0, 0, 0, 0, 0, 0};
        Bt3Match_SetRuntime(ctrl, none, costume, 0);
    }
    BattleSetup_Finish();
    {   /* (part texto16) the two per-side options (fighter + 0x49C / + 0x4B8) BattleSetup_Finish took from the player's save
           (SaveData.unk1694 / unk1698, BattleSetup_DefaultOptions): a new save's 0, as the clips were keyed with, whatever
           this player's save says (they too are in the fight's key). The "taken from the save" mark stays as it was. */
        extern void *Battle_GetSetup(void);
        s32 *opt = (s32 *)((u8 *)Battle_GetSetup() + 0x2C); /* BattleSetup.option: isSet, optA[2], optB[2] */
        opt[1] = opt[2] = opt[3] = opt[4] = 0;
    }
    sTrnBattle = sTrnChosen;
    sTrnChosen = -1;
    Bt3Trainer_Select(tech->validator);
    /* (part 222, B2) the technique's page: its clip (built into the program, by the technique's id) in WATCH on the page;
       a technique without a clip yet: the fight of part 217 as it was (no page) */
    sTrnPage = Bt3Trainer_MenuScenario(tech->id);
    Bt3Trainer_MenuCue(tech->cue); /* (part entren15: the timed dodges' cue, from the clip's own presses) */
    {
        extern void Bt3Trainer_MenuTry(int mode);
        Bt3Trainer_MenuTry(tech->tryMode); /* (part entren15, round 3) */
    }
    if (TrnTrace()) {
        printf("bt3: trainmenu: fight set up: technique %s, mode 6, chara %d vs %d, stage %d, bgm %d, validator %s, page %d%c", tech->id,
               (int)tech->chara[0], (int)tech->chara[1], (int)tech->stage, (int)bgm, tech->validator != NULL ? tech->validator : "none", (int)sTrnPage, 10);
    }
    return 1;
}

/* Progress_Main, after the game chose the first screen from how the battle ended. */
void PortTrn_AfterBattle(void) {
    if (sTrnBattle < 0) {
        return;
    }
    sTrnBattle = -1;
    sTrnPage = 0;
    Bt3Trainer_Select(NULL); /* (the validator back to BT3_TRAINER: unset = off) */
    Bt3Trainer_MenuScenario(NULL); /* (part 222: the technique's clip and page off) */
    Bt3Trainer_MenuCue(0);         /* (part entren15) */
    {
        extern void Bt3Trainer_MenuTry(int mode);
        Bt3Trainer_MenuTry(0);
    }
    {   /* (part entren15) the player's own settings again */
        extern void Port_SettingsTrainingForce(int on);
        extern int Port_Setting(const char *name, int def);
        Port_SettingsTrainingForce(0);
        if (TrnTrace()) {
            printf("bt3: trainmenu: settings back to the player's: revive %d fusion %d fusion_time %d fusion_buffs %d lone_buffs %d "
                   "assist_cpu %d tt_time %d tech_zcounter2 %d tech_bombardment %d clash_square %d clash_square_x %d fx_off %d "
                   "late_input %d (-1 = not in the file)%c",
                   Port_Setting("revive", -1), Port_Setting("fusion", -1), Port_Setting("fusion_time", -1),
                   Port_Setting("fusion_buffs", -1), Port_Setting("lone_buffs", -1), Port_Setting("assist_cpu", -1),
                   Port_Setting("tt_time", -1), Port_Setting("tech_zcounter2", -1), Port_Setting("tech_bombardment", -1),
                   Port_Setting("clash_square", -1), Port_Setting("clash_square_x", -1), Port_Setting("fx_off", -1),
                   Port_Setting("late_input", -1), 10);
        }
    }
    {
        extern void Bt3Match_ClearRuntime(void);
        Bt3Match_ClearRuntime(); /* (the fight's 1 vs 1 match setup, PortTrn_Leave) */
    }
    if (gProgress->mode == 45) { /* the pause's "character select": the training screen instead, on the list */
        gProgress->mode = 44;
    }
    sTrnBack = gProgress->mode == 44;
    if (TrnTrace()) {
        printf("bt3: trainmenu: the technique's fight is over: to mode %d%s%c", (int)gProgress->mode,
               sTrnBack ? " (the list again)" : "", 10);
    }
}

s32 PortTrn_BattleTechnique(const char **id, s32 *page, const char **validator) {
    if (sTrnBattle < 0 || sTrnBattle >= TRN_TECHS) {
        return -1;
    }
    if (id != NULL) {
        *id = kTrnTech[sTrnBattle].id;
    }
    if (page != NULL) {
        *page = sTrnPage;
    }
    if (validator != NULL) {
        *validator = kTrnTech[sTrnBattle].validator;
    }
    return sTrnBattle;
}

/* (part 223) A line of the page / practice by its key ("page_try", "page_back", "success"), in the menus' language. */
const char *PortTrn_Text(const char *key) {
    s32 t, k;
    for (t = 0; key != NULL && t < TRN_TX_COUNT; t++) {
        const char *a = kTrnText[t].key;
        for (k = 0; a[k] != 0 && a[k] == key[k]; k++) {
        }
        if (a[k] == 0 && key[k] == 0) {
            return TrnT(t);
        }
    }
    return "";
}

/* (part 223) The practice's pause entry "Return to Training Menu" (src/battle/hud_0_b.c, text 0x6FFD), as the game's
   strings are: a 0xFEFF mark, then the letters. */
u16 *PortTrn_PauseText(void) {
    static u16 buf[48] PORT_HOST; /* (part 230) */
    const char *s = TrnT(TRN_TX_PAUSE_BACK);
    buf[0] = 0xFEFF;
    PortTrn_Utf16(s, -1, buf + 1, 47); /* (part 227: a translation's accents) */
    return buf;
}

/* (part vermas102) The practice's pause entry "Watch Again" (src/battle/hud_0_b.c, text 0x6FFC: back to the technique's
   page), the same way. */
u16 *PortTrn_WatchText(void) {
    static u16 buf[48] PORT_HOST;
    const char *s = TrnT(TRN_TX_PAUSE_WATCH);
    buf[0] = 0xFEFF;
    PortTrn_Utf16(s, -1, buf + 1, 47);
    return buf;
}

/* (part 220, the technique's page, src/battle/port_trainpage.c) The texts of the technique with internal id `id`, in
   language `lang` (0 English, 1 Spanish: its column, or the English line while it is empty): its name, its short text
   ('|' = a new line) and its note "with New mechanics". Returns its table row, -1 when there is no such technique. Reads
   the tables only: nothing is written (it is called while a fight is drawn). */
s32 PortTrn_TechTexts(const char *id, s32 lang, const char **name, const char **say, const char **nm) {
    s32 t, k;
    const s32 *ids;

    for (t = 0; id != NULL && t < TRN_TECHS; t++) {
        const char *a = kTrnTech[t].id;
        for (k = 0; a[k] != 0 && a[k] == id[k]; k++) {
        }
        if (a[k] == 0 && id[k] == 0) {
            s32 want[3];
            const char **out[3];
            want[0] = kTrnTech[t].name;
            want[1] = kTrnTech[t].say;
            want[2] = kTrnTech[t].nm;
            out[0] = name;
            out[1] = say;
            out[2] = nm;
            ids = want;
            for (k = 0; k < 3; k++) {
                if (out[k] != NULL) {
                    *out[k] = TrnT(ids[k]); /* (part 227: the translation catalog; `lang` is no longer read) */
                }
            }
            return t;
        }
    }
    return -1;
}
#endif
