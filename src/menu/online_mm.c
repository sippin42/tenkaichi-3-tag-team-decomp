/*
 * PC only (part R4): Dragon Online's Quick Match and Ranked, connected to the matchmaker (the Worker's Hub, gs/net_hub.c;
 * tools/relay/PROTOCOL.md section 10). This file is PART OF src/menu/online_menu.c: that file includes it (OM_MM_INSIDE)
 * after its own helpers, so the pages below draw with the same pieces (the plates, the pills, the ladybug, the Versus
 * Menu's window, the game's font and button icons) and share its state. Compiled alone it is empty.
 *
 * The pages, in the approved mock's look (branch p290m, parts 268m..293m, src/menu/port_screen.c P257_*):
 *  - Quick Match: Mode (2 vs 2; Free for all: coming soon), New mechanics (Any / On / Off), Connection (Very good / Good /
 *    Any), Search. Ranked: Search, Ranking and Rules (part menus12: online_rank.c); Ranked > Search: Rank (Similar / Higher / Any),
 *    Connection, Start search. Rows as the inner lists of the mock (Ultimate Training's pills, values in gold), the
 *    player's model on the right. The choices are kept APART for Quick Match and Ranked in the port's settings file
 *    (bt3_settings.txt: online_quick_nm, online_quick_conn, online_ranked_rank, online_ranked_conn), written at each
 *    change, and shown chosen the next time (the owner, 2026-11-26).
 *  - Searching (a full page, as the mock's): the mode, the time waited (the Hub's, kept when the search goes back to the
 *    queue), the choices, ranked's window of points now (the Hub's "queued" at each step: "the search widened"), the
 *    owner's 5-minute notice (the Hub's "suggest": quick match is suggested, the search goes on), Circle cancels.
 *    (part buscando102) Four boxes that fill as players who could play with this one are searching (the Hub's searchFill;
 *    no names, ranks or teams; never four: that is "Match found"), and on the first page "<n> searching" beside Quick
 *    Match and Ranked (queueCounts). Both only with a Hub that says it (welcome.qc): with an older one, nothing.
 *  - Match found: the two teams (nicks, rank letters in ranked), the 10 s clock, how many accepted (the Hub only says how
 *    many, not who) and whether this player did; Cross or START accepts, Circle declines (START / Circle as the
 *    invitations' notice, the owner's decision 16; Cross as every page's "enter"). Someone else did not accept: back to
 *    Searching with the time kept (requeued); this player did not: out of the queue, said in plain words (dropped).
 *  - matched: the room's url and one-use pass go from the Hub's client to the meeting point's (gs/net_relay4.c
 *    Relay4_MenuOpenMatch, never through this file), every copy is ready at once, the server begins the session with its
 *    teams and rules (start.mm: gs/net.c puts them in the session's word; quick's 45 s select clock on), and the session
 *    of 4 runs in this same run as the lobby's of part R1 (Port_NetMenuSessionAsk) and comes back here. The Hub stays
 *    connected all along (presence, the group, and its "requeued" when the room is closed).
 *  - The room closed by the server (latency, no_show, select_abort, select_stall, link_failed): a line says why and the
 *    page is Searching again when the Hub put the player back in the queue (requeued), else the search page. Nobody came
 *    to the room: the server closes it "no_show" 45 s after it was made; if nothing at all came in 60 s after "matched"
 *    (the Hub tells nobody who did not enter, part R3: 80 s of silence seen), this copy leaves the room and says so
 *    (60 s and not 30: leaving before the server's 45 s would make THIS player the one who did not come).
 *  - A group of 2 (part R6): the leader searches for both (the Hub sends both the same queued / found / matched); the
 *    partner cannot search (the page says so) and follows the leader's search onto these pages.
 * Costs (the owner's rule: Cloudflare charges by use): one message per thing the player does (search, cancel, accept,
 * decline); a search is not sent again within 3 s of the last one ending, nor while the Hub's own wait (search_rate)
 * lasts; nothing is asked of the Hub on a timer.
 * Not here (part R5): the penalties (abort, -40, "X did not choose").
 */
#ifdef OM_MM_INSIDE
#include "../../port/src/gs/net_relay4_menu.h"

extern int Port_Setting(const char *name, int def);
extern void Port_SettingSave(const char *name, int value);
extern void Port_SettingsWrite(void);
extern int Port_NetMenuSessionAsk(void); /* gs/net.c (part 297 / R1): the menu's session in this same run */
extern int Port_NetSessionsEnded(void);
extern int Port_NetMenuLastLeave(void);  /* gs/net.c (part R4): 1 Find Another Match, 2 Back to Online Menu, 5 the select's time */

#define OM_MM_QUICK_ROWS 4
#define OM_MM_RANKED_ROWS 3
#define OM_MM_RSEARCH_ROWS 3
#define OM_MM_ROOM_CAP (60 * 60) /* frames after "matched" without the session beginning: leave the room (see above) */
#define OM_MM_AGAIN_GAP (3 * 60) /* frames after a search ended before another may be sent (the Hub's 3 s after a cancel) */

static s32 sMmPrefsRead PORT_HOST;
static s32 sMmNm PORT_HOST, sMmConn PORT_HOST;      /* Quick Match: New mechanics any / on / off, connection very good / good / any */
static s32 sMmRank PORT_HOST, sMmRConn PORT_HOST;   /* Ranked > Search: rank similar / higher / any, connection */
static s32 sMmMode PORT_HOST;                       /* the search's mode (PORT_HUB_MODE_*) */
static s32 sMmFrom PORT_HOST = OM_QUICK;            /* the page the search goes back to */
static char sMmNote[240] PORT_HOST;                 /* a line on the search pages (translated when it was set) */
static s32 sMmNoteStyle PORT_HOST;
static s32 sMmSuggest PORT_HOST;                    /* the Hub's 5-minute suggestion came for this search */
static s32 sMmWindow PORT_HOST = -2, sMmWidenT PORT_HOST; /* ranked's window as last said (-2 none yet); "widened" frames */
static s32 sMmRoomSt PORT_HOST;                     /* 0 none, 1 to open, 2 in the room, 3 its session asked */
static s32 sMmRoomT PORT_HOST, sMmRoomTries PORT_HOST, sMmSessEnded PORT_HOST;
static s32 sMmAgainT PORT_HOST;                     /* frames before another search may be sent */
static s32 sMmFoundSaid PORT_HOST;
static s32 sMmAgainAsk PORT_HOST;                   /* Find Another Match: the same search to send (once) */
static s32 sMmStreak PORT_HOST, sMmStreakN PORT_HOST; /* (part rachajuego13) the player's win streak now: x in hundredths, the wins */

static s32 OmMm_Pref3(const char *name) {
    s32 v = Port_Setting(name, 0);
    return v >= 0 && v <= 2 ? v : 0;
}
static void OmMm_PrefsRead(void) {
    if (sMmPrefsRead) {
        return;
    }
    sMmPrefsRead = 1;
    sMmNm = OmMm_Pref3("online_quick_nm");
    sMmConn = OmMm_Pref3("online_quick_conn");
    sMmRank = OmMm_Pref3("online_ranked_rank");
    sMmRConn = OmMm_Pref3("online_ranked_conn");
}
static void OmMm_PrefsWrite(void) {
    Port_SettingSave("online_quick_nm", sMmNm);
    Port_SettingSave("online_quick_conn", sMmConn);
    Port_SettingSave("online_ranked_rank", sMmRank);
    Port_SettingSave("online_ranked_conn", sMmRConn);
    Port_SettingsWrite();
}

/* The line on the search pages: `s` translated whole (English here), style as Ps_Text's (1 gold, 4 grey, 5 green). */
static void OmMm_Note(const char *s, s32 style) {
    Ps_Copy(sMmNote, s, 240);
    sMmNoteStyle = style;
    Port_OnlineProfile_TestSay("mm: a line on the page, length", Ps_Len(sMmNote));
}
/* "<text> <n> s." (the pieces translated) */
static void OmMm_NoteWait(const char *s, s32 secs) {
    char n[12];
    Ps_Copy(sMmNote, s, 240);
    Ps_Cat(sMmNote, " ", 240);
    Om_Num(n, secs, 1, 0);
    Ps_Cat(sMmNote, n, 240);
    Ps_Cat(sMmNote, " s.", 240);
    sMmNoteStyle = 4;
    Port_OnlineProfile_TestSay("mm: a line on the page (a wait), seconds", secs);
}
/* "m:ss" */
static void OmMm_Clock(char *out, s32 secs) {
    char u[8];
    Om_Num(out, secs / 60, 1, 0);
    Ps_Cat(out, ":", 16);
    Om_Num(u, secs % 60, 2, 0);
    Ps_Cat(out, u, 16);
}

/* ---------------------------------------------------------------------------------------------------- the rows */
static s32 OmMm_Rows(s32 page) {
    return page == OM_QUICK ? OM_MM_QUICK_ROWS : page == OM_RANKED ? OM_MM_RANKED_ROWS : page == OM_RSEARCH ? OM_MM_RSEARCH_ROWS : 0;
}
static s32 OmMm_ShowsModel(s32 page) {
    return page == OM_QUICK || page == OM_RANKED || page == OM_RSEARCH;
}
extern int Port_TrLine(const char *original, char *out, int size);
static void OmMm_Item(s32 page, s32 i, char *out) {
    out[0] = 0;
    if (page == OM_QUICK) {
        Ps_CopyRaw(out, i == 0 ? "Mode" : i == 1 ? "New mechanics" : i == 2 ? "Connection" : "Search", 32);
        if (i == 1) { /* (part menus12, the owner: "Reglas ranked" in Quick Match in Spanish, "Nuevas mecánicas" is too long there)
                         a line of its own for this row only (the Lobby's rule keeps "New mechanics"'s); none = "New mechanics" */
            char tr[48];
            if (Port_TrLine("New mechanics (the Quick Match row)", tr, (int)sizeof(tr))) {
                Ps_CopyRaw(out, tr, 32);
            }
        }
    } else if (page == OM_RANKED) {
        Ps_CopyRaw(out, i == 0 ? "Search" : i == 1 ? "Ranking" : "Rules", 32);
    } else if (page == OM_RSEARCH) {
        Ps_CopyRaw(out, i == 0 ? "Rank" : i == 1 ? "Connection" : "Start search", 32);
    }
}
/* A choice's name (English, translated where it is used) */
static void OmMm_NmName(s32 v, char *out) {
    Ps_Copy(out, v == 1 ? "On" : v == 2 ? "Off" : "Any", 32);
}
static void OmMm_ConnName(s32 v, char *out) {
    Ps_Copy(out, v == 0 ? "Very good" : v == 1 ? "Good" : "Any", 32);
}
static void OmMm_RankName(s32 v, char *out) {
    Ps_Copy(out, v == 1 ? "Higher" : v == 2 ? "Any" : "Similar", 32);
}
static void OmMm_Arrows(char *out, const char *s) {
    Ps_CopyRaw(out, "< ", 48);
    Ps_Cat(out, s, 48);
    Ps_Cat(out, " >", 48);
}
/* (part rachajuego13; the owner: the Ranked menu's search button with a look of FIRE and the multiplier, from the 3rd win in
   a row, x1.05 on) The player's win streak now: Profile's numbers (GET /tagteam/me/profile, asked when Ranked opens and
   again after a ranked session) when they came, else the Hub's welcome (the same backend profile). 0 / 100 = nothing. */
static s32 OmMm_StreakNow(const PortHubView *v, s32 *n) {
    PortProfileStats ps;
    Port_OnlineProfile_Stats(&ps);
    if (ps.state == PORT_PSTAT_READY && ps.streakMult > 0) {
        *n = ps.streak;
        return ps.streakMult;
    }
    *n = v->streak;
    return v->streakMult;
}
/* "x1.10" (never translated) */
static void OmMm_MultText(char *out, s32 m) {
    char u[8];
    Ps_CopyRaw(out, "x", 16);
    Om_Num(u, m / 100, 1, 0);
    Ps_Cat(out, u, 16);
    Ps_Cat(out, ".", 16);
    Om_Num(u, m % 100, 2, 0);
    Ps_Cat(out, u, 16);
}
/* (part int102; the owner: "no mostremos nada en el menu online principal, sólo dentro de los menu de búsqueda") how many
   players are searching now in the queues this copy can play (the Hub's queueCounts, part buscando102: Quick Match's for
   Quick Match's page, Ranked's for Ranked Search's), as the value of the page's search row; -1: none to show (an older
   Hub that does not say it: never a 0 it did not say; or not idle). Set by OmMm_DrawRows from the Hub's view. Ranked
   Search is only for an account, so a guest never sees Ranked's. */
static s32 sMmQCount PORT_HOST = -1;
static s32 OmMm_QRow(s32 page, s32 i) {
    return (page == OM_QUICK && i == 3) || (page == OM_RSEARCH && i == 2);
}
static void OmMm_Val(s32 page, s32 i, char *out) {
    char t[40];
    out[0] = 0;
    if (OmMm_QRow(page, i) && sMmQCount >= 0) { /* "Searching: <n>" */
        Ps_Copy(out, "Searching:", 48);
        Ps_Cat(out, " ", 48);
        Om_Num(t, sMmQCount, 1, 1);
        Ps_Cat(out, t, 48);
        return;
    }
    if (page == OM_RANKED && i == 0 && sMmStreak > 100) { /* (part rachajuego13) the search row's multiplier, in fire */
        OmMm_MultText(out, sMmStreak);
        return;
    }
    if (page == OM_QUICK && i < 3) {
        if (i == 0) {
            Ps_Copy(t, "2 vs 2", 40); /* (part 269m: Free for all is coming soon, not offered yet) */
        } else if (i == 1) {
            OmMm_NmName(sMmNm, t);
        } else {
            OmMm_ConnName(sMmConn, t);
        }
        OmMm_Arrows(out, t);
    } else if (page == OM_RSEARCH && i < 2) {
        if (i == 0) {
            OmMm_RankName(sMmRank, t);
        } else {
            OmMm_ConnName(sMmRConn, t);
        }
        OmMm_Arrows(out, t);
    }
}
static s32 OmMm_RowDim(s32 page, s32 i, const PortHubView *v) {
    return (page == OM_RANKED && i == 0 && v->state != PORT_HUB_OFF && v->state != PORT_HUB_CONNECTING &&
                                            v->state != PORT_HUB_RETRY && !v->rankedOn && v->rankedWhy[0] != 0);
}

/* The inner list of a page as the mock's (part 268m / 269m): Ultimate Training's pills from the left, the chosen one yellow
   with the ladybug, the texts in the Menu font, the values right-aligned in gold at the 4:3 place (further right when the
   longest item would touch them, measured the frame before), the pills ending a little after them. */
static f32 sMmTextEnd[OM_PAGES] PORT_HOST;
static void OmMm_DrawRows(s32 page, s32 cur, const PortHubView *v) {
    f32 left = Ps_Left();
    f32 s = (512.0f - 2.0f * left) / 512.0f;
    f32 y0 = 110.0f, step = 40.0f, half = 14.0f, k = 1.05f, valW = 0.0f, valR, maxEnd = 0.0f, end;
    s32 n = OmMm_Rows(page), i, anyVal = 0;
    char text[48], val[48];
    if (page == OM_RANKED) {
        sMmStreak = OmMm_StreakNow(v, &sMmStreakN); /* (part rachajuego13) */
    }
    sMmQCount = -1; /* (part int102) */
    if (v->qc && (v->state == PORT_HUB_IDLE || v->state == PORT_HUB_MATCHED)) {
        sMmQCount = page == OM_QUICK ? v->qQuick : page == OM_RSEARCH ? v->qRanked : -1;
    }
    for (i = 0; i < n; i++) {
        f32 vw;
        OmMm_Val(page, i, val);
        anyVal |= val[0] != 0;
        vw = val[0] != 0 ? Ps_TextWidth(val, 0.7f) : 0.0f;
        if (vw > valW) {
            valW = vw;
        }
    }
    valR = left + 300.0f;
    if (anyVal && sMmTextEnd[page] > 0.0f && sMmTextEnd[page] + 14.0f + valW > valR) {
        valR = sMmTextEnd[page] + 14.0f + valW;
        if (valR > 512.0f - left - 30.0f) {
            valR = 512.0f - left - 30.0f;
        }
    }
    end = anyVal ? valR + 22.0f : (sMmTextEnd[page] > 0.0f ? sMmTextEnd[page] + 26.0f : left + 322.0f);
    if (!anyVal && end > left + 322.0f) {
        end = left + 322.0f;
    }
    Om_Icon(4, left + 4.0f * s, 2.0f, left + 64.0f * s, 62.0f); /* (the title's emblem, as the first page's) */
    for (i = 0; i < n; i++) {
        f32 y = y0 + (f32)i * step;
        s32 on = i == cur, dim = OmMm_RowDim(page, i, v);
        if (page == OM_RANKED && i == 0 && sMmStreak > 100 && !dim) { /* (part rachajuego13) the search pill on fire: orange-red */
            sOmTint = on ? 0x1858FFu : 0x1448D8u; /* (the chosen pill's yellow picture, tinted: the plain one is teal) */
            Om_Pill(left + 6.0f * s, end, y, half, 1, 0x80);
        } else {
            Om_Pill(left + 6.0f * s, end, y, half, on, dim ? 0x50 : 0x80);
        }
        sOmTint = 0u;
        if (on) {
            Om_Bug(left + 8.0f * s, y - half - 6.0f, left + 8.0f * s + 2.0f * half + 12.0f, y + half + 6.0f);
        }
    }
    for (i = 0; i < n; i++) {
        f32 y = y0 + (f32)i * step, tx = left + 47.0f * s, w;
        s32 on = i == cur, dim = OmMm_RowDim(page, i, v);
        OmMm_Item(page, i, text);
        w = Om_Row(tx, y, text, k, 260.0f * s, on ? 1 : dim ? 4 : 0);
        if (tx + w > maxEnd) {
            maxEnd = tx + w;
        }
        OmMm_Val(page, i, val);
        if (val[0] != 0) { /* (part 269m, the owner: the values in gold) */
            Ps_Align(2);
            Ps_Text(valR, Ps_TextTop(y, page == OM_RANKED && i == 0 ? 0.8f : 0.7f), val, page == OM_RANKED && i == 0 ? 0.8f : 0.7f, 150.0f, dim ? 4 : page == OM_RANKED && i == 0 ? 6 : 1);
            Ps_Align(0);
        }
    }
    sMmTextEnd[page] = maxEnd;
}

/* Under the rows: the group (who leads, who searches), when the bottom left has no notice of R6 (it would sit on it).
   The page's line (sMmNote) goes in the lower box instead of the row's explanation until the cursor moves (OmMm_Help). */
static void OmMm_DrawUnder(s32 page, const PortHubParty *p) {
    f32 left = Ps_Left(), x = left + 24.0f, y = 110.0f + (f32)OmMm_Rows(page) * 40.0f;
    char t[240];
    if (page != OM_RANKED && p->members == 2 && p->mateNick[0] != 0 && p->inN == 0 && sOmToastT == 0) {
        Om_NickLine(t, 240, p->leader ? "You search with your group:" : "Your group's leader searches:", p->mateNick, p->leader ? "(you lead)" : "(you follow his search)");
        Om_FsBox(t, x, y - 6.0f, left + 300.0f, 0.5f, 13.0f, 0);
    }
}

/* ------------------------------------------------------------------------------------------------- the search */
/* Searching / Match found / the room: the TAG TEAM OPTIONS window (the owner: "el fondo de recuadro del menu tag team",
   part 269m), centred lines. */
static void OmMm_PrefLine(char *out, const char *label, const char *value) {
    char a[48];
    Ps_Copy(out, label, 120);
    Ps_Cat(out, " ", 120);
    Ps_CopyRaw(a, value, 48);
    Ps_Cat(out, a, 120);
}
static void OmMm_WaitAnim(f32 y) { /* the mock's waiting animation: the Versus Menu's plate glyphs and the ladybug walking */
    s32 row = (sOmFrames / 8) % 4;
    Om_TexA(sOmCursor, 2, Ps_X(200.0f), y + 10.0f, Ps_X(312.0f), y + 30.0f, 0, row * 16, 64, row * 16 + 16, 0x80);
    Om_Bug(150.0f + (f32)((sOmFrames * 2) % 220), y, 186.0f + (f32)((sOmFrames * 2) % 220), y + 36.0f);
}
/* (part buscando102; the owner: "a medida que vaya encontrando jugadores para la sala que se vayan mostrando sin mostrar
   nombres ni rangos") Four boxes, the Found page's pills: this player's own (two for a group) taken from the start, then one
   more for each player searching who could play with him (the Hub's searchFill: same queue, version, points window,
   connection, histories, New mechanics), emptied when that player leaves. Never four here: the fourth is "Match found".
   Only with a Hub that says it (welcome.qc); an older one: no boxes (and no false zeros). A box that was just taken
   grows in for a moment. Presentation only (host memory). */
static s32 sMmFillShown PORT_HOST, sMmFillPopT PORT_HOST;
static void OmMm_DrawFill(const PortHubView *v, const PortHubParty *p, f32 y) {
    s32 own = v->group || p->members == 2 ? 2 : 1, n = v->fill > 0 ? v->fill : own, k;
    f32 w = 40.0f, gap = 10.0f, half = 10.0f, x0, lw;
    char t[48], u[12];
    if (!v->qc || v->state != PORT_HUB_SEARCHING) {
        sMmFillShown = 0;
        return;
    }
    n = n < own ? own : n > 3 ? 3 : n;
    if (n > sMmFillShown && sMmFillShown > 0) {
        sMmFillPopT = 18;
        Port_OnlineProfile_TestSay("mm: the search's boxes, now", n);
    }
    sMmFillShown = n;
    Ps_Copy(t, "Players:", 48);
    Ps_Cat(t, " ", 48);
    Om_Num(u, n, 1, 0);
    Ps_Cat(t, u, 48);
    Ps_Cat(t, " / 4", 48);
    /* one row, centred: the boxes, then "Players: n / 4" (one line: the page's notice keeps its place under it) */
    lw = Ps_TextWidth(t, 0.5f);
    lw = lw > 110.0f ? 110.0f : lw;
    x0 = 256.0f - (4.0f * w + 3.0f * gap + 12.0f + lw) * 0.5f;
    for (k = 0; k < 4; k++) {
        f32 a = x0 + (f32)k * (w + gap), g = k == n - 1 && sMmFillPopT > 0 ? 1.0f + 0.03f * (f32)sMmFillPopT : 1.0f;
        f32 m = a + w * 0.5f;
        Om_Pill(m - w * 0.5f * g, m + w * 0.5f * g, y, half * g, k < n, k < n ? 0x80 : 0x60);
    }
    Ps_Text(x0 + 4.0f * w + 3.0f * gap + 12.0f, Ps_TextTop(y, 0.5f), t, 0.5f, 110.0f, 3);
}
static void OmMm_DrawSearch(const PortHubView *v, const PortHubParty *p) {
    char t[240], u[48];
    s32 ranked = sMmMode == PORT_HUB_MODE_RANKED;
    Om_FullPanel(40.0f);
    Ps_Align(1);
    Ps_CopyRaw(t, ranked ? "Searching: Ranked 2 vs 2" : "Searching: Quick Match 2 vs 2", 240);
    Om_Row(256.0f, 96.0f, t, 0.9f, 400.0f, 1);
    Ps_Copy(t, "Time:", 240);
    Ps_Cat(t, " ", 240);
    OmMm_Clock(u, v->state == PORT_HUB_SEARCHING || v->state == PORT_HUB_FOUND ? v->waitS : 0);
    Ps_Cat(t, u, 240);
    Ps_Text(256.0f, 116.0f, t, 0.75f, 200.0f, 3);
    if (ranked) {
        OmMm_RankName(sMmRank, u);
        OmMm_PrefLine(t, "Rank:", u);
        Ps_Text(256.0f, 148.0f, t, 0.55f, 300.0f, 0);
        OmMm_ConnName(sMmRConn, u);
    } else {
        OmMm_NmName(v->nm == PORT_HUB_NM_ON ? 1 : v->nm == PORT_HUB_NM_OFF ? 2 : sMmNm, u);
        OmMm_PrefLine(t, "New mechanics:", u);
        Ps_Text(256.0f, 148.0f, t, 0.55f, 300.0f, 0);
        OmMm_ConnName(sMmConn, u);
    }
    OmMm_PrefLine(t, "Connection:", u);
    Ps_Text(256.0f, 166.0f, t, 0.55f, 300.0f, 0);
    if (p->members == 2 && p->mateNick[0] != 0) {
        Om_NickLine(t, 240, "With your group:", p->mateNick, "");
        Ps_Text(256.0f, 184.0f, t, 0.55f, 300.0f, 5);
    }
    /* ranked's window of points now (the Hub says it at each step); quick has none (the order of arrival) */
    if (v->state == PORT_HUB_ASKED) {
        Ps_Copy(t, "Asking the online service...", 240);
    } else if (v->state == PORT_HUB_RETRY) {
        Ps_Copy(t, "The connection was lost. Trying again in", 240);
        Ps_Cat(t, " ", 240);
        Om_Num(u, (v->retryInMs + 999) / 1000, 1, 0);
        Ps_Cat(t, u, 240);
        Ps_Cat(t, " s.", 240);
    } else if (!ranked) {
        Ps_Copy(t, "Quick Match: the first players who search, in the order they come.", 240);
    } else if (v->window >= 0) {
        Ps_Copy(t, "The teams' points may differ by up to", 240);
        Ps_Cat(t, " ", 240);
        Om_Num(u, v->window, 1, 1);
        Ps_Cat(t, u, 240);
        Ps_Cat(t, ".", 240);
    } else {
        Ps_Copy(t, "Any difference of points between the teams now.", 240);
    }
    Ps_Text(256.0f, 206.0f, t, 0.5f, 380.0f, 4);
    if (sMmWidenT > 0) {
        Ps_Text(256.0f, 222.0f, "The search widened: more players can be found.", 0.5f, 380.0f, 5);
    }
    Ps_Align(0);
    OmMm_WaitAnim(240.0f);
    {   /* (part buscando102) the four boxes under the animation; the page's line then goes a little lower */
        f32 ny = v->qc && v->state == PORT_HUB_SEARCHING ? 298.0f : 284.0f;
        OmMm_DrawFill(v, p, 283.0f);
        if (sMmSuggest && ranked) { /* (the owner, part 239: at 5 minutes quick match is SUGGESTED, only a notice) */
            Ps_Copy(t, "Few players are searching ranked right now: Quick Match may find a match sooner. This search goes on.", 240);
            Om_FsBox(t, 72.0f, ny, 440.0f, 0.5f, 13.0f, 0);
        } else if (sMmNote[0] != 0) {
            Ps_CopyRaw(t, sMmNote, 240);
            Om_FsBox(t, 72.0f, ny, 440.0f, 0.5f, 13.0f, sMmNoteStyle == 4);
        }
    }
}

/* A team's two players (nick, and in ranked his letter), at page x `cx`. */
static void OmMm_Team(const PortHubView *v, s32 team, f32 cx, s32 ranked) {
    s32 m;
    char t[48];
    for (m = 0; m < 2; m++) {
        const char *l = v->teamLetter[team][m];
        f32 y = 160.0f + (f32)m * 30.0f;
        Ps_CopyRaw(t, v->teamNick[team][m][0] ? v->teamNick[team][m] : "-", 48);
        Ps_Align(1);
        Om_Row(cx, y, t, 0.72f, 180.0f, strcmp(v->teamNick[team][m], v->nick) == 0 ? 1 : 0);
        Ps_Align(0);
        if (ranked && l[0] != 0) {
            s32 r = l[0] == 'Z' ? PS_RANK_Z : l[0] == 'S' ? PS_RANK_S : l[0] == 'A' ? PS_RANK_A : l[0] == 'B' ? PS_RANK_B : l[0] == 'C' ? PS_RANK_C : PS_RANK_D;
            Ps_Rank(r, team == 0 ? cx - 78.0f : cx + 78.0f, y, 20.0f, 0x80);
        }
    }
}
/* The rules of the match (the server's: ranked's are fixed; quick's New mechanics from the queue). */
static void OmMm_RulesLine(char *out, const PortHubView *v) {
    char a[60], n[12];
    s32 ranked = v->mode == PORT_HUB_MODE_RANKED;
    Ps_Copy(out, ranked ? "Ranked 2 vs 2" : "Quick Match 2 vs 2", 200);
    Ps_Cat(out, ". ", 200);
    Ps_Copy(a, v->nm == PORT_HUB_NM_OFF ? "New mechanics off" : "New mechanics on", 60);
    Ps_Cat(out, a, 200);
    Ps_Cat(out, ", ", 200);
    Ps_Copy(a, "revive, fusion 30 s, 360 s.", 60);
    Ps_Cat(out, a, 200);
    Ps_Cat(out, " ", 200);
    if (ranked && v->maxFightsRanked > 0) {
        Ps_Copy(a, "Fights with the same players, at most:", 60);
        Ps_Cat(out, a, 200);
        Ps_Cat(out, " ", 200);
        Om_Num(n, v->maxFightsRanked, 1, 0);
        Ps_Cat(out, n, 200);
        Ps_Cat(out, ".", 200);
    } else if (!ranked) {
        Ps_Copy(a, "Rematches without a cap.", 60);
        Ps_Cat(out, a, 200);
    }
}
static void OmMm_DrawFound(const PortHubView *v) {
    char t[240], u[24];
    s32 ranked = v->mode == PORT_HUB_MODE_RANKED, k, secs = (v->acceptLeftMs + 999) / 1000;
    Om_FullPanel(40.0f);
    Ps_Align(1);
    Om_Row(256.0f, 90.0f, "Match found!", 1.1f, 400.0f, 1);
    Ps_Text(140.0f, 120.0f, "Team A", 0.6f, 160.0f, 3);
    Ps_Text(372.0f, 120.0f, "Team B", 0.6f, 160.0f, 3);
    Ps_Text(256.0f, 166.0f, "VS", 0.9f, 60.0f, 1);
    Ps_Align(0);
    OmMm_Team(v, 0, 140.0f, ranked);
    OmMm_Team(v, 1, 372.0f, ranked);
    OmMm_RulesLine(t, v);
    Om_FsBox(t, 72.0f, 206.0f, 440.0f, 0.46f, 12.0f, 1);
    /* how many accepted (the Hub says how many, not who): one pill per player, yellow when accepted */
    for (k = 0; k < 4; k++) {
        f32 x0 = 196.0f + (f32)k * 32.0f;
        Om_Pill(x0, x0 + 24.0f, 251.0f, 6.0f, k < v->accepted, 0x80);
    }
    Ps_Copy(t, "Accepted:", 240);
    Ps_Cat(t, " ", 240);
    Om_Num(u, v->accepted, 1, 0);
    Ps_Cat(t, u, 240);
    Ps_Cat(t, " / ", 240);
    Om_Num(u, v->of, 1, 0);
    Ps_Cat(t, u, 240);
    Ps_Align(1);
    Ps_Text(256.0f, 259.0f, t, 0.55f, 300.0f, 0);
    if (v->state == PORT_HUB_FOUND) {
        Om_Num(u, secs, 1, 0);
        Om_Row(256.0f, 287.0f, u, 1.0f, 100.0f, 1);
    }
    Ps_Align(0);
    if (v->state != PORT_HUB_FOUND) {
        Ps_Copy(t, "A moment...", 240);
    } else if (v->iAccepted) {
        Ps_Copy(t, "You accepted: waiting for the others.", 240);
    } else {
        Ps_CopyRaw(t, "{X} / {ST} ", 240);
        Ps_Copy(u, "Accept", 24);
        Ps_Cat(t, u, 240);
        Ps_Cat(t, "      {O} ", 240);
        Ps_Copy(u, "Decline", 24);
        Ps_Cat(t, u, 240);
    }
    Om_FsLine(256.0f, 302.0f, t, 0.62f, 1, 0);
}
static void OmMm_DrawRoom(void) {
    Relay4MenuView rv;
    char t[240], u[24];
    s32 k, in = 0;
    Relay4_MenuView(&rv);
    Om_FullPanel(40.0f);
    Ps_Align(1);
    Om_Row(256.0f, 96.0f, "Match found!", 1.1f, 400.0f, 1);
    Ps_Text(256.0f, 130.0f, rv.phase == 3 || sMmRoomSt == 3 ? "The match begins..." : "Connecting to the other players...", 0.7f, 380.0f, 0);
    for (k = 0; k < 4; k++) {
        in += (rv.mask >> k) & 1;
    }
    if (rv.phase >= 2) { /* (in the room: who is there, green once ready) */
        Ps_Copy(t, "In the match's room:", 240);
        Ps_Cat(t, " ", 240);
        Om_Num(u, in, 1, 0);
        Ps_Cat(t, u, 240);
        Ps_Cat(t, " / 4", 240);
        Ps_Text(256.0f, 160.0f, t, 0.55f, 300.0f, 3);
        for (k = 0; k < 4; k++) {
            if (rv.nick[k][0] != 0) {
                Ps_CopyRaw(t, rv.nick[k], 48);
                Ps_Text(k < 2 ? 160.0f : 352.0f, 184.0f + (f32)(k & 1) * 18.0f, t, 0.55f, 180.0f, (rv.ready >> k) & 1 ? 5 : 4);
            }
        }
    }
    Ps_Align(0);
    OmMm_WaitAnim(236.0f);
}

/* ----------------------------------------------------------------------------------------------------- actions */
/* Sends the search of `mode` with the page's choices (kept apart for Quick Match and Ranked): 1 = sent. Refused here,
   with the reason on the page, when it cannot go (nothing is sent then). */
static s32 OmMm_Search(s32 mode, const PortLoginStatus *st, const PortHubView *v, const PortHubParty *p) {
    s32 ok;
    if (!Om_SignedIn(st) && mode != PORT_HUB_MODE_QUICK) { /* (part menus12: a guest searches Quick Match only) */
        OmMm_Note("Sign in first (Profile): ranked needs your BTLeague account.", 4);
        return 0;
    }
    if (p->members == 2 && !p->leader) {
        OmMm_Note("In a group only its leader searches: his search shows here when he starts it.", 4);
        return 0;
    }
    if (v->state == PORT_HUB_OFF || v->state == PORT_HUB_CONNECTING || v->state == PORT_HUB_RETRY) {
        OmMm_Note(v->waking > 0 ? "The online service is waking up (this can take up to a minute). Try again in a moment."
                                : "Connecting to the online service... Try again in a moment.", 4);
        return 0;
    }
    if (v->state == PORT_HUB_FAILED && strcmp(v->failWord, "version_too_old") == 0) { /* (part rachajuego13) */
        OmMm_Note("Your version of the game is out of date: update it to play online (Lobby, Quick Match and Ranked).", 4);
        return 0;
    }
    if (v->state == PORT_HUB_FAILED) {
        OmMm_Note("Could not connect to the online service. Leave Dragon Online and come back to try again.", 4);
        return 0;
    }
    if (sMmAgainT > 0) {
        OmMm_NoteWait("Wait a moment before searching again:", (sMmAgainT + 59) / 60);
        return 0;
    }
    ok = mode == PORT_HUB_MODE_RANKED ? Port_Hub_Search(mode, sMmRank, sMmRConn, PORT_HUB_NM_ON) : Port_Hub_Search(mode, PORT_HUB_RANK_ANY, sMmConn, sMmNm);
    if (ok) {
        sMmMode = mode;
        sMmFrom = mode == PORT_HUB_MODE_RANKED ? OM_RSEARCH : OM_QUICK;
        sMmNote[0] = 0;
        sMmSuggest = 0;
        sMmWindow = -2;
        sMmWidenT = 0;
        sOmPage = OM_SEARCH;
        Snd_PlaySe(1, 1);
        Port_OnlineProfile_TestSay("mm: search sent (1 ranked, 2 quick)", mode);
    } else {
        Snd_PlaySe(1, 7);
    }
    return ok;
}

/* The page a search goes back to (its own; the first page if none). */
static void OmMm_Back(void) {
    sOmPage = sMmFrom == OM_RSEARCH || sMmFrom == OM_QUICK ? sMmFrom : OM_HUB;
    sMmAgainT = OM_MM_AGAIN_GAP;
}

static void OmMm_RoomLeave(void) {
    if (sMmRoomSt == 1 || sMmRoomSt == 2) {
        Relay4_MenuLeave();
    }
    sMmRoomSt = 0;
}

/* A refusal of the Hub (or of its client, local) about the search, in plain words; 0 = not the search's. */
static s32 OmMm_ErrorNote(const PortHubEvent *e) {
    const char *w = e->word;
    if (strcmp(w, "search_rate") == 0 || strcmp(w, "out_rate") == 0) {
        s32 s = e->retryInMs > 0 ? (e->retryInMs + 999) / 1000 : 3;
        sMmAgainT = s * 60;
        OmMm_NoteWait("Too many searches in a short time. You can search again in", s);
    } else if (strcmp(w, "cooldown") == 0) {
        char t[16];
        Ps_Copy(sMmNote, strcmp(e->detail, "partner") == 0 ? "Ranked is locked for your partner for a while (matches found and not accepted). Time left:"
                                                             : "Ranked is locked for you for a while (3 matches found and not accepted in 15 minutes). Time left:", 240);
        Ps_Cat(sMmNote, " ", 240);
        OmMm_Clock(t, e->untilS);
        Ps_Cat(sMmNote, t, 240);
        sMmNoteStyle = 4;
    } else if (strcmp(w, "group_rank_gap") == 0) {
        OmMm_Note("Your group's ranks are too far apart for ranked (2 ranks at most).", 4);
    } else if (strcmp(w, "ranked_off") == 0) {
        OmMm_Note("Ranked is closed right now.", 4);
    } else if (strcmp(w, "ranked_unavailable") == 0 || strcmp(w, "backend_unavailable") == 0) {
        OmMm_Note("Ranked cannot start: BTLeague's server does not answer. Try again later (Quick Match works).", 4);
    } else if (strcmp(w, "ranked_needs_account") == 0 || strcmp(w, "guest") == 0) {
        OmMm_Note("Ranked needs a BTLeague account (for both players of a group).", 4);
    } else if (strcmp(w, "quick_off") == 0) {
        OmMm_Note("Quick Match is closed right now.", 4);
    } else if (strcmp(w, "party_incomplete") == 0) {
        OmMm_Note("Your partner is not connected right now: the group cannot search.", 4);
    } else if (strcmp(w, "party_version") == 0) {
        OmMm_Note("Your partner has a different version of the game: the group cannot search. Both need the latest version.", 4); /* (part rachajuego13: also another build) */
    } else if (strcmp(w, "not_leader") == 0) {
        OmMm_Note("In a group only its leader searches: his search shows here when he starts it.", 4);
    } else if (strcmp(w, "already_searching") == 0 || strcmp(w, "searching") == 0) {
        OmMm_Note("A search is already going on.", 4);
    } else if (strcmp(w, "not_connected") == 0) {
        OmMm_Note("Not connected to the online service yet. Try again in a moment.", 4);
    } else if (strcmp(w, "bad_matched") == 0) {
        OmMm_Note("The match could not be read. Search again.", 4);
    } else if (strcmp(w, "bad_search") == 0) {
        OmMm_Note("The search could not be sent. Try again.", 4);
    } else {
        return 0;
    }
    return 1;
}

/* What the Hub said (online_menu.c Om_HubEvents, every event in order): the pages follow the search. */
static void OmMm_Event(const PortHubEvent *e) {
    switch (e->kind) {
    case PORT_HUB_EV_QUEUED:
        if (e->mode == PORT_HUB_MODE_RANKED || e->mode == PORT_HUB_MODE_QUICK) {
            if (sMmMode != e->mode) {
                sMmFrom = e->mode == PORT_HUB_MODE_RANKED ? OM_RSEARCH : OM_QUICK; /* (a partner: the leader's search) */
            }
            sMmMode = e->mode;
        }
        if (sOmPage != OM_SEARCH) {
            sMmSuggest = 0;
            sMmWindow = -2;
            if (sOmPage != OM_FOUND && sOmPage != OM_ROOM) {
                sMmNote[0] = 0;
            }
            sOmPage = OM_SEARCH;
            sOmPop = POP_NONE;
        }
        if (sMmWindow != -2 && e->window != sMmWindow) {
            sMmWidenT = 300; /* (the search widened: said for 5 s) */
            Port_OnlineProfile_TestSay("mm: the search widened, window", e->window);
        }
        sMmWindow = e->window;
        break;
    case PORT_HUB_EV_SUGGEST:
        sMmSuggest = 1;
        Snd_PlaySe(1, 1);
        Port_OnlineProfile_TestSay("mm: quick match suggested (5 minutes), seconds", e->waitS);
        break;
    case PORT_HUB_EV_FOUND:
        sOmPage = OM_FOUND;
        sOmPop = POP_NONE;
        sMmFoundSaid = 0;
        Snd_PlaySe(1, 1);
        Port_OnlineProfile_TestSay("mm: match found, seconds to accept", e->acceptInS);
        break;
    case PORT_HUB_EV_FOUNDSTATUS:
        Snd_PlaySe(1, 0);
        Port_OnlineProfile_TestSay("mm: accepted so far", e->accepted);
        break;
    case PORT_HUB_EV_REQUEUED: {
        const char *w = e->word;
        OmMm_RoomLeave();
        sOmPage = OM_SEARCH;
        sMmWindow = -2;
        OmMm_Note(strcmp(w, "other_not_accepted") == 0 ? "Someone did not accept the match: you are back in the queue (your time is kept)."
                  : strcmp(w, "latency") == 0 ? "The connection between the players was too slow for your choice: back in the queue (your time is kept)."
                  : strcmp(w, "no_show") == 0 ? "A player did not come to the match: back in the queue (your time is kept)."
                  : strcmp(w, "select_abort") == 0 ? "A player left the character select: back in the queue (your time is kept)."
                  : strcmp(w, "select_stall") == 0 ? "The character select took too long: back in the queue (your time is kept)."
                  : strcmp(w, "link_failed") == 0 ? "Two of the players could not connect to each other: back in the queue (your time is kept)."
                                                  : "Back in the queue (your time is kept).", 5);
        Snd_PlaySe(1, 2);
        Port_OnlineProfile_TestSay("mm: back in the queue (requeued)", 0);
        break;
    }
    case PORT_HUB_EV_DROPPED: {
        const char *w = e->word;
        OmMm_RoomLeave();
        if (strcmp(w, "not_accepted") == 0) {
            OmMm_Note(sMmMode == PORT_HUB_MODE_RANKED ? "You did not accept the match (or declined it): you are out of the queue, without losing points. In ranked, 3 in 15 minutes lock ranked for 5 minutes."
                                                      : "You did not accept the match (or declined it): you are out of the queue.", 4);
        } else if (strcmp(w, "partner_not_accepted") == 0) {
            OmMm_Note("Your partner did not accept the match: your group's search ended.", 4);
        } else if (strcmp(w, "party_left") == 0) {
            OmMm_Note("You left the group: its search ended.", 4);
        } else if (strcmp(w, "partner_left") == 0) {
            OmMm_Note("Your partner left the group: the search ended.", 4);
        } else if (strcmp(w, "partner_gone") == 0) {
            OmMm_Note("Your partner lost the connection: the search ended.", 4);
        } else if (strcmp(w, "gone") == 0) {
            OmMm_Note("The search ended when the connection to the online service was lost. Search again.", 4);
        } else if (strcmp(w, "cancelled") == 0) {
            OmMm_Note("Search cancelled.", 4);
        } else {
            OmMm_Note("The search ended.", 4);
        }
        if (sOmPage == OM_SEARCH || sOmPage == OM_FOUND || sOmPage == OM_ROOM) {
            OmMm_Back();
        }
        Port_OnlineProfile_TestSay("mm: the search ended (dropped)", 0);
        break;
    }
    case PORT_HUB_EV_MATCHED:
        sOmPage = OM_ROOM;
        sMmRoomSt = 1;
        sMmRoomT = 0;
        sMmRoomTries = 0;
        sMmNote[0] = 0;
        Port_OnlineProfile_TestSay("mm: matched (slot of the room)", e->slot);
        break;
    case PORT_HUB_EV_ERROR:
        if (OmMm_ErrorNote(e)) {
            if (sOmPage == OM_SEARCH && sMmRoomSt == 0) { /* (a search that was refused: back to its page, the reason said) */
                s32 keep = sMmAgainT;
                OmMm_Back();
                sMmAgainT = keep; /* (only the Hub's own wait, if it gave one) */
            }
            Snd_PlaySe(1, 7);
            Port_OnlineProfile_TestSay("mm: a refusal said on the page, local", e->local);
        }
        break;
    default:
        break;
    }
}

/* Why the room or its session ended, in plain words (when the Hub does not put the player back in the queue). */
static void OmMm_RoomEndNote(const Relay4MenuView *rv) {
    const char *w = rv->endWord;
    if (rv->end == R4END_CLOSED && strcmp(w, "latency") == 0) {
        OmMm_Note("The connection between the players was too slow for your choice: the match was cancelled.", 4);
    } else if (rv->end == R4END_CLOSED && strcmp(w, "no_show") == 0) {
        OmMm_Note("A player did not come to the match: it was cancelled.", 4);
    } else if (rv->end == R4END_CLOSED && strcmp(w, "select_abort") == 0) {
        OmMm_Note("A player left the character select: the match was cancelled.", 4);
    } else if (rv->end == R4END_CLOSED && strcmp(w, "select_stall") == 0) {
        OmMm_Note("The character select took too long: the match was cancelled.", 4);
    } else if (rv->end == R4END_CLOSED && strcmp(w, "link_failed") == 0) {
        OmMm_Note("Two of the players could not connect to each other: the match was cancelled.", 4);
    } else if (rv->end == R4END_CONNECT || rv->end == R4END_LOST) {
        OmMm_Note("The connection to the online service was lost: the match could not go on.", 4);
    } else if (rv->end == R4END_REFUSED) {
        OmMm_Note("The match's room could not be entered (it was closed or full).", 4);
    } else if (rv->end == R4END_LINKS || rv->end == R4END_GONE) {
        OmMm_Note("Could not connect to the other players: the match was cancelled.", 4);
    } else if (rv->end == R4END_NOTSAME) {
        OmMm_Note("The four games are not the same version or game data: the match was cancelled.", 4);
    } else {
        OmMm_Note("The match ended.", 4);
    }
}

/* Once a frame, BEFORE the Hub's events (online_menu.c Om_Run): the room and its session. A session that is over comes
   back here (gs/net.c Port_NetSessionsEnded changes); its end, then the events of this frame (a "requeued" puts the page
   on Searching with its own words). */
static void OmMm_Before(const PortHubView *v) {
    Relay4MenuView rv;
    if (sMmAgainT > 0) {
        sMmAgainT--;
    }
    if (sMmWidenT > 0) {
        sMmWidenT--;
    }
    if (sMmFillPopT > 0) { /* (part buscando102) */
        sMmFillPopT--;
    }
    if (sMmRoomSt == 3 && Port_NetSessionsEnded() != sMmSessEnded) {
        s32 leave = Port_NetMenuLastLeave();
        Relay4_MenuView(&rv);
        sMmRoomSt = 0;
        if (!sOmView) {
            Om_ViewStart(); /* (the model again: it was put away before the session) */
        }
        Port_OnlineProfile_TestSay("mm: back from the match's session, end", rv.end);
        Port_OnlineProfile_StatsStale(); /* (part rachajuego13) the win streak changed: asked again when Ranked / Profile opens */
        Port_Raffle_Stale(); /* (part sorteo15) the weekly draw: a number may have come with this session (asked again in a few seconds) */
        Port_OnlineProfile_TestSay("mm: back from the match's session, how this player left", leave);
        if (leave == 1 && rv.end == R4END_BACK) { /* Find Another Match: the same search again (one message) */
            sOmPage = sMmFrom;
            sMmNote[0] = 0;
            sMmAgainT = 0;
            sMmAgainAsk = 1;
            Port_OnlineProfile_TestSay("mm: Find Another Match: searching again", sMmMode);
            return; /* (OmMm_Frame sends it, with the frame's state) */
        }
        if (leave == 5) {
            OmMm_Note("The character select's time ran out: the match is over.", 4);
            OmMm_Back();
        } else if (rv.end == R4END_BACK || leave == 2 || leave == 3) {
            sMmNote[0] = 0;
            sOmPage = OM_HUB;
        } else {
            OmMm_RoomEndNote(&rv);
            OmMm_Back();
        }
        sMmAgainT = 0;
        if (v->state == PORT_HUB_SEARCHING || v->state == PORT_HUB_FOUND) {
            sOmPage = v->state == PORT_HUB_FOUND ? OM_FOUND : OM_SEARCH;
        }
    }
}

/* The 60 s cap in frames; (testing) BT3_TEST_MM_ROOMCAP=<s> a shorter one (under 60), only with a local test service
   (the menu test driver's rule: BT3_BACKEND_URL and BT3_RELAY_URL on 127.0.0.1), to see the cap without waiting for it. */
static s32 OmMm_RoomCap(void) {
    s32 s = Port_ViewEnv("BT3_TEST_MM_ROOMCAP", 0);
    return s > 0 && s < 60 && Port_OnlineProfile_TestLocal() ? s * 60 : OM_MM_ROOM_CAP;
}

/* Once a frame, after the events: the room (open it, follow it, its session; the 60 s cap), the pages kept in step with
   the Hub's state. */
static void OmMm_Frame(const PortLoginStatus *st, const PortHubView *v, const PortHubParty *p) {
    Relay4MenuView rv;
    OmMm_PrefsRead();
    if (sMmAgainAsk) { /* (Find Another Match, once: not when the Hub put the player back in the queue meanwhile) */
        sMmAgainAsk = 0;
        if (sMmRoomSt == 0 && (v->state == PORT_HUB_MATCHED || v->state == PORT_HUB_IDLE)) {
            OmMm_Search(sMmMode, st, v, p);
        }
    }
    if (sMmRoomSt == 1) {
        s32 r = Relay4_MenuOpenMatch();
        if (r > 0) {
            sMmRoomSt = 2;
            Port_OnlineProfile_TestSay("mm: entering the match's room", 1);
        } else if (r < 0 || ++sMmRoomTries > 300) {
            Relay4_MenuView(&rv);
            OmMm_RoomEndNote(&rv);
            sMmRoomSt = 0;
            OmMm_Back();
        }
    } else if (sMmRoomSt == 2) {
        Relay4_MenuView(&rv);
        sMmRoomT++;
        if (rv.phase == 3) {
            if (sOmView) { /* the viewer put away first: the session starts the game again from its first blank */
                Port_View4SelEnd(1);
                sOmView = 0;
            }
            sMmSessEnded = Port_NetSessionsEnded();
            if (Port_NetMenuSessionAsk()) {
                sMmRoomSt = 3;
                Port_OnlineProfile_TestSay("mm: the match's session begins (frames after matched)", sMmRoomT);
            } else {
                Relay4_MenuLeave();
                sMmRoomSt = 0;
                OmMm_Note("This build of the game cannot start an online session from the menu.", 4);
                OmMm_Back();
            }
        } else if (rv.phase == -1) {
            Relay4_MenuLeave();
            sMmRoomSt = 0;
            OmMm_RoomEndNote(&rv);
            OmMm_Back(); /* (a "requeued" of the Hub, when it comes, puts the page on Searching) */
            Port_OnlineProfile_TestSay("mm: the match's room ended before its session, end", rv.end);
        } else if (sMmRoomT > OmMm_RoomCap()) {
            Relay4_MenuLeave();
            sMmRoomSt = 0;
            OmMm_Note("The match did not start: the other players did not come in 60 seconds. Search again.", 4);
            OmMm_Back();
            Port_OnlineProfile_TestSay("mm: the match's room did not start in 60 s: left", sMmRoomT);
        }
    }
    /* the pages in step with the Hub (a reconnection, a search that ended without an event this copy saw) */
    if (sMmRoomSt == 0) {
        if (sOmPage == OM_FOUND && v->state == PORT_HUB_SEARCHING) {
            sOmPage = OM_SEARCH;
        } else if ((sOmPage == OM_SEARCH || sOmPage == OM_FOUND) && (v->state == PORT_HUB_IDLE || v->state == PORT_HUB_FAILED || v->state == PORT_HUB_OFF)) {
            OmMm_Back();
        } else if (sOmPage == OM_ROOM) {
            OmMm_Back();
        }
    }
}

/* ---------------------------------------------------------------------------------------------------- the input */
static void OmMm_Enter(s32 row) { /* the first page's Quick Match (0) / Ranked (1) */
    sOmPage = row == 0 ? OM_QUICK : OM_RANKED;
    sMmNote[0] = 0;
    if (row != 0) {
        Port_OnlineProfile_AskStats(); /* (part rachajuego13) the win streak of the search button (kept 60 s, capped) */
    }
    Snd_PlaySe(1, 1);
}
static void OmMm_Input(Pad *pad, const PortLoginStatus *st, const PortHubView *v, const PortHubParty *p) {
    u32 pr = pad->gamePressed;
    s32 *cur = &sOmCur[sOmPage], side;
    switch (sOmPage) {
    case OM_QUICK:
        if (Ps_Move(cur, OM_MM_QUICK_ROWS)) {
            sMmNote[0] = 0;
        }
        side = Ps_Side();
        if (side != 0 && (*cur == 1 || *cur == 2)) {
            s32 *x = *cur == 1 ? &sMmNm : &sMmConn;
            *x = Ps_Wrap(*x + side, 0, 2);
            OmMm_PrefsWrite();
            Snd_PlaySe(1, 0);
        } else if (side != 0 && *cur == 0) {
            OmMm_Note("Free for all (FFA): coming soon.", 4);
            Snd_PlaySe(1, 7);
        }
        if ((pr & PADG_CROSS) && *cur == 3) {
            OmMm_Search(PORT_HUB_MODE_QUICK, st, v, p);
        } else if (pr & PADG_TRIANGLE) {
            sOmPage = OM_HUB;
            Snd_PlaySe(1, 2);
        }
        break;
    case OM_RANKED:
        if (Ps_Move(cur, OM_MM_RANKED_ROWS)) {
            sMmNote[0] = 0;
        }
        if (pr & PADG_CROSS) {
            if (*cur == 0 && !OmMm_RowDim(OM_RANKED, 0, v)) {
                sOmPage = OM_RSEARCH;
                sMmNote[0] = 0;
                Snd_PlaySe(1, 1);
            } else if (*cur == 0) {
                OmMm_Note(strcmp(v->rankedWhy, "guest") == 0 ? "Ranked needs a BTLeague account." :
                          strcmp(v->rankedWhy, "backend_unavailable") == 0 ? "Ranked cannot start: BTLeague's server does not answer. Try again later (Quick Match works)."
                                                                           : "Ranked is closed right now.", 4);
                Snd_PlaySe(1, 7);
            } else if (*cur == 1) { /* (part menus12) the ranking: src/menu/online_rank.c */
                OmRk_EnterRanking();
            } else {
                OmRk_EnterRules();
            }
        } else if (pr & PADG_TRIANGLE) {
            sOmPage = OM_HUB;
            Snd_PlaySe(1, 2);
        }
        break;
    case OM_RSEARCH:
        if (Ps_Move(cur, OM_MM_RSEARCH_ROWS)) {
            sMmNote[0] = 0;
        }
        side = Ps_Side();
        if (side != 0 && *cur < 2) {
            s32 *x = *cur == 0 ? &sMmRank : &sMmRConn;
            *x = Ps_Wrap(*x + side, 0, 2);
            OmMm_PrefsWrite();
            Snd_PlaySe(1, 0);
        }
        if ((pr & PADG_CROSS) && *cur == 2) {
            OmMm_Search(PORT_HUB_MODE_RANKED, st, v, p);
        } else if (pr & PADG_TRIANGLE) {
            sOmPage = OM_RANKED;
            Snd_PlaySe(1, 2);
        }
        break;
    case OM_SEARCH:
        if (pr & (PADG_CIRCLE | PADG_TRIANGLE)) {
            if (Port_Hub_Cancel()) {
                Snd_PlaySe(1, 2);
                Port_OnlineProfile_TestSay("mm: cancel sent", 0);
            } else {
                Snd_PlaySe(1, 7);
            }
        }
        break;
    case OM_FOUND:
        if (v->state == PORT_HUB_FOUND && !v->iAccepted && (pr & (PADG_CROSS | PADG_START))) {
            if (Port_Hub_Accept()) {
                Snd_PlaySe(1, 1);
                Port_OnlineProfile_TestSay("mm: accept sent", 1);
            }
        } else if (v->state == PORT_HUB_FOUND && (pr & PADG_CIRCLE)) {
            if (Port_Hub_Decline()) {
                Snd_PlaySe(1, 2);
                Port_OnlineProfile_TestSay("mm: decline sent", 0);
            }
        }
        break;
    default:
        break;
    }
}

/* ----------------------------------------------------------------------------------------------- online_menu.c */
static void OmMm_Title(char *out) {
    Ps_CopyRaw(out, sOmPage == OM_QUICK ? "Quick Match" : sOmPage == OM_RANKED ? "Ranked" : sOmPage == OM_RSEARCH ? "Ranked Search"
                    : sOmPage == OM_SEARCH ? "Searching" : "Match Found", 40);
}
static void OmMm_Help(char *out) {
    s32 c = sOmCur[sOmPage];
    const char *s = "";
    if (OmMm_Rows(sOmPage) > 0 && sMmNote[0] != 0) { /* (the page's line, until the cursor moves) */
        Ps_CopyRaw(out, sMmNote, 400);
        return;
    }
    switch (sOmPage) {
    case OM_QUICK:
        s = c == 0 ? "Mode: 2 vs 2, alone or with your group. Free for all (FFA): coming soon."
          : c == 1 ? "New mechanics: Any finds a match sooner (if someone asks for On, the match is On). On or Off: only with players who chose the same or Any."
          : c == 2 ? "Connection: Very good = up to 150 ms between every two players, Good = up to 250 ms, Any = no limit. Never relaxed while you wait."
                   : "{X} searches a Quick Match 2 vs 2 with these choices (kept for the next time). No points and no Zeni; rematches without a cap.";
        break;
    case OM_RANKED:
        if (c == 0 && sMmStreak > 100) { /* (part rachajuego13) the streak said where the search row is explained */
            char n[16], m[16];
            Ps_Copy(out, "Win streak:", 400);
            Ps_Cat(out, " ", 400);
            Om_Num(n, sMmStreakN, 1, 0);
            Ps_Cat(out, n, 400);
            Ps_Cat(out, " (", 400);
            OmMm_MultText(m, sMmStreak);
            Ps_Cat(out, m, 400);
            Ps_Cat(out, "). ", 400);
            {
                char rest[300];
                Ps_Copy(rest, "Your ranked points of a win are multiplied while it lasts; a defeat or leaving sets it back to 0.", 300);
                Ps_Cat(out, rest, 400);
            }
            return;
        }
        s = c == 0 ? "Search a ranked 2 vs 2 match: points, ranks and online Zeni. New mechanics always on; up to 3 fights with the same players."
          : c == 1 ? "The ranking of this season: the top 100 and your own top (10 above and 10 below you)."
                   : "The rules of ranked: the fights, leaving, points and ranks, the search, Zeni.";
        break;
    case OM_RSEARCH:
        s = c == 0 ? "Similar: players near your team's rank first. Higher: stronger teams first. Any: no preference. Only a priority, never a filter."
          : c == 1 ? "Connection: Very good = up to 150 ms between every two players, Good = up to 250 ms, Any = no limit. Never relaxed while you wait."
                   : "{X} starts the search (your choices are kept for the next time). Accept the match found within 10 seconds.";
        break;
    case OM_SEARCH:
        s = "The search widens by itself while you wait. {O} cancels the search.";
        break;
    case OM_FOUND:
        s = "Accept within 10 seconds: {X} or {ST} accepts, {O} declines. If someone does not accept, the others go back to the queue with their time.";
        break;
    default:
        s = "Connecting to the other three players: the character select comes next.";
        break;
    }
    Ps_CopyRaw(out, s, 400);
}
/* The foot's buttons of these pages (1 = drawn here; 0 = the menu's own "Enter / Back"). */
static s32 OmMm_Prompts(void) {
    char t[120], a[40];
    if (sOmPage != OM_SEARCH && sOmPage != OM_FOUND && sOmPage != OM_ROOM) {
        return 0;
    }
    if (sOmPage == OM_SEARCH) {
        Ps_CopyRaw(t, "{O} ", 120);
        Ps_Copy(a, "Cancel", 40);
        Ps_Cat(t, a, 120);
        Om_FsLine(490.0f, 418.0f, t, 0.8f, 2, 0);
    }
    return 1;
}
static void OmMm_Draw(const PortHubView *v, const PortHubParty *p) {
    switch (sOmPage) {
    case OM_QUICK:
    case OM_RANKED:
    case OM_RSEARCH:
        OmMm_DrawRows(sOmPage, sOmCur[sOmPage], v);
        OmMm_DrawUnder(sOmPage, p);
        break;
    case OM_SEARCH:
        OmMm_DrawSearch(v, p);
        break;
    case OM_FOUND:
        OmMm_DrawFound(v);
        break;
    case OM_ROOM:
        OmMm_DrawRoom();
        break;
    default:
        break;
    }
}

#else
typedef int OnlineMmIsPartOfOnlineMenu; /* (compiled alone: nothing; src/menu/online_menu.c includes this file) */
#endif
