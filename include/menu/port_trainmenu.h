#ifndef MENU_PORT_TRAINMENU_H
#define MENU_PORT_TRAINMENU_H
#ifdef PORT
/*
 * PC only, part 217 (training menu T3, TRAINING_MENU_RECON.md "T3 / parte 217"): the "Advanced techniques" window of
 * Ultimate Training (menu/port_trainmenu.c). Square on the training screen's top menu opens it: three folders (Basic,
 * Intermediate, Advanced: only a way to sort the list), each a list of techniques; choosing one sets up a battle mode 6
 * fight with that technique's characters and stage, and the game comes back to the list after it.
 */

/* ---- the training screen's hooks (src/menu/menu_h_d.c) ---- */
void PortTrn_Started(void);   /* Train_Update, its first call: back from a technique's fight -> the list again */
s32 PortTrn_Input(void);      /* Train_Input, once the movie takes input: non-zero = the window took the frame */
s32 PortTrn_Msg(void);        /* Train_Draw: non-zero = the message window shows our line (not the game's) */
void PortTrn_Overlay(void);   /* Train_Draw, at its end: the window, or the Square prompt */
s32 PortTrn_Leave(void);      /* Train_Leave: non-zero = a technique's fight was set up (not a lesson's) */

/* ---- Progress_Main (src/menu/menu_a_b.c), the menus starting after a battle ---- */
void PortTrn_AfterBattle(void);

/* ---- for the fight (parts B0-B3): the technique the fight was set up for. Returns its row in the technique table
   (-1: this fight is not a technique's); `id` its internal id, `page` 1 = "page mode" asked (the technique's screen,
   part B1), `validator` the T1 validator id. Set before the fight, cleared when the menus start again. ---- */
s32 PortTrn_BattleTechnique(const char **id, s32 *page, const char **validator);

/* ---- (part 220, the technique's page) the texts of technique `id` (its internal id) in language `lang` (0 English,
   1 Spanish): name, short text ('|' = new line), note "with New mechanics"; its row, -1 none. Reads only. ---- */
s32 PortTrn_TechTexts(const char *id, s32 lang, const char **name, const char **say, const char **nm);
#endif
#endif
