/*
 * PC only (part Lobby): Dragon Online's Lobby, a lobby by code (casual: it never gives points, ONLINE_DECISIONS
 * 2026-11-26 "el lobby por codigo es SIEMPRE casual"), in the approved mock's look (branch p290m, parts 272m / 282m,
 * src/menu/port_screen.c P_LOBBY / P_LROOM / P_KEYS). This file is PART OF src/menu/online_menu.c: that file includes it
 * (OM_LOBBY_INSIDE) after its own helpers (the plates, Ultimate Training's pills, the ladybug, the Versus Menu's window,
 * the kit's window, the game's font and button icons), so the pages draw with the same pieces. Compiled alone it is empty.
 *
 * The pages:
 *  - Lobby: Create lobby | Join lobby (an inner list as the mock's, the player's model on the right). Needs the
 *    account (the row is grey without one, as Ranked).
 *  - Join: the code's keyboard (the mock's: 10 keys a row, the letters a code never has dimmed, Paste, Delete, OK; the
 *    PC keyboard types too, Ctrl+V pastes; START joins).
 *  - The room (a full page): the code, big, L2 copies it (the owner, part 282m); the 4 places with the nick, "(you)",
 *    the lobby's leader (the one who made it) and Ready / Not ready / Disconnected; the leader's rows: each player's
 *    team (by hand) or drawn at random, and Start the fight (the 4 there and the other 3 ready); a player who joined
 *    has one row, Ready (once: the meeting point has no "not ready"; leaving undoes it). What is happening in a line.
 *    The watchers of the mock (4 + 4) are not here: the meeting point has 4 places (they need the server).
 *  - The session: when the leader starts with the 3 others ready, the meeting point begins it (its "start"), the
 *    viewer is put away, the session of 4 runs in this same run (gs/net.c Port_NetMenuSessionAsk, part 297 / R1) and
 *    ends back here, on Lobby, with the reason in a window when it was not the player's own choice.
 *  - Every refusal / end in plain words (part 297's lines): no lobby with that code, full, already begun, another
 *    version or other game data, the service unreachable or waking up, the sign-in not valid any more (Profile), too
 *    many lobbies in a short time, closed by its leader, expired, players that stopped answering...
 * The plumbing is gs/net_relay4.c's (Relay4_Menu*, part 297 / R1): Relay4_MenuOpenHeld (part Lobby: the "ready" of a
 * player who joined waits for his Ready), Relay4_MenuView, Relay4_MenuReady, Relay4_MenuStart (the leader's teams),
 * Relay4_MenuLeave. Costs (the owner's rule: Cloudflare charges by use): the same requests as part 297's lobby (its cap
 * of 5 lobbies in 2 minutes, its 16 minutes at most); one "ready" per player, sent only when he says so; nothing on a
 * timer from here.
 * (part lobbyfull, PARTE_lobbyfull.md) 2 to 4 players: each free place a CPU or empty, chosen one by one by the leader
 * (Square / X on it), the CPUs' level (one for all) and the room's rules (the Tag Team menu's offline options and the time,
 * never infinite: Rules) are the leader's; the others see them (the meeting point's "room" message, Square there). The
 * leader chooses the CPUs' characters in the select (menu_e_b.c). A player who leaves a fight: everybody back here with
 * a fade (port_netend.c). Not here yet: the watchers (they need the meeting point to carry the fights' inputs, see the
 * PARTE) and the group's partner brought in from the Hub.
 */
#ifdef OM_LOBBY_INSIDE
#include "../../port/src/gs/net_relay4_menu.h"

extern int Port_NetMenuSessionAsk(void); /* gs/net.c (part 297 / R1): the menu's session in this same run */
extern int Port_NetSessionsEnded(void);
extern int Port_NetSpecSessionAsk(void); /* gs/net.c (part espect12b): the room's spectator watches the fight (role 5) */
extern int Port_NetSpec4LastEnd(void);   /* ... and how that ended (1 back to the room, 2 to the online menu, 3 the fight over ...) */
extern void PortTbo_Copy(const char *text);
extern char *strstr(const char *s, const char *find); /* (part lobbyfull: the Hub's partyLobby) */

#define OM_LB_ROOM_ROWS 11 /* the leader's: the 4 places, the 4 spectators' (part randsel), Teams, Rules (part lobbyfull), Start the fight */
#define OM_LB_RULE_ROWS 9 /* (part lobbyfull) the room's rules: the Tag Team menu's offline options + the time + the CPU level */
#define OM_LB_RULES_DEFAULT 0x2CFu /* New mechanics, revive, fusion, CPU assists on; fusion 30 s, its buffs, 1 vs 2 buffs on; 360 s */
#define OM_LB_SCR_CAP (300 * 60)
enum { LB_POP_NONE, LB_POP_INFO, LB_POP_LEAVE, LB_POP_KICK };
/* (part espect12) the leader's Circle on a person: the window's 3 choices (0 Cancel, 1 Remove, 2 Ban), its person */
static s32 sLbKickAt PORT_HOST = -1, sLbKickCur PORT_HOST;
static char sLbKickNick[48] PORT_HOST;

static s32 sLbHost PORT_HOST;        /* this player made the lobby (its leader) */
static s32 sLbHostWatch PORT_HOST;   /* (part randsel) the leader watches the fights (his place has no fighter) */
static s32 sLbFightSeen PORT_HOST;   /* (part randsel) the watching leader's fight began (the players are in it) */
static s32 sLbSlotSeen PORT_HOST;    /* (part randsel) this player's place last frame (the leader moves people) */
static s32 sLbWatchAt PORT_HOST = -1; /* (part randsel) the spectator's place (4..7) the watching leader is in */
static s32 sLbPick PORT_HOST = -1;    /* (part randsel) the leader's L1: the person picked to move (0 = the leader), -1 none */
static s32 sLbBarLook PORT_HOST = -1; /* (part randsel) the room's bars (BT3_LOBBY_BARS, testing) */
static s32 sLbTeam[4] PORT_HOST;     /* the leader's teams of the meeting point's slots 0..3: 0 A, 1 B */
static s32 sLbDraw PORT_HOST;        /* the teams are drawn at random when the leader starts */
static s32 sLbStartAsked PORT_HOST, sLbReadyAsked PORT_HOST, sLbWelcomed PORT_HOST;
static s32 sLbCopiedT PORT_HOST;     /* frames the "Copied!" notice stays */
static s32 sLbOpenWant PORT_HOST, sLbOpenTries PORT_HOST; /* 1 create / 2 join asked while the last lobby was closing */
static s32 sLbGoT PORT_HOST;         /* OM_LGO: frames shown before the session is asked for; -1 asked */
static s32 sLbEnded PORT_HOST;       /* Port_NetSessionsEnded when the session was asked for */
/* (part espect12b) the room's spectator (a spectator, the watching leader): OM_LGO asks his session (the fight computed from the
   meeting point's feed) instead of a player's; the feed's number already watched (once each: back in the room he watches again
   with "Watch the fight") */
static s32 sLbSpecGo PORT_HOST, sLbSpecSeen PORT_HOST, sLbSpecView PORT_HOST;
static s32 sLbBacks PORT_HOST;       /* sessions come back from (the test script's E) */
static u32 sLbSeed PORT_HOST = 0x2975u;
static char sLbKeyBuf[8] PORT_HOST;
static char sLbRoomCode[8] PORT_HOST; /* (part randsel) the room of the session going on: back to the lobby = this room again */
static s32 sLbRejoinTries PORT_HOST;  /* (part randsel) > 0: joining the same room again (asked every frame while it closes) */
static s32 sLbKeyLen PORT_HOST, sLbKeyCur PORT_HOST;
static s32 sLbPop PORT_HOST, sLbPopToLogin PORT_HOST;
static char sLbPopTitle[80] PORT_HOST, sLbPopBody[400] PORT_HOST;
static f32 sLbTextEnd PORT_HOST;     /* (the list's longest text end, as last drawn: its pills end after it) */
static Relay4MenuView sLbV PORT_HOST; /* the lobby as this frame sees it */
static s32 sLbScrUntil PORT_HOST = -1, sLbScrT PORT_HOST;
static s32 sLbScrL1 PORT_HOST; /* (part randsel, testing) the script's L1 (P) */
/* (part lobbyfull) the room: each free place's choice (the owner: "se elige por separado": 0 empty, 1 a CPU), the rules (the
   session's configuration word of gs/net.c: bit 0 New mechanics, 1 revive, 2 fusion, 3 CPU assists clashes, 4..5 fusion
   time 30 / 60 / no limit, 6 fusion buffs, 7 1 vs 2 buffs, 8..11 the time 180 / 240 / 360 / 480, never infinite), the
   CPUs' level (one for all, the host's: 0..4 Very Weak .. Very Strong), the rules list shown (also read-only for the
   others), and the "room" message to the others (one when it changed, 1.5 s apart at least: Cloudflare counts them) */
static s32 sLbFree[4] PORT_HOST;
static u32 sLbRules PORT_HOST = OM_LB_RULES_DEFAULT;
static s32 sLbLv PORT_HOST = 2;
static s32 sLbRulesOn PORT_HOST, sLbRuleCur PORT_HOST;
static s32 sLbRoomT PORT_HOST, sLbRoomDirty PORT_HOST;
/* (part lobbyfull) the group (part R6): R1 in the room sends the lobby's code to the group partner (the Hub's "partyLobby");
   the partner's notice at the bottom left: START joins that lobby, Circle drops it (60 s) */
static char sLbOfferCode[8] PORT_HOST, sLbOfferFrom[48] PORT_HOST;
static s32 sLbOfferT PORT_HOST;
static s32 sLbOfferFriend PORT_HOST; /* (part friends) the offer came from a friend (the Hub's partyLobby {friend:true}) */
static s32 OmLb_CodeOk(char ch);

static void OmLb_OfferTake(const char *text) {
    const char *c = strstr(text, "\"code\":\""), *f = strstr(text, "\"from\":\"");
    s32 k;
    if (c == NULL) {
        return;
    }
    c += 8;
    for (k = 0; k < 5 && OmLb_CodeOk(c[k]); k++) {
        sLbOfferCode[k] = c[k];
    }
    if (k != 5) {
        return;
    }
    sLbOfferCode[5] = 0;
    sLbOfferFrom[0] = 0;
    if (f != NULL) {
        f += 8;
        for (k = 0; k < 24 && f[k] != 0 && f[k] != '"' && f[k] != '\\'; k++) {
            sLbOfferFrom[k] = f[k];
        }
        sLbOfferFrom[k] = 0;
    }
    sLbOfferT = 60 * 60;
    sLbOfferFriend = strstr(text, "\"friend\":true") != NULL; /* (part friends) */
    Snd_PlaySe(1, 1);
    Port_OnlineProfile_TestSay("lobby: the group partner's lobby offered (START joins)", 1);
}

static void OmLb_OfferDraw(void) {
    f32 x0, x1;
    char t[200], a[40], b[40];
    Om_NoteBox(&x0, &x1);
    Ps_CopyRaw(t, "Lobby", 200);
    Om_Row(x0 + 12.0f, OM_NOTE_Y0 + 14.0f, t, 0.62f, x1 - x0 - 60.0f, 1);
    Ps_Align(2);
    Ps_Text(x1 - 12.0f, OM_NOTE_Y0 + 6.0f, sLbOfferCode, 0.5f, 60.0f, 3);
    Ps_Align(0);
    Om_NickLine(t, 200, "", sLbOfferFrom[0] ? sLbOfferFrom : "-", sLbOfferFriend ? "(your friend) invites you to his lobby." : "(your group) invites you to his lobby.");
    Om_FsBox(t, x0 + 12.0f, OM_NOTE_Y0 + 24.0f, x1 - 12.0f, 0.5f, 13.0f, 0);
    Ps_Copy(a, "Join", 40);
    Ps_Copy(b, "No", 40);
    Ps_CopyRaw(t, "{ST} ", 200);
    Ps_Cat(t, a, 200);
    Ps_Cat(t, "   {O} ", 200);
    Ps_Cat(t, b, 200);
    Om_FsLine(x0 + 12.0f, OM_NOTE_Y1 - 19.0f, t, 0.55f, 0, 0);
}

static s32 OmLb_Open(s32 want);
/* pad NULL: 1 while an offer stands; else START / Circle on it (taken out of the page's buttons): 1 = one was used */
static s32 OmLb_OfferInput(Pad *pad) {
    u32 pr;
    if (sLbOfferT <= 0) {
        return 0;
    }
    if (pad == NULL) {
        return 1;
    }
    pr = pad->gamePressed;
    if (!(pr & (PADG_START | PADG_CIRCLE))) {
        return 0;
    }
    pad->gamePressed &= ~(u32)(PADG_START | PADG_CIRCLE);
    if (pr & PADG_CIRCLE) {
        sLbOfferT = 0;
        Snd_PlaySe(1, 2);
        return 1;
    }
    if (sOmPage == OM_LROOM || sOmPage == OM_LGO || sOmPage == OM_LKEYS) {
        Snd_PlaySe(1, 7); /* (in a lobby already: leave it first) */
        return 1;
    }
    sLbOfferT = 0;
    Ps_CopyRaw(sLbKeyBuf, sLbOfferCode, 8);
    sLbKeyLen = 5;
    Port_OnlineProfile_TestSay("lobby: joining the group partner's lobby", 1);
    OmLb_Open(2);
    return 1;
}

/* R1 in the room: the code to the group partner (1 = sent) */
static s32 OmLb_OfferSend(const Relay4MenuView *v) {
    PortHubParty p;
    char msg[64];
    Port_Hub_Party(&p);
    if (p.members != 2 || v->code[0] == 0) {
        return 0;
    }
    sprintf(msg, "{\"t\":\"partyLobby\",\"code\":\"%.5s\"}", v->code);
    return Port_Hub_SendJson(msg) > 0;
}

/* A character of a lobby code (the meeting point's alphabet: no I, L, O, 0 or 1). */
static s32 OmLb_CodeOk(char ch) {
    if (ch >= 'A' && ch <= 'Z') {
        return ch != 'I' && ch != 'L' && ch != 'O';
    }
    return ch >= '2' && ch <= '9';
}

static s32 OmLb_Count(u32 m) {
    s32 i, n = 0;
    for (i = 0; i < 8; i++) { /* (part randsel: the 8 places) */
        n += (m >> i) & 1;
    }
    return n;
}
/* the players here / the players besides the leader who are ready */
/* (part espect12; the owner: "el rango de los jugadores con cuenta ... a la izquierda de su nombre") a rank letter (the
   meeting point's roster: the backend's ranked rank, as the profile's) as the ranks' sprite, -1 none (guest, CPU, not ranked yet) */
static s32 OmLb_RankIdx(char r) {
    return r == 'Z' ? PS_RANK_Z : r == 'S' ? PS_RANK_S : r == 'A' ? PS_RANK_A : r == 'B' ? PS_RANK_B : r == 'C' ? PS_RANK_C : r == 'D' ? PS_RANK_D : -1;
}
/* (part espect12) the leader's place 0..7: he sits in it like anyone (4..7: he watches from there; the meeting point's lead) */
static s32 OmLb_Lead(const Relay4MenuView *v) {
    return v->lead >= 0 && v->lead <= 7 ? v->lead : 0;
}
/* (part randsel) the leader watches (espect12: he sits in a spectator's place) */
static s32 OmLb_HostWatches(const Relay4MenuView *v) {
    return OmLb_Lead(v) >= 4;
}
/* (part randsel) the spectator's place the watching leader is in, -1 none */
static s32 OmLb_WatchAt(const Relay4MenuView *v) {
    return OmLb_HostWatches(v) ? OmLb_Lead(v) : -1;
}
/* (part randsel) someone is in place k */
static s32 OmLb_Taken(const Relay4MenuView *v, s32 k) {
    return (s32)((v->mask >> k) & 1u);
}
/* the players who play (places 0..3, the leader too when he sits there; not the spectators 4..7) */
static s32 OmLb_Here(const Relay4MenuView *v) {
    return OmLb_Count(v->mask & 0xFu);
}
/* the others' ready the start needs: every player but the leader (all of them when he watches) */
static s32 OmLb_ReadyNeed(const Relay4MenuView *v) {
    return OmLb_Here(v) - (OmLb_HostWatches(v) ? 0 : 1);
}
static s32 OmLb_ReadyOthers(const Relay4MenuView *v) {
    return OmLb_Count(v->mask & v->ready & 0xFu & ~(1u << OmLb_Lead(v)));
}

/* ------------------------------------------------------------------------------------------- the window over the page */
static void OmLb_PopOpen(s32 kind, const char *title, const char *body) {
    sLbPop = kind;
    Ps_Copy(sLbPopTitle, title, 80);
    Ps_Copy(sLbPopBody, body, 400);
    sLbPopToLogin = 0;
    Port_OnlineProfile_TestSay("lobby: a window (1 the reason, 2 leave?)", kind);
}

static void OmLb_Pill(f32 x0, f32 x1, f32 y, f32 half, s32 sel, s32 a);
static void OmLb_PopDraw(void) {
    char foot[120], a[40], b[40];
    f32 l = Ps_Left();
    if (sLbPop == LB_POP_NONE) {
        return;
    }
    Ps_Rect(l, 0.0f, 512.0f - l, 448.0f, Ps_Rgba(0, 0, 0, 0x60), Ps_Rgba(0, 0, 0, 0x60));
    Ps_Panel(TBO_KIT_WINDOW, 72.0f, 128.0f, 440.0f, 308.0f, 0x80);
    Ps_Align(1);
    Om_Row(256.0f, 152.0f, sLbPopTitle, 0.8f, 340.0f, 1);
    Ps_Align(0);
    if (sLbPop == LB_POP_KICK) { /* (part espect12) Cancel / Remove / Ban, the person's nick on top */
        static const char *const kOpt[3] = {"Cancel", "Kick", "Ban"};
        char body[300];
        s32 i;
        Om_NickLine(body, 300, "", sLbKickNick[0] ? sLbKickNick : "-", sLbKickCur == 2 ? ": banned, he cannot come back to this lobby while it exists (his account, his PC and his connection)."
                                                     : sLbKickCur == 1 ? ": removed, he may join again with the lobby's code."
                                                                       : ": remove him from the lobby, or ban him?");
        Om_FsBox(body, 90.0f, 172.0f, 422.0f, 0.55f, 16.0f, 0);
        for (i = 0; i < 3; i++) {
            f32 cx = 136.0f + 120.0f * (f32)i;
            OmLb_Pill(cx - 52.0f, cx + 52.0f, 246.0f, 10.0f, i == sLbKickCur, 0x80);
            if (i == sLbKickCur) {
                Om_Bug(cx - 54.0f, 233.0f, cx - 30.0f, 259.0f);
            }
            Ps_Align(1);
            Ps_Text(cx + 6.0f, Ps_TextTop(246.0f, 0.55f), kOpt[i], 0.55f, 80.0f, i == 2 ? 7 : 0);
            Ps_Align(0);
        }
        Ps_Copy(a, "OK", 40);
        Ps_Copy(b, "Cancel", 40);
        Ps_CopyRaw(foot, "{LR}  {X} ", 120);
        Ps_Cat(foot, a, 120);
        Ps_Cat(foot, "    {T} ", 120);
        Ps_Cat(foot, b, 120);
        Om_FsLine(256.0f, 280.0f, foot, 0.62f, 1, 0);
        return;
    }
    Om_FsBox(sLbPopBody, 90.0f, 172.0f, 422.0f, 0.6f, 17.0f, 0);
    if (sLbPop == LB_POP_INFO) {
        Ps_Copy(a, sLbPopToLogin ? "Profile" : "OK", 40);
        Ps_CopyRaw(foot, "{X} ", 120);
        Ps_Cat(foot, a, 120);
    } else {
        Ps_Copy(a, "Leave", 40);
        Ps_Copy(b, "Cancel", 40);
        Ps_CopyRaw(foot, "{X} ", 120);
        Ps_Cat(foot, a, 120);
        Ps_Cat(foot, "    {T} ", 120);
        Ps_Cat(foot, b, 120);
    }
    Om_FsLine(256.0f, 280.0f, foot, 0.62f, 1, 0);
}

static s32 OmLb_PopUp(void) {
    return sLbPop != LB_POP_NONE;
}

static void OmLb_Leave(void);
static void OmLb_PopInput(Pad *pad) {
    u32 pr = pad->gamePressed;
    if (sLbPop == LB_POP_KICK) { /* (part espect12) Left / Right choose, X does it, Triangle / Circle cancel */
        s32 side = Ps_Side();
        if (side != 0) {
            sLbKickCur = (sLbKickCur + (side > 0 ? 1 : 2)) % 3;
            Snd_PlaySe(1, 0);
        } else if (pr & PADG_CROSS) {
            sLbPop = LB_POP_NONE;
            if (sLbKickCur == 0) {
                Snd_PlaySe(1, 2);
            } else if (sLbKickAt >= 0 && Relay4_MenuKick(sLbKickAt, sLbKickCur == 2)) {
                Port_OnlineProfile_TestSay(sLbKickCur == 2 ? "lobby: the leader bans place" : "lobby: the leader removes place", sLbKickAt);
                Snd_PlaySe(1, 1);
            } else {
                Snd_PlaySe(1, 7);
            }
            sLbKickAt = -1;
        } else if (pr & (PADG_TRIANGLE | PADG_CIRCLE)) {
            sLbPop = LB_POP_NONE;
            sLbKickAt = -1;
            Snd_PlaySe(1, 2);
        }
        return;
    }
    if (pr & (PADG_CROSS | PADG_START)) {
        s32 kind = sLbPop;
        sLbPop = LB_POP_NONE;
        Snd_PlaySe(1, 1);
        if (kind == LB_POP_LEAVE) {
            OmLb_Leave();
        } else if (sLbPopToLogin) {
            sOmPage = OM_PROFILE;
            sOmCur[OM_HUB] = OM_ROW_PROFILE;
        }
    } else if (pr & (PADG_TRIANGLE | PADG_CIRCLE)) {
        sLbPop = LB_POP_NONE;
        Snd_PlaySe(1, 2);
    }
}

/* ------------------------------------------------------------------------------- why a lobby / its session ended */
/* the nicks of the meeting point's slots in `slots`, "a, b" */
static void OmLb_Nicks(const Relay4MenuView *v, u32 slots, char *out, s32 max) {
    s32 k, n = 0;
    out[0] = 0;
    for (k = 0; k < 4; k++) {
        if (slots & (1u << k)) {
            char t[16];
            if (n > 0) {
                Ps_Cat(out, ", ", max);
            }
            if (v->nick[k][0] != 0) {
                Ps_Cat(out, v->nick[k], max);
            } else {
                Ps_Copy(t, "player", 16);
                Ps_Cat(out, t, max);
                Om_Num(t, k + 1, 1, 0);
                Ps_Cat(out, " ", max);
                Ps_Cat(out, t, max);
            }
            n++;
        }
    }
}

/* The meeting point's refusals and closings in words, into `out` (translated); 0 = not one of these. (if / else: no
   chain of ?: ending in NULL, no table of pointers: the game's code has 4-byte pointers) */
static s32 OmLb_RefusedText(const char *w, char *out) {
    if (strcmp(w, "no_lobby") == 0 || strcmp(w, "bad_code") == 0) {
        Ps_Copy(out, "There is no lobby with that code. Check the code (the lobby may have closed or expired).", 400);
    } else if (strcmp(w, "full") == 0) {
        Ps_Copy(out, "That lobby is full (4 players).", 400);
    } else if (strcmp(w, "started") == 0) {
        Ps_Copy(out, "That lobby's fight has already begun.", 400);
    } else if (strcmp(w, "version_mismatch") == 0 || strcmp(w, "build_mismatch") == 0) { /* (part rachajuego13: build_mismatch, the same number but another build) */
        Ps_Copy(out, "You have a different version of the game from the lobby's creator. Everyone needs the same version: the latest.", 400);
    } else if (strcmp(w, "disc_mismatch") == 0) {
        Ps_Copy(out, "The lobby's creator has other game data (another disc image or mods). Everyone needs the same.", 400);
    } else if (strcmp(w, "version_too_old") == 0) {
        Ps_Copy(out, "Your version of the game is out of date: update it to play online (Lobby, Quick Match and Ranked).", 400); /* (part rachajuego13) */
    } else if (strcmp(w, "bad_session") == 0) {
        Ps_Copy(out, "Your sign-in is not valid any more. Sign in again in Profile.", 400);
    } else if (strcmp(w, "banned") == 0) {
        Ps_Copy(out, "This account is suspended.", 400);
    } else if (strcmp(w, "already_in") == 0) {
        Ps_Copy(out, "Your account is already in that lobby (from another copy of the game).", 400);
    } else if (strcmp(w, "maintenance") == 0) {
        Ps_Copy(out, "The online service is in maintenance. Try again later.", 400);
    } else if (strcmp(w, "tagteam_off") == 0) {
        Ps_Copy(out, "Online play is turned off right now.", 400);
    } else if (strcmp(w, "guests_disabled") == 0) {
        Ps_Copy(out, "Playing without an account is turned off right now: sign in with your BTLeague account (Profile).", 400); /* (part menus12) */
    } else if (strcmp(w, "too_many_guests") == 0) {
        Ps_Copy(out, "Too many tries without an account from this connection. Wait a while, or sign in (Profile).", 400); /* (part menus12) */
    } else if (strcmp(w, "backend_unavailable") == 0) {
        Ps_Copy(out, "BTLeague's server did not answer. Try again in a minute.", 400);
    } else if (strcmp(w, "rate_limited") == 0 || strcmp(w, "too_many_lobbies") == 0 || strcmp(w, "too_many_connections") == 0) {
        Ps_Copy(out, "Too many tries. Wait a moment and try again.", 400);
    } else if (strcmp(w, "left") == 0) {
        Ps_Copy(out, "You left that lobby's session.", 400);
    } else if (strcmp(w, "banned_room") == 0) { /* (part espect12) */
        Ps_Copy(out, "The leader of that lobby banned you: you cannot join it while it exists.", 400);
    } else {
        return 0;
    }
    return 1;
}
static s32 OmLb_ClosedText(const char *w, char *out) {
    if (strcmp(w, "host_left") == 0 || strcmp(w, "host_closed") == 0 || strcmp(w, "host_missing") == 0) {
        Ps_Copy(out, "The lobby's creator closed the lobby.", 400);
    } else if (strcmp(w, "lobby_expired") == 0) {
        Ps_Copy(out, "The lobby closed: nobody started it in 15 minutes.", 400);
    } else if (strcmp(w, "everyone_left") == 0 || strcmp(w, "abandoned") == 0) {
        Ps_Copy(out, "Everyone left the session.", 400);
    } else if (strcmp(w, "session_expired") == 0) {
        Ps_Copy(out, "The session reached its time limit.", 400);
    } else {
        return 0;
    }
    return 1;
}

/* (part espect12; the owner: "sí, se entera") removed / banned by the lobby's leader: a window says so. 1 = said. */
static s32 OmLb_KickedSay(void) {
    s32 k = Relay4_MenuKickedTake();
    if (k == 0) {
        return 0;
    }
    OmLb_PopOpen(LB_POP_INFO, k == 2 ? "Banned from the lobby" : "Removed from the lobby",
                 k == 2 ? "The lobby's leader banned you: you cannot join that lobby again while it exists."
                        : "The lobby's leader removed you from the lobby. You can join it again with its code.");
    Port_OnlineProfile_TestSay("lobby: removed by the leader (2 banned)", k);
    return 1;
}

/* The window that says why: `title` and the body for v->end (nothing for the player's own going back). */
/* (part randsel; the owner, 2026-11-28: with TURN a failed link is no longer "no direct way": neither direct nor TURN worked)
   "Could not connect with everybody: <the players>. Try again (make or join a lobby again)." */
static void OmLb_LinkFailText(char *body, char *t, const char *nicks) {
    Ps_Copy(body, nicks[0] != 0 ? "Could not connect with everybody:" : "Could not connect with everybody.", 400);
    if (nicks[0] != 0) {
        Ps_Cat(body, " ", 400);
        Ps_Cat(body, nicks, 400);
        Ps_Cat(body, ".", 400);
    }
    Ps_Copy(t, "Try again (make or join a lobby again).", 300);
    Ps_Cat(body, " ", 400);
    Ps_Cat(body, t, 400);
}

static void OmLb_EndSay(const Relay4MenuView *v, const char *title) {
    char body[400], t[300], nicks[120];
    const char *s = NULL;
    const char *w = v->endWord;
    s32 toLogin = 0;
    body[0] = 0;
    OmLb_Nicks(v, v->endSlots, nicks, 120);
    Port_OnlineProfile_TestSay("lobby: ended, R4END", v->end);
    switch (v->end) {
    case R4END_BACK:
        return;
    case R4END_CONNECT:
        s = "Could not reach the online service. Check your internet connection and try again.";
        break;
    case R4END_LOST:
        s = "The connection to the online service was lost.";
        break;
    case R4END_TOKEN:
        s = "Your sign-in is not valid any more. Sign in again in Profile.";
        toLogin = 1;
        break;
    case R4END_REFUSED:
        OmLb_RefusedText(w, body);
        if (strcmp(w, "bad_session") == 0) {
            toLogin = 1;
        }
        if (body[0] == 0) {
            Ps_Copy(body, "The online service said no:", 400);
            Ps_Cat(body, " ", 400);
            Ps_Cat(body, w, 400);
        }
        break;
    case R4END_CLOSED:
        if (strcmp(w, "link_failed") == 0) {
            /* (the owner, 2026-11-28: link_failed in plain words, and the lobby can be made / joined again at once) */
            OmLb_LinkFailText(body, t, nicks); /* (part randsel: "Could not connect with everybody", the names kept) */
        } else if (!OmLb_ClosedText(w, body)) {
            Ps_Copy(body, "The lobby was closed:", 400);
            Ps_Cat(body, " ", 400);
            Ps_Cat(body, w, 400);
        }
        break;
    case R4END_LINKS:
        OmLb_LinkFailText(body, t, nicks); /* (part randsel: "Could not connect with everybody", the names kept) */
        break;
    case R4END_LEFT:
        Ps_Copy(body, "A player left before the fight began:", 400);
        Ps_Cat(body, " ", 400);
        Ps_Cat(body, nicks, 400);
        Ps_Cat(body, ".", 400);
        break;
    case R4END_GONE:
        Ps_Copy(body, "These players stopped answering:", 400);
        Ps_Cat(body, " ", 400);
        Ps_Cat(body, nicks, 400);
        Ps_Cat(body, ". ", 400);
        Ps_Copy(t, "The session ended.", 300);
        Ps_Cat(body, t, 400);
        break;
    case R4END_NOTSAME:
        s = "The 4 games are not the same (the game's version or its data). Everyone needs the same version of the game.";
        break;
    default:
        s = "The online session could not go on. The game's log says more.";
        break;
    }
    if (s != NULL) {
        Ps_Copy(body, s, 400);
    }
    sLbPop = LB_POP_INFO;
    Ps_Copy(sLbPopTitle, title, 80);
    Ps_CopyRaw(sLbPopBody, body, 400); /* (already in the player's language) */
    sLbPopToLogin = toLogin;
    Port_OnlineProfile_TestSay("lobby: a window (1 the reason, 2 leave?)", LB_POP_INFO);
}

/* ------------------------------------------------------------------------------------------------------- the lobby */
static void OmLb_RoomReset(s32 host) {
    s32 k;
    sLbHost = host;
    for (k = 0; k < 4; k++) {
        sLbTeam[k] = k & 1; /* (the meeting point's slots as the game's: A = 0 and 2, B = 1 and 3) */
    }
    sLbDraw = 0;
    sLbHostWatch = sLbFightSeen = 0;
    sLbWatchAt = sLbPick = -1;
    sLbSlotSeen = -1;
    sLbStartAsked = sLbReadyAsked = sLbWelcomed = 0;
    sLbCopiedT = 0;
    sOmCur[OM_LROOM] = 0;
    for (k = 0; k < 4; k++) {
        sLbFree[k] = 0; /* (part lobbyfull) a free place starts empty; the host makes it a CPU */
    }
    sLbRulesOn = 0;
    sLbRuleCur = 0;
    sLbRoomDirty = host;
    sLbRoomT = 0;
}

/* ------------------------------------------------------------------------------------- (part lobbyfull) the rules */
static const char *const kLbRuleName[OM_LB_RULE_ROWS] = {"New mechanics", "Revive", "Fusion", "Fusion time", "Fusion buffs",
                                                         "CPU assists clashes", "1 vs 2 buffs", "Battle time", "CPU level"};
static const char *const kLbLvName[5] = {"Very Weak", "Weak", "Normal", "Strong", "Very Strong"};
static const s32 kLbRuleBit[7] = {0, 1, 2, -1, 6, 3, 7}; /* (rows 0..6: the switch's bit; row 3 is the fusion's time) */

/* The value of rule row i in `rules` / `lv`, as shown (English: translated by the table as every line). */
static void OmLb_RuleValue(s32 i, u32 rules, s32 lv, char *out) {
    static const char *const kTime[4] = {"180 s", "240 s", "360 s", "480 s"};
    if (i == 3) {
        u32 t = rules >> 4 & 3u;
        Ps_Copy(out, t == 1 ? "60 s" : t == 2 ? "No limit" : "30 s", 40);
    } else if (i == 7) {
        u32 t = rules >> 8 & 15u;
        Ps_CopyRaw(out, kTime[t < 4 ? t : 2], 40);
    } else if (i == 8) {
        Ps_Copy(out, kLbLvName[lv >= 0 && lv <= 4 ? lv : 2], 40);
    } else {
        Ps_Copy(out, (rules >> kLbRuleBit[i] & 1u) ? "On" : "Off", 40);
    }
}

/* Left / Right on rule row i (the host): the next value, round (the time never infinite). */
static void OmLb_RuleStep(s32 i, s32 dir) {
    if (i == 3) {
        u32 t = (sLbRules >> 4 & 3u) % 3u;
        t = (t + (dir > 0 ? 1u : 2u)) % 3u;
        sLbRules = (sLbRules & ~(3u << 4)) | t << 4;
    } else if (i == 7) {
        u32 t = (sLbRules >> 8 & 15u) % 4u;
        t = (t + (dir > 0 ? 1u : 3u)) % 4u;
        sLbRules = (sLbRules & ~(15u << 8)) | t << 8;
    } else if (i == 8) {
        sLbLv = (sLbLv + (dir > 0 ? 1 : 4)) % 5;
    } else {
        sLbRules ^= 1u << kLbRuleBit[i];
    }
    sLbRoomDirty = 1;
}

/* the free places as the room's "f": '-' a player's place now, C / E the free one's choice */
static void OmLb_RoomFree(const Relay4MenuView *v, char *out) {
    s32 k;
    for (k = 0; k < 4; k++) {
        out[k] = (v->mask >> k & 1) ? '-' : sLbFree[k] ? 'C' : 'E';
    }
    out[4] = 0; /* (part espect12: the watching leader sits in a spectator's place; place 0 is a place like the others) */
}

/* the kind a place is for this player: 0 a player there, 1 a CPU, 2 empty (the host's own choice, or the host's room) */
static s32 OmLb_PlaceKind(const Relay4MenuView *v, s32 k) {
    if (v->mask >> k & 1) {
        return 0;
    }
    if (sLbHost) {
        return sLbFree[k] ? 1 : 2;
    }
    return v->roomOn && v->roomFree[k] == 'C' ? 1 : 2;
}

/* The host may start: 2 players at least (the owner: "mínimo 2"), every other player ready, and (teams by hand) each team
   with 1 or 2 fighters; the CPU / empty places as chosen. */
static s32 OmLb_StartOk(const Relay4MenuView *v) {
    s32 k, n = OmLb_Here(v), fighters = 0, a = 0;
    if (n < 2 || OmLb_ReadyOthers(v) < OmLb_ReadyNeed(v)) {
        return 0;
    }
    for (k = 0; k < 4; k++) {
        if (OmLb_PlaceKind(v, k) != 2) {
            fighters++;
            a += sLbTeam[k] == 0;
        }
    }
    if (sLbDraw) {
        return fighters >= 2;
    }
    return a >= 1 && a <= 2 && fighters - a >= 1 && fighters - a <= 2;
}

/* Opens the lobby (create: 1, join: 2 with the keyboard's code); 1 = the room is up, 0 = not (a window says why, or it
   is asked again the next frames while the last lobby closes). */
static s32 OmLb_Open(s32 want) {
    s32 r = Relay4_MenuOpenHeld(want == 1, sLbKeyBuf); /* (the code is used only to join) */
    if (r == 0) {
        sLbOpenWant = want;
        return 0;
    }
    sLbOpenWant = 0;
    sLbOpenTries = 0;
    if (r < 0) {
        Relay4MenuView v;
        Relay4_MenuView(&v);
        OmLb_EndSay(&v, want == 1 ? "Could not create the lobby" : "Could not join the lobby");
        sOmPage = OM_LOBBY;
        Snd_PlaySe(1, 7);
        return 0;
    }
    OmLb_RoomReset(want == 1);
    sOmPage = OM_LROOM;
    Port_OnlineProfile_TestSay("lobby: opened (1 create, 2 join)", want);
    Snd_PlaySe(1, 1);
    return 1;
}

static void OmLb_Leave(void) {
    Relay4_MenuLeave();
    sOmPage = OM_LOBBY;
    Port_OnlineProfile_TestSay("lobby: left", 0);
}

/* The Lobby row of the first page (online_menu.c Om_HubEnter; it needs the account there). */
static s32 sLbAsAccount PORT_HOST; /* (part menus12) the Lobby was entered signed in (signing out meanwhile leaves it); else a guest */
static void OmLb_Enter(void) {
    PortLoginStatus st;
    Port_Login_Status(&st);
    sLbAsAccount = st.state == PORT_LOGIN_SIGNED_IN;
    Relay4_MenuGuest(!sLbAsAccount); /* (part menus12: the meeting point's hello with token "guest") */
    sOmPage = OM_LOBBY;
    Snd_PlaySe(1, 1);
}

/* the pages that keep the player's model on the right (the mock's: the lists) */
static s32 OmLb_ShowsModel(s32 page) {
    return page == OM_LOBBY;
}

/* --------------------------------------------------------------------------------------------------- the drawing */
/* Lobby: Create lobby | Join lobby, an inner list as the mock's (Ultimate Training's pills, the ladybug, the Menu
   font; rows 40 apart from 110), the title's emblem (Dragon Net Battle's icon). */
static void OmLb_DrawList(s32 cur) {
    f32 left = Ps_Left();
    f32 s = (512.0f - 2.0f * left) / 512.0f;
    f32 y0 = 110.0f, step = 40.0f, half = 14.0f, k = 1.05f, y, end, maxEnd = 0.0f;
    s32 i;
    char text[40];
    Om_Icon(4, left + 4.0f * s, 2.0f, left + 64.0f * s, 62.0f);
    end = sLbTextEnd > 0.0f ? sLbTextEnd + 26.0f : left + 322.0f;
    if (end > left + 322.0f) {
        end = left + 322.0f;
    }
    for (i = 0, y = y0; i < 2; i++, y += step) {
        s32 on = i == cur;
        Om_Pill(left + 6.0f * s, end, y, half, on, 0x80);
        if (on) {
            Om_Bug(left + 8.0f * s, y - half - 6.0f, left + 8.0f * s + 2.0f * half + 12.0f, y + half + 6.0f);
        }
    }
    for (i = 0, y = y0; i < 2; i++, y += step) {
        f32 tx = left + 47.0f * s, w;
        Ps_CopyRaw(text, i == 0 ? "Create lobby" : "Join lobby", 40);
        w = Om_Row(tx, y, text, k, 240.0f, i == cur ? 1 : 0);
        if (tx + w > maxEnd) {
            maxEnd = tx + w;
        }
    }
    sLbTextEnd = maxEnd;
}

/* The code's keyboard (the mock's, parts 272m / 282m: A..J, K..T, U..Z _ -, 0..9; the last row: case, Paste, Delete,
   OK). A code's letters only: the ones it never has (I, L, O, 0, 1, _, -, the case) dimmed. */
static const char kLbKeys[4][11] = { "ABCDEFGHIJ", "KLMNOPQRST", "UVWXYZ_-  ", "0123456789" };
static void OmLb_DrawKeys(void) {
    f32 l = 40.0f, x0 = l + 8.0f, x1 = 512.0f - l - 8.0f;
    f32 cw = (x1 - x0 - 32.0f) / 10.0f, kx, ky;
    s32 r, c;
    char t[48], u[8];
    Om_FullPanel(l);
    Ps_Text(x0 + 14.0f, 68.0f, "The lobby's code", 0.6f, 300.0f, 2);
    Om_Pill(x0 + 16.0f, x1 - 16.0f, 100.0f, 14.0f, 0, 0x80);
    Ps_CopyRaw(t, sLbKeyBuf, 48);
    if ((sOmFrames / 20) % 2 == 0 && sLbKeyLen < 5) {
        Ps_Cat(t, "_", 48);
    }
    Om_Row(x0 + 30.0f, 100.0f, t, 0.75f, 300.0f, 0);
    Om_Num(t, sLbKeyLen, 1, 0);
    Ps_Cat(t, " / 5", 48);
    Ps_Align(2);
    Ps_Text(x1 - 26.0f, Ps_TextTop(100.0f, 0.5f), t, 0.5f, 80.0f, 3);
    Ps_Align(0);
    for (r = 0, ky = 136.0f; r < 5; r++, ky += 34.0f) {
        for (c = 0, kx = x0 + 16.0f; c < 10; c++, kx += cw) {
            s32 on = sLbKeyCur == r * 10 + c;
            if (r < 4) {
                char ch = kLbKeys[r][c];
                s32 ok = OmLb_CodeOk(ch);
                if (ch == ' ') {
                    continue;
                }
                u[0] = ch;
                u[1] = 0;
                Om_Pill(kx + 2.0f, kx + cw - 2.0f, ky, 12.0f, on, ok ? 0x80 : 0x40);
                Ps_Align(1);
                Ps_Text(kx + cw * 0.5f, Ps_TextTop(ky, 0.7f), u, 0.7f, cw, ok ? 0 : 4);
                Ps_Align(0);
            } else if (c == 0 || c == 2 || c == 5 || c == 7) { /* case 2 wide (a code has none: dimmed), Paste 3, Delete 2, OK 3 */
                f32 w3 = cw * (c == 0 || c == 5 ? 2.0f : 3.0f);
                Om_Pill(kx + 2.0f, kx + w3 - 2.0f, ky, 12.0f, on, c == 0 ? 0x40 : 0x80);
                Ps_Align(1);
                Ps_Text(kx + w3 * 0.5f, Ps_TextTop(ky, 0.6f), c == 0 ? "abc" : c == 2 ? "Paste" : c == 5 ? "Delete" : "OK", 0.6f, w3, c == 0 ? 4 : 0);
                Ps_Align(0);
            }
        }
    }
    {   /* the ladybug beside the key */
        s32 kc = sLbKeyCur % 10, kr = sLbKeyCur / 10;
        f32 bx = x0 + 16.0f, by = 136.0f;
        for (c = 0; c < kc; c++) {
            bx += cw;
        }
        for (r = 0; r < kr; r++) {
            by += 34.0f;
        }
        Om_Bug(bx - 12.0f, by - 14.0f, bx + 12.0f, by + 10.0f);
    }
}

/* The room (a full page, the mock's P_LROOM without its watchers): the code, the 4 places in the meeting point's slot
   order (slot 0 = its leader), the leader's rows (Teams, Start the fight) or the Ready row of a player who joined. */
/* (part randsel; the owner: a colour of its own for the Lobby's window, the same window recoloured) The full pages' look
   (Om_FullPanel) with the Lobby's own copy of the kit's window (TBO_KIT_WINDOW_LOBBY: its inside another colour when it is
   read, port/src/gs/gs_draw.c); only the room's page. */
/* (part randsel; the owner: bars of a colour that goes with the midnight blue) The room's bars: Ultimate Training's teal
   pill drawn tinted (the chosen row's yellow one as it is). BT3_LOBBY_BARS (testing): 1 steel blue (the default), 2 ice
   silver, 0 the teal. */
extern char *getenv(const char *);
static void OmLb_Pill(f32 x0, f32 x1, f32 y, f32 half, s32 sel, s32 a) {
    static const u32 kBar[3] = {0u, 0xC07050u, 0xB0A0A0u};
    if (sLbBarLook < 0) {
        const char *e = getenv("BT3_LOBBY_BARS");
        sLbBarLook = e != NULL && e[0] >= '0' && e[0] <= '2' ? e[0] - '0' : 1;
    }
    sOmTint = sel ? 0u : kBar[sLbBarLook];
    Om_Pill(x0, x1, y, half, sel, a);
    sOmTint = 0u;
}

static void OmLb_RoomPanel(f32 p) {
    f32 l = Ps_Left();
    Ps_Rect(l, 56.0f, 512.0f - l, 448.0f, Ps_Rgba(0, 0, 0, 0x50), Ps_Rgba(0, 0, 0, 0x50));
    Ps_Panel(TBO_KIT_WINDOW_LOBBY, p + 8.0f, 60.0f, 512.0f - p - 8.0f, 332.0f, 0x80);
}

static void OmLb_DrawRoom(const Relay4MenuView *v) {
    f32 l = 40.0f, x0 = l + 8.0f, x1 = 512.0f - l - 8.0f, mid = 256.0f, y;
    s32 i, cur = sOmCur[OM_LROOM], n = OmLb_Here(v), nr = OmLb_ReadyOthers(v);
    char t[200], u[60];
    OmLb_RoomPanel(l);
    if (cur >= OM_LB_ROOM_ROWS) {
        cur = OM_LB_ROOM_ROWS - 1;
    }
    /* the code, big; L2 copies it */
    Ps_Text(x0 + 14.0f, 64.0f, "Lobby code:", 0.6f, 120.0f, 2);
    if (v->code[0] != 0) {
        Ps_CopyRaw(t, v->code, 200);
        Om_Row(x0 + 112.0f, 72.0f, t, 1.0f, 140.0f, 1);
        Ps_Copy(u, "Copy code", 60);
        Ps_CopyRaw(t, "{L2} ", 200);
        Ps_Cat(t, u, 200);
        Om_FsLine(x0 + 232.0f, 63.0f, t, 0.55f, 0, 0);
        if (sLbCopiedT > 0) {
            sLbCopiedT--;
            Ps_Text(x0 + 340.0f, 66.0f, "Copied!", 0.55f, 70.0f, 5);
        }
    } else {
        Ps_Text(x0 + 112.0f, 64.0f, "...", 0.6f, 60.0f, 4);
    }
    /* what is happening (part lobbyfull: 2 to 4 players; the free places are CPUs or empty) */
    if (v->phase == 1 || v->slot < 0) {
        Ps_CopyRaw(t, v->waking > 0 ? "The online service is waking up (this can take up to a minute)..." : "Connecting to the online service...", 200);
    } else if (v->playing != 0) { /* (part randsel) the players' fight goes on: this one waits here (a spectator, the watching leader) */
        Ps_Copy(t, "A fight is going on: the players come back to this room after it.", 200);
    } else if (sLbStartAsked || v->started || v->phase == 3) {
        Ps_CopyRaw(t, "Starting...", 200);
    } else if (n < 2) {
        Ps_Copy(t, "Waiting for players (2 at least):", 200);
        Ps_Cat(t, " ", 200);
        Om_Num(u, n, 1, 0);
        Ps_Cat(t, u, 200);
        Ps_Cat(t, " / 4", 200);
    } else if (nr < OmLb_ReadyNeed(v)) {
        Ps_Copy(t, "Waiting for everyone to be ready:", 200);
        Ps_Cat(t, " ", 200);
        Om_Num(u, nr, 1, 0);
        Ps_Cat(t, u, 200);
        Ps_Cat(t, " / ", 200);
        Om_Num(u, OmLb_ReadyNeed(v), 1, 0);
        Ps_Cat(t, u, 200);
    } else {
        Ps_CopyRaw(t, sLbHost ? "Everyone here is ready: start the fight (free places: CPU or empty)." : "Everyone is ready. Waiting for the leader to start.", 200);
    }
    Ps_Text(x0 + 14.0f, 88.0f, t, 0.5f, 380.0f, 2);
    {   /* the fight it makes: "1 vs 1" .. "2 vs 2" (CPUs and players together; empty places out) */
        s32 a = 0, b = 0, cpus = 0;
        for (i = 0; i < 4; i++) {
            s32 kind = OmLb_PlaceKind(v, i), team = sLbHost ? sLbTeam[i] : (v->roomOn ? v->roomTeams[i] == 'B' : i & 1);
            if (kind == 2) {
                continue;
            }
            cpus += kind == 1;
            if (team) {
                b++;
            } else {
                a++;
            }
        }
        Ps_Copy(t, "Fighters", 200);
        Ps_Cat(t, " (", 200);
        if (sLbDraw) {
            Om_Num(u, a + b, 1, 0);
            Ps_Cat(t, u, 200);
            Ps_Cat(t, ")", 200);
        } else {
            Om_Num(u, a, 1, 0);
            Ps_Cat(t, u, 200);
            Ps_Cat(t, " vs ", 200);
            Om_Num(u, b, 1, 0);
            Ps_Cat(t, u, 200);
            Ps_Cat(t, ")", 200);
        }
        Ps_Text(x0 + 14.0f, 108.0f, t, 0.5f, 160.0f, 2);
        (void)cpus;
    }
    Ps_Align(2);
    Ps_Text(x1 - 14.0f, 108.0f, sLbHost ? "You made this lobby: you lead it" : "You joined", 0.5f, 220.0f, sLbHost ? 5 : 3);
    Ps_Align(0);
    if (sLbRulesOn) { /* (part lobbyfull) the room's rules: the host changes them, the others see them */
        u32 rules = sLbHost ? sLbRules : v->roomOn ? v->roomRules : OM_LB_RULES_DEFAULT;
        s32 lv = sLbHost ? sLbLv : v->roomOn ? v->roomLv : 2;
        for (i = 0, y = 132.0f; i < OM_LB_RULE_ROWS; i++, y += 20.0f) {
            s32 on = i == sLbRuleCur, dim = (i == 3 || i == 4) && !(rules >> 2 & 1u);
            OmLb_Pill(x0 + 8.0f, x1 - 8.0f, y, 9.0f, on && sLbHost, dim ? 0x50 : 0x80);
            if (on && sLbHost) {
                Om_Bug(x0 + 6.0f, y - 12.0f, x0 + 30.0f, y + 12.0f);
            }
            Ps_Text(x0 + 36.0f + (i == 3 || i == 4 ? 16.0f : 0.0f), Ps_TextTop(y, 0.5f), kLbRuleName[i], 0.5f, 200.0f, dim ? 4 : 0);
            OmLb_RuleValue(i, rules, lv, u);
            Ps_Align(2);
            Ps_CopyRaw(t, sLbHost ? "< " : "", 200);
            Ps_Cat(t, u, 200);
            Ps_Cat(t, sLbHost ? " >" : "", 200);
            Ps_Text(x1 - 20.0f, Ps_TextTop(y, 0.5f), t, 0.5f, 160.0f, 1);
            Ps_Align(0);
        }
        return;
    }
    /* the places */
    for (i = 0, y = 133.0f; i < 4; i++, y += 21.0f) {
        s32 here = (v->mask >> i) & 1, on = sLbHost && cur == i, kind = OmLb_PlaceKind(v, i);
        s32 picked = sLbHost && sLbPick == i; /* (part randsel) the person the leader's L1 picked */
        OmLb_Pill(x0 + 8.0f, x1 - 8.0f, y, 10.0f, on || picked, 0x80);
        if (on) {
            Om_Bug(x0 + 6.0f, y - 13.0f, x0 + 32.0f, y + 13.0f);
        }
        if (here) {
            s32 rk = OmLb_RankIdx(v->rank[i]); /* (part espect12; the owner) the ranked rank letter left of the nick */
            Ps_CopyRaw(t, v->nick[i], 200);
            if (i == v->slot) {
                Ps_Copy(u, "(you)", 60);
                Ps_Cat(t, " ", 200);
                Ps_Cat(t, u, 200);
            }
            if (rk >= 0) {
                Ps_Rank(rk, x0 + 45.0f, y, 17.0f, 0x80);
            }
            Ps_Text(x0 + 57.0f, Ps_TextTop(y, 0.55f), t, 0.55f, 139.0f, 0); /* (the nicks in one column, with or without a letter) */
        } else { /* (part lobbyfull) a free place: a CPU or empty (the host chooses each one; a player may still join it) */
            Ps_Copy(t, "Free", 200);
            Ps_Cat(t, ": ", 200);
            Ps_Copy(u, kind == 1 ? "CPU" : "Empty", 60);
            Ps_Cat(t, u, 200);
            Ps_Text(x0 + 36.0f, Ps_TextTop(y, 0.55f), t, 0.55f, 160.0f, kind == 1 ? 3 : 4);
        }
        if (i == OmLb_Lead(v) && here) { /* (part espect12: the leader's place, wherever he sits) */
            Ps_Text(x0 + 200.0f, Ps_TextTop(y, 0.5f), "Leader", 0.5f, 60.0f, 1);
        }
        if (here) {
            s32 ready = (v->ready >> i) & 1, conn = (v->conn >> i) & 1;
            if ((v->playing >> i) & 1) {
                Ps_Text(x0 + 262.0f, Ps_TextTop(y, 0.5f), "Fighting", 0.5f, 90.0f, 3); /* (part randsel: seen from the room) */
            } else if (!conn) {
                Ps_Text(x0 + 262.0f, Ps_TextTop(y, 0.5f), "Disconnected", 0.5f, 90.0f, 4);
            } else if (i == OmLb_Lead(v)) {
                Ps_Text(x0 + 262.0f, Ps_TextTop(y, 0.5f), "Ready", 0.5f, 90.0f, 5);
            } else {
                Ps_Text(x0 + 262.0f, Ps_TextTop(y, 0.5f), ready ? "Ready" : "Not ready", 0.5f, 90.0f, ready ? 5 : 4);
            }
        }
        if (kind != 2 && (sLbHost || v->roomOn)) {
            s32 team = sLbHost ? sLbTeam[i] : v->roomTeams[i] == 'B';
            s32 drawn = sLbHost ? sLbDraw : v->roomTeams[i] == '?';
            Ps_Align(2);
            Ps_Text(x1 - 20.0f, Ps_TextTop(y, 0.55f), drawn ? "Team ?" : team == 0 ? "Team A" : "Team B", 0.5f, 70.0f, drawn ? 4 : team == 0 ? 3 : 7);
            Ps_Align(0);
        }
    }
    for (i = 4; i < 8; i++) { /* (part randsel) the 4 spectators' places, two by two */
        f32 cx0 = (i & 1) ? mid + 4.0f : x0 + 8.0f, cx1 = (i & 1) ? x1 - 8.0f : mid - 4.0f;
        f32 cy = 218.0f + 19.0f * (f32)((i - 4) >> 1);
        s32 lead = i == OmLb_WatchAt(v), here = (v->mask >> i) & 1, on = sLbHost && cur == i;
        s32 picked = sLbHost && sLbPick == i;
        OmLb_Pill(cx0, cx1, cy, 9.0f, on || picked, here ? 0x80 : 0x50);
        if (on) {
            Om_Bug(cx0 - 2.0f, cy - 12.0f, cx0 + 22.0f, cy + 12.0f);
        }
        if (lead) { /* (part randsel) the watching leader, here */
            Ps_Align(2);
            Ps_Text(cx1 - 12.0f, Ps_TextTop(cy, 0.45f), "Leader", 0.45f, 60.0f, 1);
            Ps_Align(0);
        }
        if (here) {
            Ps_CopyRaw(t, v->nick[i], 200); /* (part espect12: the watching leader sits here himself) */
            if (i == v->slot) {
                Ps_Copy(u, "(you)", 60);
                Ps_Cat(t, " ", 200);
                Ps_Cat(t, u, 200);
            }
        } else {
            Ps_Copy(t, "Spectator: free", 200);
        }
        if (here) { /* (part espect12) the rank letter left of the nick (the nicks in one column) */
            if (OmLb_RankIdx(v->rank[i]) >= 0) {
                Ps_Rank(OmLb_RankIdx(v->rank[i]), cx0 + 36.0f, cy, 15.0f, 0x80);
            }
            Ps_Text(cx0 + 46.0f, Ps_TextTop(cy, 0.5f), t, 0.5f, cx1 - cx0 - 52.0f, 0);
        } else {
            Ps_Text(cx0 + 28.0f, Ps_TextTop(cy, 0.5f), t, 0.5f, cx1 - cx0 - 34.0f, here ? 0 : 4);
        }
    }
    if (sLbHost) { /* the leader's rows: the teams' way, the rules, and start */
        s32 can = OmLb_StartOk(v) && v->candsOk && !sLbStartAsked;
        s32 watch = v->playing != 0 && v->slot >= 0 && !((v->playing >> v->slot) & 1); /* (part espect12b) the fight goes on: watch it */
        for (i = 0, y = 260.0f; i < 3; i++, y += 20.0f) {
            s32 on = cur == 8 + i, dim = i == 2 && !can && !watch;
            OmLb_Pill(x0 + 8.0f, x1 - 8.0f, y, 10.0f, on, dim ? 0x50 : 0x80);
            if (on) {
                Om_Bug(x0 + 6.0f, y - 13.0f, x0 + 32.0f, y + 13.0f);
            }
            Ps_Text(x0 + 36.0f, Ps_TextTop(y, 0.55f), i == 0 ? "Teams" : i == 1 ? "Rules" : watch ? "Watch the fight" : "Start the fight", 0.55f, 200.0f, dim ? 4 : 0);
            Ps_Align(2);
            if (i == 0) {
                Ps_Text(x1 - 20.0f, Ps_TextTop(y, 0.55f), sLbDraw ? "< Drawn at random >" : "< Chosen by the leader >", 0.55f, 220.0f, 1);
            } else if (i == 1) {
                Ps_Copy(t, kLbLvName[sLbLv], 200);
                Ps_Copy(u, "CPU level", 60);
                Ps_Cat(u, ": ", 60);
                Ps_Cat(u, t, 60);
                Ps_Text(x1 - 20.0f, Ps_TextTop(y, 0.55f), u, 0.5f, 220.0f, 3);
            }
            Ps_Align(0);
        }
    } else if (v->slot >= 4 && v->playing != 0) { /* (part espect12b) a spectator while the fight goes on: Watch the fight */
        y = 264.0f;
        OmLb_Pill(x0 + 8.0f, x1 - 8.0f, y, 11.0f, 1, 0x80);
        Om_Bug(x0 + 6.0f, y - 14.0f, x0 + 32.0f, y + 14.0f);
        Ps_Text(x0 + 36.0f, Ps_TextTop(y, 0.55f), "Watch the fight", 0.55f, 200.0f, 0);
        Ps_Align(1);
        Ps_Text(mid, 288.0f, "The players are fighting: watch their fight (you cannot send messages).", 0.5f, 380.0f, 4);
        Ps_Align(0);
    } else if (v->slot >= 4) { /* (part randsel) a spectator: no Ready (the leader may move him to play) */
        Ps_Align(1);
        Ps_Text(mid, 266.0f, "You watch this lobby. The leader chooses who plays and who watches.", 0.5f, 380.0f, 3);
        Ps_Align(0);
    } else { /* a player who joined: Ready (once) */
        s32 done = sLbReadyAsked || (v->slot >= 0 && v->slot < 4 && ((v->ready >> v->slot) & 1));
        y = 264.0f;
        OmLb_Pill(x0 + 8.0f, x1 - 8.0f, y, 11.0f, !done, done ? 0x50 : 0x80);
        if (!done) {
            Om_Bug(x0 + 6.0f, y - 14.0f, x0 + 32.0f, y + 14.0f);
        }
        Ps_Text(x0 + 36.0f, Ps_TextTop(y, 0.55f), done ? "You are ready" : "Ready", 0.55f, 200.0f, done ? 5 : 0);
        Ps_Align(1);
        Ps_Text(mid, 288.0f, "The leader chooses the teams, the CPUs and the rules, and starts the fight.", 0.5f, 380.0f, 4);
        Ps_Align(0);
    }
}

static void OmLb_DrawGo(void) {
    Om_FullPanel(40.0f);
    Ps_Align(1);
    if (sLbSpecGo) { /* (part espect12b) the spectator's loading page: held on the screen while the fight is computed from its start */
        Om_Row(256.0f, 170.0f, "Joining the fight as a spectator...", 1.0f, 380.0f, 1);
        Ps_Text(256.0f, 200.0f, "The fight is computed from its start: a moment, then it goes on live.", 0.5f, 380.0f, 3);
    } else {
        Om_Row(256.0f, 180.0f, "Connecting to the other players...", 1.0f, 380.0f, 1);
    }
    Ps_Align(0);
}

/* The page's title (online_menu.c Om_Title) and its lower box's line (Om_Help; English, translated whole there). */
static void OmLb_Title(char *out) {
    Ps_CopyRaw(out, sOmPage == OM_LKEYS ? "Join Lobby" : "Lobby", 40);
}
static void OmLb_Help(char *out) {
    const char *s = "";
    switch (sOmPage) {
    case OM_LOBBY:
        s = sOmCur[OM_LOBBY] == 0 ? "Make a lobby and get its code: give it to your friends (1 to 3). You lead it: teams, CPUs in the free places, the rules. 1 vs 1 to 2 vs 2; it gives no points."
                                  : "Join a friend's lobby: type its code (5 letters and numbers).";
        break;
    case OM_LKEYS:
        s = "{X} type. {S} delete. {L2} paste. {ST} join. {T} back. A code has 5 letters and numbers. Or type on the PC keyboard: Enter joins, Esc back, Ctrl+V paste.";
        break;
    case OM_LROOM:
        if (sLbRulesOn) { /* (part lobbyfull) */
            s = sLbHost ? "{UD} choose. {LR} change: the rules of the lobby, for everyone (no infinite time). {T} back to the lobby."
                        : "The rules the leader chose for this lobby. {T} back to the lobby.";
        } else {
            if (sLbHost) { /* (part espect12b; the owner: the panel follows the cursor, the options of the row it is on, short) */
                s32 c = sOmCur[OM_LROOM], taken = c <= 7 && OmLb_Taken(&sLbV, c), me = c == OmLb_Lead(&sLbV), fight = sLbV.playing != 0;
                s = sLbPick >= 0 ? "{X} on a place: he moves there (somebody's place: the two swap). {T} cancel."
                  : c < 4 && fight && taken ? (me ? "You are in this fight's place." : "Fighting. {O} remove him (the fight ends).")
                  : c < 4 && fight ? "A free fighter's place."
                  : c < 4 && !taken ? "{L1} add or remove a CPU. {LR} change the team."
                  : c < 4 && me ? "{X} move yourself. {S} watch. {LR} change the team."
                  : c < 4 ? "{X} move him. {O} remove him. {LR} change the team."
                  : c <= 7 && taken && me ? (fight ? "You watch from here." : "{X} move yourself. {S} play.")
                  : c <= 7 && taken ? (fight ? "{O} remove him." : "{X} move him. {O} remove him.")
                  : c <= 7 ? "A free spectator's place. {L1} invite a friend."
                  : c == 8 ? "{LR} the teams: chosen by the leader or drawn at random."
                  : c == 9 ? "{X} the advanced rules. {LR} the CPU level."
                  : fight ? "{X} watch the fight. {L1} invite a friend."
                          : "{X} start the fight. {L1} invite a friend.";
                Ps_CopyRaw(out, s, 400); /* (translated whole where it is drawn, as the others) */
                return;
            }
            s = sLbV.slot >= 4 && sLbV.playing != 0 ? "The players are fighting: {X} watch their fight. {S} the lobby's rules. {L2} copy the code. {T} leave."
                        : sLbV.slot >= 4 ? "You watch: the leader chooses who plays. {S} the lobby's rules. {L2} copy the code. {T} leave."
                                         : "{X} Ready when you are (leave the lobby to undo it). {S} the lobby's rules. The leader chooses the teams, the CPUs and the rules. {L2} copy the code. {T} leave.";
            {   /* (part lobbyfull) in a group: R1 brings the partner */
                PortHubParty p;
                Port_Hub_Party(&p);
                if (p.members == 2) {
                    Ps_CopyRaw(out, s, 400);
                    Ps_Cat(out, " {R1} bring your group partner.", 400);
                    return;
                }
                if (!sLbHost || (sLbPick < 0 && sOmCur[OM_LROOM] > 7)) {
                    /* (part friends) L1: a friend online gets the code (out of a group: the box has room); each piece translated.
                       (integ11) the leader's L1 on a place moves people (part randsel): his "invite a friend" is L1 on
                       Teams / Rules / Start */
                    char l1[80];
                    Ps_Copy(out, s, 400);
                    Ps_Copy(l1, " {L1} invite a friend.", 80);
                    Ps_Cat(out, l1, 400);
                    return;
                }
            }
        }
        break;
    default:
        s = sLbSpecGo ? "Joining the fight as a spectator..." : "Connecting to the other players..."; /* (part espect12b) */
        break;
    }
    Ps_CopyRaw(out, s, 400);
}

/* ------------------------------------------------------------------------------------------------ the pages' input */
static void OmLb_KeysDone(void) {
    if (sLbKeyLen < 5) {
        Snd_PlaySe(1, 7);
        Port_OnlineProfile_TestSay("lobby keyboard: OK refused, length", sLbKeyLen);
        return;
    }
    Port_OnlineProfile_TestSay("lobby keyboard: OK, join", sLbKeyLen);
    OmLb_Open(2);
}
static void OmLb_KeyType(char ch) {
    if (ch >= 'a' && ch <= 'z') {
        ch = (char)(ch - 'a' + 'A');
    }
    if (OmLb_CodeOk(ch) && sLbKeyLen < 5) {
        sLbKeyBuf[sLbKeyLen++] = ch;
        sLbKeyBuf[sLbKeyLen] = 0;
    }
}
/* What the PC keyboard / a paste typed (8 Backspace, 13 Enter = OK, 27 Esc = back); spaces and dashes of a pasted
   code are left out, its small letters made capitals. */
static void OmLb_KeysTake(void) {
    s32 c;
    while ((c = PortTbo_TextRead()) != 0) {
        if (c == 8) {
            if (sLbKeyLen > 0) {
                sLbKeyBuf[--sLbKeyLen] = 0;
                Snd_PlaySe(1, 2);
            }
        } else if (c == 13) {
            OmLb_KeysDone();
            return;
        } else if (c == 27) {
            sOmPage = OM_LOBBY;
            Snd_PlaySe(1, 2);
            return;
        } else {
            OmLb_KeyType((char)c);
        }
    }
}
static void OmLb_KeysInput(Pad *pad) {
    u32 pr = pad->gamePressed, rp = pad->gameRepeat;
    s32 r = sLbKeyCur / 10, c = sLbKeyCur % 10, moved = 0;
    if (rp & (PADG_LEFT | PADG_RIGHT | PADG_LEFT2 | PADG_RIGHT2)) {
        s32 d = (rp & (PADG_RIGHT | PADG_RIGHT2)) ? 1 : -1;
        if (r == 4) { /* Paste, Delete, OK (the case key is dimmed: skipped) */
            s32 a = c == 2 ? 0 : c == 5 ? 1 : 2;
            a = (a + d + 3) % 3;
            c = a == 0 ? 2 : a == 1 ? 5 : 7;
        } else {
            do {
                c = (c + d + 10) % 10;
            } while (kLbKeys[r][c] == ' ');
        }
        moved = 1;
    } else if (rp & (PADG_UP | PADG_DOWN | PADG_UP2 | PADG_DOWN2)) {
        s32 d = (rp & (PADG_DOWN | PADG_DOWN2)) ? 1 : -1;
        r = (r + d + 5) % 5;
        if (r == 4) {
            c = c < 5 ? 2 : c < 7 ? 5 : 7;
        } else if (kLbKeys[r][c] == ' ') {
            c = 7;
        }
        moved = 1;
    }
    if (moved) {
        sLbKeyCur = r * 10 + c;
        Snd_PlaySe(1, 0);
        return;
    }
    OmLb_KeysTake();
    if (sOmPage != OM_LKEYS) {
        return;
    }
    if (pr & PADG_L2) {
        while (PortTbo_TextRead() != 0) {
        }
        PortTbo_PasteText();
        Snd_PlaySe(1, 1);
    } else if (pr & PADG_SQUARE) {
        if (sLbKeyLen > 0) {
            sLbKeyBuf[--sLbKeyLen] = 0;
            Snd_PlaySe(1, 2);
        }
    } else if (pr & PADG_START) {
        OmLb_KeysDone();
    } else if (pr & PADG_CROSS) {
        if (r == 4) {
            if (c == 2) {
                while (PortTbo_TextRead() != 0) {
                }
                PortTbo_PasteText();
                Snd_PlaySe(1, 1);
            } else if (c == 5) {
                if (sLbKeyLen > 0) {
                    sLbKeyBuf[--sLbKeyLen] = 0;
                }
                Snd_PlaySe(1, 2);
            } else if (c == 7) {
                OmLb_KeysDone();
            } else {
                Snd_PlaySe(1, 7);
            }
        } else {
            char ch = kLbKeys[r][c];
            if (OmLb_CodeOk(ch) && sLbKeyLen < 5) {
                OmLb_KeyType(ch);
                Snd_PlaySe(1, 1);
            } else {
                Snd_PlaySe(1, 7);
            }
        }
    } else if (pr & PADG_TRIANGLE) {
        sOmPage = OM_LOBBY;
        Snd_PlaySe(1, 2);
    }
}

/* The leader starts: the teams two and two (by hand, or drawn now), then the meeting point is told (its "ready"). */
static void OmLb_Start(const Relay4MenuView *v) {
    char teams[8], free[8];
    s32 i, n = OmLb_Here(v);
    if (sLbRoomDirty && !sLbStartAsked) { /* (part randsel) the room's last change not told yet: the meeting point would take
                                             the others' ready back on it (a moment: it goes out within 1.5 s) */
        Snd_PlaySe(1, 7);
        return;
    }
    if (n < 2 || OmLb_ReadyOthers(v) < OmLb_ReadyNeed(v) || !v->candsOk || sLbStartAsked) {
        if (n < 2 && !sLbStartAsked) {
            OmLb_PopOpen(LB_POP_INFO, "Start the fight", "A lobby needs 2 players at least. The free places can be CPUs or stay empty.");
        }
        Snd_PlaySe(1, 7);
        return;
    }
    if (sLbDraw) { /* (part lobbyfull) the fighters (players and CPUs) drawn into two teams of 1 or 2: one of every split alike */
        s32 f[4], nf = 0, j, pick;
        for (i = 0; i < 4; i++) {
            if (OmLb_PlaceKind(v, i) != 2) {
                f[nf++] = i;
            }
        }
        for (i = nf - 1; i > 0; i--) { /* (a shuffle, then the first half is team A) */
            s32 t;
            sLbSeed = sLbSeed * 1103515245u + 12345u + (u32)sOmFrames;
            j = (s32)((sLbSeed >> 16) % (u32)(i + 1));
            t = f[i];
            f[i] = f[j];
            f[j] = t;
        }
        sLbSeed = sLbSeed * 1103515245u + 12345u;
        pick = nf == 3 ? 1 + (s32)((sLbSeed >> 16) & 1u) : nf / 2; /* (3 fighters: 1 vs 2 or 2 vs 1) */
        for (i = 0; i < nf; i++) {
            sLbTeam[f[i]] = i < pick ? 0 : 1;
        }
        sLbDraw = 0; /* (the drawn teams shown) */
        sLbRoomDirty = 1;
    }
    if (!OmLb_StartOk(v)) {
        OmLb_PopOpen(LB_POP_INFO, "Teams", "Each team needs 1 or 2 fighters (players or CPUs): move one with Left / Right, or make a free place a CPU with Square.");
        Snd_PlaySe(1, 7);
        return;
    }
    for (i = 0; i < 4; i++) {
        s32 kind = OmLb_PlaceKind(v, i);
        teams[i] = sLbTeam[i] == 0 ? 'A' : 'B';
        free[i] = kind == 0 ? 'H' : kind == 1 ? 'C' : 'E';
    }
    teams[4] = free[4] = 0; /* (part espect12: a watching leader sits in a spectator's place: no W) */
    if (Relay4_MenuStartLobby(teams, free, sLbRules, sLbLv)) {
        sLbStartAsked = 1;
        printf("bt3: online menu: lobby: the leader starts (teams %s, places %s, rules %06x, CPU level %d)%c", teams, free, (unsigned)sLbRules, (int)sLbLv, 10);
        Snd_PlaySe(1, 1);
    } else {
        Snd_PlaySe(1, 7);
    }
}

/* (part randsel; the owner: the cursor follows the bars as they lie) Up / Down / Left / Right in the room: the 4 places
   one under the other (0..3), the spectators' 2 x 2 grid (4 5 / 6 7), then Teams, Rules, Start the fight (8..10). */
static void OmLb_RoomMove(s32 side) {
    static const s8 kDown[OM_LB_ROOM_ROWS] = {1, 2, 3, 4, 6, 7, 8, 8, 9, 10, 0};
    static const s8 kUp[OM_LB_ROOM_ROWS] = {10, 0, 1, 2, 3, 3, 4, 5, 6, 8, 9};
    Pad *pad = &gPad[0];
    s32 c = sOmCur[OM_LROOM], was;
    if (c < 0 || c >= OM_LB_ROOM_ROWS) {
        c = 0;
    }
    was = c;
    if (pad->gameRepeat & (PADG_DOWN | PADG_DOWN2)) {
        c = kDown[c];
    } else if (pad->gameRepeat & (PADG_UP | PADG_UP2)) {
        c = kUp[c];
    } else if (side != 0 && c >= 4 && c <= 7) {
        c = (c & 1) ? (side < 0 ? c - 1 : c) : (side > 0 ? c + 1 : c);
    }
    sOmCur[OM_LROOM] = c;
    if (c != was) {
        Port_OnlineProfile_TestSay("lobby: room cursor", c);
        Snd_PlaySe(1, 0);
    }
}

/* Sends the room now (not 1.5 s later): a seat that follows needs the leader's place told first. */
static void OmLb_RoomSendNow(const Relay4MenuView *v) {
    char fr[8], tm[8];
    s32 k;
    OmLb_RoomFree(v, fr);
    for (k = 0; k < 4; k++) {
        tm[k] = sLbDraw ? '?' : sLbTeam[k] == 0 ? 'A' : 'B';
    }
    tm[4] = 0;
    Relay4_MenuRoom(sLbRules, fr, tm, sLbLv, -1); /* (part espect12: the leader sits in his own place; no w) */
    sLbRoomDirty = 0;
    sLbRoomT = 90;
}

/* (part randsel; the owner: the leader moves himself as anyone else) The leader put on place `to`. (part espect12) He sits
   in it as anyone (the meeting point's seat): a free place, he moves; somebody's, the two swap (a spectator there goes to
   play in the leader's place, a player there goes to watch in his). Also with the room full (4 play + 4 watch). */
static void OmLb_PickPlace(const Relay4MenuView *v, s32 who, s32 to) {
    s32 from = OmLb_Lead(v);
    (void)who;
    if (to < 0) {
        OmLb_PopOpen(LB_POP_INFO, "Move a person", "No free place there: pick yourself with X, then X on a person to swap places with him.");
        Snd_PlaySe(1, 7);
        return;
    }
    if (to == from || !Relay4_MenuSeat(from, to)) {
        Snd_PlaySe(1, 7);
        return;
    }
    if (to < 4) {
        sLbFree[to] = 0;
    }
    sLbRoomDirty = 1;
    Port_OnlineProfile_TestSay(to >= 4 ? "lobby: the leader watches from place" : "lobby: the leader plays at place", to);
    Snd_PlaySe(1, 0);
}

static void OmLb_RoomInput(Pad *pad, const Relay4MenuView *v) {
    u32 pr = pad->gamePressed | (sLbScrL1 ? PADG_CROSS : 0u); /* (part espect12b: the script's P is the leader's move, X now) */
    sLbScrL1 = 0;
    s32 side = Ps_Side(), cur;
    if (pr & PADG_L2) { /* the code onto the system's clipboard */
        if (v->code[0] != 0) {
            PortTbo_Copy(v->code);
            sLbCopiedT = 150;
            Snd_PlaySe(1, 1);
            Port_OnlineProfile_TestSay("lobby: the code copied", 5);
        }
        return;
    }
    if ((pr & PADG_L1) && sLbHost && sOmCur[OM_LROOM] < 4 && !OmLb_Taken(v, sOmCur[OM_LROOM])) {
        /* (part espect12b; the owner: "que el L1 sea el que reemplaza un espacio vacio por una CPU") the leader's L1 on a free
           fighter's place: a CPU there or empty again (it was Square) */
        if (!sLbStartAsked && v->playing == 0) {
            sLbFree[sOmCur[OM_LROOM]] ^= 1;
            sLbRoomDirty = 1;
            Snd_PlaySe(1, 0);
        } else {
            Snd_PlaySe(1, 7);
        }
        return;
    }
    if ((pr & PADG_L1) && !sLbAsAccount && sLbPick < 0) {
        Snd_PlaySe(1, 7); /* (part menus12) a guest has no friends to invite (integration 12: the condition of the invite below) */
        return;
    }
    if ((pr & PADG_L1) && sLbPick < 0) {
        /* (part friends) L1: the code to a friend online (a window with them). (part espect12b) the leader's too, everywhere but a
           free fighter's place (there it is the CPU, above) */
        OmFr_PickOpen(v->code);
        return;
    }
    if (pr & PADG_R1) { /* (part lobbyfull) the code to the group partner (any member of the lobby) */
        if (OmLb_OfferSend(v)) {
            Snd_PlaySe(1, 1);
            Port_OnlineProfile_TestSay("lobby: the code sent to the group partner", 1);
        } else {
            Snd_PlaySe(1, 7);
        }
        return;
    }
    if (sLbRulesOn) { /* (part lobbyfull) the rules list: the host changes them; Triangle / Circle back to the room */
        if (pr & (PADG_TRIANGLE | PADG_CIRCLE)) {
            sLbRulesOn = 0;
            Snd_PlaySe(1, 2);
            return;
        }
        if (!sLbHost || sLbStartAsked) {
            if (Ps_Side() != 0 || (pr & PADG_CROSS)) {
                Snd_PlaySe(1, 7);
            }
            return;
        }
        Ps_Move(&sLbRuleCur, OM_LB_RULE_ROWS);
        if (Ps_Side() != 0 || (pr & PADG_CROSS)) {
            OmLb_RuleStep(sLbRuleCur, Ps_Side() < 0 ? -1 : 1);
            Snd_PlaySe(1, 0);
        }
        return;
    }
    if (pr & PADG_SQUARE) { /* (part lobbyfull) Square: the host makes a free place a CPU or empty; the others see the rules */
        s32 c0 = sOmCur[OM_LROOM];
        if (!sLbHost) {
            sLbRulesOn = 1;
            sLbRuleCur = 0;
            Snd_PlaySe(1, 1);
        } else if (!sLbStartAsked && v->playing == 0 && c0 == OmLb_Lead(v)) {
            /* (part randsel) his own place: the leader goes to watch (the first free spectator's place) or back to play (the
               first free player's place); (part espect12) none free: a window (L1 swaps him with a person) */
            s32 k, to = -1, lo = OmLb_HostWatches(v) ? 0 : 4;
            for (k = lo; k < lo + 4 && to < 0; k++) {
                if (!OmLb_Taken(v, k)) {
                    to = k;
                }
            }
            OmLb_PickPlace(v, 0, to);
        } else {
            Snd_PlaySe(1, 7); /* (part espect12b: a free place's CPU is L1 now) */
        }
        return;
    }
    if (sLbHost && (pr & PADG_CROSS) && sOmCur[OM_LROOM] <= 7 && (sLbPick >= 0 || OmLb_Taken(v, sOmCur[OM_LROOM])) &&
        !sLbStartAsked && v->playing == 0) {
        /* (part randsel; espect12b, the owner: "que sea con la X, no con el L1") the leader moves people: X on a person picks
           him, X on a place puts him there (a free place: he moves; somebody's: the two swap, also with every place taken) */
        s32 c0 = sOmCur[OM_LROOM], who;
        who = c0; /* (part espect12: the leader is in his own place like anyone) */
        if (sLbPick < 0) {
            if (OmLb_Taken(v, c0)) {
                sLbPick = who;
                Port_OnlineProfile_TestSay("lobby: the leader picked place", c0);
                Snd_PlaySe(1, 1);
            } else {
                Snd_PlaySe(1, 7);
            }
            return;
        }
        if (who == sLbPick) { /* (X on the same one again: nothing) */
            sLbPick = -1;
            Snd_PlaySe(1, 2);
            return;
        }
        {
            s32 from = sLbPick;
            sLbPick = -1;
            if (from == OmLb_Lead(v)) {
                OmLb_PickPlace(v, 0, c0);
            } else if (who == OmLb_Lead(v)) { /* (a person put on the leader: as the leader put on that person's place) */
                OmLb_PickPlace(v, 0, from);
            } else if (Relay4_MenuSeat(from, c0)) {
                if (c0 < 4) {
                    sLbFree[c0] = 0;
                }
                if (from < 4 && !OmLb_Taken(v, c0)) {
                    sLbFree[from] = 0;
                }
                sLbRoomDirty = 1;
                Port_OnlineProfile_TestSay("lobby: the leader moved a person to place", c0);
                Snd_PlaySe(1, 0);
            } else {
                Snd_PlaySe(1, 7);
            }
        }
        return;
    }
    if (pr & (PADG_TRIANGLE | PADG_CIRCLE)) {
        if (sLbPick >= 0) { /* (part randsel) Triangle / Circle: the pick undone */
            sLbPick = -1;
            Snd_PlaySe(1, 2);
            return;
        }
        if (!(pr & PADG_TRIANGLE)) {
            /* (part espect12; the owner) Circle on a person: the leader removes him (a window: Cancel / Remove / Ban); also
               while the players fight (expelling a fighter ends the fight, a spectator does not) */
            s32 c0 = sOmCur[OM_LROOM];
            if (sLbHost && c0 >= 0 && c0 <= 7 && c0 != OmLb_Lead(v) && OmLb_Taken(v, c0) && (v->playing != 0 || !sLbStartAsked)) {
                sLbKickAt = c0;
                sLbKickCur = 0;
                Ps_CopyRaw(sLbKickNick, v->nick[c0], 48);
                OmLb_PopOpen(LB_POP_KICK, "Remove from the lobby", "");
                Snd_PlaySe(1, 1);
            }
            return;
        }
        OmLb_PopOpen(LB_POP_LEAVE, "Leave the lobby?", sLbHost ? "You made this lobby: it closes for everyone." : "You can join it again with its code.");
        Snd_PlaySe(1, 2);
        return;
    }
    if (v->playing != 0 && v->slot >= 0 && !((v->playing >> v->slot) & 1) && (pr & PADG_CROSS) && (!sLbHost || sOmCur[OM_LROOM] == 10)) {
        /* (part espect12b; the owner: "Mirar la pelea" from the room while it goes on) */
        if (Relay4_SpecWatch(1)) {
            Port_OnlineProfile_TestSay("lobby: watch the fight asked", 1);
            Snd_PlaySe(1, 1);
        } else {
            Snd_PlaySe(1, 7);
        }
        return;
    }
    if (!sLbHost) { /* a player who joined: Ready, once */
        if (pr & (PADG_CROSS | PADG_START)) {
            if (v->slot < 4 && !sLbReadyAsked && Relay4_MenuReady()) {
                sLbReadyAsked = 1;
                Port_OnlineProfile_TestSay("lobby: ready", 1);
                Snd_PlaySe(1, 1);
            } else {
                Snd_PlaySe(1, 7);
            }
        } else if (side != 0) {
            Snd_PlaySe(1, 7); /* (only the leader changes the lobby) */
        }
        return;
    }
    if (sLbStartAsked && v->playing == 0) {
        return;
    }
    OmLb_RoomMove(side);
    if (sLbStartAsked) { /* (part espect12) the players fight: the watching leader moves the cursor (Circle removes), no more */
        return;
    }
    cur = sOmCur[OM_LROOM];
    if (side != 0 && cur >= 4 && cur <= 7) {
        /* (the spectators' grid: Left / Right moved the cursor, OmLb_RoomMove) */
    } else if (side != 0) {
        if (cur < 4 && !sLbDraw) { /* (part espect12: place 0 too; the watching leader is not in a play place) */
            sLbTeam[cur] ^= 1;
            sLbRoomDirty = 1;
            Snd_PlaySe(1, 0);
        } else if (cur == 8) {
            sLbDraw ^= 1;
            sLbRoomDirty = 1;
            Snd_PlaySe(1, 0);
        } else if (cur == 9) { /* (part lobbyfull) the CPU level right here too */
            OmLb_RuleStep(8, side);
            Snd_PlaySe(1, 0);
        } else {
            Snd_PlaySe(1, 7);
        }
    } else if (pr & (PADG_CROSS | PADG_START)) {
        if (cur == 10 || (pr & PADG_START)) {
            OmLb_Start(v);
        } else if (cur == 8) {
            sLbDraw ^= 1;
            sLbRoomDirty = 1;
            Snd_PlaySe(1, 0);
        } else if (cur == 9) {
            sLbRulesOn = 1;
            Snd_PlaySe(1, 1);
        } else {
            Snd_PlaySe(1, 7);
        }
    }
}

static void OmLb_Input(Pad *pad) {
    if (OmFr_PickUp() && sOmPage == OM_LROOM) { /* (part friends) the "invite a friend" window */
        OmFr_PickInput(pad);
        return;
    }
    if (sLbPop != LB_POP_NONE) {
        OmLb_PopInput(pad);
        return;
    }
    switch (sOmPage) {
    case OM_LOBBY:
        Ps_Move(&sOmCur[OM_LOBBY], 2);
        if (pad->gamePressed & PADG_CROSS) {
            if (sOmCur[OM_LOBBY] == 0) {
                sLbKeyBuf[0] = 0;
                sLbKeyLen = 0;
                OmLb_Open(1);
            } else {
                sLbKeyBuf[0] = 0;
                sLbKeyLen = 0;
                sLbKeyCur = 0;
                while (PortTbo_TextRead() != 0) { /* (no old typing) */
                }
                sOmPage = OM_LKEYS;
                Snd_PlaySe(1, 1);
            }
        } else if (pad->gamePressed & PADG_TRIANGLE) {
            sOmPage = OM_HUB;
            Snd_PlaySe(1, 2);
        }
        break;
    case OM_LKEYS:
        OmLb_KeysInput(pad);
        break;
    case OM_LROOM:
        OmLb_RoomInput(pad, &sLbV);
        break;
    default:
        break;
    }
}

static void OmLb_Draw(void) {
    switch (sOmPage) {
    case OM_LOBBY:
        OmLb_DrawList(sOmCur[OM_LOBBY]);
        break;
    case OM_LKEYS:
        OmLb_DrawKeys();
        break;
    case OM_LROOM:
        OmLb_DrawRoom(&sLbV);
        break;
    default:
        OmLb_DrawGo();
        break;
    }
}

/* ------------------------------------------------------------------------------------------------- once a frame */
/* The lobby's news, before the page's buttons: back from its session, a lobby asked for while the last one closed, the
   room ended or its session begun; signed out meanwhile (the lobby needs the account): left. `live`: the page takes
   buttons this frame (else what a paste typed is still read on the keyboard page). */
static void OmLb_Frame(const PortLoginStatus *st, s32 live) {
    Relay4_MenuView(&sLbV);
    if (sLbOfferT > 0) {
        sLbOfferT--; /* (part lobbyfull) the partner's offer lasts 60 s */
    }
    if (sOmPage == OM_LKEYS && !live) {
        OmLb_KeysTake();
    }
    if (sOmPage == OM_LGO && sLbGoT < 0 && sLbSpecGo && Port_NetSessionsEnded() != sLbEnded) {
        /* (part espect12b) back from watching: the same room (its line to the meeting point stayed open), or the online menu */
        s32 e = Port_NetSpec4LastEnd();
        sLbSpecGo = 0;
        sLbGoT = 0;
        sLbBacks++;
        sOmPage = e == 2 ? OM_LOBBY : OM_LROOM;
        if (sLbSpecView && !sOmView) {
            Om_ViewStart();
        }
        Port_OnlineProfile_TestSay("lobby: back from watching the fight, end", e);
        if (e == 6) {
            OmLb_PopOpen(LB_POP_INFO, "Watch the fight", "Your game is not the same as the players' (another version or other game data): it cannot show their fight.");
        } else if (e == 7) {
            OmLb_PopOpen(LB_POP_INFO, "Watch the fight", "The fight could not be shown: its start is not available any more, or the server stopped sending it.");
        } else if (e == 8) {
            OmLb_PopOpen(LB_POP_INFO, "Watch the fight", "Your copy of the fight came apart from the players': watching stopped.");
        } else if (e == 3) {
            extern int Port_NetLobbyAskTake(char *name, int max);
            char who[32], tmpl[160], body[200];
            s32 w = Port_NetLobbyAskTake(who, (int)sizeof(who));
            if (w == 1 || w == 3 || w == 4) {
                Ps_Copy(tmpl, w == 3 ? "%s (the leader) took everybody back to the lobby."
                              : w == 4 ? "%s left the fight: everybody back to the lobby."
                                       : "%s took everybody back to the lobby.", 160);
                if (strstr(tmpl, "%s") == NULL) {
                    Ps_CopyRaw(tmpl, "%s", 160);
                }
                sprintf(body, tmpl, who);
                OmLb_PopOpen(LB_POP_INFO, "Back to the Lobby", body);
            }
        }
        Relay4_MenuView(&sLbV);
    }
    /* back from the lobby's session (the game's state as it was when it was asked for: this page, OM_LGO) */
    if (sOmPage == OM_LGO && sLbGoT < 0 && !sLbSpecGo && Port_NetSessionsEnded() != sLbEnded) {
        sLbBacks++;
        sOmPage = OM_LOBBY;
        sLbGoT = 0;
        if (!sOmView) {
            Om_ViewStart(); /* (the model again: it was put away before the session) */
        }
        Port_OnlineProfile_TestSay("lobby: back from the session, end", sLbV.end);
        {   /* (part randsel; the owner: "tiene que obviamente regresarte a la lobby con todos juntos, sin sacar a nadie ni la
               configuracion") the session ended BACK TO THE LOBBY: the same room again (the meeting point kept it: its code,
               places, rules, level and players), not the Lobby page */
            extern int Port_NetMenuLastLeave(void);
            if (OmLb_KickedSay()) { /* (part espect12) the leader removed this player from his fight */
            } else if (Port_NetMenuLastLeave() == 6 && sLbRoomCode[0] != 0) {
                sLbRejoinTries = 1;
                Port_OnlineProfile_TestSay("lobby: back to the same room", 1);
            } else {
                OmLb_EndSay(&sLbV, "The online session is over");
            }
        }
        Relay4_MenuView(&sLbV);
    }
    if (sLbRejoinTries > 0) { /* (part randsel) join the same room again (as Join lobby with its code), keeping the room's page */
        s32 r = Relay4_MenuOpenHeld(0, sLbRoomCode);
        if (r > 0) {
            sLbRejoinTries = 0;
            sLbStartAsked = sLbReadyAsked = sLbWelcomed = 0;
            sLbRoomDirty = sLbHost;
            sLbRoomT = 0;
            sOmPage = OM_LROOM;
            Relay4_MenuView(&sLbV); /* (the new lobby's view: not the session's ended one, read at this frame's start) */
            Port_OnlineProfile_TestSay("lobby: in the same room again (1 the host)", sLbHost);
            {   /* (part randsel; the owner: "avisa quien fue a todos") who sent everybody back, in a window over the room */
                extern int Port_NetLobbyAskTake(char *name, int max);
                char who[32], tmpl[160], body[200];
                s32 w = Port_NetLobbyAskTake(who, (int)sizeof(who));
                if (w == 1 || w == 3 || w == 4) {
                    Ps_Copy(tmpl, w == 3 ? "%s (the leader) took everybody back to the lobby."
                                  : w == 4 ? "%s left the fight: everybody back to the lobby."
                                           : "%s took everybody back to the lobby.", 160);
                    if (strstr(tmpl, "%s") == NULL) {
                        Ps_CopyRaw(tmpl, "%s", 160);
                    }
                    sprintf(body, tmpl, who); /* (tmpl < 160, who < 32) */
                    OmLb_PopOpen(LB_POP_INFO, "Back to the Lobby", body);
                } else { /* (part espect12) the leader ended it from the room */
                    s32 e = Relay4_MenuLeaderEndedTake();
                    if (e != 0) {
                        OmLb_PopOpen(LB_POP_INFO, "Back to the Lobby", e == 1 ? "The leader removed a player of the fight: everybody back to the lobby."
                                                                              : "The leader took everybody back to the lobby.");
                    }
                }
            }
        } else if (r < 0 || ++sLbRejoinTries > 300) {
            sLbRejoinTries = 0;
            sOmPage = OM_LOBBY;
            OmLb_EndSay(&sLbV, "Could not go back to the lobby");
            OmLb_PopOpen(LB_POP_INFO, "Back to the Lobby", "The lobby is not there any more.");
        }
    }
    if (sLbAsAccount && !Om_SignedIn(st) && sOmPage >= OM_LOBBY && sOmPage <= OM_LROOM) { /* (signed out meanwhile; part menus12: a guest stays) */
        if (sOmPage == OM_LROOM) {
            Relay4_MenuLeave();
        }
        sOmPage = OM_HUB;
        sLbPop = LB_POP_NONE;
        sLbOpenWant = 0;
    }
    if (sLbOpenWant != 0) { /* a lobby asked for while the last one was closing */
        s32 want = sLbOpenWant;
        if (++sLbOpenTries > 300) { /* (5 s: something holds the last lobby) */
            sLbOpenWant = 0;
            sLbOpenTries = 0;
            OmLb_PopOpen(LB_POP_INFO, "Could not open the lobby", "The last lobby is still closing. Try again in a moment.");
        } else {
            OmLb_Open(want);
        }
    }
    if (sOmPage == OM_LROOM) { /* the room's news */
        if (sLbV.phase == 2 && sLbV.slot >= 0 && !sLbWelcomed) {
            sLbWelcomed = 1;
            Port_OnlineProfile_TestSay("lobby: in the room, slot", sLbV.slot);
        }
        if (sLbV.phase == 2 && sLbV.slot >= 0) { /* (part randsel) the leader moved this player: his Ready from nothing */
            if (sLbSlotSeen >= 0 && sLbV.slot != sLbSlotSeen) {
                sLbReadyAsked = 0;
                Port_OnlineProfile_TestSay("lobby: moved by the leader to place", sLbV.slot);
            }
            sLbSlotSeen = sLbV.slot;
        }
        if (sLbHost && sLbV.phase == 2 && sLbV.slot >= 0 && sLbV.slot == OmLb_Lead(&sLbV)) { /* (part lobbyfull) the room to the others, when it changed (espect12: the leader's place) */
            static u32 mask PORT_HOST;
            if (sLbV.mask != mask) {
                mask = sLbV.mask; /* (a player came or went: the places shown change) */
                sLbRoomDirty = 1;
            }
            if (sLbRoomT > 0) {
                sLbRoomT--;
            }
            if (sLbRoomDirty && sLbRoomT == 0 && !sLbStartAsked) {
                char fr[8], tm[8];
                s32 k;
                OmLb_RoomFree(&sLbV, fr);
                for (k = 0; k < 4; k++) {
                    tm[k] = sLbDraw ? '?' : sLbTeam[k] == 0 ? 'A' : 'B';
                }
                tm[4] = 0;
                Relay4_MenuRoom(sLbRules, fr, tm, sLbLv, -1); /* (part espect12: no w) */
                sLbRoomDirty = 0;
                sLbRoomT = 90; /* (1.5 s at least between two: the meeting point counts every message) */
            }
            if (sLbStartAsked && OmLb_HostWatches(&sLbV) && sLbV.playing != 0) {
                sLbFightSeen = 1; /* (part randsel) the watching leader: the players' fight began */
            }
            if (sLbStartAsked && !sLbV.started && sLbFightSeen) { /* (part randsel) ... and the players are back: the next one */
                sLbStartAsked = sLbFightSeen = 0;
                sLbRoomDirty = 1;
                Port_OnlineProfile_TestSay("lobby: the players are back (the leader watched)", 1);
            } else if (sLbStartAsked && !sLbV.started) { /* the meeting point took the start back (someone joined a free place / left) */
                sLbStartAsked = 0;
                OmLb_PopOpen(LB_POP_INFO, "Start the fight", "The players changed before the start: check the places and start again.");
            }
        }
        if (sLbV.phase == 2 && sLbV.slot >= 0) { /* (part espect12b) a fight's feed for this one (it waits here): watch it */
            s32 gen, none, wait, on = Relay4_SpecRoom(&gen, &none, &wait);
            if (none) {
                OmLb_PopOpen(LB_POP_INFO, "Watch the fight", "There is no fight to watch now.");
            } else if (wait > 0) {
                OmLb_PopOpen(LB_POP_INFO, "Watch the fight", "The fight was sent a moment ago: try again in a few seconds.");
            }
            if (on && gen != sLbSpecSeen) {
                sLbSpecSeen = gen;
                sLbSpecGo = 1;
                sOmPage = OM_LGO;
                sLbGoT = 6;
                sLbPop = LB_POP_NONE;
                sLbKickAt = -1;
                sLbRulesOn = 0;
                Port_OnlineProfile_TestSay("lobby: watching the fight (spectator)", sLbV.slot);
            }
        }
        if (sLbV.phase == -1) {
            s32 was = sLbWelcomed;
            Relay4_MenuLeave();
            sOmPage = OM_LOBBY;
            if (!OmLb_KickedSay()) { /* (part espect12) */
                OmLb_EndSay(&sLbV, was ? "The lobby ended" : sLbHost ? "Could not create the lobby" : "Could not join the lobby");
            }
            if (sLbPop == LB_POP_NONE) {
                OmLb_PopOpen(LB_POP_INFO, "The lobby ended", "The lobby was closed.");
            }
            Snd_PlaySe(1, 7);
        } else if (sLbV.phase == 3) { /* the leader started with the 3 others ready: the session begins */
            sOmPage = OM_LGO;
            sLbGoT = 6;
            sLbPop = LB_POP_NONE;
        }
    }
    if (sOmPage == OM_LGO && sLbGoT > 0 && --sLbGoT == 0) {
        /* (a few frames of "Connecting..." first) the viewer put away: the session starts the game again from its
           first blank (as part R4's room) */
        sLbSpecView = sOmView; /* (part espect12b) */
        if (sOmView) {
            Port_View4SelEnd(1);
            sOmView = 0;
        }
        sLbEnded = Port_NetSessionsEnded();
        sLbGoT = -1;
        if (sLbSpecGo) { /* (part espect12b) the spectator's session: the room stays (no rejoin after it) */
            Port_OnlineProfile_TestSay("lobby: the spectator's session begins, place", sLbV.slot);
            if (!Port_NetSpecSessionAsk()) {
                sLbSpecGo = 0;
                sLbGoT = 0;
                sOmPage = OM_LROOM;
                OmLb_PopOpen(LB_POP_INFO, "Watch the fight", "This build of the game cannot show an online fight.");
            }
            return;
        }
        memcpy(sLbRoomCode, sLbV.code, sizeof(sLbRoomCode)); /* (part randsel) */
        sLbRoomCode[sizeof(sLbRoomCode) - 1] = 0;
        Port_OnlineProfile_TestSay("lobby: the session begins, slot", sLbV.slot);
        if (!Port_NetMenuSessionAsk()) {
            Relay4_MenuLeave();
            sOmPage = OM_LOBBY;
            sLbGoT = 0;
            Om_ViewStart();
            OmLb_PopOpen(LB_POP_INFO, "Could not start", "This build of the game cannot start an online session from the menu.");
        }
    }
}

/* The menu closes: a lobby still open is left (its leader closes it for everyone). */
static void OmLb_Close(void) {
    if (sOmPage == OM_LROOM || sLbOpenWant != 0) {
        Relay4_MenuLeave();
    }
    sLbPop = LB_POP_NONE;
    sLbOpenWant = 0;
}

/* ------------------------------------------------------------------------------------------------ the test driver */
/* (testing, online_menu.c BT3_OM_SCRIPT) Refused (exit 3) before anything is asked of anyone unless the meeting point is
   local AND STUN is off (the lobby's STUN is Cloudflare's by default): called right after Om_ScriptInit. */
static void OmLb_ScriptGuard(void) {
    if (sOmScrOn && !Relay4_MenuTestLocal()) {
        printf("bt3: online menu: test script refused: the lobby needs BT3_RELAY_URL=ws://127.0.0.1:<port> and BT3_STUN_SERVERS=none%c", 10);
        Port_OnlineProfile_TestEnd(3);
    }
}
/* More steps (part Lobby): YN wait for N players in the room, RN for N of the others ready, VN for the room's phase N
   (9 = ended), GN for the lobby's page N (0 Lobby, 1 the keyboard, 2 the room, 3 connecting), E for the next return
   from a session, B for a window (the reason or leave?), K the code of BT3_P297_AUTO_CODE / _CODEFILE typed on the
   keyboard (waits for it), C<letters>. typed on the keyboard as the PC keyboard would, TN the leader's teams (0 ABAB,
   1 AABB, 2 drawn). Waits last up to 5 minutes (E: 10). 1 = the step was this file's. */
static s32 OmLb_ScriptOp(char op) {
    switch (op) {
    case 'Y':
    case 'R':
    case 'V':
    case 'G':
        sLbScrUntil = (op == 'Y' ? 100 : op == 'R' ? 200 : op == 'V' ? 300 : 400) + Om_ScrNum(); /* (part lobbyfull: R waits for the
                                                                                                  others ready, whoever is there) */
        sLbScrT = 0;
        return 1;
    case 'E':
        sLbScrUntil = 500 + sLbBacks + 1;
        sLbScrT = 0;
        return 1;
    case 'B':
        sLbScrUntil = 1;
        sLbScrT = 0;
        return 1;
    case 'K':
        sLbScrUntil = 2;
        sLbScrT = 0;
        return 1;
    case 'C':
        while (sOmScr[sOmScrAt] != 0 && sOmScr[sOmScrAt] != '.') {
            OmLb_KeyType(sOmScr[sOmScrAt]);
            sOmScrAt++;
        }
        if (sOmScr[sOmScrAt] == '.') {
            sOmScrAt++;
        }
        return 1;
    case 'F': { /* (part lobbyfull) FN: the free places, one digit a slot (slot 0 first): 1 a CPU, 0 empty (F0011 = slots 2, 3 CPUs) */
        s32 k, d[4] = {0, 0, 0, 0}, n = 0;
        while (sOmScr[sOmScrAt] >= '0' && sOmScr[sOmScrAt] <= '9' && n < 4) {
            d[n++] = sOmScr[sOmScrAt++] - '0';
        }
        for (k = 0; k < 4; k++) {
            sLbFree[k] = d[k] != 0;
        }
        sLbRoomDirty = 1;
        return 1;
    }
    case 'P': /* (part randsel, testing) L1 on the room (the leader moves the person of his cursor) */
        sLbScrL1 = 1;
        return 1;
    case 'N': /* (part randsel, testing) NN: the room's cursor on row N (0..10) */
        sOmCur[OM_LROOM] = Om_ScrNum() % OM_LB_ROOM_ROWS;
        return 1;
    case 'H': /* (part randsel, testing) HN: wait for N people in the room (players and spectators) */
        sLbScrUntil = 1000 + Om_ScrNum();
        sLbScrT = 0;
        return 1;
    case 'I': /* (part randsel, testing) I1: wait for a fight going on in the room (the ones who wait there), I0: none */
        sLbScrUntil = 1100 + (Om_ScrNum() != 0);
        sLbScrT = 0;
        return 1;
    case 'M': /* (part lobbyfull) MN: the room's rules word (decimal) */
        sLbRules = (u32)Om_ScrNum() & 0xFFFu;
        sLbRoomDirty = 1;
        return 1;
    case 'Z': /* (part lobbyfull) ZN: the CPU level 0..4 */
        sLbLv = Om_ScrNum() % 5;
        sLbRoomDirty = 1;
        return 1;
    case 'T': {
        s32 k = Om_ScrNum();
        sLbDraw = k == 2;
        sLbTeam[0] = 0;
        sLbTeam[1] = k == 1 ? 0 : 1;
        sLbTeam[2] = k == 1 ? 1 : 0;
        sLbTeam[3] = 1;
        return 1;
    }
    default:
        return 0;
    }
}
/* 1 while one of this file's waits lasts (Om_Script does nothing else then). */
static s32 OmLb_ScriptBusy(void) {
    s32 u = sLbScrUntil, done;
    if (u < 0) {
        return 0;
    }
    if (u == 2) { /* K: the code to join, typed once it is known */
        char code[8];
        done = sOmPage == OM_LKEYS && Relay4_MenuTestCode(code, 8);
        if (done) {
            s32 k;
            sLbKeyLen = 0;
            sLbKeyBuf[0] = 0;
            for (k = 0; code[k] != 0; k++) {
                OmLb_KeyType(code[k]);
            }
        }
    } else {
        done = u == 1 ? sLbPop != LB_POP_NONE
             : u >= 1100 ? (sLbV.playing != 0) == (u == 1101)
             : u >= 1000 ? OmLb_Count(sLbV.mask) >= u - 1000
             : u >= 500 ? sLbBacks >= u - 500
             : u >= 400 ? sOmPage == (u == 400 ? OM_LOBBY : u == 401 ? OM_LKEYS : u == 402 ? OM_LROOM : OM_LGO)
             : u >= 300 ? (u == 309 ? sLbV.phase == -1 : sLbV.phase == u - 300)
             : u >= 200 ? OmLb_ReadyOthers(&sLbV) >= u - 200
                        : OmLb_Here(&sLbV) >= u - 100;
    }
    if (done) {
        sLbScrUntil = -1;
        return 0;
    }
    if (++sLbScrT > (u >= 500 ? 2 * OM_LB_SCR_CAP : OM_LB_SCR_CAP)) { /* (the 1000s too: 10 minutes) */
        Port_OnlineProfile_TestSay("test script: still waiting (lobby), step", sOmScrAt);
        Port_OnlineProfile_TestSay("test script: the wait was (lobby)", u);
        Port_OnlineProfile_TestEnd(4);
    }
    return 1;
}
#endif
