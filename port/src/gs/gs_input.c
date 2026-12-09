/*
 * Controller input for the windowed PC build: fills the game's pad buffer (the libpad2 layout the game reads in
 * src/sys/pad.c) from the keyboard and from SDL gamepads, through bindings the settings window (ui.cpp) edits and
 * the settings file keeps.
 *
 * Each player has: one key per action (the 16 buttons and the 8 stick directions), one controller button or
 * trigger per pad button, and a controller slot (the n-th connected controller, or none). Defaults:
 *   player 1   first controller; arrows = d-pad, W A S D = left stick, Enter = START, Right Shift = SELECT,
 *              K = cross, L = circle, J = square, I = triangle, U = L1, O = R1, 7 = L2, 9 = R2
 *   player 2   second controller, no keys
 *   controller the usual layout (south = cross, east = circle, west = square, north = triangle, triggers = L2 / R2)
 * The sticks of a controller are passed through, or given a round deadzone first (stick_bytes, below). The pressure
 * bytes of the buffer are left at zero. The game's motor commands go to the player's controller (Port_PadVibrate).
 */
#include <SDL3/SDL.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gs_internal.h"
#include "ui.h"

int gPortOverlayOpen, gPortInputCapture, gPortChatTyping;
int gPortLabTyping; /* (part 200) the Lab panel takes a key (a key binding) or a movie's new name: no key is the game's meanwhile */
int gPortLabPadCapture; /* (part 202) the Lab panel takes a controller button (a macro's trigger): no controller is the game's meanwhile */
extern int Port_Setting(const char *name, int def); /* plat_settings.c */
extern void Port_SettingSave(const char *name, int value), Port_SettingsWrite(void);

/* bits of the two button bytes together (byte 0 low), as include/sys/pad.h has them; 1 = pressed here */
enum { B_SELECT = 0x0001, B_L3 = 0x0002, B_R3 = 0x0004, B_START = 0x0008, B_UP = 0x0010, B_RIGHT = 0x0020, B_DOWN = 0x0040,
       B_LEFT = 0x0080, B_L2 = 0x0100, B_R2 = 0x0200, B_L1 = 0x0400, B_R1 = 0x0800, B_TRIANGLE = 0x1000, B_CIRCLE = 0x2000,
       B_CROSS = 0x4000, B_SQUARE = 0x8000 };

/* The actions in the order the settings window lists them. 16..23: left stick up, down, left, right, then right. */
/* (part idioma102) N_(): the label is a line of the settings window, shown in the chosen language (gs/ui.cpp T(), the
   port catalog's "f1/" lines collected by port/tools/tbo_strings.py) */
#ifndef N_
#define N_(s) s
#endif
static const struct { const char *name, *label; unsigned bit; int key; int pad; } kActions[PORT_ACTIONS] = {
    {"up", N_("D-pad up"), B_UP, SDL_SCANCODE_UP, SDL_GAMEPAD_BUTTON_DPAD_UP},
    {"down", N_("D-pad down"), B_DOWN, SDL_SCANCODE_DOWN, SDL_GAMEPAD_BUTTON_DPAD_DOWN},
    {"left", N_("D-pad left"), B_LEFT, SDL_SCANCODE_LEFT, SDL_GAMEPAD_BUTTON_DPAD_LEFT},
    {"right", N_("D-pad right"), B_RIGHT, SDL_SCANCODE_RIGHT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT},
    {"cross", N_("Cross"), B_CROSS, SDL_SCANCODE_K, SDL_GAMEPAD_BUTTON_SOUTH},
    {"circle", N_("Circle"), B_CIRCLE, SDL_SCANCODE_L, SDL_GAMEPAD_BUTTON_EAST},
    {"square", N_("Square"), B_SQUARE, SDL_SCANCODE_J, SDL_GAMEPAD_BUTTON_WEST},
    {"triangle", N_("Triangle"), B_TRIANGLE, SDL_SCANCODE_I, SDL_GAMEPAD_BUTTON_NORTH},
    {"l1", N_("L1"), B_L1, SDL_SCANCODE_U, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER},
    {"r1", N_("R1"), B_R1, SDL_SCANCODE_O, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER},
    {"l2", N_("L2"), B_L2, SDL_SCANCODE_7, PORT_PAD_LT},
    {"r2", N_("R2"), B_R2, SDL_SCANCODE_9, PORT_PAD_RT},
    {"l3", N_("L3"), B_L3, 0, SDL_GAMEPAD_BUTTON_LEFT_STICK},
    {"r3", N_("R3"), B_R3, 0, SDL_GAMEPAD_BUTTON_RIGHT_STICK},
    {"start", N_("START"), B_START, SDL_SCANCODE_RETURN, SDL_GAMEPAD_BUTTON_START},
    {"select", N_("SELECT"), B_SELECT, SDL_SCANCODE_RSHIFT, SDL_GAMEPAD_BUTTON_BACK},
    {"ls_up", N_("Left stick up"), 0, SDL_SCANCODE_W, -1}, {"ls_down", N_("Left stick down"), 0, SDL_SCANCODE_S, -1},
    {"ls_left", N_("Left stick left"), 0, SDL_SCANCODE_A, -1}, {"ls_right", N_("Left stick right"), 0, SDL_SCANCODE_D, -1},
    {"rs_up", N_("Right stick up"), 0, 0, -1}, {"rs_down", N_("Right stick down"), 0, 0, -1},
    {"rs_left", N_("Right stick left"), 0, 0, -1}, {"rs_right", N_("Right stick right"), 0, 0, -1},
};

/* (part 122) four players: the keyboard is players 1 and 2's only (players 3 / 4: controllers only, the user's
   decision, PADS_3_4.md); each player's controller (padslot_p1..p4: the connected controllers in SDL's order, players
   3 / 4 the third and fourth by default), its buttons, deadzones and vibration as players 1 / 2 have them. */
#define PLAYERS 4
#define KEY_PLAYERS 2
static int sKeys[PLAYERS][PORT_ACTIONS], sPadBtn[PLAYERS][PORT_PAD_BUTTONS], sPadSlot[PLAYERS];
/* Per player: the deadzone of the left and of the right stick (-1 = the game's own, as the pad's bytes always were
   passed; 0..PORT_DEADZONE_MAX = a round one of that many percent, stick_bytes below), and vibration (on, strength
   in percent). */
static int sDeadzone[PLAYERS][2], sVib[PLAYERS][2];
/* What opens and closes the settings window: a key (F1) and a controller button (none), both of the settings
   window's list; and START + SELECT of any controller together, always. */
static int sOverlayKey = SDL_SCANCODE_F1, sOverlayPad = -1;
static int sChatKey = SDL_SCANCODE_TAB; /* opens the online chat's line (setting key_chat; Tab by default) */
static int sComboLatch; /* START + SELECT has opened or closed the window and is still held */
static int sSwallow; /* a controller opened or closed the window: nothing of the controllers reaches the game until those buttons are let go */
static volatile int sKeySwallow; /* the chat's line was sent or put away: nothing of the keyboard reaches the game until no bound key is held
                                    (Enter, which sends it, is START) */
static pthread_once_t sLoadOnce = PTHREAD_ONCE_INIT;

static void defaults(int player) {
    int a;
    for (a = 0; a < PORT_ACTIONS; a++) {
        sKeys[player][a] = player == 0 ? kActions[a].key : 0;
        if (a < PORT_PAD_BUTTONS) {
            sPadBtn[player][a] = kActions[a].pad;
        }
    }
    sPadSlot[player] = player;
    if (player == 1 && getenv("BT3_PAD_SHARED") != NULL) {
        sPadSlot[player] = 0; /* BT3_PAD_SHARED: both players on controller 1 (testing 1P vs 2P with one pad) */
    }
    sDeadzone[player][0] = sDeadzone[player][1] = -1;
    sVib[player][0] = 1;
    sVib[player][1] = 100;
}

static int range(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void load(void) {
    char name[32];
    int p, a;
    for (p = 0; p < PLAYERS; p++) {
        defaults(p);
        for (a = 0; a < PORT_ACTIONS; a++) {
            snprintf(name, sizeof(name), "key_p%d_%s", p + 1, kActions[a].name);
            if (p < KEY_PLAYERS) {
                sKeys[p][a] = Port_Setting(name, sKeys[p][a]);
            }
            if (a < PORT_PAD_BUTTONS) {
                snprintf(name, sizeof(name), "pad_p%d_%s", p + 1, kActions[a].name);
                sPadBtn[p][a] = Port_Setting(name, sPadBtn[p][a]);
            }
        }
        snprintf(name, sizeof(name), "padslot_p%d", p + 1);
        sPadSlot[p] = Port_Setting(name, sPadSlot[p]);
        if (p == 1 && getenv("BT3_PAD_SHARED") != NULL) {
            sPadSlot[p] = 0; /* overrides the saved setting too */
        }
        for (a = 0; a < 2; a++) {
            snprintf(name, sizeof(name), "deadzone_p%d_%s", p + 1, a == 0 ? "ls" : "rs");
            sDeadzone[p][a] = range(Port_Setting(name, -1), -1, PORT_DEADZONE_MAX);
        }
        snprintf(name, sizeof(name), "vibration_p%d", p + 1);
        sVib[p][0] = Port_Setting(name, 1) != 0;
        snprintf(name, sizeof(name), "vibration_p%d_strength", p + 1);
        sVib[p][1] = range(Port_Setting(name, 100), 0, 100);
    }
    sOverlayKey = Port_Setting("key_overlay", SDL_SCANCODE_F1);
    sOverlayPad = Port_Setting("pad_overlay", -1);
    sChatKey = Port_Setting("key_chat", SDL_SCANCODE_TAB);
}

const char *PortInput_ActionLabel(int action) { return kActions[action].label; }
int *PortInput_Keys(int player) { pthread_once(&sLoadOnce, load); return sKeys[player]; }
int *PortInput_PadButtons(int player) { pthread_once(&sLoadOnce, load); return sPadBtn[player]; }
int *PortInput_PadSlot(int player) { pthread_once(&sLoadOnce, load); return &sPadSlot[player]; }
int *PortInput_Deadzone(int player) { pthread_once(&sLoadOnce, load); return sDeadzone[player]; }
int *PortInput_Vibration(int player) { pthread_once(&sLoadOnce, load); return sVib[player]; }
int *PortInput_OverlayKey(void) { pthread_once(&sLoadOnce, load); return &sOverlayKey; }
int *PortInput_OverlayPad(void) { pthread_once(&sLoadOnce, load); return &sOverlayPad; }

/* 1 = this event opens or closes the settings window. */
int PortInput_Hotkey(const SDL_Event *ev) {
    pthread_once(&sLoadOnce, load);
    if (ev->type == SDL_EVENT_GAMEPAD_BUTTON_UP &&
        (ev->gbutton.button == SDL_GAMEPAD_BUTTON_START || ev->gbutton.button == SDL_GAMEPAD_BUTTON_BACK)) {
        sComboLatch = 0;
        return 0;
    }
    if (gPortInputCapture) { /* (a binding is being taken, or the online screen is up) */
        return 0;
    }
    if (ev->type == SDL_EVENT_KEY_DOWN && !ev->key.repeat) {
        if (ev->key.scancode == SDL_SCANCODE_F1 &&
            ((ev->key.mod & SDL_KMOD_ALT) != 0 || ((ev->key.mod & SDL_KMOD_CTRL) != 0 && (ev->key.mod & SDL_KMOD_SHIFT) != 0))) {
            /* (part 178: Ctrl+Shift+F1 is gs/ui.cpp's, Ui_TasEvent; offline it opens another panel, online nothing.
               Alt+F1, its key in part 175, stays a key that opens nothing.) */
            return 0;
        }
        return sOverlayKey > 0 && (int)ev->key.scancode == sOverlayKey;
    }
    if (ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        SDL_Gamepad *g = SDL_GetGamepadFromID(ev->gbutton.which);
        int b = (int)ev->gbutton.button;
        if (sOverlayPad >= 0 && b == sOverlayPad) {
            sSwallow = 1;
            return 1;
        }
        /* START + SELECT counts once per press of the two (sComboLatch, cleared when either is let go). Pressed
           in the same moment, both "down" events come in one round and each already finds the other held:
           without the latch the window opened and closed again at once, and only "hold one, press the other"
           worked. */
        if (g != NULL && (b == SDL_GAMEPAD_BUTTON_START || b == SDL_GAMEPAD_BUTTON_BACK) &&
            SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_START) && SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_BACK)) {
            sSwallow = 1;
            if (sComboLatch) {
                return 0;
            }
            sComboLatch = 1;
            return 1;
        }
    }
    return 0;
}
/* The settings window closed, or its exit question was answered, with a controller button: that press is not the game's. */
void PortInput_Swallow(void) { sSwallow = 2; }
void PortInput_SwallowKeys(void) { sKeySwallow = 1; }

/* Tenkaichi Budokai Online's keypads (src/menu/port_tbo.c): while one takes text (gPortTboTyping), what is typed
   goes to it, a character at a time (PortTbo_TextRead: the character, 8 backspace, 13 enter, 27 escape, 0 none),
   and the keys that type (letters, digits, space, punctuation, enter, backspace, escape) are not the pad's: the
   arrow keys and the controller still move on the keypad. The window's events come in on the renderer's thread
   (PortInput_TboEvent, from Ui_Event), the game reads them on its own. */
int gPortTboTyping;
static char sTboKeys[64];
static unsigned sTboHead, sTboTail;
static SDL_SpinLock sTboLock;

static int typing_key(int sc) {
    return (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_SLASH && sc != SDL_SCANCODE_TAB) ||
           (sc >= SDL_SCANCODE_KP_DIVIDE && sc <= SDL_SCANCODE_KP_PERIOD);
}

static void tbo_push(int c) {
    SDL_LockSpinlock(&sTboLock);
    if (sTboHead - sTboTail < sizeof(sTboKeys)) {
        sTboKeys[sTboHead++ % sizeof(sTboKeys)] = (char)c;
    }
    SDL_UnlockSpinlock(&sTboLock);
}

void PortTbo_TextMode(int on) {
    SDL_LockSpinlock(&sTboLock);
    sTboHead = sTboTail = 0;
    SDL_UnlockSpinlock(&sTboLock);
    if (gPortTboTyping && !on) {
        sKeySwallow = 1; /* (Enter, which ended it, is START: not the game's until it is let go) */
    }
    gPortTboTyping = on != 0;
}

int PortTbo_TextRead(void) {
    int c = 0;
    SDL_LockSpinlock(&sTboLock);
    if (sTboTail != sTboHead) {
        c = (unsigned char)sTboKeys[sTboTail++ % sizeof(sTboKeys)];
    }
    SDL_UnlockSpinlock(&sTboLock);
    return c;
}

/* "Copy Code" (the room's code, to give the rival): the game's thread hands the text over, the window's thread
   puts it on the clipboard (PortInput_TboClipboard, from the overlay's frame: SDL wants the clipboard there). */
static char sTboCopy[64];
static int sTboCopyDue;
static int sTboPasteDue; /* the keypad's PASTE: 1 the clipboard's code (Join), 2 its plain characters (Join
                            by Address), typed on the window's thread */

void PortTbo_Copy(const char *text) {
    SDL_LockSpinlock(&sTboLock);
    SDL_strlcpy(sTboCopy, text != NULL ? text : "", sizeof(sTboCopy));
    sTboCopyDue = sTboCopy[0] != '\0';
    SDL_UnlockSpinlock(&sTboLock);
}

void PortTbo_Paste(void) {
    SDL_LockSpinlock(&sTboLock);
    sTboPasteDue = 1;
    SDL_UnlockSpinlock(&sTboLock);
}

void PortTbo_PasteText(void) {
    SDL_LockSpinlock(&sTboLock);
    sTboPasteDue = 2;
    SDL_UnlockSpinlock(&sTboLock);
}

/* An address in a copied text: its last word ("192.168.1.20:7000" of "My address: 192.168.1.20:7000"), typed as if
   by hand; the page keeps the characters an address can have. */
static void tbo_paste_text(const char *clip) {
    const unsigned char *p = (const unsigned char *)clip, *from = p;
    int n = 0;

    for (; p != NULL && *p; p++) {
        if (*p == ' ' && p[1] != '\0' && p[1] != ' ') {
            from = p + 1; /* (the last word is the address) */
        }
    }
    for (p = from; p != NULL && *p && *p != ' ' && *p != '\n' && *p != '\r' && n < 48; p++) {
        if (*p > 32 && *p < 127) {
            tbo_push(*p);
            n++;
        }
    }
}

/* The room code in a copied text: the last run of exactly six letters and digits ("Room code: MFT8FD"); without
   one, every letter and digit of it. Typed as if by hand. */
static void tbo_paste_code(const char *clip) {
    const unsigned char *p = (const unsigned char *)clip, *code = NULL;
    int run = 0, n = 0;

    for (; p != NULL && *p; p++) {
        int alnum = (*p >= '0' && *p <= '9') || (*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z');
        run = alnum ? run + 1 : 0;
        if (run == 6 && !((p[1] >= '0' && p[1] <= '9') || (p[1] >= 'A' && p[1] <= 'Z') || (p[1] >= 'a' && p[1] <= 'z'))) {
            code = p - 5;
        }
    }
    if (code != NULL) {
        for (n = 0; n < 6; n++) {
            tbo_push(code[n]);
        }
        return;
    }
    for (p = (const unsigned char *)clip; p != NULL && *p && n < 48; p++) {
        if ((*p >= '0' && *p <= '9') || (*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) {
            tbo_push(*p);
            n++;
        }
    }
}

void PortInput_TboClipboard(void) {
    char text[sizeof(sTboCopy)];
    int due, paste;
    SDL_LockSpinlock(&sTboLock);
    due = sTboCopyDue;
    sTboCopyDue = 0;
    paste = sTboPasteDue;
    sTboPasteDue = 0;
    memcpy(text, sTboCopy, sizeof(text));
    SDL_UnlockSpinlock(&sTboLock);
    if (due) {
        SDL_SetClipboardText(text);
    }
    if (paste) {
        char *clip = SDL_GetClipboardText();
        if (paste == 2) {
            tbo_paste_text(clip);
        } else {
            tbo_paste_code(clip);
        }
        SDL_free(clip);
    }
}

/* 1: the event was the keypad's. Only plain characters (32..126) are typed: a name or a room code. */
int PortInput_TboEvent(const SDL_Event *ev) {
    if (!gPortTboTyping) {
        return 0;
    }
    if (ev->type == SDL_EVENT_TEXT_INPUT) {
        const unsigned char *p = (const unsigned char *)ev->text.text;
        for (; p != NULL && *p; p++) {
            if (*p >= 32 && *p < 127) {
                tbo_push(*p);
            }
        }
        return 1;
    }
    if (ev->type == SDL_EVENT_KEY_DOWN) {
        SDL_Scancode sc = ev->key.scancode;
        if (sc == SDL_SCANCODE_V && (ev->key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) && !ev->key.repeat) {
            /* Ctrl+V (Cmd+V): the clipboard's text, as if typed (a room code copied from a message); only its
               plain characters, and no more than the keypad can hold */
            char *clip = SDL_GetClipboardText();
            const unsigned char *p = (const unsigned char *)clip;
            int n = 0;
            for (; p != NULL && *p && n < 48; p++) {
                if (*p >= 32 && *p < 127) {
                    tbo_push(*p);
                    n++;
                }
            }
            SDL_free(clip);
            return 1;
        }
        if (sc == SDL_SCANCODE_BACKSPACE) {
            tbo_push(8);
        } else if ((sc == SDL_SCANCODE_RETURN || sc == SDL_SCANCODE_KP_ENTER) && !ev->key.repeat) {
            tbo_push(13);
        } else if (sc == SDL_SCANCODE_ESCAPE && !ev->key.repeat) {
            tbo_push(27);
        }
        return typing_key(sc);
    }
    return ev->type == SDL_EVENT_KEY_UP && typing_key(ev->key.scancode);
}
int *PortInput_ChatKey(void) { pthread_once(&sLoadOnce, load); return &sChatKey; }
void PortInput_ResetDefaults(int player) { pthread_once(&sLoadOnce, load); defaults(player); }

void PortInput_Save(void) {
    char name[32];
    int p, a;
    for (p = 0; p < PLAYERS; p++) {
        for (a = 0; a < PORT_ACTIONS; a++) {
            snprintf(name, sizeof(name), "key_p%d_%s", p + 1, kActions[a].name);
            if (p < KEY_PLAYERS) {
                Port_SettingSave(name, sKeys[p][a]);
            }
            if (a < PORT_PAD_BUTTONS) {
                snprintf(name, sizeof(name), "pad_p%d_%s", p + 1, kActions[a].name);
                Port_SettingSave(name, sPadBtn[p][a]);
            }
        }
        snprintf(name, sizeof(name), "padslot_p%d", p + 1);
        Port_SettingSave(name, sPadSlot[p]);
        for (a = 0; a < 2; a++) {
            snprintf(name, sizeof(name), "deadzone_p%d_%s", p + 1, a == 0 ? "ls" : "rs");
            Port_SettingSave(name, sDeadzone[p][a]);
        }
        snprintf(name, sizeof(name), "vibration_p%d", p + 1);
        Port_SettingSave(name, sVib[p][0]);
        snprintf(name, sizeof(name), "vibration_p%d_strength", p + 1);
        Port_SettingSave(name, sVib[p][1]);
    }
    Port_SettingSave("key_overlay", sOverlayKey);
    Port_SettingSave("pad_overlay", sOverlayPad);
    Port_SettingSave("key_chat", sChatKey);
    Port_SettingsWrite();
}

/* Testing without a controller or a person. BT3_STICK_TEST="lx,ly,rx,ry[,lt,rt]" (the sticks -32768..32767, + =
   right / down; the triggers 0..32767) and BT3_RUMBLE_LOG=1 each attach a controller made by SDL itself ("virtual"),
   which becomes controller 1 and the only one (the real ones are left out): its sticks are held at those values,
   and what SDL hands its motors is printed (BT3_RUMBLE_SLOW=ms: it keeps the caller waiting that long). The rest of
   the program does not know it from a real one. */
static bool SDLCALL test_pad_rumble(void *userdata, Uint16 low, Uint16 high) {
    const char *slow = getenv("BT3_RUMBLE_SLOW"); /* ms the controller keeps the caller waiting (a slow one) */
    (void)userdata;
    fprintf(stderr, "rumble: the test controller's motors: low %u, high %u\n", low, high);
    if (slow != NULL) {
        SDL_Delay((Uint32)atoi(slow));
    }
    return true;
}

static SDL_Joystick *sTestPad;

/* (Said again after the program has opened the controller: an axis SDL has not seen move reads as resting.) */
static void test_pad_axes(void) {
    const char *t = getenv("BT3_STICK_TEST");
    int v[6] = {0, 0, 0, 0, 0, 0}, i, pass;

    if (sTestPad == NULL) {
        return;
    }
    if (t != NULL) {
        sscanf(t, "%d,%d,%d,%d,%d,%d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]);
    }
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < 6; i++) { /* (a trigger is an axis whose rest is its lowest value) */
            int x = range(i < 4 ? v[i] : v[i] * 2 - 32768, -32768, 32767);
            SDL_SetJoystickVirtualAxis(sTestPad, i, (Sint16)(pass == 0 ? x ^ 1 : x));
        }
        SDL_UpdateJoysticks();
    }
}

static void test_pad(void) {
    SDL_VirtualJoystickDesc desc;
    SDL_JoystickID id;

    if (getenv("BT3_STICK_TEST") == NULL && getenv("BT3_RUMBLE_LOG") == NULL) {
        return;
    }
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.name = "Test controller";
    desc.Rumble = test_pad_rumble;
    id = SDL_AttachVirtualJoystick(&desc);
    sTestPad = id != 0 ? SDL_OpenJoystick(id) : NULL;
    if (sTestPad == NULL) {
        fprintf(stderr, "bt3: no test controller: %s\n", SDL_GetError());
    }
}

/* (part 122, testing) BT3_VPADS=<n> (1..4): n controllers made by SDL itself ("Test controller 1".."n", in that order
   the first n of the list: players 1..n by default), the real ones left out. BT3_VPAD="frame:pad:button,..." presses
   a button of test controller pad (1..n) for 4 frames from that frame (the game's frames: player 1's pad reads; buttons: cross
   circle square triangle start select up down left right l1 r1); BT3_VPAD_HOLD="frame:pad:button:frames,..." the same
   held that many frames; BT3_VPAD_UNPLUG="frame:pad,..." pulls test controller pad out then (hot-unplug);
   (part 281) BT3_VPAD_REPLUG="frame:pad,..." plugs it in again. Every press is printed ("vpad: ..."); BT3_TRACE_PADS=1
   prints each change of what a player's controller gives the game ("pads: ..."). The rest of the program does not
   know them from real ones. */
#define VPADS_MAX 4
static SDL_Joystick *sVpad[VPADS_MAX];
static SDL_JoystickID sVpadId[VPADS_MAX];
static int sVpadCount;

static void vpads_attach(void) {
    const char *n = getenv("BT3_VPADS");
    int i;

    for (i = 0; n != NULL && i < atoi(n) && i < VPADS_MAX; i++) {
        SDL_VirtualJoystickDesc desc;
        char name[32];
        snprintf(name, sizeof(name), "Test controller %d", i + 1);
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.name = SDL_strdup(name);
        sVpadId[i] = SDL_AttachVirtualJoystick(&desc);
        sVpad[i] = sVpadId[i] != 0 ? SDL_OpenJoystick(sVpadId[i]) : NULL;
        if (sVpad[i] == NULL) {
            fprintf(stderr, "bt3: no test controller %d: %s\n", i + 1, SDL_GetError());
            break;
        }
        sVpadCount = i + 1;
    }
    if (sVpadCount > 0) {
        fprintf(stderr, "vpad: %d test controllers attached\n", sVpadCount);
    }
}

static int vpad_button(const char *s) {
    static const struct { const char *name; int b; } k[] = {
        {"cross", SDL_GAMEPAD_BUTTON_SOUTH}, {"circle", SDL_GAMEPAD_BUTTON_EAST}, {"square", SDL_GAMEPAD_BUTTON_WEST},
        {"triangle", SDL_GAMEPAD_BUTTON_NORTH}, {"start", SDL_GAMEPAD_BUTTON_START}, {"select", SDL_GAMEPAD_BUTTON_BACK},
        {"up", SDL_GAMEPAD_BUTTON_DPAD_UP}, {"down", SDL_GAMEPAD_BUTTON_DPAD_DOWN}, {"left", SDL_GAMEPAD_BUTTON_DPAD_LEFT},
        {"right", SDL_GAMEPAD_BUTTON_DPAD_RIGHT}, {"l1", SDL_GAMEPAD_BUTTON_LEFT_SHOULDER}, {"r1", SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER},
    };
    size_t i;
    for (i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        if (strcmp(s, k[i].name) == 0) {
            return k[i].b;
        }
    }
    return -1;
}

/* Once a frame (player 1's read): the test controllers' scripted buttons and unplugging. */
static void vpad_script(void) {
    static struct { unsigned frame, len; int pad, button; } ev[512];
    static int count = -1, down[VPADS_MAX][SDL_GAMEPAD_BUTTON_COUNT];
    static unsigned reads;
    int i, b, now[VPADS_MAX][SDL_GAMEPAD_BUTTON_COUNT];
    const char *u;

    if (sVpadCount == 0) {
        return;
    }
    if (count < 0) {
        int pass;
        count = 0;
        for (pass = 0; pass < 2; pass++) {
            const char *p = pass == 0 ? getenv("BT3_VPAD") : getenv("BT3_VPAD_HOLD"); /* (getenv caches per place: gs_internal.h) */
            while (p != NULL && *p != 0 && count < 512) { /* frame:pad:button[:frames] (no scanf scansets: msvcrt) */
                char name[16];
                unsigned frame, len = 4;
                int pad, k = 0;
                const char *e = p;
                for (frame = 0; *e >= '0' && *e <= '9'; e++) {
                    frame = frame * 10 + (unsigned)(*e - '0');
                }
                if (*e != ':') {
                    break;
                }
                for (pad = 0, e++; *e >= '0' && *e <= '9'; e++) {
                    pad = pad * 10 + (*e - '0');
                }
                if (*e != ':') {
                    break;
                }
                for (p = e + 1; *p != 0 && *p != ':' && *p != ',' && k < 15; p++) {
                    name[k++] = *p;
                }
                name[k] = 0;
                if (pass == 1 && *p == ':') {
                    for (len = 0, p++; *p >= '0' && *p <= '9'; p++) {
                        len = len * 10 + (unsigned)(*p - '0');
                    }
                }
                if (pad >= 1 && pad <= VPADS_MAX && vpad_button(name) >= 0) {
                    ev[count].frame = frame;
                    ev[count].len = len;
                    ev[count].pad = pad - 1;
                    ev[count++].button = vpad_button(name);
                }
                while (*p != 0 && *p != ',') {
                    p++;
                }
                if (*p == ',') { p++; }
            }
        }
        fprintf(stderr, "vpad: %d scripted presses\n", count);
    }
    reads++; /* (the frame: player 1's pad reads, one a game frame) */
    memset(now, 0, sizeof(now));
    for (i = 0; i < count; i++) {
        if (reads >= ev[i].frame && reads < ev[i].frame + ev[i].len) {
            now[ev[i].pad][ev[i].button] = 1;
        }
    }
    for (i = 0; i < sVpadCount; i++) {
        for (b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++) {
            if (sVpad[i] != NULL && now[i][b] != down[i][b]) {
                SDL_SetJoystickVirtualButton(sVpad[i], b, now[i][b] != 0);
                if (now[i][b]) {
                    fprintf(stderr, "vpad: frame %u, test controller %d presses button %d\n", reads, i + 1, b);
                }
                down[i][b] = now[i][b];
            }
        }
    }
    for (u = getenv("BT3_VPAD_UNPLUG"); u != NULL && *u != 0;) {
        unsigned frame;
        int pad, used = 0;
        if (sscanf(u, "%u:%d%n", &frame, &pad, &used) != 2) {
            break;
        }
        if (frame == reads && pad >= 1 && pad <= sVpadCount && sVpad[pad - 1] != NULL) {
            SDL_CloseJoystick(sVpad[pad - 1]);
            sVpad[pad - 1] = NULL;
            SDL_DetachVirtualJoystick(sVpadId[pad - 1]);
            fprintf(stderr, "vpad: frame %u, test controller %d unplugged\n", reads, pad);
        }
        u += used;
        if (*u == ',') { u++; }
    }
    /* (part 281) BT3_VPAD_REPLUG="frame:pad,...": test controller pad (unplugged before) is plugged in again then: a
       new controller for SDL (a new id), the same name, as a real one that is pulled out and put back */
    for (u = getenv("BT3_VPAD_REPLUG"); u != NULL && *u != 0;) {
        unsigned frame;
        int pad, used = 0;
        if (sscanf(u, "%u:%d%n", &frame, &pad, &used) != 2) {
            break;
        }
        if (frame == reads && pad >= 1 && pad <= sVpadCount && sVpad[pad - 1] == NULL) {
            SDL_VirtualJoystickDesc desc;
            char name[32];
            snprintf(name, sizeof(name), "Test controller %d", pad);
            SDL_INIT_INTERFACE(&desc);
            desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
            desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
            desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
            desc.name = SDL_strdup(name);
            sVpadId[pad - 1] = SDL_AttachVirtualJoystick(&desc);
            sVpad[pad - 1] = sVpadId[pad - 1] != 0 ? SDL_OpenJoystick(sVpadId[pad - 1]) : NULL;
            memset(down[pad - 1], 0, sizeof(down[pad - 1])); /* (a new controller: nothing held) */
            fprintf(stderr, "vpad: frame %u, test controller %d plugged in again (id %u)\n", reads, pad, (unsigned)sVpadId[pad - 1]);
        }
        u += used;
        if (*u == ',') { u++; }
    }
    SDL_UpdateJoysticks();
}

/* The connected controllers, in SDL's order (the order the settings window lists them in), kept open. */
#define MAX_PADS 8
static struct { SDL_JoystickID id; SDL_Gamepad *pad; } sOpen[MAX_PADS];
static SDL_JoystickID sIds[MAX_PADS];
static int sIdCount, sInit;
static SDL_JoystickID sSticky[PLAYERS];                 /* (part 122) the controller each player holds: pad_of */
static int sStickySlot[PLAYERS] = {-2, -2, -2, -2};    /* ... got for this F1 choice (another choice: again from the list) */
static SDL_GUID sStickyGuid[PLAYERS];                   /* (part 281) ... the kind of controller it was (to know it when it comes back) */
static int sReadSocket, sTraceSocket = -1;              /* (part 281, BT3_TRACE_PADS) the port being read when the list is looked at */
static volatile int sPadsChanged;                       /* (part 281) SDL said a controller came or went: the list is looked at in the next read */

/* (part 281) On the thread that takes the window's events (the render thread's, or the game's without it): only a mark. */
static bool SDLCALL pads_watch(void *unused, SDL_Event *ev) {
    (void)unused;
    if (ev->type == SDL_EVENT_GAMEPAD_ADDED || ev->type == SDL_EVENT_GAMEPAD_REMOVED) {
        __atomic_store_n(&sPadsChanged, 1, __ATOMIC_RELEASE);
    }
    return true;
}

static void pads_refresh(void) {
    static unsigned calls;
    SDL_JoystickID *ids;
    int n = 0, i, k;

    if (!sInit) {
        if (getenv("BT3_VPADS") != NULL && getenv("BT3_VPADS_NOHINT") == NULL) { /* (testing: the test controllers are read in a window nobody has focused; part 241, BT3_VPADS_NOHINT=1: not, as a real player's) */
            SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        }
        SDL_InitSubSystem(SDL_INIT_GAMEPAD);
        SDL_AddEventWatch(pads_watch, NULL);
        sInit = 1;
        test_pad();
        vpads_attach();
    } else {
        /* look for plugged and unplugged controllers about once a second, and (part 281) at once when SDL says one came
           or went */
        int due = calls++ % 120 == 0;
        if (!__atomic_exchange_n(&sPadsChanged, 0, __ATOMIC_ACQ_REL) && !due) {
            return;
        }
    }
    ids = SDL_GetGamepads(&n);
    if (getenv("BT3_TRACE_PADS") != NULL && sReadSocket != sTraceSocket) { /* (part 281, testing) whose read looks */
        fprintf(stderr, "pads: the controllers are looked for in player %d's read\n", sReadSocket + 1);
        sTraceSocket = sReadSocket;
    }
    {   /* (part 122) the list as SDL orders it, said on stderr when it changes: which controller is which player */
        static SDL_JoystickID said[MAX_PADS];
        static int saidCount = -1;
        int changed = 0;
        sIdCount = 0;
        for (i = 0; ids != NULL && i < n && sIdCount < MAX_PADS; i++) {
            if ((sTestPad != NULL || sVpadCount > 0) && !SDL_IsJoystickVirtual(ids[i])) {
                continue; /* (a test is never felt on a real controller) */
            }
            changed |= sIdCount >= saidCount || said[sIdCount] != ids[i];
            said[sIdCount] = ids[i];
            sIds[sIdCount++] = ids[i];
        }
        if (changed || sIdCount != saidCount) {
            int p;
            saidCount = sIdCount;
            fprintf(stderr, "bt3: controllers: %d connected\n", sIdCount);
            for (i = 0; i < sIdCount; i++) {
                const char *nm = SDL_GetGamepadNameForID(sIds[i]);
                fprintf(stderr, "bt3:   controller %d: %s ->", i + 1, nm != NULL ? nm : "?");
                for (p = 0; p < PLAYERS; p++) { /* (the controller a player holds, else its place in the list: pad_of) */
                    if (sStickySlot[p] == sPadSlot[p] && sSticky[p] != 0 ? sSticky[p] == sIds[i] : sPadSlot[p] == i) {
                        fprintf(stderr, " player %d", p + 1);
                    }
                }
                fprintf(stderr, "\n");
            }
        }
    }
    SDL_free(ids);
    for (k = 0; k < MAX_PADS; k++) { /* close the ones that are gone */
        for (i = 0; i < sIdCount && sIds[i] != sOpen[k].id; i++) {
        }
        if (sOpen[k].pad != NULL && i == sIdCount) {
            const char *nm = SDL_GetGamepadName(sOpen[k].pad);
            fprintf(stderr, "bt3: gamepad disconnected: %s (id %u)\n", nm != NULL ? nm : "?", (unsigned)sOpen[k].id); /* (part 281) */
            SDL_CloseGamepad(sOpen[k].pad);
            sOpen[k].pad = NULL;
        }
    }
    for (i = 0; i < sIdCount; i++) { /* open the new ones */
        for (k = 0; k < MAX_PADS && !(sOpen[k].pad != NULL && sOpen[k].id == sIds[i]); k++) {
        }
        if (k == MAX_PADS) {
            for (k = 0; k < MAX_PADS && sOpen[k].pad != NULL; k++) {
            }
            if (k < MAX_PADS) {
                const char *nm = SDL_GetGamepadNameForID(sIds[i]);
                sOpen[k].id = sIds[i];
                sOpen[k].pad = SDL_OpenGamepad(sIds[i]);
                fprintf(stderr, "bt3: gamepad connected: %s (id %u)%s\n", nm != NULL ? nm : "?", (unsigned)sIds[i],
                        sOpen[k].pad != NULL ? "" : ", could not be opened"); /* (part 281) */
            }
        }
    }
    if (calls < 400) {
        test_pad_axes();
    }
}

/* (part 122) A player keeps the controller it got (by SDL's id of it, not its place in the list): pulling one controller
   out no longer moves the controllers after it to other players (four players: controller 3 out, player 3 had got
   controller 4). The player whose controller is gone has none until one comes that no other player has (a controller
   plugged in again: a new id, it goes to that player). Choosing a controller in F1 starts again from the list's place.
   (part 281) Players set to the same controller in F1 (padslot: players 1 and 2 both on controller 1, the owner's
   settings; BT3_PAD_SHARED) share it: the one who got it back first no longer keeps it from the other. Before, the
   controller plugged in again went to player 2, whose read looked at the list, and player 1 had none until the game
   was started again. And a player waiting for its controller takes one of the same kind first (SDL's GUID: maker,
   model, connection), leaving one of another waiting player's kind to that player. */
static int id_connected(SDL_JoystickID id) {
    int i;
    for (i = 0; i < sIdCount; i++) {
        if (sIds[i] == id) {
            return 1;
        }
    }
    return 0;
}

static int id_held_by_other(SDL_JoystickID id, int player) {
    int p;
    for (p = 0; p < PLAYERS; p++) {
        if (p != player && sPadSlot[p] != sPadSlot[player] && sStickySlot[p] == sPadSlot[p] && sSticky[p] == id && id_connected(id)) {
            return 1;
        }
    }
    return 0;
}

static int same_guid(SDL_GUID a, SDL_GUID b) { return memcmp(a.data, b.data, sizeof(a.data)) == 0; }

/* (part 281) Another player of another controller choice waits for its controller, which was of this one's kind
   (and this player's was not): the controller is left to that one. */
static int id_wanted_by_other(SDL_JoystickID id, int player) {
    SDL_GUID g = SDL_GetGamepadGUIDForID(id);
    int p;
    for (p = 0; p < PLAYERS; p++) {
        if (p != player && sPadSlot[p] >= 0 && sPadSlot[p] != sPadSlot[player] && sStickySlot[p] == sPadSlot[p] && sSticky[p] != 0 &&
            !id_connected(sSticky[p]) && same_guid(sStickyGuid[p], g) && !same_guid(sStickyGuid[player], g)) {
            return 1;
        }
    }
    return 0;
}

/* (part 281) "player N: controller X" / "player N: no controller" in the log whenever what a player plays with changes */
static void say_player_pad(int player, SDL_JoystickID id) {
    static SDL_JoystickID said[PLAYERS];
    if (said[player] != id) {
        const char *nm = id != 0 ? SDL_GetGamepadNameForID(id) : NULL;
        said[player] = id;
        if (id != 0) {
            fprintf(stderr, "bt3: gamepad: player %d plays with %s (id %u)\n", player + 1, nm != NULL ? nm : "?", (unsigned)id);
        } else {
            fprintf(stderr, "bt3: gamepad: player %d has no controller\n", player + 1);
        }
    }
}

static SDL_Gamepad *pad_of(int player) {
    int slot = sPadSlot[player], k, i;
    SDL_JoystickID id = 0;

    if (slot < 0) {
        say_player_pad(player, 0);
        return NULL;
    }
    if (sStickySlot[player] == slot && sSticky[player] != 0) {
        if (id_connected(sSticky[player])) {
            id = sSticky[player];
        } else { /* (its controller is gone: the first one no other player has, one of its kind first, or none) */
            int pass;
            for (pass = 0; pass < 2 && id == 0; pass++) {
                for (i = 0; i < sIdCount && id == 0; i++) {
                    if (!id_held_by_other(sIds[i], player) &&
                        (pass == 0 ? same_guid(SDL_GetGamepadGUIDForID(sIds[i]), sStickyGuid[player]) : !id_wanted_by_other(sIds[i], player))) {
                        id = sIds[i];
                    }
                }
            }
        }
    } else if (slot < sIdCount) {
        id = sIds[slot];
    }
    say_player_pad(player, id);
    if (id == 0) {
        return NULL;
    }
    if (sSticky[player] != id) {
        sStickyGuid[player] = SDL_GetGamepadGUIDForID(id);
    }
    sSticky[player] = id;
    sStickySlot[player] = slot;
    for (k = 0; k < MAX_PADS; k++) {
        if (sOpen[k].pad != NULL && sOpen[k].id == id) {
            return sOpen[k].pad;
        }
    }
    return NULL;
}

/* BT3_PAD="frame:button,frame:button,...": scripted presses for player 1, each held for 4 frames from that frame
   (frame = the renderer's frame counter). Buttons: start select up down left right cross circle square triangle
   l1 r1 l2 r2. For tests without a person at the keyboard. */
static unsigned script_buttons(void) {
    static const struct { const char *name; unsigned bit; } names[] = {
        {"start", B_START}, {"select", B_SELECT}, {"up", B_UP}, {"down", B_DOWN}, {"left", B_LEFT}, {"right", B_RIGHT},
        {"cross", B_CROSS}, {"circle", B_CIRCLE}, {"square", B_SQUARE}, {"triangle", B_TRIANGLE}, {"l1", B_L1}, {"r1", B_R1},
        {"l2", B_L2}, {"r2", B_R2},
    };
    static struct { unsigned frame, bit; } ev[256];
    static int count = -1;
    unsigned btn = 0;
    int i;

    if (count < 0) {
        const char *p = getenv("BT3_PAD");
        count = 0;
        while (p != NULL && *p != 0 && count < 256) {
            char name[16];
            unsigned frame;
            int used = 0;
            size_t k;
            if (sscanf(p, "%u:%15[a-z0-9]%n", &frame, name, &used) != 2) {
                break;
            }
            for (k = 0; k < sizeof(names) / sizeof(names[0]); k++) {
                if (strcmp(name, names[k].name) == 0) {
                    ev[count].frame = frame;
                    ev[count++].bit = names[k].bit;
                }
            }
            p += used;
            if (*p == ',') { p++; }
        }
    }
    for (i = 0; i < count; i++) {
        if (gGsFrame >= ev[i].frame && gGsFrame < ev[i].frame + 4) {
            btn |= ev[i].bit;
        }
    }
    return btn;
}

/* Fills `data` (18 bytes) for controller port `socket`. Returns 0 when there is no window (the caller keeps the
   idle pad). */
/* "Clashes: Square counts as a direction" (setting clash_square, off by default; BT3_CLASH_SQUARE=1).
 *
 * In a clash (two beams or two rushes meeting) the game counts one thing: the frames in which a direction is newly
 * pressed (input 51 = BTLC_DIR_P; BtlAct_ClashStruggleHandler and BtlAct_ClashBlowsHandler). Turning the stick is
 * the usual way to make them, four a turn; tapping directions makes them as well. With the setting on, while this
 * player's fighter is in a clash action, Square is taken off the pad and each press of it holds the stick in the
 * next of up, right, down, left for as long as it is held: one press, one newly pressed direction, as a tap of
 * the d-pad gives. The stick and the d-pad go on working beside it.
 *
 * A press can be made to count for more than one (setting clash_square_x, in quarters: 4, 6, 7, 8 or 9 for 1, 1.5,
 * 1.75, 2 or 2.25; 2.25 unless set; BT3_CLASH_SQUARE_X): the d-pad has four buttons to tap in turn and the stick four
 * directions a turn, Square is one button. What a press is worth beyond one is kept as credit, and whenever a
 * whole point of it is owed the stick is put in the next direction for one frame without a press: four presses at
 * 1.75 give 2, 2, 2, 1. Still at most one newly pressed direction a frame, the game's own limit, and credit does
 * not pile up beyond two points or outlast the clash.
 *
 * This is done to the pad's own bytes, before they reach the game or the other player of an online match: the
 * game sees an ordinary pad, so the two copies of an online match compute the same fight whoever has it on. */
static int sClashSquare = -1;

extern int Port_SettingsTrainingForced(void); /* plat_settings.c (part entren15) */

int Port_ClashSquare(void) {
    if (Port_SettingsTrainingForced()) {
        return 0; /* (part entren15: a training technique plays with the clips' settings: off) */
    }
    if (sClashSquare < 0) {
        sClashSquare = getenv("BT3_CLASH_SQUARE") != NULL ? atoi(getenv("BT3_CLASH_SQUARE")) != 0 : Port_Setting("clash_square", 0) != 0;
    }
    return sClashSquare;
}

/* What a press of Square is worth in a clash, in quarters of a point (4, 6, 7, 8 or 9). */
static int sClashSquareX = -1;

int Port_ClashSquareX(void) {
    if (Port_SettingsTrainingForced()) {
        return 9; /* (part entren15: the clips' value, the default) */
    }
    if (sClashSquareX < 0) {
        int x = getenv("BT3_CLASH_SQUARE_X") != NULL ? atoi(getenv("BT3_CLASH_SQUARE_X")) : Port_Setting("clash_square_x", 9);
        sClashSquareX = x == 4 || x == 6 || x == 7 || x == 8 || x == 9 ? x : 9;
    }
    return sClashSquareX;
}

void Port_ClashSquareXSet(int quarters) {
    sClashSquareX = quarters == 4 || quarters == 6 || quarters == 7 || quarters == 8 || quarters == 9 ? quarters : 9;
    Port_SettingSave("clash_square_x", sClashSquareX);
    Port_SettingsWrite(); /* (in the file at once: the value was lost at the end unless another setting was written after it) */
}

void Port_ClashSquareSet(int on) {
    sClashSquare = on != 0;
    Port_SettingSave("clash_square", sClashSquare);
    Port_SettingsWrite();
}

static void clash_square(int socket, unsigned *btn, unsigned char *lx, unsigned char *ly) {
    extern void *BtlChar_FindByObjId(int objId); /* the game: the fighter of a side, NULL outside a fight */
    extern int BtlAct_GetCurrent(void *chr);     /* its action */
    extern int Port_NetActive(void), Port_NetMe(void);
    static int dir[PLAYERS], was[PLAYERS], credit[PLAYERS]; /* (credit: quarters of a point owed beyond the press's own) */
    int side = Port_NetActive() ? Port_NetMe() : socket, in = 0, down = (*btn & B_SQUARE) != 0, extra = 0;
    void *chr;

    if (!Port_ClashSquare()) {
        return;
    }
    if (getenv("BT3_CLASH_TEST") != NULL) {
        in = 1; /* testing: as if in a clash all the time */
    } else if ((chr = BtlChar_FindByObjId(side)) != NULL) {
        int action = BtlAct_GetCurrent(chr);
        in = (action >= 0x130 && action <= 0x132) || action == 0xFA || action == 0xFB || action == 0xFC;
    }
    if (!in) {
        was[socket] = down; /* (a Square held into the clash is not a press in it) */
        credit[socket] = 0;
        return;
    }
    if (down && !was[socket]) {
        dir[socket] = (dir[socket] + 1) & 3;
        credit[socket] += Port_ClashSquareX() - 4;
        if (credit[socket] > 8) {
            credit[socket] = 8;
        }
    } else if (credit[socket] >= 4) { /* a whole point is owed: the next direction for this frame, without a press */
        dir[socket] = (dir[socket] + 1) & 3;
        credit[socket] -= 4;
        extra = 1;
    }
    was[socket] = down;
    *btn &= ~(unsigned)B_SQUARE;
    if (down || extra) {
        switch (dir[socket]) {
        case 0: *ly = 0x00; break; /* up */
        case 1: *lx = 0xFF; break; /* right */
        case 2: *ly = 0xFF; break; /* down */
        default: *lx = 0x00; break; /* left */
        }
    }
}

/* BT3_CLASH_LOG=1: one line for every point a clash counts from a newly pressed direction (the stick, the d-pad, or
   Square with the option above), and the total as a beam clash ends. Called from the game's clash handlers. */
void Port_ClashLog(int player, const char *what, int fromInput, int total, int frame) {
    static int on = -1;

    if (on < 0) {
        on = getenv("BT3_CLASH_LOG") != NULL;
    }
    if (!on) {
        return;
    }
    if (fromInput) {
        fprintf(stderr, "clash: player %d, %s, frame %d: +1 from input, total %d%s\n", player + 1, what, frame, total,
                Port_ClashSquare() ? " (Square option on)" : "");
    } else {
        fprintf(stderr, "clash: player %d, %s ended after %d frames with %d points\n", player + 1, what, frame, total);
    }
}

/* The sticks.
 *
 * The game (src/sys/pad.c, Pad_Update) takes each axis as a byte, 0..255 with the rest between 127 and 128, and
 * gives every axis by itself a deadzone of PAD_STICK_DEADZONE = 50 of the 127.5 (39%): value = (|byte - 127.5| -
 * 50) / 77.5, zero below. The pair is then brought inside the unit circle, and the stick counts as a direction
 * (the menus, dashes, the clash counter) when the larger of the two values is beyond 0.5: 69.6% of the way on an
 * axis. Its zone of rest is therefore a square, and a diagonal starts late.
 *
 * Deadzone -1 ("Original") passes the controller's bytes as they are: that. A deadzone d of 0..PORT_DEADZONE_MAX
 * percent is a round one instead: with m the stick's distance from the centre (0..1, the corners of a square gate
 * cut to 1), nothing below d, and from there
 *     out = (m - d) / (1 - d)        in the stick's own direction
 * which is zero at the edge of the zone and 1 at full tilt. The bytes are then the ones the game's own formula
 * turns back into `out` (0x80 for zero, else 127.5 +- (50 + |out| * 77.5), to the nearest of the 78 steps a side),
 * so the game is left as it is and its direction test, 0.5 of `out`, falls at d + (1 - d) / 2 of the way: half way
 * between the zone's edge and full tilt, in every direction. It is done to the pad's bytes, before they reach the
 * game or the other player of an online match (as the Square option above).
 */
static unsigned char game_byte(double v) {
    double a = fabs(v) * 77.5;
    int k;

    if (a < 0.25) { /* (nearer to nothing than to the first step, 0.5) */
        return 0x80;
    }
    k = range((int)a, 0, 77); /* the steps are at k + 0.5 */
    return (unsigned char)(v > 0.0 ? 178 + k : 77 - k);
}

static void stick_bytes(int deadzone, int x, int y, unsigned char *bx, unsigned char *by) {
    double fx = x < -32767 ? -1.0 : x / 32767.0, fy = y < -32767 ? -1.0 : y / 32767.0;
    double m = sqrt(fx * fx + fy * fy), d = deadzone / 100.0, out;

    if (deadzone < 0) {
        *bx = (unsigned char)((x + 32768) >> 8);
        *by = (unsigned char)((y + 32768) >> 8);
        return;
    }
    if (m <= d || m <= 0.0) {
        *bx = *by = 0x80;
        return;
    }
    out = ((m > 1.0 ? 1.0 : m) - d) / (1.0 - d);
    *bx = game_byte(fx / m * out);
    *by = game_byte(fy / m * out);
}

/* What the game makes of a stick's two bytes: Pad_StickToFloat and Pad_Update's steps (src/sys/pad.c), done again
   here in the same single-precision arithmetic. (The game's own function cannot be called from this side: its
   floats are not passed as the host's are. BT3_STICK_TEST prints this beside what the game itself then has.) */
static float game_axis(unsigned char raw) {
    float value = (float)raw - 127.5f;

    if (0.0f < value) {
        value -= 50.0f;
        if (value < 0.0f) {
            value = 0.0f;
        }
    } else {
        value += 50.0f;
        if (0.0f < value) {
            value = 0.0f;
        }
    }
    return value / (127.5f - 50.0f);
}

static void game_stick(const unsigned char b[2], float out[2], int *dir) {
    float len;

    out[0] = game_axis(b[0]);
    out[1] = game_axis(b[1]);
    len = out[0] * out[0] + out[1] * out[1];
    if (len > 1.0f) {
        len = 1.0f / sqrtf(len);
        out[0] *= len;
        out[1] *= len;
    }
    if (fabsf(out[0]) > fabsf(out[1])) {
        *dir = out[0] > 0.5f ? 4 : out[0] < -0.5f ? 3 : 0;
    } else {
        *dir = out[1] > 0.5f ? 2 : out[1] < -0.5f ? 1 : 0;
    }
}

/* For the settings window: the sticks and triggers of a player's controller now, and what the game would get. */
void PortInput_StickView(int player, PortStickView *out) {
    static const SDL_GamepadAxis axes[2][2] = {{SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY}, {SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY}};
    SDL_Gamepad *g;
    int s, i;

    pthread_once(&sLoadOnce, load);
    memset(out, 0, sizeof(*out));
    g = pad_of(player);
    out->connected = g != NULL;
    out->canVibrate = g != NULL && SDL_GetBooleanProperty(SDL_GetGamepadProperties(g), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
    for (s = 0; s < 2; s++) {
        int v[2] = {0, 0};
        for (i = 0; i < 2 && g != NULL; i++) {
            v[i] = SDL_GetGamepadAxis(g, axes[s][i]);
            out->raw[s][i] = v[i] < -32767 ? -1.0f : (float)v[i] / 32767.0f;
        }
        stick_bytes(sDeadzone[player][s], v[0], v[1], &out->bytes[s][0], &out->bytes[s][1]);
        game_stick(out->bytes[s], out->game[s], &out->dir[s]);
        if (g != NULL) {
            int t = SDL_GetGamepadAxis(g, s == 0 ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
            out->trigger[s] = (float)t / 32767.0f;
            out->triggerHeld[s] = t > PORT_TRIGGER_AT;
        }
    }
}

/* Vibration.
 *
 * The game drives the DualShock 2's two motors itself: every frame Pad_Update (src/sys/pad.c) ends with
 * Pad_SendActuator for each port, which calls sceVibSetActParam with two bytes: bit 0 = the small motor (on / off),
 * bits 1..7 = the large motor's power (0..127). What it sends is what the fight asked for in that frame
 * (BtlChar_UpdateVibration -> Pad_AddVibration: hits taken and given, clashes, charging; nothing in a replay, for a
 * CPU side, or with the game's own Options > Controller > Vibration off for that player), and zero otherwise:
 * a motor stops by the game sending zero. That call comes here (plat_stub.c).
 *
 * The large motor is SDL's low-frequency one (its power, of 127, becomes SDL's, of 65535), the small motor the
 * high-frequency one (all or nothing), each times the player's strength. The game runs 30 steps a second and
 * sends a new command with every one for as long as an effect lasts: the large motor's power swings between 50%
 * and 100% of what was asked, six times a second, and the small motor is on in every other step. That is passed on
 * as it comes; a command that only repeats the last one is not sent again until half its time is over.
 * Nothing is sent while the settings window is open or the game's window is not the one being used, with the
 * player's setting off, or in a frame that is only being re-run (online play's rollback). Every command is given
 * RUMBLE_MS to live, so a controller is never left humming by a game that stopped coming here; and the
 * controllers are stopped as the program ends.
 *
 * A command is sent on the game's frame, and some controllers keep the caller waiting for it (generic pads through
 * DirectInput, some Bluetooth links): 30 of them a second of 50 ms each and the game stands still. Each call is
 * timed: a controller that takes RUMBLE_SLOW_NS or more is sent at most one command per ten times its longest call
 * (each living long enough to reach the next), and one that takes RUMBLE_OFF_NS or more twice (once could be the
 * system's own pause) is not sent any more until another controller is this player's, with a notice and a line in
 * the log.
 *
 * Nothing here is seen by the game: two bytes are read, nothing is written and the result is the constant it
 * always was. A fight, a recording of one and both sides of an online match are the same with it on or off. Online,
 * both ports' commands are computed on both sides: only this side's (Port_NetMe) are felt, on player 1's
 * controller, which is the one that plays there.
 */
#define RUMBLE_MS 250
#define RUMBLE_SLOW_NS 4000000ull /* 4 ms */
#define RUMBLE_OFF_NS 50000000ull /* 50 ms */
static struct {
    SDL_Gamepad *pad;
    Uint16 low, high;
    Uint64 at;
    int lastLarge, lastSmall;
    Uint64 cost; /* the controller's longest call, ns (0: never slow) */
    int stalls;  /* its calls of RUMBLE_OFF_NS or more */
    int off;     /* the controller held the game up: nothing more is sent to it */
} sRumble[PLAYERS];

static void rumble_send(int player, SDL_Gamepad *g, Uint16 low, Uint16 high, int why) {
    Uint64 now = SDL_GetTicks(), gap, took;
    int ms = RUMBLE_MS;

    if (sRumble[player].pad != g && sRumble[player].pad != NULL && (sRumble[player].low | sRumble[player].high) != 0) {
        int k; /* another controller became this player's: the old one, if it is still there, is stopped */
        for (k = 0; k < MAX_PADS; k++) {
            if (sOpen[k].pad == sRumble[player].pad) {
                SDL_RumbleGamepad(sOpen[k].pad, 0, 0, 0);
            }
        }
        sRumble[player].low = sRumble[player].high = 0;
    }
    if (sRumble[player].pad != g) {
        sRumble[player].cost = 0;
        sRumble[player].stalls = 0;
        sRumble[player].off = 0;
    }
    sRumble[player].pad = g;
    if (sRumble[player].off) {
        return;
    }
    if (sRumble[player].cost >= RUMBLE_SLOW_NS) { /* a slow controller: one command per ten times its longest call */
        gap = sRumble[player].cost * 10 / 1000000;
        if (gap < RUMBLE_MS / 2) {
            gap = RUMBLE_MS / 2;
        }
        if (now - sRumble[player].at < gap) {
            return;
        }
        ms = (int)gap + RUMBLE_MS;
    }
    if (low == sRumble[player].low && high == sRumble[player].high && ((low | high) == 0 || now - sRumble[player].at < (Uint64)ms / 2)) {
        return; /* (the same again: only said again before it would run out) */
    }
    if (getenv("BT3_RUMBLE_LOG") != NULL) {
        extern unsigned gPortVBlanks;
        static const char *const whys[] = {"", " (the settings window is open)", " (the window is not in use)", " (vibration is off)"};
        fprintf(stderr, "rumble: vblank %u, player %d: small %d, large %d/127 -> %s(low %u, high %u, %d ms)%s\n", gPortVBlanks, player + 1,
                sRumble[player].lastSmall, sRumble[player].lastLarge, g != NULL ? "SDL_RumbleGamepad" : "no controller", low, high,
                (low | high) != 0 ? ms : 0, whys[why]);
    }
    if (g != NULL) {
        took = SDL_GetTicksNS();
        SDL_RumbleGamepad(g, low, high, (low | high) != 0 ? ms : 0);
        took = SDL_GetTicksNS() - took;
        if (took >= RUMBLE_OFF_NS && ++sRumble[player].stalls >= 2) {
            extern void Port_UiNotice(const char *text);
            sRumble[player].off = 1;
            fprintf(stderr, "rumble: player %d's controller (%s) took %llu ms for a vibration command: vibration is off for it\n",
                    player + 1, SDL_GetGamepadName(g) != NULL ? SDL_GetGamepadName(g) : "?", (unsigned long long)(took / 1000000));
            Port_UiNotice("Vibration turned off: the controller held the game up");
        } else if (took >= RUMBLE_SLOW_NS && took > sRumble[player].cost) {
            if (sRumble[player].cost == 0) {
                fprintf(stderr, "rumble: player %d's controller (%s) took %.1f ms for a vibration command: fewer are sent\n", player + 1,
                        SDL_GetGamepadName(g) != NULL ? SDL_GetGamepadName(g) : "?", (double)took / 1e6);
            }
            sRumble[player].cost = took;
        }
    }
    sRumble[player].low = low;
    sRumble[player].high = high;
    sRumble[player].at = now;
}

static void rumble_stop(void) {
    int k;
    for (k = 0; k < MAX_PADS; k++) {
        if (sOpen[k].pad != NULL) {
            SDL_RumbleGamepad(sOpen[k].pad, 0, 0, 0);
        }
    }
}

/* The game's motor command for a port: `small` 0 / 1, `large` 0..127. Once per port and frame. */
void Port_PadVibrate(int socket, int small, int large) {
    extern int Port_NetActive(void), Port_NetMe(void);
    extern int gPortResim;
    static int atExit;
    SDL_Window *w;
    int player = socket, why = 0;
    unsigned low, high;

    if (!sInit || gPortResim || socket < 0 || socket >= PLAYERS) {
        return;
    }
    if (Port_NetActive()) {
        extern int Port_NetSpectating(void);
        if (socket != Port_NetMe() || Port_NetSpectating()) { /* (a spectator's controller plays nobody) */
            return;
        }
        player = 0;
    }
    if (!atExit) {
        atExit = 1;
        atexit(rumble_stop);
    }
    sRumble[player].lastLarge = large;
    sRumble[player].lastSmall = small;
    low = (unsigned)large * 65535u / 127u * (unsigned)sVib[player][1] / 100u;
    high = small ? 65535u * (unsigned)sVib[player][1] / 100u : 0;
    w = GsDraw_Window();
    if (gPortOverlayOpen || gPortInputCapture) {
        why = 1;
    } else if (w != NULL && !(SDL_GetWindowFlags(w) & SDL_WINDOW_INPUT_FOCUS) && getenv("BT3_RUMBLE_LOG") == NULL) {
        why = 2; /* (the test's window, which nobody sees, never is) */
    } else if (!sVib[player][0]) {
        why = 3;
    }
    if (why != 0) {
        low = high = 0;
    }
    rumble_send(player, pad_of(player), (Uint16)low, (Uint16)high, why);
}

/* 1 with BT3_RUMBLE_TEST set: the game's rule "no vibration in a replay" is lifted (src/battle/btl_char_get.c). */
int Port_RumbleTest(void) {
    static int on = -1;
    if (on < 0) {
        on = getenv("BT3_RUMBLE_TEST") != NULL;
    }
    return on;
}

/* The settings window's "Test": half a second of both motors at the player's strength (the one thing that is felt
   while that window is open). */
void PortInput_VibrationTest(int player) {
    SDL_Gamepad *g = pad_of(player);
    Uint16 s = (Uint16)(65535u * (unsigned)sVib[player][1] / 100u);

    if (getenv("BT3_RUMBLE_LOG") != NULL) {
        fprintf(stderr, "rumble: test, player %d -> %s(low %u, high %u, 500 ms)\n", player + 1, g != NULL ? "SDL_RumbleGamepad" : "no controller", s, s);
    }
    if (g != NULL) {
        SDL_RumbleGamepad(g, s, s, 500);
    }
}

/* The controllers' and the keyboard's state as it is at this moment (plat_stub.c, "Low input lag": the pads are
   read long after the window's events were last taken). The events themselves stay queued for the window. */
void PortInput_Fresh(void) {
    if (Gs_RenderThreaded() && !Gs_OnRenderThread()) {
        return; /* (the window is the render thread's: it takes the events, every millisecond it waits: PortInput_Pump) */
    }
    SDL_PumpEvents();
}

/* The render thread (BT3_GS_THREAD): the window's events, taken while it waits for work or for a picture's time.
   The controllers' and the keys' state the game's thread reads is then never more than a millisecond old. */
void PortInput_Pump(void) {
    SDL_PumpEvents();
}

/* BT3_LAG_LOG (plat_stub.c, Port_LagMark): how old a press is when the game first reads it. An event watch notes
   when each button or key press arrived (the event's own time: the system's or SDL's reading of the controller);
   the read that first has a new press logs "lag P <time> <frame> <microseconds since the press arrived>". */
static uint64_t sPressNs; /* the latest press's arrival, SDL_GetTicksNS's clock */
static bool SDLCALL press_watch(void *unused, SDL_Event *ev) {
    (void)unused;
    if (ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || (ev->type == SDL_EVENT_KEY_DOWN && !ev->key.repeat)) {
        __atomic_store_n(&sPressNs, ev->common.timestamp, __ATOMIC_RELEASE);
    }
    return true;
}
static void press_age(int socket, unsigned btn) {
    static unsigned prev[PLAYERS];
    static int on = -1;
    if (on < 0) {
        on = getenv("BT3_LAG_LOG") != NULL;
        if (on) {
            SDL_AddEventWatch(press_watch, NULL);
        }
    }
    if (on && (btn & ~prev[socket]) != 0) {
        /* (each press counted once: a direction from a stick is a new bit without a press of its own, and was given
           the age of the last button press, seconds old) */
        static uint64_t used;
        uint64_t at = __atomic_load_n(&sPressNs, __ATOMIC_ACQUIRE), now = SDL_GetTicksNS();
        extern void Port_LagNote(int what, unsigned long long value);
        if (at != 0 && at != used && now >= at && now - at < 1000000000ull) {
            used = at;
            Port_LagNote('P', (unsigned long long)((now - at) / 1000ull));
        }
    }
    prev[socket] = btn;
}

/* (part 202, the Lab panel's macros: gs/tas.c) What each player's controller had held at the game's last read of that
   port, taken in the same read as the buttons the game got: bit src for a controller button (SDL_GamepadButton), bit 62
   the left trigger, bit 63 the right one (past PORT_TRIGGER_AT, as the game's L2 / R2). 0 when no controller was read
   for the game (none, the settings window, a binding taken, the buttons being swallowed). Never the game's state. */
static uint64_t sPadHeld[PLAYERS];
#define PAD_HELD_LT 62
#define PAD_HELD_RT 63
uint64_t PortInput_PadHeld(int player) {
    return player >= 0 && player < PLAYERS ? __atomic_load_n(&sPadHeld[player], __ATOMIC_RELAXED) : 0;
}
/* The bit of PortInput_PadHeld for controller source src (a button, PORT_PAD_LT / RT); 0 none. */
uint64_t PortInput_PadHeldBit(int src) {
    return src == PORT_PAD_LT ? 1ull << PAD_HELD_LT : src == PORT_PAD_RT ? 1ull << PAD_HELD_RT
           : src >= 0 && src < SDL_GAMEPAD_BUTTON_COUNT && src < PAD_HELD_LT ? 1ull << src : 0;
}
/* The game's pad bits (B_*: include/sys/pad.h's 16 buttons) controller source src gives player p with its F1 > Controls
   binding (0: none). */
unsigned PortInput_PadBits(int player, int src) {
    unsigned bits = 0;
    int a;
    pthread_once(&sLoadOnce, load);
    for (a = 0; player >= 0 && player < PLAYERS && src >= 0 && a < PORT_PAD_BUTTONS; a++) {
        if (sPadBtn[player][a] == src) {
            bits |= kActions[a].bit;
        }
    }
    return bits;
}
/* The controller player p plays with now (its SDL id; 0 none or not read yet). Any thread (read only). */
SDL_JoystickID PortInput_PlayerPadId(int player) {
    pthread_once(&sLoadOnce, load);
    if (player < 0 || player >= PLAYERS || sPadSlot[player] < 0 || sStickySlot[player] != sPadSlot[player]) {
        return 0;
    }
    return sSticky[player];
}

int Port_PadRead(int socket, unsigned char *data) {
    unsigned btn = 0;
    unsigned char rx = 0x80, ry = 0x80, lx = 0x80, ly = 0x80;
    SDL_Gamepad *g;
    int a;
    uint64_t held = 0;

    if (!GsGpu_Enabled() || socket < 0 || socket >= PLAYERS) {
        return 0;
    }
    pthread_once(&sLoadOnce, load);
    sReadSocket = socket;
    pads_refresh();
    if (sSwallow) { /* the buttons that opened or closed the settings window are not the game's (START would pause) */
        int k, b, held = 0;
        for (k = 0; k < MAX_PADS && sSwallow == 2; k++) { /* (2: whichever button it was) */
            for (b = 0; sOpen[k].pad != NULL && b < SDL_GAMEPAD_BUTTON_COUNT; b++) {
                if (SDL_GetGamepadButton(sOpen[k].pad, (SDL_GamepadButton)b)) {
                    held = 2;
                }
            }
        }
        for (k = 0; k < MAX_PADS; k++) {
            if (sOpen[k].pad != NULL &&
                (SDL_GetGamepadButton(sOpen[k].pad, SDL_GAMEPAD_BUTTON_START) || SDL_GetGamepadButton(sOpen[k].pad, SDL_GAMEPAD_BUTTON_BACK) ||
                 (sOverlayPad >= 0 && sOverlayPad < SDL_GAMEPAD_BUTTON_COUNT && SDL_GetGamepadButton(sOpen[k].pad, (SDL_GamepadButton)sOverlayPad)))) {
                held = held != 0 ? held : 1;
            }
        }
        sSwallow = held;
    }
    /* (the settings window is worked with the controller too while it is open: nothing of it for the game) */
    /* (part 202: and while the Lab panel takes a controller button for a macro) */
    g = gPortInputCapture || gPortOverlayOpen || sSwallow || gPortLabPadCapture ? NULL : pad_of(socket);
    if (g != NULL) {
        int b;
        for (b = 0; b < SDL_GAMEPAD_BUTTON_COUNT && b < PAD_HELD_LT; b++) { /* (part 202) the macros' triggers (gs/tas.c) */
            if (SDL_GetGamepadButton(g, (SDL_GamepadButton)b)) {
                held |= 1ull << b;
            }
        }
        if (SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > PORT_TRIGGER_AT) {
            held |= 1ull << PAD_HELD_LT;
        }
        if (SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > PORT_TRIGGER_AT) {
            held |= 1ull << PAD_HELD_RT;
        }
    }
    __atomic_store_n(&sPadHeld[socket], held, __ATOMIC_RELAXED);
    if (getenv("BT3_TRACE_PADS") != NULL) { /* (part 281, testing) each change of what a player's controller gives */
        static SDL_Gamepad *was[PLAYERS];
        static uint64_t wasHeld[PLAYERS];
        static unsigned reads;
        reads += socket == 0;
        if (g != was[socket] || held != wasHeld[socket]) {
            fprintf(stderr, "pads: %.1f s, read %u, player %d: controller %u, held %llx\n", (double)SDL_GetTicks() / 1000.0, reads, socket + 1,
                    g != NULL ? (unsigned)SDL_GetGamepadID(g) : 0u, (unsigned long long)held);
            was[socket] = g;
            wasHeld[socket] = held;
        }
    }
    if (g != NULL) {
        for (a = 0; a < PORT_PAD_BUTTONS; a++) {
            /* (part 202: from the same reading as the macros' triggers, so that a trigger and the buttons it stands
               for are never seen apart; a source past that reading's bits is read as before) */
            int src = sPadBtn[socket][a];
            uint64_t bit = PortInput_PadHeldBit(src);
            if (bit != 0 ? (held & bit) != 0 : src >= 0 && src != PORT_PAD_LT && src != PORT_PAD_RT && SDL_GetGamepadButton(g, (SDL_GamepadButton)src)) {
                btn |= kActions[a].bit;
            }
        }
        stick_bytes(sDeadzone[socket][0], SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX), SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY), &lx, &ly);
        stick_bytes(sDeadzone[socket][1], SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHTX), SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_RIGHTY), &rx, &ry);
    }
    if (sKeySwallow) {
        const bool *ks = SDL_GetKeyboardState(NULL);
        int p, held = 0;
        for (p = 0; p < 2; p++) {
            for (a = 0; a < PORT_ACTIONS; a++) {
                held = held || (sKeys[p][a] > 0 && sKeys[p][a] < SDL_SCANCODE_COUNT && ks[sKeys[p][a]]);
            }
        }
        sKeySwallow = held;
    }
    /* the settings window takes the keyboard while it is open, and the online chat while a line is typed (the
       controller still plays then) */
    if (!gPortOverlayOpen && !gPortChatTyping && !gPortLabTyping && !sKeySwallow && socket < KEY_PLAYERS) { /* (players 3 / 4: no keys) */
        const bool *ks = SDL_GetKeyboardState(NULL);
        const int *k = sKeys[socket];
        for (a = 0; a < PORT_PAD_BUTTONS; a++) {
            if (k[a] > 0 && k[a] < SDL_SCANCODE_COUNT && ks[k[a]] && !(gPortTboTyping && typing_key(k[a]))) {
                btn |= kActions[a].bit;
            }
        }
#define HELD(n) (k[n] > 0 && k[n] < SDL_SCANCODE_COUNT && ks[k[n]] && !(gPortTboTyping && typing_key(k[n])))
        if (HELD(16)) { ly = 0x00; }
        if (HELD(17)) { ly = 0xFF; }
        if (HELD(18)) { lx = 0x00; }
        if (HELD(19)) { lx = 0xFF; }
        if (HELD(20)) { ry = 0x00; }
        if (HELD(21)) { ry = 0xFF; }
        if (HELD(22)) { rx = 0x00; }
        if (HELD(23)) { rx = 0xFF; }
#undef HELD
    }
    if (socket == 0) {
        btn |= script_buttons();
        vpad_script();
    }
    if (socket == 0 && getenv("BT3_STICK_TEST") != NULL) { /* the numbers, once: what was read, what was passed, what the game has */
        static const char *const dirs[5] = {"-", "up", "down", "left", "right"};
        extern unsigned char gPad[]; /* the game's (include/sys/pad.h): 0x130 left x, y, 0x138 right x, y, 0x148 held */
        static int reads;
        if (++reads == 40 && g != NULL) {
            PortStickView v;
            int s;
            PortInput_StickView(0, &v);
            for (s = 0; s < 2; s++) {
                fprintf(stderr, "sticks: %s: raw %6d %6d (%+.3f %+.3f), deadzone %d -> bytes %3u %3u -> game %+.4f %+.4f, direction %s\n",
                        s == 0 ? "left " : "right", SDL_GetGamepadAxis(g, s == 0 ? SDL_GAMEPAD_AXIS_LEFTX : SDL_GAMEPAD_AXIS_RIGHTX),
                        SDL_GetGamepadAxis(g, s == 0 ? SDL_GAMEPAD_AXIS_LEFTY : SDL_GAMEPAD_AXIS_RIGHTY), v.raw[s][0], v.raw[s][1],
                        sDeadzone[0][s], v.bytes[s][0], v.bytes[s][1], v.game[s][0], v.game[s][1], dirs[v.dir[s]]);
            }
        } else if (reads == 44) {
            float f[4];
            unsigned held;
            memcpy(f, gPad + 0x130, sizeof(f));
            memcpy(&held, gPad + 0x148, sizeof(held));
            fprintf(stderr, "sticks: the game's pad 1 has left %+.4f %+.4f, right %+.4f %+.4f, held %08X\n", f[0], f[1], f[2], f[3], held);
        }
    }
    clash_square(socket, &btn, &lx, &ly);
    press_age(socket, btn);
    memset(data, 0, 18);
    data[0] = (unsigned char)(~btn & 0xFF);       /* active low */
    data[1] = (unsigned char)(~(btn >> 8) & 0xFF);
    data[2] = rx; data[3] = ry; data[4] = lx; data[5] = ly;
    return 18;
}
