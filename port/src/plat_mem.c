/*
 * Memory of the PC build.
 *
 * The game was written for a machine with 32 MB at fixed addresses and it stores pointers in 32-bit fields, so the
 * 32-bit PC build gives it memory at PS2 addresses:
 *   0x003BE730..0x02000000  the game heap. The game takes it with ONE malloc at start-up (Heap_Create,
 *                           0x1EFB000 minus the end of the menu overlay); Port_Malloc returns the address the
 *                           PS2's malloc returns (0x3BE730, read from a save state), so heap pointers have the
 *                           same values as on the console and memory can be compared with an emulator dump.
 *   0x10000000, 0x12000000  hardware registers (timers, DMA, GS): plain memory here, so reads give what was last
 *                           written (0 at start: "transfer finished").
 *   0x70000000              the 16 KB scratchpad.
 */
#include "port_host.h"
#include "port_addr.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HEAP_BASE 0x003BE000u  /* page that holds the first address */
#define HEAP_FIRST 0x003BE730u /* what the PS2's malloc returns for the game heap (gHeapStart in a PCSX2 save state) */
#define HEAP_END 0x02000000u

static uint32_t sHeapNext = HEAP_FIRST, sHeapEnd = HEAP_END;

/* The 64-bit builds (the game's pointers 4 bytes wide, ptr32.py) keep the port's blocks for the game in a region of
   their own (Port_LowAlloc); the 32-bit build uses the C library's. */
#if defined(__x86_64__) || defined(__APPLE__)
#define PORT_LOW_REGION 1
#else
#define PORT_LOW_REGION 0
#endif

/* How far the start got, for the crash report (plat_crash.c). */
const char *volatile gPortStage = "starting";

/* Where the game's own part of its stack ends (the stack the game's main() runs on). Saving and restoring the
   game's state covers the stack up to here. On Linux the thread library's own data for the thread lies above it
   (its control block and thread-local variables, the C library's per-thread memory cache among them), which a
   restore must leave alone. */
static uint8_t *sGameStackTop;

#ifdef _WIN32
#include <direct.h> /* chdir */
/* ------------------------------------------------------------------------------------------------------ Windows
   The same needs, with Windows' means (the 64-bit build only; its pointers are 4 bytes wide, see ptr32.py):
     - the program is linked at 0x20000000 and not relocated (port/tools/link.py);
     - the hardware-register areas and the scratchpad are reserved at their PS2 addresses, which a 64-bit Windows
       process leaves free;
     - the game heap: at its PS2 address if that is free, else anywhere below 2 GB. A Windows process has its first
       stack and heap in that low area, so the PS2 address is often taken; nothing in the game depends on it (only
       comparing memory with a console dump does), and Port_Malloc just starts from wherever the region is;
     - the game's stack: if the process's own stack is above 4 GB, main() runs on a stack reserved low. */
#include <windows.h>

/* Reserves `size` bytes somewhere between 0x30000000 and 2 GB (clear of the program at 0x20000000). */
static void *low_alloc(size_t size) {
    uintptr_t addr = 0x30000000u;
    MEMORY_BASIC_INFORMATION mbi;

    size = (size + 0xFFFF) & ~(size_t)0xFFFF;
    while (addr < 0x7F000000u && VirtualQuery((void *)addr, &mbi, sizeof(mbi)) != 0) {
        uintptr_t base = ((uintptr_t)mbi.BaseAddress + 0xFFFF) & ~(uintptr_t)0xFFFF;
        uintptr_t end = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
        if (mbi.State == MEM_FREE && base + size <= end && base + size <= 0x7F000000u) {
            void *p = VirtualAlloc((void *)base, size, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE); /* (the heap may land here) */
            if (p != NULL) {
                return p;
            }
        }
        addr = end > addr ? end : addr + 0x10000;
    }
    return NULL;
}

static void map(uint32_t addr, uint32_t size, const char *what) {
    uint32_t base = addr & ~0xFFFFu; /* reservations start on 64 KB boundaries */

    if (VirtualAlloc((void *)(uintptr_t)base, size + (addr - base), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) != (void *)(uintptr_t)base) {
        fprintf(stderr, "bt3: cannot reserve %s at 0x%08X (error %lu)\n", what, addr, (unsigned long)GetLastError());
        exit(2);
    }
}

static void map_heap(void) {
    uint32_t base = HEAP_BASE & ~0xFFFFu;
    /* (write tracking: gs/state.c asks which of the heap's pages were written; costs nothing until it does) */
    uint8_t *p = VirtualAlloc((void *)(uintptr_t)base, HEAP_END - base, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE);

    if (p != NULL) {
        return; /* at the PS2's address */
    }
    p = low_alloc(HEAP_END - HEAP_BASE);
    if (p == NULL) {
        fprintf(stderr, "bt3: no room for the game heap (%u MB) below 2 GB\n", (HEAP_END - HEAP_BASE) >> 20);
        exit(2);
    }
    sHeapNext = (uint32_t)(uintptr_t)p + (HEAP_FIRST - HEAP_BASE);
    sHeapEnd = (uint32_t)(uintptr_t)p + (HEAP_END - HEAP_BASE);
}

/* The same search, reserving the address range only (the region of Port_LowAlloc commits its pages as it grows). */
static void *low_reserve(size_t size) {
    uintptr_t addr = 0x30000000u;
    MEMORY_BASIC_INFORMATION mbi;

    size = (size + 0xFFFF) & ~(size_t)0xFFFF;
    while (addr < 0x7F000000u && VirtualQuery((void *)addr, &mbi, sizeof(mbi)) != 0) {
        uintptr_t base = ((uintptr_t)mbi.BaseAddress + 0xFFFF) & ~(uintptr_t)0xFFFF;
        uintptr_t end = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
        if (mbi.State == MEM_FREE && base + size <= end && base + size <= 0x7F000000u) {
            void *p = VirtualAlloc((void *)base, size, MEM_RESERVE | MEM_WRITE_WATCH, PAGE_READWRITE);
            if (p != NULL) {
                return p;
            }
        }
        addr = end > addr ? end : addr + 0x10000;
    }
    return NULL;
}

extern int __real_main(int argc, char **argv);
extern void Port_CallOnStack(void (*fn)(void), void *top);
PORT_HOST static int sArgc = 0, sResult = 0; /* (the process's own arguments: an address on its stack, not game state) */
PORT_HOST static char **sArgv = NULL;

/* fn() with the stack pointer at `top` (Windows x64 calling convention: fn in rcx, top in rdx). */
__asm__(".text\n.globl Port_CallOnStack\nPort_CallOnStack:\n"
        "    pushq %rbp\n    movq %rsp, %rbp\n    movq %rdx, %rsp\n    subq $32, %rsp\n    callq *%rcx\n"
        "    movq %rbp, %rsp\n    popq %rbp\n    retq\n");

static void game_main(void) {
    sResult = __real_main(sArgc, sArgv);
}

int __wrap_main(int argc, char **argv) {
    enum { STACK_SIZE = 0x01000000 };
    NT_TIB *tib = (NT_TIB *)NtCurrentTeb();
    void **dealloc = (void **)((uint8_t *)tib + 0x1478); /* TEB.DeallocationStack */
    void *base = tib->StackBase, *limit = tib->StackLimit, *old = *dealloc;
    uint8_t *stack;

    sArgc = argc;
    sArgv = argv;
    if (getenv("BT3_SIGN_TEST") != NULL) { /* testing the build key's signature (gs/net_match.c): prints and ends */
        extern int Match_SignTest(void);
        return Match_SignTest();
    }
    if (getenv("BT3_LOGIN") != NULL) { /* (part 295) only the Tag Team sign-in on the console (gs/net_login.c): login, status, logout */
        extern int Port_Login_Tool(void);
        return Port_Login_Tool();
    }
    if (getenv("BT3_SKIN_NORMALIZE") != NULL) { /* (part S1b) only the skin tool (plat_skin_tool.c): a modder's glTF package or .pak -> a skin .pak */
        extern int Port_Skin_Tool(void);
        return Port_Skin_Tool();
    }
    if (getenv("BT3_CRASH_TEST") != NULL) { /* testing the crash report */
        *(volatile int *)(uintptr_t)8 = 0;
    }
    if (getenv("BT3_STACK_TEST") != NULL) { /* testing the move to a low stack where the process's own is low already */
        tib = (NT_TIB *)NtCurrentTeb();
    } else
    if ((uintptr_t)&stack < 0xFFF00000u) {
        sGameStackTop = (uint8_t *)__builtin_frame_address(0);
        gPortStage = "the game is running (on the process's own stack)";
        return __real_main(argc, argv); /* the process's own stack is low already */
    }
    gPortStage = "moving to a stack below 4 GB";
    stack = low_alloc(STACK_SIZE);
    if (stack == NULL) {
        fprintf(stderr, "bt3: no room for the game's stack below 2 GB\n");
        return 2;
    }
    tib->StackBase = stack + STACK_SIZE; /* the system checks these on exceptions and when the stack grows */
    tib->StackLimit = stack;
    *dealloc = stack;
    sGameStackTop = stack + STACK_SIZE;
    gPortStage = "the game is running (on a stack of its own below 4 GB)";
    Port_CallOnStack(game_main, stack + STACK_SIZE);
    tib->StackBase = base;
    tib->StackLimit = limit;
    *dealloc = old;
    return sResult;
}

#elif defined(__APPLE__)
/* -------------------------------------------------------------------------------------------------------- macOS
   The same regions, in the window of the game's addresses (port_addr.h): each at W + its PS2 address. The program
   itself starts 0x20000000 into the window (port/tools/link.py), its globals are game addresses like the rest.
     - pages are 16 KB on Apple Silicon: a region starts on the page that holds its first address;
     - mmap is given the address as a hint (no MAP_FIXED, which would replace whatever is there): macOS takes the
       hint when the range is free, and anything else is reported;
     - the game's main() runs on a stack in the window (the game stores addresses of its locals), on the main
       thread.
   The entry point of the program is __wrap_main (link.py: ld64 has no --wrap; the game's main() is called by
   name). */
#include <crt_externs.h>
#include <mach-o/dyld.h>
#include <spawn.h>
#include <sys/mman.h>
#include <unistd.h>

/* The window's base for the game's code (port/tools/macwin/macwin.cpp loads it in every function). */
void *Port_Window = (char *)&_mh_execute_header - 0x20000000u;

/* The window starts on a 4 GB boundary (link.py places the program at 1 TB + 0x20000000), so that the low 32 bits of
   any address in it ARE the game address, as on Linux, where the two are equal: the game passes addresses as
   integers and integers as addresses through its function pointers (a task's argument is a `void *` to some and a
   character number to others), and those keep their 4 bytes. The system moves programs by a random amount at
   start (ASLR); when it has, the program starts itself again in the same process with that switched off, as a
   debugger does. */
#define _POSIX_SPAWN_DISABLE_ASLR 0x0100
static void window_aligned(void) {
    char path[4096];
    uint32_t size = sizeof(path);
    posix_spawnattr_t attr;

    if ((PORT_WINDOW & 0xFFFFFFFFu) == 0) {
        unsetenv("BT3_NO_ASLR");
        return;
    }
    if (getenv("BT3_NO_ASLR") == NULL && _NSGetExecutablePath(path, &size) == 0 && posix_spawnattr_init(&attr) == 0) {
        setenv("BT3_NO_ASLR", "1", 1);
        posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETEXEC | _POSIX_SPAWN_DISABLE_ASLR);
        posix_spawn(NULL, path, NULL, &attr, *_NSGetArgv(), *_NSGetEnviron()); /* (returns only on failure) */
    }
    fprintf(stderr, "bt3: the program was not loaded at the address it needs (window at %p) and could not be started again there\n",
            (void *)PORT_WINDOW);
    exit(4);
}

static void *map_at(uint32_t addr, uint32_t size) {
    uintptr_t page = (uintptr_t)getpagesize(), at = (PORT_WINDOW + addr) & ~(page - 1);
    size_t n = (size_t)((PORT_WINDOW + addr + size - at + page - 1) & ~(page - 1));
    void *p = mmap((void *)at, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);

    if (p != (void *)at) {
        if (p != MAP_FAILED) {
            munmap(p, n);
        }
        return NULL;
    }
    return p;
}

static void map(uint32_t addr, uint32_t size, const char *what) {
    if (map_at(addr, size) == NULL) {
        fprintf(stderr, "bt3: cannot map %s at window + 0x%08X\n", what, addr);
        exit(2);
    }
}

static void map_heap(void) {
    map(HEAP_BASE, HEAP_END - HEAP_BASE, "the game heap");
}

#define STACK_BASE 0x02000000u
#define STACK_SIZE 0x01000000u
extern int main(int argc, char **argv);
extern void Port_CallOnStack(void (*fn)(void), void *top);
PORT_HOST static int sArgc = 0, sResult = 0; /* (the process's own arguments: an address on its stack, not game state) */
PORT_HOST static char **sArgv = NULL;

/* fn() with the stack pointer at `top`. The game runs on the main thread (Cocoa, and so SDL's windows and events,
   work there only), on a stack in the window. */
__asm__(".text\n.globl _Port_CallOnStack\n.p2align 2\n_Port_CallOnStack:\n"
        "    stp x29, x30, [sp, #-16]!\n    mov x29, sp\n    mov sp, x1\n    blr x0\n"
        "    mov sp, x29\n    ldp x29, x30, [sp], #16\n    ret\n");

static void game_main(void) {
    sResult = main(sArgc, sArgv);
}

int __wrap_main(int argc, char **argv) {
    sArgc = argc;
    sArgv = argv;
    sGameStackTop = (uint8_t *)Port_Ptr(STACK_BASE + STACK_SIZE);
    gPortStage = "the game is running (on its stack in the window)";
    Port_CallOnStack(game_main, sGameStackTop);
    return sResult;
}

#else
/* -------------------------------------------------------------------------------------------------------- Linux */
#include <sys/mman.h>
#include <unistd.h>

static void map(uint32_t addr, uint32_t size, const char *what) {
    void *p = mmap((void *)(uintptr_t)addr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE,
                   -1, 0);

    if (p != (void *)(uintptr_t)addr) {
        fprintf(stderr, "bt3: cannot map %s at 0x%08X\n", what, addr);
        exit(2);
    }
}

static void map_heap(void) {
    map(HEAP_BASE, HEAP_END - HEAP_BASE, "the game heap");
}

#ifdef __x86_64__
/* The 64-bit build: the game's pointers are still 4 bytes wide (port/tools/ptr32.py), so everything the game can
   point at has to lie below 4 GB.
     - the program itself: linked at 0x20000000 (port/tools/link.py), clear of the regions above;
     - the C library's heap: kept in the break area that follows the program (no mmap, one arena), because
       handles the port gives to the game (files, sound players) come from it;
     - the stack of the thread that runs the game: the game stores addresses of local variables, so its main()
       runs on a thread whose stack is mapped right above the heap (the process's own stack is far above 4 GB).
       Below the program at 0x20000000 on purpose: the C library's own heap starts at a random place in the
       gigabyte ABOVE the program, and a fixed address there (this stack used to be at 0x60000000) is sometimes
       taken, which stopped the program at start now and then. */
#include <malloc.h>
#include <pthread.h>
#define STACK_BASE 0x02000000u
#define STACK_SIZE 0x01000000u
extern int __real_main(int argc, char **argv);
PORT_HOST static int sArgc = 0, sResult = 0; /* (the process's own arguments: an address on its stack, not game state) */
PORT_HOST static char **sArgv = NULL;

/* Where the game's own part of the thread's stack ends: above this frame lie the thread library's own data for
   the thread (its control block and thread-local variables are at the top of the stack it was given, among them
   the C library's per-thread memory cache). Saving and restoring the game's state must leave those alone. */
static void *game_thread(void *arg) {
    (void)arg;
    sGameStackTop = (uint8_t *)__builtin_frame_address(0);
    sResult = __real_main(sArgc, sArgv);
    return NULL;
}

int __wrap_main(int argc, char **argv) {
    pthread_attr_t attr;
    pthread_t th;

    sArgc = argc;
    sArgv = argv;
    if (getenv("BT3_SIGN_TEST") != NULL) { /* testing the build key's signature (gs/net_match.c): prints and ends */
        extern int Match_SignTest(void);
        return Match_SignTest();
    }
    if (getenv("BT3_LOGIN") != NULL) { /* (part 295) only the Tag Team sign-in on the console (gs/net_login.c): login, status, logout */
        extern int Port_Login_Tool(void);
        return Port_Login_Tool();
    }
    if (getenv("BT3_SKIN_NORMALIZE") != NULL) { /* (part S1b) only the skin tool (plat_skin_tool.c): a modder's glTF package or .pak -> a skin .pak */
        extern int Port_Skin_Tool(void);
        return Port_Skin_Tool();
    }
    pthread_attr_init(&attr);
    pthread_attr_setstack(&attr, (void *)(uintptr_t)STACK_BASE, STACK_SIZE);
    if (pthread_create(&th, &attr, game_thread, NULL) != 0) {
        fprintf(stderr, "bt3: cannot start the game thread\n");
        return 2;
    }
    pthread_join(th, NULL);
    return sResult;
}
#endif
#endif

/* ---- The game's own data, fetched from the user's disc (release builds).
   A program made by port/tools/strip_data.py has the data tables of the game's two programs and the VU1
   microprograms set to zero, and a list next to it (<program>.dat) of where each run of bytes comes from: the
   user's SLUS_216.78 (as a flat image from 0x100000) or BIN/DBZP.BIN. This copies them in before anything else
   runs. A program without that list still has the data linked in (the developer's build) and nothing happens. */
#define ROM_BASE 0x100000u
#define ROM_END 0x2FF180u

/* Set to 1 in the file by strip_data.py: this program does not work without its list. (2, not 0: it has to be in
   the file, not in the zero-filled part of memory.) */
volatile uint32_t gPortDataStripped = 2;

static uint8_t *read_file(const char *path, size_t *size) {
    FILE *fp = fopen(path, "rb");
    uint8_t *buf;
    long n;

    if (fp == NULL) {
        return NULL;
    }
    fseek(fp, 0, SEEK_END);
    n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    buf = malloc((size_t)n + 1);
    if (buf == NULL || fread(buf, 1, (size_t)n, fp) != (size_t)n) {
        fclose(fp);
        free(buf);
        return NULL;
    }
    fclose(fp);
    *size = (size_t)n;
    return buf;
}

static void data_fail(const char *what, const char *path) {
    fprintf(stderr, "bt3: %s%s%s\n     The game's data comes from your own disc image; run the setup (Tenkaichi3Decomp-setup) to unpack it.\n", what,
            path != NULL ? ": " : "", path != NULL ? path : "");
    exit(2);
}

static void Port_LoadGameData(void) {
    char exe[1024], path[1200];
    const char *root = getenv("BT3_DATA") != NULL ? getenv("BT3_DATA") : "gamedata";
    uint8_t *list, *elf, *src[2] = {NULL, NULL};
    size_t listSize = 0, elfSize = 0, srcSize[2] = {0, 0};
    uint64_t hash = 0xCBF29CE484222325ull, want;
    uint32_t count, i, k;
#ifdef _WIN32
    long n = (long)GetModuleFileNameA(NULL, exe, sizeof(exe) - 1);
#elif defined(__APPLE__)
    uint32_t exeSize = sizeof(exe) - 1;
    long n = _NSGetExecutablePath(exe, &exeSize) == 0 ? (long)strlen(exe) : -1;
#else
    long n = (long)readlink("/proc/self/exe", exe, sizeof(exe) - 1);
#endif

    if (n <= 0 || n >= (long)sizeof(exe) - 1) {
        return;
    }
    exe[n] = '\0';
    if (gPortDataStripped == 1 && getenv("BT3_DATA") == NULL) {
        /* A release program started from another folder (a double click, a shortcut): its data, saves and
           settings are next to it. If there is no gamedata here but there is next to the program, work there. */
        char dir[1024], probe[1200];
        char *slash;
        FILE *here = fopen("gamedata/disc/SLUS_216.78", "rb");
        if (here != NULL) {
            fclose(here);
        } else {
            snprintf(dir, sizeof(dir), "%s", exe);
            slash = strrchr(dir, '/');
#ifdef _WIN32
            if (strrchr(dir, '\\') > slash) {
                slash = strrchr(dir, '\\');
            }
#endif
            if (slash != NULL) {
                *slash = '\0';
                snprintf(probe, sizeof(probe), "%s/gamedata/disc/SLUS_216.78", dir);
                here = fopen(probe, "rb");
                if (here != NULL) {
                    fclose(here);
                    if (chdir(dir) != 0) {
                    }
                }
            }
        }
    }
    if (n > 4 && (strcmp(exe + n - 4, ".exe") == 0 || strcmp(exe + n - 4, ".EXE") == 0)) {
        exe[n - 4] = '\0'; /* Name.exe keeps its list in Name.dat */
    }
    snprintf(path, sizeof(path), "%s.dat", exe);
    list = read_file(path, &listSize);
    if (list == NULL) {
        if (gPortDataStripped == 1) {
            data_fail("this program needs the file that came with it", path);
        }
        return; /* no list: the data is linked in */
    }
    if (listSize < 16 || memcmp(list, "BT3D", 4) != 0) {
        data_fail("damaged file", path);
    }
    memcpy(&count, list + 4, 4);
    memcpy(&want, list + 8, 8);
    if (listSize < 16 + (size_t)count * 16) {
        data_fail("damaged file", path);
    }
    snprintf(path, sizeof(path), "%s/disc/SLUS_216.78", root);
    elf = read_file(path, &elfSize);
    if (elf == NULL || elfSize < 0x34 || memcmp(elf, "\177ELF", 4) != 0) {
        data_fail("the game's program was not found", path);
    }
    {   /* the loaded sections as one image from 0x100000 */
        uint32_t shoff, sh[6];
        uint16_t shentsize, shnum;
        memcpy(&shoff, elf + 0x20, 4);
        memcpy(&shentsize, elf + 0x2E, 2);
        memcpy(&shnum, elf + 0x30, 2);
        srcSize[0] = ROM_END - ROM_BASE;
        src[0] = calloc(1, srcSize[0]);
        for (i = 0; i < shnum && (size_t)shoff + (size_t)(i + 1) * shentsize <= elfSize; i++) {
            memcpy(sh, elf + shoff + (size_t)i * shentsize, sizeof(sh)); /* name, type, flags, addr, offset, size */
            if ((sh[2] & 2) && sh[1] != 8 && sh[5] != 0 && sh[3] >= ROM_BASE && sh[3] + sh[5] <= ROM_END &&
                (size_t)sh[4] + sh[5] <= elfSize) {
                memcpy(src[0] + (sh[3] - ROM_BASE), elf + sh[4], sh[5]);
            }
        }
        free(elf);
    }
    snprintf(path, sizeof(path), "%s/disc/BIN/DBZP.BIN", root);
    src[1] = read_file(path, &srcSize[1]);
    if (src[1] == NULL) {
        data_fail("the game's menu program was not found", path);
    }
    for (i = 0; i < count; i++) {
        uint32_t r[4]; /* address in this program, source, offset in it, length */
        const uint8_t *from;
        memcpy(r, list + 16 + (size_t)i * 16, 16);
        if (r[1] > 1 || (size_t)r[2] + r[3] > srcSize[r[1]]) {
            data_fail("damaged file (list of the game's data)", NULL);
        }
        from = src[r[1]] + r[2];
        memcpy(Port_Ptr(r[0]), from, r[3]);
        for (k = 0; k < r[3]; k++) {
            hash = (hash ^ from[k]) * 0x100000001B3ull;
        }
    }
    free(src[0]);
    free(src[1]);
    free(list);
    if (hash != want) {
        data_fail("the game's programs in your game data are not the unmodified USA release (SLUS-21678)", NULL);
    }
}

#if PORT_LOW_REGION
/* (between the GS registers at 0x12000000 and the program at 0x20000000: see the note at STACK_BASE) */
#define LOW_ARENA_BASE 0x13000000u
#define LOW_ARENA_SIZE 0x0C000000u /* address space only: pages are taken as they are first used */
enum { LOW_SIZES = 256 };
PORT_HOST static uint8_t *sLowArena = NULL; /* where the region is: fixed once it is taken, not game state */
static uint8_t *sLowNext;
#ifdef _WIN32
PORT_HOST static uint8_t *sLowCommitted = NULL; /* how far the region's pages are committed (never given back) */
#endif
static struct { uint64_t size; void *head; } sLowList[LOW_SIZES];
static int sLowSizes;
static volatile int sLowLock;
#endif

/* For saving and restoring the game's state (port/src/gs/state.c): the port's own memory that belongs to it. The
   blocks of Port_LowAlloc hold what the game was handed by address (file handles, sound buffers), and the
   allocator's own variables say which of them are in use. Also where the game thread's stack ends. */
uint32_t Port_LowRegionSize(void) {
#if PORT_LOW_REGION
    return LOW_ARENA_SIZE;
#else
    return 0;
#endif
}

void *Port_LowAlloc(size_t size);
void Port_LowFree(void *addr);

/* A large block for the game that does not come out of its own heap (28 MB, sized for the console): the buffer of
   a stage larger than the disc's (battle_load.c). From the port's region, which is below 4 GB (the game's
   pointers are 32 bits) and is part of every saved state. As an address, not a pointer: the game's files are
   compiled with 32-bit pointers and must not be handed a host function's pointer result. 0: not available
   (the 32-bit program, whose blocks are the C library's and cannot be told from the heap's by address). */
/* (part sessionfix) 1 if the n bytes at p can be read (committed, readable pages), for the renderer's walk of a frame's
   display list (gs_core.c walk_chain): a block whose address is not memory at all is left out instead of crashing.
   Windows: VirtualQuery, the last few regions remembered (a frame's blocks come from a handful of regions); elsewhere 1. */
int Port_MemReadable(const void *p, size_t n) {
#ifdef _WIN32
    static struct { uintptr_t lo, hi; } seen[8];
    static int next;
    uintptr_t a = (uintptr_t)p, e = a + n;
    int k;
    if (n == 0) {
        return 1;
    }
    if (e < a) {
        return 0;
    }
    while (a < e) {
        MEMORY_BASIC_INFORMATION mi;
        int hit = 0;
        for (k = 0; k < 8; k++) {
            if (a >= seen[k].lo && a < seen[k].hi) {
                a = seen[k].hi;
                hit = 1;
                break;
            }
        }
        if (hit) {
            continue;
        }
        if (VirtualQuery((const void *)a, &mi, sizeof(mi)) == 0 || mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0 || mi.Protect == 0) {
            return 0;
        }
        seen[next].lo = (uintptr_t)mi.BaseAddress;
        seen[next].hi = (uintptr_t)mi.BaseAddress + mi.RegionSize;
        next = (next + 1) & 7;
        a = (uintptr_t)mi.BaseAddress + mi.RegionSize;
    }
    return 1;
#else
    (void)p;
    (void)n;
    return 1;
#endif
}

unsigned Port_GameBigAlloc(int size) {
#if PORT_LOW_REGION
    return Port_Addr(Port_LowAlloc((size_t)size));
#else
    (void)size;
    return 0;
#endif
}

/* How far the region's blocks reach, in KB (a test log: it stays put over many battle restarts unless a block leaks;
   0 without the region). */
unsigned Port_LowTopKB(void) {
#if PORT_LOW_REGION
    return sLowArena != NULL && sLowNext != NULL ? (unsigned)((size_t)(sLowNext - sLowArena) >> 10) : 0;
#else
    return 0;
#endif
}

/* 1 if `addr` was such a block (it is given back); 0: it is the game heap's (Heap_Free goes on). */
int Port_GameBigFree(unsigned addr) {
#if PORT_LOW_REGION
    if (sLowArena != NULL && addr >= Port_Addr(sLowArena) && addr - Port_Addr(sLowArena) < LOW_ARENA_SIZE) {
        Port_LowFree(Port_Ptr(addr));
        return 1;
    }
#else
    (void)addr;
#endif
    return 0;
}

int Port_StateExtra(void **p, size_t *n, int max) {
    int k = 0;
#if PORT_LOW_REGION
    if (max >= 4 && sLowArena != NULL) {
        p[k] = &sLowNext; n[k++] = sizeof(sLowNext);
        p[k] = sLowList; n[k++] = sizeof(sLowList);
        p[k] = &sLowSizes; n[k++] = sizeof(sLowSizes);
        p[k] = sLowArena; n[k++] = (size_t)(sLowNext - sLowArena);
    }
#else
    (void)p; (void)n; (void)max;
#endif
    return k;
}
/* (part 183, TAS S3: gs/state.c Port_TasSnapFit) Before a saved state read from a file is put back: the region's first
   `used` bytes can be written (Windows commits the region's pages as it grows: a state of another program run may reach
   further than this run has). sLowNext itself comes back with the state. */
void Port_LowReady(size_t used) {
#if PORT_LOW_REGION && defined(_WIN32)
    uint8_t *end;
    while (__sync_lock_test_and_set(&sLowLock, 1)) {
    }
    end = sLowArena != NULL && used <= LOW_ARENA_SIZE ? sLowArena + used : NULL;
    if (end != NULL && end > sLowCommitted) {
        size_t grow = ((size_t)(end - sLowCommitted) + 0xFFFFF) & ~(size_t)0xFFFFF;
        if ((size_t)(sLowArena + LOW_ARENA_SIZE - sLowCommitted) < grow) {
            grow = (size_t)(sLowArena + LOW_ARENA_SIZE - sLowCommitted);
        }
        if (VirtualAlloc(sLowCommitted, grow, MEM_COMMIT, PAGE_READWRITE) != NULL) {
            sLowCommitted += grow;
        }
    }
    __sync_lock_release(&sLowLock);
#else
    (void)used;
#endif
}

uint8_t *Port_GameStackTop(void) {
#if PORT_LOW_REGION
    return sGameStackTop;
#else
    return NULL;
#endif
}

/* Where the game's heap is in this process (at its PS2 address unless that was taken) and how large. */
void Port_HeapRegion(uint8_t **base, uint32_t *size) {
    *base = (uint8_t *)Port_Ptr(sHeapEnd - (HEAP_END - HEAP_BASE));
    *size = HEAP_END - HEAP_BASE;
}

#if PORT_LOW_REGION
static void low_region_take(void);
#endif
#if PORT_LOW_REGION && !defined(__APPLE__)
static void view_region_take(void); /* (part 193, testing: BT3_VIEW4; below) */
#endif
__attribute__((constructor)) static void Port_MapMemory(void) {
#ifdef _WIN32
    /* The program only works at the address it was linked for (the game's pointers are 4 bytes and absolute). It
       carries no relocation table, so Windows has to load it there; should it be somewhere else all the same (a
       system set to move every program, "Mandatory ASLR", moved builds that still had the table: a crash at the
       first write, before anything was printed), say so instead of crashing. */
    if ((uintptr_t)GetModuleHandleA(NULL) != 0x20000000u) {
        static const char msg[] = "Tenkaichi3Decomp was loaded at a different address than the one it needs (0x20000000) and cannot run.\n"
                                  "If \"Force randomization for images (Mandatory ASLR)\" is switched on in Windows Security > App & browser "
                                  "control > Exploit protection, switch it off for this program.\n";
        HANDLE err = GetStdHandle(STD_ERROR_HANDLE);
        DWORD done;
        if (err != NULL && err != INVALID_HANDLE_VALUE) {
            WriteFile(err, msg, sizeof(msg) - 1, &done, NULL);
        } else {
            MessageBoxA(NULL, msg, "Tenkaichi3Decomp", MB_OK | MB_ICONERROR);
        }
        ExitProcess(4);
    }
#endif
#if defined(__APPLE__)
    window_aligned();
#endif
    gPortStage = "reading the game's programs from gamedata";
    Port_LoadGameData();
    gPortStage = "reserving the game's memory";
#if defined(__APPLE__)
    map(STACK_BASE, STACK_SIZE, "the game thread's stack");
    low_region_take(); /* the region of Port_LowAlloc, now (see there) */
#elif defined(__x86_64__) && !defined(_WIN32)
    mallopt(M_MMAP_MAX, 0);
    mallopt(M_ARENA_MAX, 1);
    map(STACK_BASE, STACK_SIZE, "the game thread's stack");
    low_region_take(); /* the region of Port_LowAlloc, now (see there) */
#endif
#if defined(__x86_64__) && defined(_WIN32)
    low_region_take();
#endif
    map_heap();
    map(0x10000000u, 0x10000, "the hardware registers");
    map(0x12000000u, 0x2000, "the GS registers");
    map(0x70000000u, 0x4000, "the scratchpad");
#if defined(__x86_64__) && defined(_WIN32)
    /* (testing: the 4-model viewer's region, taken now: later no room is left below 2 GB. Part 215: also for the online
       select's View 2, which only exists in the parallel picks / a session of 4 copies: BT3_SEL_PAR, BT3_NET_PEERS. Part
       220: the training technique's page, which keeps Ultimate Training's painting there: BT3_TRAINER_BOX. Part 222: the
       page is reached from the training menu, which any run can open: the region is taken at every start; it is only
       address space until a block is used, and it is not the game's state) */
    view_region_take();
#endif
    gPortStage = "memory ready, before the program's main";
}

/* The game's malloc (include/port_compat.h renames it): a bump allocator over the heap region, 16-byte aligned. */
void *Port_Malloc(uint32_t size) {
    uint32_t p = (sHeapNext + 15) & ~15u;

    if (size > sHeapEnd - p) {
        fprintf(stderr, "bt3: malloc(0x%X) does not fit in the game heap\n", size);
        exit(2);
    }
    sHeapNext = p + size;
    return Port_Ptr(p);
}

/* Memory the port hands to the game by address (file handles, the "second processor's" memory): zeroed, and below
   4 GB in the 64-bit build, where the game keeps such an address in 4 bytes. The C library's malloc is not safe
   for this there: it moves to mappings far above 4 GB whenever the break area cannot grow. */
#if PORT_LOW_REGION
/* Takes the region of Port_LowAlloc. At the program's start (Port_MapMemory), before anything else can sit at its
   address and before any state is saved: a state restored to before the region existed would otherwise take it a
   second time, somewhere else. */
static void low_region_take(void) {
#ifdef _WIN32
        /* address space only (reserved); pages are committed as the region is used, below */
        sLowArena = VirtualAlloc((void *)(uintptr_t)LOW_ARENA_BASE, LOW_ARENA_SIZE, MEM_RESERVE | MEM_WRITE_WATCH, PAGE_READWRITE);
        if (sLowArena == NULL) {
            sLowArena = low_reserve(LOW_ARENA_SIZE);
        }
        if (sLowArena == NULL) {
            fprintf(stderr, "bt3: no room below 2 GB for the port's own blocks\n");
            exit(2);
        }
        sLowCommitted = sLowArena;
#elif defined(__APPLE__)
        sLowArena = map_at(LOW_ARENA_BASE, LOW_ARENA_SIZE); /* (pages are only taken as they are first used) */
        if (sLowArena == NULL) {
            fprintf(stderr, "bt3: the window has no room for the port's own blocks\n");
            exit(2);
        }
#else
        sLowArena = mmap((void *)(uintptr_t)LOW_ARENA_BASE, LOW_ARENA_SIZE, PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
        if (sLowArena == MAP_FAILED || sLowArena != (uint8_t *)(uintptr_t)LOW_ARENA_BASE) { /* taken: anywhere below 4 GB */
            sLowArena = mmap(NULL, LOW_ARENA_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_32BIT, -1, 0);
        }
        if (sLowArena == MAP_FAILED) {
            fprintf(stderr, "bt3: no memory below 4 GB for the port's own blocks\n");
            exit(2);
        }
#endif
        sLowNext = sLowArena;
}

#endif

void *Port_LowAlloc(size_t size) {
#if PORT_LOW_REGION
    /* From one region at a fixed address, handed out in order, freed blocks reused by size (last freed first).
       The addresses end up in the game's memory (file handles, sound buffers); with the system choosing them they
       differed from run to run, and so did the game's state. This way they depend only on the order of the
       requests. */
    size_t total = (size + 16 + 255) & ~(size_t)255;
    uint64_t *p = NULL;
    int i;

    if (total > 4096) {
        total = (total + 4095) & ~(size_t)4095;
    }
    while (__sync_lock_test_and_set(&sLowLock, 1)) {
    }
    if (sLowArena == NULL) {
        low_region_take();
    }
    for (i = 0; i < sLowSizes; i++) {
        if (sLowList[i].size == total && sLowList[i].head != NULL) {
            p = sLowList[i].head;
            sLowList[i].head = *(void **)p;
            memset(p, 0, total);
            break;
        }
    }
    if (p == NULL) {
        if ((size_t)(sLowArena + LOW_ARENA_SIZE - sLowNext) < total) {
            fprintf(stderr, "bt3: no memory below 4 GB for %zu bytes\n", size);
            exit(2);
        }
        p = (uint64_t *)sLowNext;
        sLowNext += total;
#ifdef _WIN32
        if (sLowNext > sLowCommitted) { /* commit what is new, a megabyte at a time */
            size_t grow = ((size_t)(sLowNext - sLowCommitted) + 0xFFFFF) & ~(size_t)0xFFFFF;
            if ((size_t)(sLowArena + LOW_ARENA_SIZE - sLowCommitted) < grow) {
                grow = (size_t)(sLowArena + LOW_ARENA_SIZE - sLowCommitted);
            }
            if (VirtualAlloc(sLowCommitted, grow, MEM_COMMIT, PAGE_READWRITE) == NULL) {
                fprintf(stderr, "bt3: no memory for the port's own blocks\n");
                exit(2);
            }
            sLowCommitted += grow;
        }
#endif
        /* cleared: after the game's state was restored to an earlier moment, the memory above the restored end
           of the region still holds the blocks of the frames that were undone (a file handle with its read
           position, which made the re-run frame's read loop spin for ever) */
        memset(p, 0, total);
    }
    p[0] = total;
    __sync_lock_release(&sLowLock);
    return p + 2;
#else
    return calloc(1, size);
#endif
}

void Port_LowFree(void *addr) {
#if PORT_LOW_REGION
    if (addr != NULL) {
        uint64_t *p = (uint64_t *)addr - 2, total = p[0];
        int i;
        while (__sync_lock_test_and_set(&sLowLock, 1)) {
        }
        for (i = 0; i < sLowSizes && sLowList[i].size != total; i++) {
        }
        if (i == sLowSizes && sLowSizes < LOW_SIZES) {
            sLowList[sLowSizes].size = total;
            sLowList[sLowSizes].head = NULL;
            sLowSizes++;
        }
        if (i < sLowSizes) { /* (with the table of sizes full the block is simply not reused) */
            *(void **)p = sLowList[i].head;
            sLowList[i].head = p;
        }
        __sync_lock_release(&sLowLock);
    }
#else
    free(addr);
#endif
}

/* ------------------------------------------------------------------------- (part 193, testing: BT3_VIEW4)
   A second block region for memory that only SHOWS something: the model buffers of the 4-model viewer prototype
   (src/menu/menu_h_b.c, Port_View4*). Unlike Port_LowAlloc's region it is NOT part of the game's state: its
   variables are PORT_HOST and Port_StateExtra does not list it, so a saved state, its checksum (BT3_HASH) and a
   rollback neither cover nor restore it. Only with BT3_VIEW4 (part 215: or the online select's View 2, which also puts
   its battle modules' heap requests here: src/sys/heap.c gPortHeapToView): a run without them never takes the region
   and nothing changes. (part 215) Blocks are 64-byte aligned (the header 64 bytes before), as the heap's. Below 4 GB (the game keeps the addresses in 4 bytes); handed out in order, freed blocks reused by size,
   everything back to empty when the last block is freed. 0 = none (the 32-bit and macOS builds, or no room): the
   caller then uses the game heap.
   Windows: taken at the program's start (Port_MapMemory), as the low region is: measured, once the renderer runs no
   free range of even 16 MB is left below 2 GB (the largest 3 MB). (part 222: at every start, for the training menu's
   technique page; Linux takes it at the first block, as before.) */
#if PORT_LOW_REGION && !defined(__APPLE__)
#define VIEW_ARENA_SIZE 0x4000000u /* 64 MB of address space; pages are only used as blocks are */
PORT_HOST static uint8_t *sViewArena = NULL, *sViewNext = NULL, *sViewHigh = NULL;
PORT_HOST static uint32_t sViewSize = VIEW_ARENA_SIZE; /* (Windows: maybe less, see view_region_take) */
PORT_HOST static int sViewTried = 0;
#ifdef _WIN32
PORT_HOST static uint8_t *sViewCommitted = NULL;
#endif
PORT_HOST static struct { uint32_t size; void *head; } sViewList[32];
PORT_HOST static int sViewSizes = 0, sViewLive = 0;

static void view_region_take(void) {
    if (sViewTried) {
        return;
    }
    sViewTried = 1;
#ifdef _WIN32
    for (sViewSize = VIEW_ARENA_SIZE; sViewArena == NULL && sViewSize >= 0x1000000u; sViewSize >>= 1) {
        sViewArena = low_reserve(sViewSize); /* (the largest that fits, down to 16 MB) */
    }
    if (sViewArena != NULL) {
        sViewSize <<= 1;
    }
    sViewCommitted = sViewArena;
#else
    sViewArena = mmap(NULL, VIEW_ARENA_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_32BIT, -1, 0);
    if (sViewArena == MAP_FAILED) {
        sViewArena = NULL;
    }
#endif
    if (sViewArena == NULL) {
        fprintf(stderr, "bt3: view region: no room below 4 GB (the game heap is used instead)\n");
        return;
    }
    fprintf(stderr, "bt3: view region: %u MB at %p (testing; not the game's state)\n", (unsigned)(sViewSize >> 20), (void *)sViewArena);
    sViewNext = sViewHigh = sViewArena;
}
#endif

unsigned Port_ViewAlloc(int size) {
#if PORT_LOW_REGION && !defined(__APPLE__)
    uint32_t total = ((uint32_t)size + 64 + 4095) & ~4095u; /* (part 215: the block at 64 bytes in: 64-byte aligned, as the heap gives) */
    uint64_t *p = NULL;
    int i;

    if (size <= 0) {
        return 0;
    }
    view_region_take();
    if (sViewArena == NULL) {
        return 0;
    }
    for (i = 0; i < sViewSizes; i++) {
        if (sViewList[i].size == total && sViewList[i].head != NULL) {
            p = sViewList[i].head;
            sViewList[i].head = *(void **)p;
            break;
        }
    }
    if (p == NULL) {
        if ((size_t)(sViewArena + sViewSize - sViewNext) < total) {
            static unsigned full;
            if (full++ < 8 || full % 100 == 0) { /* (part fixa13) */
                fprintf(stderr, "bt3: view region: full: %d bytes not given (%u KB used, %d blocks live, %d sizes kept)\n", size,
                        (unsigned)((size_t)(sViewNext - sViewArena) >> 10), sViewLive, sViewSizes);
            }
            return 0;
        }
        p = (uint64_t *)sViewNext;
        sViewNext += total;
#ifdef _WIN32
        if (sViewNext > sViewCommitted) {
            size_t grow = ((size_t)(sViewNext - sViewCommitted) + 0xFFFFF) & ~(size_t)0xFFFFF;
            if ((size_t)(sViewArena + sViewSize - sViewCommitted) < grow) {
                grow = (size_t)(sViewArena + sViewSize - sViewCommitted);
            }
            if (VirtualAlloc(sViewCommitted, grow, MEM_COMMIT, PAGE_READWRITE) == NULL) {
                sViewNext -= total;
                return 0;
            }
            sViewCommitted += grow;
        }
#endif
        if (sViewNext > sViewHigh) {
            sViewHigh = sViewNext;
        }
    }
    p[0] = total;
    sViewLive++;
    return Port_Addr(p + 8);
#else
    (void)size;
    return 0;
#endif
}

/* (part fixa13) src/sys/heap.c: a block of the GAME heap taken / given back while the select's View 2 runs (stderr; the first
   8, then every 100th). */
int Port_ViewStats(unsigned *nowKB, unsigned *highKB);
void Port_HeapView2Note(const char *what, int size, unsigned align, unsigned addr) {
    extern unsigned gPortVBlanks;
    static unsigned n;
    unsigned now = 0, high = 0;
    int live = Port_ViewStats(&now, &high);
    n++;
    if (n <= 8 || n % 100 == 0) {
        fprintf(stderr, "bt3: view2: blank %u: %s the GAME heap: %d bytes (align %u) at %08x (%u so far; view region %u KB, most %u KB, %d blocks)\n",
                gPortVBlanks, what, size, align, addr, n, now, high, live);
    }
}

/* (part fixa13) One stderr line at each start / end of the select's View 2 (src/menu/menu_h_b.c): the view region and the
   game heap then (a friend's log of a freeze in the select can say how full they were). */
void Port_View2Say(const char *what, int heapFree, unsigned heapLargest) {
    extern unsigned gPortVBlanks;
    unsigned now = 0, high = 0;
    int live = Port_ViewStats(&now, &high);
    fprintf(stderr, "bt3: view2: blank %u: %s; view region %u KB in use (most %u KB, %d blocks); game heap free %d (largest %u)\n", gPortVBlanks, what,
            now, high, live, heapFree, heapLargest);
}

/* 1 if `addr` was a block of that region (it is given back), else 0. */
int Port_ViewFree(unsigned addr) {
#if PORT_LOW_REGION && !defined(__APPLE__)
    uint64_t *p;
    int i;

    if (sViewArena == NULL || addr < Port_Addr(sViewArena) || addr - Port_Addr(sViewArena) >= sViewSize) {
        return 0;
    }
    p = (uint64_t *)Port_Ptr(addr) - 8;
    if (--sViewLive <= 0) { /* the last one: the region is empty again */
        sViewLive = 0;
        sViewSizes = 0;
        sViewNext = sViewArena;
        return 1;
    }
    for (i = 0; i < sViewSizes && sViewList[i].size != (uint32_t)p[0]; i++) {
    }
    if (i == sViewSizes && sViewSizes < 32) {
        sViewList[sViewSizes].size = (uint32_t)p[0];
        sViewList[sViewSizes].head = NULL;
        sViewSizes++;
    }
    if (i < sViewSizes) {
        *(void **)p = sViewList[i].head;
        sViewList[i].head = p;
    }
    return 1;
#else
    (void)addr;
    return 0;
#endif
}

/* The region's use in KB: [0] how far it reaches now, [1] the most it ever reached; and the live block count. */
int Port_ViewStats(unsigned *nowKB, unsigned *highKB) {
#if PORT_LOW_REGION && !defined(__APPLE__)
    *nowKB = sViewArena != NULL ? (unsigned)((size_t)(sViewNext - sViewArena) >> 10) : 0;
    *highKB = sViewArena != NULL ? (unsigned)((size_t)(sViewHigh - sViewArena) >> 10) : 0;
    return sViewLive;
#else
    *nowKB = *highKB = 0;
    return 0;
#endif
}

/* A clock in microseconds (testing: how long a step took; wraps after ~71 minutes, take differences only). */
#ifndef _WIN32
#include <time.h>
#endif
unsigned Port_ViewUs(void) {
#ifdef _WIN32
    PORT_HOST static LARGE_INTEGER freq; /* (not the game's state) */
    LARGE_INTEGER now;
    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
    }
    QueryPerformanceCounter(&now);
    return (unsigned)((unsigned long long)now.QuadPart * 1000000ull / (unsigned long long)freq.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned)((unsigned long long)ts.tv_sec * 1000000ull + (unsigned long long)ts.tv_nsec / 1000u);
#endif
}

/* The viewer's variables (testing), read here: the game's own files keep pointers in 4 bytes, and the environment's
   strings lie above 4 GB. Port_ViewEnv: the number (def if unset); Port_ViewEnvList: "a,b,c" into out[0..max-1],
   how many; Port_ViewEnvTest: BT3_VIEW4_TEST's kind (0 all, 1 burst, 2 cycles, 3 pool, -1 none) and its numbers. */
int Port_ViewEnv(const char *name, int def) {
    const char *e = getenv(name);
    return e != NULL && *e != '\0' ? atoi(e) : def;
}

int Port_ViewEnvList(const char *name, int *out, int max) {
    const char *e = getenv(name);
    int n = 0;
    while (e != NULL && *e != '\0' && n < max) {
        out[n++] = atoi(e);
        while (*e != '\0' && *e != ',') {
            e++;
        }
        if (*e == ',') {
            e++;
        }
    }
    return n;
}

int Port_ViewEnvTest(int *args, int max) {
    const char *e = getenv("BT3_VIEW4_TEST");
    int kind, k = 0;
    if (e == NULL || *e == '\0') {
        return -1;
    }
    kind = e[0] == 'a' ? 0 : e[0] == 'b' ? 1 : e[0] == 'c' ? 2 : e[0] == 'p' ? 3 : -1;
    while (*e != '\0' && k < max) {
        while (*e != '\0' && *e != ',') {
            e++;
        }
        if (*e == ',') {
            e++;
            args[k++] = atoi(e);
        }
    }
    return kind;
}
