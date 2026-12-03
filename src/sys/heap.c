#include "common.h"
#include "sys/heap.h"

extern void *malloc(u32 size);
s32 Mem_Align4Pad(u32 value);
s32 Mem_Align4Rem(u32 value);

extern HeapBlock *gHeapStart[HEAP_COUNT];
extern HeapBlock *gHeapEnd[HEAP_COUNT];
extern s32 gHeapSize[HEAP_COUNT];
/* Written by the setters below and cleared by Heap_Init, but never read: leftovers of a debug feature. */
extern s32 gHeapDebugValue;
extern u8 gHeapDebugFlag;
extern s32 gHeapDebugUnused;
extern u8 D_3BE71C[];
extern s32 gHeapUnk70[HEAP_COUNT];
extern s32 gHeapUnk78[HEAP_COUNT];

void Heap_ReportBadFree(void);

u32 Heap_BlockData(HeapBlock *block) {
    return (u32)block + sizeof(HeapBlock);
}

void Heap_InitFreeBlock(HeapBlock *block, s32 size) {
    block->magic = HEAP_MAGIC;
    block->align = 0x20;
    block->dataSize = size - 0x20;
    block->used = 0;
    block->fromTail = 0;
    block->size = size;
    block->data = 0;
    *(s32 *)((u8 *)block + size - 4) = size;
}

void Heap_InitUsedBlock(HeapBlock *block, s32 size, s32 dataSize, u32 align, s32 fromTail) {
    u32 data = Heap_BlockData(block);

    block->magic = HEAP_MAGIC;
    block->used = 1;
    block->fromTail = fromTail;
    block->align = align;
    block->size = size;
    block->data = data + (align - data % align) % align;
    block->dataSize = dataSize;
    *(s32 *)((u8 *)block + size - 4) = size;
}

HeapBlock *Heap_PrevBlock(HeapBlock *block) {
    HeapBlock *prev = NULL;

    if (block != NULL) {
        if (block != gHeapStart[0] && block != gHeapStart[1]) {
            prev = (HeapBlock *)((u8 *)block - *(s32 *)((u8 *)block - 4));
        }
    }
    return prev;
}

HeapBlock *Heap_NextBlock(HeapBlock *block) {
    HeapBlock *next = NULL;

    if (block != NULL) {
        block = (HeapBlock *)((u8 *)block + block->size);
        if (block != gHeapEnd[0] && block != gHeapEnd[1]) {
            next = block;
        }
    }
    return next;
}

void Heap_Create(void) {
    s32 size = 0x1EFB000 - (u32)D_3BE71C;
    HeapBlock *start;

    size += Mem_Align4Pad(size);
    start = malloc(size);
    gHeapSize[0] = size;
    gHeapEnd[0] = (HeapBlock *)((u8 *)start + size);
    gHeapStart[0] = start;
    Heap_InitFreeBlock(start, size);
}

HeapBlock *Heap_FindBlock(u32 data) {
    HeapBlock *found = NULL;
    HeapBlock *block;
    s32 i;

    for (i = 0; i < HEAP_COUNT; i++) {
        for (block = gHeapStart[i]; block != NULL; block = Heap_NextBlock(block)) {
            if (block->used == 1 && block->data == data) {
                found = block;
                break;
            }
        }
    }
    return found;
}

HeapBlock *Heap_FindFreeFromHead(s32 heap, s32 size);

HeapBlock *Heap_SearchFromHead(s32 size, s32 heap) {
    HeapBlock *block = NULL;
    s32 i;

    if (heap != HEAP_ANY) {
        block = Heap_FindFreeFromHead(heap, size);
    } else {
        for (i = 0; i < HEAP_COUNT; i++) {
            block = Heap_FindFreeFromHead(i, size);
            if (block != NULL) {
                break;
            }
        }
    }
    return block;
}

HeapBlock *Heap_FindFreeFromHead(s32 heap, s32 size) {
    HeapBlock *found = NULL;
    HeapBlock *block;

    for (block = gHeapStart[heap]; block != NULL; block = Heap_NextBlock(block)) {
        if (block->used == 0 && block->size >= size) {
            found = block;
            break;
        }
    }
    return found;
}

HeapBlock *Heap_FindFreeFromTail(s32 heap, s32 size);

HeapBlock *Heap_SearchFromTail(s32 size, s32 heap) {
    HeapBlock *block = NULL;
    s32 i;

    if (heap != HEAP_ANY) {
        block = Heap_FindFreeFromTail(heap, size);
    } else {
        for (i = HEAP_COUNT - 1; i >= 0; i--) {
            block = Heap_FindFreeFromTail(i, size);
            if (block != NULL) {
                break;
            }
        }
    }
    return block;
}

HeapBlock *Heap_FindFreeFromTail(s32 heap, s32 size) {
    HeapBlock *found = NULL;
    HeapBlock *block;

    for (block = Heap_PrevBlock(gHeapEnd[heap]); block != NULL; block = Heap_PrevBlock(block)) {
        if (block->used == 0 && block->size >= size) {
            found = block;
            break;
        }
    }
    return found;
}

HeapBlock *Heap_AllocBlock(s32 size, u32 align, s32 fromTail, s32 heap) {
    HeapBlock *block;
    HeapBlock *free;
    s32 need;

    if (size <= 0) {
        return NULL;
    }
    need = size + align + 0x24;
    if (fromTail == 0) {
        block = Heap_SearchFromHead(need, heap);
    } else {
        block = Heap_SearchFromTail(need, heap);
    }
    if (block == NULL) {
        return NULL;
    }
    if (block->dataSize - need > 0x80) {
        if (fromTail == 0) {
            need += Mem_Align4Pad((u32)block + need);
            Heap_InitFreeBlock((HeapBlock *)((u8 *)block + need), block->size - need);
        } else {
            free = block;
            need += Mem_Align4Rem((u32)block + (block->size - need));
            block = (HeapBlock *)((u8 *)block + (free->size - need));
            free->dataSize -= need;
            free->size -= need;
            *(s32 *)((u8 *)free + free->size - 4) = free->size;
        }
    } else {
        need = block->size;
    }
    Heap_InitUsedBlock(block, need, size, align, fromTail);
    return block;
}

void Heap_FreeBlock(HeapBlock *block) {
    HeapBlock *prev;
    HeapBlock *next;
    s32 merge = 0;

    Heap_InitFreeBlock(block, block->size);
    prev = Heap_PrevBlock(block);
    next = Heap_NextBlock(block);
    if (prev != NULL) {
        merge = prev->used == 0;
    }
    if (next != NULL && next->used == 0) {
        merge |= 2;
    }
    switch (merge) {
    case 0:
        break;
    case 1:
        prev->size += block->size;
        prev->dataSize += block->size;
        *(s32 *)((u8 *)prev + prev->size - 4) = prev->size;
        break;
    case 2:
        block->size += next->size;
        block->dataSize += next->size;
        *(s32 *)((u8 *)block + block->size - 4) = block->size;
        break;
    case 3:
        prev->size += block->size + next->size;
        prev->dataSize += block->size + next->size;
        *(s32 *)((u8 *)prev + prev->size - 4) = prev->size;
        break;
    }
}

void Heap_Init(void) {
    gHeapDebugValue = 0;
    gHeapDebugFlag = 0;
    gHeapDebugUnused = 0;
    Heap_Create();
}

#ifdef PORT
/* BT3_HEAP_CHECK=1 (testing, playtest 2026-11-09h #1): each allocation keeps its caller in the header's unused word,
   and Port_HeapCheck walks the heap: the first block whose magic or trailer is wrong is reported with the blocks
   before it and their callers (resolved with the build's map), once. */
static s32 sPortHeapCheck = -1;
static s32 Port_HeapCheckOn(void) {
    if (sPortHeapCheck < 0) {
        extern char *getenv(const char *);
        sPortHeapCheck = getenv("BT3_HEAP_CHECK") != NULL;
    }
    return sPortHeapCheck;
}
void Port_HeapCheck(const char *where) {
    extern int printf(const char *, ...);
    static s32 said;
    HeapBlock *block, *prev1 = NULL, *prev2 = NULL;
    s32 i;

    if (!Port_HeapCheckOn() || said) {
        return;
    }
    for (i = 0; i < HEAP_COUNT; i++) {
        for (block = gHeapStart[i]; block != NULL; ) {
            s32 bad = block->magic != HEAP_MAGIC || block->size <= 0 || block->size > gHeapSize[i] ||
                      *(s32 *)((u8 *)block + block->size - 4) != block->size;
            if (bad) {
                said = 1;
                printf("bt3: heap: damaged block at %08X (%s): magic %08X size %d used %d; before it: %08X size %d data %08X "
                       "caller %08X; %08X size %d data %08X caller %08X%c", (u32)block, where, block->magic, block->size,
                       block->used, (u32)prev1, prev1 ? prev1->size : 0, prev1 ? prev1->data : 0, prev1 ? (u32)prev1->unk1C : 0,
                       (u32)prev2, prev2 ? prev2->size : 0, prev2 ? prev2->data : 0, prev2 ? (u32)prev2->unk1C : 0, 10);
                return;
            }
            prev2 = prev1;
            prev1 = block;
            block = Heap_NextBlock(block);
        }
    }
}
#endif

#ifdef PORT
/* (part 215) Set only while the online select's View 2 starts, runs or ends its battle modules (src/menu/menu_h_b.c
   Port_View4Sel*): every request then goes to the port's view region (port/src/plat_mem.c Port_ViewAlloc: outside the
   game's state, 64-byte aligned) instead of the heap, so the heap of a copy that shows View 2 stays the same as that of
   one that does not. Heap_Free gives such a block back to the region. 0 at every other moment (not the game's state). */
s32 gPortHeapToView __attribute__((section(".porthst")));
/* (part fixa13) > 0 while a call of the select's View 2 runs (src/menu/menu_h_b.c V4_GameIn .. V4_GameOut): a block of the
   GAME heap taken or given back then is said (stderr; the first 8, then every 100th): View 2 must never touch the game's
   heap (it is the game's state: a rollback puts it back under View 2's feet). */
s32 gPortInView2 __attribute__((section(".porthst")));
extern void Port_HeapView2Note(const char *what, int size, unsigned align, unsigned addr); /* port/src/plat_mem.c */
#endif

void *Heap_Alloc(s32 size, u32 align, s32 fromTail, s32 heap) {
#ifdef PORT
    if (gPortHeapToView && align <= 0x40) {
        extern unsigned Port_ViewAlloc(int size);
        u32 a = Port_ViewAlloc(size);
        if (a != 0) {
            return (void *)a;
        }
    }
    if (gPortHeapToView || gPortInView2 > 0) {
        HeapBlock *b = Heap_AllocBlock(size, align, fromTail, heap);
        Port_HeapView2Note(gPortHeapToView ? (align > 0x40 ? "taken from (alignment over 64)" : "taken from (the view region is full)")
                                           : "taken from (outside the view region's window)",
                           size, align, b != NULL ? (u32)b->data : 0);
        return b != NULL ? (void *)b->data : NULL;
    }
#endif
    HeapBlock *block = Heap_AllocBlock(size, align, fromTail, heap);
    void *data = NULL;

    if (block != NULL) {
        data = (void *)block->data;
#ifdef PORT
        if (Port_HeapCheckOn()) {
            block->unk1C = (s32)(u32)(unsigned long)__builtin_return_address(0);
        }
#endif
    }
    return data;
}

void Heap_Free(void *ptr) {
    HeapBlock *block;

#ifdef PORT
    {
        /* PC build: a block that is not the heap's (a large stage buffer, battle_load.c) goes back to the port */
        extern int Port_GameBigFree(unsigned addr);
        extern int Port_ViewFree(unsigned addr);
        if (Port_GameBigFree((u32)ptr)) {
            return;
        }
        if (Port_ViewFree((u32)ptr)) { /* (part 215: a block of the view region, gPortHeapToView above) */
            return;
        }
        if (gPortHeapToView || gPortInView2 > 0) { /* (part fixa13) */
            Port_HeapView2Note("a block given back to", 0, 0, (u32)ptr);
        }
    }
#endif
    block = Heap_FindBlock((u32)ptr);

    if (block == NULL) {
        Heap_ReportBadFree();
    }
    Heap_FreeBlock(block);
}

void Heap_SetDebugValue(s32 value);
void Heap_SetDebugFlag(u8 flag);

void Heap_SetDebug(s32 value, u8 flag) {
    Heap_SetDebugValue(value);
    Heap_SetDebugFlag(flag);
}

void Heap_SetDebugValue(s32 value) {
    gHeapDebugValue = value;
}

void Heap_SetDebugFlag(u8 flag) {
    gHeapDebugFlag = flag;
}

/* Total bytes available in free blocks, across every heap. */
s32 Heap_GetFreeSize(void) {
    s32 total = 0;
    HeapBlock *block;
    s32 i;

    for (i = 0; i < HEAP_COUNT; i++) {
        for (block = gHeapStart[i]; block != NULL; block = Heap_NextBlock(block)) {
            if (block->used == 0) {
                total += block->dataSize;
            }
        }
    }
    return total;
}

/* Total bytes requested by live allocations, across every heap. */
s32 Heap_GetUsedSize(void) {
    s32 total = 0;
    HeapBlock *block;
    s32 i;

    for (i = 0; i < HEAP_COUNT; i++) {
        for (block = gHeapStart[i]; block != NULL; block = Heap_NextBlock(block)) {
            if (block->used == 1) {
                total += block->dataSize;
            }
        }
    }
    return total;
}

/* Size of the largest single free block. */
u32 Heap_GetLargestFree(void) {
    u32 largest = 0;
    HeapBlock *block;
    s32 i;

    for (i = 0; i < HEAP_COUNT; i++) {
        for (block = gHeapStart[i]; block != NULL; block = Heap_NextBlock(block)) {
            if (block->used == 0) {
                if (largest < (u32)block->dataSize) {
                    largest = block->dataSize;
                }
            }
        }
    }
    return largest;
}

s32 Heap_GetTotalSize(void) {
    return gHeapSize[0] + gHeapSize[1];
}

/* Called by Heap_Free for a pointer that is not a live block. The report itself was compiled out. */
void Heap_ReportBadFree(void) {
}

HeapBlock *Heap_GetStart(s32 heap) {
    return gHeapStart[heap];
}

HeapBlock *Heap_GetEnd(s32 heap) {
    return gHeapEnd[heap];
}

s32 Heap_GetSize(s32 heap) {
    return gHeapSize[heap];
}

s32 Heap_GetUnk70(s32 heap) {
    return gHeapUnk70[heap];
}

s32 Heap_GetUnk78(s32 heap) {
    return gHeapUnk78[heap];
}
