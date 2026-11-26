/* "New mechanics" (Tag Team PC port, part 62): the query layer. See port/include/bt3_newmech.h.
 *
 * What the option turns on (the DESIGN of the PS2 Tag Team ISO's final state, JP mod ported to USA: BUILD_NOTES
 * "Parche 121" pieces A/B/C + the no-ki dodge block, "Parche 155" / "157" (its on/off gates), USA port patch 277 (the
 * gates' fix); numbers as the owner asked for the PC, DECISIONS_PENDING part 62):
 *   1. counter-Z window (Up + Square) doubled for a player: 1 -> 2 fight ticks (btl_char_move.c, fighter +0x1070);
 *   2. Up + Square against a vanish war's blow = a real counter Z: the fighter's own counter (action 0x39), not a Circle
 *      vanish; the war's damage escalation (+0xD88 of both) starts again (btl_char_hit.c BtlHit_CheckDodge / CheckGuard);
 *   3. no Circle dodge without 1 bar of ki against a vanish war's blow or a Dragon Homing blow (X 0x53..0x57,
 *      Triangle 0x5A..0x5D): the blow lands; counter Z is still allowed (btl_char_hit.c BtlHit_CheckDodge);
 *   4. each counter Z gives its fighter 1 bar of ki (btl_char_hit.c BtlHit_ApplyGuard, result 8);
 *   5. (part 64, the ISO's patches 190 + 192) the "ground throw" loop (Up + Triangle on a downed fighter, repeated on a
 *      fighter knocked down by a technique or a combo of fewer than 10 hits) can be broken: the ground throw clears the
 *      victim's "no recovery" flag 0x1D (btl_act_h_b.c BtlAct_Thrown), and the landing of a combo with a ground throw in
 *      it accepts the Circle get-up like a combo of 10+ hits (btl_act_c.c BtlAct_DownHandler).
 *   (6 vertical move without wind-up, part 78; 7 fresh pad after a freeze, part 107: below.)
 *   8. (part 292, balance) the characters' passive armour is one level lower: Goku (Early)'s melee moves every armoured
 *      character (Bt3NewMech_ArmorCut; NEWMECH_BALANCE_RECON.md has the parameter and the table).
 *   9. (part 292) a fighter recovering from a guard break with no ki (flag 0xBE) loses no ki to a grab's ki drain
 *      (Android 19, Dr. Gero, Cell 1st / 2nd form, Babidi; btl_char_member.c BtlMembers_UpdateQueuedDamage).
 *  10. (part 292) an armoured fighter in that state pays no ki (2000) for a hit its armour absorbs (btl_char_hit.c
 *      BtlHit_ApplyHit).
 *  11. (part 292) an uncharged ki blast does not move a giant (btl_char_coll_b.c BtlColl_HitByBlast).
 * Off: every caller takes the original path. This file's statics are game state (port/tools/make_state.py PORT_STATE).
 * Presentation never reads or writes them. */
#include "bt3_newmech.h"

extern int Port_Setting(const char *name, int def); /* plat_settings.c */
extern char *getenv(const char *name);
extern int atoi(const char *s);
extern int Bt3TagTeam_Enabled(void);
extern int Port_NetSession(void), Port_NetActive(void);
extern int Port_NetSessionRule(int which); /* gs/net.c (part 237): the session of 4's configuration, -1 outside one */
extern int BtlCharApi_IsInputInjected(int objId);

static Bt3NewMech sRules;      /* this fight's rules (all 0 = original) */
static int sHostValue = -1;    /* online: the host's option, -1 none */
static int sRevive;            /* part 94: the revive option for this fight */
static int sFusion;            /* part 95: the fusion option for this fight */
static int sAssistCpu;         /* part 105: a CPU joins its teammate's beam struggle by itself */
static int sFusionFrames = 900, sFusionBuffs = 1; /* part 108: the fusion's time and buffs for this fight */
static int sLoneBuffs = 1;      /* part 125: the lone fighter's armour and buffs in a 1 vs 2 (bt3_tagteam.c) */

int Bt3NewMech_FusionOn(void) {
    return sFusion;
}

int Bt3NewMech_ReviveOn(void) {
    return sRevive;
}

int Bt3NewMech_AssistCpuOn(void) {
    return sAssistCpu;
}

int Bt3NewMech_FusionFrames(void) {
    return sFusionFrames;
}

int Bt3NewMech_FusionBuffs(void) {
    return sFusionBuffs;
}

/* (part 125) the option "1 vs 2 buffs" (setting lone_buffs, default on; BT3_LONE_BUFFS overrides; online on): the lone
   fighter's comeback armour, rank buffs and their HUD icons. The fusion's own buffs are fusion_buffs, not this. */
int Bt3NewMech_LoneBuffs(void) {
    return sLoneBuffs;
}

void Bt3NewMech_SetHostValue(int value) {
    sHostValue = value < 0 ? -1 : value != 0;
}

/* (part 108) the fusion's time (seconds: 30, 60, 0 = no limit; anything else -> 30) and buffs: the settings
   fusion_time / fusion_buffs (F1 > Tech > Tag Team rules), BT3_FUSION_TIME / BT3_FUSION_BUFFS overriding them; online the
   defaults. Taken when a fight starts and (part 112, the user: "the menu does not listen to me") again each time a
   fusion is accepted (btl_char_action.c BtlFuse_Start): a change made in F1 during a fight applies to that fight's next
   fusion. The values stay fixed while a fusion lasts (its ranks, countdown and the debuff after it). Game state. */
void Bt3NewMech_FusionRefresh(void) {
    const char *tenv = getenv("BT3_FUSION_TIME"), *benv = getenv("BT3_FUSION_BUFFS");
    int secs = tenv != 0 && tenv[0] != '\0' ? atoi(tenv) : Port_Setting("fusion_time", 30);
    sFusionFrames = secs == 60 ? 1800 : secs == 0 ? 0 : BT3_FUSION_FRAMES;
    sFusionBuffs = (benv != 0 && benv[0] != '\0' ? atoi(benv) : Port_Setting("fusion_buffs", 1)) != 0;
    if (Port_NetSessionRule(3) >= 0) { /* (part 237) a session of 4: the session's configuration (gs/net.c) */
        int s = Port_NetSessionRule(3);
        sFusionFrames = s == 60 ? 1800 : s == 0 ? 0 : BT3_FUSION_FRAMES;
        sFusionBuffs = Port_NetSessionRule(4) != 0;
    } else if (Port_NetSession() || Port_NetActive()) {
        sFusionFrames = BT3_FUSION_FRAMES; /* (online the fusion is off anyway; the defaults if it ever is not) */
        sFusionBuffs = 1;
    }
}

void Bt3NewMech_BeginFight(void) {
    int on;
    const char *env = getenv("BT3_NEW_MECH");

    if (Port_NetSessionRule(0) >= 0) {
        on = Port_NetSessionRule(0); /* (part 237) a session of 4: the session's configuration, the same on every copy */
    } else if (Port_NetSession() || Port_NetActive()) {
        on = sHostValue > 0; /* (online: the host decides; without its value, the original rules on every machine) */
    } else if (env != 0 && env[0] != '\0') {
        on = atoi(env) != 0;
    } else {
        on = Port_Setting("new_mechanics", 1) != 0;
    }
    {   /* (part 217) a fight of Ultimate Training's "Advanced techniques" (src/menu/port_trainmenu.c): the original rules,
           whatever the setting (the user's decision 7 of TRAINING_MENU_RECON.md: New mechanics always off in the training) */
        extern int PortTrn_BattleTechnique(const char **id, int *page, const char **validator);
        if (PortTrn_BattleTechnique(0, 0, 0) >= 0) {
            on = 0;
        }
    }
    {   /* (part 94) the revive option: its own setting; never online until the lobby carries it */
        const char *renv = getenv("BT3_REVIVE");
        if (Port_NetSessionRule(1) >= 0) {
            sRevive = Port_NetSessionRule(1); /* (part 237) */
        } else if (Port_NetSession() || Port_NetActive()) {
            sRevive = 0;
        } else if (renv != 0 && renv[0] != '\0') {
            sRevive = atoi(renv) != 0;
        } else {
            sRevive = Port_Setting("revive", 1) != 0;
        }
        if (!Bt3TagTeam_Enabled()) {
            sRevive = 0;
        }
        {   /* (part 95) the fusion option, the same way */
            const char *fenv = getenv("BT3_FUSION");
            if (Port_NetSessionRule(2) >= 0 && Bt3TagTeam_Enabled()) {
                sFusion = Port_NetSessionRule(2); /* (part 237) */
            } else if (Port_NetSession() || Port_NetActive() || !Bt3TagTeam_Enabled()) {
                sFusion = 0;
            } else if (fenv != 0 && fenv[0] != '\0') {
                sFusion = atoi(fenv) != 0;
            } else {
                sFusion = Port_Setting("fusion", 1) != 0;
            }
        }
        Bt3NewMech_FusionRefresh(); /* (part 108; part 112: taken again when a fusion is accepted) */
        {   /* (part 125) the lone fighter's buffs */
            const char *lenv = getenv("BT3_LONE_BUFFS");
            if (Port_NetSessionRule(5) >= 0) {
                sLoneBuffs = Port_NetSessionRule(5); /* (part 237) */
            } else if (Port_NetSession() || Port_NetActive()) {
                sLoneBuffs = 1;
            } else if (lenv != 0 && lenv[0] != '\0') {
                sLoneBuffs = atoi(lenv) != 0;
            } else {
                sLoneBuffs = Port_Setting("lone_buffs", 1) != 0;
            }
        }
        {   /* (part 105) a CPU's own clash assist: its own setting `assist_cpu` (default on; the players' assist itself is
               not an option, ROADMAP); BT3_ASSIST_CPU=0/1 overrides; online off (no CPUs there) */
            const char *aenv = getenv("BT3_ASSIST_CPU");
            if (Port_NetSession() || Port_NetActive() || !Bt3TagTeam_Enabled()) {
                sAssistCpu = 0;
            } else if (aenv != 0 && aenv[0] != '\0') {
                sAssistCpu = atoi(aenv) != 0;
            } else {
                sAssistCpu = Port_Setting("assist_cpu", 1) != 0;
            }
        }
        {   /* (part 125) the free-for-all has no teams: no revive, fusion or assists (the ISO's patches 209 / 210) */
            extern int Bt3TagTeam_Ffa(void);
            if (Bt3TagTeam_Ffa()) {
                sRevive = 0;
                sFusion = 0;
                sAssistCpu = 0;
            }
        }
        if (getenv("BT3_TRACE_REVIVE") != 0) {
            extern int printf(const char *, ...);
            printf("bt3: revive: option %s for this fight%c", sRevive ? "on" : "off", 10);
        }
    }
    if (!Bt3TagTeam_Enabled()) {
        on = 0; /* (scope: Tag Team fights only, DECISIONS_PENDING part 62) */
    }
    sRules.on = on;
    sRules.zcWindowHuman = on ? BT3_NEWMECH_ZC_WINDOW_HUMAN : BT3_NEWMECH_ZC_WINDOW_VANILLA;
    sRules.zcWindowCpu = on ? BT3_NEWMECH_ZC_WINDOW_CPU : BT3_NEWMECH_ZC_WINDOW_VANILLA;
    sRules.warZCounter = on;
    sRules.vanishNeedsKi = on;
    sRules.vanishKi = BT3_NEWMECH_VANISH_KI;
    sRules.zcKiGain = on ? BT3_NEWMECH_ZC_KI_GAIN : 0;
    sRules.groundThrowClear = on;
    sRules.groundThrowMin = on ? BT3_NEWMECH_GROUND_THROW_MIN : 0;
    sRules.vertNoStun = on;
    sRules.freshAfterFreeze = on; /* (part 107) */
    if (Bt3NewMech_Trace()) {
        extern int printf(const char *, ...);
        printf("bt3: newmech: %s (window %d / %d ticks, war counter %d, dodge needs ki %d, counter ki %d)%c", on ? "on" : "off",
               sRules.zcWindowHuman, sRules.zcWindowCpu, sRules.warZCounter, sRules.vanishNeedsKi, sRules.zcKiGain, 10);
    }
}

/* Mechanic 6 (part 78, playtest: "a strange stun after being hit before R1 / R2 move"). Leaving a hit reaction (actions
   0xBD, 0xC0..0xCC) sets fighter +0xFF0 = 15, counted down each frame and cleared once the opponent is not close (flag
   0x13). While it runs, ascend / descend (actions 0x14 / 0x15) start with a wind-up motion (0x2E / 0x1F, 0.35 s, no
   vertical speed) and fast ascend / descend (0x17 / 0x18) hold their start motion 0.5 s (no vertical speed): the
   fighter animates in place before it moves. The original game's rule (btl_act_d.c, unchanged in the ISO). On: the
   vertical move starts as it does any other time. */
int Bt3NewMech_VertWindUp(int countdown) {
    if (countdown <= 0) {
        return 0;
    }
    if (sRules.vertNoStun) {
        if (Bt3NewMech_Trace()) {
            extern int printf(const char *, ...);
            printf("bt3: newmech: vertical move right after a hit: no wind-up (countdown %d)%c", countdown, 10);
        }
        return 0;
    }
    return 1;
}

const Bt3NewMech *Bt3NewMech_Get(void) {
    return &sRules;
}

int Bt3NewMech_On(void) {
    return sRules.on;
}

/* Mechanic 7 (part 107, the user's decision on the dodge timing, DODGE_MEASUREMENTS.md / ROADMAP_NEXT "DODGE TIMING"): a
   fighter's input is sampled before the frame decides who is frozen, and consumed after. So on U, the first tick it is
   unfrozen, it consumes the record sampled on the FIRST tick of the freeze (stale) and its live pad is read only from
   U+1: a power whose hit lands on U (the "-1" class: volleys, the Genki Dama of Goku End) can only be dodged by a press
   before the freeze. On: the pad is sampled again on U (one sample per tick still: the skipped one), so Circle held
   through the freeze opens the window on U -- the "-1" powers behave as "0". The "0" and "1" classes are unchanged
   (holding through the freeze already worked for "0"; a press during the freeze is still not read). Off: the original. */
int Bt3NewMech_FreshAfterFreeze(void) {
    return sRules.freshAfterFreeze;
}

/* The counter-Z window of fighter `chr` (a fighter of any layout: +0xC is its battle object id): a CPU (its input
   injected by the AI) the CPU's, a player the player's; the original 1 tick when off. */
int Bt3NewMech_ZcWindow(void *chr) {
    if (!sRules.on || chr == 0) {
        return BT3_NEWMECH_ZC_WINDOW_VANILLA;
    }
    return BtlCharApi_IsInputInjected(*(int *)((char *)chr + 0xC)) ? sRules.zcWindowCpu : sRules.zcWindowHuman;
}

/* Mechanic 5 (part 64): fighter `chr` enters the ground-thrown action 0xBA (btl_act_h_b.c BtlAct_Thrown). */
void Bt3NewMech_GroundThrown(void *chr) {
    extern int BtlChar_TestFlag(void *chr, int n);
    extern void BtlChar_ClearFlag(void *chr, int n);
    if (!sRules.groundThrowClear || chr == 0) {
        return;
    }
    if (Bt3NewMech_Trace()) {
        extern int printf(const char *, ...);
        extern int BtlChar_GetFrame(void);
        printf("bt3: newmech: fighter %d ground-thrown, no-recovery flag 0x1D %d -> 0, fight frame %d%c", *(int *)((char *)chr + 8),
               BtlChar_TestFlag(chr, 0x1D) != 0, BtlChar_GetFrame(), 10);
    }
    BtlChar_ClearFlag(chr, 0x1D);
}

/* Mechanic 5 (part 64): 1 when the landing of a combo with `throws` ground throws in it accepts the Circle get-up although
   the combo has fewer than 10 hits (btl_act_c.c BtlAct_DownHandler; asked only then). */
int Bt3NewMech_GroundThrowRise(void *chr, int throws) {
    static int lastFrame[4] = {-1, -1, -1, -1};
    if (sRules.groundThrowMin <= 0 || throws < sRules.groundThrowMin) {
        return 0;
    }
    if (Bt3NewMech_Trace() && chr != 0) {
        extern int printf(const char *, ...);
        extern int BtlChar_GetFrame(void);
        int f = *(int *)((char *)chr + 8) & 3;
        if (lastFrame[f] != BtlChar_GetFrame() - 1) { /* (once per landing) */
            printf("bt3: newmech: fighter %d may get up from the landing (%d ground throw(s), fewer than 10 hits), fight frame %d%c", f,
                   throws, BtlChar_GetFrame(), 10);
        }
        lastFrame[f] = BtlChar_GetFrame();
    }
    return 1;
}

/* Mechanic 8 (part 292, the user's balance point 1, NEWMECH_BALANCE_RECON.md): the character's passive armour. A melee
   hit whose attack record is "armourable" (flag 4: the same 30 attack ids for every character) does not make its victim
   flinch when the armour level (btl_char_hit.c BtlHit_ApplyHit) is above 0: +1 for the victim's ARMOR bit (parameter
   word +0x10 bit 4: Legendary Broly and the 13 armoured giants), minus the attack's armour-break byte (+0x2C: 0 for 101
   characters, Goku (Early) included; 1..3 for the rest, e.g. 1 for Goku (End) Super Saiyan 3), +/- the other terms (bit
   8 = a light character, temporary skills, abilities). On: the ARMOR bit of the character's own data counts 0 instead
   of 1, so an attack of break 0 (Goku (Early)'s, the user's yardstick) moves every armoured character; the lone
   fighter's armour of a 1 vs 2 (its -10, part 76) and the skills' and abilities' levels are unchanged. Returns the
   levels to take away from the victim's armour (0 or 1); also read by the AI's armour test (btl_capi_b.c). */
int Bt3NewMech_ArmorCut(void *def) {
    extern unsigned BtlParam_PortDataFlags(void *chr);
    if (!sRules.on || def == 0) {
        return 0;
    }
    return (BtlParam_PortDataFlags(def) & 4) != 0;
}

/* Mechanics 9 and 10 (part 292, the user's balance points 2 and 3): a fighter whose guard broke with no ki left is in the
   ki-exhausted state, flag 0xBE (btl_char_hit.c: a guard result 5 or a broken throw guard that empties the ki): action
   0xEA, ki recovered only while its looping motion plays (motion flag 0x10000; x4 with a button pressed, btl_char_action.c
   BtlAct_UpdateGauges) until the character's goal (parameter +0x2C, 40000 for most). On: while it is in that state the
   opponent's grab drain (point 2) and the armour's 2000 per absorbed hit (point 3) take no ki from it, so it always gets
   out. Off: 0. */
int Bt3NewMech_KiShield(void *victim) {
    extern int BtlChar_TestFlag(void *chr, int n);
    if (!sRules.on || victim == 0) {
        return 0;
    }
    return BtlChar_TestFlag(victim, 0xBE) != 0;
}

/* Mechanic 11 (part 292, the user's balance point 4): a giant -- the character parameter's size class +0x02 = 4, the
   game's own "giant" mark (exempt from throws and rushes): the 8 Great Apes, Wheelo, Slug Giant, Janemba, Hildegarn,
   Super Baby Great Ape and Pilaf Machine Fusion -- is not moved by an uncharged ki blast (kinds 0, 4, 8: a plain
   Triangle). The blast hits as the game's own "no flinch" skill makes every blast hit (fighter +0xE18, reaction 2):
   damage kept, no push, no reaction, in any state. Charged ki blasts (kinds 1..3, 5..7, 9..11), the action-0x95 blast
   (kind 12), Blasts, supers and melee: unchanged. 1 when that applies; 0 when off. */
int Bt3NewMech_GiantBlastNoFlinch(void *victim, int kind) {
    extern int BtlParam_GetUnk2(void *chr);
    if (!sRules.on || victim == 0 || (kind != 0 && kind != 4 && kind != 8)) {
        return 0;
    }
    return BtlParam_GetUnk2(victim) == 4;
}

int Bt3NewMech_Trace(void) {
    static int on = -1;
    if (on < 0) {
        on = getenv("BT3_TRACE_NEWMECH") != 0;
    }
    return on;
}
