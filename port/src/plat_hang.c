/*
 * (part pistas) Clues when the program hangs or crashes, for the reports players send with JUNTAR_LOGS.
 *
 * The drawing's state (gPortGsDiag, written by gs/gs_core.c as it walks a frame's display list and as the render thread
 * draws one): which list, which DMA tag, its data address and size, the frame and the blank. A crash report
 * (plat_crash.c) prints it; so does a hang report.
 *
 * The hang watch (Windows): a thread of its own looks once a second whether the game's thread still reaches vertical
 * blanks and whether the render thread is still busy with the same list. When the game's thread has not reached a blank
 * for HANG_GAME_S seconds (and is not in a known long wait: connecting a session, Port_HangQuietFor), or the render
 * thread has been drawing the same list for HANG_RENDER_S seconds (it is also the thread that answers the window: past
 * 5 s Windows says "not responding"), it writes bt3_hang.txt next to the log: why, how long, the last step, the drawing's
 * state, and the return addresses of the game's thread and of the render thread (both stopped for the moment it takes,
 * then let go on; looked up in the build's map file like bt3_crash.txt). Again at 60 s if it is still stuck there, and
 * "went on after N s" when it moves again. The report is written with the system's own calls only (the stuck thread may
 * hold the C library's locks); nothing of the game's state is read beyond the counters, nothing is written to it, no
 * memory dump, no names or sessions of the player. Not on the 32-bit build or without the window's thread.
 * Testing: BT3_TEST_HANG=<blank>[,render] the game's thread (or the render thread) stops for good at that blank.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

volatile uint32_t gPortGsDiag[16];         /* gs_core.c: see PORT_GSDIAG_* there */
volatile unsigned long long gPortHangQuietUntilMs; /* a known long wait until then (milliseconds of GetTickCount64) */
volatile unsigned gPortRenderListsDone;    /* gs_core.c: lists the render thread finished */
volatile int gPortRenderBusy;              /* gs_core.c: the render thread is drawing a list */
volatile unsigned gPortGameThreadId, gPortRenderThreadId;

#if defined(_WIN32) && defined(__x86_64__)
#if !defined(_WIN32_WINNT) || _WIN32_WINNT < 0x0600
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0600 /* (GetTickCount64) */
#endif
#include <windows.h>
#include <io.h>

void Port_HangQuietFor(unsigned seconds) {
    gPortHangQuietUntilMs = seconds != 0 ? GetTickCount64() + (unsigned long long)seconds * 1000ull : 0;
}

enum { HANG_GAME_S = 20, HANG_RENDER_S = 10, HANG_AGAIN_S = 60 };

static HANDLE sOut;

static void hput(const char *s) {
    DWORD n = (DWORD)strlen(s), done;
    if (sOut != INVALID_HANDLE_VALUE && sOut != NULL) {
        WriteFile(sOut, s, n, &done, NULL);
    }
}

static void hhex(unsigned long long v, int digits) {
    char b[20];
    int i;
    for (i = 0; i < digits; i++) {
        b[i] = "0123456789ABCDEF"[(v >> ((digits - 1 - i) * 4)) & 15];
    }
    b[digits] = '\0';
    hput("0x");
    hput(b);
}

static void hdec(unsigned long long v) {
    char b[24];
    int i = 23;
    b[i] = '\0';
    do {
        b[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v != 0 && i > 0);
    hput(b + i);
}

static void hwhere(DWORD64 addr) {
    HMODULE m = NULL;
    char name[MAX_PATH];
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)(uintptr_t)addr, &m) &&
        m != NULL && GetModuleFileNameA(m, name, sizeof(name)) != 0) {
        const char *base = name, *p;
        for (p = name; *p != '\0'; p++) {
            if (*p == '\\' || *p == '/') {
                base = p + 1; /* (the file name only: no folder, nothing of the player's) */
            }
        }
        hput(" (");
        hput(base);
        hput(" + ");
        hhex((unsigned long long)(addr - (DWORD64)(uintptr_t)m), 8);
        hput(")");
    }
}

/* The return addresses of thread `id`, stopped for the moment (x64 unwinding with the system's function tables). */
static void hstack(const char *what, unsigned id) {
    HANDLE t;
    CONTEXT c;
    int i;

    hput(what);
    if (id == 0 || id == GetCurrentThreadId()) {
        hput(": not known\r\n");
        return;
    }
    t = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, id);
    if (t == NULL) {
        hput(": cannot be looked at\r\n");
        return;
    }
    if (SuspendThread(t) == (DWORD)-1) {
        CloseHandle(t);
        hput(": cannot be stopped\r\n");
        return;
    }
    memset(&c, 0, sizeof(c));
    c.ContextFlags = CONTEXT_FULL;
    if (!GetThreadContext(t, &c)) {
        ResumeThread(t);
        CloseHandle(t);
        hput(": no context\r\n");
        return;
    }
    hput(" (innermost first):\r\n");
    for (i = 0; i < 32 && c.Rip != 0; i++) {
        DWORD64 imageBase = 0;
        PRUNTIME_FUNCTION f;
        hput("  ");
        hhex(c.Rip, 16);
        hwhere(c.Rip);
        hput("\r\n");
        f = RtlLookupFunctionEntry(c.Rip, &imageBase, NULL);
        if (f == NULL) { /* a leaf function: its return address is on top of the stack */
            if (c.Rsp == 0 || IsBadReadPtr((const void *)(uintptr_t)c.Rsp, 8)) {
                break;
            }
            c.Rip = *(DWORD64 *)(uintptr_t)c.Rsp;
            c.Rsp += 8;
        } else {
            PVOID handlerData = NULL;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, c.Rip, f, &c, &handlerData, &establisher, NULL);
        }
    }
    ResumeThread(t);
    CloseHandle(t);
}

static void hdiag(void) {
    static const char *const kPhase[4] = {"idle", "the game's walk of the list (hand-over copy)", "the game's walk of the list (drawn at once)",
                                          "the render thread drawing the copy"};
    uint32_t ph = gPortGsDiag[0];
    hput("drawing: ");
    hput(ph < 4 ? kPhase[ph] : "?");
    hput("; frame ");
    hdec(gPortGsDiag[8]);
    hput(", blank ");
    hdec(gPortGsDiag[9]);
    hput("\r\nlast DMA tag of the game's walk: at ");
    hhex(gPortGsDiag[1], 8);
    hput(" words ");
    hhex(gPortGsDiag[2], 8);
    hput(" ");
    hhex(gPortGsDiag[3], 8);
    hput(" ");
    hhex(gPortGsDiag[4], 8);
    hput(" ");
    hhex(gPortGsDiag[5], 8);
    hput("; its data at ");
    hhex(gPortGsDiag[6], 8);
    hput(", ");
    hdec(gPortGsDiag[7]);
    hput(" quadwords; tags walked in that list ");
    hdec(gPortGsDiag[10]);
    hput("\r\nrender thread: ");
    hput(gPortRenderBusy ? "drawing a list" : "waiting");
    hput(", block ");
    hdec(gPortGsDiag[11]);
    hput(" of its copy (");
    hdec(gPortGsDiag[12]);
    hput(" quadwords), lists finished ");
    hdec(gPortRenderListsDone);
    hput(", new textures this frame ");
    {
        extern unsigned gGpuNewTex; /* gs_draw.c */
        hdec(gGpuNewTex);
    }
    hput("\r\n");
}

static void hreport(const char *why, unsigned long long secs, int again) {
    extern const char *volatile gPortStage; /* plat_mem.c */
    extern unsigned gPortVBlanks;           /* plat_stub.c */
    SYSTEMTIME st;
    sOut = CreateFileA("bt3_hang.txt", again ? FILE_APPEND_DATA : GENERIC_WRITE, FILE_SHARE_READ, NULL, again ? OPEN_ALWAYS : CREATE_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL, NULL);
    GetLocalTime(&st);
    hput(again ? "\r\n--- still stuck ---\r\n" : "");
    hput("bt3: hang: ");
    hput(why);
    hput(" for ");
    hdec(secs);
    hput(" s (at ");
    hdec(st.wHour);
    hput(":");
    hput(st.wMinute < 10 ? "0" : "");
    hdec(st.wMinute);
    hput(":");
    hput(st.wSecond < 10 ? "0" : "");
    hdec(st.wSecond);
    hput(")\r\nlast step reached: ");
    hput(gPortStage);
    hput("\r\nvertical blanks: ");
    hdec(gPortVBlanks);
    hput("\r\n");
    hdiag();
    hstack("game thread", gPortGameThreadId);
    hstack("render thread", gPortRenderThreadId);
    hput("(addresses in Tenkaichi3Decomp.exe are looked up in the build's map file)\r\n");
    if (sOut != INVALID_HANDLE_VALUE) {
        CloseHandle(sOut);
    }
    sOut = NULL;
    {   /* one line in the log too (the system's handle of the log: no C library lock) */
        HANDLE log = (HANDLE)_get_osfhandle(2);
        DWORD done;
        const char *m = again ? "bt3: hang: still stuck (bt3_hang.txt)\r\n" : "bt3: hang: the program stopped answering: the report is in bt3_hang.txt\r\n";
        if (log != NULL && log != INVALID_HANDLE_VALUE) {
            WriteFile(log, m, (DWORD)strlen(m), &done, NULL);
        }
    }
}

static DWORD WINAPI watch(LPVOID arg) {
    extern unsigned gPortVBlanks;
    unsigned lastBlank = gPortVBlanks, lastLists = gPortRenderListsDone;
    unsigned long long blankAt = GetTickCount64(), listAt = blankAt, reportedAt = 0;
    int stuck = 0; /* 0 no, 1 reported, 2 reported again */
    (void)arg;
    for (;;) {
        unsigned long long now;
        unsigned b, l;
        Sleep(1000);
        now = GetTickCount64();
        b = gPortVBlanks;
        l = gPortRenderListsDone;
        if (b != lastBlank) {
            lastBlank = b;
            blankAt = now;
        }
        if (l != lastLists || !gPortRenderBusy) {
            lastLists = l;
            listAt = now;
        }
        if (now < gPortHangQuietUntilMs) {
            blankAt = now; /* (a known long wait: connecting a session) */
        }
        {
            int game = now - blankAt >= HANG_GAME_S * 1000ull, render = gPortRenderBusy && now - listAt >= HANG_RENDER_S * 1000ull;
            if (game || render) {
                unsigned long long secs = (now - (render ? listAt : blankAt)) / 1000ull;
                const char *why = render ? "the render thread has been drawing the same list" : "the game's thread reached no vertical blank";
                if (stuck == 0) {
                    hreport(why, secs, 0);
                    stuck = 1;
                    reportedAt = now;
                } else if (stuck == 1 && now - reportedAt >= HANG_AGAIN_S * 1000ull) {
                    hreport(why, secs, 1);
                    stuck = 2;
                }
            } else if (stuck != 0) {
                HANDLE log = (HANDLE)_get_osfhandle(2);
                DWORD done;
                const char *m = "bt3: hang: the program went on again (see bt3_hang.txt)\r\n";
                if (log != NULL && log != INVALID_HANDLE_VALUE) {
                    WriteFile(log, m, (DWORD)strlen(m), &done, NULL);
                }
                stuck = 0;
            }
        }
    }
    return 0;
}

/* From the game's thread at the start (plat_stub.c Port_VBlank's first call). */
void Port_HangWatchStart(void) {
    static int started;
    if (started) {
        return;
    }
    started = 1;
    gPortGameThreadId = GetCurrentThreadId();
    if (getenv("BT3_NO_HANG_WATCH") == NULL) {
        HANDLE h = CreateThread(NULL, 64 * 1024, watch, NULL, 0, NULL);
        if (h != NULL) {
            CloseHandle(h);
        }
    }
}

void Port_HangNoteRenderThread(void) {
    gPortRenderThreadId = GetCurrentThreadId();
}

/* BT3_TEST_HANG=<blank>[,render] (testing): from Port_VBlank. */
void Port_HangTest(unsigned blank) {
    static int at = -2, render;
    if (at == -2) {
        const char *e = getenv("BT3_TEST_HANG");
        at = e != NULL ? atoi(e) : -1;
        render = e != NULL && strstr(e, "render") != NULL;
    }
    if (at > 0 && blank == (unsigned)at) {
        if (render) {
            extern volatile int gPortRenderHangTest; /* gs_core.c */
            gPortRenderHangTest = 1;
        } else {
            for (;;) {
                Sleep(1000); /* (the game's thread stops for good) */
            }
        }
    }
}
#else
void Port_HangQuietFor(unsigned seconds) { (void)seconds; }
void Port_HangWatchStart(void) {}
void Port_HangNoteRenderThread(void) {}
void Port_HangTest(unsigned blank) { (void)blank; }
#endif
