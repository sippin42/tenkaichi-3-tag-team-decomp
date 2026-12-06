/*
 * PC only (part menus12): Dragon Online's Ranked > Ranking, Ranked > Rules and the first page's Top 10. This file is PART
 * OF src/menu/online_menu.c (OM_RK_INSIDE: included after online_friends.c, whose renders it shares), so it draws with
 * the same pieces and shares its state. Compiled alone it is empty.
 *
 *  - Ranking (ONLINE_DECISIONS: "arranca en el TOP 100; L1 / R1 rotan entre el top 20 y 'tu top' (10 por encima y 10
 *    por debajo de tu posicion; si ya estas en el top 100, simplemente te mueve a tu posicion destacando tu nombre). Tu
 *    nombre SIEMPRE destacado"; the approved mock p290m P257_DrawRanking, parts 269m-272m): a full page without the model
 *    (the window of the tables and the friends), narrower than the screen out of 4:3 (the mock's 124 on each side); the
 *    top 100 in pages of 10 (Left / Right), L1 / R1 "your top" and back; each row the place, the rank letter (Z, S, A, B,
 *    C, D), the favourite's render (the face, square; none = the "random" render), the nick and the points; the top 3 on
 *    gold / silver / bronze pills, the player's own row yellow. The backend decides who is in it (its minimum of ranked
 *    fights this season, no developer accounts): gs/online_ranking.c.
 *  - Rules: the 7 pages of the mock's text (+ WIN STREAK, part rachajuego13: 8), checked against the code and the default configuration (PARTE_menus12.md
 *    lists every change), Left / Right.
 *  - Top 10 (the owner, 2026-11-26: "que en la pantalla online aparezca de una el top 10 a la derecha en un panel que se
 *    pueda ocultar con circulo y se recuerde si lo dejaste oculto o visible"; the mock's P290_DrawTop10): the top 100's
 *    first page, small, at the right of the first page; Circle hides / shows it (kept in a file of its own); signed out
 *    too (public data). In a group the partner's nick is not drawn while it is shown (as the mock: the owner, 2026-11-29).
 */
#ifdef OM_RK_INSIDE
#include "../../port/src/gs/online_ranking.h"

#define OM_RK_L 124.0f /* the mock's P257_RANK_L: the table 264 wide, centred, on every screen shape */
#define OM_RK_PAGES 8 /* (part rachajuego13: + WIN STREAK) */

static s32 sRkMode PORT_HOST;   /* 0 the top 100, 1 your top */
static s32 sRkPage PORT_HOST;   /* the top 100's page (0..9) */
static s32 sRkFirst PORT_HOST = -1; /* your top: the first row shown (-1: around your own, once it came) */
static s32 sRkRules PORT_HOST;  /* the rules' page */
static s32 sRkTop10 PORT_HOST = -1; /* the Top 10 shown (1) / hidden (0); -1 not read yet */

/* The top 3's pills (the mock's P257_MedalPill: Ultimate Training's entries 7 / 4, gold, silver, bronze tints).
   (part menus12, the owner twice: "cortes rectos en la parte de abajo y derecha ... tienen que quedar como la parte
   izquierda y la de arriba") The picture is whole and round (its texels 3..326 x 2..65), but it is drawn at about 0.4 of
   its size and a game texture has no smaller copies: the drawing skipped texels and the rim came out jagged, round at the
   left and cut straight at the right and the bottom (measured on the screen; mirrored halves and whole-unit edges did not
   help). Now the copy gs_draw.c makes of it when the game decodes it (TBO_MEDAL_GOLD / GREY, with its smaller copies) is
   drawn instead, at the page's exact positions: the same picture, smooth all round. Until that copy exists (the first
   frame) the game's texture is drawn as before, which is what makes the game decode it. */
extern int Port_MedalReady(int grey); /* port/src/gs/gs_draw.c */
static void OmRk_MedalPill(f32 x0, f32 x1, f32 y, f32 half, s32 medal) {
    f32 cap = half * 1.0f * 0.857f;
    s32 tex = medal == 1 ? 7 : 4;
    u32 tint = medal == 1 ? 0x808080 : medal == 2 ? 0xC8D0E4 : 0xF0985C;
    if (Port_MedalReady(medal != 1)) {
        s32 id = medal == 1 ? TBO_MEDAL_GOLD : TBO_MEDAL_GREY;
        f32 capL = cap * 33.0f / 32.0f, capR = cap * 34.0f / 32.0f, h2 = half * 66.0f / 64.0f;
        f32 v0 = 1.0f / 72.0f, v1 = 67.0f / 72.0f;
        Ps_Sprite(id, x0, y - h2, x0 + capL, y + h2, 2.0f / 336.0f, v0, 35.0f / 336.0f, v1, tint, 0x80);
        Ps_Sprite(id, x0 + capL, y - h2, x1 - capR, y + h2, 35.0f / 336.0f, v0, 294.0f / 336.0f, v1, tint, 0x80);
        Ps_Sprite(id, x1 - capR, y - h2, x1, y + h2, 294.0f / 336.0f, v0, 328.0f / 336.0f, v1, tint, 0x80);
        return;
    }
    if (sOmTrBars == NULL) {
        return;
    }
    sOmTint = tint;
    Om_TexA(sOmTrBars, tex, Ps_X(x0), y - half, Ps_X(x0 + cap), y + half, 3, 2, 35, 66, 0x80);
    Om_TexA(sOmTrBars, tex, Ps_X(x0 + cap), y - half, Ps_X(x1 - cap), y + half, 35, 2, 294, 66, 0x80);
    Om_TexA(sOmTrBars, tex, Ps_X(x1 - cap), y - half, Ps_X(x1), y + half, 294, 2, 326, 66, 0x80);
    sOmTint = 0;
}

static void OmRk_Bar(f32 x0, f32 x1, f32 y, f32 half, s32 pos, s32 mine) {
    if (pos >= 1 && pos <= 3 && !mine) {
        OmRk_MedalPill(x0, x1, y, half, pos);
    } else {
        Om_Pill(x0, x1, y, half, mine, mine ? 0x80 : 0x70);
    }
}

static s32 OmRk_Medal(s32 pos) {
    return pos == 1 ? 1 : pos == 2 ? 6 : pos == 3 ? 7 : 0;
}

static void OmRk_MyNick(char *out) {
    PortOnlineProfile pr;
    PortLoginStatus st;
    Port_OnlineProfile_Get(&pr);
    Port_Login_Status(&st);
    out[0] = 0;
    if (st.state == PORT_LOGIN_SIGNED_IN) {
        Ps_CopyRaw(out, pr.state == PORT_OPROF_READY && pr.nick[0] != 0 ? pr.nick : st.nick, 20);
    }
}

/* how many pages the top 100 has now (1 at least) */
static s32 OmRk_TopPages(const PortRanking *r) {
    s32 n = r->total < 0 ? 10 : r->total > 100 ? 100 : r->total;
    n = (n + PORT_RK_PAGE - 1) / PORT_RK_PAGE;
    return n < 1 ? 1 : n > 10 ? 10 : n;
}

/* the page's question to the server (only what it does not keep) */
static void OmRk_Ask(void) {
    PortLoginStatus st;
    Port_Login_Status(&st);
    if (sRkMode == 1 && st.state == PORT_LOGIN_SIGNED_IN) {
        Port_Ranking_Around();
    } else {
        Port_Ranking_Top(sRkPage, 60);
    }
}

static void OmRk_EnterRanking(void) {
    sOmPage = OM_RANKING;
    sRkMode = 0;
    sRkPage = 0;
    sRkFirst = -1;
    Port_Ranking_Retry(); /* (part rachajuego13) */
    OmRk_Ask();
    Snd_PlaySe(1, 1);
}

static void OmRk_EnterRules(void) {
    sOmPage = OM_RULES;
    sRkRules = 0;
    Snd_PlaySe(1, 1);
}

/* One row of the table at y: bar, rank letter, render; the texts in the second pass (OmRk_RowText). */
static void OmRk_RowArt(const PortRankRow *w, f32 l, f32 y) {
    s32 r = OmFr_RankIdx(w->rank);
    OmRk_Bar(l + 14.0f, 512.0f - l - 14.0f, y, 9.0f, w->pos, w->me);
    if (r >= 0) {
        Ps_Rank(r, l + 56.0f, y, 18.0f, 0x80);
    }
    OmFr_DrawPortrait(w->fav, l + 69.0f, y - 7.5f, l + 69.0f + 15.0f * 0.857f, y + 7.5f);
}
static void OmRk_RowText(const PortRankRow *w, f32 l, f32 y) {
    char t[24];
    s32 medal = OmRk_Medal(w->pos);
    Om_Num(t, w->pos, 1, 0);
    Ps_Align(1);
    Ps_Text(l + 32.0f, Ps_TextTop(y, medal ? 0.62f : 0.55f), t, medal ? 0.62f : 0.55f, 50.0f, medal);
    Ps_Align(0);
    Ps_CopyRaw(t, w->nick[0] != 0 ? w->nick : "-", 24); /* (a nick: never translated) */
    Ps_Text(l + 92.0f, Ps_TextTop(y, 0.55f), t, 0.55f, 160.0f, 0);
    Om_Num(t, w->points, 1, 1);
    Ps_Align(2);
    Ps_Text(512.0f - l - 26.0f, Ps_TextTop(y, 0.55f), t, 0.55f, 120.0f, w->me ? 0 : medal ? medal : 3);
    Ps_Align(0);
}

static void OmRk_Line(const char *s, f32 y, s32 style) {
    char t[300];
    Ps_Copy(t, s, 300);
    Om_FsBox(t, OM_RK_L + 26.0f, y, 512.0f - OM_RK_L - 26.0f, 0.55f, 15.0f, style);
}

static void OmRk_DrawRanking(void) {
    f32 l = OM_RK_L;
    PortRanking r;
    char me[24], t[120], u[24];
    const PortRankRow *rows;
    s32 n, i, first = 0, state;
    OmRk_MyNick(me);
    Port_Ranking_Get(&r, me);
    Om_FullPanel(l);
    /* your top in the top 100: its page there, your row yellow (the owner: "simplemente te mueve a tu posicion") */
    if (sRkMode == 1 && r.aState == PORT_RK_READY && r.eligible && r.myPos >= 1 && r.myPos <= 100 && sRkPage != (r.myPos - 1) / PORT_RK_PAGE) {
        sRkPage = (r.myPos - 1) / PORT_RK_PAGE;
        Port_Ranking_Top(sRkPage, 60);
        Port_Ranking_Get(&r, me);
    }
    if (sRkMode == 0 || (r.aState == PORT_RK_READY && r.eligible && r.myPos >= 1 && r.myPos <= 100)) {
        rows = r.rows;
        n = r.n;
        state = r.state;
        Ps_Copy(t, sRkMode == 0 ? "Top 100 - page" : "Your place in the top 100 - page", 120);
        Ps_Cat(t, " ", 120);
        Om_Num(u, sRkPage + 1, 1, 0);
        Ps_Cat(t, u, 120);
        Ps_Cat(t, " / ", 120);
        Om_Num(u, OmRk_TopPages(&r), 1, 0);
        Ps_Cat(t, u, 120);
    } else {
        rows = r.around;
        n = r.an;
        state = r.aState;
        if (sRkFirst < 0 && state == PORT_RK_READY) { /* (your row in the middle of the first look) */
            for (i = 0; i < n; i++) {
                if (rows[i].me) {
                    sRkFirst = i - 5;
                }
            }
            sRkFirst = sRkFirst < 0 ? 0 : sRkFirst;
        }
        first = sRkFirst > n - PORT_RK_PAGE ? n - PORT_RK_PAGE : sRkFirst;
        first = first < 0 ? 0 : first;
        Ps_Copy(t, "Your top: 10 above and 10 below you", 120);
    }
    Ps_Text(l + 22.0f, 68.0f, t, 0.55f, 512.0f - 2.0f * l - 40.0f, 2);
    Ps_Align(1);
    Ps_Text(l + 32.0f, 92.0f, "#", 0.5f, 40.0f, 4);
    Ps_Align(0);
    Ps_Text(l + 92.0f, 92.0f, "Player", 0.5f, 120.0f, 4);
    Ps_Align(2);
    Ps_Text(512.0f - l - 26.0f, 92.0f, "Points", 0.5f, 120.0f, 4);
    Ps_Align(0);
    if (state != PORT_RK_READY || (sRkMode == 1 && rows == r.around && !r.eligible) || n == 0) {
        if (state == PORT_RK_LOADING || state == PORT_RK_NONE) {
            OmRk_Line(r.waking > 0 ? "The online service is waking up (this can take up to a minute)..." : "Loading the ranking...", 140.0f, 4);
        } else if (state == PORT_RK_ERROR) {
            OmRk_Line("Could not load the ranking. Try again later.", 140.0f, 4);
        } else if (sRkMode == 1 && rows == r.around && !r.eligible) {
            char v[200], w2[12];
            Ps_Copy(v, "You are not in the ranking yet: it takes at least", 200);
            Ps_Cat(v, " ", 200);
            Om_Num(w2, r.minMatches > 0 ? r.minMatches : 5, 1, 0);
            Ps_Cat(v, w2, 200);
            Ps_Cat(v, " ", 200);
            Ps_Copy(t, "ranked fights this season. Yours:", 120);
            Ps_Cat(v, t, 200);
            Ps_Cat(v, " ", 200);
            Om_Num(w2, r.mySeason, 1, 0);
            Ps_Cat(v, w2, 200);
            Ps_Cat(v, ".", 200);
            Om_FsBox(v, l + 26.0f, 140.0f, 512.0f - l - 26.0f, 0.55f, 15.0f, 0);
            OmRk_Line("Developer accounts are never in the ranking.", 190.0f, 4);
        } else {
            OmRk_Line("Nobody is in the ranking yet this season.", 140.0f, 4);
        }
        return;
    }
    for (i = 0; i < PORT_RK_PAGE && first + i < n; i++) { /* the bars first, then the texts over them (as the mock) */
        OmRk_RowArt(&rows[first + i], l, 122.0f + (f32)i * 20.5f);
    }
    for (i = 0; i < PORT_RK_PAGE && first + i < n; i++) {
        OmRk_RowText(&rows[first + i], l, 122.0f + (f32)i * 20.5f);
    }
}

static void OmRk_RankingInput(Pad *pad) {
    u32 pr = pad->gamePressed;
    s32 side = Ps_Side();
    PortRanking r;
    char me[24];
    OmRk_MyNick(me);
    Port_Ranking_Get(&r, me);
    if (pr & (PADG_L1 | PADG_R1)) {
        PortLoginStatus st;
        Port_Login_Status(&st);
        if (sRkMode == 0 && st.state != PORT_LOGIN_SIGNED_IN) {
            Snd_PlaySe(1, 7); /* (your top needs your account) */
        } else {
            sRkMode ^= 1;
            sRkFirst = -1;
            if (sRkMode == 0) {
                sRkPage = 0;
            }
            OmRk_Ask();
            Snd_PlaySe(1, 0);
        }
    } else if (side != 0) {
        if (sRkMode == 0 || (r.aState == PORT_RK_READY && r.eligible && r.myPos >= 1 && r.myPos <= 100)) {
            s32 pages = OmRk_TopPages(&r);
            sRkMode = 0;
            sRkPage = (sRkPage + side + pages) % pages;
            OmRk_Ask();
            Snd_PlaySe(1, 0);
        } else if (r.aState == PORT_RK_READY && r.an > PORT_RK_PAGE) {
            sRkFirst = (sRkFirst < 0 ? 0 : sRkFirst) + side * PORT_RK_PAGE;
            sRkFirst = sRkFirst < 0 ? 0 : sRkFirst > r.an - PORT_RK_PAGE ? r.an - PORT_RK_PAGE : sRkFirst;
            Snd_PlaySe(1, 0);
        }
    } else if (pr & PADG_TRIANGLE) {
        sOmPage = OM_RANKED;
        Snd_PlaySe(1, 2);
    }
}

/* ------------------------------------------------------------------------------------------------------- Rules */
/* Page pg's title and text (English; translated whole as drawn). PARTE_menus12.md: what changed from the mock and why. */
/* one paragraph of a page, translated on its own (a translated line is at most 511 bytes: Ps_Copy), after the others */
static void OmRk_Para(char *body, const char *s) {
    char t[512];
    Ps_Copy(t, s, 512);
    if (body[0] != 0) {
        Ps_Cat(body, "|", 1000);
    }
    Ps_Cat(body, t, 1000);
}

/* (part rachajuego13; the owner: the win streak's line in Ranked > Rules) "WIN STREAK: 3 wins in a row x1.05, 4: x1.10, ...,
   10 or more: x1.50." from the table the Hub's welcome brought (the panel's, GET /ingest/mm/config), else the owner's default
   table; turned off in the panel: it says so. Then what multiplies and what sets it back to 0 (TAGTEAM_API.md section 12). */
static const s16 kOmRkStreakFrom[8] = {3, 4, 5, 6, 7, 8, 9, 10};
static const s16 kOmRkStreakMult[8] = {105, 110, 115, 120, 125, 130, 140, 150};
static void OmRk_StreakPage(char *body) {
    PortHubView hv;
    char t[512], u[40], n[12];
    s32 k, nst, on, from[20], mult[20];
    Port_Hub_View(&hv);
    on = hv.wsOn;
    nst = 0;
    if (on >= 0 && hv.wsN > 0) {
        for (k = 0; k < hv.wsN && k < 20; k++) {
            from[k] = hv.wsFrom[k];
            mult[k] = hv.wsMult[k];
        }
        nst = k;
    } else {
        for (k = 0; k < 8; k++) {
            from[k] = kOmRkStreakFrom[k];
            mult[k] = kOmRkStreakMult[k];
        }
        nst = 8;
    }
    if (on == 0) {
        OmRk_Para(body, "Turned off right now: wins in a row do not multiply the points.");
        return;
    }
    OmRk_Para(body, "Winning ranked fights in a row multiplies the points of each win (only ranked points, never Zeni; a defeat never multiplies):");
    t[0] = 0;
    for (k = 0; k < nst; k++) {
        if (k > 0) {
            Ps_Cat(t, ", ", 512);
        }
        Om_Num(n, from[k], 1, 0);
        Ps_Cat(t, n, 512);
        if (k == nst - 1) {
            Ps_Copy(u, "or more", 40);
            Ps_Cat(t, " ", 512);
            Ps_Cat(t, u, 512);
        }
        Ps_Cat(t, ": x", 512);
        Om_Num(n, mult[k] / 100, 1, 0);
        Ps_Cat(t, n, 512);
        Ps_Cat(t, ".", 512);
        Om_Num(n, mult[k] % 100, 2, 0);
        Ps_Cat(t, n, 512);
    }
    Ps_Cat(t, ".", 512);
    Ps_Cat(body, "|", 1000);
    Ps_Cat(body, t, 1000);
    OmRk_Para(body, "A defeat, leaving a fight (also losing the connection on your side), the -40 of the character select and the end of the season set it back to 0. A fight without a result does not change it.");
    OmRk_Para(body, "From x1.05 on it shows with fire: on the search button of Ranked, beside your name in the character select and in your Profile.");
}
static void OmRk_RulesText(s32 pg, char *title, char *body) {
    body[0] = 0;
    switch (pg) {
    case 0:
        Ps_Copy(title, "FORMAT", 60);
        OmRk_Para(body, "Ranked is 2 vs 2, only with a BTLeague account: search alone or with a friend (a group of 2).");
        OmRk_Para(body, "Every fight lasts up to 6 minutes. Time up: the team with more total health wins.");
        OmRk_Para(body, "The game speed is fixed at 114%.");
        OmRk_Para(body, "The rules are the same for everyone and cannot be changed.");
        break;
    case 1:
        Ps_Copy(title, "BATTLE RULES", 60);
        OmRk_Para(body, "NEW MECHANICS: ON (next page).");
        OmRk_Para(body, "REVIVE: ON. L2 + Down + Circle near your knocked-out partner. It costs 4 skill points. Not possible if your partner was disintegrated.");
        OmRk_Para(body, "FUSION: ON. Only the pairs the game fuses (the skill list's Transformation page): hold R3 + the row's direction, your partner answers with the same command. Once per team, 30 seconds, it costs that row's skill points. Then both come back with their full starting health and a debuff until the fight ends.");
        OmRk_Para(body, "FUSION BUFFS: ON. The fused fighter gets rank, armour and fast ki buffs.");
        OmRk_Para(body, "2 VS 1 BUFFS: ON. A fighter left alone gets armour and buffs.");
        break;
    case 2:
        Ps_Copy(title, "WHAT NEW MECHANICS DOES", 60);
        OmRk_Para(body, "- Powers with timing -1 now have timing 0."); /* (the owner, 2026-11-30: the line stays; only "timing" is not explained here) */
        OmRk_Para(body, "- No dodging in a Vanish war or a Dragon Homing without at least 1 ki bar (Counter Z still works).");
        OmRk_Para(body, "- Counter Z works during a Vanish war, its window is twice as long and each one gives you 1 ki bar.");
        OmRk_Para(body, "- No stun when you move up or down with R1 / R2 right after being hit.");
        OmRk_Para(body, "- No endless Giant Throw: if a power or a combo of fewer than 10 hits knocks you down, you can get up with Circle.");
        OmRk_Para(body, "- Balance: fighters of DP 6 or more push armoured characters with plain blows; a fighter with a broken guard and no ki loses no ki to grabs or to blows its armour takes; an uncharged ki blast does not push a giant.");
        OmRk_Para(body, "- All of this applies in every fight with New mechanics ON.");
        break;
    case 3:
        Ps_Copy(title, "SERIES AND LEAVING", 60);
        OmRk_Para(body, "A ranked match is up to 3 fights with the same 4 players (the first one and 2 rematches); each fight gives or takes points on its own. After the third you can only search another match or go back to the online menu. If a player leaves, nobody can ask for a rematch.");
        OmRk_Para(body, "If a player leaves during a fight, the CPU takes his fighter and the fight goes on; if both players of a team leave, that team loses.");
        OmRk_Para(body, "Leaving a fight costs 100 points (Surrender, in the pause menu, is a normal defeat).");
        OmRk_Para(body, "Character select: 45 seconds to choose. Not choosing in time, or going back out of it, costs 40 points and takes you out of the queue.");
        break;
    case 4:
        Ps_Copy(title, "POINTS AND RANKS", 60);
        OmRk_Para(body, "Everyone starts with 1000 points and rank D. Winning gives points and losing takes them, never fewer than 5; beating a stronger team gives more, losing to one takes less.");
        OmRk_Para(body, "Ranks: D, C, B, A, S and Z, by points (you can go down too). Z: only the top 20 of the season, with a minimum of points.");
        OmRk_Para(body, "You appear in the ranking and get a rank after 5 ranked fights in the season. Developer accounts are never in it.");
        OmRk_Para(body, "A season lasts a month. Then everybody starts again with 1000 points and rank D; if you reached Z, you start in C.");
        break;
    case 5: /* (part rachajuego13) */
        Ps_Copy(title, "WIN STREAK", 60);
        OmRk_StreakPage(body);
        break;
    case 6:
        Ps_Copy(title, "FINDING A MATCH", 60);
        OmRk_Para(body, "Choose the connection (Very good: up to 150 ms between every two players; Good: up to 250 ms; Any) and the rank you prefer (Similar, Higher or Any: only a priority). The connection limit never relaxes; the gap of points allowed widens by itself while you wait.");
        OmRk_Para(body, "Accept the match found within 10 seconds. Missing it 3 times in 15 minutes: 5 minutes without ranked.");
        OmRk_Para(body, "In a group, the two friends can be at most 2 ranks apart. You do not meet again the last 2 teams you played, nor your last 2 partners when you search alone. After 5 minutes the game suggests Quick Match (the search goes on).");
        break;
    default:
        Ps_Copy(title, "ZENI AND FAIR PLAY", 60);
        OmRk_Para(body, "Only ranked fights give online Zeni: 100 for a win, 40 for a defeat (none if you leave).");
        OmRk_Para(body, "Bonuses: a perfect win +50; 3 or more Counter Z +10; 5 or more dodges +10; reviving your partner +10; winning with a Random character +10; winning a 2 vs 1 +200. Not reviving a partner you could have revived (you had 4 skill points during the 2 vs 1): -100.");
        OmRk_Para(body, "You can keep up to 50,000 Zeni: what you win above that is lost. Your Zeni stay from season to season.");
        OmRk_Para(body, "Every copy of the game checks the result, and results may be reviewed by hand: abuse can remove points.");
        break;
    }
}

static void OmRk_DrawRules(void) {
    f32 l = 16.0f, sc = 0.55f, st = 15.0f; /* (the friends' window, 480 wide on every screen shape) */
    char title[60], body[1000], t[40], u[12];
    s32 pg = sRkRules < 0 ? 0 : sRkRules >= OM_RK_PAGES ? OM_RK_PAGES - 1 : sRkRules;
    Om_FullPanel(l);
    OmRk_RulesText(pg, title, body);
    Ps_Text(l + 26.0f, 70.0f, title, 0.62f, 300.0f, 2);
    sOmFsDry = 1; /* (the whole page always inside the window: a smaller letter when it does not fit, as the lower box) */
    if ((f32)Om_FsBox(body, l + 26.0f, 0.0f, 512.0f - l - 26.0f, sc, st, 0) * st > 206.0f) {
        sc = 0.5f;
        st = 13.5f;
        if ((f32)Om_FsBox(body, l + 26.0f, 0.0f, 512.0f - l - 26.0f, sc, st, 0) * st > 206.0f) {
            sc = 0.45f;
            st = 12.0f;
        }
    }
    sOmFsDry = 0;
    Om_FsBox(body, l + 26.0f, 94.0f, 512.0f - l - 26.0f, sc, st, 0);
    Ps_Copy(t, "Page", 40);
    Ps_Cat(t, " ", 40);
    Om_Num(u, pg + 1, 1, 0);
    Ps_Cat(t, u, 40);
    Ps_Cat(t, " / ", 40);
    Om_Num(u, OM_RK_PAGES, 1, 0);
    Ps_Cat(t, u, 40);
    Ps_Align(2);
    Ps_Text(512.0f - l - 22.0f, 310.0f, t, 0.5f, 160.0f, 3);
    Ps_Align(0);
}

static void OmRk_RulesInput(Pad *pad) {
    s32 side = Ps_Side();
    if (side != 0) {
        sRkRules = (sRkRules + side + OM_RK_PAGES) % OM_RK_PAGES;
        Snd_PlaySe(1, 0);
    } else if (pad->gamePressed & PADG_TRIANGLE) {
        sOmPage = OM_RANKED;
        Snd_PlaySe(1, 2);
    }
}

/* ------------------------------------------------------------------------------------------------------- Top 10 */
static s32 OmRk_Top10On(void) {
    if (sRkTop10 < 0) {
        sRkTop10 = Port_Ranking_Top10Pref(-1);
    }
    return sRkTop10;
}

/* Circle on the first page (no notice at the bottom left: Circle declines those first) */
static void OmRk_Top10Toggle(void) {
    sRkTop10 = Port_Ranking_Top10Pref(OmRk_Top10On() ? 0 : 1);
    if (sRkTop10) {
        Port_Ranking_Retry(); /* (part rachajuego13) shown again: a page that failed is asked again at once */
    }
    Port_OnlineProfile_TestSay("top 10 shown", sRkTop10);
    Snd_PlaySe(1, sRkTop10 ? 1 : 2);
}

/* The mock's P290_DrawTop10: a window from x 428 to the screen's right edge; wide screens one line a row (place, rank,
   render, nick, points), 4:3 two lines (render; nick, then rank and points); hidden: "{O} Top 10" low at the right. */
static void OmRk_DrawTop10(void) {
    f32 r = 512.0f - Ps_Left() - 4.0f, x0 = 428.0f, y;
    s32 i, one = r - x0 >= 140.0f;
    PortRanking rk;
    char me[24], t[40];
    if (!OmRk_Top10On()) {
        Ps_Copy(t, "{O} Top 10", 40);
        Om_FsLine(r - 8.0f, 316.0f, t, 0.5f, 2, 0);
        return;
    }
    Port_Ranking_Top(0, 300); /* (the first page, kept 5 minutes: not asked again at each visit) */
    if (sRkPage != 0 && sOmPage == OM_HUB) {
        sRkPage = 0;
    }
    OmRk_MyNick(me);
    Port_Ranking_Get(&rk, me);
    Ps_Panel(TBO_KIT_WINDOW, x0, 104.0f, r, 326.0f, 0x80); /* (lower than the mock: the group / Hub line at the right sits over it) */
    Ps_Text(x0 + 11.0f, Ps_TextTop(119.0f, 0.5f), "Top 10", 0.5f, 40.0f, 2);
    Ps_Copy(t, one ? "{O} Hide" : "{O}", 40); /* (4:3: the window is 80 wide: only the button) */
    Om_FsLine(x0 + (one ? 110.0f : 48.0f), 113.0f, t, 0.45f, 0, 0);
    if (rk.state != PORT_RK_READY || rk.n == 0) {
        Ps_Copy(t, rk.state == PORT_RK_ERROR ? "No answer" : rk.state == PORT_RK_READY ? "Nobody yet" : "Loading...", 40);
        Ps_Text(x0 + 11.0f, 140.0f, t, 0.42f, r - x0 - 20.0f, 4);
        return;
    }
    for (i = 0, y = 138.0f; i < rk.n && i < 10; i++, y += 18.6f) {
        const PortRankRow *w = &rk.rows[i];
        s32 rr = OmFr_RankIdx(w->rank);
        OmRk_Bar(x0 + 7.0f, r - 7.0f, y, 8.5f, w->pos, w->me);
        if (one) {
            if (rr >= 0) {
                Ps_Rank(rr, x0 + 32.0f, y, 14.0f, 0x80);
            }
            OmFr_DrawPortrait(w->fav, x0 + 41.0f, y - 6.5f, x0 + 41.0f + 13.0f * 0.857f, y + 6.5f);
        } else {
            OmFr_DrawPortrait(w->fav, x0 + 20.0f, y - 8.0f, x0 + 20.0f + 16.0f * 0.857f, y + 8.0f);
        }
    }
    for (i = 0, y = 138.0f; i < rk.n && i < 10; i++, y += 18.6f) {
        const PortRankRow *w = &rk.rows[i];
        s32 medal = OmRk_Medal(w->pos), rr = OmFr_RankIdx(w->rank);
        Om_Num(t, w->pos, 1, 0);
        Ps_Align(1);
        Ps_Text(x0 + 15.0f, Ps_TextTop(y, medal ? 0.5f : 0.45f), t, medal ? 0.5f : 0.45f, 20.0f, medal);
        Ps_Align(0);
        Ps_CopyRaw(t, w->nick[0] != 0 ? w->nick : "-", 24);
        if (one) {
            Ps_Text(x0 + 55.0f, Ps_TextTop(y, 0.45f), t, 0.45f, r - x0 - 105.0f, 0);
            Om_Num(t, w->points, 1, 1);
            Ps_Align(2);
            Ps_Text(r - 14.0f, Ps_TextTop(y, 0.45f), t, 0.45f, 44.0f, w->me ? 0 : medal ? medal : 3);
            Ps_Align(0);
        } else { /* two lines: the nick, then the rank letter and the points */
            Ps_Text(x0 + 36.0f, Ps_TextTop(y - 4.0f, 0.36f), t, 0.36f, r - x0 - 44.0f, 0);
            if (rr >= 0) {
                Ps_Rank(rr, x0 + 40.0f, y + 4.5f, 8.0f, 0x80);
            }
            Om_Num(t, w->points, 1, 1);
            Ps_Text(x0 + 46.0f, Ps_TextTop(y + 4.5f, 0.34f), t, 0.34f, r - x0 - 54.0f, w->me ? 0 : medal ? medal : 3);
        }
    }
}

static void OmRk_Help(char *out) {
    if (sOmPage == OM_RULES) {
        Ps_CopyRaw(out, "The rules of ranked, the same for everybody. {LR} pages. {T} back.", 400);
    } else {
        Ps_CopyRaw(out, sRkMode == 0 ? "The top 100 of this season. {LR} pages. {L1} {R1} your top (10 above and 10 below you). Your row is the yellow one. {T} back."
                                     : "Your top: 10 above and 10 below you (in the top 100: its page). {LR} more rows. {L1} {R1} the top 100. {T} back.", 400);
    }
}
#endif
