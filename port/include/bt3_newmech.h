/* "New mechanics" (Tag Team PC port, part 62): the PS2 Tag Team mod's own fight rules, reimplemented in C, behind ONE
 * option. Off = the game's original rules, exactly. See port/src/bt3_newmech.c for the design and the sources.
 *
 * Settings (bt3_settings.txt, the normal settings system): new_mechanics=1 (default) / 0. Environment override for one
 * run (tests): BT3_NEW_MECH=0 / 1. The value is taken ONCE per fight, when the roster is built (BtlChar_AllocAll), and
 * kept in the game state (PORT_STATE): the same on every machine of a match and through a rollback. Online, the host's
 * value is the match's (Bt3NewMech_SetHostValue, to be fed by the future Tag Team session setup); the local setting is
 * then ignored.
 *
 * Scope: Tag Team fights only (tagteam=1); 1v1 keeps the original rules (DECISIONS_PENDING part 62). */
#ifndef BT3_NEWMECH_H
#define BT3_NEWMECH_H

/* The numbers of each mechanic, in one place (a later menu can switch each one). Units: fight ticks (the fight
   runs 30 ticks a second at any display rate: one tick = 2 vertical blanks) and ki points (1 bar = 20000, 5 bars =
   kiMax 100000). */
#define BT3_NEWMECH_ZC_WINDOW_VANILLA 1     /* the original counter-Z window: 1 tick (33 ms) */
#define BT3_NEWMECH_ZC_WINDOW_HUMAN   2     /* mechanic 1: doubled for a player (2 ticks, 67 ms) */
#define BT3_NEWMECH_ZC_WINDOW_CPU     1     /* the CPU keeps the original window (as the ISO: W_CPU = 1) */
#define BT3_NEWMECH_VANISH_KI         20000 /* mechanic 3: a Circle vanish needs (and the game charges) 1 bar */
#define BT3_NEWMECH_ZC_KI_GAIN        20000 /* mechanic 4: each counter Z gives 1 bar */
#define BT3_NEWMECH_GROUND_THROW_MIN  1     /* mechanic 5 (part 64): ground throws taken in the combo that let the landing
                                               be got up from with Circle although the combo has fewer than 10 hits
                                               (the ISO's GTMIN = 1; 0 = off) */

typedef struct Bt3NewMech {
    int on;           /* the option for this fight (0: everything below is the original rule) */
    int zcWindowHuman; /* mechanic 1: counter-Z window of a player, ticks */
    int zcWindowCpu;  /* mechanic 1: the CPU's, ticks */
    int warZCounter;  /* mechanic 2: Up + Square answers a vanish war's blow with a real counter Z */
    int vanishNeedsKi; /* mechanic 3: no Circle dodge of a war / Dragon Homing blow without vanishKi */
    int vanishKi;     /* mechanic 3: the ki that dodge needs */
    int zcKiGain;     /* mechanic 4: ki given by each counter Z (0 none) */
    int groundThrowClear; /* mechanic 5: a ground throw (Up + Triangle on a downed fighter) clears its victim's
                             "no recovery" flag 0x1D left by the knock-down before (the ISO's patch 192) */
    int groundThrowMin;   /* mechanic 5: see BT3_NEWMECH_GROUND_THROW_MIN (the ISO's patch 190), 0 = original */
    int vertNoStun;       /* mechanic 6 (part 78): R1 / R2 right after a hit reaction start the vertical move at once
                             (no "quick start" wind-up of fighter +0xFF0, btl_act_d.c) */
    int freshAfterFreeze; /* mechanic 7 (part 107, the dodge timing, ROADMAP_MASTER D.10): on the first tick a fighter is
                             no longer frozen its pad is read again (btl_char_mgr.c BtlChar_BeginFrame), instead of the
                             stale record of the freeze's first tick: the "-1" Circle dodges become "0" (hold Circle
                             through the freeze) */
} Bt3NewMech;

void Bt3NewMech_BeginFight(void);           /* takes the option for the fight that starts */
void Bt3NewMech_SetHostValue(int value);    /* online: the host's option (-1: none, use the local setting) */
const Bt3NewMech *Bt3NewMech_Get(void);     /* the fight's rules (never NULL) */
int Bt3NewMech_On(void);                    /* Bt3NewMech_Get()->on */
int Bt3NewMech_ZcWindow(void *chr);         /* counter-Z window of that fighter, ticks */
int Bt3NewMech_Trace(void);                 /* BT3_TRACE_NEWMECH=1 (testing) */
int Bt3NewMech_FreshAfterFreeze(void);      /* mechanic 7 (part 107) */
int Bt3NewMech_VertWindUp(int countdown);   /* mechanic 6: whether a vertical move takes the post-hit wind-up, given
                                               the fighter's +0xFF0 countdown (the original: countdown > 0) */
int Bt3NewMech_ArmorCut(void *def, void *atk); /* mechanic 8 (part 292b): armour levels the attacker ignores of that victim's own ARMOR
                                               bit (0 or 1: 1 for an attacker of the DP table; 0 when off) */
int Bt3NewMech_KiShield(void *victim);      /* mechanics 9 / 10 (part 292): 1 when that fighter, in the ki-exhausted
                                               state (flag 0xBE), must lose no ki to an opponent (0 when off) */
int Bt3NewMech_GiantBlastNoFlinch(void *victim, int kind); /* mechanic 11 (part 292): 1 when an uncharged ki blast of
                                               that kind must not move that giant victim (0 when off) */

/* Part 94, the ally revive (its OWN option, not under "New mechanics": ROADMAP_NEXT §1 "its own way to switch it off").
   Settings: revive=1 (default) / 0; BT3_REVIVE=0 / 1 overrides it for one run (tests). Taken once per fight with the
   rest (Bt3NewMech_BeginFight), game state. Tag Team fights only; online always off until the lobby has the rule
   (TAGTEAM_ONLINE_LOBBY_DESIGN.md §4.3). The rule itself: src/battle/btl_char_action.c "Part 94". The numbers: */
#define BT3_REVIVE_COST        400000 /* blast stock spent by the reviver: 4 skill points (the ISO's patch 189) */
#define BT3_REVIVE_GRANT_BLAST 200000 /* the revived fighter's blast stock: 2 skill points (capped at its maximum) */
#define BT3_REVIVE_GRANT_KI    60000  /* the revived fighter's ki: 3 bars (capped at its maximum) */
#define BT3_REVIVE_HEALTH_DIV  2      /* the revived fighter's health: its maximum (the fight's initial health) / 2 */
#define BT3_REVIVE_TP_FRAMES   8      /* the teleport: hidden for these frames, then beside the body (the assist's kit) */
#define BT3_REVIVE_GAP         20     /* units between the body's and the reviver's radius at the arrival */
#define BT3_REVIVE_CPU_DELAY   30     /* a CPU revives once it could in this many decision frames (counted since its
                                         teammate lies down; reset when it lacks the points) */
#define BT3_REVIVE_MSG_FRAMES  60     /* a refused press: its reason shown this many frames in the player's quadrant */
int Bt3NewMech_ReviveOn(void);              /* the revive option for this fight */
/* Part 108, the user's "Battle settings -> Fusion" (ROADMAP_MASTER phase C 5): fusion_time = 30 (default) / 60 / 0
   (no limit: fused until the fight ends), fusion_buffs = 1 (default) / 0; BT3_FUSION_TIME / BT3_FUSION_BUFFS for one
   run. Taken once per fight with the rest; off online with the fusion itself. */
int Bt3NewMech_FusionFrames(void);          /* fused time in fight frames for this fight, 0 = no limit */
void Bt3NewMech_FusionRefresh(void);       /* (part 112) take the fusion settings again (a fusion was accepted) */
int Bt3NewMech_FusionBuffs(void);           /* 1: the fused fighter's ranks, armour and fast ki; 0: none */

/* Part 95, the teammate fusion (its own option: fusion=1 default ON, BT3_FUSION=0/1 for one run; Tag Team only; off
   online). The rule: src/battle/btl_char_action.c "Part 95". The numbers (ranks: the game's level curves, each added
   to the fighter's own level and clamped to -20..80 as the lone fighter's buffs, bt3_tagteam.c): */
#define BT3_FUSION_FRAMES        900  /* fused for 30 s (fight frames; part 100, the user: 1 minute was too long) */
#define BT3_FUSION_ASK_FRAMES    150  /* the teammate has 5 s to accept */
#define BT3_FUSION_CPU_ACCEPT    15   /* a CPU teammate accepts after 0.5 s (when it is free) */
#define BT3_FUSION_KI_PER_FRAME  400  /* fused: ki given every frame (12000 a second: 0.6 bar) */
#define BT3_FUSION_RANK_MELEE    30   /* fused: ranks ON TOP of the armour's (+10 each, +4 ki charge): melee damage
                                         (part 96, the user: about double: +40 in all, was +20) */
#define BT3_FUSION_RANK_DEFENCE  10   /*   defence (damage taken) */
#define BT3_FUSION_RANK_SPEED    5    /*   speed */
#define BT3_FUSION_RANK_BEAM     10   /*   beam supers' damage */
#define BT3_FUSION_RANK_KI       16   /*   ki charging */
#define BT3_FUSION_DEBUFF_MELEE   -6  /* after the defusion, both fighters until the match ends: melee damage */
#define BT3_FUSION_DEBUFF_DEFENCE -6  /*   defence */
#define BT3_FUSION_DEBUFF_BEAM    -6  /*   beam supers' damage */
int Bt3NewMech_FusionOn(void);              /* the fusion option for this fight */

#endif
