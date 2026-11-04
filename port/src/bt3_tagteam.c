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
