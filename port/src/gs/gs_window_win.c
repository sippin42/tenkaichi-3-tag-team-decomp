/* The window's title bar, borders and system menu without Windows' modal loops (part 275).
 *
 * On Windows, pressing the title bar (to drag the window), a border (to resize it), a caption button (minimize,
 * maximize, close: held down) or opening the system menu (right click on the title bar, the icon) makes the default
 * window procedure run a loop of its own (DefWindowProc: WM_SYSCOMMAND SC_MOVE / SC_SIZE, the caption button's
 * tracking, TrackPopupMenu) that only returns when the mouse button is let go or the menu closes. That loop runs
 * inside the call that took the window's events (SDL_PumpEvents / SDL_PollEvent), on the window's thread:
 *   - without the render thread, the window's thread is the game's: the game stood still while the button was held;
 *   - with the render thread (gs_core.c), the window is that thread's: the game's thread waited for it at its next
 *     list (render_wait) and stood still too.
 * Measured (part 275, a session of 4 by loopback, rollback 8): 5 s of resizing or of the system menu on one copy =
 * 5 s with 0 blanks on that copy and on the 3 others (they wait at the rollback window); a caption button held for
 * 6 s ended the session for the others ("nothing from slot 0 for 6 s"). A player could make lag on purpose.
 *
 * Here the window's procedure is subclassed (once, on the window's thread) and those four things are done without
 * a loop of their own:
 *   - title bar: pressed, the window follows the mouse from the window's own mouse events (the mouse is captured
 *     while the button is held); Escape puts it back. A maximized window is not moved (double click or the
 *     maximize button restores it, as before);
 *   - borders and corners: the same, resizing (the size limits SDL gives, WM_GETMINMAXINFO / WM_SIZING, are kept);
 *   - caption buttons: their action happens when the button is let go over the same button (no tracking loop);
 *   - the system menu (right click on the title bar or on the icon, a click on the icon, Shift + right click on the
 *     taskbar button) is not opened: its entries are all reachable otherwise (Alt+Space already did nothing: SDL).
 * What changes for the user: dragging the window to a screen edge no longer snaps it (Win + arrows still do), and
 * there is no system menu. Everything else of the window (full screen, F11, the settings window, the controls) is
 * as before; full screen has no title bar or borders, so nothing of this happens there.
 * The game's state is not touched: this is the window's handling only. BT3_WIN_MODAL=1 leaves Windows' own loops
 * (as before part 275). BT3_TRACE_WINDRAG=1 logs each drag / resize / button / menu that is handled here (tests).
 * Linux / macOS: nothing (their window systems do not block the program while a window is moved). */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>

static HWND sHwnd;        /* the window subclassed (SDL may make a new one: GsWin_Keep looks every frame) */
static WNDPROC sSdlProc;  /* SDL's procedure, called for everything not handled here */
static int sDrag;         /* 0 none, 1 moving, 2 resizing */
static int sEdge;         /* while resizing: the border, WMSZ_LEFT (1) .. WMSZ_BOTTOMRIGHT (8) */
static POINT sFrom;       /* the cursor where it began (screen) */
static RECT sStart;       /* the window's rectangle then */
static WPARAM sButton;    /* a caption button pressed (HTMINBUTTON / HTMAXBUTTON / HTCLOSE / HTHELP), 0 none */
static int sTrace = -1;

static void trace(const char *what) {
    if (sTrace < 0) {
        sTrace = getenv("BT3_TRACE_WINDRAG") != NULL;
    }
    if (sTrace) {
        fprintf(stderr, "windrag: %s\n", what);
    }
}

static void drag_begin(HWND h, int mode, int edge) {
    GetCursorPos(&sFrom);
    GetWindowRect(h, &sStart);
    sDrag = mode;
    sEdge = edge;
    SetCapture(h);
    trace(mode == 1 ? "move begins (no modal loop)" : "resize begins (no modal loop)");
}

static void drag_end(HWND h, int cancel) {
    if (cancel) {
        SetWindowPos(h, NULL, sStart.left, sStart.top, sStart.right - sStart.left, sStart.bottom - sStart.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    sDrag = 0;
    if (GetCapture() == h) {
        ReleaseCapture();
    }
    trace(cancel ? "drag cancelled" : "drag ends");
}

/* The window where the cursor at `p` (screen) puts it. */
static void drag_to(HWND h, POINT p) {
    RECT r = sStart;
    int dx = p.x - sFrom.x, dy = p.y - sFrom.y;

    if (sDrag == 1) {
        OffsetRect(&r, dx, dy);
        SendMessageW(h, WM_MOVING, 0, (LPARAM)&r);
        SetWindowPos(h, NULL, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }
    {
        MINMAXINFO mm;
        int left = sEdge == WMSZ_LEFT || sEdge == WMSZ_TOPLEFT || sEdge == WMSZ_BOTTOMLEFT;
        int right = sEdge == WMSZ_RIGHT || sEdge == WMSZ_TOPRIGHT || sEdge == WMSZ_BOTTOMRIGHT;
        int top = sEdge == WMSZ_TOP || sEdge == WMSZ_TOPLEFT || sEdge == WMSZ_TOPRIGHT;
        int bottom = sEdge == WMSZ_BOTTOM || sEdge == WMSZ_BOTTOMLEFT || sEdge == WMSZ_BOTTOMRIGHT;
        int w, hh;

        ZeroMemory(&mm, sizeof(mm));
        mm.ptMinTrackSize.x = GetSystemMetrics(SM_CXMINTRACK);
        mm.ptMinTrackSize.y = GetSystemMetrics(SM_CYMINTRACK);
        mm.ptMaxTrackSize.x = GetSystemMetrics(SM_CXMAXTRACK);
        mm.ptMaxTrackSize.y = GetSystemMetrics(SM_CYMAXTRACK);
        SendMessageW(h, WM_GETMINMAXINFO, 0, (LPARAM)&mm); /* (SDL's minimum / maximum size, if any) */
        if (left) { r.left += dx; }
        if (right) { r.right += dx; }
        if (top) { r.top += dy; }
        if (bottom) { r.bottom += dy; }
        w = r.right - r.left;
        hh = r.bottom - r.top;
        w = w < mm.ptMinTrackSize.x ? mm.ptMinTrackSize.x : w > mm.ptMaxTrackSize.x ? mm.ptMaxTrackSize.x : w;
        hh = hh < mm.ptMinTrackSize.y ? mm.ptMinTrackSize.y : hh > mm.ptMaxTrackSize.y ? mm.ptMaxTrackSize.y : hh;
        if (left) { r.left = r.right - w; } else { r.right = r.left + w; }
        if (top) { r.top = r.bottom - hh; } else { r.bottom = r.top + hh; }
        SendMessageW(h, WM_SIZING, (WPARAM)sEdge, (LPARAM)&r);
        SetWindowPos(h, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

/* The left mouse button is held: as this thread last saw it, or the device itself (GetAsyncKeyState reads the
   physical buttons: the right one when the buttons are swapped). */
static int button_held(void) {
    return GetKeyState(VK_LBUTTON) < 0 || GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) < 0;
}

/* A mouse message's point (client coordinates while captured) on the screen. */
static POINT msg_point(HWND h, LPARAM l) {
    POINT p;
    p.x = (short)LOWORD(l);
    p.y = (short)HIWORD(l);
    ClientToScreen(h, &p);
    return p;
}

static LRESULT CALLBACK no_modal_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_NCLBUTTONDOWN:
        if (w == HTCAPTION) {
            if (!IsZoomed(h) && !IsIconic(h)) {
                drag_begin(h, 1, 0);
            }
            return 0;
        }
        if (w >= HTLEFT && w <= HTBOTTOMRIGHT) {
            if (!IsZoomed(h) && !IsIconic(h)) {
                drag_begin(h, 2, (int)(w - HTLEFT) + WMSZ_LEFT);
            }
            return 0;
        }
        if (w == HTMINBUTTON || w == HTMAXBUTTON || w == HTCLOSE || w == HTHELP) {
            sButton = w; /* (acted on when let go over it: WM_NCLBUTTONUP) */
            trace("caption button pressed (no tracking loop)");
            return 0;
        }
        if (w == HTSYSMENU) {
            trace("icon click: no system menu");
            return 0;
        }
        break;
    case WM_NCLBUTTONUP:
        if (sButton != 0) {
            WPARAM b = sButton;
            sButton = 0;
            if (w == b) {
                trace("caption button let go over it: its action");
                if (b == HTMINBUTTON) {
                    PostMessageW(h, WM_SYSCOMMAND, SC_MINIMIZE, 0);
                } else if (b == HTMAXBUTTON) {
                    PostMessageW(h, WM_SYSCOMMAND, IsZoomed(h) ? SC_RESTORE : SC_MAXIMIZE, 0);
                } else if (b == HTCLOSE) {
                    PostMessageW(h, WM_SYSCOMMAND, SC_CLOSE, 0);
                }
            }
            return 0;
        }
        break;
    case WM_MOUSEMOVE:
        if (sDrag) {
            drag_to(h, msg_point(h, l));
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (sDrag) {
            drag_to(h, msg_point(h, l));
            drag_end(h, 0);
            return 0;
        }
        sButton = 0;
        break;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (sDrag && w == VK_ESCAPE) { /* (as Windows' own drag: Escape puts the window back; the game does not get it) */
            drag_end(h, 1);
            return 0;
        }
        break;
    case WM_CAPTURECHANGED:
        if (sDrag && (HWND)l != h) {
            sDrag = 0;
            trace("drag ends (capture lost)");
        }
        break;
    case WM_CANCELMODE:
        if (sDrag) {
            drag_end(h, 0);
        }
        sButton = 0;
        break;
    case WM_SYSCOMMAND:
        switch (w & 0xFFF0) {
        case SC_MOVE:
        case SC_SIZE:
            /* (from elsewhere than the title bar or a border: with the mouse button held, done here; the keyboard's
               move / size of the system menu would be the loop, and is left out) */
            if ((w & 0xF) != 0 && button_held() && !IsZoomed(h) && !IsIconic(h) && !sDrag) {
                if ((w & 0xFFF0) == SC_MOVE) {
                    drag_begin(h, 1, 0);
                } else if ((int)(w & 0xF) >= WMSZ_LEFT && (int)(w & 0xF) <= WMSZ_BOTTOMRIGHT) {
                    drag_begin(h, 2, (int)(w & 0xF));
                }
            } else {
                trace("SC_MOVE / SC_SIZE from the keyboard: left out (it would be the modal loop)");
            }
            return 0;
        case SC_MOUSEMENU:
        case SC_KEYMENU:
            trace("system menu: not opened");
            return 0;
        default:
            break;
        }
        break;
    case WM_NCRBUTTONDOWN:
    case WM_NCRBUTTONUP:
    case WM_CONTEXTMENU: /* (the window has no menu of its own; DefWindowProc would open the system menu) */
    case 0x0313:         /* WM_POPUPSYSTEMMENU: the taskbar button's Shift + right click */
        if (m == WM_CONTEXTMENU || m == 0x0313) {
            trace("system menu: not opened");
        }
        return 0;
    default:
        break;
    }
    return CallWindowProcW(sSdlProc, h, m, w, l);
}

/* Called on the window's thread when the window is made and once a frame (gs_draw.c GsGpu_TitlePoll): subclasses
   the window's procedure, again if SDL has made a new native window. */
void GsWin_Keep(SDL_Window *window) {
    static int off = -1;
    HWND h;

    if (off < 0) {
        off = getenv("BT3_WIN_MODAL") != NULL && atoi(getenv("BT3_WIN_MODAL")) != 0;
        fprintf(stderr, "bt3: window: %s\n", off ? "Windows' own title bar / border / system menu loops (BT3_WIN_MODAL=1)"
                                                 : "title bar drag, resizing and caption buttons without Windows' modal loops; no system menu");
    }
    if (off || window == NULL) {
        return;
    }
    h = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    if (h == NULL || h == sHwnd) {
        return;
    }
    sHwnd = h;
    sDrag = 0;
    sButton = 0;
    sSdlProc = (WNDPROC)GetWindowLongPtrW(h, GWLP_WNDPROC);
    SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)no_modal_proc);
}
#else
#include <SDL3/SDL.h>
void GsWin_Keep(SDL_Window *window) {
    (void)window;
}
#endif
