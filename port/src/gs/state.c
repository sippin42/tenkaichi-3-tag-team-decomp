/*
 * The game's state as one number: a checksum of everything the game itself owns in memory. For online play two
 * machines have to stay bit for bit the same; this is how that is checked, first of all between two runs on one
 * machine.
 *
 * What it covers: the game's global variables (the address ranges port/tools/make_state.py took from the linker's
 * map, in <program>.mem next to the program), the game's heap and the scratchpad. Not covered: the port's own
 * memory (renderer, sound, input), and the game thread's stack and registers.
 *
 *   BT3_HASH=<file>       one line per vertical blank: its number, the checksum of everything, and during a fight
 *                         the checksum of the fight's own values (health, positions, clock, generator) and
 *                         the values themselves
 *   BT3_HASH_AT=<n>       at that vertical blank, also <file>.pages (a checksum per 4 KB of every region) and
 *                         <file>.dump (the regions themselves), for finding WHERE two runs differ
 *                         (port/tools/compare_hash.py)
 *
 * The numbers of two runs of the SAME program can be compared. Not those of different builds: the state holds
 * addresses of functions and variables, which differ from build to build.
 */
#include <SDL3/SDL.h>
#ifdef __APPLE__
#include <mach-o/dyld.h> /* _NSGetExecutablePath */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif
#define XXH_INLINE_ALL
#include "../../third_party/xxhash/xxhash.h"
#include "gs_internal.h"
#include "../port_addr.h"

extern void Port_HeapRegion(uint8_t **base, uint32_t *size); /* plat_mem.c */

int gPortResim; /* gs_internal.h: frames are being re-run, without picture or sound */

#define MAX_REGIONS 64
static struct { const uint8_t *p; size_t n; const char *what; } sRegion[MAX_REGIONS];
static int sRegions = -1;
static int sListed; /* the list of the game's variables was found: without it a saved state is not whole */

static void regions_init(void) {
    char exe[1024], path[1100];
    uint8_t *heap;
    uint32_t heapSize;
    FILE *fp;
#ifdef _WIN32
    long n = (long)GetModuleFileNameA(NULL, exe, sizeof(exe) - 1);
#elif defined(__APPLE__)
    uint32_t cap = sizeof(exe) - 1;
    long n = _NSGetExecutablePath(exe, &cap) == 0 ? (long)strlen(exe) : -1;
#else
    long n = (long)readlink("/proc/self/exe", exe, sizeof(exe) - 1);
#endif

    sRegions = 0;
    if (n > 0 && n < (long)sizeof(exe) - 1) {
        unsigned long long a, size;
        exe[n] = '\0';
        snprintf(path, sizeof(path), "%s.mem", exe);
        fp = fopen(path, "r");
        if (fp == NULL) {
            fprintf(stderr, "bt3: state: %s is missing (written by port/tools/make_state.py at link time)\n", path);
        } else {
            /* The list's first two lines say which program it was made for: "0 <address of gPortResim>" and
               "1 <address of gPortVBlanks>" there. A list of another release (seen on Windows: a new .exe put
               next to the old files) names addresses that are something else here, code among them, and the
               first state put back was written over that: a crash at the start of an online match. */
            extern unsigned gPortVBlanks; /* plat_stub.c */
            int marks = 0;
            while (sRegions < MAX_REGIONS - 2 && fscanf(fp, "%llx %llx", &a, &size) == 2) {
                if (a < 2) {
#ifdef __APPLE__ /* (the list holds game addresses: offsets in the window, port_addr.h) */
                    marks += size == Port_Addr(a == 0 ? (const void *)&gPortResim : (const void *)&gPortVBlanks);
#else
                    marks += (uintptr_t)size == (a == 0 ? (uintptr_t)&gPortResim : (uintptr_t)&gPortVBlanks);
#endif
                    continue;
                }
#ifdef __APPLE__
                sRegion[sRegions].p = (const uint8_t *)Port_Ptr((uint32_t)a);
#else
                sRegion[sRegions].p = (const uint8_t *)(uintptr_t)a;
#endif
                sRegion[sRegions].n = (size_t)size;
                sRegion[sRegions].what = "globals";
                sRegions++;
            }
            fclose(fp);
            if (marks != 2) {
                extern void Port_UiNotice(const char *text);
                fprintf(stderr, "bt3: state: %s is not this program's (it is from another release). Online play starts the slow way and "
                                "without rollback. Copy ALL the files of a release, not only the program.\n", path);
                Port_UiNotice("Files of two different releases are mixed: copy all the files of the release, not only the program.");
                sRegions = 0;
            }
            sListed = sRegions > 0;
        }
    }
    Port_HeapRegion(&heap, &heapSize);
    sRegion[sRegions].p = heap;
    sRegion[sRegions].n = heapSize;
    sRegion[sRegions].what = "heap";
    sRegions++;
    sRegion[sRegions].p = (const uint8_t *)Port_Ptr(0x70000000u);
    sRegion[sRegions].n = 0x4000;
    sRegion[sRegions].what = "scratchpad";
    sRegions++;
}

/* (part 231) The game's variables as the state lists them (the .mem list; not the heap, not the scratchpad): range i
   (0..) in *p / *n; 0 past the last. For the select's View 2 (src/menu/menu_h_b.c V4_Game*), which keeps its own copy of
   the ones it writes. */
int Port_StateGlobals(int i, unsigned char **p, unsigned *n) {
    int k, seen = 0;
    if (sRegions < 0) {
        regions_init();
    }
    for (k = 0; k < sRegions; k++) {
        if (strcmp(sRegion[k].what, "globals") == 0 && seen++ == i) {
            *p = (unsigned char *)sRegion[k].p;
            *n = (unsigned)sRegion[k].n;
            return 1;
        }
    }
    return 0;
}

/* (part 231) A presentation-only module's OWN copy of the game's variables it writes (the select's View 2, src/menu/
   menu_h_b.c). Such a module runs the game's battle modules (objects, camera, stage, scene) on memory of the port, but
   their pointers and their other variables are the game's variables: left there between its calls, they were in every
   saved state, and a rollback (gs/net.c) put back the values of a blank before View 2 started or swapped its stage
   while View 2's own memory (PORT_HOST) stayed as it was: the scene was drawn with a NULL camera (gOrbitCam) or stage
   (gBtlStage). Now, around each of its calls:
     Port_GameOwnIn(learn)   the game's values of the variables are kept, the module's own values are put in;
     Port_GameOwnOut(learn)  the module's values are kept, the game's are put back. With learn = 1 every byte of the
                             game's variables that the call changed becomes one of the module's (so nothing has to be
                             listed by hand: whatever the battle modules' set-up writes is found).
   Between its calls the game's variables hold the game's own values only: a saved state, its checksum, a rollback and a
   copy showing View 1 see the same thing. Port_GameOwnReset forgets everything (the module started or ended). The
   module's values are host memory (malloc), not the game's state. */
static struct {
    int ready, regions;
    uint8_t *at[MAX_REGIONS];
    size_t len[MAX_REGIONS], off[MAX_REGIONS], total;
    uint8_t *pre, *mine, *own; /* the game's values at the call's start, the module's values, 1 = the module's byte */
    uint32_t *span;            /* the module's bytes as runs: offset, length pairs */
    size_t spans, spanCap, owned;
    int dirty, trace;
} sOwn2;

static uint8_t *own_at(size_t o) {
    int r;
    for (r = sOwn2.regions - 1; r > 0 && sOwn2.off[r] > o; r--) {
    }
    return sOwn2.at[r] + (o - sOwn2.off[r]);
}

static void own_spans(void) {
    size_t i = 0, t = sOwn2.total;
    sOwn2.spans = 0;
    while (i < t) {
        size_t j;
        int r;
        if (!sOwn2.own[i]) {
            i++;
            continue;
        }
        for (r = sOwn2.regions - 1; r > 0 && sOwn2.off[r] > i; r--) {
        }
        for (j = i; j < t && sOwn2.own[j] && j < sOwn2.off[r] + sOwn2.len[r]; j++) { /* (a run never crosses a range) */
        }
        if (sOwn2.spans == sOwn2.spanCap) {
            sOwn2.spanCap = sOwn2.spanCap != 0 ? sOwn2.spanCap * 2 : 1024;
            sOwn2.span = realloc(sOwn2.span, sizeof(uint32_t) * 2 * sOwn2.spanCap);
        }
        sOwn2.span[sOwn2.spans * 2] = (uint32_t)i;
        sOwn2.span[sOwn2.spans * 2 + 1] = (uint32_t)(j - i);
        sOwn2.spans++;
        i = j;
    }
    sOwn2.dirty = 0;
}

static int own_init(void) {
    unsigned char *p;
    unsigned n;
    if (sOwn2.ready) {
        return sOwn2.ready > 0;
    }
    sOwn2.ready = -1;
    while (sOwn2.regions < MAX_REGIONS && Port_StateGlobals(sOwn2.regions, &p, &n)) {
        sOwn2.at[sOwn2.regions] = p;
        sOwn2.len[sOwn2.regions] = n;
        sOwn2.off[sOwn2.regions] = sOwn2.total;
        sOwn2.total += n;
        sOwn2.regions++;
    }
    {   /* (part 233) and the scratchpad (16 KB of the game's state: the matrix code of the modules' set-up writes there;
           measured: a blank with View 2's start or end, run again without it, ended with another state hash) */
        int k;
        for (k = 0; k < sRegions && sOwn2.regions > 0 && sOwn2.regions < MAX_REGIONS; k++) {
            if (strcmp(sRegion[k].what, "scratchpad") == 0) {
                sOwn2.at[sOwn2.regions] = (uint8_t *)sRegion[k].p;
                sOwn2.len[sOwn2.regions] = sRegion[k].n;
                sOwn2.off[sOwn2.regions] = sOwn2.total;
                sOwn2.total += sRegion[k].n;
                sOwn2.regions++;
            }
        }
    }
    if (sOwn2.regions == 0) {
        fprintf(stderr, "bt3: v2own: the list of the game's variables is missing: View 2 keeps no copy of its own\n");
        return 0;
    }
    sOwn2.pre = malloc(sOwn2.total);
    sOwn2.mine = malloc(sOwn2.total);
    sOwn2.own = calloc(1, sOwn2.total);
    sOwn2.trace = getenv("BT3_TRACE_V2OWN") != NULL ? atoi(getenv("BT3_TRACE_V2OWN")) : 0;
    if (sOwn2.pre == NULL || sOwn2.mine == NULL || sOwn2.own == NULL) {
        return 0;
    }
    sOwn2.ready = 1;
    return 1;
}

/* (part 233) The frame's display list READS some of the module's variables later than its drawing: a REF tag sends data
   that lives in the game's variables (the stage's depth tint, its fog ramp and glare tables: GfxClutWork, sent by
   reference) when the list is handed to the renderer (Dma_Flush, after the vertical blank), and by then
   Port_GameOwnOut has put the game's values back. Measured: View 2's depth tint went out with the table the game
   had left there (zero after the boot: the module's own tint lost; after a fight: the fight's stage tint, the user's
   "fondo brilloso" of the second select). While a list holding the module's drawing is handed over (Lend 1 at the
   drawing's end, 0 once handed over: gs_core.c Port_GsVif1Chain), Port_GameOwnRef gives the renderer the bytes as
   the module left them for every referenced block that holds bytes of its own (the game's for the others). */
/* (part 233) The scratchpad (game state) kept / put back around a drawing that must leave nothing of it there. */
void Port_ScratchKeep(int restore) {
    static uint8_t keep[0x4000];
    uint8_t *s = (uint8_t *)Port_Ptr(0x70000000u);
    if (restore) {
        memcpy(s, keep, sizeof(keep));
    } else {
        memcpy(keep, s, sizeof(keep));
    }
}

static int sOwnLent;
static unsigned sOwnLentBlank; /* (part dibujo16) the blank View 2 last drew in (Lend 1), + 1; 0 never: Port_GsListStale */
static uint8_t *sOwnRefBufs[2];
static size_t sOwnRefCaps[2];
void Port_GameOwnLend(int on) {
    sOwnLent = on;
    if (on) { /* (part dibujo16) View 2 has drawn into this blank's list: Port_GsListStale */
        extern unsigned gPortVBlanks;
        sOwnLentBlank = gPortVBlanks + 1;
    }
}
/* `slot` 0 / 1: two results can be in use at once (a tag and the block it refers to); each stays valid until the next
   call with the same slot. NULL: nothing of the module's in that block, read the memory itself. */
const void *Port_GameOwnRef(const void *p, size_t n, int slot) {
    const uint8_t *a = p;
    int r;
#define sOwnRefBuf sOwnRefBufs[slot & 1]
#define sOwnRefCap sOwnRefCaps[slot & 1]
    if (!sOwnLent || sOwn2.ready <= 0 || sOwn2.spans == 0 || n == 0) {
        return NULL;
    }
    for (r = 0; r < sOwn2.regions; r++) {
        if (a >= sOwn2.at[r] && a < sOwn2.at[r] + sOwn2.len[r]) {
            size_t o = sOwn2.off[r] + (size_t)(a - sOwn2.at[r]), k, inRegion = sOwn2.len[r] - (size_t)(a - sOwn2.at[r]);
            size_t m = n < inRegion ? n : inRegion;
            int any = 0;
            for (k = 0; k < m && !any; k++) {
                any = sOwn2.own[o + k];
            }
            if (!any) {
                return NULL;
            }
            if (n > sOwnRefCap) {
                sOwnRefCap = n * 2;
                sOwnRefBuf = realloc(sOwnRefBuf, sOwnRefCap);
            }
            memcpy(sOwnRefBuf, a, n);
            for (k = 0; k < m; k++) {
                if (sOwn2.own[o + k]) {
                    sOwnRefBuf[k] = sOwn2.mine[o + k];
                }
            }
            return sOwnRefBuf;
        }
    }
    return NULL;
#undef sOwnRefBuf
#undef sOwnRefCap
}

/* (part 233, testing) BT3_TRACE_V2BEGIN=<folder>: the game's variables as View 2 finds them at each start, to
   <folder>/v2begin_<n>.bin (the .mem list's ranges one after the other) and their addresses to v2begin.ranges. */
void Port_GameOwnDump(void) {
    static int n;
    const char *dir = getenv("BT3_TRACE_V2BEGIN");
    char path[700];
    FILE *fp;
    int r;
    if (dir == NULL || !own_init()) {
        return;
    }
    snprintf(path, sizeof(path), "%s/v2begin_%d.bin", dir, ++n);
    fp = fopen(path, "wb");
    if (fp != NULL) {
        for (r = 0; r < sOwn2.regions; r++) {
            fwrite(sOwn2.at[r], 1, sOwn2.len[r], fp);
        }
        fclose(fp);
    }
    snprintf(path, sizeof(path), "%s/v2begin.ranges", dir);
    fp = fopen(path, "w");
    if (fp != NULL) {
        for (r = 0; r < sOwn2.regions; r++) {
            fprintf(fp, "%llx %llx\n", (unsigned long long)(uintptr_t)sOwn2.at[r], (unsigned long long)sOwn2.len[r]);
        }
        fclose(fp);
    }
    fprintf(stderr, "bt3: v2own: the game's variables at View 2's start %d written (%s)\n", n, dir);
}

void Port_GameOwnReset(void) {
    if (!own_init()) {
        return;
    }
    if (sOwn2.trace && sOwn2.owned != 0) {
        fprintf(stderr, "bt3: v2own: forgotten: %u bytes in %u runs\n", (unsigned)sOwn2.owned, (unsigned)sOwn2.spans);
    }
    memset(sOwn2.own, 0, sOwn2.total);
    sOwn2.spans = sOwn2.owned = 0;
    sOwn2.dirty = 0;
}

void Port_GameOwnIn(int learn) {
    size_t s;
    int r;
    if (!own_init()) {
        return;
    }
    if (learn) {
        for (r = 0; r < sOwn2.regions; r++) {
            memcpy(sOwn2.pre + sOwn2.off[r], sOwn2.at[r], sOwn2.len[r]);
        }
    }
    for (s = 0; s < sOwn2.spans; s++) {
        uint32_t o = sOwn2.span[s * 2], n = sOwn2.span[s * 2 + 1];
        uint8_t *m = own_at(o);
        if (!learn) {
            memcpy(sOwn2.pre + o, m, n);
        }
        memcpy(m, sOwn2.mine + o, n);
    }
}

/* (part 233) Bytes never taken as the module's (Port_GameOwnOut's learning skips them): the display list's cursor, which
   the module's drawing moves on and the rest of the frame's list must find moved. */
static struct { const uint8_t *p; size_t n; } sOwnSkip[4];
static int sOwnSkips;
void Port_GameOwnSkip(const void *p, size_t n) {
    int k;
    for (k = 0; k < sOwnSkips; k++) {
        if (sOwnSkip[k].p == p) {
            return;
        }
    }
    if (sOwnSkips < 4) {
        sOwnSkip[sOwnSkips].p = p;
        sOwnSkip[sOwnSkips].n = n;
        sOwnSkips++;
    }
}
static int own_skipped(const uint8_t *a) {
    int k;
    for (k = 0; k < sOwnSkips; k++) {
        if (a >= sOwnSkip[k].p && a < sOwnSkip[k].p + sOwnSkip[k].n) {
            return 1;
        }
    }
    return 0;
}

/* `what` names the call for BT3_TRACE_V2OWN (1: a line per call that took new bytes; 2: also each new run's address,
   to be looked up in the build's map file; 3: with learn = 0, also the bytes such a call changed that stay the game's) */
void Port_GameOwnOut(int learn, const char *what) {
    size_t s, added = 0;
    int r;
    if (!own_init()) {
        return;
    }
    if (learn || sOwn2.trace >= 3) {
        for (r = 0; r < sOwn2.regions; r++) {
            const uint8_t *a = sOwn2.at[r], *b = sOwn2.pre + sOwn2.off[r];
            size_t n = sOwn2.len[r], i = 0;
            while (i < n) {
                size_t j;
                if (n - i >= 8 && memcmp(a + i, b + i, 8) == 0) {
                    i += 8;
                    continue;
                }
                if (a[i] == b[i] || sOwn2.own[sOwn2.off[r] + i] || (sOwnSkips && own_skipped(a + i))) {
                    i++;
                    continue;
                }
                for (j = i; j < n && a[j] != b[j] && !sOwn2.own[sOwn2.off[r] + j] && !(sOwnSkips && own_skipped(a + j)); j++) {
                }
                if (sOwn2.trace >= 2 || (!learn && sOwn2.trace >= 3)) {
                    fprintf(stderr, "bt3: v2own: %s: %s %p +%u\n", what, learn ? "new" : "stays the game's", (void *)(a + i), (unsigned)(j - i));
                }
                if (learn) {
                    memset(sOwn2.own + sOwn2.off[r] + i, 1, j - i);
                    added += j - i;
                    sOwn2.dirty = 1;
                }
                i = j;
            }
        }
        if (sOwn2.dirty) {
            own_spans();
        }
        sOwn2.owned += added;
        if (added != 0 && sOwn2.trace) {
            fprintf(stderr, "bt3: v2own: %s: %u new bytes; the module's own now %u bytes in %u runs\n", what, (unsigned)added,
                    (unsigned)sOwn2.owned, (unsigned)sOwn2.spans);
        }
    }
    for (s = 0; s < sOwn2.spans; s++) {
        uint32_t o = sOwn2.span[s * 2], n = sOwn2.span[s * 2 + 1];
        uint8_t *m = own_at(o);
        memcpy(sOwn2.mine + o, m, n);
        memcpy(m, sOwn2.pre + o, n);
    }
}

uint64_t Port_StateHash(void) {
    XXH3_state_t st;
    int i;

    if (sRegions < 0) {
        regions_init();
    }
    XXH3_64bits_reset(&st);
    for (i = 0; i < sRegions; i++) {
        XXH3_64bits_update(&st, sRegion[i].p, sRegion[i].n);
    }
    return XXH3_64bits_digest(&st);
}

/* Called at every vertical blank (Port_Trace, headless.c). */
void Port_StateLog(unsigned vblank, const void *fight, unsigned fightSize) {
    static FILE *fp;
    static int mode = -1, at = -1;

    if (mode < 0) {
        const char *path = getenv("BT3_HASH");
        mode = 0;
        if (path != NULL && (fp = fopen(path, "w")) != NULL) {
            mode = 1;
            at = getenv("BT3_HASH_AT") != NULL ? atoi(getenv("BT3_HASH_AT")) : -1;
        }
    }
    if (mode != 1) {
        return;
    }
    /* blank, checksum of everything, checksum of the fight's own values (0 outside a fight) and those values */
    fprintf(fp, "%u %016llx %016llx", vblank, (unsigned long long)Port_StateHash(), fight != NULL ? (unsigned long long)XXH3_64bits(fight, fightSize) : 0ull);
    if (fight != NULL) {
        const int *w = fight;
        fprintf(fp, " hp %d %d pos %08x %08x %08x  %08x %08x %08x clock %d rnd %08x%08x", w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[11], w[10]);
    }
    {
        extern long Port_PadPlayPos(void); /* plat_stub.c: how far a pad recording has been played */
        long pos = Port_PadPlayPos();
        if (pos >= 0) {
            fprintf(fp, " pad %ld", pos);
        }
    }
    fputc('\n', fp);
    if ((int)vblank == at) {
        char path[1100];
        FILE *pg;
        int i;
        snprintf(path, sizeof(path), "%s.pages", getenv("BT3_HASH"));
        pg = fopen(path, "w");
        if (pg != NULL) {
            for (i = 0; i < sRegions; i++) {
                size_t off;
                for (off = 0; off < sRegion[i].n; off += 4096) {
                    size_t n = sRegion[i].n - off < 4096 ? sRegion[i].n - off : 4096;
                    fprintf(pg, "%s %llx %016llx\n", sRegion[i].what, (unsigned long long)(uintptr_t)(sRegion[i].p + off),
                            (unsigned long long)XXH3_64bits(sRegion[i].p + off, n));
                }
            }
            fclose(pg);
        }
        /* and <file>.dump: the regions themselves, each after a line "what address size", for a byte-wise look */
        snprintf(path, sizeof(path), "%s.dump", getenv("BT3_HASH"));
        pg = fopen(path, "wb");
        if (pg != NULL) {
            for (i = 0; i < sRegions; i++) {
                fprintf(pg, "%s %llx %llx\n", sRegion[i].what, (unsigned long long)(uintptr_t)sRegion[i].p, (unsigned long long)sRegion[i].n);
                fwrite(sRegion[i].p, 1, sRegion[i].n, pg);
            }
            fclose(pg);
        }
        fflush(fp);
    }
    if (vblank % 600 == 0) {
        fflush(fp);
    }
}

/* ---------------------------------------------------------------------------------------------------------------
 * Saving and restoring the game's state, and the test of it. (The 64-bit programs: Linux and Windows.)
 *
 * A snapshot is: the regions the checksum covers, the port's own memory that belongs to the game's state
 * (Port_StateExtra), the used part of the game thread's stack, and the processor's registers at the moment of
 * saving. Restoring copies all of it back and continues from the moment of saving: the function that saved
 * returns a second time. The copy back is done from another stack (the game thread's own is being overwritten).
 *
 *   BT3_SYNCTEST=1   every vertical blank: save; run to the next blank; note the checksum; restore; run to the
 *                    next blank AGAIN; compare. A game that cannot be rewound and replayed to the same state shows
 *                    here, with the place in memory that came out differently. Every frame runs twice.
 *                    (=<n>: start at blank n.)
 *   BT3_SYNCTEST_DEPTH=<n>  rewind n blanks at a time instead of one (up to 64): save, run n blanks noting each
 *                    one's checksum, restore, run the n again and compare each. What online play does when an
 *                    input arrives late: several frames are undone and replayed.
 * ------------------------------------------------------------------------------------------------------------- */
#if defined(__x86_64__) || defined(__APPLE__)
#ifdef __APPLE__
/* macOS: as on Windows, the registers are kept with a setjmp (the C library's, without the signal mask: macOS has
   no ucontext functions on arm64) and the copy back runs on another stack through the port's stack switch. */
#include <setjmp.h>
extern void Port_CallOnStack(void (*fn)(void), void *top);
#elif defined(_WIN32)
/* Windows: the registers are kept with the compiler's own minimal setjmp (frame, stack pointer and the place to
   continue; everything else counts as lost over it, which is what a restore is), and the copy back runs on another
   stack through the port's stack switch (plat_mem.c). */
extern void Port_CallOnStack(void (*fn)(void), void *top);
#else
#include <ucontext.h>
#endif

extern int Port_StateExtra(void **p, size_t *n, int max); /* plat_mem.c */
extern uint8_t *Port_GameStackTop(void);
extern long Port_PadPlayPos(void);                         /* plat_stub.c */
extern void Port_PadPlaySeek(long pos);

#define MAX_PARTS (MAX_REGIONS + 8)
typedef struct Snapshot {
    struct { uint8_t *at; size_t n; uint8_t *copy; size_t cap; } part[MAX_PARTS];
    int parts;
#ifdef __APPLE__
    jmp_buf jb;
#elif defined(_WIN32)
    void *jb[5];
#else
    ucontext_t ctx;
#endif
    long padPos;
    volatile int loaded;
    uint64_t guard; /* (part 183) read from a file: the stack guard the saving program's frames hold (Linux), 0 none */
} Snapshot;

/* (part 183) The stack protector's guard of this thread (x86-64 Linux, glibc: %fs:0x28; the Windows build has no stack
   protector). A snapshot read from a file brings back the stack frames of another program run, which hold that run's
   guard: the game's thread takes it over when the snapshot is put back, or the first of those functions to return ends
   the program ("stack smashing detected"). */
#if defined(__x86_64__) && defined(__linux__)
static uint64_t guard_get(void) {
    uint64_t v;
    __asm__ volatile("movq %%fs:0x28, %0" : "=r"(v));
    return v;
}
static void guard_set(uint64_t v) {
    __asm__ volatile("movq %0, %%fs:0x28" : : "r"(v) : "memory");
}
#else
static uint64_t guard_get(void) {
    return 0;
}
static void guard_set(uint64_t v) {
    (void)v;
}
#endif

static void part_save(Snapshot *s, uint8_t *at, size_t n) {
    int k = s->parts++;
    if (s->part[k].cap < n) {
        free(s->part[k].copy);
        s->part[k].copy = malloc(n + 4096);
        s->part[k].cap = n + 4096;
    }
    s->part[k].at = at;
    s->part[k].n = n;
    memcpy(s->part[k].copy, at, n);
}

/* Returns 0 after saving, 1 when it returns the second time (the state was restored). */
static int sSaveSmall; /* state_save leaves out the regions the page tracking covers (the roll ring keeps those) */
static int tracked_part(const uint8_t *p);

static volatile int sResumed; /* (part 183, Linux) set by the loader just before it continues at the save */

static int __attribute__((noinline)) state_save(Snapshot *s) {
    void *xp[8];
    size_t xn[8];
    uint8_t *sp = (uint8_t *)__builtin_frame_address(0) - 1024, *top = Port_GameStackTop();
    int i, extra;

    if (sRegions < 0) {
        regions_init();
    }
    s->parts = 0;
    for (i = 0; i < sRegions; i++) {
        if (!(sSaveSmall && tracked_part(sRegion[i].p))) {
            part_save(s, (uint8_t *)sRegion[i].p, sRegion[i].n);
        }
    }
    extra = Port_StateExtra(xp, xn, 8);
    for (i = 0; i < extra; i++) {
        if (!(sSaveSmall && tracked_part(xp[i]))) {
            part_save(s, xp[i], xn[i]);
        }
    }
    s->padPos = Port_PadPlayPos();
    s->loaded = 0;
    part_save(s, sp, (size_t)(top - sp)); /* the stack last: this frame's own contents as they are now */
#ifdef __APPLE__
    if (_setjmp(s->jb) != 0) {
        return 1;
    }
    return 0;
#elif defined(_WIN32)
    if (__builtin_setjmp(s->jb) != 0) {
        return 1;
    }
    return 0;
#else
    /* (part 183) told by a variable of this program, not by the snapshot: after a snapshot read from a file the frame
       holds the saving run's pointer to its own snapshot */
    sResumed = 0;
    getcontext(&s->ctx);
    if (sResumed) {
        sResumed = 0;
        return 1;
    }
    return 0;
#endif
}

static Snapshot *sLoading;
#if !defined(_WIN32) && !defined(__APPLE__)
static ucontext_t sLoaderCtx;
#endif

static void loader(void) {
    Snapshot *s = sLoading;
    int k;
    for (k = 0; k < s->parts; k++) {
        memcpy(s->part[k].at, s->part[k].copy, s->part[k].n);
    }
    Port_PadPlaySeek(s->padPos);
    s->loaded = 1;
    sResumed = 1;
    if (s->guard != 0 && s->guard != guard_get()) { /* (part 183: a snapshot of another program run) */
        guard_set(s->guard);
    }
#ifdef __APPLE__
    _longjmp(s->jb, 1);
#elif defined(_WIN32)
    __builtin_longjmp(s->jb, 1);
#else
    setcontext(&s->ctx);
#endif
}

static void roll_forget(void);

static void state_load(Snapshot *s) {
    static uint8_t *stack;
    if (stack == NULL) {
        stack = malloc(1 << 20);
    }
    roll_forget();
    sLoading = s;
#if defined(_WIN32) || defined(__APPLE__)
    Port_CallOnStack(loader, stack + (1 << 20) - 64); /* (does not come back: the loader continues at the save) */
#else
    getcontext(&sLoaderCtx);
    sLoaderCtx.uc_stack.ss_sp = stack;
    sLoaderCtx.uc_stack.ss_size = 1 << 20;
    sLoaderCtx.uc_link = NULL;
    makecontext(&sLoaderCtx, loader, 0);
    setcontext(&sLoaderCtx);
#endif
}

/* a checksum of a snapshot's memory, the stack left out (the last part) */
static uint64_t parts_hash(void) {
    XXH3_state_t st;
    void *xp[8];
    size_t xn[8];
    int i, extra = Port_StateExtra(xp, xn, 8);
    XXH3_64bits_reset(&st);
    for (i = 0; i < sRegions; i++) {
        XXH3_64bits_update(&st, sRegion[i].p, sRegion[i].n);
    }
    for (i = 0; i < extra; i++) {
        XXH3_64bits_update(&st, xp[i], xn[i]);
    }
    return XXH3_64bits_digest(&st);
}

/* ---------------------------------------------------------------------------------------------------------------
 * The roll ring: a saved state per vertical blank, cheap enough to keep many (rollback).
 *
 * Nearly all of a state is the game's heap and the port's block region (30 MB and more), of which a blank changes
 * about one page in a hundred. So those two are not copied: the system is asked which pages were written
 * (Linux: the pages are read-only and the first write to one arrives here as a fault, which notes the page and
 * opens it; Windows: the regions are allocated with write tracking and GetWriteWatch lists the pages), a copy of
 * both regions as of the latest save is kept (the shadow), and at each save the pages written since the save
 * before go, as they were then (from the shadow), to that earlier save's own list. Going back k saves: the pages
 * written since the latest save come back from the shadow, then each save's list is put back, newest first.
 * The small rest (the game's variables, the stack, the registers) is copied whole per save, as before.
 *
 * A read() into a read-only page does not fault, it fails: whatever lets the system write file data straight
 * into the game's memory calls Port_StateTouch first.
 * ------------------------------------------------------------------------------------------------------------- */
#ifdef __APPLE__
#define PG 16384u /* the page size of Apple Silicon: what mprotect works in */
#else
#define PG 4096u
#endif
#define ROLL_MAX 64

typedef struct Track { uint8_t *base, *shadow; uint32_t pages, first; } Track; /* first: its first global page number */
static Track sTrack[2];
static int sTracks, sTracking;
static uint32_t sTrackPages;       /* global page numbers in use */
static uint32_t *sDirty;           /* global page numbers written since the last collect */
static volatile uint32_t sDirtyCount;
static volatile uint8_t *sDirtyMark; /* per global page: in sDirty already */
static uint32_t *sStamp;           /* per global page: the save whose list holds it already */
static uint32_t sArenaPages;       /* pages of the block region in use at the last collect */

typedef struct Roll {
    Snapshot small;
    uint32_t *pg;
    uint8_t *data;
    uint32_t n, cap, id;
} Roll;
static Roll *sRoll[ROLL_MAX];
static int sRolls;
static uint32_t sRollId;

static int tracked_part(const uint8_t *p) {
    int t;
    for (t = 0; t < sTracks; t++) {
#ifdef __APPLE__
        if (p >= sTrack[t].base && p < sTrack[t].base + PG) { /* (the heap starts inside its first tracked page) */
#else
        if (p == sTrack[t].base) {
#endif
            return 1;
        }
    }
    return 0;
}

static inline uint8_t *page_at(uint32_t g, uint8_t **shadow) {
    Track *t = &sTrack[g >= sTrack[1].first && sTracks > 1];
    *shadow = t->shadow + (size_t)(g - t->first) * PG;
    return t->base + (size_t)(g - t->first) * PG;
}

static inline void dirty_note(uint32_t g) {
    if (!__atomic_exchange_n(&sDirtyMark[g], 1, __ATOMIC_SEQ_CST)) {
        sDirty[__atomic_fetch_add(&sDirtyCount, 1, __ATOMIC_SEQ_CST)] = g;
    }
}

#ifndef _WIN32
#include <signal.h>
#include <sys/mman.h>
static struct sigaction sOldSegv;
#ifdef __APPLE__
static struct sigaction sOldBus; /* macOS reports a write to a read-only page as SIGBUS */
#endif

static void on_write_fault(int sig, siginfo_t *si, void *uc) {
    uintptr_t a = (uintptr_t)si->si_addr;
    int t;
    for (t = 0; t < sTracks; t++) {
        uintptr_t b = (uintptr_t)sTrack[t].base;
        if (a >= b && a < b + (uintptr_t)sTrack[t].pages * PG) {
            uint32_t page = (uint32_t)((a - b) / PG);
            dirty_note(sTrack[t].first + page);
            mprotect((void *)(b + (uintptr_t)page * PG), PG, PROT_READ | PROT_WRITE);
            return;
        }
    }
    /* not ours: to whoever handled it before, or to the default (the write is tried again and ends the program) */
#ifdef __APPLE__
    struct sigaction *old = sig == SIGBUS ? &sOldBus : &sOldSegv;
    if (old->sa_flags & SA_SIGINFO) {
        old->sa_sigaction(sig, si, uc);
    } else if (old->sa_handler != SIG_DFL && old->sa_handler != SIG_IGN) {
        old->sa_handler(sig);
    } else {
        sigaction(sig, old, NULL);
    }
#else
    if (sOldSegv.sa_flags & SA_SIGINFO) {
        sOldSegv.sa_sigaction(sig, si, uc);
    } else if (sOldSegv.sa_handler != SIG_DFL && sOldSegv.sa_handler != SIG_IGN) {
        sOldSegv.sa_handler(sig);
    } else {
        sigaction(SIGSEGV, &sOldSegv, NULL);
    }
#endif
}

static void *shadow_alloc(size_t n) {
    void *p = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    return p == MAP_FAILED ? NULL : p;
}
#else
static void *shadow_alloc(size_t n) {
    return VirtualAlloc(NULL, n, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
}
#endif

/* A page of a tracked region is about to be written by other means than an ordinary store. */
static void touch_page(uint32_t g) {
    if (!sDirtyMark[g]) {
#ifndef _WIN32
        uint8_t *sh, *m = page_at(g, &sh);
        mprotect(m, PG, PROT_READ | PROT_WRITE);
#endif
        dirty_note(g);
    }
}

void Port_StateTouch(void *p, unsigned long n) {
    uintptr_t a = (uintptr_t)p;
    int t;
    if (!sTracking || n == 0) {
        return;
    }
    for (t = 0; t < sTracks; t++) {
        uintptr_t b = (uintptr_t)sTrack[t].base, e = b + (uintptr_t)sTrack[t].pages * PG;
        if (a + n > b && a < e) {
            uintptr_t lo = a < b ? b : a, hi = a + n > e ? e : a + n, q;
            for (q = (lo - b) / PG; q <= (hi - 1 - b) / PG; q++) {
                touch_page(sTrack[t].first + (uint32_t)q);
            }
        }
    }
}

static void track_start(void) {
    void *xp[8];
    size_t xn[8];
    uint8_t *heap;
    uint32_t heapSize;
    int extra, t;

    if (sRegions < 0) {
        regions_init();
    }
    Port_HeapRegion(&heap, &heapSize);
#ifdef __APPLE__
    /* the heap starts inside a 16 KB page (0x003BE000); the mapping starts on that page, and so does the tracking */
    heapSize += (uint32_t)((uintptr_t)heap & (PG - 1));
    heap -= (uintptr_t)heap & (PG - 1);
#endif
    sTrack[0].base = heap;
    sTrack[0].pages = heapSize / PG;
    sTrack[0].first = 0;
    sTracks = 1;
    sTrackPages = sTrack[0].pages;
    extra = Port_StateExtra(xp, xn, 8);
    if (extra >= 4) { /* the block region: all of its address range, used or not yet */
        extern uint32_t Port_LowRegionSize(void); /* plat_mem.c */
        sTrack[1].base = xp[3];
        sTrack[1].pages = Port_LowRegionSize() / PG;
        sTrack[1].first = sTrackPages;
        sTrackPages += sTrack[1].pages;
        sTracks = 2;
        sArenaPages = (uint32_t)((xn[3] + PG - 1) / PG);
    }
    sDirty = malloc(sizeof(uint32_t) * sTrackPages);
    sDirtyMark = calloc(1, sTrackPages);
    sStamp = calloc(sizeof(uint32_t), sTrackPages);
    for (t = 0; t < sTracks; t++) {
        size_t used = (size_t)(t == 0 ? sTrack[t].pages : sArenaPages) * PG;
        sTrack[t].shadow = shadow_alloc((size_t)sTrack[t].pages * PG);
        if (sTrack[t].shadow == NULL) {
            fprintf(stderr, "bt3: state: no memory for the copy of the game's memory\n");
            exit(2);
        }
        memcpy(sTrack[t].shadow, sTrack[t].base, used);
    }
#ifndef _WIN32
    {
        struct sigaction sa;
        memset(&sa, 0, sizeof(sa));
        sa.sa_sigaction = on_write_fault;
        sa.sa_flags = SA_SIGINFO | SA_NODEFER;
        sigemptyset(&sa.sa_mask);
        sigaction(SIGSEGV, &sa, &sOldSegv);
#ifdef __APPLE__
        sigaction(SIGBUS, &sa, &sOldBus);
#endif
        mprotect(sTrack[0].base, (size_t)sTrack[0].pages * PG, PROT_READ);
        if (sTracks > 1 && sArenaPages != 0) {
            mprotect(sTrack[1].base, (size_t)sArenaPages * PG, PROT_READ);
        }
    }
#else
    for (t = 0; t < sTracks; t++) {
        ResetWriteWatch(sTrack[t].base, (size_t)(t == 0 ? sTrack[t].pages : sArenaPages) * PG);
    }
#endif
    sTracking = 1;
}

/* The pages written since the last collect, into sDirty (each once). Returns how many. */
static uint32_t dirty_collect(void) {
    void *xp[8];
    size_t xn[8];
    uint32_t used = sArenaPages, g;

    if (sTracks > 1 && Port_StateExtra(xp, xn, 8) >= 4) {
        used = (uint32_t)((xn[3] + PG - 1) / PG);
    }
#ifdef _WIN32
    {
        static void **addr;
        int t;
        if (addr == NULL) {
            addr = malloc(sizeof(void *) * sTrackPages);
        }
        for (t = 0; t < sTracks; t++) {
            ULONG_PTR count = sTrackPages;
            DWORD gran = 0;
            size_t len = (size_t)(t == 0 ? sTrack[t].pages : (used > sArenaPages ? used : sArenaPages)) * PG;
            ULONG_PTR i;
            UINT rc = len != 0 ? GetWriteWatch(WRITE_WATCH_FLAG_RESET, sTrack[t].base, len, addr, &count, &gran) : 0;
            if (rc != 0) {
                static int said;
                if (!said++) {
                    fprintf(stderr, "bt3: state: the system does not list the written pages of %p + %u MB (error %lu)\n", (void *)sTrack[t].base,
                            (unsigned)(len >> 20), (unsigned long)GetLastError());
                }
            }
            if (len != 0 && rc == 0) {
                for (i = 0; i < count; i++) {
                    dirty_note(sTrack[t].first + (uint32_t)(((uintptr_t)addr[i] - (uintptr_t)sTrack[t].base) / PG));
                }
            }
        }
    }
#endif
    /* the block region grew: its new pages count as written (they were nothing before: the shadow's zeros) */
    for (g = sArenaPages; g < used; g++) {
        dirty_note(sTrack[1].first + g);
    }
    if (used > sArenaPages) {
        sArenaPages = used;
    }
    return sDirtyCount;
}

static int cmp_u32(const void *a, const void *b);

/* After a collect has been dealt with: nothing counts as written, every page is watched again. */
static void dirty_rearm(void) {
    uint32_t i, n = sDirtyCount;
#ifndef _WIN32
    /* read-only again, neighbours in one call (the list is in the order of the writes: sort it first) */
    uint32_t j;
    qsort(sDirty, n, sizeof(sDirty[0]), cmp_u32);
    for (i = 0; i < n; i = j) {
        uint8_t *sh, *m = page_at(sDirty[i], &sh);
        int second = sDirty[i] >= sTrack[1].first && sTracks > 1;
        for (j = i + 1; j < n && sDirty[j] == sDirty[j - 1] + 1 && (sDirty[j] >= sTrack[1].first && sTracks > 1) == second; j++) {
        }
        mprotect(m, (size_t)(j - i) * PG, PROT_READ);
    }
#endif
    for (i = 0; i < n; i++) {
        sDirtyMark[sDirty[i]] = 0;
    }
    sDirtyCount = 0;
}

/* A whole state is about to be put back by other means than roll_back (state_load): the ring's saves do not
   lead to it. (Its pages arrive as written at the next collect, and the shadow follows.) */
static int sRollLoading;
static void roll_forget(void) {
    if (!sRollLoading) {
        sRolls = 0;
    }
    sRollLoading = 0;
}

static int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

/* Saves the state as the newest of the ring. Returns 0 after saving, 1 when a roll_back has come back to it. */
static int __attribute__((noinline)) roll_save(void) {
    Roll *r, *prev;
    uint32_t i, n;
    int back;

    if (!sTracking) {
        track_start();
    }
    n = dirty_collect();
    prev = sRolls != 0 ? sRoll[sRolls - 1] : NULL;
    for (i = 0; i < n; i++) {
        uint32_t g = sDirty[i];
        uint8_t *sh, *m = page_at(g, &sh);
        if (prev != NULL && sStamp[g] != prev->id) { /* as the page was at the save before: into that save's list */
            if (prev->n == prev->cap) {
                prev->cap = prev->cap != 0 ? prev->cap * 2 : 256;
                prev->pg = realloc(prev->pg, sizeof(uint32_t) * prev->cap);
                prev->data = realloc(prev->data, (size_t)prev->cap * PG);
            }
            prev->pg[prev->n] = g;
            memcpy(prev->data + (size_t)prev->n * PG, sh, PG);
            prev->n++;
            sStamp[g] = prev->id;
        }
        memcpy(sh, m, PG);
    }
    dirty_rearm();
    if (sRolls == ROLL_MAX) { /* the oldest goes; its storage is used for the new one */
        r = sRoll[0];
        memmove(&sRoll[0], &sRoll[1], sizeof(sRoll[0]) * (ROLL_MAX - 1));
        sRolls--;
    } else if (sRoll[sRolls] != NULL) {
        r = sRoll[sRolls];
    } else {
        r = calloc(1, sizeof(*r));
    }
    sRoll[sRolls++] = r;
    r->n = 0;
    r->id = ++sRollId;
    sSaveSmall = 1;
    back = state_save(&r->small);
    sSaveSmall = 0;
    return back;
}

/* (part dibujo16) THE DISPLAY LIST A ROLLBACK FINDS IN THE GAME'S MEMORY. A rollback (online, gs/net.c; BT3_TEST_ROLLBACK)
   goes back to a save made at a vertical blank, after that frame's list was built and before Dma_Flush sends it: the
   first list sent after the restore is the one built back then, its blocks put back with the game's memory. The
   select's View 2 (src/menu/menu_h_b.c) draws from memory that is NOT the game's state and does not go back: its
   models, their packets and its ordering table in the port's view region, changed by every drawing since (a model
   shown: the old one's buffer freed, the next model's file read into it). That old list still CALLs into those
   buffers: it sent another file's bytes (floats) as tags and data. Measured (1 copy, BT3_TEST_ROLLBACK=3,4 in the
   select with View 2): every bad block ("a display list data at c12c1c14 ... is not memory", the friends' log of
   2026-12-07) was in that first list after a restore; the readable ones reached VU1 as programs ("over the frame's
   budget", ~500 ms a frame, the "2 FPS" of the owner's friend, the rest of the session and into the fight). Without
   rollbacks (a session with a far player has hundreds every 30 s) it never happened. So that one list is not walked
   when View 2 has drawn since the restored blank (Port_GsListStale): it is a blank run again, not shown (the blanks
   after it are drawn again with View 2 as it is now, and the last of them is the picture), and nothing of the
   game's state comes from a list (a copy without a window never walks one). In a fight without View 2 the list
   refers to the game's memory only, which went back with it: walked as before. Host memory, not the game's. */
static int sListBeforeRestore;

/* 1 once for the first list handed over after a rollback's restore when View 2 has drawn in the restored blank or
   since: that list is not to be walked (gs_core.c Port_GsVif1Chain). */
int Port_GsListStale(void) {
    extern unsigned gPortVBlanks;
    int stale = sListBeforeRestore && sOwnLentBlank != 0 && sOwnLentBlank >= gPortVBlanks;
    sListBeforeRestore = 0;
    return stale;
}

/* Back to the state of k saves ago (1: the newest). Does not return: roll_save of that save returns 1. */
static void roll_back(int k) {
    int target = sRolls - k, j;
    uint32_t i, n;
    Roll *r;

    if (target < 0) {
        fprintf(stderr, "bt3: state: asked to go back %d saves, the ring holds %d\n", k, sRolls);
        exit(2);
    }
    /* what was written since the newest save: back from the shadow (the pages stay noted as written) */
    n = dirty_collect();
    for (i = 0; i < n; i++) {
        uint8_t *sh, *m = page_at(sDirty[i], &sh);
        touch_page(sDirty[i]);
        memcpy(m, sh, PG);
    }
    /* then each save's own pages, from the one before the newest down to the target */
    for (j = sRolls - 2; j >= target; j--) {
        r = sRoll[j];
        for (i = 0; i < r->n; i++) {
            uint8_t *sh, *m = page_at(r->pg[i], &sh);
            touch_page(r->pg[i]);
            memcpy(m, r->data + (size_t)i * PG, PG);
            memcpy(sh, r->data + (size_t)i * PG, PG);
        }
    }
    r = sRoll[target];
    for (j = target + 1; j < sRolls; j++) { /* the newer saves are gone (their storage is kept for reuse) */
        sRoll[j]->n = 0;
    }
    sRolls = target + 1;
    for (i = 0; i < r->n; i++) { /* the target's list is still right: the pages in it are not noted a second time */
        sStamp[r->pg[i]] = r->id;
    }
    sRollLoading = 1;
    sListBeforeRestore = 1; /* (part dibujo16) */
    state_load(&r->small);
}

/* For online play (gs/net.c). */
int Port_RollCan(void) {
    if (sRegions < 0) {
        regions_init();
    }
    return sListed;
}
int Port_RollSave(void) {
    return roll_save();
}
void Port_RollBack(int k) {
    roll_back(k);
}

/* (part 174, TAS savestates S1: gs/tas.c) Whole snapshots kept as long as the program runs, one per TAS slot: what
   state_save copies (the game's variables, heap, scratchpad, the port's block region and allocator, the used stack and
   the registers). Port_TasSnapSave returns 0 after saving and 1 when Port_TasSnapLoad of the same snapshot has put it
   back (as state_save). Never online, never while frames are re-run (gs/tas.c decides). */
void *Port_TasSnapNew(void) {
    return calloc(1, sizeof(Snapshot));
}
int __attribute__((noinline)) Port_TasSnapSave(void *snap) {
    /* (part 195) the guard this run's frames hold now: after a snapshot of another run was put back (a Lab movie's start
       state, a slot file) the thread holds that run's guard, and a snapshot of this run loaded later needs its own back
       (Linux; found when a Lab movie's Stop went back to the state of before it: "stack smashing detected") */
    ((Snapshot *)snap)->guard = guard_get();
    return state_save((Snapshot *)snap);
}
void Port_TasSnapLoad(void *snap) {
    state_load((Snapshot *)snap); /* (does not return) */
}
/* What a snapshot holds, in bytes: [0] the game's variables, [1] its heap, [2] the scratchpad, [3] the port's memory
   (the block region with fighters 2-5, the allocator), [4] the stack. */
void Port_TasSnapSizes(void *snap, size_t out[5]) {
    Snapshot *s = snap;
    int k;
    memset(out, 0, sizeof(size_t) * 5);
    for (k = 0; k < s->parts; k++) {
        int kind = k == s->parts - 1 ? 4 : k >= sRegions ? 3 : strcmp(sRegion[k].what, "heap") == 0 ? 1 :
                   strcmp(sRegion[k].what, "scratchpad") == 0 ? 2 : 0;
        out[kind] += s->part[k].n;
    }
}
int Port_TasSnapPart(void *snap, int k, const void **p, size_t *n) {
    Snapshot *s = snap;
    if (k < 0 || k >= s->parts) {
        return 0;
    }
    *p = s->part[k].copy;
    *n = s->part[k].n;
    return 1;
}

/* (part 183, TAS S3: a slot written to a file and read back, gs/tas.c) What a snapshot is besides its parts' bytes: the
   parts' addresses and sizes (Port_TasSnapPart gives the bytes) and the registers' record with the pad playback's place.
   The game's pointers are absolute 32-bit addresses, so a snapshot read from a file is only put back where every part
   lies at the same address as in the program that wrote it: Port_TasSnapFit checks that against this program and makes
   room for the bytes, which the caller then reads into Port_TasSnapPartBuf. */
#if defined(__APPLE__) || defined(_WIN32)
#define SNAP_REC(s) (&(s)->jb)
#else
#define SNAP_REC(s) (&(s)->ctx)
#endif
#define SNAP_REC_SIZE sizeof(*SNAP_REC((Snapshot *)0))
/* the record: the registers, the pad playback's place, the stack guard of the thread that saved */
size_t Port_TasSnapCtxSize(void) {
    return SNAP_REC_SIZE + sizeof(long) + sizeof(uint64_t);
}
void Port_TasSnapCtx(void *snap, void *out) {
    Snapshot *s = snap;
    uint64_t guard = s->guard != 0 ? s->guard : guard_get(); /* (the game's thread: the guard its saved frames hold) */
    memcpy(out, SNAP_REC(s), SNAP_REC_SIZE);
    memcpy((uint8_t *)out + SNAP_REC_SIZE, &s->padPos, sizeof(long));
    memcpy((uint8_t *)out + SNAP_REC_SIZE + sizeof(long), &guard, sizeof(guard));
}
uint64_t Port_TasSnapAt(void *snap, int k) {
    Snapshot *s = snap;
    return k >= 0 && k < s->parts ? (uint64_t)(uintptr_t)s->part[k].at : 0;
}
/* parts = the file's count, at / n its addresses and sizes. 1: they fit this program (the snapshot is then ready for the
   bytes); 0: not, with the reason in why. The last part is the game thread's stack: it must end where this program's
   ends. The part of the port's block region (Port_StateExtra's last) may be of another size: it starts at the same place
   and its pages are made ready here (Windows commits them as the region grows). */
int Port_TasSnapFit(void *snap, int parts, const uint64_t *at, const uint64_t *n, const void *ctx, char *why, int size) {
    extern void Port_LowReady(size_t used); /* plat_mem.c */
    extern uint32_t Port_LowRegionSize(void);
    Snapshot *s = snap;
    void *xp[8];
    size_t xn[8];
    int i, extra;
    if (sRegions < 0) {
        regions_init();
    }
    extra = Port_StateExtra(xp, xn, 8);
    if (parts != sRegions + extra + 1 || parts > MAX_PARTS) {
        snprintf(why, (size_t)size, "%d parts, this program has %d", parts, sRegions + extra + 1);
        return 0;
    }
    for (i = 0; i < parts - 1; i++) {
        uint64_t here = i < sRegions ? (uint64_t)(uintptr_t)sRegion[i].p : (uint64_t)(uintptr_t)xp[i - sRegions];
        uint64_t hereN = i < sRegions ? (uint64_t)sRegion[i].n : (uint64_t)xn[i - sRegions];
        int lowData = i >= sRegions && i == sRegions + extra - 1 && extra >= 4; /* (the region's used blocks) */
        if (at[i] != here || (!lowData && n[i] != hereN)) {
            snprintf(why, (size_t)size, "part %d (%s) at %llx size %llx, here at %llx size %llx", i,
                     i < sRegions ? sRegion[i].what : "port memory", (unsigned long long)at[i], (unsigned long long)n[i],
                     (unsigned long long)here, (unsigned long long)hereN);
            return 0;
        }
        if (lowData && n[i] > (uint64_t)Port_LowRegionSize()) {
            snprintf(why, (size_t)size, "port memory of %llx bytes", (unsigned long long)n[i]);
            return 0;
        }
    }
    if (Port_GameStackTop() == NULL || at[parts - 1] + n[parts - 1] != (uint64_t)(uintptr_t)Port_GameStackTop() || n[parts - 1] > (1u << 24)) {
        snprintf(why, (size_t)size, "the game's stack ends at %llx, here at %llx", (unsigned long long)(at[parts - 1] + n[parts - 1]),
                 (unsigned long long)(uintptr_t)Port_GameStackTop());
        return 0;
    }
    for (i = 0; i < parts; i++) {
        if (s->part[i].cap < n[i]) {
            free(s->part[i].copy);
            s->part[i].copy = malloc((size_t)n[i] + 4096);
            s->part[i].cap = s->part[i].copy != NULL ? (size_t)n[i] + 4096 : 0;
            if (s->part[i].copy == NULL) {
                s->parts = 0;
                snprintf(why, (size_t)size, "no memory");
                return 0;
            }
        }
        s->part[i].at = (uint8_t *)(uintptr_t)at[i];
        s->part[i].n = (size_t)n[i];
    }
    s->parts = parts;
    if (extra >= 4) {
        Port_LowReady((size_t)n[sRegions + extra - 1]);
    }
    memcpy(SNAP_REC(s), ctx, SNAP_REC_SIZE);
    memcpy(&s->padPos, (const uint8_t *)ctx + SNAP_REC_SIZE, sizeof(long));
    memcpy(&s->guard, (const uint8_t *)ctx + SNAP_REC_SIZE + sizeof(long), sizeof(s->guard));
#if !defined(__APPLE__) && !defined(_WIN32)
    /* the record points into itself for the floating-point registers: here, not where the writing program had it */
    s->ctx.uc_mcontext.fpregs = &s->ctx.__fpregs_mem;
    s->ctx.uc_link = NULL;
#endif
    s->loaded = 0;
    return 1;
}
void *Port_TasSnapPartBuf(void *snap, int k) {
    Snapshot *s = snap;
    return k >= 0 && k < s->parts ? s->part[k].copy : NULL;
}

static volatile int sSyncForget; /* (part 174) a TAS slot was loaded: the sync test's stretch in progress is dropped */
void Port_SyncTestForget(void) {
    sSyncForget = 1;
}

#define SYNC_MAX_DEPTH 64

void Port_SyncTest(unsigned vblank) {
    static struct Ctl {
        int mode, phase, depth, step, roll;
        unsigned from, frames, bad;
        uint64_t h1[SYNC_MAX_DEPTH + 1];
        uint64_t tPrev, nsSilent, nsLoud, nsSave, nsLoad, tLoad; /* how long things take (reported with the count) */
        unsigned nSilent, nLoud, nSave, nLoad;
        Snapshot snap, first;
    } *c;
    uint64_t tNow = SDL_GetTicksNS();

    if (c == NULL) {
        const char *e = getenv("BT3_SYNCTEST"), *d = getenv("BT3_SYNCTEST_DEPTH");
        c = calloc(1, sizeof(*c)); /* (outside everything a snapshot restores) */
        c->mode = e != NULL;
        c->from = e != NULL ? (unsigned)atoi(e) : 0;
        c->depth = d != NULL ? atoi(d) : 1;
        c->roll = getenv("BT3_SYNCTEST_ROLL") != NULL; /* with the roll ring (pages written, not whole copies) */
        if (c->depth < 1) { c->depth = 1; }
        if (c->depth > SYNC_MAX_DEPTH) { c->depth = SYNC_MAX_DEPTH; }
    }
    if (!c->mode || vblank < c->from) {
        return;
    }
    if (sRegions < 0) {
        regions_init();
    }
    if (sSyncForget) {
        /* (part 174) a TAS slot was loaded in the middle of a stretch (gs/tas.c, never while frames are re-run): what
           the stretch noted belongs to the timeline that was left, so it is not compared; a new stretch starts here,
           from the loaded state (its ring was emptied by the load) */
        sSyncForget = 0;
        c->phase = 0;
        c->step = 0;
        fprintf(stderr, "sync: blank %u: a saved state was loaded, the stretch in progress is not compared; a new one starts\n", vblank);
    }
    if (c->phase == 1) {
        /* first pass: note what each blank of the stretch ended with; after the last, go back to its start */
        c->nsSilent += tNow - c->tPrev;
        c->nSilent++;
        c->h1[++c->step] = parts_hash();
        c->tPrev = SDL_GetTicksNS();
        if (c->step < c->depth) {
            if (c->roll) { /* a save at every blank, as rollback makes them */
                tNow = SDL_GetTicksNS();
                roll_save();
                c->nsSave += SDL_GetTicksNS() - tNow;
                c->nSave++;
                c->tPrev = SDL_GetTicksNS();
            }
            return;
        }
        c->phase = 2;
        c->step = 0;
        if (c->roll) {
            c->tLoad = SDL_GetTicksNS();
            roll_back(c->depth);
        }
        if (c->depth > 1 || state_save(&c->first) == 0) { /* (depth 1: kept to say WHERE a difference is) */
            c->tLoad = SDL_GetTicksNS();
            state_load(&c->snap);
        }
        return; /* not reached: the load continues in the save below, `depth` blanks ago */
    }
    if (c->phase == 2) {
        uint64_t h2;
        c->nsLoud += tNow - c->tPrev;
        c->nLoud++;
        h2 = parts_hash();
        c->tPrev = SDL_GetTicksNS();
        c->step++;
        if (h2 != c->h1[c->step]) {
            int k, shown = 0;
            c->bad++;
            if (c->bad <= 8) {
                fprintf(stderr, "sync: blank %u (step %d of %d after the restore): run again from the saved state it ends differently\n",
                        vblank, c->step, c->depth);
                for (k = 0; c->depth == 1 && k + 1 < c->first.parts && shown < 6; k++) { /* (not the stack) */
                    const uint8_t *a = c->first.part[k].copy, *b = c->first.part[k].at;
                    size_t n = c->first.part[k].n, i;
                    for (i = 0; i < n && shown < 6; i++) {
                        if (a[i] != b[i]) {
                            size_t j = i;
                            while (j < n && a[j] != b[j]) {
                                j++;
                            }
                            fprintf(stderr, "sync:   %s %p, %u bytes: %02x %02x %02x %02x -> %02x %02x %02x %02x\n",
                                    k < sRegions ? sRegion[k].what : "port", (void *)(b + i), (unsigned)(j - i), a[i], a[i + 1], a[i + 2],
                                    a[i + 3], b[i], b[i + 1], b[i + 2], b[i + 3]);
                            shown++;
                            i = j + 64;
                        }
                    }
                }
            }
        }
        if (c->step < c->depth) {
            if (c->roll) {
                roll_save();
                c->tPrev = SDL_GetTicksNS();
            }
            return;
        }
        c->frames += (unsigned)c->depth;
        if (c->frames / 600 != (c->frames - (unsigned)c->depth) / 600) {
            fprintf(stderr, "sync: %u blanks each run twice, rewinding %d at a time; %u ended differently\n", c->frames, c->depth, c->bad);
            if (getenv("BT3_GS_VERBOSE") != NULL && c->nSilent != 0 && c->nLoud != 0 && c->nSave != 0 && c->nLoad != 0) {
                fprintf(stderr, "sync:   per blank: re-run without output %.2f ms, with output %.2f ms; saving the state %.2f ms, restoring it %.2f ms\n",
                        (double)c->nsSilent / c->nSilent / 1e6, (double)c->nsLoud / c->nLoud / 1e6, (double)c->nsSave / c->nSave / 1e6,
                        (double)c->nsLoad / c->nLoad / 1e6);
            }
            c->nsSilent = c->nsLoud = c->nsSave = c->nsLoad = 0;
            c->nSilent = c->nLoud = c->nSave = c->nLoad = 0;
        }
    }
    c->phase = 1;
    c->step = 0;
    tNow = SDL_GetTicksNS();
    if ((c->roll ? roll_save() : state_save(&c->snap)) != 0) {
        c->nsLoad += SDL_GetTicksNS() - c->tLoad;
        c->nLoad++;
        c->tPrev = SDL_GetTicksNS();
        /* back here after the restore: the same stretch runs a second time (phase 2 was set before the load),
           this time with its picture and sound */
        gPortResim = 0;
    } else {
        /* the pass that will be undone runs without picture and sound (BT3_SYNCTEST_LOUD=1: with them, as the
           test first did): what online play does with the frames it re-runs. It has to leave the same state. */
        gPortResim = getenv("BT3_SYNCTEST_LOUD") == NULL;
        c->nsSave += SDL_GetTicksNS() - tNow;
        c->nSave++;
        c->tPrev = SDL_GetTicksNS();
    }
}

/* (part 231, testing) BT3_TEST_ROLLBACK=<every>[,<depth>[,<from>]]: online rollback's order of runs in one copy, without a
   network: every blank is saved in the roll ring (as gs/net.c roll_tick does) and, every `every` blanks from blank `from`,
   the game goes back `depth` blanks (default 2) and runs them again without picture or sound (gPortResim), then goes on.
   Unlike BT3_SYNCTEST (whose undone pass is the FIRST one) the blank is first run for real and only later run again,
   as with a late input online: what the presentation-only code of the port (PORT_HOST state) meets in a session with
   rollback. The inputs (BT3_PAD_PLAY) are put back with the state, so a blank run again reads the same pads. Not with
   online play or BT3_SYNCTEST. */
void Port_RollTest(unsigned vblank) {
    static int on = -1, every, depth;
    static unsigned from, live, rolls, again;
    static int resim;

    if (on < 0) {
        const char *e = getenv("BT3_TEST_ROLLBACK");
        on = 0;
        if (e != NULL && getenv("BT3_SYNCTEST") == NULL && getenv("BT3_NET_PEERS") == NULL && getenv("BT3_NET_HOST") == NULL &&
            getenv("BT3_NET_JOIN") == NULL) {
            int n[3] = {0, 2, 0}, k = 0;
            const char *t = e;
            while (k < 3 && *t != 0) {
                n[k++] = atoi(t);
                while (*t != 0 && *t != ',') {
                    t++;
                }
                if (*t == ',') {
                    t++;
                }
            }
            every = n[0];
            depth = n[1] < 1 ? 1 : n[1] > 30 ? 30 : n[1];
            from = (unsigned)(n[2] > 0 ? n[2] : 0);
            on = every > 0 && Port_RollCan();
            fprintf(stderr, "bt3: rolltest: %s: every %d blanks from blank %u, back %d blanks\n", on ? "on" : "NOT on (no list of the game's variables)",
                    every, from, depth);
        }
    }
    if (!on || vblank < from) {
        return;
    }
    if (resim && vblank >= live) {
        resim = 0; /* caught up: this blank is the present again */
    }
    if (!resim && vblank != live && vblank >= from + (unsigned)depth && (vblank - from) % (unsigned)every == 0 &&
        sRolls >= depth) { /* (vblank != live: the blank that was caught up to goes on for real, it is not undone again) */
        live = vblank;
        resim = 1;
        rolls++;
        again += (unsigned)depth;
        if (rolls % 100 == 0) {
            fprintf(stderr, "bt3: rolltest: blank %u: %u rollbacks, %u blanks run again\n", vblank, rolls, again);
        }
        gPortResim = 1;
        roll_back(depth); /* does not return: goes on in roll_save below, `depth` blanks ago */
    }
    {   /* (part 233, testing) BT3_TEST_ROLLBACK_DUMP=<blank>,<folder>: the state the checksum covers, every time that blank
           begins (its real run, then each run again), to <folder>/rt_<n>.bin, to find what a run again leaves otherwise */
        static int at = -2, n;
        static char dir[600];
        if (at == -2) {
            const char *e = getenv("BT3_TEST_ROLLBACK_DUMP");
            at = -1;
            if (e != NULL && strchr(e, ',') != NULL) {
                at = atoi(e);
                snprintf(dir, sizeof(dir), "%s", strchr(e, ',') + 1);
            }
        }
        if (at >= 0 && vblank == (unsigned)at) {
            char path[700];
            FILE *fp;
            int k;
            snprintf(path, sizeof(path), "%s/rt_%d.bin", dir, ++n);
            fp = fopen(path, "wb");
            if (fp != NULL) {
                for (k = 0; k < sRegions; k++) {
                    fwrite(sRegion[k].p, 1, sRegion[k].n, fp);
                }
                fclose(fp);
            }
            snprintf(path, sizeof(path), "%s/rt.ranges", dir);
            fp = fopen(path, "w");
            if (fp != NULL) {
                for (k = 0; k < sRegions; k++) {
                    fprintf(fp, "%llx %llx %s\n", (unsigned long long)(uintptr_t)sRegion[k].p, (unsigned long long)sRegion[k].n, sRegion[k].what);
                }
                fclose(fp);
            }
        }
    }
    (void)roll_save();
    gPortResim = resim;
}

/* ---------------------------------------------------------------------------------------------------------------
 * Exchanging the game's state: into an online session and back, without starting the program again.
 *
 * Two copies of the game stay in step only if they start from the same state. So a snapshot is taken at the very
 * first vertical blank of every run (sBoot: the same on every machine with this program); to begin a session the
 * game's present state is kept (sOwn, with the emulated GS's memory, which is not in a snapshot) and the game is
 * put back to that first blank, now as a session (gs/net.c); when the session ends, the kept state is put back
 * and the player is where they were, with their own save. The sound is made to fit the state each time.
 * ------------------------------------------------------------------------------------------------------------- */
extern void Gs_StateKeep(void), Gs_StateBack(void);                       /* gs_core.c */
extern void Port_AdxResync(void);                                         /* snd_adx.c */
extern void Port_NetSessionBegin(int role, const char *address, int port); /* net.c */
extern void Port_NetSessionEnd(void);
volatile int gPortNetWindowClose; /* for the overlay (ui.cpp): back from a session, the online window closes.
                                     (Here and not with the game's variables: it is not part of the state.) */

static Snapshot sBoot, sOwn;
static int sBootTaken, sReqRole, sReqPort;
static volatile int sReq;
static char sReqAddr[128];

void Port_SessionReturn(void);

int Port_SessionCan(void) {
    return sBootTaken > 0;
}

/* 1 when the session that runs was asked for in this run (the state before it is kept, to go back to); 0 for a
   program started as the session (BT3_NET_SESSION: tests, and the start again of a program without the list),
   which starts the program again when the session ends. */
static int sOwnKept;
int Port_SessionAsked(void) {
    return sOwnKept;
}

void Port_SessionRequest(int role, const char *address, int port) {
    sReqRole = role;
    sReqPort = port;
    snprintf(sReqAddr, sizeof(sReqAddr), "%s", address != NULL ? address : "");
    sReq = 1;
}

/* At the top of every vertical blank, on the game's thread (Port_VBlank). */
void Port_SessionPoll(void) {
    {   /* (part botcrash16, testing: BT3_TEST_STALE_MATCH=late, bt3_match.c) */
        extern void Bt3Match_TestStaleTick(void);
        Bt3Match_TestStaleTick();
    }
    if (sBootTaken < 0) {
        return;
    }
    if (!sBootTaken) {
        if (sRegions < 0) {
            regions_init();
        }
        if (!sListed) { /* no whole state without the list: sessions start the program again, as before */
            sBootTaken = -1;
            return;
        }
        sBootTaken = 1;
        if (state_save(&sBoot) != 0) {
            Port_AdxResync(); /* a session begins: this is the game's first blank again; whatever sounded stops */
        }
        return;
    }
    {
        /* testing: BT3_SESSION_TEST=<role>:<address>:<port>:<blank> asks for a session at that blank, and
           BT3_SESSION_LEAVE=<n> leaves it n blanks after it began; BT3_SESSION_AGAIN=<n> asks for the next one n
           blanks after each return */
        static unsigned blank, began;
        static int role, port, at = -1, leave;
        static char addr[128];
        if (at < 0) {
            const char *t = getenv("BT3_SESSION_TEST");
            at = 0;
            if (t != NULL && sscanf(t, "%d:%127[^:]:%d:%d", &role, addr, &port, &at) != 4) {
                at = 0;
            }
            leave = getenv("BT3_SESSION_LEAVE") != NULL ? atoi(getenv("BT3_SESSION_LEAVE")) : 0;
        }
        blank++;
        if (at > 0 && blank == (unsigned)at) {
            fprintf(stderr, "bt3: session test: asked for at blank %u\n", blank);
            began = blank;
            Port_SessionRequest(role, addr, port);
        } else if (began != 0 && leave > 0 && blank == began + (unsigned)leave) {
            fprintf(stderr, "bt3: session test: leaving\n");
            began = 0;
            if (getenv("BT3_SESSION_AGAIN") != NULL) { /* and another one, that many blanks later */
                at = (int)blank + atoi(getenv("BT3_SESSION_AGAIN"));
            }
            { extern void Port_NetLeave(void); Port_NetLeave(); } /* (as the game leaves: the other side is told) */
        }
    }
    if (sReq) {
        sReq = 0;
        Gs_StateKeep();
        if (state_save(&sOwn) == 0) {
            sOwnKept = 1;
            {   /* (part pistas) connecting may wait long: not a hang (plat_hang.c) */
                extern void Port_HangQuietFor(unsigned seconds);
                Port_HangQuietFor(180);
                Port_NetSessionBegin(sReqRole, sReqAddr, sReqPort); /* connects (waits for the other side) */
                Port_HangQuietFor(0);
            }
            state_load(&sBoot);
        } else {
            /* back from the session, at the blank it was asked for */
            gPortResim = 0; /* (a session left before its start-up was over was still running without picture) */
            Gs_StateBack();
            Port_AdxResync();
            gPortNetWindowClose = 1;
        }
    }
}

/* The session is over: the kept state comes back (does not return). */
void Port_SessionReturn(void) {
    Port_NetSessionEnd();
    state_load(&sOwn);
}
#else
int Port_RollCan(void) { return 0; }
int Port_RollSave(void) { return 0; }
void Port_RollBack(int k) { (void)k; }
int Port_GsListStale(void) { return 0; } /* (part dibujo16) */
void Port_StateTouch(void *p, unsigned long n) { (void)p; (void)n; }
volatile int gPortNetWindowClose;
void Port_SyncTest(unsigned vblank) { (void)vblank; }
void Port_RollTest(unsigned vblank) { (void)vblank; }
int Port_SessionCan(void) { return 0; }
void Port_SessionRequest(int role, const char *address, int port) { (void)role; (void)address; (void)port; }
void Port_SessionPoll(void) {}
void Port_SessionReturn(void) {}
int Port_SessionAsked(void) { return 0; }
#endif
