/*
 * PC only (part tv15): Dragon Online's TV of replays. This file is PART OF src/menu/online_menu.c (OM_TV_INSIDE: included
 * after online_rank.c, whose pieces it shares). Compiled alone it is empty.
 *
 *  - The icon (the owner's TV, TV_UI_RECON.md section 6) with the R1 button's icon at the top, in the Zeni's row, only with
 *    an account (TV_ESPECIFICACION.md: "La TV es un icono ... que se abre con R1"); R1 on the first page opens the TV's page.
 *  - The page (the mock maqueta_panel_tv_16x9.png): the window of the tables, 6 rows: the place, team A's two faces and nicks
 *    with their rank letter (the one they had BEFORE the fight), VS, team B, the analysis as 1 to 5 stars with its 0..100
 *    next to them (no bar: the owner's choice), how long ago, the fight's number and its length (and the load's wait when it
 *    is long); its states (loading, the service waking up, failed, off, empty) and "N fights of another version are not
 *    shown". Up / Down choose, Cross watches, Triangle / R1 back.
 *  - Watching (gs/net_tv.c): the play's steps on the page (the file's download with a bar, the players' skins), then the
 *    spectator's session of 4 from the file (gs/net.c Port_NetTvSessionAsk), and back here.
 * The game's code: no table of pointers to strings, no printf of a string; English lines translated whole (Ps_Text / Ps_Copy).
 */
#ifdef OM_TV_INSIDE
#include "../../port/src/gs/net_tv.h"

extern int Port_NetTvSessionAsk(void); /* gs/net.c */

static s32 sTvCur PORT_HOST;
static s32 sTvPlaying PORT_HOST;   /* 1: a play was asked from this page (its steps shown) */
static s32 sTvNote PORT_HOST;      /* 0 none; 1 the replay could not be shown; 2 another version; 3 gone; 4 failed */
static s32 sTvNoteT PORT_HOST;
static s32 sTvStartIn PORT_HOST;   /* (the owner's report, 2026-12-04: two banners) frames left before the replay's session is asked:
                                      the page's own box is no longer drawn, so the picture the session keeps showing under its
                                      own banner is the clean page */
static s32 sTvSwallow PORT_HOST;   /* (the owner's report, 2026-12-04: "doble triangulo") back from a replay: the page takes no
                                      button until all are released (the Triangle that ended the replay is still held here) */

static void OmTv_Enter(void) {
    sOmPage = OM_TV;
    sTvCur = 0;
    sTvPlaying = 0;
    sTvNote = 0;
    NetTv_ListAsk(0);
    Snd_PlaySe(1, 1);
    printf("bt3: online menu: R1: the TV%c", 10);
}

/* The top row: [R1] and the TV's icon, left of the Zeni (TV_UI_RECON.md section 1: x 336-392, y 8-38). Only with an account. */
static void OmTv_DrawIcon(void) {
    Om_FsLine(346.0f, 15.0f, "{R1}", 0.55f, 1, 0);
    Ps_Icon(TBO_TV, 372.0f, 22.0f, 38.0f, 0x80);
}

/* "2 days ago" and the like (English, translated whole) */
static void OmTv_Ago(char *out, s32 sec) {
    char n[12], u[40];
    s32 v, i, o = 0;
    if (sec < 3600) {
        v = sec / 60 < 1 ? 1 : sec / 60;
        Ps_Copy(u, v == 1 ? "1 minute ago" : "# minutes ago", 40);
    } else if (sec < 86400) {
        v = sec / 3600;
        Ps_Copy(u, v == 1 ? "1 hour ago" : "# hours ago", 40);
    } else {
        v = sec / 86400;
        Ps_Copy(u, v == 1 ? "1 day ago" : "# days ago", 40);
    }
    Om_Num(n, v, 1, 0);
    for (i = 0; u[i] != 0 && o < 58; i++) { /* '#' = the number, where the translation puts it */
        if (u[i] == '#') {
            s32 k;
            for (k = 0; n[k] != 0 && o < 58; k++) {
                out[o++] = n[k];
            }
        } else {
            out[o++] = u[i];
        }
    }
    out[o] = 0;
}

static void OmTv_Clock(char *out, s32 sec) {
    char t[12];
    out[0] = 0;
    Om_Num(t, sec / 60, 1, 0);
    Ps_Cat(out, t, 20);
    Ps_Cat(out, ":", 20);
    Om_Num(t, sec % 60, 2, 0);
    Ps_Cat(out, t, 20);
}

/* one team's two faces and nicks (with the rank letter), from x */
static void OmTv_Team(const NetTvRow *w, s32 team, f32 x, f32 y) {
    s32 k, n = 0;
    for (k = 0; k < 4; k++) {
        char t[24];
        s32 r;
        f32 ly;
        if (w->team[k] != team || n >= 2) {
            continue;
        }
        OmFr_DrawPortrait(w->chara[k], x + (n ? 14.0f : 0.0f), y - 6.5f, x + (n ? 14.0f : 0.0f) + 13.0f * 0.857f, y + 6.5f);
        ly = n == 0 ? y - 6.5f : y + 6.5f;
        r = OmFr_RankIdx(w->rank[k]);
        if (r >= 0) {
            Ps_Rank(r, x + 34.0f, ly, 10.0f, 0x80);
        }
        Ps_CopyRaw(t, w->nick[k][0] != 0 ? w->nick[k] : "-", 24); /* (a nick: never translated) */
        Ps_Text(x + 41.0f, Ps_TextTop(ly, 0.4f), t, 0.4f, 62.0f, 0);
        n++;
    }
}

static void OmTv_Stars(s32 stars, f32 x, f32 y) {
    s32 k;
    f32 cx = x;
    for (k = 0; k < 5; k++, cx += 10.5f) { /* (no int -> float in the game's code: its compiler calls a helper the port lacks) */
        if (k < stars) {
            Ps_Icon(TBO_STAR, cx, y, 11.0f, 0x80);
        } else {
            f32 h = 11.0f, w = h * 0.857f; /* (the star is square: 128 x 128) */
            Ps_Sprite(TBO_STAR, cx - w * 0.5f, y - h * 0.5f, cx + w * 0.5f, y + h * 0.5f, 0.0f, 0.0f, 1.0f, 1.0f, 0x303848, 0x60);
        }
    }
}

static void OmTv_Row(const NetTvRow *w, s32 i, f32 y, s32 sel, s32 now) {
    char t[80], u[40];
    f32 l = 48.0f, r = 464.0f;
    Om_Pill(l + 6.0f, r - 6.0f, y, 15.5f, sel, sel ? 0x80 : 0x70);
    Om_Num(t, i + 1, 1, 0);
    Ps_Align(1);
    Ps_Text(l + 17.0f, Ps_TextTop(y, 0.62f), t, 0.62f, 30.0f, sel ? 0 : 1);
    Ps_Align(0);
    OmTv_Team(w, 0, l + 27.0f, y);
    Ps_Align(1);
    Ps_CopyRaw(t, "VS", 8);
    Ps_Text(l + 146.0f, Ps_TextTop(y, 0.62f), t, 0.62f, 30.0f, 1);
    Ps_Align(0);
    OmTv_Team(w, 1, l + 160.0f, y);
    OmTv_Stars(w->stars, l + 283.0f, y - 5.5f);
    Om_Num(t, w->score, 1, 0);
    Ps_Align(1);
    Ps_Text(l + 305.0f, Ps_TextTop(y + 7.0f, 0.42f), t, 0.42f, 40.0f, sel ? 0 : 1);
    Ps_Align(2);
    OmTv_Ago(t, (s32)(now - w->playedAt > 0 ? now - w->playedAt : 0));
    Ps_Text(r - 12.0f, Ps_TextTop(y - 6.5f, 0.38f), t, 0.38f, 90.0f, sel ? 0 : 3);
    Ps_Copy(t, "fight", 80);
    Ps_Cat(t, " ", 80);
    Om_Num(u, w->fight, 1, 0);
    Ps_Cat(t, u, 80);
    Ps_Cat(t, " - ", 80);
    OmTv_Clock(u, w->durationSec);
    Ps_Cat(t, u, 80);
    if (w->startFrame > 1800) { /* (the load runs the session up to the fight without picture; measured with the window, the
                                    lists not walked, 2026-12-04: ~3 s up to the first fight, then ~880 blanks a second.
                                    (part tv15b) the picture now begins at the fight's opening, ~1400 blanks before its start
                                    (the list has only the start): ~2 s up to the first fight's opening, then the same pace) */
        s32 s = 2 + (w->startFrame > 8200u ? (s32)((w->startFrame - 8200u) / 880u) : 0);
        Ps_Cat(t, " - ~", 80);
        if (s >= 60) {
            Om_Num(u, (s + 30) / 60, 1, 0);
            Ps_Cat(t, u, 80);
            Ps_Cat(t, " min", 80);
        } else {
            Om_Num(u, s, 1, 0);
            Ps_Cat(t, u, 80);
            Ps_Cat(t, " s", 80);
        }
    }
    Ps_Text(r - 12.0f, Ps_TextTop(y + 7.0f, 0.38f), t, 0.38f, 110.0f, sel ? 0 : 3);
    Ps_Align(0);
}

/* the play's steps, in the middle of the window */
static void OmTv_DrawPlay(const NetTvPlay *p) {
    char t[120];
    f32 x0 = 140.0f, x1 = 372.0f, y = 196.0f, f;
    Ps_Rect(Ps_X(60.0f), 150.0f, Ps_X(452.0f), 250.0f, Ps_Rgba(0, 0, 0, 0x60), Ps_Rgba(0, 0, 0, 0x60));
    Ps_Align(1);
    if (p->state == NETTV_PLAY_SKINS) {
        Ps_Copy(t, "Loading the players' skins...", 120);
    } else if (p->state == NETTV_PLAY_READY || p->state == NETTV_PLAY_CHECKING) {
        Ps_Copy(t, "Starting the replay...", 120);
    } else if (p->waking > 0) {
        Ps_Copy(t, "The online service is waking up (this can take up to a minute)...", 120);
    } else {
        Ps_Copy(t, "Downloading the replay...", 120);
    }
    Ps_Text(256.0f, 168.0f, t, 0.62f, 380.0f, 0);
    Ps_Align(0);
    f = p->state == NETTV_PLAY_ASKING ? 0.05f : (f32)(s32)p->percent * 0.01f;
    f = f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
    Ps_Rect(Ps_X(x0 - 2.0f), y - 8.0f, Ps_X(x1 + 2.0f), y + 8.0f, Ps_Rgba(0x08, 0x0C, 0x20, 0x80), Ps_Rgba(0x08, 0x0C, 0x20, 0x80));
    Ps_Rect(Ps_X(x0), y - 6.0f, Ps_X(x1), y + 6.0f, Ps_Rgba(0x14, 0x1E, 0x46, 0x80), Ps_Rgba(0x14, 0x1E, 0x46, 0x80));
    if (f > 0.0f) {
        Ps_Rect(Ps_X(x0), y - 6.0f, Ps_X(x0 + (x1 - x0) * f), y + 6.0f, Ps_Rgba(0xFF, 0xD2, 0x5A, 0x80), Ps_Rgba(0xFF, 0x96, 0x1E, 0x80));
    }
    Om_FsLine(256.0f, 222.0f, "{T}", 0.55f, 1, 0);
}

static void OmTv_Draw(void) {
    NetTvList v;
    NetTvPlay p;
    char t[200], u[20];
    s32 i;
    NetTv_List(&v);
    NetTv_PlayGet(&p);
    Om_FullPanel(40.0f);
    Ps_Icon(TBO_TV, 70.0f, 78.0f, 24.0f, 0x80);
    Ps_Text(86.0f, Ps_TextTop(78.0f, 0.68f), "TV: the best fights of the week", 0.68f, 300.0f, 0);
    if (v.state == NETTV_READY && v.enabled) {
        Om_Num(t, v.n, 1, 0);
        Ps_Cat(t, " / 6", 40);
        Ps_Align(2);
        Ps_Text(452.0f, Ps_TextTop(78.0f, 0.62f), t, 0.62f, 60.0f, 0);
        Ps_Align(0);
    }
    if (v.state != NETTV_READY || !v.enabled || v.n == 0) {
        if (v.state == NETTV_LOADING || v.state == NETTV_NONE) {
            OmRk_Line(v.waking > 0 ? "The online service is waking up (this can take up to a minute)..." : "Loading the TV...", 140.0f, 4);
        } else if (v.state == NETTV_ERROR) {
            OmRk_Line("Could not load the TV. Try again later.", 140.0f, 4);
        } else if (!v.enabled) {
            OmRk_Line("The TV is turned off right now.", 140.0f, 4);
        } else {
            Ps_Align(1);
            Ps_Text(256.0f, 150.0f, "There are no fights on the TV yet.", 0.62f, 380.0f, 0);
            Ps_Align(0);
            OmRk_Line("Ranked fights with an S or Z player and a good analysis show up here.", 180.0f, 4);
        }
    } else {
        f32 ry = 108.0f;
        for (i = 0; i < v.n; i++, ry += 35.0f) {
            OmTv_Row(&v.rows[i], i, ry, i == sTvCur, v.serverNow);
        }
    }
    if (v.state == NETTV_READY && v.hidden > 0) {
        Om_Num(u, v.hidden, 1, 0);
        Ps_Copy(t, v.hidden == 1 ? "1 fight of another version of the game is not shown: update the game to see it."
                                 : "fights of another version of the game are not shown: update the game to see them.", 200);
        if (v.hidden != 1) {
            char w[220];
            Ps_CopyRaw(w, u, 220);
            Ps_Cat(w, " ", 220);
            Ps_Cat(w, t, 220);
            Ps_CopyRaw(t, w, 200);
        }
        Om_FsBox(t, 60.0f, 304.0f, 452.0f, 0.45f, 12.0f, 0); /* (a long line: the font's, wrapped; Ps_Text takes short ones) */
    }
    if (sTvPlaying && sTvStartIn == 0 && p.state != NETTV_PLAY_NONE && p.state != NETTV_PLAY_FAILED) {
        OmTv_DrawPlay(&p);
    } else if (sTvNote != 0 && sTvNoteT > 0) {
        const char *s = sTvNote == 2 ? "This replay is of another version of the game." : sTvNote == 3 ? "That fight is no longer on the TV."
                      : sTvNote == 1 ? "The replay could not be shown." : "The replay could not be loaded. Try again later.";
        sTvNoteT--;
        Ps_Rect(Ps_X(60.0f), 170.0f, Ps_X(452.0f), 214.0f, Ps_Rgba(0, 0, 0, 0x68), Ps_Rgba(0, 0, 0, 0x68));
        Ps_Align(1);
        Ps_Text(256.0f, Ps_TextTop(192.0f, 0.62f), (char *)s, 0.62f, 380.0f, 5);
        Ps_Align(0);
    }
}

static void OmTv_Note(s32 k) {
    sTvNote = k;
    sTvNoteT = 240;
}

/* every frame on the TV's page (before its input): the play's steps; a finished replay's end */
static void OmTv_Frame(void) {
    NetTvPlay p;
    if (NetTv_PlayDone()) {
        s32 e = NetTv_PlayLastEnd();
        sTvPlaying = 0;
        sTvStartIn = 0;
        sTvSwallow = 1;
        NetTv_PlayCancel();
        printf("bt3: online menu: the TV's replay ended (%d)%c", (int)e, 10);
        if (e == 6 || e == 7 || e == 8) { /* (gs/net.c SPEC4_END_NOTSAME / LOST / APART) */
            OmTv_Note(1);
        }
    }
    if (!sTvPlaying) {
        return;
    }
    NetTv_PlayGet(&p);
    if (p.state == NETTV_PLAY_FAILED) {
        char c[8];
        sTvPlaying = 0;
        Ps_CopyRaw(c, p.why, 8);
        OmTv_Note(c[0] == 'o' ? 2 : c[0] == 'n' && c[1] == 'o' && c[2] == 't' ? 3 : 4);
        Snd_PlaySe(1, 7);
    } else if (p.state == NETTV_PLAY_READY) {
        if (sTvStartIn == 0) { /* (two frames drawn without the box first: the session keeps the last picture) */
            sTvStartIn = 3;
        }
        if (--sTvStartIn > 0) {
            return;
        }
        sTvPlaying = 0;
        NetTv_PlayCancel(); /* (its file stays with the TV's session: gs/net_tv.c keeps the decoded replay) */
        if (!Port_NetTvSessionAsk()) {
            OmTv_Note(4);
        }
    }
}

static void OmTv_Input(Pad *pad) {
    NetTvList v;
    u32 pr = pad->gamePressed;
    NetTv_List(&v);
    if (sTvSwallow) {
        if ((pad->gameHeld & (PADG_TRIANGLE | PADG_CROSS | PADG_R1 | PADG_START | PADG_CIRCLE)) == 0) {
            sTvSwallow = 0;
            printf("bt3: online menu: the TV: buttons released after the replay%c", 10);
        } else if (pr & PADG_TRIANGLE) {
            printf("bt3: online menu: the TV: the replay's Triangle still held: not taken%c", 10);
        }
        return;
    }
    if (sTvPlaying) {
        if (pr & PADG_TRIANGLE) { /* the play given up */
            sTvPlaying = 0;
            NetTv_PlayCancel();
            Snd_PlaySe(1, 2);
        }
        return;
    }
    if (pr & (PADG_TRIANGLE | PADG_R1)) {
        sOmPage = OM_HUB;
        Snd_PlaySe(1, 2);
        return;
    }
    if (v.state != NETTV_READY || v.n == 0) {
        if (pr & PADG_CROSS) {
            NetTv_ListAsk(1);
            Snd_PlaySe(1, 0);
        }
        return;
    }
    if (sTvCur >= v.n) {
        sTvCur = v.n - 1;
    }
    Ps_Move(&sTvCur, v.n);
    if (pr & PADG_CROSS) {
        if (NetTv_PlayStart(v.rows[sTvCur].id)) {
            sTvPlaying = 1;
            sTvNote = 0;
            Snd_PlaySe(1, 1);
            printf("bt3: online menu: the TV: watching row %d%c", (int)sTvCur + 1, 10);
        }
    }
}

static void OmTv_Help(char *out) {
    Ps_Copy(out, "The best Ranked fights of the last 7 days. {UD} choose. {X} watch. {T} back. While watching: {L1} {R1} the fighter followed, {ST} pause.", 300);
}

#endif
