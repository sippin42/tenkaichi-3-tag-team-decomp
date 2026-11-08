#ifndef COMMON_H
#define COMMON_H

#include "include_asm.h"
#include "types.h"

#define NULL 0

#ifdef PORT
/* Phase 1, sub-step 6b: the owner tag of an effect task (BtlTask_SetOwnerTag, src/battle/eft_ae.c). The console tags
   object 0's tasks 0x800 and every other's 0x1000; in a Tag Team fight fighters 2 / 3 get bits of their own, so the
   reset of one fighter's effects (a transformation reloading them, EftShot_DestroyChar) reaches only that fighter's. */
s32 BtlTask_PortOwnerTag(s32 id, s32 isFighterIndex);
#define BTL_OWNER_TAG(objId) BtlTask_PortOwnerTag(objId, 0)
#define BTL_OWNER_TAG_CHR(chr) BtlTask_PortOwnerTag(chr, 1)
#else
#define BTL_OWNER_TAG(objId) ((objId) == 0 ? 0x800 : 0x1000)
#define BTL_OWNER_TAG_CHR(chr) ((chr) == 0 ? 0x800 : 0x1000)
#endif

#endif
