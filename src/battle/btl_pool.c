#include "common.h"
#include "battle/btl_pool.h"
#include "sys/heap.h"

extern void *memset(void *dst, s32 c, u32 n);

extern BtlPool *gBtlPool;
/* Written by BtlPool_Init and BtlPool_SetInitArg, never read. */
extern s32 gBtlPoolInitArg;

/* The arena block is reached through a pointer to the field, not as a plain member: after a store to it
 * the compiler reloads gBtlPool, which a direct `gBtlPool->arenaMem = x` does not reproduce. */
#define ARENA_MEM (*&gBtlPool->arenaMem)

s32 BtlPool_CalcArenaSize(void);
void BtlPool_CarveArenas(void);
u8 *BtlPool_InitSlot(BtlPoolSlot *slot, s32 size, u8 *mem);

#ifdef PORT
/* Phase 1 sub-step 6b (PHASE1_PLAN.md): the arenas are bump allocators with no bound, sized for the console and for
   two fighters; the effect managers size their tables from the scene's character count (BtlScene_SetCharCount, set
   just before this), and with a Tag Team pair's extra fighter objects they ran past an arena into the next one
   (seen: an unrelated task's state overwritten). A console budget, not a design: with more than two characters
   every arena is twice as large, from the port's memory (the game heap has no room). Two characters: unchanged. */
extern s32 BtlScene_GetCharCount(void);
/* (Twice was not enough: four fighters' supers ran arena 8 past its end, 214464 bytes of 204800, and the ki blast
   task lists after it were corrupted: the owner's crash after a rush super on fighter 3. Four times, from the port's
   memory; BtlPool_Alloc says so if an arena still runs out.) */
#define BTL_POOL_SCALE (BtlScene_GetCharCount() > 4 ? 6 : BtlScene_GetCharCount() > 2 ? 4 : 1) /* (part 130: x6 for 6 characters) */
#define BTL_POOL_SZ(n) ((n) * BTL_POOL_SCALE)
/* Phase 1, sub-step 6b: side-car arenas 9..12 for characters 2 / 3 (BTL_POOL_PORT_*): the effect layers gave character 0
   a pool of its own and every other character one shared pool (shots 4 / 5, character effects 7 / 8), so with four
   characters 1..3 shared one: it overflowed, and a character's reset (a transformation) emptied the others' effect
   memory. These slots live outside the vanilla BtlPool block (its layout is unchanged), in the port's memory (part
   of the game's state). */
/* (part 130, the 3 vs 3) slots 13..16 for characters 4 / 5: shots 13 / 14, effects 15 / 16 (eft_g.c / eft_q.c BtlPool_PortCharSlot);
   allocated only when the scene has more than 4 characters, so a 2 vs 2's memory is as before. */
#define BTL_POOL_PORT_FIRST 9
#define BTL_POOL_PORT_COUNT 8
#define BTL_POOL_PORT_USED (BtlScene_GetCharCount() > 4 ? 8 : 4)
static BtlPoolSlot sPortSlots[BTL_POOL_PORT_COUNT];
static u8 *sPortSlotMem;
static s32 sPortSlotUsed; /* (part 130: how many of them this battle carved) */
#define PORT_SLOT(slot) ((slot) >= BTL_POOL_PORT_FIRST && (slot) < BTL_POOL_PORT_FIRST + sPortSlotUsed)

/* (part 130) The side-car slot of character chr (2..5): its shots' (effects 0) or its character effects' (effects 1).
   Characters 2 / 3 keep 9 / 10 and 11 / 12; 4 / 5 get 13 / 14 and 15 / 16 (the old formula 9 + (chr - 2) would have run
   into 2 / 3's effect slots). -1 for a character with no side-car slot (logged under BT3_TRACE_SIX). */
s32 BtlPool_PortCharSlot(s32 chr, s32 effects) {
    s32 slot;
    if (chr < 2 || chr >= 6) {
        extern int Bt3TagTeam_TraceSix(void);
        extern int printf(const char *, ...);
        if (Bt3TagTeam_TraceSix()) {
            printf("bt3: six: pool: character %d has no side-car slot (refused)%c", (int)chr, 10);
        }
        return -1;
    }
    slot = chr < 4 ? (effects ? 11 : 9) + (chr - 2) : (effects ? 15 : 13) + (chr - 4);
    if (!PORT_SLOT(slot)) {
        extern int Bt3TagTeam_TraceSix(void);
        extern int printf(const char *, ...);
        if (Bt3TagTeam_TraceSix()) {
            printf("bt3: six: pool: slot %d of character %d not carved this battle (%d side-car slots)%c", (int)slot, (int)chr,
                   (int)sPortSlotUsed, 10);
        }
        return -1;
    }
    {   /* (BT3_TRACE_SIX: each character's side-car slot, the first time it is used) */
        extern int Bt3TagTeam_TraceSix(void);
        extern int printf(const char *, ...);
        static u32 said;
        if (!(said & (1u << slot)) && Bt3TagTeam_TraceSix()) {
            said |= 1u << slot;
            printf("bt3: six: pool: character %d's %s use side-car slot %d%c", (int)chr, effects ? "effects" : "shots", (int)slot, 10);
        }
    }
    return slot;
}
#else
#define BTL_POOL_SZ(n) (n)
#endif

/* Allocates the pool manager and the memory behind every arena slot. */
void BtlPool_Init(s32 arg) {
    s32 size;

    gBtlPoolInitArg = arg;
    gBtlPool = Heap_Alloc(sizeof(BtlPool), 0x20, 0, HEAP_ANY);
    memset(gBtlPool, 0, sizeof(BtlPool));
    gBtlPool->arenaMask = 0x3FE;
    size = BtlPool_CalcArenaSize();
    if (size > 0) {
#ifdef PORT
        ARENA_MEM = NULL;
        if (BTL_POOL_SCALE > 1) {
            extern unsigned Port_GameBigAlloc(int size);
            ARENA_MEM = (void *)Port_GameBigAlloc(size);
        }
        if (ARENA_MEM == NULL) {
            ARENA_MEM = Heap_Alloc(size, 0x20, 0, HEAP_ANY);
        }
#else
        ARENA_MEM = Heap_Alloc(size, 0x20, 0, HEAP_ANY);
#endif
        memset(ARENA_MEM, 0, size);
        BtlPool_CarveArenas();
    }
#ifdef PORT
    if (BTL_POOL_SCALE > 1) {
        extern unsigned Port_GameBigAlloc(int size);
        s32 one = BtlPool_AlignUp32(BTL_POOL_SZ(0x19000)), k; /* (as large as the slots they stand for: 4 / 5, 7 / 8) */
        sPortSlotUsed = BTL_POOL_PORT_USED;
        sPortSlotMem = (u8 *)Port_GameBigAlloc(one * sPortSlotUsed);
        memset(sPortSlotMem, 0, one * sPortSlotUsed);
        for (k = 0; k < sPortSlotUsed; k++) {
            BtlPool_InitSlot(&sPortSlots[k], one, sPortSlotMem + one * k);
            sPortSlots[k].used = 0;
        }
    }
#endif
}

/* Frees the arena memory and the pool manager. */
void BtlPool_Term(void) {
#ifdef PORT
    if (sPortSlotMem != NULL) {
        Heap_Free(sPortSlotMem);
        sPortSlotMem = NULL;
    }
    sPortSlotUsed = 0;
#endif
    if (ARENA_MEM != NULL) {
        Heap_Free(ARENA_MEM);
        ARENA_MEM = NULL;
    }
    if (gBtlPool != NULL) {
        Heap_Free(gBtlPool);
        gBtlPool = NULL;
    }
}

/* Allocates size bytes (rounded up to 32) from a slot: bump allocation for an arena, the heap otherwise. */
void *BtlPool_Alloc(s32 slot, s32 size) {
    s32 aligned = BtlPool_AlignUp32(size);
    BtlPoolSlot *s;
    void *ptr;

#ifdef PORT
    if (PORT_SLOT(slot)) {
        s = &sPortSlots[slot - BTL_POOL_PORT_FIRST];
        ptr = s->cur;
        s->cur += aligned;
        s->used += aligned;
        if (s->used > s->size) {
            extern void Port_PoolOverflow(s32 slot, s32 used, s32 size);
            Port_PoolOverflow(slot, s->used, s->size);
        }
        return ptr;
    }
#endif
    s = &gBtlPool->slots[slot];

    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(slot)) {
        ptr = s->cur;
        s->cur += aligned;
        s->used += aligned;
#ifdef PORT
        if (s->used > s->size) { /* (the arena ran past its end into the next one: said once per slot, headless.c) */
            extern void Port_PoolOverflow(s32 slot, s32 used, s32 size);
            Port_PoolOverflow(slot, s->used, s->size);
        }
#endif
    } else {
        s->used += aligned;
        ptr = Heap_Alloc(size, 0x20, 0, HEAP_ANY);
    }
    return ptr;
}

/* Frees a pointer from a slot; a no-op for arena slots, which are only released by BtlPool_Reset. */
void BtlPool_Free(s32 slot, void *ptr) {
#ifdef PORT
    if (PORT_SLOT(slot)) {
        return; /* (an arena) */
    }
#endif
    if (!(gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(slot))) {
        if (ptr != NULL) {
            Heap_Free(ptr);
        }
    }
}

/* Rewinds an arena slot to empty. */
void BtlPool_Reset(s32 slot) {
    BtlPoolSlot *s;

#ifdef PORT
    if (PORT_SLOT(slot)) {
        s = &sPortSlots[slot - BTL_POOL_PORT_FIRST];
        s->cur = s->base;
        s->used = 0;
        return;
    }
#endif
    s = &gBtlPool->slots[slot];

    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(slot)) {
        s->cur = s->base;
        s->used = 0;
    }
}

/* Selects the slot that BtlPool_GetCurrent reports. */
void BtlPool_SetCurrent(s32 slot) {
    gBtlPool->current = slot;
}

/* Returns the slot selected by BtlPool_SetCurrent. */
s32 BtlPool_GetCurrent(void) {
    return gBtlPool->current;
}

/* Stores the value BtlPool_Init also records (never read back). */
void BtlPool_SetInitArg(s32 arg) {
    gBtlPoolInitArg = arg;
}

/* Returns the total size of all enabled arena slots. */
s32 BtlPool_CalcArenaSize(void) {
    s32 total = 0;

    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(0)) {
        total = BtlPool_AlignUp32(BTL_POOL_SZ(0xA000));
    }
    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(1)) {
        total += BtlPool_AlignUp32(BTL_POOL_SZ(0x113000));
    }
    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(2)) {
        total += BtlPool_AlignUp32(BTL_POOL_SZ(0x1E000));
    }
    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(3)) {
        total += BtlPool_AlignUp32(BTL_POOL_SZ(0x1400));
    }
    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(4)) {
        total += BtlPool_AlignUp32(BTL_POOL_SZ(0x19000));
    }
    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(5)) {
        total += BtlPool_AlignUp32(BTL_POOL_SZ(0x19000));
    }
    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(6)) {
        total += BtlPool_AlignUp32(BTL_POOL_SZ(0x400));
    }
    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(7)) {
        total += BtlPool_AlignUp32(BTL_POOL_SZ(0x19000));
    }
    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(8)) {
        total += BtlPool_AlignUp32(BTL_POOL_SZ(0x19000));
    }
    return total;
}

/* Hands each enabled arena slot its piece of arenaMem. Slots 5 and 8 test the bit of slots 4 and 7 (original bug). */
void BtlPool_CarveArenas(void) {
    u8 *mem = gBtlPool->arenaMem;

    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(0)) {
        mem = BtlPool_InitSlot(&gBtlPool->slots[0], BtlPool_AlignUp32(BTL_POOL_SZ(0xA000)), mem);
    }
    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(1)) {
        mem = BtlPool_InitSlot(&gBtlPool->slots[1], BtlPool_AlignUp32(BTL_POOL_SZ(0x113000)), mem);
    }
    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(2)) {
        mem = BtlPool_InitSlot(&gBtlPool->slots[2], BtlPool_AlignUp32(BTL_POOL_SZ(0x1E000)), mem);
    }
    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(3)) {
        mem = BtlPool_InitSlot(&gBtlPool->slots[3], BtlPool_AlignUp32(BTL_POOL_SZ(0x1400)), mem);
    }
    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(4)) {
        mem = BtlPool_InitSlot(&gBtlPool->slots[4], BtlPool_AlignUp32(BTL_POOL_SZ(0x19000)), mem);
    }
    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(4)) {
        mem = BtlPool_InitSlot(&gBtlPool->slots[5], BtlPool_AlignUp32(BTL_POOL_SZ(0x19000)), mem);
    }
    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(6)) {
        mem = BtlPool_InitSlot(&gBtlPool->slots[6], BtlPool_AlignUp32(BTL_POOL_SZ(0x400)), mem);
    }
    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(7)) {
        mem = BtlPool_InitSlot(&gBtlPool->slots[7], BtlPool_AlignUp32(BTL_POOL_SZ(0x19000)), mem);
    }
    if (gBtlPool->arenaMask & BTL_POOL_ARENA_BIT(7)) {
        mem = BtlPool_InitSlot(&gBtlPool->slots[8], BtlPool_AlignUp32(BTL_POOL_SZ(0x19000)), mem);
    }
}

/* Points a slot at its arena memory and returns the address just past it. */
u8 *BtlPool_InitSlot(BtlPoolSlot *slot, s32 size, u8 *mem) {
    slot->size = size;
    slot->base = mem;
    slot->cur = mem;
    return mem + size;
}

/* Rounds a size up to a multiple of 32. */
s32 BtlPool_AlignUp32(s32 size) {
    if (size % 32) {
        size = size / 32 * 32 + 32;
    }
    return size;
}
