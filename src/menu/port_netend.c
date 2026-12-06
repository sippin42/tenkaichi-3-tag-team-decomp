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
 *    (part 294b, the user 2026-11-27: "cuando termina la tercera pelea [en ranked] no te debe ni dar la opción de revancha
 *    ni de selección de personaje; la única opción que tenés es volver al menú online"; quick: "revanchas ilimitadas")
 *    The cap is now the session's word's cap of fights (Port_NetSessionRule(9): the matchmaker's mm.maxFights, ranked
 *    only; absent = no cap; BT3_MAX_FIGHTS / BT3_NET_RANKED when testing without the Worker). Once that many fights of
 *    the match are over the menu offers ONE item, Back to Online Menu (no Rematch, no Character Select, no Find Another
 *    Match). No cap (quick, lobby): the four items after every fight, as before.
 *  - Rematch (same teams, same rules, a new fight: the game's "Fight Again", reason 0x8000) when all four chose Rematch;
 *    the 4-player select (reason 0x10) when all four chose Rematch or Character Select and at least one Character Select
 *    (decided: the select is the bigger choice: the same characters can be taken again there).
 *  - 30 seconds to choose (decided; counted in fight frames, the same on every copy): then everybody who has not left
 *    leaves for the online menu (a rematch needs all four; nobody waits for ever).
 *  - Leaving: the copy goes once the blank of the choice is sure (gs/net.c Port_NetSessionLeave): there is no online
 *    menu or matchmaking yet, so it ends the program (a clear line in its log says so): the online menu plugs in there.
 *  - Group search (a group of two: leader and partner, ONLINE_DECISIONS.md): when the leader of a group takes Find
 *    Another Match, his partner's menu would show "Ready" / "Cancel". STUB: the lobby that knows the groups does not exist
 *    yet; NE_GROUP_* is kept apart and never entered. (part G-T2: its word, never set, now holds the players' views,
 *    sNE.view below; a group search will need a word of its own.)
 *  - Square: friend request to the partner. Hidden (the user: "si no se puede pedir amistad ... NO aparece"): no accounts
 *    exist yet, so it is never possible; Port side hook: PortNetEnd_FriendPossible.
 */
extern int Port_NetMeshCopies(void);       /* port/src/gs/net.c */
extern int Port_NetMe(void);
extern int Port_NetSessionRule(int which);
extern void Port_NetSessionLeave(int kind), Port_NetSessionLeaveLobby(void), Port_NetLobbyAskNote(int slot, int what);
extern void BattleResult_Set(s32 flags, s32 reason);
extern s32 Snd_PlaySe(u32 mask, s32 id);
extern s32 gPortSeSilent; /* src/sys/snd.c: asked for with no volume (the others' menus) */
extern int printf(const char *, ...);
extern char *getenv(const char *);
extern int atoi(const char *);
extern unsigned gPortVBlanks; /* port/src/plat_stub.c (logs only) */
extern void *memset(void *dst, s32 c, u32 n);

enum { NE_NONE, NE_REMATCH, NE_SELECT, NE_SEARCH, NE_BACK, NE_GONE };
enum { NE_GROUP_NONE, NE_GROUP_READY, NE_GROUP_CANCEL }; /* (stub, see above) */
#define NE_SECONDS 30
#define NE_FRAMES_PER_SECOND 30 /* (the end state runs once a fight frame: 2 blanks) */
#define NE_SLOTS 4
#define NE_AWARDS_SECONDS 6 /* (part G-T2) the awards are shown first, this long (TAGS_RECON.md section 4: 6 s) */

/* Game state (the same on the four copies). */
static struct {
    s32 init, on, frames, played, result;
    s32 cur[NE_SLOTS], pick[NE_SLOTS];
    s32 view; /* (part G-T2) 2 bits a slot: 0 auto (the awards for NE_AWARDS_SECONDS, then the menu), 1 the menu, 2 the awards */
    s32 lobbyBy;   /* (part randsel) who chose it */
    s32 lobbyBack; /* (part randsel) a code lobby's "Back to the Lobby" was chosen (or the time ran out): the frame (fade, then all go) */
} sNE;

/*
 * (part G-T2, testing: the owner's launcher only) BT3_TEST_AWARDS_LOCAL=1: an OFFLINE fight (no session of 4, no 2-copy
 * match) ends in this menu instead of the game's result menu, so the awards box (below) can be seen with one window and one
 * pad after a fight against the CPU. This copy's player is slot 0; the other three never choose ("Choosing..."). Slot 0's
 * choice ends it at once: Rematch = the game's Fight Again (0x8000), anything else (or the 30 s) = Return to Character
 * Select (0x10). Unset (always, outside that launcher): nothing changes. Read once; the same answer on every blank.
 */
extern int Port_NetActive(void);
static s32 sNeDemo __attribute__((section(".porthst"))) = -1;
static s32 ne_demo(void) {
    if (sNeDemo < 0) {
        char *e = getenv("BT3_TEST_AWARDS_LOCAL");
        sNeDemo = e != 0 && e[0] == '1' && e[1] == 0;
    }
    return sNeDemo && Port_NetMeshCopies() != NE_SLOTS && !Port_NetActive();
}
/* The end menu runs: the session of 4 (or the test above). */
static s32 ne_mesh(void) {
    return Port_NetMeshCopies() == NE_SLOTS || ne_demo();
}
/* This copy's player's slot. */
static s32 ne_me(void) {
    return ne_demo() ? 0 : Port_NetMe() & 3;
}

static s32 ne_gone(s32 k) {
    Pad *p = PAD_AT(k);
    if (ne_demo()) {
        return 0;
    }
    return p->data[16] == 0x5A && p->data[17] == 0xA5; /* gs/net.c kGonePad */
}

static s32 ne_leave(s32 pick) {
    return pick == NE_SEARCH || pick == NE_BACK || pick == NE_GONE;
}

/* (part lobbyfull) Slot k is a code lobby's CPU / empty place: nobody chooses there (it neither stays nor leaves). */
extern int Port_NetSlotKind(int g);
static s32 ne_absent(s32 k) {
    return !ne_demo() && Port_NetSlotKind(k) > 0;
}

/* (part randsel) This session is a code lobby's (the menu's Lobby; ranked / quick: not). */
static s32 ne_lobby(void) {
    extern int Port_NetLobbySession(void);
    return !ne_demo() && Port_NetLobbySession();
}

/* (part 294b) The match's cap of fights is reached: only Back to Online Menu is offered. */
static s32 ne_capped(void) {
    s32 cap = Port_NetSessionRule(9);
    return cap > 0 && sNE.played >= cap;
}

/* (part 294b) The items offered now and how many: the four; the two leaves once somebody left; Back to Online Menu alone
   once the cap of fights is reached. */
static const s32 *ne_items(s32 stays, s32 *count) {
    static const s32 kStay[4] = {NE_REMATCH, NE_SELECT, NE_SEARCH, NE_BACK};
    static const s32 kLeave[2] = {NE_SEARCH, NE_BACK};
    static const s32 kLast[1] = {NE_BACK};
    if (ne_capped()) {
        *count = 1;
        return kLast;
    }
    *count = stays ? 4 : 2;
    return stays ? kStay : kLeave;
}

/* Rematch and Character Select still on offer for everybody. */
static s32 ne_stays(void) {
    s32 k;
    if (ne_capped()) {
        return 0;
    }
    for (k = 0; k < NE_SLOTS; k++) {
        if (ne_leave(sNE.pick[k]) && !ne_absent(k)) {
            return 0;
        }
    }
    return 1;
}

/* (part G-T2) Slot k is looking at the end-of-fight awards (not at the menu): game state, the same on every copy (the
   view decides which buttons count). */
static s32 ne_awards_shown(s32 k) {
    s32 v = sNE.view >> (2 * k) & 3;
    return v == 2 || (v == 0 && sNE.frames < NE_AWARDS_SECONDS * NE_FRAMES_PER_SECOND);
}

s32 PortNetEnd_On(void) {
    return ne_mesh() && sNE.on;
}

/*
 * (part 266) A PLAYER WHO LEAVES IN THE MIDDLE OF A FIGHT (ONLINE_DECISIONS.md: "si alguien se va, CONTINUA LA CPU con su
 * luchador; si se van los 2 de un equipo, pierden y ganan los que no se fueron"). The trigger is the "gone" pad of part 237
 * (gs/net.c: from the blank the leaver told on, the same on every copy, rolled back like any input), so everything here is
 * GAME STATE computed alike on the copies that stay:
 *  - PortNetEnd_FightFrame (btl_ai_mgr.c, once a fight frame while the AI runs): a fighter played on a slot whose pad is
 *    gone is handed to the game's own CPU AI from that frame on (its input injected, its AI work reset and set to level
 *    NL_CPU_LEVEL = CpuLevel_FromSetting(2), the game's "Normal" COM level and its default setting: never a copy's save).
 *  - PortNetEnd_ForfeitWinner (btl_seq.c BtlSeq_CheckBattleEnd): once every slot of a team is gone, that team loses: the
 *    game's own K.O. result for the other team (winner, reason K.O.), the same flow as a knock-out.
 *  - Who left and when (for the session's report to the server, later): PortNetEnd_LeftAt.
 * Nobody gone (every session that ends as before, and every fight outside a session of 4): nothing of this runs.
 */
#define NL_CPU_LEVEL 13
static struct {
    s32 cpuFrame[NE_SLOTS];   /* the fight frame the CPU took slot k's fighter (0: never) */
    s32 forfeitTeam;          /* the team that lost because both its players left (0 / 1), -1 none */
    s32 forfeitFrame;
    s32 lobbyFade;            /* (part lobbyfull) the fight frame a code lobby's player left (the fade began), 0 none */
    s32 lobbyGone;            /* (part randsel) the slot whose leave sent everybody back */
    s32 askWhat, askBy, askFrame, askDone; /* (part randsel) a lobby fight's "everybody to ...": 1 the room, 2 the select; who; when */
} sNL = {{0, 0, 0, 0}, -1, 0, 0, -1, 0, -1, 0, 0};

/* (part randsel) Who asked the lobby fight's "everybody to ..." (-1 none) and where to (1 the room, 2 the select): the
   online menu says it in the room, the fight's notice line while the screen fades. */
s32 PortNetEnd_LobbyAsk(s32 *what) {
    if (what != NULL) {
        *what = sNL.askWhat;
    }
    return sNL.askWhat != 0 ? sNL.askBy : -1;
}
/* (the log lines only: said once each, also from a blank run again; host memory, never the game's state) */
static s32 sNlSaid[NE_SLOTS + 1] __attribute__((section(".porthst")));

extern s32 BtlChar_GetCount(void), BtlChar_GetFrame(void), BtlChar_PortRecCtrl(s32 i), BtlChar_PortToCpu(s32 i);
extern int Bt3TagTeam_Team(int f), Bt3TagTeam_Absent(int f);
extern void BtlAiMgr_ResetSide(s32 side), BtlAiMgr_SetLevel(s32 side, s32 cpuLevel);
extern unsigned Port_NetSessionGoneAt(int slot);
extern int Port_NetSessionGoneWhy(int slot);              /* (part 284) gs/net.c: why slot k left */
extern const char *Port_NetSessionGoneWhyName(int slot);
extern int gPortResim;

void PortNetEnd_FightFrame(void) {
    s32 f;
    if (Port_NetMeshCopies() != NE_SLOTS) {
        return;
    }
    {   /* (testing, the launcher) BT3_NET_LEAVE_FRAME=<fight frame>: this copy's player leaves at that fight frame (only
           this copy's network side is told: gs/net.c Port_NetSessionLeave; the game's state is not touched here) */
        char *e = getenv("BT3_NET_LEAVE_FRAME");
        if (e != 0 && BtlChar_GetFrame() >= atoi(e)) {
            Port_NetSessionLeave(2);
        }
    }
    {   /* (part lobbyfull) A CODE LOBBY: a player who leaves = everybody back to the lobby with a fade (ONLINE_DECISIONS.md, 13
           and 2026-11-25: "si se va un jugador, se vuelve a la lobby con un fade"), not the CPU of ranked / quick match. The
           gone pad is the same input on every copy: the fade (the battle's own, slot 2) starts at the same fight frame on all
           of them; ~1 s later each copy leaves the session (Back to Online Menu), so everybody is back at Lobby. */
        extern int Port_NetLobbySession(void);
        extern void Fade_Start(s32 idx, s32 dir, f32 seconds);
        if (Port_NetLobbySession()) {
            s32 k, gone = -1;
            for (k = 0; k < NE_SLOTS; k++) {
                if (!ne_absent(k) && ne_gone(k)) {
                    gone = k;
                }
            }
            if (gone >= 0 && sNL.lobbyFade == 0) {
                sNL.lobbyFade = BtlChar_GetFrame() > 0 ? BtlChar_GetFrame() : 1;
                sNL.lobbyGone = gone;
                Fade_Start(2, 0 /* FADE_OUT */, 1.0f);
                if (!gPortResim) {
                    printf("bt3: netleave: fight frame %d: slot %d left the lobby's fight: fade, then everybody back to the lobby%c", (int)BtlChar_GetFrame(),
                           (int)gone, 10);
                }
            }
            {   /* (part randsel; the owner: "los jugadores deberian poder elegir todos volver a la seleccion de personajes o volver
                   a la lobby y que se corte la partida con un fade"; "lo elige un solo jugador, avisa quien fue a todos y vuelve
                   ... para todos") A player's pause menu sends "everybody to the room / to the select" in his slot's input
                   (port/src/spec_menu.c: the pressure bytes 0x6B / 0x6C + 0xA5, as the gone pad's mark): the same input on every
                   copy, so the same fight frame everywhere: the battle's fade, and ~1 s later either every copy leaves back to
                   the SAME room or the battle ends to the character select (the game's own pause-menu way, 0x10). */
                s32 k, fr = BtlChar_GetFrame();
                if (sNL.askWhat != 0 && fr < sNL.askFrame) {
                    sNL.askWhat = 0; /* (a new fight of the session) */
                    sNL.askDone = 0;
                }
                for (k = 0; k < NE_SLOTS && sNL.askWhat == 0 && sNL.lobbyFade == 0; k++) {
                    Pad *p = PAD_AT(k);
                    if (!ne_absent(k) && p->data[17] == 0xA5 && (p->data[16] == 0x6B || p->data[16] == 0x6C)) {
                        sNL.askWhat = p->data[16] == 0x6C ? 2 : 1;
                        sNL.askBy = k;
                        sNL.askFrame = fr > 0 ? fr : 1;
                        sNL.askDone = 0;
                        Fade_Start(2, 0 /* FADE_OUT */, 1.0f);
                        if (!gPortResim) {
                            printf("bt3: netleave: fight frame %d: slot %d asks everybody %s: fade%c", (int)fr, (int)k,
                                   sNL.askWhat == 2 ? "to the character select" : "back to the lobby", 10);
                        }
                    }
                }
                if (sNL.askWhat != 0) {
                    Port_NetLobbyAskNote(sNL.askBy, sNL.askWhat == 2 ? 2 : 1); /* (who: noted on a frame run for real) */
                }
                if (sNL.askWhat != 0 && fr - sNL.askFrame >= 36) {
                    if (sNL.askWhat == 1) {
                        Port_NetSessionLeaveLobby();
                    } else if (!sNL.askDone) {
                        sNL.askDone = 1;
                        BattleResult_Set(BTL_RESULT_ABORT, 0x10); /* (the character select, as the end menu's / the game's) */
                    }
                }
            }
            if (sNL.lobbyFade != 0) {
                Port_NetLobbyAskNote(sNL.lobbyGone, 4); /* (part randsel: who, said in the room; a frame run for real) */
            }
            if (sNL.lobbyFade != 0 && BtlChar_GetFrame() - sNL.lobbyFade >= 36) {
                Port_NetSessionLeaveLobby(); /* (part randsel: back to the SAME room) */
            }
        }
    }
    for (f = 0; f < BtlChar_GetCount() && f < NE_SLOTS; f++) {
        s32 c = BtlChar_PortRecCtrl(f), k = c & 0xFF;
        if (c < 0 || (c & 0x100) || Bt3TagTeam_Absent(f) || k >= NE_SLOTS || !ne_gone(k)) {
            continue;
        }
        if (BtlChar_PortToCpu(f)) {
            BtlAiMgr_ResetSide(f);
            BtlAiMgr_SetLevel(f, NL_CPU_LEVEL);
            sNL.cpuFrame[k] = BtlChar_GetFrame() > 0 ? BtlChar_GetFrame() : 1;
            if (!sNlSaid[k]) {
                sNlSaid[k] = 1;
                printf("bt3: netleave: fight frame %d: slot %d has left (from blank %u, %s): the CPU takes fighter %d (team %d), level %d%c",
                       (int)BtlChar_GetFrame(), (int)k, Port_NetSessionGoneAt(k), Port_NetSessionGoneWhyName(k), (int)f, Bt3TagTeam_Team(f),
                       NL_CPU_LEVEL, 10);
            }
        }
    }
}

/* The winner's result flag (BTL_RESULT_WIN_P1 / P2) when every player of one team has left, else 0. */
s32 PortNetEnd_ForfeitWinner(void) {
    s32 t, f, players[2] = {0, 0}, gone[2] = {0, 0};
    extern int Port_NetLobbySession(void);
    if (Port_NetMeshCopies() != NE_SLOTS || Port_NetLobbySession()) { /* (part lobbyfull: a lobby goes back to the lobby instead) */
        return 0;
    }
    for (f = 0; f < BtlChar_GetCount() && f < NE_SLOTS; f++) {
        s32 k = f; /* (slot f plays fighter f: port_ttmenu.c PortTt_TeamBattle) */
        t = Bt3TagTeam_Team(f);
        if (Bt3TagTeam_Absent(f) || t < 0 || t > 1) {
            continue;
        }
        players[t]++;
        gone[t] += ne_gone(k);
    }
    for (t = 0; t < 2; t++) {
        if (players[t] > 0 && gone[t] == players[t] && !(players[1 - t] > 0 && gone[1 - t] == players[1 - t])) {
            if (sNL.forfeitTeam != t) {
                sNL.forfeitTeam = t;
                sNL.forfeitFrame = BtlChar_GetFrame();
                if (!sNlSaid[NE_SLOTS]) {
                    sNlSaid[NE_SLOTS] = 1;
                    printf("bt3: netleave: fight frame %d: both players of team %d have left: team %d wins (the K.O. result)%c",
                           (int)BtlChar_GetFrame(), (int)t, (int)(1 - t), 10);
                }
            }
            return t == 0 ? BTL_RESULT_WIN_P2 : BTL_RESULT_WIN_P1;
        }
    }
    return 0;
}

/* (part 266b, drawing only: src/menu/port_tbo.c PortTbo_PartnerLeftSign) Fight frames since the CPU took THIS copy's
   player's partner (slot me ^ 2: the leaders 0 / 1, the partners 2 / 3), -1 when it did not or the fight's end menu is up.
   Reads the game's state only; never the rival's leave nor this player's own. */
s32 PortNetEnd_PartnerLeftAge(void) {
    s32 me, at;
    if (Port_NetMeshCopies() != NE_SLOTS || sNE.on) {
        return -1;
    }
    me = Port_NetMe() & 3;
    at = sNL.cpuFrame[me ^ 2];
    if (at == 0 || ne_gone(me) || BtlChar_GetFrame() < at) {
        return -1;
    }
    return BtlChar_GetFrame() - at;
}

/* For the session's result (the report to BTLeague, later): the first blank slot k did not play (0: played to the end),
   the fight frame the CPU took its fighter (0: none) and the team that lost by leaving (-1 none). */
unsigned PortNetEnd_LeftAt(s32 k, s32 *cpuFrame, s32 *forfeitTeam) {
    if (cpuFrame != 0) {
        *cpuFrame = k >= 0 && k < NE_SLOTS ? sNL.cpuFrame[k] : 0;
    }
    if (forfeitTeam != 0) {
        *forfeitTeam = sNL.forfeitTeam;
    }
    return Port_NetSessionGoneAt(k);
}

/* (part 276, port/src/bt3_matchstats.c: the summary's end kind) The team that lost because both its players left, -1
   none (also outside a session of 4). Reads only. */
s32 PortNetEnd_ForfeitTeam(void) {
    return Port_NetMeshCopies() == NE_SLOTS ? sNL.forfeitTeam : -1;
}
/* (part 276, the summary's `cpu`) The fight frame the CPU took slot k's fighter (0: never, or outside a session of 4). */
s32 PortNetEnd_CpuFrame(s32 k) {
    return Port_NetMeshCopies() == NE_SLOTS && k >= 0 && k < NE_SLOTS ? sNL.cpuFrame[k] : 0;
}
/* (part 284) For the same report: why slot k left (gs/net.c Port_NetSessionGoneWhy: 1 Find Another Match, 2 Back to Online
   Menu, 3 Surrender in his own pause menu, 4 his program ended / window closed; 0 still here). Not the game's state: the
   reason comes with the leave notice (every copy that saw the slot go has it); a leave in a fight is the one the
   abandonment rule is about (PortNetEnd_LeftAt's cpuFrame != 0, or his team's forfeit). */
s32 PortNetEnd_LeftWhy(s32 k) {
    return Port_NetSessionGoneWhy(k);
}

static void ne_friend_frame(void); /* (part friends) */
/* btl_seq.c BtlSeqEnd_Update, once a fight frame while the battle's end state runs its menu: 1 = the session of 4 (this
   file handled the frame: the game's result menu is not run), 0 = elsewhere. The battle ends (BattleResult_Set) when the
   four chose to stay; a player who leaves is left to his copy (gs/net.c). */
s32 PortNetEnd_Frame(void) {
    s32 k, stays, all, anySelect, count, me, silent;
    const s32 *list;

    if (!ne_mesh()) {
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
        sNE.view = 0;
        sNE.lobbyBack = 0; /* (part randsel) */
        sNE.played++;
        for (k = 0; k < NE_SLOTS; k++) {
            sNE.cur[k] = 0;
            sNE.pick[k] = ne_gone(k) ? NE_GONE : NE_NONE;
        }
        printf("bt3: netend: blank %u: fight %d of the session over%s: each player's own menu%c", gPortVBlanks, (int)sNE.played,
               Port_NetSessionRule(7) > 0 ? " (ranked series)" : "", 10);
        if (Port_NetSessionRule(9) > 0) { /* (part 294b) */
            printf("bt3: netend: cap of fights %d: %s%c", (int)Port_NetSessionRule(9),
                   ne_capped() ? "reached, the only item is Back to Online Menu" : "not reached", 10);
        }
        for (k = 0; k < NE_SLOTS; k++) { /* (part 266) the session's result: who left in the fight (for the report, later) */
            s32 cpuFrame, forfeit;
            unsigned at = PortNetEnd_LeftAt(k, &cpuFrame, &forfeit);
            if (at != 0 && !gPortResim) {
                printf("bt3: netleave: result: slot %d left from blank %u, the CPU played its fighter from fight frame %d (0: never)%s; why %d (%s)%c",
                       (int)k, at, (int)cpuFrame, forfeit == (k & 1) ? "; its team lost by leaving" : "", (int)PortNetEnd_LeftWhy(k),
                       Port_NetSessionGoneWhyName(k), 10);
            }
        }
    }
    if (sNE.result != 0) {
        return 1;
    }
    ne_friend_frame(); /* (part friends) Square: this copy's player only, host side (no game state) */
    for (k = 0; k < NE_SLOTS; k++) {
        if (sNE.pick[k] != NE_GONE && ne_gone(k)) {
            sNE.pick[k] = NE_GONE;
            printf("bt3: netend: frame %d slot %d has gone%c", (int)sNE.frames, (int)k, 10);
        }
    }
    stays = ne_stays();
    me = ne_me();
    silent = gPortSeSilent;
    for (k = 0; k < NE_SLOTS; k++) {
        Pad *p = PAD_AT(k);
        u32 press = ne_absent(k) ? 0 : p->gamePressed; /* (part lobbyfull) */
        /* (part 256) the game's menu sounds, asked for on the four copies alike (bank 1: 0 cursor, as the battle menu's
           BtlMenu_Update; 1 accept, as PauseMenu_Update's picked item; 2 a choice undone, as the select's "confirmation
           undone"); heard only for this copy's player: the others' with no volume, as the select of the session does */
        gPortSeSilent = k != me ? 1 : silent;
        if (!stays && (sNE.pick[k] == NE_REMATCH || sNE.pick[k] == NE_SELECT)) {
            sNE.pick[k] = NE_NONE; /* (somebody left: choose again between the two leaves) */
            sNE.cur[k] = 0;
        }
        if (press & (PADG_L1 | PADG_R1)) { /* (part G-T2) L1 / R1: this player switches between the awards and the menu */
            sNE.view = (sNE.view & ~(3 << (2 * k))) | ((ne_awards_shown(k) ? 1 : 2) << (2 * k));
            Snd_PlaySe(1, 0);
            printf("bt3: netend: blank %u frame %d slot %d: L1 / R1, now %s%c", gPortVBlanks, (int)sNE.frames, (int)k,
                   ne_awards_shown(k) ? "the awards" : "the menu", 10);
            continue;
        }
        if (ne_awards_shown(k)) {
            continue; /* (the menu's controls act only while it is shown) */
        }
        list = ne_items(stays, &count); /* (part 294b) */
        if (sNE.cur[k] >= count) {
            sNE.cur[k] = 0;
        }
        if (sNE.pick[k] == NE_NONE) {
            if (press & PADG_DOWN) {
                sNE.cur[k] = sNE.cur[k] + 1 >= count ? 0 : sNE.cur[k] + 1;
                Snd_PlaySe(1, 0);
            } else if (press & PADG_UP) {
                sNE.cur[k] = sNE.cur[k] - 1 < 0 ? count - 1 : sNE.cur[k] - 1;
                Snd_PlaySe(1, 0);
            } else if (press & PADG_CROSS) {
                sNE.pick[k] = list[sNE.cur[k]];
                Snd_PlaySe(1, 1);
                printf("bt3: netend: blank %u frame %d slot %d chose %d%c", gPortVBlanks, (int)sNE.frames, (int)k, (int)sNE.pick[k], 10);
            }
        } else if ((sNE.pick[k] == NE_REMATCH || sNE.pick[k] == NE_SELECT) && (press & (PADG_TRIANGLE | PADG_CIRCLE))) {
            sNE.pick[k] = NE_NONE;
            Snd_PlaySe(1, 2);
            printf("bt3: netend: frame %d slot %d took its choice back%c", (int)sNE.frames, (int)k, 10);
        }
    }
    gPortSeSilent = silent;
    if (stays && sNE.frames == 90 && getenv("BT3_TEST_NETEND_REMATCH") != NULL) {
        /* (part tv15, testing: the TV's series of 3 fights without a person) BT3_TEST_NETEND_REMATCH=1 on EVERY copy (and on
           a replay of the session): at the menu's frame 90 every player still choosing takes Rematch (the same on every copy) */
        for (k = 0; k < NE_SLOTS; k++) {
            if (!ne_absent(k) && sNE.pick[k] == NE_NONE) {
                sNE.pick[k] = NE_REMATCH;
                printf("bt3: netend: (test) frame %d slot %d: Rematch%c", (int)sNE.frames, (int)k, 10);
            }
        }
    }
    sNE.frames++;
    if (sNE.frames >= NE_SECONDS * NE_FRAMES_PER_SECOND) { /* time: whoever has not left leaves for the online menu */
        for (k = 0; k < NE_SLOTS; k++) {
            if (!ne_leave(sNE.pick[k]) && !ne_absent(k)) {
                sNE.pick[k] = ne_lobby() ? NE_SEARCH : NE_BACK; /* (part randsel: in a lobby everybody back to the lobby) */
            }
        }
        if (sNE.frames == NE_SECONDS * NE_FRAMES_PER_SECOND) {
            printf("bt3: netend: time is up: everybody still here leaves for the online menu%c", 10);
        }
    }
    if (ne_demo() && sNE.pick[me] != NE_NONE) { /* (part G-T2, testing: BT3_TEST_AWARDS_LOCAL, above) */
        sNE.result = sNE.pick[me] == NE_REMATCH ? 0x8000 : 0x10;
        printf("bt3: netend: (BT3_TEST_AWARDS_LOCAL) frame %d: %s%c", (int)sNE.frames,
               sNE.result == 0x8000 ? "fight again" : "return to character select", 10);
        BattleResult_Set(BTL_RESULT_ABORT, sNE.result);
        sNE.on = 0;
        return 1;
    }
    if (ne_lobby()) { /* (part randsel; the owner: "en el menu final de una lobby tiene que decir 'back to the lobby' ... con que uno
                         elija vuelven todos") ONE player's Back to the Lobby (or the time) sends everybody back: the battle's fade on
                         every copy at the same frame (the picks are the network's: game state), then each copy leaves */
        extern void Fade_Start(s32 idx, s32 dir, f32 seconds);
        for (k = 0; k < NE_SLOTS && sNE.lobbyBack == 0; k++) {
            if (!ne_absent(k) && sNE.pick[k] == NE_SEARCH) {
                sNE.lobbyBack = sNE.frames > 0 ? sNE.frames : 1;
                sNE.lobbyBy = k;
                Fade_Start(2, 0 /* FADE_OUT */, 1.0f);
                printf("bt3: netend: frame %d slot %d: Back to the Lobby: everybody back to the lobby (fade)%c", (int)sNE.frames, (int)k, 10);
            }
        }
        if (sNE.lobbyBack != 0) {
            Port_NetLobbyAskNote(sNE.lobbyBy, 1); /* (who: noted on a frame run for real) */
            if (sNE.frames - sNE.lobbyBack >= 18) { /* (30 a second here: ~0.6 s, the fade's end) */
                Port_NetSessionLeaveLobby(); /* (part randsel: back to the SAME room) */
            }
            return 1;
        }
    }
    stays = ne_stays();
    all = 1;
    anySelect = 0;
    for (k = 0; k < NE_SLOTS; k++) {
        if (ne_absent(k)) {
            continue; /* (part lobbyfull) nobody chooses for a CPU / empty place */
        }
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
static s32 sNeFriendShow NE_HOST; /* (part friends) */
static void ne_friend_draw(s32 x0, s32 y1);
extern BtlMenu gPauseMenuVersus;
extern s32 BtlMenu_PortLive(void);
extern void BtlMenu_PortDrawMenu(BtlMenu *menu);

/* (part menus12; the owner: "Rematch", "Character Select", "Back to Online Menu", "Find Another Match" had no Spanish) a
   row's English text through the online menus' translation file (Port_TrLine, as the awards' aw_tr below), its
   accents (2- / 3-byte UTF-8) into the font's 16-bit letters. */
extern int Port_TrLine(const char *original, char *out, int size);
extern int Relay4_TagsJson(char *out, int size); /* (part menus12, L: gs/net_relay4.c) */
static const char *ne_tr(const char *english, char *buf, s32 size) {
    return english[0] != 0 && Port_TrLine(english, buf, size) ? buf : english;
}
static void ne_put(s32 row, const char *s) {
    char tr[160];
    const unsigned char *p = (const unsigned char *)ne_tr(s, tr, sizeof tr);
    s32 n = 0;
    while (*p != 0 && n < 95) {
        unsigned c = *p++;
        if (c >= 0xC0 && c < 0xE0 && *p) {
            c = ((c & 0x1F) << 6) | (*p++ & 0x3F);
        } else if (c >= 0xE0 && c < 0xF0 && p[0] && p[1]) {
            c = ((c & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F);
            p += 2;
        }
        sNeText[row][n++] = (u16)c;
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

/* (part friends) Square's "Add partner" (the friend request to the partner): its line, ne_friend_* at the end of the file. */
static s32 ne_friend_kind(void);
static s32 PortNetEnd_FriendPossible(void) {
    return ne_friend_kind() != 0;
}

static const char *ne_choice(s32 pick) {
    switch (pick) {
    case NE_REMATCH: return "Rematch";
    case NE_SELECT: return "Character Select";
    case NE_SEARCH: return ne_lobby() ? "Back to the Lobby" : "Find Another Match"; /* (part randsel: a code lobby) */
    case NE_BACK: return "Back to Online Menu";
    case NE_GONE: return "Left the match";
    }
    return "Choosing...";
}

static void ne_line(s32 row, const char *a, const char *b) {
    char line[96], ta[96], tb[96];
    s32 n = 0;
    a = ne_tr(a, ta, sizeof ta); /* (part menus12: each part translated, then put together; ne_put finds no line for it) */
    b = ne_tr(b, tb, sizeof tb);
    while (*a != 0 && n < 60) {
        line[n++] = *a++;
    }
    while (*b != 0 && n < 94) {
        line[n++] = *b++;
    }
    line[n] = 0;
    ne_put(row, line);
}

/*
 * (part G-T2) THE END-OF-FIGHT AWARDS ("etiquetas", decomp/tagteam_pc_port/TAGS_RECON.md "Parte G-T2"), the owner's design
 * (2026-11-27): a view of its own IN THE END MENU'S PLACE AND SIZE (a box of the same battle menu engine), shown first for
 * NE_AWARDS_SECONDS, then the menu as always; L1 / R1 switch between the two at any time (each player's view is game state,
 * sNE.view: the menu's buttons count only while it is shown); the menu's header with the 30 s clock shows in both; a hint
 * with the game's L1 / R1 pictures names the other view. The four players, this player's team first and his row marked,
 * each with ONE award: its name and a short phrase ("Mono  El que más agarres hizo"), no numbers, no title: the first of
 * port/src/bt3_tags.c's result (the rarest), which still computes up to the rules' maxPerPlayer, as the backend. Nicks are never translated; every other line goes through
 * the online menus' translation file (Port_TrLine: port/translations/port/en.json, pending/es.json).
 *
 * Computed ONCE per fight, the first time the menu is drawn (the summary closed blanks before, out of the rollback's
 * reach): host side only, from the summary's own text (Bt3MatchStats_Json) and the rules of PortNetEnd_AwardRules. A player
 * who left the session (gone at that moment, or his fighter played by the CPU: the summary's cpu) gets none. Nothing here is
 * the game's state; nothing of the game is written.
 *
 * THE WORKER'S RULES (C-T + G-T2b; part menus12, L, replaced the setter PortNetEnd_SetAwardRules): the rules the
 * meeting point sent in its `start` message (gs/net_relay4.c Relay4_TagsJson, frozen for the session; the copies declare
 * the hello's caps "tags"), taken once per fight by aw_rules_take and checked by Bt3Tags_ParseWire; none or not usable =
 * the build's default table gBt3TagRulesDefault (port/src/bt3_tags_table.c). A rule whose id has no phrase below is skipped for the
 * player's next award; none known: its id as a name.
 */
#include "bt3_tags.h"
extern int Bt3MatchStats_Ready(void);
extern int Bt3MatchStats_Json(char *out, int size);
extern int Bt3MatchStats_Fighter(int i, int *team, int *c0, int *cpu);
extern const char *Bt3HudInfo_Name(int f);
extern int Port_TrLine(const char *original, char *out, int size);
extern int sprintf(char *dst, const char *fmt, ...);

#define AW_ROWS 12  /* 4 players x (nick, award name, phrase) */
#define AW_CH 72
#define AW_LINES 20 /* the lines drawn: the header, per player a bullet, a nick, a name and a phrase, the hint */

static struct {
    s32 key;  /* the fight (sNE.played) the awards are of; 0 none */
    s32 n;
    s32 slot[NE_SLOTS], left[NE_SLOTS];
    Bt3TagSlot out[NE_SLOTS];
} sAw NE_HOST;
static char sAwJson[4096] NE_HOST;
static u16 sAwText[AW_ROWS][AW_CH] NE_HOST;
static u16 sAwBullet[2] NE_HOST;
static u16 sAwHint[AW_CH] NE_HOST;
static BtlPortText sAwLine[AW_LINES] NE_HOST;
static s32 sAwSaid NE_HOST;


static s32 sAwWireOn NE_HOST; /* (part menus12, L) 1: this fight's rules are the meeting point's (sAwWire, below) */
static Bt3TagRules sAwWire NE_HOST;

const Bt3TagRules *PortNetEnd_AwardRules(void) {
    /* (part menus12, L: two ifs, no pointer ?: here: a select of 4-byte pointers that the ptr32 pass cannot lower) */
    if (sAwWireOn) {
        return &sAwWire;
    }
    return &gBt3TagRulesDefault;
}

/* Each award's name (TAGS_RECON.md section 1, the web's too) and its short phrase, in English: the translation file's keys
   (port/translations/port/en.json; the Spanish in pending/es.json). */
static const struct {
    const char *id, *name, *say;
} kAwSay[] = {
    {"contra", "Counter Master", "The one who landed the most Z-Counters"},
    {"intocable", "Untouchable", "The one who barely got hit"},
    {"bateria", "Low Battery", "The one who ran out of ki the most"},
    {"fenix", "Phoenix", "Came back to life and won"},
    {"rematador", "Finisher", "The one who finished off the most rivals"},
    {"companero", "Best Partner", "The one who helped his partner the most"},
    {"samaritano", "Good Samaritan", "The one who revived his partner"},
    {"metamorfo", "Shapeshifter", "The one who transformed the most"},
    {"fantasma", "Ghost", "The one who vanished the most"},
    {"pegajoso", "Sticky", "The one who stuck closest to his rival"},
    {"showman", "Showman", "The one who threw an Ultimate"},
    {"mono", "Monkey", "The one who grabbed the most"},
    {"aplanadora", "Steamroller", "The one who dealt the most damage"},
    {"cargador", "Charger", "The one who reached Sparking the most"},
    {"escudo", "Human Shield", "The one who guarded the most"},
    {"francotirador", "Sniper", "The one who shot the most from afar"},
    {"ametralladora", "Machine Gun", "The one who fired the most ki blasts"},
    {"supers", "Super King", "The one who used the most supers"},
    {"iman", "Punching Bag", "The one who took the most hits"},
};

static s32 aw_same(const char *a, const char *b) {
    while (*a != 0 && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static const char *aw_tr(const char *english, char *buf, s32 size) {
    return Port_TrLine(english, buf, size) ? buf : english;
}

/* UTF-8 into the font's 16-bit letters (as port/src/spec_menu.c put_text). */
static void aw_put(u16 *dst, const char *s) {
    const unsigned char *p = (const unsigned char *)s;
    s32 n = 0;
    while (*p && n < AW_CH - 1) {
        unsigned c = *p++;
        if (c >= 0xC0 && c < 0xE0 && *p) {
            c = ((c & 0x1F) << 6) | (*p++ & 0x3F);
        } else if (c >= 0xE0 && c < 0xF0 && p[0] && p[1]) {
            c = ((c & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F);
            p += 2;
        }
        dst[n++] = (u16)(c == '<' ? '(' : c == '>' ? ')' : c);
    }
    dst[n] = 0;
}

/* (part menus12, L) The rules of this online session: the meeting point's (start.tags, gs/net_relay4.c), checked by
   bt3_tags.c; none, or not usable = the build's table. Taken once per fight, with its awards. */
static char sAwWireStr[8192] NE_HOST;
static char sAwWireJson[16384] NE_HOST;
static void aw_rules_take(void) {
    s32 n = Relay4_TagsJson(sAwWireJson, (int)sizeof sAwWireJson);
    sAwWireOn = n > 0 && Bt3Tags_ParseWire(sAwWireJson, n, &sAwWire, sAwWireStr, (int)sizeof sAwWireStr);
    if (n > 0 && !sAwWireOn) {
        printf("bt3: awards box: the meeting point's rules are not usable: the build's table%c", 10);
    }
}

/* (part fixa13; the owner, 2026-12-02 with friends: "pasó muchas veces que cuando terminábamos una partida, en lugar de decir
   las etiquetas del final decía 'se ha desconectado' en algunos jugadores sin que se hayan desconectado realmente") The
   awards were kept by the fight's number alone (sNE.played, game state: 1 again in every new session), and they are host
   memory that outlives the session: fight 1 of the next session (Back to the Lobby, start again: a new session, its fight 1)
   found sAw.key == 1 and showed the LAST session's box: its slots, its awards, and its "left" marks (a code lobby's CPU
   place, a player who had left then) on players of this session who never left. Now the session counts too
   (gs/net.c Port_NetSessionsEnded: one more at every session's end, host side). */
extern int Port_NetSessionsEnded(void);
static s32 sAwSess NE_HOST = -1;
static s32 aw_fresh(void) {
    return sAw.key == sNE.played && sAwSess == Port_NetSessionsEnded();
}

/* The awards of this fight's summary, once per fight (see above). */
static void aw_compute(void) {
    Bt3TagPlayer pl[NE_SLOTS];
    s32 k, len, n = 0, team, c0, cpu;
    const Bt3TagRules *r;
    if (aw_fresh() || Bt3MatchStats_Ready() == 0) {
        return;
    }
    aw_rules_take();
    r = PortNetEnd_AwardRules();
    len = Bt3MatchStats_Json(sAwJson, sizeof sAwJson);
    if (len < 0) {
        return;
    }
    for (k = 0; k < NE_SLOTS; k++) {
        if (Bt3MatchStats_Fighter(k, &team, &c0, &cpu)) {
            sAw.slot[n] = k;
            /* (part lobbyfull: a lobby's CPU gets no awards) (part fixa13: 1 = this player left, 2 = a code lobby's CPU / empty
               place, which never left: no award and no "Left the match" either, the dash of "no award") */
            sAw.left[n] = ne_gone(k) || cpu > 0 ? 1 : ne_absent(k) ? 2 : 0;
            pl[n].slot = k;
            pl[n].left = sAw.left[n] != 0;
            n++;
        }
    }
    sAw.n = Bt3Tags_Evaluate(r, sAwJson, len, pl, n, sAw.out);
    sAw.key = sNE.played;
    sAwSess = Port_NetSessionsEnded();
    for (k = 0; k < sAw.n; k++) {
        char line[300];
        s32 a, at = sprintf(line, "bt3: awards box: fight %d (rules v%d): slot %d%s:", (int)sNE.played, r->version, (int)sAw.slot[k],
                            sAw.left[k] == 1 ? " (left: none)" : sAw.left[k] ? " (a CPU / empty place: none)" : "");
        for (a = 0; a < sAw.out[k].nAwards && at < 240; a++) {
            at += sprintf(line + at, " %s %d", r->tags[sAw.out[k].awards[a].rule].id, (int)sAw.out[k].awards[a].value);
        }
        if (sAw.out[k].nAwards == 0) {
            at += sprintf(line + at, " -");
        }
        if (!sAw.left[k] && sAw.out[k].nAwards > 0) {
            sprintf(line + at, " (shown: %s)", r->tags[sAw.out[k].awards[0].rule].id);
        }
        printf("%s%c", line, 10);
    }
}

/* The first letter of `cands` the menu's font has (the bullet, the dash of "no award"), else `last`. */
static u16 aw_glyph(const u16 *cands, s32 n, u16 last) {
    s32 i;
    for (i = 0; i < n; i++) {
        if (BtlMenu_PortHasGlyph(cands[i])) {
            return cands[i];
        }
    }
    return last;
}

/* The L1 / R1 hint: the game's own button pictures (the font's "<PAD=...>" tag, fullwidth letters as the skill list's)
   and the name of the other view. */
static void aw_hint(u16 *dst, s32 toAwards) {
    static const u16 kIcons[] = {'<', 'P', 'A', 'D', '=', 0xFF2C, 0xFF11, '>', '<', 'P', 'A', 'D', '=', 0xFF32, 0xFF11, '>', ' ', 0};
    char tr[200];
    s32 n = 0;
    while (kIcons[n] != 0) {
        dst[n] = kIcons[n];
        n++;
    }
    aw_put(dst + n, aw_tr(toAwards ? "Highlights" : "Menu", tr, sizeof tr));
}

/* (part G-T2) The awards, in the end menu's own place and size: its box (x0, y0, w, h), its header row (the time left, as
   the menu has it: `head`), the four players, and the L1 / R1 hint at the foot. */
static void ne_awards_draw(s32 me, s32 x0, s32 y0, s32 w, s32 h, u16 *head) {
    static const u16 kBullet[3] = {0x25CF, 0x25A0, 0x2022}, kDash[2] = {0x2014, 0x2013};
    const Bt3TagRules *r = PortNetEnd_AwardRules();
    s32 order[NE_SLOTS], no = 0, i, j, t, nl = 0, gapAt = -1, myTeam, teams[2], padX, padY, bulletW = 0, nameW[NE_SLOTS];
    s32 split = 0, top, lines;
    f32 s, menuScale, pitch;
    char tr[200], line[260];

    aw_compute();
    menuScale = gPauseMenuVersus.scale > 0.0f ? gPauseMenuVersus.scale : 1.0f;
    padX = gPauseMenuVersus.padX;
    padY = gPauseMenuVersus.padY;
    if (aw_fresh()) {
        myTeam = Bt3TagTeam_Team(me);
        myTeam = myTeam == 0 || myTeam == 1 ? myTeam : (me & 1);
        teams[0] = myTeam;
        teams[1] = 1 - myTeam;
        for (j = 0; j < sAw.n; j++) { /* the players: me, my team, then the other team */
            if (sAw.slot[j] == me) {
                order[no++] = j;
            }
        }
        for (t = 0; t < 2; t++) {
            for (j = 0; j < sAw.n; j++) {
                if (sAw.slot[j] != me && Bt3TagTeam_Team(sAw.slot[j]) == teams[t] && no < NE_SLOTS) {
                    order[no++] = j;
                }
            }
        }
    }
    sAwBullet[0] = aw_glyph(kBullet, 3, '*');
    sAwBullet[1] = 0;
    /* the letters: per player [3i] his nick, [3i + 1] his award's name, [3i + 2] its phrase */
    for (i = 0; i < no; i++) {
        const char *nick = Bt3HudInfo_Name(sAw.slot[order[i]]);
        char def[4];
        u16 *name = sAwText[3 * i + 1], *say = sAwText[3 * i + 2];
        j = order[i];
        if (gapAt < 0 && i > 0 && Bt3TagTeam_Team(sAw.slot[j]) == teams[1]) {
            gapAt = i;
        }
        if (nick == 0 || nick[0] == 0) { /* (no name known: P1..P4, the end menu's own) */
            def[0] = 'P';
            def[1] = (char)('1' + sAw.slot[j]);
            def[2] = 0;
            nick = def;
        }
        if (sAw.slot[j] == me) {
            sprintf(line, aw_tr("%s (you)", tr, sizeof tr), nick);
        } else {
            sprintf(line, "%s", nick);
        }
        aw_put(sAwText[3 * i], line);
        name[0] = say[0] = 0;
        if (sAw.left[j] == 1) {
            aw_put(say, aw_tr("Left the match", tr, sizeof tr));
        } else if (sAw.left[j] != 0 || sAw.out[j].nAwards == 0) {
            say[0] = aw_glyph(kDash, 2, '-');
            say[1] = 0;
        } else {
            /* the rarest award this build has a name and phrase for (bt3_tags.c's order); (part menus12, L) a rule of the
               server's that this build does not know is skipped for the next one; none known: the first one's id as a
               name ("new_rule" -> "New rule"), without a phrase */
            const char *id = r->tags[sAw.out[j].awards[0].rule].id;
            s32 q = (s32)(sizeof kAwSay / sizeof kAwSay[0]), a;
            for (a = 0; a < sAw.out[j].nAwards && q == (s32)(sizeof kAwSay / sizeof kAwSay[0]); a++) {
                const char *ida = r->tags[sAw.out[j].awards[a].rule].id;
                for (q = 0; q < (s32)(sizeof kAwSay / sizeof kAwSay[0]) && !aw_same(kAwSay[q].id, ida); q++) {
                }
            }
            if (q < (s32)(sizeof kAwSay / sizeof kAwSay[0])) {
                aw_put(name, aw_tr(kAwSay[q].name, tr, sizeof tr));
                aw_put(say, aw_tr(kAwSay[q].say, tr, sizeof tr));
            } else {
                char nice[32];
                s32 c;
                for (c = 0; c < 31 && id[c] != 0; c++) {
                    nice[c] = id[c] == '_' ? ' ' : (c == 0 && id[c] >= 'a' && id[c] <= 'z') ? (char)(id[c] - 32) : id[c];
                }
                nice[c] = 0;
                aw_put(name, nice);
            }
        }
    }
    aw_hint(sAwHint, 0);
    /* the scale: the largest (0.8 of the menu's down to 0.5) at which each player's award name and phrase fit on one row
       (else the phrase goes on a row of its own) and every row fits the box's height (the header keeps the menu's row) */
    for (s = menuScale * 0.8f;; s -= 0.05f) {
        s32 inner = w - 2 * padX, fits = 1;
        bulletW = BtlMenu_PortTextWidth(sAwBullet, s) + (s32)(8 * s);
        for (split = 0; split < 2; split++) {
            fits = 1;
            for (i = 0; i < no; i++) {
                s32 wn = BtlMenu_PortTextWidth(sAwText[3 * i + 1], s), ws = BtlMenu_PortTextWidth(sAwText[3 * i + 2], s);
                nameW[i] = wn;
                if (bulletW + BtlMenu_PortTextWidth(sAwText[3 * i], s) > inner ||
                    (!split && bulletW + wn + (wn > 0 ? (s32)(14 * s) : 0) + ws > inner) || (split && bulletW + (wn > ws ? wn : ws) > inner)) {
                    fits = 0;
                }
            }
            if (fits) {
                break;
            }
        }
        split = split > 1 ? 1 : split;
        lines = no * (split ? 3 : 2) + 1; /* (+ the hint) */
        pitch = 24 * s;
        if ((fits && 42 + pitch * lines + (no - 1) * 8 * s + (gapAt > 0 ? 10 * s : 0) <= h - 2 * padY) || s < 0.55f) {
            break;
        }
    }
    {   /* a short menu (one item once the cap of fights is reached, two once somebody left): when even the smallest scale
           does not fit its height, the box grows (same width, same centre) rather than letting a line out of it */
        s32 need = 2 * padY + 42 + (s32)(pitch * lines + (no - 1) * 8 * s + (gapAt > 0 ? 10 * s : 0)) + 4;
        if (need > h) {
            y0 -= (need - h) / 2;
            h = need;
        }
    }
    top = y0 + padY;
    {   /* the header: the menu's own row (its orange, centred, the time left) */
        BtlPortText *L = &sAwLine[nl++];
        L->text = head;
        L->x = x0 + w / 2;
        L->y = top + 0xE;
        L->scale = menuScale;
        L->align = 1;
        L->r = 0xFF, L->g = 0xB0, L->b = 0x40;
    }
    for (i = 0; i < no && nl + 4 <= AW_LINES; i++) {
        s32 y = top + 42 + (s32)(pitch * i * (split ? 3 : 2) + s * (8 * i + (gapAt > 0 && i >= gapAt ? 10 : 0))), tm, x = x0 + padX + bulletW;
        BtlPortText *L;
        j = order[i];
        tm = Bt3TagTeam_Team(sAw.slot[j]);
        L = &sAwLine[nl++]; /* the bullet, in the team's colour (A red, B blue) */
        L->text = sAwBullet;
        L->x = x0 + padX;
        L->y = y;
        L->scale = s;
        L->align = 0;
        if (tm == 1) {
            L->r = 0x40, L->g = 0x9C, L->b = 0xFF;
        } else {
            L->r = 0xFF, L->g = 0x5A, L->b = 0x3C;
        }
        L = &sAwLine[nl++]; /* the nick: mine in the menu's cursor yellow, the others' white */
        L->text = sAwText[3 * i];
        L->x = x;
        L->y = y;
        L->scale = s;
        L->align = 0;
        if (sAw.slot[j] == me) {
            L->r = 0xF4, L->g = 0xFF, L->b = 0x3F;
        } else {
            L->r = 0xFF, L->g = 0xFF, L->b = 0xFF;
        }
        L = &sAwLine[nl++]; /* the award's name, in the menu's orange */
        L->text = sAwText[3 * i + 1];
        L->x = x;
        L->y = y + (s32)pitch;
        L->scale = s;
        L->align = 0;
        L->r = 0xFF, L->g = 0xC8, L->b = 0x60;
        L = &sAwLine[nl++]; /* its phrase, in the menu's blue (grey: none / left), right of the name or under it */
        L->text = sAwText[3 * i + 2];
        L->x = split || nameW[i] == 0 ? x : x + nameW[i] + (s32)(14 * s);
        L->y = y + (s32)(pitch * (split && nameW[i] > 0 ? 2 : 1));
        L->scale = s;
        L->align = 0;
        if (sAw.left[j] || sAw.out[j].nAwards == 0) {
            L->r = 0x98, L->g = 0x98, L->b = 0x98;
        } else {
            L->r = 0x89, L->g = 0xC3, L->b = 0xE5;
        }
    }
    if (nl < AW_LINES) { /* the hint, at the foot */
        BtlPortText *L = &sAwLine[nl++];
        L->text = sAwHint;
        L->x = x0 + padX;
        L->y = y0 + h - padY - (s32)(26 * s);
        L->scale = s;
        L->align = 0;
        L->r = 0xD0, L->g = 0xD0, L->b = 0xD0;
    }
    if (sAwSaid != sNE.played && aw_fresh()) { /* (once a fight: the layout, for the tests' logs) */
        sAwSaid = sNE.played;
        printf("bt3: awards box: layout: the menu's box %d x %d at (%d, %d), scale %d/100 (menu %d/100), %s%c", (int)w, (int)h, (int)x0,
               (int)y0, (int)(s * 100 + 0.5f), (int)(menuScale * 100 + 0.5f), split ? "name and phrase on two rows" : "name and phrase on one row", 10);
    }
    BtlMenu_PortDrawBox(x0, y0, x0 + w, y0 + h, sAwLine, nl);
}

/*
 * (part friends) SQUARE = A FRIEND REQUEST TO THE PARTNER (ONLINE_DECISIONS.md: "MENU FINAL DE LA PELEA: con CUADRADO se le
 * envia una solicitud de amistad al companero"; 18: "si no se puede pedir amistad (ya amigos, lista llena, etc.) NO aparece
 * el icono de cuadrado ni el texto"). HOST SIDE ONLY: nothing here is the game's state (the four copies' menus are; Square
 * is read only for THIS copy's player, only on a frame that is not run again by the rollback, and only sends the request):
 *  - possible = this copy is signed in, the partner (slot me ^ 2) is a person (not a lobby's CPU / empty place), his nick is
 *    known (the meeting point's), not a guest-<number>, not a friend yet, no request to him waiting, my friends and my
 *    pending requests not full (gs/online_friends.c Port_Friends_CanAdd; the list the online menu last read);
 *  - the line under the menu (only while the menu is shown, not the awards): "<Square> Add partner: <nick>"; once asked,
 *    "Friend request sent to <nick>" (or why not); nothing at all when it is not possible.
 *  - (testing) BT3_TEST_NETEND_FRIEND=1: Square is pressed for this copy's player 3 s after the menu shows.
 */
extern void Relay4_PeerNick(int k, char *out, int size);
extern int Relay4_CosmSlotOfFighter(int f); /* (integration 11) the meeting point's slot of a game slot */
extern int Port_Friends_CanAdd(const char *nick);
extern int Port_Friends_SentState(const char *nick);
extern int Port_Friends_Request(const char *nick);
extern void Port_Friends_Step(void);
static char sNeFriendNick[24] NE_HOST;
static u16 sNeFriendText[AW_CH] NE_HOST;
static s32 sNeFriendTest NE_HOST = -1, sNeFriendTested NE_HOST;

/* 0 nothing to show, 1 Square possible, 2 under way / sent, 3 refused */
/* the partner: the other player of my team (a person: not a lobby's CPU / empty place), -1 none */
static s32 ne_friend_mate(s32 me) {
    s32 k, t = Bt3TagTeam_Team(me);
    for (k = 0; k < NE_SLOTS; k++) {
        if (k != me && !ne_absent(k) && (t == 0 || t == 1 ? Bt3TagTeam_Team(k) == t : k == (me ^ 2))) {
            return k;
        }
    }
    return -1;
}
static s32 ne_friend_kind(void) {
    s32 me, st, mate;
    if (!ne_mesh() || ne_demo()) {
        return 0;
    }
    me = ne_me();
    mate = ne_friend_mate(me);
    if (mate < 0) {
        return 0;
    }
    /* (integration 11) Relay4_PeerNick takes the MEETING POINT's slot (the start's peers); mate is a slot of the game:
       through sInv, as the HUD names / cosmetics / results (in a lobby the teams make them differ: else a rival's nick) */
    Relay4_PeerNick(Relay4_CosmSlotOfFighter(mate), sNeFriendNick, sizeof sNeFriendNick);
    if (sNeFriendNick[0] == 0) {
        return 0;
    }
    st = Port_Friends_SentState(sNeFriendNick);
    if (st != 0) {
        return st == 3 ? 3 : 2;
    }
    return Port_Friends_CanAdd(sNeFriendNick) ? 1 : 0;
}

static void ne_friend_frame(void) {
    s32 me = ne_me();
    u32 press;
    if (gPortResim || !sNE.on) {
        return;
    }
    Port_Friends_Step(); /* (the request's answer and the Hub told, while the fight's end runs) */
    if (ne_awards_shown(me)) {
        return;
    }
    press = PAD_AT(me)->gamePressed;
    if (sNeFriendTest < 0) {
        char *e = getenv("BT3_TEST_NETEND_FRIEND");
        sNeFriendTest = e != 0 && e[0] == '1';
    }
    if (sNeFriendTest && !sNeFriendTested && sNE.frames >= NE_AWARDS_SECONDS * NE_FRAMES_PER_SECOND + 90) {
        sNeFriendTested = 1;
        press |= PADG_SQUARE;
        printf("bt3: netend: (BT3_TEST_NETEND_FRIEND) Square for this copy's player%c", 10);
    }
    if ((press & PADG_SQUARE) && ne_friend_kind() == 1) {
        s32 ok = Port_Friends_Request(sNeFriendNick);
        printf("bt3: netend: Square: friend request to the partner (slot %d): %s%c", (int)ne_friend_mate(me), ok ? "asked" : "not asked", 10);
    }
}

static void ne_friend_draw(s32 x0, s32 y1) {
    static const u16 kSq[] = {'<', 'P', 'A', 'D', '=', 0x25A1, '>', ' ', 0};
    char tr[200], line[200];
    s32 kind = ne_friend_kind(), n = 0;
    BtlPortText *L = &sAwLine[1];
    if (kind == 0) {
        return;
    }
    if (kind == 1) {
        while (kSq[n] != 0) {
            sNeFriendText[n] = kSq[n];
            n++;
        }
        sprintf(line, "%s %s", aw_tr("Add partner:", tr, sizeof tr), sNeFriendNick);
    } else if (kind == 2) {
        sprintf(line, "%s %s", aw_tr("Friend request sent to", tr, sizeof tr), sNeFriendNick);
    } else {
        sprintf(line, "%s", aw_tr("The friend request could not be sent.", tr, sizeof tr));
    }
    aw_put(sNeFriendText + n, line);
    sNeFriendShow = 1;
    L->text = sNeFriendText;
    L->x = x0 + gPauseMenuVersus.padX;
    L->y = y1 + 24;
    L->scale = (gPauseMenuVersus.scale > 0.0f ? gPauseMenuVersus.scale : 1.0f) * 0.7f;
    L->align = 0;
    L->r = kind == 1 ? 0xF4 : 0xD0, L->g = kind == 1 ? 0xFF : 0xD0, L->b = kind == 1 ? 0x3F : 0xD0;
    BtlMenu_PortDrawBox(0, 0, 0, 0, L, 1);
}

/* (part G-T2) The hint under the end menu's box while the menu is shown: L1 / R1 and "Highlights" (no frame of its own). */
static void ne_menu_hint(s32 x0, s32 y1) {
    f32 s = (gPauseMenuVersus.scale > 0.0f ? gPauseMenuVersus.scale : 1.0f) * 0.7f;
    BtlPortText *L = &sAwLine[0];
    aw_hint(sAwHint, 1);
    L->text = sAwHint;
    L->x = x0 + gPauseMenuVersus.padX;
    L->y = y1 + 4;
    L->scale = s;
    L->align = 0;
    L->r = 0xD0, L->g = 0xD0, L->b = 0xD0;
    BtlMenu_PortDrawBox(0, 0, 0, 0, sAwLine, 1);
}

static s32 ne_report_frame(s32 me);           /* (part reportes13) the report box: its buttons; 1 while it is up */
static void ne_report_box(void);              /* its box, in the menu's place */
static void ne_report_line(s32 x0, s32 y1);   /* the line under the menu: START = report, or the last report's word */
static void ne_points_line(s32 y0);           /* (part puntos15) Ranked: this fight's points, over the box */
static void ne_zeni_lines(s32 y0, s32 boxW);  /* (part zeni15) Ranked: this fight's Zeni, over the points */

/* src/menu/port_tbo.c PortTbo_SpecDraw (Gfx_EndFrame, over every screen): the menu box, while the menu is up. */
void PortNetEnd_Draw(void) {
    static const char *const kWho[4] = {"P1 (Team A leader): ", "P2 (Team B leader): ", "P3 (Team A partner): ", "P4 (Team B partner): "};
    char head[96];
    s32 me, k, n, stays, rows, secs;

    sNeShown = 0;
    if (!PortNetEnd_On() || !BtlMenu_PortLive()) {
        sNeCursorWas = -1;
        ne_report_frame(-1); /* (part reportes13: the box goes with the menu) */
        return;
    }
    me = ne_me();
    if (ne_report_frame(me)) { /* (part reportes13) the report box in the menu's place, while it is up */
        ne_report_box();
        return;
    }
    stays = ne_stays();
    secs = NE_SECONDS - sNE.frames / NE_FRAMES_PER_SECOND;
    secs = secs < 0 ? 0 : secs;
    if (Port_NetSessionRule(9) > 0 || Port_NetSessionRule(7) > 0) { /* (part 294b: "of <the cap>", the cap's own number) */
        s32 cap = Port_NetSessionRule(9);
        ne_line(9, "Ranked  -  fight ", "");
        n = 0;
        while (sNeText[9][n] != 0) {
            n++;
        }
        sNeText[9][n++] = (u16)('0' + (sNE.played > 9 ? 9 : sNE.played));
        if (cap > 0) {
            char tof[24];
            const char *t = ne_tr(" of ", tof, sizeof tof); /* (part menus12: translated; plain letters) */
            while (*t && n < 90) {
                sNeText[9][n++] = (u16)*t++;
            }
            if (cap > 9) {
                sNeText[9][n++] = (u16)('0' + cap / 10);
            }
            sNeText[9][n++] = (u16)('0' + cap % 10);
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
        s32 count;
        const s32 *list = ne_items(stays, &count); /* (part 294b: Back to Online Menu alone once the cap is reached) */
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
    sNeFriendShow = 0; /* (part friends: drawn under the menu's L1 / R1 hint, below) */
    sNeMenu.items = sNeItem;
    sNeMenu.count = rows;
    sNeMenu.scale = gPauseMenuVersus.scale > 0.0f ? gPauseMenuVersus.scale : 1.0f;
    sNeMenu.padX = gPauseMenuVersus.padX;
    sNeMenu.padY = gPauseMenuVersus.padY;
    sNeMenu.cursor = 1 + sNE.cur[me];
    sNeMenu.open = -1;
    sNeMenu.state = BTL_MENU_STATE_ACTIVE;
    sNeShown = 1; /* (part G-T2: before its size is measured: the engine reads its rows' letters through PortNetEnd_Text) */
    {
        s32 iw, ih;
        extern void BtlMenu_PortSize(BtlMenu *menu, s32 *w, s32 *h);
        BtlMenu_PortSize(&sNeMenu, &iw, &ih);
        sNeMenu.w = (f32)iw;
        sNeMenu.h = (f32)ih;
    }
    sNeCursorWas = sNeMenu.cursor;
    {   /* (part G-T2) the awards in the menu's own place and size (BtlMenu_Draw: centred on the 512 x 448 screen), or the
           menu as always with the L1 / R1 hint under it */
        s32 w = (s32)sNeMenu.w, h = (s32)sNeMenu.h;
        ne_points_line((448 - h) >> 1); /* (part puntos15) */
        ne_zeni_lines((448 - h) >> 1, w); /* (part zeni15) */
        if (ne_awards_shown(me)) {
            ne_awards_draw(me, (512 - w) >> 1, (448 - h) >> 1, w, h, sNeText[9]);
        } else {
            BtlMenu_PortDrawMenu(&sNeMenu);
            ne_menu_hint((512 - w) >> 1, ((448 - h) >> 1) + h);
            ne_friend_draw((512 - w) >> 1, ((448 - h) >> 1) + h); /* (part friends) */
            ne_report_line((512 - w) >> 1, ((448 - h) >> 1) + h); /* (part reportes13) */
        }
    }
}

/*
 * (part reportes13) REPORT A PLAYER (ONLINE_DECISIONS.md: "REPORTES de jugadores (chat / conducta); los ve el usuario en un
 * PANEL de BTLeague"). HOST SIDE ONLY, like Square's friend request above: nothing here is the game's state.
 *  - Under the end menu (while the menu is shown, not the awards): "<START> Report a player" when somebody can be reported:
 *    another PERSON of this fight (not a lobby's CPU / empty place, not a guest-<number>: no account), who may have left.
 *  - START (in the menu or in the awards' view) opens the report box IN THE MENU'S PLACE (the same battle menu engine, box and font): the people, then the
 *    category (Toxic behaviour / Cheating / Other); Cross takes, Triangle / Circle go back, START closes. While it is up (and
 *    until every button is let go after it) this copy sends an IDLE pad for its slot (port/src/spec_menu.c
 *    PortSessPause_Sample, as the player's own pause menu): the four end menus, which are game state, never see these
 *    buttons. The 30 s of the end menu go on meanwhile.
 *  - The report goes on the session's connection (gs/net_relay4.c Relay4_Report: the meeting point's place, never an id);
 *    the Worker checks it and answers; the line under the menu then says "Report sent: <nick>" (or why not) for 5 s.
 *  - One per person per fight (the Worker's rule too); a new fight's end forgets the last one's.
 *  - (testing) BT3_TEST_NETEND_REPORT=<p>,<c>: 2 s after the menu shows, this copy's player reports the p-th person of the
 *    list (0 first) for category c (0 toxic, 1 cheat, 2 other), through the same box (START, Down x p, Cross, Down x c,
 *    Cross), so the box and the line can be looked at and the message checked.
 */
extern int Relay4_Report(int f, int why);
extern int Relay4_ReportState(int f, char *code, int size);
extern void Relay4_ReportReset(void);
extern void PortSe_PlayUi(int id);
extern s32 FontIcon_PortIndex(const u16 *name);
extern void BtlMenu_PortSize(BtlMenu *menu, s32 *w, s32 *h);
#define RP_START 0x0008 /* (port/src/spec_menu.c's button bits: the sample's) */
#define RP_UP 0x0010
#define RP_DOWN 0x0040
#define RP_TRIANGLE 0x1000
#define RP_CIRCLE 0x2000
#define RP_CROSS 0x4000
#define RP_NOTE_FRAMES 300 /* the last report's line: 5 s (drawn frames, ~60 a second) */
static s32 sRpOpen NE_HOST, sRpPage NE_HOST, sRpCur NE_HOST, sRpTarget NE_HOST, sRpMask NE_HOST, sRpPlayed NE_HOST;
static u32 sRpHeld NE_HOST, sRpPress NE_HOST;
static s32 sRpList[NE_SLOTS] NE_HOST, sRpN NE_HOST;
static char sRpNick[NE_SLOTS][24] NE_HOST;
static s32 sRpNote NE_HOST = -1, sRpNoteN NE_HOST; /* the slot of the last report and the frames its line is still shown */
static u16 sRpLine[AW_CH + 16] NE_HOST, sRpStart[8] NE_HOST; /* (the button's tag, then up to AW_CH letters) */
static s32 sRpStartLooked NE_HOST;
static s32 sRpTest NE_HOST = -2, sRpTestP NE_HOST, sRpTestC NE_HOST, sRpTestStep NE_HOST, sRpTestWait NE_HOST;

/* port/src/spec_menu.c PortSessPause_Sample, each blank this copy's input is taken: the buttons for the box; 1 = this copy
   sends an idle pad for its slot now (the box is up, or a button that closed it is still held). */
s32 PortNetEnd_ReportSample(u32 held) {
    sRpPress |= held & ~sRpHeld;
    sRpHeld = held;
    if (sRpMask && !sRpOpen && held == 0) {
        sRpMask = 0;
    }
    return sRpOpen || sRpMask;
}

/* The people this player may report: the other persons of the fight with a nick that is not a guest's. */
static void ne_report_list(s32 me) {
    s32 k, i;
    sRpN = 0;
    for (k = 0; k < NE_SLOTS; k++) {
        char nk[24];
        if (k == me || ne_absent(k)) {
            continue;
        }
        nk[0] = 0;
        Relay4_PeerNick(Relay4_CosmSlotOfFighter(k), nk, 24);
        if (nk[0] == 0 || (nk[0] == 'g' && nk[1] == 'u' && nk[2] == 'e' && nk[3] == 's' && nk[4] == 't' && nk[5] == '-')) {
            continue;
        }
        for (i = 0; i < 23 && nk[i] != 0; i++) {
            sRpNick[sRpN][i] = nk[i] == '<' || nk[i] == '>' ? ' ' : nk[i]; /* (the font's tags: never from a nick) */
        }
        sRpNick[sRpN][i] = 0;
        sRpList[sRpN++] = k;
    }
}

static void ne_report_close(s32 sound) {
    if (sRpOpen && sound) {
        PortSe_PlayUi(2);
    }
    sRpOpen = 0;
    sRpMask = 1; /* (until every button is let go) */
}

/* Once a drawn frame (PortNetEnd_Draw). me < 0: the end menu is not up (the box goes). */
static s32 ne_report_frame(s32 me) {
    u32 press;
    s32 rows, st;
    if (me < 0) {
        if (sRpOpen) {
            printf("bt3: netend: report box: the end menu is over, the box closes%c", 10);
        }
        sRpOpen = 0;
        sRpPress = 0;
        sRpNoteN = 0;
        return 0;
    }
    if (sRpPlayed != sNE.played) { /* a new fight's end: the last one's reports forgotten (one per person per fight) */
        sRpPlayed = sNE.played;
        sRpOpen = 0;
        sRpNote = -1;
        sRpNoteN = 0;
        sRpTestStep = 0;
        Relay4_ReportReset();
    }
    if (sRpNoteN > 0) {
        sRpNoteN--;
    }
    ne_report_list(me);
    press = sRpPress;
    sRpPress = 0;
    if (sRpTest == -2) { /* (testing, above) */
        char *e = getenv("BT3_TEST_NETEND_REPORT");
        sRpTest = -1;
        if (e != 0 && e[0] >= '0' && e[0] <= '3' && e[1] == ',' && e[2] >= '0' && e[2] <= '2') {
            sRpTest = 1;
            sRpTestP = e[0] - '0';
            sRpTestC = e[2] - '0';
        }
    }
    if (sRpTest == 1) {
        press = 0; /* (the test's own buttons only: a test table's buttons are this copy's pad too) */
    }
    if (sRpTest == 1 && sRpTestStep < 100 && sNE.frames >= 60) {
        if (sRpTestWait > 0) {
            sRpTestWait--;
        } else {
            s32 s = sRpTestStep++;
            sRpTestWait = 20;
            press = s == 0 ? RP_START : s <= sRpTestP ? RP_DOWN : s == sRpTestP + 1 ? RP_CROSS : s <= sRpTestP + 1 + sRpTestC ? RP_DOWN : RP_CROSS;
            if (s > sRpTestP + 2 + sRpTestC) {
                sRpTestStep = 100;
                press = 0;
            }
            printf("bt3: netend: (BT3_TEST_NETEND_REPORT) step %d: button %x%c", (int)s, (unsigned)press, 10);
        }
    }
    if (!sRpOpen) {
        if ((press & RP_START) && sRpN > 0) { /* (from the awards too: START is free in both views) */
            sRpOpen = 1;
            sRpPage = 0;
            sRpCur = 0;
            PortSe_PlayUi(1);
            printf("bt3: netend: START: the report box opens (this screen only; this slot sends an idle pad meanwhile)%c", 10);
        }
        return sRpOpen;
    }
    rows = sRpPage == 0 ? sRpN + 1 : 4; /* (the people + Cancel; the 3 categories + Cancel) */
    if (sRpCur >= rows) {
        sRpCur = 0;
    }
    if (press != 0) {
        printf("bt3: netend: report box: page %d, row %d of %d (%d people), button %x%c", (int)sRpPage, (int)sRpCur, (int)rows, (int)sRpN, (unsigned)press, 10);
    }
    if (press & RP_START) {
        printf("bt3: netend: report box: closed%c", 10);
        ne_report_close(1);
    } else if (press & RP_DOWN) {
        sRpCur = sRpCur + 1 >= rows ? 0 : sRpCur + 1;
        PortSe_PlayUi(0);
    } else if (press & RP_UP) {
        sRpCur = sRpCur - 1 < 0 ? rows - 1 : sRpCur - 1;
        PortSe_PlayUi(0);
    } else if (press & (RP_TRIANGLE | RP_CIRCLE)) {
        if (sRpPage == 1) {
            sRpPage = 0;
            sRpCur = 0;
            PortSe_PlayUi(2);
        } else {
            ne_report_close(1);
        }
    } else if (press & RP_CROSS) {
        if (sRpCur == rows - 1) { /* Cancel */
            ne_report_close(1);
        } else if (sRpPage == 0) {
            st = Relay4_ReportState(sRpList[sRpCur], 0, 0);
            if (st == 1 || st == 2) {
                PortSe_PlayUi(2); /* (already reported in this fight) */
            } else {
                sRpTarget = sRpList[sRpCur];
                sRpPage = 1;
                sRpCur = 0;
                PortSe_PlayUi(1);
            }
        } else {
            s32 ok = Relay4_Report(sRpTarget, sRpCur);
            printf("bt3: netend: report: slot %d, category %d: %s%c", (int)sRpTarget, (int)sRpCur, ok ? "sent" : "not sent", 10);
            PortSe_PlayUi(1);
            sRpNote = sRpTarget;
            sRpNoteN = RP_NOTE_FRAMES;
            ne_report_close(0);
        }
    }
    return sRpOpen;
}

/* A row's letters (NE_TEXT + row) from English (translated) and, after it, a nick as it is. */
static void ne_report_row(s32 row, const char *english, const char *nick) {
    char tr[160], line[160];
    s32 n = 0;
    const char *a = ne_tr(english, tr, sizeof tr);
    while (*a != 0 && n < 100) {
        line[n++] = *a++;
    }
    while (nick != 0 && *nick != 0 && n < 150) {
        line[n++] = *nick++;
    }
    line[n] = 0;
    ne_put(row, line); /* (ne_put finds no line for the whole: the parts were translated above) */
}

/* The box, as the end menu's (its engine, place, scale); drawn in its place while it is up. */
static void ne_report_box(void) {
    static const char *const kWhy[3] = {"Toxic behaviour", "Cheating", "Other"};
    s32 rows = 0, k, iw, ih;
    char code[16];
    memset(sNeItem, 0, sizeof(sNeItem));
    if (sRpPage == 0) {
        ne_report_row(9, "Report a player", 0);
    } else {
        s32 i;
        for (i = 0; i < sRpN && sRpList[i] != sRpTarget; i++) {
        }
        if (i < sRpN) { /* (no ?: between two pointers in this file: the ptr32 pass cannot lower it) */
            ne_report_row(9, "Report: ", sRpNick[i]);
        } else {
            ne_report_row(9, "Report a player", 0);
        }
    }
    sNeItem[rows].text[0] = sNeItem[rows].text[1] = 0x6FFF; /* the header row */
    sNeItem[rows].type = BTL_MENU_ITEM_RESULT;
    sNeItem[rows].disabled = 1;
    rows++;
    if (sRpPage == 0) {
        for (k = 0; k < sRpN && rows < 8; k++) {
            s32 st = Relay4_ReportState(sRpList[k], code, sizeof code);
            if (st == 1) {
                ne_report_row(rows - 1, "Sending...  ", sRpNick[k]);
            } else if (st == 2) {
                ne_report_row(rows - 1, "Reported:  ", sRpNick[k]);
            } else {
                ne_report_row(rows - 1, "", sRpNick[k]);
            }
            sNeItem[rows].text[0] = sNeItem[rows].text[1] = (s16)(NE_TEXT + rows - 1);
            sNeItem[rows].type = BTL_MENU_ITEM_RESULT;
            sNeItem[rows].disabled = st == 1 || st == 2;
            rows++;
        }
    } else {
        for (k = 0; k < 3; k++) {
            ne_report_row(rows - 1, kWhy[k], 0);
            sNeItem[rows].text[0] = sNeItem[rows].text[1] = (s16)(NE_TEXT + rows - 1);
            sNeItem[rows].type = BTL_MENU_ITEM_RESULT;
            rows++;
        }
    }
    ne_report_row(rows - 1, "Cancel", 0);
    sNeItem[rows].text[0] = sNeItem[rows].text[1] = (s16)(NE_TEXT + rows - 1);
    sNeItem[rows].type = BTL_MENU_ITEM_RESULT;
    rows++;
    sNeMenu.items = sNeItem;
    sNeMenu.count = rows;
    sNeMenu.scale = gPauseMenuVersus.scale > 0.0f ? gPauseMenuVersus.scale : 1.0f;
    sNeMenu.padX = gPauseMenuVersus.padX;
    sNeMenu.padY = gPauseMenuVersus.padY;
    sNeMenu.cursor = 1 + sRpCur;
    sNeMenu.open = -1;
    sNeMenu.state = BTL_MENU_STATE_ACTIVE;
    sNeShown = 1; /* (its rows' letters through PortNetEnd_Text, as the menu's) */
    BtlMenu_PortSize(&sNeMenu, &iw, &ih);
    sNeMenu.w = (f32)iw;
    sNeMenu.h = (f32)ih;
    BtlMenu_PortDrawMenu(&sNeMenu);
}

/* The START button's picture in the font (the controller in use): its tag's name, looked for once (as online_menu.c). */
static void ne_report_start_tag(void) {
    static const u16 kNames[3][6] = {{0xFF33, 0xFF34, 0xFF21, 0xFF32, 0xFF34, 0}, {'S', 'T', 'A', 'R', 'T', 0}, {0xFF33, 0xFF34, 0, 0, 0, 0}};
    s32 i, k;
    if (sRpStartLooked) {
        return;
    }
    sRpStartLooked = 1;
    sRpStart[0] = 0;
    for (i = 0; i < 3; i++) {
        if (FontIcon_PortIndex(kNames[i]) >= 0) {
            for (k = 0; k < 6; k++) {
                sRpStart[k] = kNames[i][k];
            }
            sRpStart[6] = 0;
            return;
        }
    }
}

/* Under the menu (below Square's line): "<START> Report a player", or the last report's word for 5 s. */
static void ne_report_line(s32 x0, s32 y1) {
    char tr[160], line[200], code[16];
    s32 n = 0, kind = 0, st, i;
    BtlPortText *L = &sAwLine[2];
    if (sRpNote >= 0 && sRpNoteN > 0) {
        for (i = 0; i < sRpN && sRpList[i] != sRpNote; i++) {
        }
        st = Relay4_ReportState(sRpNote, code, sizeof code);
        if (st == 1) {
            sprintf(line, "%s", aw_tr("Sending the report...", tr, sizeof tr));
        } else if (st == 2 && i < sRpN) {
            sprintf(line, "%s %s", aw_tr("Report sent:", tr, sizeof tr), sRpNick[i]);
        } else if (st == 2) {
            sprintf(line, "%s", aw_tr("Report sent:", tr, sizeof tr));
        } else if (code[0] == 'd' && code[1] == 'u') { /* dup */
            sprintf(line, "%s", aw_tr("You already reported this player in this fight.", tr, sizeof tr));
        } else if (code[0] == 'l' && code[1] == 'i') { /* limit */
            sprintf(line, "%s", aw_tr("Too many reports for now. Try again later.", tr, sizeof tr));
        } else {
            sprintf(line, "%s", aw_tr("The report could not be sent.", tr, sizeof tr));
        }
        kind = 2;
    } else if (sRpN > 0) {
        ne_report_start_tag();
        if (sRpStart[0] != 0) {
            static const u16 kTag[5] = {'<', 'P', 'A', 'D', '='};
            for (i = 0; i < 5; i++) {
                sRpLine[n++] = kTag[i];
            }
            for (i = 0; sRpStart[i] != 0; i++) {
                sRpLine[n++] = sRpStart[i];
            }
            sRpLine[n++] = '>';
            sRpLine[n++] = ' ';
            sprintf(line, "%s", aw_tr("Report a player", tr, sizeof tr));
        } else {
            sprintf(line, "START: %s", aw_tr("Report a player", tr, sizeof tr));
        }
        kind = 1;
    }
    if (kind == 0) {
        return;
    }
    aw_put(sRpLine + n, line);
    L->text = sRpLine;
    L->x = x0 + gPauseMenuVersus.padX;
    L->y = y1 + 44;
    L->scale = (gPauseMenuVersus.scale > 0.0f ? gPauseMenuVersus.scale : 1.0f) * 0.7f;
    L->align = 0;
    L->r = 0xD0, L->g = 0xD0, L->b = 0xD0;
    BtlMenu_PortDrawBox(0, 0, 0, 0, L, 1);
}
#endif

/*
 * (part puntos15; the owner 2026-12-04: "mostrar cuántos puntos se ganaron o perdieron al final de la partida, con el estilo
 * del juego como siempre, en el menú del final") RANKED ONLY: one line over the end menu's box (and over the awards' view,
 * which takes the same place), in the menu's font: "Ranked points: +280  5280 pts", the change in green (won) or red (lost),
 * the total in white. The numbers are the meeting point's "points" of THIS fight (gs/net_points.c, the backend's answer to
 * its result): until they come, "Ranked points: pending..."; a fight that gives no points (no result, annulled, over the
 * cap) "Ranked points: this fight does not count". Nothing is made up here. Quick Match and lobbies: no line. A rematch's end
 * menu shows its own fight (the number must match). HOST SIDE ONLY: drawn, never the game's state.
 */
extern int Port_Points_Last(int *n, int *applied, int *delta, int *after); /* port/src/gs/net_points.c */
static u16 sPtText[3][AW_CH] NE_HOST;
static BtlPortText sPtLine[3] NE_HOST;

static void ne_points_line(s32 y0) {
    char tr[96], buf[64];
    int n = 0, applied = 0, delta = 0, after = 0, g;
    s32 k, cnt, wsum, x;
    f32 s = (gPauseMenuVersus.scale > 0.0f ? gPauseMenuVersus.scale : 1.0f) * 0.8f;
    if (Port_NetSessionRule(9) <= 0 && Port_NetSessionRule(7) <= 0) {
        return; /* (not Ranked: no points) */
    }
    g = Port_Points_Last(&n, &applied, &delta, &after);
    sprintf(buf, "%s ", aw_tr("Ranked points:", tr, sizeof tr));
    aw_put(sPtText[0], buf);
    sPtLine[0].r = 0xD0, sPtLine[0].g = 0xD0, sPtLine[0].b = 0xD0;
    if (g == 0 || n != sNE.played) {
        aw_put(sPtText[1], aw_tr("pending...", tr, sizeof tr));
        sPtLine[1].r = 0x98, sPtLine[1].g = 0x98, sPtLine[1].b = 0x98;
        cnt = 2;
    } else if (!applied) {
        aw_put(sPtText[1], aw_tr("this fight does not count", tr, sizeof tr));
        sPtLine[1].r = 0x98, sPtLine[1].g = 0x98, sPtLine[1].b = 0x98;
        cnt = 2;
    } else {
        if (delta > 0) {
            sprintf(buf, "+%d", delta);
        } else {
            sprintf(buf, "%d", delta);
        }
        aw_put(sPtText[1], buf);
        if (delta > 0) {
            sPtLine[1].r = 0x6C, sPtLine[1].g = 0xF0, sPtLine[1].b = 0x50; /* won: green */
        } else if (delta < 0) {
            sPtLine[1].r = 0xFF, sPtLine[1].g = 0x5A, sPtLine[1].b = 0x3C; /* lost: the team A red */
        } else {
            sPtLine[1].r = 0xD0, sPtLine[1].g = 0xD0, sPtLine[1].b = 0xD0;
        }
        sprintf(buf, "   %d %s", after, aw_tr("pts", tr, sizeof tr));
        aw_put(sPtText[2], buf);
        sPtLine[2].r = 0xFF, sPtLine[2].g = 0xFF, sPtLine[2].b = 0xFF;
        cnt = 3;
    }
    wsum = 0;
    for (k = 0; k < cnt; k++) {
        wsum += BtlMenu_PortTextWidth(sPtText[k], s);
    }
    x = (512 - wsum) >> 1; /* centred over the box */
    for (k = 0; k < cnt; k++) {
        sPtLine[k].text = sPtText[k];
        sPtLine[k].x = x;
        sPtLine[k].y = y0 - (s32)(26 * s);
        sPtLine[k].scale = s;
        sPtLine[k].align = 0;
        x += BtlMenu_PortTextWidth(sPtText[k], s);
    }
    BtlMenu_PortDrawBox(0, 0, 0, 0, sPtLine, cnt);
}

/*
 * (part zeni15; the owner 2026-12-05: "nos falta mostrar los zeni ganados, las monedas del juego y también obviamente mostrar
 * los bonus por separado en pantalla"; ONLINE_DECISIONS.md: "Mostrar en la pantalla del final de la pelea cuanto se gano y
 * cuanto se perdio por el tope") RANKED ONLY, over the points' line (so over the box, in both views: the menu and the
 * awards), in the menu's font.
 * (part zeni15b; the owner: "la disposición es algo rara" with many bonuses, and "estaría bien que los zeni se diferencien de
 * alguna forma de los puntos de ranked, queda todo junto y es todo muy parecido") The Zeni go in A BOX OF THEIR OWN (the
 * battle menu's own frame, smaller), over the points' line, with their amounts in the Zeni's gold (the points keep their
 * green / red with no box):
 *     +------------------------------------------------------+
 *     | Zeni of this fight: +160            Your Zeni: 49810 |   <- the total and the balance (the cap's loss on a row of
 *     |  Base        +100  Perfect win  +50  Counter Z  +10  |      its own, or between them when the room is short)
 *     +------------------------------------------------------+   <- each concept that paid (or took), in aligned columns
 *     Ranked points: +280   5280 pts                               (the names left, the amounts right), a little smaller
 *                                                                  (part puntos15's line, unchanged)
 * The box is always ZN_PANEL_W wide (the menu's box if narrower), centred, so that every case looks alike and it stays
 * clear of the meter (the FPS counter, top left of the window, when it is on). The room is the band over the points' line
 * (the menu's box starts at about y 88 of 448): inside the box the first layout that fits it is taken (3 columns; 4 or 5
 * when 3 would be too tall: all 9 concepts in 2 rows; the cap's loss between the total and the balance when it fits
 * there). The columns spread from under the total to under the balance. It never goes up past the screen's top.
 * The numbers are the meeting point's "zeni" of THIS fight (gs/net_zeni.c, the backend's answer to its result; the number
 * must be the menu's fight: a rematch shows its own): until it comes "Zeni of this fight: pending..."; a fight that gives no
 * Zeni (annulled, no result, over the fights' cap, a dev account, a summary not valid; an older meeting point's "applied"
 * false) "Zeni of this fight: this fight gives no Zeni". No breakdown in the message (an older meeting point, or one not
 * understood): the total and the balance only. No balance in it (null: nothing moved): no balance shown. The concepts'
 * names are the ones of the ranked rules' page 7 (online_rank.c). A concept this game does not know (a newer backend)
 * goes into "Others", so the line still adds up. Amounts > 0 gold, < 0 red; the cap's loss red; the balance gold. HOST
 * SIDE ONLY: drawn, never the game's state.
 */
#include "../../port/src/gs/net_zeni.h"
#define ZN_SEG 24 /* the drawn pieces: per item a name and an amount; 3 items of the total + 9 concepts */
#define ZN_GOLD 0xFFD040u  /* (the Zeni's gold: the card's) */
#define ZN_RED 0xFF5A3Cu   /* (the points' red) */
#define ZN_NAME 0xD0D0D0u
#define ZN_GREY 0x989898u
#define ZN_PANEL_W 384     /* the box's width: the menu's box is 449 at most; from x 64 to 448 when centred */
#define ZN_FPS_RIGHT 64    /* the meter's box (the FPS counter, top left of the WINDOW) on this 512 x 448 screen, which is the */
#define ZN_FPS_BOTTOM 42   /* 4:3 middle of a 16:9 window: up to x 61 and y 40 in a 1138 x 640 one (measured) */
static u16 sZnText[ZN_SEG][AW_CH] NE_HOST;
static BtlPortText sZnLine[ZN_SEG] NE_HOST;
static s32 sZnW[ZN_SEG] NE_HOST; /* each piece's width at its scale */

static s32 zn_piece(s32 k, const char *s, u32 rgb) {
    if (k >= ZN_SEG) {
        return k;
    }
    aw_put(sZnText[k], s);
    sZnLine[k].text = sZnText[k];
    sZnLine[k].r = (u8)(rgb >> 16), sZnLine[k].g = (u8)(rgb >> 8), sZnLine[k].b = (u8)rgb;
    sZnLine[k].align = 0;
    return k + 1;
}

static u32 zn_rgb(s32 v) {
    return v > 0 ? ZN_GOLD : v < 0 ? ZN_RED : 0xFFFFFFu;
}

static void zn_put(s32 k, s32 x, s32 y, s32 align, f32 s) {
    sZnLine[k].x = x;
    sZnLine[k].y = y;
    sZnLine[k].align = align;
    sZnLine[k].scale = s;
}

static void zn_amount(char *buf, s32 v) {
    if (v > 0) {
        sprintf(buf, "+%d", v);
    } else {
        sprintf(buf, "%d", v);
    }
}

/* The concepts (cell[k] = the name's piece, the amount's next) in at most c columns, row by row, as even as they can be
   (*rows rows of *cols): each column as wide as its widest name + its widest amount; the grid's width. */
static s32 zn_grid(s32 nc, const s32 *cell, s32 c, f32 s, s32 colGap, s32 *colW, s32 *cols, s32 *rows, s32 *gridW) {
    s32 j, k;
    for (k = 0; k < nc; k++) {
        sZnW[cell[k]] = BtlMenu_PortTextWidth(sZnText[cell[k]], s);
        sZnW[cell[k] + 1] = BtlMenu_PortTextWidth(sZnText[cell[k] + 1], s);
    }
    *rows = (nc + c - 1) / c;
    *cols = (nc + *rows - 1) / *rows;
    *gridW = 0;
    for (j = 0; j < *cols; j++) {
        s32 nw = 0, aw = 0;
        for (k = j; k < nc; k += *cols) {
            nw = sZnW[cell[k]] > nw ? sZnW[cell[k]] : nw;
            aw = sZnW[cell[k] + 1] > aw ? sZnW[cell[k] + 1] : aw;
        }
        colW[j] = nw + (s32)(10 * s) + aw;
        *gridW += colW[j] + (j > 0 ? colGap : 0);
    }
    return *gridW;
}

static void ne_zeni_lines(s32 y0, s32 boxW) {
    static const char *const kName[PORT_ZENI_KEYS] = {"Base", "Perfect win", "Counter Z", "Dodges", "Revive", "Random", "2 vs 1", "No revive", "Others"};
    static const f32 kGridScale[2] = {0.6f, 0.55f};
    PortZeniView v;
    char tr[96], buf[112];
    s32 k, np = 0, g, nc = 0, cell[PORT_ZENI_KEYS];
    s32 tot = -1, cap = -1, bal = -1;           /* the header's items: their first piece (name; the amount is the next) */
    s32 totW = 0, capW = 0, balW = 0, hdrW, hdrRows, capAlone = 0;
    s32 cols = 1, rows = 0, colW[5], gridW = 0, gi, pass;
    s32 panelW, innerW, padX, gap, colGap, top, bottom, y, x0, x1, hStep, gStep, gridH;
    f32 ms = gPauseMenuVersus.scale > 0.0f ? gPauseMenuVersus.scale : 1.0f, sh = ms * 0.66f, sg = ms * kGridScale[0];
    if (Port_NetSessionRule(9) <= 0 && Port_NetSessionRule(7) <= 0) {
        return; /* (not Ranked: no Zeni) */
    }
    memset(&v, 0, sizeof(v));
    g = Port_Zeni_Last(&v);
    /* the header: "Zeni of this fight: <amount or state>", the cap's loss, the balance */
    tot = np;
    sprintf(buf, "%s ", aw_tr("Zeni of this fight:", tr, sizeof tr));
    np = zn_piece(np, buf, ZN_NAME);
    if (g == 0 || v.n != sNE.played) {
        np = zn_piece(np, aw_tr("pending...", tr, sizeof tr), ZN_GREY);
    } else if (!v.applied || (v.bdKind == PORT_ZENI_BD_NULL && v.delta == 0)) {
        np = zn_piece(np, aw_tr("this fight gives no Zeni", tr, sizeof tr), ZN_GREY);
    } else {
        zn_amount(buf, v.delta);
        np = zn_piece(np, buf, zn_rgb(v.delta));
        if (v.capLost > 0) {
            cap = np;
            sprintf(buf, "%s ", aw_tr("Lost to the cap:", tr, sizeof tr));
            np = zn_piece(np, buf, ZN_NAME);
            sprintf(buf, "%d", v.capLost);
            np = zn_piece(np, buf, ZN_RED);
        }
        if (v.balance >= 0) {
            bal = np;
            sprintf(buf, "%s ", aw_tr("Your Zeni:", tr, sizeof tr));
            np = zn_piece(np, buf, ZN_NAME);
            sprintf(buf, "%d", v.balance);
            np = zn_piece(np, buf, ZN_GOLD);
        }
    }
    /* the concepts: the base, then each one that paid something (or took: No revive) */
    if (g != 0 && v.n == sNE.played && v.applied && v.bdKind == PORT_ZENI_BD_OK) {
        for (k = 0; k < PORT_ZENI_KEYS && np + 2 <= ZN_SEG; k++) {
            if (!v.has[k] || (k != PORT_ZENI_BASE && v.amount[k] == 0)) {
                continue;
            }
            cell[nc++] = np;
            np = zn_piece(np, aw_tr(kName[k], tr, sizeof tr), ZN_NAME);
            zn_amount(buf, v.amount[k]);
            np = zn_piece(np, buf, zn_rgb(v.amount[k]));
        }
    }
    padX = (s32)(22 * ms); /* (clear of the frame's corner pieces) */
    gap = (s32)(18 * sh);
    hStep = (s32)(23 * sh);
    /* the header's widths (its scale) */
    for (k = 0; k < (nc > 0 ? cell[0] : np); k++) {
        sZnW[k] = BtlMenu_PortTextWidth(sZnText[k], sh);
    }
    totW = sZnW[tot] + sZnW[tot + 1];
    capW = cap >= 0 ? sZnW[cap] + sZnW[cap + 1] : 0;
    balW = bal >= 0 ? sZnW[bal] + sZnW[bal + 1] : 0;
    /* the points' line is at y0 - 26 x (0.8 of the menu's scale) (ne_points_line): the box right over it, never past the
       screen's top */
    bottom = y0 - (s32)(26 * ms * 0.8f) - (s32)(4 * ms);
    /* The box: as wide as ZN_PANEL_W (or the menu's box, if narrower), so that every case looks the same and it stays
       clear of the window's top left corner. Inside it, the first layout that fits the room over the points' line, in
       this order: that width, then up to the screen's (500); the grid's scale (0.6, then 0.55); its columns (3, or as
       many concepts as there are; then 4 and 5, shorter; then fewer); the cap's loss on a row of its own, then between the
       total and the balance (shorter, wider). Nothing fits: the shortest one tried. */
    panelW = boxW < ZN_PANEL_W && boxW > 0 ? boxW : ZN_PANEL_W;
    {
        s32 best = -1, bestH = 0x7FFF, bestW = 0, done = 0, ki, cm, inner = panelW - 2 * padX, cand[6], nCand = 0, most = nc < 3 ? nc : 3;
        if (nc == 0) {
            cand[nCand++] = 1;
        } else {
            cand[nCand++] = most;
            for (k = 4; k <= 5 && k <= nc; k++) {
                cand[nCand++] = k;
            }
            for (k = most - 1; k >= 1; k--) {
                cand[nCand++] = k;
            }
        }
        for (pass = 0; pass < 2 && !done; pass++) {
          s32 lim = pass ? 500 - 2 * padX : inner;
          for (gi = 0; gi < 2 && !done; gi++) {
            for (ki = 0; ki < nCand && !done; ki++) {
                s32 ci = cand[ki];
                for (cm = 1; cm >= 0 && !done; cm--) { /* cm 1: the cap on a row of its own; 0: between the total and the balance */
                    s32 h, w, hw;
                    if (cm == 1 && cap < 0) {
                        continue;
                    }
                    colGap = (s32)(14 * ms * kGridScale[gi]);
                    gridW = 0;
                    rows = 0;
                    if (nc > 0) {
                        zn_grid(nc, cell, ci, ms * kGridScale[gi], colGap, colW, &cols, &rows, &gridW);
                    }
                    hw = cm ? (totW + (bal >= 0 ? gap + balW : 0) > capW ? totW + (bal >= 0 ? gap + balW : 0) : capW)
                            : totW + (cap >= 0 ? gap + capW : 0) + (bal >= 0 ? gap + balW : 0);
                    w = hw > gridW ? hw : gridW;
                    h = (s32)(8 * ms) + (1 + cm) * hStep + (nc > 0 ? rows * (s32)(22 * ms * kGridScale[gi]) + (s32)(2 * ms) : 0) + (s32)(5 * ms);
                    if (w <= lim && bottom - h >= 2) {
                        done = 1;
                    } else if (h > bestH || (h == bestH && w >= bestW)) {
                        continue;
                    }
                    best = gi * 100 + ci * 2 + cm;
                    bestH = h;
                    bestW = w;
                }
            }
          }
        }
        if (best < 0) {
            best = 2;
        }
        gi = best / 100;
        capAlone = cap >= 0 ? best % 2 : 0;
        sg = ms * kGridScale[gi];
        colGap = (s32)(14 * sg);
        gStep = (s32)(22 * sg);
        gridW = 0;
        rows = 0;
        if (nc > 0) {
            zn_grid(nc, cell, (best % 100) / 2, sg, colGap, colW, &cols, &rows, &gridW);
        }
        hdrRows = 1 + capAlone;
        hdrW = capAlone ? (totW + (bal >= 0 ? gap + balW : 0) > capW ? totW + (bal >= 0 ? gap + balW : 0) : capW)
                        : totW + (cap >= 0 ? gap + capW : 0) + (bal >= 0 ? gap + balW : 0);
        gridH = nc > 0 ? rows * gStep + (s32)(2 * ms) : 0; /* (a little air between the header and the grid) */
        if ((hdrW > gridW ? hdrW : gridW) + 2 * padX > panelW) { /* (a wider layout was needed) */
            panelW = (hdrW > gridW ? hdrW : gridW) + 2 * padX;
            panelW = panelW > 500 ? 500 : panelW;
        }
        top = bottom - ((s32)(8 * ms) + hdrRows * hStep + gridH + (s32)(5 * ms));
    }
    innerW = panelW - 2 * padX;
    x0 = (512 - panelW) >> 1;
    /* (the meter, when it is on: the FPS counter's box at the window's top left) a box that reaches into its band moves
       right just enough to leave it clear, as long as it still fits the screen */
    if (top < ZN_FPS_BOTTOM && x0 < ZN_FPS_RIGHT) {
        x0 = ZN_FPS_RIGHT + panelW <= 508 ? ZN_FPS_RIGHT : 508 - panelW;
        x0 = x0 < 4 ? 4 : x0;
    }
    x1 = x0 + panelW;
    if (top < 2) { /* (never past the screen's top: the box goes down onto the points' line's air instead) */
        bottom += 2 - top;
        top = 2;
    }
    y = top + (s32)(8 * ms);
    /* the header: the total at the left, the balance at the right, the cap between them (or under the total) */
    zn_put(tot, x0 + padX, y, 0, sh);
    zn_put(tot + 1, x0 + padX + sZnW[tot], y, 0, sh);
    if (bal >= 0) {
        zn_put(bal, x1 - padX - sZnW[bal + 1], y, 2, sh);
        zn_put(bal + 1, x1 - padX, y, 2, sh);
    }
    if (cap >= 0) {
        s32 cx, cy = y;
        if (capAlone) {
            cy = y + hStep;
            cx = x0 + padX;
        } else { /* centred in the room between the total and the balance */
            s32 l = x0 + padX + totW, r = bal >= 0 ? x1 - padX - balW : x1 - padX;
            cx = l + ((r - l - capW) >> 1);
        }
        zn_put(cap, cx, cy, 0, sh);
        zn_put(cap + 1, cx + sZnW[cap], cy, 0, sh);
    }
    /* the grid: each column's names left, its amounts right; the first column under the total, the last one's amounts
       under the balance, the room left over shared between the columns */
    if (nc > 0) {
        s32 sum = 0, space, gy = y + hdrRows * hStep + (s32)(2 * ms), j, cx;
        for (j = 0; j < cols; j++) {
            sum += colW[j];
        }
        space = cols > 1 ? (innerW - sum) / (cols - 1) : 0;
        space = space < colGap ? colGap : space;
        for (k = 0; k < nc; k++) {
            s32 r = k / cols, jj;
            j = k % cols;
            cx = x0 + padX;
            for (jj = 0; jj < j; jj++) {
                cx += colW[jj] + space;
            }
            zn_put(cell[k], cx, gy + r * gStep, 0, sg);
            zn_put(cell[k] + 1, cx + colW[j], gy + r * gStep, 2, sg);
        }
    }
    BtlMenu_PortDrawBox(x0, top, x1, bottom, sZnLine, np);
}
