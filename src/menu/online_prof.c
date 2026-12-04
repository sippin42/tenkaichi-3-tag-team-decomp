/*
 * PC only (part menus12): Dragon Online's Profile with an account, editable. This file is PART OF src/menu/online_menu.c
 * (OM_PF_INSIDE: included after online_rank.c, whose renders and rank letters it shares). Compiled alone it is empty.
 *
 * The approved mock (p290m P257_DrawProfile, parts 271m-293m) and ONLINE_DECISIONS (PROFILE; 21 nick; 22 favourite):
 *  - a window at the left: the favourite's render (square, its face; none = the "random" render), the nick, the rank
 *    letter, points and the season's place; ranked fights, wins (%), perfects, revives, 2 vs 1 wins, friends N / 10; the
 *    last ranked fights (result, points, partner, rivals);
 *  - rows: Favourite < character > (or none), Costume < n > (Square: its battle-damaged version), Favourite map < map >
 *    (or none), Change nick (the keyboard: 3 to 16, letters, numbers, _ and -; the server checks it is free and allowed;
 *    it can be changed any time), Save profile (Saved / * Not saved), Sign out;
 *  - the model at the right is the favourite in that costume over the favourite map (the drafts while editing); no
 *    favourite = no model (the owner). The favourite counts ONLY online (the owner);
 *  - leaving with changes not saved asks: save, discard or keep editing (as Customize).
 * Data: gs/online_profile.c (GET /tagteam/me/profile, PATCH /tagteam/me/profile on Save; nothing on a timer).
 * Without an account Profile is the sign-in page (online_menu.c Om_DrawProfile).
 */
#ifdef OM_PF_INSIDE

static s32 sPfCur PORT_HOST;           /* the row */
static s32 sPfOpen PORT_HOST;          /* the drafts were taken from the profile this visit */
static s32 sPfFav PORT_HOST = -1, sPfCos PORT_HOST, sPfDmg PORT_HOST, sPfMap PORT_HOST = -1;
static char sPfNick[20] PORT_HOST;     /* a new nick typed ("" none) */
static s32 sPfPop PORT_HOST;           /* 1: "Save the changes?" */
static s32 sPfSaid PORT_HOST;          /* the last Save's state shown (PORT_PSAVE_*) */
static s32 sPfLeaveAfter PORT_HOST;    /* a Save from the leave window: leave once it is saved */
static char sPfCode[32] PORT_HOST;
static s32 sPfPre PORT_HOST = -1;      /* (part mapafav14) preselect the favourite map in the map vote: 1 / 0; -1 not read yet */
#define OM_PF_ROWS 6

/* (part mapafav14; the owner, 2026-12-04: "si se presiona cuadrado, te debería alternar entre preseleccionar y no ... no hace
   falta que se guarde en la base, simplemente que se guarde en los datos locales del juego") Whether this PC's player wants
   his favourite map preselected in the map vote: the setting "fav_map_pre" (bt3_settings.txt), 1 (on) when never chosen. */
extern int Port_Setting(const char *name, int def);        /* port/src/plat_settings.c */
extern void Port_SettingSave(const char *name, int value);
extern void Port_SettingsWrite(void);
static s32 OmPf_PreMap(void) {
    if (sPfPre < 0) {
        sPfPre = Port_Setting("fav_map_pre", 1) != 0 ? 1 : 0;
    }
    return sPfPre;
}

/* How many costumes the character has on the disc (1 to 4: port_shop.c Psh_Costumes) */
static s32 OmPf_Costumes(s32 chara) {
    s32 l, n = 1;
    if (chara < 0) {
        return 1;
    }
    for (l = 1; l < 4; l++) {
        if (Port_GameFileSize(chara * 10 + l + 0x590) >= 0x800) {
            n = l + 1;
        }
    }
    return n;
}

static s32 OmPf_CharaOk(s32 c) {
    char t[48];
    PortShop_CharaName(c, t, 48);
    return t[0] != 0;
}

static s32 OmPf_Pending(const PortOnlineProfile *pr) {
    return sPfFav != pr->favChara || (sPfFav >= 0 && (sPfCos != pr->favCostume || sPfDmg != pr->favDamaged)) || sPfMap != pr->favMap ||
           (sPfNick[0] != 0 && strcmp(sPfNick, pr->nick) != 0);
}

/* the drafts from what the server has (on entering, and after Discard) */
static void OmPf_Reset(const PortOnlineProfile *pr) {
    sPfFav = pr->favChara;
    sPfCos = pr->favChara >= 0 ? pr->favCostume : 0;
    sPfDmg = pr->favChara >= 0 ? pr->favDamaged : 0;
    sPfMap = pr->favMap;
    sPfNick[0] = 0;
}

static void OmPf_Enter(void) {
    sOmPage = OM_PROFILE;
    sPfCur = 0;
    sPfOpen = 0;
    sPfPop = 0;
    sPfLeaveAfter = 0;
    Port_OnlineProfile_AskStats();
}

/* the model's character and look while on Profile (the drafts): 0 = none */
static s32 OmPf_Model(s32 *chara, s32 *look, s32 *map) {
    if (sOmPage != OM_PROFILE || !sPfOpen) {
        return 0;
    }
    *chara = sPfFav;
    *look = sPfFav >= 0 ? (sPfDmg ? 4 : 0) + (sPfCos & 3) : 0;
    *map = sPfMap;
    return 1;
}

static void OmPf_Save(const PortOnlineProfile *pr) {
    if (Port_OnlineProfile_Save(sPfFav, sPfCos, sPfDmg, sPfMap, sPfNick[0] != 0 && strcmp(sPfNick, pr->nick) != 0 ? sPfNick : "")) { /* ("" = the nick kept; never NULL in the game code) */
        Snd_PlaySe(1, 1);
    } else {
        Snd_PlaySe(1, 7);
    }
}

static void OmPf_KeysDone(void) {
    Ps_CopyRaw(sPfNick, sOmKeyBuf, 20);
    sOmPage = OM_PROFILE;
    sPfCur = 3;
    Port_OnlineProfile_TestSay("profile: a new nick typed, length", sOmKeyLen);
    Snd_PlaySe(1, 1);
}

/* the server's refusal of a Save, in plain words */
static void OmPf_SaveText(s32 st, const char *code, char *out, s32 max) {
    out[0] = 0;
    if (st == PORT_PSAVE_BUSY) {
        Ps_Copy(out, "Saving...", max);
    } else if (st == PORT_PSAVE_DONE) {
        Ps_Copy(out, "Your profile was saved.", max);
    } else if (st == PORT_PSAVE_FAILED) {
        Ps_Copy(out, strcmp(code, "nick_taken") == 0 ? "That nick is taken: choose another one."
                     : strcmp(code, "nick_not_allowed") == 0 ? "That nick is not allowed: choose another one."
                     : strcmp(code, "nick_format") == 0 ? "A nick has 3 to 16 letters, numbers, _ or -."
                     : strcmp(code, "rate_limited") == 0 ? "Too many changes: wait a moment and try again."
                     : strcmp(code, "session") == 0 ? "Your session is not valid any more. Sign in again."
                     : strcmp(code, "network") == 0 ? "Could not reach the online service. Try again."
                                                     : "The online service could not save it. Try again.",
                max);
    }
}

static void OmPf_Draw(const PortLoginStatus *st, const PortOnlineProfile *pr) {
    f32 p = Ps_Left() * 0.25f + 8.0f, x0 = p, x1 = 300.0f, y;
    char t[200], u[60], code[32];
    PortProfileStats s;
    PortFriends fr;
    s32 i, r, save;
    (void)st;
    if (!sPfOpen && pr->state == PORT_OPROF_READY) {
        OmPf_Reset(pr);
        sPfOpen = 1;
    }
    Port_OnlineProfile_Stats(&s);
    Port_Friends_Get(&fr);
    save = Port_OnlineProfile_SaveState(code, 32);
    Ps_Panel(TBO_KIT_WINDOW, p, 60.0f, x1, 332.0f, 0x80);
    /* the head: the favourite's face, the nick, the rank letter, points, the season's place */
    OmFr_DrawPortrait(sPfOpen ? sPfFav : pr->favChara, x0 + 12.0f, 70.0f, x0 + 12.0f + 44.0f * 0.857f, 114.0f);
    Ps_CopyRaw(t, sPfNick[0] != 0 ? sPfNick : pr->nick[0] != 0 ? pr->nick : st->nick, 40);
    Om_Row(x0 + 60.0f, 82.0f, t, 0.8f, 200.0f, sPfNick[0] != 0 && strcmp(sPfNick, pr->nick) != 0 ? 1 : 0);
    r = OmFr_RankIdx(pr->rank);
    if (r >= 0) {
        Ps_Rank(r, x0 + 70.0f, 103.0f, 18.0f, 0x80);
    }
    Om_Num(t, pr->points, 1, 1);
    Ps_Copy(u, "pts", 60);
    Ps_Cat(t, " ", 200);
    Ps_Cat(t, u, 200);
    if (s.state == PORT_PSTAT_READY && s.position > 0) {
        Ps_Cat(t, "   #", 200);
        Om_Num(u, s.position, 1, 1);
        Ps_Cat(t, u, 200);
        Ps_Copy(u, "of the season", 60);
        Ps_Cat(t, " ", 200);
        Ps_Cat(t, u, 200);
    } else if (s.state == PORT_PSTAT_READY) {
        Ps_Copy(u, "not in the ranking yet", 60);
        Ps_Cat(t, "   ", 200);
        Ps_Cat(t, u, 200);
    }
    Ps_Text(x0 + (r >= 0 ? 84.0f : 62.0f), Ps_TextTop(103.0f, 0.5f), t, 0.5f, 210.0f, 3);
    OmRf_ProfileLine(st, x1 - 14.0f, 70.0f); /* (part sorteo15) the weekly draw's number, top right */
    /* the numbers (ranked) */
    if (s.state == PORT_PSTAT_READY) {
        static const char kLab[6][16] = { "Ranked fights", "Wins", "Perfects", "Revives", "2 vs 1 wins", "Friends" };
        for (i = 0; i < 6; i++) {
            f32 lx = x0 + 14.0f + ((i & 1) ? 130.0f : 0.0f), ly = i < 2 ? 124.0f : i < 4 ? 139.0f : 154.0f; /* (no int to float in this loop: it became __floatundisf, a stub) */
            s32 v = i == 0 ? s.played : i == 1 ? s.wins : i == 2 ? s.perfects : i == 3 ? s.revives : i == 4 ? s.wins1v2 : fr.nFriends;
            Ps_CopyRaw(u, kLab[i], 16);
            Ps_Text(lx, ly, u, 0.46f, 90.0f, 4);
            Om_Num(t, v, 1, 1);
            if (i == 1 && s.played > 0) {
                Ps_Cat(t, " (", 200);
                Om_Num(u, s.wins * 100 / s.played, 1, 0);
                Ps_Cat(t, u, 200);
                Ps_Cat(t, "%)", 200);
            } else if (i == 5) {
                Ps_Cat(t, " / ", 200);
                Om_Num(u, fr.maxFriends > 0 ? fr.maxFriends : 10, 1, 0);
                Ps_Cat(t, u, 200);
            }
            Ps_Text(lx + 82.0f, ly, t, 0.46f, 60.0f, 0);
        }
        Ps_Text(x0 + 14.0f, 170.0f, "Last ranked fights", 0.5f, 200.0f, 2);
        if (s.streakMult > 100) { /* (part rachajuego13; the owner: the win streak in the game's Profile too) in fire, from x1.05 on */
            Ps_Copy(t, "Win streak:", 200);
            Ps_Cat(t, " ", 200);
            Om_Num(u, s.streak, 1, 0);
            Ps_Cat(t, u, 200);
            Ps_Cat(t, "  x", 200);
            Om_Num(u, s.streakMult / 100, 1, 0);
            Ps_Cat(t, u, 200);
            Ps_Cat(t, ".", 200);
            Om_Num(u, s.streakMult % 100, 2, 0);
            Ps_Cat(t, u, 200);
            Ps_Align(2);
            Ps_Text(x1 - 14.0f, 169.0f, t, 0.5f, 120.0f, 6);
            Ps_Align(0);
        }
        if (s.nRecent == 0) {
            Ps_Text(x0 + 14.0f, 186.0f, "None yet.", 0.44f, 200.0f, 4);
        }
        for (i = 0; i < s.nRecent; i++) {
            const PortProfileFight *f = &s.recent[i];
            y = i == 0 ? 186.0f : i == 1 ? 199.0f : 212.0f;
            Ps_Copy(t, f->result == 1 ? "WIN" : f->result == 0 ? "LOSS" : "NO RESULT", 200);
            if (f->result >= 0) {
                Ps_Cat(t, "  ", 200);
                Ps_Cat(t, f->delta >= 0 ? "+" : "-", 200);
                Om_Num(u, f->delta >= 0 ? f->delta : -f->delta, 1, 0);
                Ps_Cat(t, u, 200);
            }
            Ps_Text(x0 + 14.0f, y, t, 0.42f, 76.0f, f->result == 1 ? 5 : f->result == 0 ? 7 : 4);
            Ps_Copy(t, "with", 200);
            Ps_Cat(t, " ", 200);
            Ps_Cat(t, f->mate, 200);
            Ps_Copy(u, "vs", 60);
            Ps_Cat(t, " ", 200);
            Ps_Cat(t, u, 200);
            Ps_Cat(t, " ", 200);
            Ps_Cat(t, f->rival1, 200);
            Ps_Cat(t, " & ", 200);
            Ps_Cat(t, f->rival2, 200);
            Ps_Text(x0 + 82.0f, y, t, 0.4f, x1 - x0 - 92.0f, 4);
        }
    } else {
        Ps_Text(x0 + 14.0f, 130.0f, s.state == PORT_PSTAT_ERROR ? "Could not load your numbers. Try again later." : "Loading your numbers...", 0.48f, 270.0f, 4);
    }
    /* the rows */
    for (i = 0; i < OM_PF_ROWS; i++) {
        y = 238.0f + (f32)i * 16.5f;
        Om_Pill(x0 + 6.0f, x1 - 6.0f, y, 8.5f, i == sPfCur, 0x80);
        if (i == sPfCur) {
            Om_Bug(x0 + 4.0f, y - 13.0f, x0 + 30.0f, y + 13.0f);
        }
    }
    for (i = 0; i < OM_PF_ROWS; i++) {
        s32 on = i == sPfCur;
        y = 238.0f + (f32)i * 16.5f;
        Ps_CopyRaw(u, i == 0 ? "Favourite" : i == 1 ? "Costume" : i == 2 ? "Favourite map" : i == 3 ? "Change nick" : i == 4 ? "Save profile" : "Sign out", 60);
        Ps_Text(x0 + 34.0f, Ps_TextTop(y, 0.55f), u, 0.55f, 120.0f, on ? 1 : 0);
        t[0] = 0;
        if (i == 0) {
            if (sPfFav >= 0) {
                PortShop_CharaName(sPfFav, u, 60);
                Ps_CopyRaw(t, "< ", 200);
                Ps_Cat(t, u, 200);
                Ps_Cat(t, " >", 200);
            } else {
                Ps_Copy(u, "None", 60);
                OmMm_Arrows(t, u);
            }
        } else if (i == 1) {
            if (sPfFav >= 0) {
                Om_Num(u, sPfCos + 1, 1, 0);
                if (sPfDmg) {
                    char d[40];
                    Ps_Copy(d, "damaged", 40);
                    Ps_Cat(u, " (", 60);
                    Ps_Cat(u, d, 60);
                    Ps_Cat(u, ")", 60);
                }
                Ps_CopyRaw(t, "< ", 200);
                Ps_Cat(t, u, 200);
                Ps_Cat(t, " >", 200);
            } else {
                Ps_CopyRaw(t, "-", 200);
            }
        } else if (i == 2) {
            if (sPfMap >= 0) {
                char d[40];
                Port_OnlineProfile_MapName(sPfMap, u, 60);
                Ps_CopyRaw(t, "< ", 200);
                Ps_Cat(t, u, 200);
                Ps_Cat(t, " >", 200);
                /* (part mapafav14) Square's choice: preselected in the map vote or not */
                Ps_Copy(d, OmPf_PreMap() ? "(preselected)" : "(not preselected)", 40);
                Ps_Cat(t, " ", 200);
                Ps_Cat(t, d, 200);
            } else {
                Ps_Copy(u, "None", 60);
                OmMm_Arrows(t, u);
            }
        } else if (i == 4) {
            Ps_Copy(t, save == PORT_PSAVE_BUSY ? "Saving..." : OmPf_Pending(pr) ? "* Not saved" : "Saved", 200);
        }
        if (t[0] != 0) {
            Ps_Align(2);
            Ps_Text(x1 - 14.0f, Ps_TextTop(y, 0.48f), t, 0.48f, 150.0f, i == 4 ? (OmPf_Pending(pr) ? 7 : 4) : 1);
            Ps_Align(0);
        }
    }
    if (save != sPfSaid) {
        sPfSaid = save;
        Port_OnlineProfile_TestSay("profile: save state", save);
        if (save == PORT_PSAVE_DONE && sPfLeaveAfter) {
            sPfLeaveAfter = 0;
            sOmPage = OM_HUB;
        }
        if (save == PORT_PSAVE_DONE) {
            sPfNick[0] = 0;
        }
    }
}

/* Under the window: the last Save's line (the lower box keeps the row's explanation) */
static void OmPf_DrawUnder(void) {
    char t[200], code[32];
    s32 save = Port_OnlineProfile_SaveState(code, 32);
    OmPf_SaveText(save, code, t, 200);
    if (t[0] != 0) {
        Om_FsBox(t, Ps_Left() * 0.25f + 22.0f, 219.0f, 292.0f, 0.42f, 10.0f, 0); /* (inside the window, over the rows: the nick under the model stays clear) */
    }
}

static void OmPf_PopDraw(void) {
    char title[80], body[200], foot[160], a[40], b[40], c[40];
    f32 l = Ps_Left();
    if (!sPfPop || sOmPage != OM_PROFILE) {
        return;
    }
    Ps_CopyRaw(title, "Save the changes?", 80);
    Ps_Copy(body, "You changed your profile and did not save it. Save it, or discard the changes: they go back to the saved ones.", 200);
    Ps_Copy(a, "Save", 40);
    Ps_Copy(b, "Discard", 40);
    Ps_Copy(c, "Keep editing", 40);
    Ps_CopyRaw(foot, "{X} ", 160);
    Ps_Cat(foot, a, 160);
    Ps_Cat(foot, "    {S} ", 160);
    Ps_Cat(foot, b, 160);
    Ps_Cat(foot, "    {T} ", 160);
    Ps_Cat(foot, c, 160);
    Ps_Rect(l, 0.0f, 512.0f - l, 448.0f, Ps_Rgba(0, 0, 0, 0x60), Ps_Rgba(0, 0, 0, 0x60));
    Ps_Panel(TBO_KIT_WINDOW, 72.0f, 128.0f, 440.0f, 308.0f, 0x80);
    Ps_Align(1);
    Om_Row(256.0f, 152.0f, title, 0.8f, 340.0f, 1);
    Ps_Align(0);
    Om_FsBox(body, 90.0f, 172.0f, 422.0f, 0.6f, 17.0f, 0);
    Om_FsLineFit(256.0f, 280.0f, foot, 0.58f, 344.0f, 1, 0); /* (part menus12: a long translation stays inside the window) */
}

/* one step of a row's value: Left / Right */
static void OmPf_Step(s32 side) {
    s32 k;
    if (sPfCur == 0) { /* none, then every character with a name */
        for (k = 0; k < 162; k++) {
            sPfFav += side;
            if (sPfFav > 160) {
                sPfFav = -1;
            } else if (sPfFav < -1) {
                sPfFav = 160;
            }
            if (sPfFav < 0 || OmPf_CharaOk(sPfFav)) {
                break;
            }
        }
        sPfCos = 0;
        sPfDmg = 0;
        Snd_PlaySe(1, 0);
    } else if (sPfCur == 1) {
        s32 n = OmPf_Costumes(sPfFav);
        if (sPfFav < 0 || n <= 1) {
            Snd_PlaySe(1, 7);
            return;
        }
        sPfCos = (sPfCos + side + n) % n;
        Snd_PlaySe(1, 0);
    } else if (sPfCur == 2) { /* none, then the 35 stages */
        sPfMap += side;
        sPfMap = sPfMap > 34 ? -1 : sPfMap < -1 ? 34 : sPfMap;
        Snd_PlaySe(1, 0);
    }
}

/* returns 0 when the page is left */
static s32 OmPf_Input(Pad *pad, const PortLoginStatus *st, const PortOnlineProfile *pr) {
    u32 b = pad->gamePressed;
    s32 side;
    if (!sPfOpen) {
        if (b & PADG_TRIANGLE) {
            Snd_PlaySe(1, 2);
            return 0;
        }
        if ((b & PADG_CROSS) && sPfCur == 5) {
            sOmPop = POP_SIGNOUT;
        }
        return 1;
    }
    if (sPfPop) {
        if (b & PADG_CROSS) {
            sPfPop = 0;
            sPfLeaveAfter = 1;
            OmPf_Save(pr);
        } else if (b & PADG_SQUARE) {
            sPfPop = 0;
            OmPf_Reset(pr);
            Snd_PlaySe(1, 2);
            return 0;
        } else if (b & (PADG_TRIANGLE | PADG_CIRCLE)) {
            sPfPop = 0;
            Snd_PlaySe(1, 2);
        }
        return 1;
    }
    (void)st;
    Ps_Move(&sPfCur, OM_PF_ROWS);
    side = Ps_Side();
    if (side != 0 && sPfCur <= 2) {
        OmPf_Step(side);
    } else if ((b & PADG_SQUARE) && sPfCur == 1) { /* the battle-damaged version (ONLINE_DECISIONS 22: Square) */
        if (sPfFav >= 0) {
            sPfDmg ^= 1;
            Snd_PlaySe(1, 0);
        } else {
            Snd_PlaySe(1, 7);
        }
    } else if ((b & PADG_SQUARE) && sPfCur == 2) { /* (part mapafav14) preselect the favourite map in the map vote, or not:
                                                     this PC's setting, at once (not part of Save: nothing to BTLeague) */
        if (sPfMap >= 0) {
            sPfPre = OmPf_PreMap() ? 0 : 1;
            Port_SettingSave("fav_map_pre", sPfPre);
            Port_SettingsWrite();
            Port_OnlineProfile_TestSay("profile: preselect the favourite map", sPfPre);
            Snd_PlaySe(1, 0);
        } else {
            Snd_PlaySe(1, 7);
        }
    } else if (b & PADG_CROSS) {
        if (sPfCur == 3) { /* the keyboard (online_menu.c's, for the nick) */
            sOmKeyFor = 2;
            Ps_CopyRaw(sOmKeyBuf, sPfNick[0] != 0 ? sPfNick : pr->nick, 20);
            sOmKeyLen = Ps_Len(sOmKeyBuf);
            sOmKeyCur = 0;
            sOmKeyLower = 0;
            while (PortTbo_TextRead() != 0) {
            }
            sOmPage = OM_KEYS;
            Snd_PlaySe(1, 1);
        } else if (sPfCur == 4) {
            if (OmPf_Pending(pr)) {
                OmPf_Save(pr);
            } else {
                Snd_PlaySe(1, 7);
            }
        } else if (sPfCur == 5) {
            sOmPop = POP_SIGNOUT;
            Snd_PlaySe(1, 1);
        }
    } else if (b & PADG_TRIANGLE) {
        if (OmPf_Pending(pr) && Port_OnlineProfile_SaveState(sPfCode, 32) != PORT_PSAVE_BUSY) {
            sPfPop = 1;
            Snd_PlaySe(1, 7);
        } else {
            Snd_PlaySe(1, 2);
            return 0;
        }
    }
    return 1;
}

static void OmPf_Help(char *out) {
    Ps_CopyRaw(out, sPfCur == 0 ? "Your favourite character: its picture is your profile's picture and it is your model in the online menu. It counts only online. {LR} change."
                    : sPfCur == 1 ? "Your favourite's costume. {LR} change. {S} its battle-damaged version."
                    : sPfCur == 2 ? "Your favourite map: the online menu's background and your first choice in the map vote. {LR} change. {S} preselect it in the map vote or not (kept on this PC)."
                    : sPfCur == 3 ? "Change your nick any time: 3 to 16 letters, numbers, _ and -. It must be free. {X} type it."
                    : sPfCur == 4 ? "{X} saves your favourite, costume, map and nick on BTLeague. {T} back (asks if something is not saved)."
                                  : "{X} sign out (to change the account).",
                400);
}

static void OmPf_ScriptCursor(s32 n) {
    sPfCur = n % OM_PF_ROWS;
}
#endif
