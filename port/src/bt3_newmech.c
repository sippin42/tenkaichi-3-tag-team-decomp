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
 *   4. each counter Z gives its fighter 1 bar of ki (btl_char_hit.c BtlHit_ApplyGuard, result 8).
 * Off: every caller takes the original path. This file's statics are game state (port/tools/make_state.py PORT_STATE).
 * Presentation never reads or writes them. */
#include "bt3_newmech.h"

extern int Port_Setting(const char *name, int def); /* plat_settings.c */
extern char *getenv(const char *name);
extern int atoi(const char *s);
extern int Bt3TagTeam_Enabled(void);
extern int Port_NetSession(void), Port_NetActive(void);
extern int BtlCharApi_IsInputInjected(int objId);

static Bt3NewMech sRules;      /* this fight's rules (all 0 = original) */
static int sHostValue = -1;    /* online: the host's option, -1 none */

void Bt3NewMech_SetHostValue(int value) {
    sHostValue = value < 0 ? -1 : value != 0;
}

void Bt3NewMech_BeginFight(void) {
    int on;
    const char *env = getenv("BT3_NEW_MECH");

    if (Port_NetSession() || Port_NetActive()) {
        on = sHostValue > 0; /* (online: the host decides; without its value, the original rules on every machine) */
    } else if (env != 0 && env[0] != '\0') {
        on = atoi(env) != 0;
    } else {
        on = Port_Setting("new_mechanics", 1) != 0;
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
    if (Bt3NewMech_Trace()) {
        extern int printf(const char *, ...);
        printf("bt3: newmech: %s (window %d / %d ticks, war counter %d, dodge needs ki %d, counter ki %d)%c", on ? "on" : "off",
               sRules.zcWindowHuman, sRules.zcWindowCpu, sRules.warZCounter, sRules.vanishNeedsKi, sRules.zcKiGain, 10);
    }
}

const Bt3NewMech *Bt3NewMech_Get(void) {
    return &sRules;
}

int Bt3NewMech_On(void) {
    return sRules.on;
}

/* The counter-Z window of fighter `chr` (a fighter of any layout: +0xC is its battle object id): a CPU (its input
   injected by the AI) the CPU's, a player the player's; the original 1 tick when off. */
int Bt3NewMech_ZcWindow(void *chr) {
    if (!sRules.on || chr == 0) {
        return BT3_NEWMECH_ZC_WINDOW_VANILLA;
    }
    return BtlCharApi_IsInputInjected(*(int *)((char *)chr + 0xC)) ? sRules.zcWindowCpu : sRules.zcWindowHuman;
}

int Bt3NewMech_Trace(void) {
    static int on = -1;
    if (on < 0) {
        on = getenv("BT3_TRACE_NEWMECH") != 0;
    }
    return on;
}
