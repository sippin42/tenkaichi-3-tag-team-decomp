/* Phase 1, sub-step 1 (PHASE1_PLAN.md): the Tag Team mode flag. Scaffolding only, see bt3_tagteam.h
 * for what this is and deliberately is not yet. */
#include "bt3_tagteam.h"

extern int Port_Setting(const char *name, int def); /* plat_settings.c */

int Bt3TagTeam_Enabled(void) {
    return Port_Setting("tagteam", 0) != 0;
}

int Bt3TagTeam_FighterCount(void) {
    return Bt3TagTeam_Enabled() ? 4 : 2;
}

/* Minimal, pointer-opaque externs into the fighter-core files (src/battle/btl_char_flag_opp.c
 * declares the exact same two this way, for the exact same reason: nobody here needs the real
 * BtlFlagChr layout, just to pass the pointer through and ask it a question). */
typedef struct BtlFlagChr BtlFlagChr;
extern BtlFlagChr *BtlChar_Get(int i);
extern int BtlChar_IsDead(BtlFlagChr *chr);

int Bt3TagTeam_GetOpponent(int fighterIndex) {
    int side, other, sameSlot, otherSlot;

    if (!Bt3TagTeam_Enabled()) {
        return 1 - fighterIndex; /* byte-identical to the original OPPONENT() macro for 0/1 */
    }
    side = fighterIndex % 2;
    other = 1 - side;
    sameSlot = other + (fighterIndex < 2 ? 0 : 2);  /* same slot, other side: 0<->1, 2<->3 */
    otherSlot = other + (fighterIndex < 2 ? 2 : 0); /* other side's other slot */
    if (!BtlChar_IsDead(BtlChar_Get(sameSlot))) {
        return sameSlot;
    }
    if (!BtlChar_IsDead(BtlChar_Get(otherSlot))) {
        return otherSlot;
    }
    return sameSlot; /* both dead: still a valid pointer for callers that don't check */
}

/* Phase 1, sub-step 4 cont'd: see bt3_tagteam.h. Plain per-side storage, indices 0/1 only. */
static int sSlot2ModelSlot[2];
static int sSlot2ObjId[2];

int Bt3TagTeam_GetSlot2ModelSlot(int side) {
    return sSlot2ModelSlot[side];
}

void Bt3TagTeam_SetSlot2ModelSlot(int side, int slot) {
    sSlot2ModelSlot[side] = slot;
}

int Bt3TagTeam_GetSlot2ObjId(int side) {
    return sSlot2ObjId[side];
}

void Bt3TagTeam_SetSlot2ObjId(int side, int objId) {
    sSlot2ObjId[side] = objId;
}

extern int BtlChar_GetObjId(int i); /* src/battle/btl_char_mgr.c, PORT-only */

int Bt3TagTeam_GetRealObjId(int fighterIndex) {
    if (!Bt3TagTeam_Enabled()) {
        return fighterIndex; /* byte-identical to every caller's original assumption */
    }
    return BtlChar_GetObjId(fighterIndex);
}

/* Phase 1, sub-step 6b: see bt3_tagteam.h. */
int Bt3TagTeam_Char2(int side) {
    if (!Bt3TagTeam_Enabled() || side < 0 || side > 1) {
        return -1;
    }
    return Port_Setting(side == 0 ? "tagteam_p1_char2" : "tagteam_p2_char2", -1);
}

int Bt3TagTeam_Costume2(int side) {
    int c;
    if (side < 0 || side > 1) {
        return 0;
    }
    c = Port_Setting(side == 0 ? "tagteam_p1_costume2" : "tagteam_p2_costume2", 0);
    return c < 0 ? 0 : c;
}

extern int BattleSide_GetMemberCount(int side); /* src/battle/battle_load.c */

int Bt3TagTeam_HasPair(int side) {
    return Bt3TagTeam_Enabled() && side >= 0 && side <= 1 && BattleSide_GetMemberCount(side) > 1;
}

/* Phase 1, sub-step 6b: the fighter whose battle object `objId` is, -1 for none (an object that is no fighter). */
extern int BtlChar_GetCount(void);
int Bt3TagTeam_FighterOfObj(int objId) {
    int i;
    for (i = 0; i < BtlChar_GetCount(); i++) {
        if (BtlChar_GetObjId(i) == objId) {
            return i;
        }
    }
    return -1;
}

/* 1 while a Tag Team fight is shown in quadrants (the renderer's smooth-motion governor, gs_draw.c). */
extern int Battle_IsSplitScreen(void);
int Port_BattleQuadrants(void) {
    return Bt3TagTeam_Enabled() && Bt3TagTeam_FighterCount() == 4 && Battle_IsSplitScreen();
}

/* 1 when fighter i is out of the fight (BtlChar_IsDead). */
int Bt3TagTeam_IsOut(int i) {
    return BtlChar_IsDead(BtlChar_Get(i));
}

int Bt3TagTeam_RosterIndex(int fighterIndex) {
    return (fighterIndex >= 2 && Bt3TagTeam_HasPair(fighterIndex % 2)) ? 1 : 0;
}
