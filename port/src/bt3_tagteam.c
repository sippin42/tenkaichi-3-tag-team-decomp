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
