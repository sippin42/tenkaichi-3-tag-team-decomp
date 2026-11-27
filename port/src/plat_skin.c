/*
 * Skins per fighter (part S1; the findings: tagteam_pc_port/SKIN_TEST_RECON.md "Parte 254" (the drawing-only overlay),
 * "Parte 300r" (per fighter) and "Parte S1"): the fight's table and where a fighter's skin is put.
 *
 * Every fighter reads its model into its OWN buffer (btl_obj.c BtlRes_*). A fighter that wears a skin for that model
 * file gets the skin's bytes over its copy right before the object first binds it (btl_obj.c BtlObj_Setup: binding
 * rewrites the copy's texture words in place, so a bound copy is left as it is). The file the game opens is never
 * changed, so the gameplay fingerprint is the disc's; nothing the fight computes reads the bytes a skin may change.
 * The table is copied from the pending one at the start of a fight's load (Port_Skin_Freeze, Battle_Load) and stays
 * until the fight is unloaded (Port_Skin_Thaw): a skin assigned meanwhile is for the next fight.
 * BT3_TRACE_SKINS=1: a line also for each bind that wears no skin (another file, already bound).
 * (Its variables are not part of the game's saved state: port/tools/make_state.py lists the files that are.)
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "plat_skin.h"

enum { MODEL_MAX = 0xCE000 /* BTL_RES_MODEL_SIZE */, MESH_FIRST = 4, MESH_LAST = 0x11, TEX_ENTRY = 0xC, BODY = 3, SEG_MAX = 64 };
enum { A_NO, A_TEXTURE, A_TEX0, A_UV, A_FACE }; /* what a byte of the model is to the check: may it change, and as what */
#define VIF_TEX 0x6C058000u /* MdlTex_RebaseChain's marks (src/sys/gfxm_e_c.c) */
#define VIF_END 0x70000000u
#define FILE_CHARA 0x590    /* BTL_FILE_CHARA */

typedef struct Buf {
    const uint8_t *d;
    size_t n;
} Buf;

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* ===================================================================================================== the tables */

extern long Port_GameFileSize(int id);                                  /* plat_file.c: the file the game would read */
extern int Port_GameFileReadAt(int id, long offset, void *buf, int bytes);
extern unsigned gPortVBlanks;

typedef struct SkinFile {
    int fileId;     /* FILE_CHARA + 10 * character + costume, + 4 torn clothes */
    uint8_t *skin;  /* the checked skin: what is put over the fighter's copy */
    uint8_t *base;  /* the game's file it was checked against: the copy must hold exactly this when it is put */
    size_t n;
    char note[160];
    int warned;     /* (the log says once that a copy did not hold the file checked) */
} SkinFile;

typedef struct Skin {
    int refs;
    int baseChara, baseCostume;
    char label[64];
    int count;
    SkinFile file[PORT_SKIN_FILES];
} Skin;

static Skin *sPending[PORT_SKIN_FIGHTERS]; /* what the callers assigned */
static Skin *sActive[PORT_SKIN_FIGHTERS];  /* the fight's, frozen at its load */
static int sFrozen, sActiveAny, sOwner = -1, sTrace = -1;
static volatile int sLock;

static void lock(void) {
    while (__sync_lock_test_and_set(&sLock, 1)) {
    }
}
static void unlock(void) { __sync_lock_release(&sLock); }

static int trace(void) {
    if (sTrace < 0) {
        const char *t = getenv("BT3_TRACE_SKINS");
        sTrace = t != NULL && atoi(t) != 0;
    }
    return sTrace;
}

/* (under the lock, or with the skin no longer reachable) */
static void unref(Skin *s) {
    int i;
    if (s == NULL || --s->refs > 0) {
        return;
    }
    for (i = 0; i < s->count; i++) {
        free(s->file[i].skin);
        free(s->file[i].base);
    }
    free(s);
}

/* ===================================================================================================== the fight */


void Port_Skin_Freeze(void) {
    int f, was;

    lock();
    was = sFrozen;
    if (!sFrozen) {
        sFrozen = 1;
        sActiveAny = 0;
        for (f = 0; f < PORT_SKIN_FIGHTERS; f++) {
            unref(sActive[f]);
            sActive[f] = sPending[f];
            if (sActive[f] != NULL) {
                sActive[f]->refs++;
                sActiveAny = 1;
            }
        }
    }
    unlock();
    for (f = 0; f < PORT_SKIN_FIGHTERS && !was; f++) {
        if (sActive[f] != NULL) {
            int i;
            fprintf(stderr, "bt3: skins: this fight's table: fighter %d wears '%s' (for character %d costume %d) on model file%s", f, sActive[f]->label,
                    sActive[f]->baseChara, sActive[f]->baseCostume, sActive[f]->count > 1 ? "s" : "");
            for (i = 0; i < sActive[f]->count; i++) {
                fprintf(stderr, " 0x%X", (unsigned)sActive[f]->file[i].fileId);
            }
            fprintf(stderr, "\n");
        }
    }
}

void Port_Skin_Thaw(void) {
    int f;
    lock();
    for (f = 0; f < PORT_SKIN_FIGHTERS; f++) {
        unref(sActive[f]);
        sActive[f] = NULL;
    }
    sFrozen = 0;
    sActiveAny = 0;
    sOwner = -1;
    unlock();
}

int Port_Skin_Active(void) { return sFrozen && sActiveAny; }

void Port_Skin_SetObjectOwner(int fighter) { sOwner = fighter; }

int Port_Skin_ObjectOwner(void) { return sOwner; }

/* Fighter `fighter`'s own copy of model file `fileId` (`size` bytes at `buf`, the game's memory) is about to be bound
   (btl_obj.c BtlObj_Setup): its skin for that file goes over it, when it has one and the copy is still the file that
   was checked (not bound yet: binding rewrites its texture words in place). */
void Port_Skin_Apply(int fighter, int fileId, void *buf, int size) {
    Skin *s;
    SkinFile *sf = NULL;
    uint8_t *b = buf;
    struct timespec t0, t1;
    int i;

    if (!Port_Skin_Active() || fighter < 0 || fighter >= PORT_SKIN_FIGHTERS || buf == NULL) {
        return;
    }
    s = sActive[fighter];
    for (i = 0; s != NULL && i < s->count; i++) {
        if (s->file[i].fileId == fileId) {
            sf = &s->file[i];
        }
    }
    if (sf == NULL) {
        if (trace()) {
            fprintf(stderr, "bt3: skins: blank %u: fighter %d binds model file 0x%X as the game's (no skin for it)\n", gPortVBlanks, fighter, (unsigned)fileId);
        }
        return;
    }
    clock_gettime(CLOCK_MONOTONIC, &t0);
    if (size < 0 || (size_t)size < sf->n) {
        if (!sf->warned++) {
            fprintf(stderr, "bt3: skins: fighter %d: the copy of model file 0x%X is shorter than the file checked: drawn as the game's\n", fighter,
                    (unsigned)fileId);
        }
        return;
    }
    {   /* bound already (the game binds the same copy again, e.g. twice at the start): the skin is in place or not, as the
           first bind left it */
        uint32_t o3 = rd32(b + 12) & ~3u;
        if ((size_t)o3 + 0x10 <= sf->n && (rd32(b + o3 + 0xC) >> 31) != 0) {
            if (trace()) {
                fprintf(stderr, "bt3: skins: blank %u: fighter %d's copy of model file 0x%X is bound already: left as it is\n", gPortVBlanks, fighter,
                        (unsigned)fileId);
            }
            return;
        }
    }
    if (memcmp(b, sf->base, sf->n) != 0) {
        if (!sf->warned++) {
            fprintf(stderr, "bt3: skins: fighter %d: the copy of model file 0x%X is not the file checked: drawn as the game's\n", fighter, (unsigned)fileId);
        }
        return;
    }
    memcpy(b, sf->skin, sf->n);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    {   /* (whole numbers only: no 64-bit integer to floating point conversion in this program) */
        int us = (int)(t1.tv_sec - t0.tv_sec) * 1000000 + (int)((t1.tv_nsec - t0.tv_nsec) / 1000);
        fprintf(stderr, "bt3: skins: blank %u: fighter %d wears '%s' on its own copy of model file 0x%X (%s) in %d.%03d ms\n", gPortVBlanks, fighter,
                s->label, (unsigned)fileId, sf->note, us / 1000, us % 1000);
    }
}
