/* The skill lists (pause > Skill List) and the technique names of the HUD in the menu's language, from the texts the
   USA disc already has in every character file (TRANSLATION_MOVELISTS_RECON.md). Drawing only: nothing here is game
   state, and what the game counts and keeps (gBtlMenu, the fighter's +0xBC) stays the English script. */
#ifndef BT3_MOVELIST_LANG_H
#define BT3_MOVELIST_LANG_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* `en`: a fighter's English skill script (battle object + 0xBC, entry 0x2D of its character file). Returns the same
   script in the menu's language (es / de / fr / it: entries 0x30 / 0x31 / 0x32 / 0x33 of that file) when the menu is
   in one of them and that entry has the same lines as the English one (pages, techniques, masks, unlock marks);
   otherwise `en` itself (English, other languages, a changed file, no owner found, NULL). */
const uint16_t *PortMoveList_Localize(const uint16_t *en);

#ifdef __cplusplus
}
#endif
#endif
