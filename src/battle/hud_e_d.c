#include "common.h"
#include "battle/hud_e.h"
#include "battle/battle.h"
#include "battle/battle_setup.h"
#include "sys/pad.h"
#include "sys/pad_watch.h"
#include "sys/adx.h"
#include "sys/snd.h"

/*
 * Pause request, 0x22F998-0x22FC40. Not part of the HUD: it remembers how many pads may pause the battle (2 in
 * split screen, else 1) and which pad did. BtlPause_CheckOpen / BtlPause_CheckStart are transition conditions of
 * the battle sequence tables (gBtlSeqTbl*); they read the pads' game button words directly.
 */

#define BTL_PAUSE_START 0x1000 /* START in Pad.gamePressed */

extern BtlPause gBtlPause;

/* Returns the work. */
BtlPause *BtlPause_GetWork(void) {
    return &gBtlPause;
}

#ifdef PORT
/* (parts 122 / 123) The pause and result menus of a Tag Team fight (the match setup, bt3_match.c; nothing changes
   without one). The menus are the game's own, one per side: `work->pad` is a side's port (0 / 1), which chooses the
   menu's title row ("1P PAUSE" / "2P PAUSE": rows 0 / 1 of the battle menus' sprite sheet, a picture: the disc has no
   3P / 4P row) and its texts.
   - Pause (part 123: per player): START of any human opens it; the menu is that player's fighter's SIDE's (its title:
     team A's fighters 0 / 2 "1P PAUSE", team B's 1 / 3 "2P PAUSE"), it is driven by that player's buttons ONLY, and its
     skill list is that player's fighter's (hud_0.c PauseMenu_PortSkillObj). sPortPauseBy: the pad that opened it when
     that pad is not its side's own port (players 3 / 4, or player 2 on team A), -1 otherwise (the game's own case).
   - Result menu (part 123: per team): the game gives it to a side (the winner's; btl_seq.c BtlSeq_SetResultPad: the
     human side when the winner is a CPU); every human of that side's team drives it, the side's port and the pads of
     its fighters: their buttons are joined (whoever presses first moves it; two presses in one frame count as one,
     the game's own menu reads one word). Its Yes / No questions are the same menu engine: the same team.
   Game state like the rest of the pause work. */
static s32 sPortPauseBy = -1;
extern s32 gPauseMenuWhich; /* hud_0.c: 0 the pause menu, 1 the result menu */

/* The side of the fighter pad `pad` plays (its slot in the match setup), -1 when it plays none. */
static s32 BtlPause_PortSideOf(s32 pad) {
    extern int Bt3Match_Active(void), Bt3Match_Pad(int f), Bt3TagTeam_Side(int f);
    s32 f;

    if (!Bt3Match_Active()) {
        return -1;
    }
    for (f = 0; f < 6; f++) { /* (part 145: a human fighter 4 too; Bt3Match_Pad is -1 for a CPU) */
        if (Bt3Match_Pad(f) == pad) {
            return Bt3TagTeam_Side(f); /* (part 160: the side table) */
        }
    }
    return -1;
}

/* START of a human that is not its side's own port (players 3 / 4, player 2 on team A): that pad, or -1 (then the
   game's own check: pads 0 / 1 on their own sides). */
static s32 BtlPause_PortStart(void) {
    s32 i;

    for (i = 0; i < PORT_PAD_COUNT; i++) {
        if ((PAD_AT(i)->gamePressed & BTL_PAUSE_START) && BtlPause_PortSideOf(i) >= 0 && BtlPause_PortSideOf(i) != i) {
            extern int printf(const char *, ...);
            printf("bt3: pause: START of player %d (pad %d): the menu of its side %d (\"%dP PAUSE\"), its buttons only%c", (int)i + 1,
                   (int)i, (int)BtlPause_PortSideOf(i), (int)BtlPause_PortSideOf(i) + 1, 10);
            return i;
        }
    }
    return -1;
}

/* The pad whose fighter's skill list the pause menu of port `pad` shows: the player who opened it. */
s32 BtlPause_PortMenuOwner(s32 pad) {
    return gPauseMenuWhich == 0 && sPortPauseBy >= 0 ? sPortPauseBy : pad;
}

/* The button word (pressed, or repeat with `repeat`) the menu of port `pad` reads (hud_0_b.c, hud_0.c). */
u32 BtlPause_PortMenuWord(s32 pad, s32 repeat) {
    extern int Bt3Match_Active(void);
    u32 w;
    s32 k;

    if (pad < 0 || pad >= PAD_COUNT) {
        return 0;
    }
    w = repeat ? gPad[pad].gameRepeat : gPad[pad].gamePressed;
    if (!Bt3Match_Active()) {
        return w;
    }
    if (gPauseMenuWhich == 0) {
        if (sPortPauseBy >= 0) { /* (the player who opened it, only) */
            w = repeat ? PAD_AT(sPortPauseBy)->gameRepeat : PAD_AT(sPortPauseBy)->gamePressed;
        }
        return w;
    }
    {   /* (part 125) the free-for-all: the winner's own pad only; a COM winner or none: the game's port */
        extern int Bt3TagTeam_Ffa(void), Bt3TagTeam_FfaWinner(void), Bt3Match_Pad(int f);
        if (Bt3TagTeam_Ffa()) {
            s32 wp = Bt3TagTeam_FfaWinner() >= 0 ? Bt3Match_Pad(Bt3TagTeam_FfaWinner()) : -1;
            if (wp >= 0) {
                return repeat ? PAD_AT(wp)->gameRepeat : PAD_AT(wp)->gamePressed;
            }
            return w;
        }
    }
    for (k = 0; k < PORT_PAD_COUNT; k++) { /* (the result menu: the side's team) */
        if (k != pad && BtlPause_PortSideOf(k) == pad) {
            w |= repeat ? PAD_AT(k)->gameRepeat : PAD_AT(k)->gamePressed;
        }
    }
    return w;
}
#endif

/* Round reset: pad 0 owns the pause. */
void BtlPause_Reset(void) {
    BtlPause_GetWork()->pad = 0;
#ifdef PORT
    sPortPauseBy = -1;
#endif
}

/* Battle start: sets the number of pads that may pause. */
void BtlPause_Init(s32 padCount) {
    BtlPause_GetWork()->padCount = padCount;
    BtlPause_Reset();
}

/* Battle end: nothing. */
void BtlPause_Term(void) {
}

/* Sequence condition "open the pause menu": 1 when one of the pads pressed START (that pad becomes the owner).
   Otherwise, outside mode 7, a pad that was pulled out (PadWatch_GetMissing) becomes the owner and the battle is
   paused at once (BATTLE_FLAG_PAUSE | BATTLE_FLAG_PAUSE_MENU, the streams and sound group 4 are paused), but 0 is
   returned. In mode 7 the pad watch is not asked; pad 0's START counts once more (the owner is not
   changed). */
s32 BtlPause_CheckOpen(void) {
    BtlPause *work = BtlPause_GetWork();
    s32 port;
    s32 i;

#ifdef PORT
    {   /* (part 220) a training technique's page (a scenario drawn small in its box, port/src/bt3_trainer.c): the pause
           does not open on it, neither by START nor by a pad pulled out (decided before the fight: deterministic).
           (part 222, B2: the page's own buttons, Cross / Triangle, are read before the game sees the pads, which are
           idle for the game while the page is on: port/src/bt3_trainer.c PortTrainer_PadGate. In TRY the pause is the
           game's.) */
        extern int Bt3Trainer_PageOn(void);
        if (Bt3Trainer_PageOn()) {
            return 0;
        }
    }
    {   /* (part entren15, round 3, the owner: "si pongo pausa en medio de la transición cuando se repite el bucle, el menu
           queda desvanecido") in a training technique's practice the pause does not open while the screen's cross-fade
           of the loop's restart is drawn (~1 s, stg_b.c ScrXfade_PortActive): it is frozen with the pause and its old
           frame was drawn over the menu. START is taken again once the fade has ended. */
        extern int Bt3Trainer_TryPause(void);
        extern s32 ScrXfade_PortActive(void);
        if (Bt3Trainer_TryPause() && ScrXfade_PortActive()) {
            return 0;
        }
    }
    if ((i = BtlPause_PortStart()) >= 0) { /* (parts 122 / 123: a human not on its side's own port: its side's menu) */
        work->pad = BtlPause_PortSideOf(i);
        sPortPauseBy = i;
        return 1;
    }
#endif
    for (i = 0; i < work->padCount; i++) {
        if (gPad[i].gamePressed & BTL_PAUSE_START) {
            work->pad = i;
#ifdef PORT
            sPortPauseBy = -1;
#endif
            return 1;
        }
    }
    if (Battle_GetMode() != 7) {
#ifdef PORT
        /* (online nothing stops the fight, btl_seq.c: a pad pulled out does not either) */
        extern int Port_NetActive(void);
        if (Port_NetActive()) {
            return 0;
        }
#endif
        if (PadWatch_GetMissing(&port)) {
            work->pad = port;
            Battle_GetWork()->flags |= BATTLE_FLAG_PAUSE | BATTLE_FLAG_PAUSE_MENU;
            Adx_PauseSeVoice();
            Snd_SetPause(4, 1);
            return 0;
        }
    } else if (gPad[0].gamePressed & BTL_PAUSE_START) {
        return 1;
    }
    return 0;
}

/* Sequence condition "START pressed": while a loaded replay plays only pad 0 counts, else any pad of the list. */
s32 BtlPause_CheckStart(void) {
    BtlPause *work = BtlPause_GetWork();
    s32 i;

    if (BattleReplay_IsActive() && BattleReplay_IsLoaded()) {
        if (gPad[0].gamePressed & BTL_PAUSE_START) {
            return 1;
        }
        return 0;
    }
    for (i = 0; i < work->padCount; i++) {
        if (gPad[i].gamePressed & BTL_PAUSE_START) {
            return 1;
        }
    }
#ifdef PORT
    if (BtlPause_PortStart() >= 0) { /* (part 122) */
        return 1;
    }
#endif
    return 0;
}

/* Returns the number of pads that may pause. */
s32 BtlPause_GetPadCount(void) {
    return BtlPause_GetWork()->padCount;
}

/* Sets the pad that owns the pause. */
void BtlPause_SetPad(s32 pad) {
    BtlPause_GetWork()->pad = pad;
}

/* The pad that drives the pause menu: the owner, or 0 while a loaded replay plays. */
s32 BtlPause_GetMenuPad(void) {
    BtlPause *work = BtlPause_GetWork();

    if (BattleReplay_IsActive() && BattleReplay_IsLoaded()) {
        return 0;
    }
    return work->pad;
}

/* The pad that owns the pause. */
s32 BtlPause_GetPad(void) {
    return BtlPause_GetWork()->pad;
}
