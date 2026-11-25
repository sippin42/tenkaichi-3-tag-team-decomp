#include "common.h"
#include "sys/pad.h"
#include "battle/hud_0.h"
#include "battle/battle.h"

#ifdef PORT
/*
 * (part 237) THE END-OF-FIGHT MENU OF THE SESSION OF 4 (online 2 vs 2; ONLINE_4COPIES_RECON.md "Parte 237"). The user: "en
 * la pantalla final estaría bien que todos tengan su propio menú ... revancha / seleccionar personajes / buscar otra
 * partida / volver al menu online ... si uno solo se va de la partida, se quitan los botones de revancha y de seleccionar
 * personajes, sino uno va a quedar con un bot"; ranked: at most 3 fights a session.
 *
 * In place of the game's result menu (which only the winner controls), EVERY player has his own menu. The four menus are
 * GAME STATE (this file's variables), each moved by its own slot's pad (slot k = the game's pad k, as the parallel select),
 * so the four copies, which run the same blanks with the same four inputs, compute the same choices at the same blank: who
 * chose what is known everywhere without a message of its own. Each copy DRAWS only its player's menu (with what the
 * others chose), in the battle's own menu box and font (the engine of the spectator's pause menu, port/src/spec_menu.c).
 *
 * Rules (the ones the user did not state are marked "decided"):
 *  - Items: Rematch, Character Select, Find Another Match, Back to Online Menu. Up / Down move, Cross takes; a Rematch or a
 *    Character Select can be taken back with Triangle or Circle while the others choose (decided); a leave is final.
 *  - As soon as ONE player leaves (Find Another Match, Back to Online Menu, or his copy went: the "gone" pad, gs/net.c),
 *    Rematch and Character Select disappear for everybody; whoever had taken one chooses again between the two leaves.
 *  - Ranked (the session's configuration, gs/net.c Port_NetSessionRule: the flag and the fights already played): after
 *    the 3rd finished fight only the two leaves are offered. The REAL authority for that cap will be the server.
 *  - Rematch (same teams, same rules, a new fight: the game's "Fight Again", reason 0x8000) when all four chose Rematch;
 *    the 4-player select (reason 0x10) when all four chose Rematch or Character Select and at least one Character Select
 *    (decided: the select is the bigger choice: the same characters can be taken again there).
 *  - 30 seconds to choose (decided; counted in fight frames, the same on every copy): then everybody who has not left
 *    leaves for the online menu (a rematch needs all four; nobody waits for ever).
 *  - Leaving: the copy goes once the blank of the choice is sure (gs/net.c Port_NetSessionLeave): there is no online
 *    menu or matchmaking yet, so it ends the program (a clear line in its log says so): the online menu plugs in there.
 *  - Group search (a group of two: leader and partner, ONLINE_DECISIONS.md): when the leader of a group takes Find
 *    Another Match, his partner's menu would show "Ready" / "Cancel". STUB: the lobby that knows the groups does not exist
 *    yet; NE_GROUP_* is kept apart and never entered (sNE.group stays 0).
 *  - Square: friend request to the partner. Hidden (the user: "si no se puede pedir amistad ... NO aparece"): no accounts
 *    exist yet, so it is never possible; Port side hook: PortNetEnd_FriendPossible.
 */
extern int Port_NetMeshCopies(void);       /* port/src/gs/net.c */
extern int Port_NetMe(void);
extern int Port_NetSessionRule(int which);
extern void Port_NetSessionLeave(int kind);
extern void BattleResult_Set(s32 flags, s32 reason);
extern s32 Snd_PlaySe(u32 mask, s32 id);
extern int printf(const char *, ...);
extern char *getenv(const char *);
extern unsigned gPortVBlanks; /* port/src/plat_stub.c (logs only) */
extern void *memset(void *dst, s32 c, u32 n);

enum { NE_NONE, NE_REMATCH, NE_SELECT, NE_SEARCH, NE_BACK, NE_GONE };
enum { NE_GROUP_NONE, NE_GROUP_READY, NE_GROUP_CANCEL }; /* (stub, see above) */
#define NE_SECONDS 30
#define NE_FRAMES_PER_SECOND 30 /* (the end state runs once a fight frame: 2 blanks) */
#define NE_SERIES_CAP 3
#define NE_SLOTS 4

/* Game state (the same on the four copies). */
static struct {
    s32 init, on, frames, played, result;
    s32 cur[NE_SLOTS], pick[NE_SLOTS];
    s32 group; /* (stub) */
} sNE;

static s32 ne_gone(s32 k) {
    Pad *p = PAD_AT(k);
    return p->data[16] == 0x5A && p->data[17] == 0xA5; /* gs/net.c kGonePad */
}

static s32 ne_leave(s32 pick) {
    return pick == NE_SEARCH || pick == NE_BACK || pick == NE_GONE;
}

/* Rematch and Character Select still on offer for everybody. */
static s32 ne_stays(void) {
    s32 k;
    if (Port_NetSessionRule(7) > 0 && sNE.played >= NE_SERIES_CAP) {
        return 0;
    }
    for (k = 0; k < NE_SLOTS; k++) {
        if (ne_leave(sNE.pick[k])) {
            return 0;
        }
    }
    return 1;
}

s32 PortNetEnd_On(void) {
    return Port_NetMeshCopies() == NE_SLOTS && sNE.on;
}

/* btl_seq.c BtlSeqEnd_Update, once a fight frame while the battle's end state runs its menu: 1 = the session of 4 (this
   file handled the frame: the game's result menu is not run), 0 = elsewhere. The battle ends (BattleResult_Set) when the
   four chose to stay; a player who leaves is left to his copy (gs/net.c). */
s32 PortNetEnd_Frame(void) {
    s32 k, stays, all, anySelect, count;

    if (Port_NetMeshCopies() != NE_SLOTS) {
        return 0;
    }
    if (!sNE.init) {
        sNE.init = 1;
        sNE.played = Port_NetSessionRule(8) > 0 ? Port_NetSessionRule(8) : 0;
    }
    if (!sNE.on) {
        sNE.on = 1;
        sNE.frames = 0;
        sNE.result = 0;
        sNE.played++;
        for (k = 0; k < NE_SLOTS; k++) {
            sNE.cur[k] = 0;
            sNE.pick[k] = ne_gone(k) ? NE_GONE : NE_NONE;
        }
        printf("bt3: netend: blank %u: fight %d of the session over%s: each player's own menu%c", gPortVBlanks, (int)sNE.played,
               Port_NetSessionRule(7) > 0 ? " (ranked series)" : "", 10);
    }
    if (sNE.result != 0) {
        return 1;
    }
    for (k = 0; k < NE_SLOTS; k++) {
        if (sNE.pick[k] != NE_GONE && ne_gone(k)) {
            sNE.pick[k] = NE_GONE;
            printf("bt3: netend: frame %d slot %d has gone%c", (int)sNE.frames, (int)k, 10);
        }
    }
    stays = ne_stays();
    for (k = 0; k < NE_SLOTS; k++) {
        Pad *p = PAD_AT(k);
        u32 press = p->gamePressed;
        if (!stays && (sNE.pick[k] == NE_REMATCH || sNE.pick[k] == NE_SELECT)) {
            sNE.pick[k] = NE_NONE; /* (somebody left: choose again between the two leaves) */
            sNE.cur[k] = 0;
        }
        count = stays ? 4 : 2;
        if (sNE.cur[k] >= count) {
            sNE.cur[k] = 0;
        }
        if (sNE.pick[k] == NE_NONE) {
            if (press & PADG_DOWN) {
                sNE.cur[k] = sNE.cur[k] + 1 >= count ? 0 : sNE.cur[k] + 1;
            } else if (press & PADG_UP) {
                sNE.cur[k] = sNE.cur[k] - 1 < 0 ? count - 1 : sNE.cur[k] - 1;
            } else if (press & PADG_CROSS) {
                sNE.pick[k] = stays ? NE_REMATCH + sNE.cur[k] : NE_SEARCH + sNE.cur[k];
                printf("bt3: netend: blank %u frame %d slot %d chose %d%c", gPortVBlanks, (int)sNE.frames, (int)k, (int)sNE.pick[k], 10);
            }
        } else if ((sNE.pick[k] == NE_REMATCH || sNE.pick[k] == NE_SELECT) && (press & (PADG_TRIANGLE | PADG_CIRCLE))) {
            sNE.pick[k] = NE_NONE;
            printf("bt3: netend: frame %d slot %d took its choice back%c", (int)sNE.frames, (int)k, 10);
        }
    }
    sNE.frames++;
    if (sNE.frames >= NE_SECONDS * NE_FRAMES_PER_SECOND) { /* time: whoever has not left leaves for the online menu */
        for (k = 0; k < NE_SLOTS; k++) {
            if (!ne_leave(sNE.pick[k])) {
                sNE.pick[k] = NE_BACK;
            }
        }
        if (sNE.frames == NE_SECONDS * NE_FRAMES_PER_SECOND) {
            printf("bt3: netend: time is up: everybody still here leaves for the online menu%c", 10);
        }
    }
    stays = ne_stays();
    all = 1;
    anySelect = 0;
    for (k = 0; k < NE_SLOTS; k++) {
        all &= sNE.pick[k] == NE_REMATCH || sNE.pick[k] == NE_SELECT;
        anySelect |= sNE.pick[k] == NE_SELECT;
    }
    if (stays && all) {
        sNE.result = anySelect ? 0x10 : 0x8000;
        printf("bt3: netend: frame %d all four stay: %s%c", (int)sNE.frames, anySelect ? "character select" : "rematch", 10);
        BattleResult_Set(BTL_RESULT_ABORT, sNE.result);
        sNE.on = 0;
        return 1;
    }
    {
        s32 me = Port_NetMe() & 3;
        if (sNE.pick[me] == NE_SEARCH || sNE.pick[me] == NE_BACK) {
            Port_NetSessionLeave(sNE.pick[me] == NE_SEARCH ? 1 : 2); /* (this copy's player; the copy goes when it is sure) */
        }
    }
    return 1;
}

/* ---- drawing: only this copy's player's menu; nothing of it is the game's state ---- */
#define NE_HOST __attribute__((section(".porthst")))
#define NE_TEXT 0x7000 /* text numbers of the spectator menu's engine (src/battle/hud_0_b.c): ours while the menu is up */
static BtlMenuItem sNeItem[10] NE_HOST;
static BtlMenu sNeMenu NE_HOST;
static u16 sNeText[10][96] NE_HOST;
static s32 sNeShown NE_HOST, sNeCursorWas NE_HOST = -1;
extern BtlMenu gPauseMenuVersus;
extern s32 BtlMenu_PortLive(void);
extern void BtlMenu_PortDrawMenu(BtlMenu *menu);

static void ne_put(s32 row, const char *s) {
    s32 n = 0;
    while (s[n] != 0 && n < 95) {
        sNeText[row][n] = (u16)(u8)s[n];
        n++;
    }
    sNeText[row][n] = 0;
}

/* port/src/spec_menu.c PortSpecMenu_Text: the engine asks for row k's letters (7 = the header). */
u16 *PortNetEnd_Text(s32 k) {
    if (k == 7) {
        return sNeText[9];
    }
    return sNeText[k < 0 || k > 8 ? 0 : k];
}

s32 PortNetEnd_TextOn(void) {
    return sNeShown;
}

/* Not possible before accounts exist (the server's friend lists): Square's "Add partner" is not shown. */
static s32 PortNetEnd_FriendPossible(void) {
    return 0;
}

static const char *ne_choice(s32 pick) {
    switch (pick) {
    case NE_REMATCH: return "Rematch";
    case NE_SELECT: return "Character Select";
    case NE_SEARCH: return "Find Another Match";
    case NE_BACK: return "Back to Online Menu";
    case NE_GONE: return "Left the match";
    }
    return "Choosing...";
}

static void ne_line(s32 row, const char *a, const char *b) {
    char line[96];
    s32 n = 0;
    while (*a != 0 && n < 60) {
        line[n++] = *a++;
    }
    while (*b != 0 && n < 94) {
        line[n++] = *b++;
    }
    line[n] = 0;
    ne_put(row, line);
}

/* src/menu/port_tbo.c PortTbo_SpecDraw (Gfx_EndFrame, over every screen): the menu box, while the menu is up. */
void PortNetEnd_Draw(void) {
    static const char *const kWho[4] = {"P1 (Team A leader): ", "P2 (Team B leader): ", "P3 (Team A partner): ", "P4 (Team B partner): "};
    char head[96];
    s32 me, k, n, stays, rows, secs;

    sNeShown = 0;
    if (!PortNetEnd_On() || !BtlMenu_PortLive()) {
        sNeCursorWas = -1;
        return;
    }
    me = Port_NetMe() & 3;
    stays = ne_stays();
    secs = NE_SECONDS - sNE.frames / NE_FRAMES_PER_SECOND;
    secs = secs < 0 ? 0 : secs;
    if (Port_NetSessionRule(7) > 0) {
        ne_line(9, "Ranked  -  fight ", "");
        n = 0;
        while (sNeText[9][n] != 0) {
            n++;
        }
        sNeText[9][n++] = (u16)('0' + (sNE.played > 9 ? 9 : sNE.played));
        {
            const char *t = " of 3";
            while (*t) {
                sNeText[9][n++] = (u16)*t++;
            }
        }
        sNeText[9][n] = 0;
    } else {
        ne_put(9, "Fight over");
    }
    {   /* the header row also says the time left */
        n = 0;
        while (sNeText[9][n] != 0) {
            n++;
        }
        head[0] = ' ';
        head[1] = ' ';
        head[2] = ' ';
        head[3] = (char)('0' + secs / 10);
        head[4] = (char)('0' + secs % 10);
        head[5] = 0;
        for (k = 0; head[k] != 0 && n < 95; k++) {
            sNeText[9][n++] = (u16)head[k];
        }
        sNeText[9][n] = 0;
    }
    rows = 0;
    memset(sNeItem, 0, sizeof(sNeItem));
    sNeItem[rows].text[0] = sNeItem[rows].text[1] = 0x6FFF; /* the header row */
    sNeItem[rows].type = BTL_MENU_ITEM_RESULT;
    sNeItem[rows].disabled = 1;
    rows++;
    {
        static const s32 kStay[4] = {NE_REMATCH, NE_SELECT, NE_SEARCH, NE_BACK};
        static const s32 kLeave[2] = {NE_SEARCH, NE_BACK};
        const s32 *list = stays ? kStay : kLeave;
        s32 count = stays ? 4 : 2;
        for (k = 0; k < count; k++) {
            ne_put(rows - 1, ne_choice(list[k]));
            sNeItem[rows].text[0] = sNeItem[rows].text[1] = (s16)(NE_TEXT + rows - 1);
            sNeItem[rows].id = list[k];
            sNeItem[rows].type = BTL_MENU_ITEM_RESULT;
            sNeItem[rows].disabled = sNE.pick[me] != NE_NONE && sNE.pick[me] != list[k];
            rows++;
        }
    }
    for (k = 0; k < NE_SLOTS && rows < 9; k++) { /* what the others chose (the rows the cursor never stops on) */
        if (k == me) {
            continue;
        }
        ne_line(rows - 1, kWho[k], ne_choice(sNE.pick[k]));
        sNeItem[rows].text[0] = sNeItem[rows].text[1] = (s16)(NE_TEXT + rows - 1);
        sNeItem[rows].type = BTL_MENU_ITEM_RESULT;
        sNeItem[rows].disabled = 1;
        rows++;
    }
    if (PortNetEnd_FriendPossible()) {
        /* (Square: "Add partner" would be a row here; never before accounts exist) */
    }
    sNeMenu.items = sNeItem;
    sNeMenu.count = rows;
    sNeMenu.scale = gPauseMenuVersus.scale > 0.0f ? gPauseMenuVersus.scale : 1.0f;
    sNeMenu.padX = gPauseMenuVersus.padX;
    sNeMenu.padY = gPauseMenuVersus.padY;
    sNeMenu.cursor = 1 + sNE.cur[me];
    sNeMenu.open = -1;
    sNeMenu.state = BTL_MENU_STATE_ACTIVE;
    {
        s32 iw, ih;
        extern void BtlMenu_PortSize(BtlMenu *menu, s32 *w, s32 *h);
        BtlMenu_PortSize(&sNeMenu, &iw, &ih);
        sNeMenu.w = (f32)iw;
        sNeMenu.h = (f32)ih;
    }
    sNeCursorWas = sNeMenu.cursor;
    sNeShown = 1;
    BtlMenu_PortDrawMenu(&sNeMenu);
}
#endif
