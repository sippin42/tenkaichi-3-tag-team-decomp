/*
 * PC only (part friends): Dragon Online's Friends page, the friend request's notice at the bottom left and the lobby's
 * "invite a friend" window. This file is PART OF src/menu/online_menu.c (OM_FR_INSIDE: included after its helpers, as
 * online_mm.c / online_lobby.c), so it draws with the same pieces and shares its state. Compiled alone it is empty.
 *
 * The data: gs/online_friends.c (the backend's lists and limits, the Hub's presence). ONLINE_DECISIONS.md: FRIENDS (a
 * list with the picture and the name, remove, at most 10), 17 (acceptance; online / offline / in a match; declining says
 * nothing and it leaves "sent"; two lists: friends and pending requests, got and sent; no second request while one waits),
 * the friends' rules of 2026-11-25 (cancel a sent one; the pending ones have their own limit of 10; with 10 friends none
 * can be accepted or sent; removed = gone from both lists), the notices at the bottom left (START accepts, Circle
 * declines) for friend requests too, "add friend" by nick with the keyboard (Invite's: Paste, the PC keyboard), and
 * the approved mock (p290m P257_DrawFriends, parts 269m-272m): two tabs "Friends N / 10" and "Requests N", "Add friend"
 * first, each row the favourite's render (square, its face; none = the "random" render) + the rank letter + the nick +
 * the favourite's name + the state on the right; Cross invites the friend to the group (part R6's invitation), Square
 * removes (asks first), L1 / R1 the tabs; in Requests Cross accepts, Square declines / cancels. The lobby: L1 in the room
 * opens a window with the friends online, Cross sends them the lobby's code (the Hub's partyLobby {code, nick}).
 */
#ifdef OM_FR_INSIDE
extern int sprintf(char *dst, const char *fmt, ...);
extern char *strstr(const char *s, const char *find); /* (fixb13: the Hub's "hour":true) */
#include "../../port/src/gs/online_friends.h"

#define OM_FR_L 16.0f   /* the mock's own left edge (P257_FR_L): the window 464 wide on every screen shape */
#define OM_FR_ROWS 5    /* rows shown at once (36 apart from 116; the line of the last action under them) */
#define OM_FR_PORT_MAX 8
#define OM_FR_RANDOM 0xA1
#define OM_FR_NOTE_FRAMES (30 * 60)

static s32 sFrTab PORT_HOST, sFrCur PORT_HOST, sFrTop PORT_HOST;
static s32 sFrPop PORT_HOST;                /* 1: "Remove X?" */
static char sFrPopNick[20] PORT_HOST;
static s32 sFrPopIdx PORT_HOST;
static s32 sFrInvited PORT_HOST;            /* a group invitation was sent from this page (its state is said here) */
static s32 sFrNoteIdx PORT_HOST = -1, sFrNoteT PORT_HOST;
static char sFrNoteId[28] PORT_HOST, sFrNoteNick[20] PORT_HOST, sFrNoteRank PORT_HOST;
static s32 sFrNoteAsked PORT_HOST;          /* START / Circle used on the notice: its answer under way */
static s32 sFrPick PORT_HOST, sFrPickCur PORT_HOST;  /* the lobby's "invite a friend" window */
static char sFrPickCode[8] PORT_HOST;
static char sFrPickSaid[160] PORT_HOST;
static s32 sFrPickSaidT PORT_HOST;
/* the favourites' renders (the select's, file 0x2F9 + character; 0xA1 the "random" one), a small cache */
static void *sFrPortRes[OM_FR_PORT_MAX] PORT_HOST;
static s32 sFrPortId[OM_FR_PORT_MAX] PORT_HOST, sFrPortNext PORT_HOST;

static void *OmFr_Portrait(s32 chara) {
    s32 k, size, id;
    u8 *buf;
    void *res;
    if (!(chara >= 0 && chara < 161)) {
        chara = OM_FR_RANDOM;
    }
    for (k = 0; k < OM_FR_PORT_MAX; k++) {
        if (sFrPortRes[k] != NULL && sFrPortId[k] == chara) {
            return sFrPortRes[k];
        }
    }
    id = 0x2F9 + chara;
    size = (s32)Port_GameFileSize(id);
    if (size <= 256 || size > 0x40000) {
        return NULL;
    }
    buf = Heap_Alloc(size, 0x40, 0, 2);
    if (buf == NULL) {
        return NULL;
    }
    Port_GameFileReadAt(id, 0, buf, size);
    res = Sprite_Unpack(buf, NULL, NULL);
    Heap_Free(buf);
    if (res == NULL) {
        return NULL;
    }
    Res_RelocateOffsets(&res, res, res);
    k = sFrPortNext;
    sFrPortNext = (sFrPortNext + 1) % OM_FR_PORT_MAX;
    if (sFrPortRes[k] != NULL) {
        Heap_Free(sFrPortRes[k]);
    }
    sFrPortRes[k] = res;
    sFrPortId[k] = chara;
    return res;
}
static void OmFr_PortraitsFree(void) {
    s32 k;
    for (k = 0; k < OM_FR_PORT_MAX; k++) {
        if (sFrPortRes[k] != NULL) {
            Heap_Free(sFrPortRes[k]);
            sFrPortRes[k] = NULL;
        }
    }
    sFrPortNext = 0;
}
/* The render's face, square (the owner, part 270m: "si eso es lo que lo genera dejemoslos cuadrados"): the 256-wide
   picture's middle 128 x 128 from row 72 (the mock's crop, "where the faces are"); the random one whole. */
static void OmFr_DrawPortrait(s32 chara, f32 x0, f32 y0, f32 x1, f32 y1) {
    void *res = OmFr_Portrait(chara);
    if (res == NULL) {
        return;
    }
    if (!(chara >= 0 && chara < 161)) {
        Om_TexA(res, 0, Ps_X(x0), y0, Ps_X(x1), y1, 0, 0, 256, 256, 0x80);
    } else {
        Om_TexA(res, 0, Ps_X(x0), y0, Ps_X(x1), y1, 64, 72, 192, 200, 0x80);
    }
}

static s32 OmFr_RankIdx(char r) {
    return r == 'Z' ? PS_RANK_Z : r == 'S' ? PS_RANK_S : r == 'A' ? PS_RANK_A : r == 'B' ? PS_RANK_B : r == 'C' ? PS_RANK_C
         : r == 'D' ? PS_RANK_D : -1;
}

/* two nicks the same, any case */
static s32 OmFr_Same(const char *a, const char *b) {
    while (*a != 0 && *b != 0) {
        char x = *a >= 'A' && *a <= 'Z' ? (char)(*a - 'A' + 'a') : *a, y = *b >= 'A' && *b <= 'Z' ? (char)(*b - 'A' + 'a') : *b;
        if (x != y) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == *b;
}

/* the rows of the tab now: Friends = Add friend + the friends; Requests = the received ones, then the sent ones */
static s32 OmFr_Rows(const PortFriends *f) {
    return sFrTab == 0 ? 1 + f->nFriends : f->nIn + f->nOut;
}

static void OmFr_Enter(void) {
    sOmPage = OM_FRIENDS;
    sFrCur = sFrTop = 0;
    sFrInvited = 0;
    Port_Friends_Refresh();
    Snd_PlaySe(1, 1);
}

/* The backend's refusal of the last action, in plain words. */
static void OmFr_ActText(const PortFriends *f, char *out, s32 max) {
    const char *c = f->actCode, *w = f->actWhat;
    out[0] = 0;
    if (f->act == PORT_FR_ACT_BUSY) {
        Ps_Copy(out, "A moment...", max);
    } else if (f->act == PORT_FR_ACT_DONE) {
        if (strcmp(w, "request") == 0) {
            Om_NickLine(out, max, f->actStatus == 2 ? "You and" : "Friend request sent to", f->actNick,
                        f->actStatus == 2 ? "are friends now (he had asked you too)." : ". He has to accept it.");
        } else if (strcmp(w, "accept") == 0) {
            Om_NickLine(out, max, "You and", f->actNick, "are friends now.");
        } else if (strcmp(w, "decline") == 0) {
            Om_NickLine(out, max, "The request of", f->actNick, "was declined (he is not told).");
        } else if (strcmp(w, "cancel") == 0) {
            Om_NickLine(out, max, "Your request to", f->actNick, "was cancelled.");
        } else if (strcmp(w, "remove") == 0) {
            Om_NickLine(out, max, "", f->actNick, "is not your friend any more.");
        }
    } else if (f->act == PORT_FR_ACT_FAILED) {
        if (strcmp(c, "friends_full") == 0) {
            Ps_Copy(out, "Your friend list is full (10 friends). Remove one first.", max);
        } else if (strcmp(c, "their_list_full") == 0) {
            Om_NickLine(out, max, "The friend list of", f->actNick, "is full.");
        } else if (strcmp(c, "pending_full") == 0) {
            Ps_Copy(out, "You have 10 requests waiting for an answer: cancel one first.", max);
        } else if (strcmp(c, "already_requested") == 0) {
            Om_NickLine(out, max, "You already sent", f->actNick, "a request: wait for the answer (or cancel it).");
        } else if (strcmp(c, "already_friends") == 0) {
            Om_NickLine(out, max, "You and", f->actNick, "are friends already.");
        } else if (strcmp(c, "self") == 0) {
            Ps_Copy(out, "That is your own nick.", max);
        } else if (strcmp(c, "rate_limited") == 0) {
            Ps_Copy(out, "Too many requests. Wait a while and try again.", max);
        } else if (strcmp(c, "request_not_found") == 0 || strcmp(c, "friend_not_found") == 0) {
            Ps_Copy(out, "It is not there any more (the list was updated).", max);
        } else if (strcmp(c, "nick_required") == 0) {
            Ps_Copy(out, "Choose your nick first (BTLeague's page).", max);
        } else {
            Ps_Copy(out, "Could not reach the online service. Try again.", max);
        }
    }
}

static void OmFr_PresenceText(s32 p, char *out, s32 *style) {
    out[0] = 0;
    *style = 4;
    if (p == PORT_FR_ON) {
        Ps_Copy(out, "Online", 40);
        *style = 5;
    } else if (p == PORT_FR_MATCH) {
        Ps_Copy(out, "In a match", 40);
        *style = 3;
    } else if (p == PORT_FR_OFF) {
        Ps_Copy(out, "Offline", 40);
    }
}

static void OmFr_Draw(const PortHubParty *hp) {
    PortFriends f;
    f32 l = OM_FR_L, x1 = 512.0f - l;
    s32 i, rows;
    char t[200], u[48];
    Port_Friends_Get(&f);
    rows = OmFr_Rows(&f);
    Om_FullPanel(l);
    /* the two tabs (the mock's small plates: the chosen one yellow) */
    Om_Pill(l + 16.0f, l + 190.0f, 80.0f, 9.0f, sFrTab == 0, sFrTab == 0 ? 0x80 : 0x70);
    Om_Pill(l + 200.0f, l + 374.0f, 80.0f, 9.0f, sFrTab == 1, sFrTab == 1 ? 0x80 : 0x70);
    Ps_Copy(t, "Friends", 200);
    Ps_Cat(t, " ", 200);
    Om_Num(u, f.nFriends, 1, 0);
    Ps_Cat(t, u, 200);
    Ps_Cat(t, " / ", 200);
    Om_Num(u, f.maxFriends > 0 ? f.maxFriends : 10, 1, 0);
    Ps_Cat(t, u, 200);
    Ps_Align(1);
    Ps_Text(l + 103.0f, Ps_TextTop(80.0f, 0.55f), t, 0.55f, 160.0f, 0);
    Ps_Copy(t, "Requests", 200);
    Ps_Cat(t, " ", 200);
    Om_Num(u, f.nIn + f.nOut, 1, 0);
    Ps_Cat(t, u, 200);
    Ps_Text(l + 287.0f, Ps_TextTop(80.0f, 0.55f), t, 0.55f, 160.0f, 0);
    Ps_Align(0);
    if (f.state != PORT_FR_READY) {
        Ps_Align(1);
        Ps_Text(256.0f, 150.0f, f.state == PORT_FR_ERROR ? "Could not load your friends. Try again later." : f.waking > 0 ? "The online service is waking up..." : "Loading your friends...",
                0.6f, 400.0f, 4);
        Ps_Align(0);
        return;
    }
    if (sFrCur >= rows) {
        sFrCur = rows > 0 ? rows - 1 : 0;
    }
    if (sFrCur < sFrTop) {
        sFrTop = sFrCur;
    }
    if (sFrCur >= sFrTop + OM_FR_ROWS) {
        sFrTop = sFrCur - OM_FR_ROWS + 1;
    }
    for (i = sFrTop; i < rows && i < sFrTop + OM_FR_ROWS; i++) {
        f32 y = 116.0f + (f32)(i - sFrTop) * 36.0f;
        s32 on = i == sFrCur;
        Om_Pill(l + 16.0f, x1 - 16.0f, y, 14.0f, on, 0x80);
        if (on) {
            Om_Bug(l + 18.0f, y - 18.0f, l + 54.0f, y + 18.0f);
        }
    }
    if (rows == 0) {
        Ps_Align(1);
        Ps_Text(256.0f, Ps_TextTop(150.0f, 0.55f), "No requests: the ones you get and the ones you send show here.", 0.55f, 420.0f, 4);
        Ps_Align(0);
    }
    for (i = sFrTop; i < rows && i < sFrTop + OM_FR_ROWS; i++) {
        f32 y = 116.0f + (f32)(i - sFrTop) * 36.0f;
        s32 on = i == sFrCur, style = 4, r;
        const PortFriend *p;
        const char *st = "";
        if (sFrTab == 0 && i == 0) {
            s32 full = f.nFriends >= f.maxFriends || f.nOut >= f.maxPending;
            Ps_CopyRaw(t, "Add friend", 200);
            Om_Row(l + 62.0f, y, t, 0.8f, 200.0f, on ? 1 : full ? 4 : 0);
            continue;
        }
        if (sFrTab == 0) {
            p = &f.friends[i - 1];
            OmFr_PresenceText(p->presence, u, &style);
        } else if (i < f.nIn) {
            p = &f.in[i];
            Ps_Copy(u, "Wants to be your friend", 48);
            style = 5;
        } else {
            p = &f.out[i - f.nIn];
            Ps_Copy(u, "Request sent", 48);
            style = 4;
        }
        (void)st;
        /* the favourite's render (none = random), the rank letter, the nick, the favourite's name, the state */
        OmFr_DrawPortrait(p->fav, l + 60.0f, y - 12.0f, l + 60.0f + 24.0f * 0.857f, y + 12.0f);
        r = OmFr_RankIdx(p->rank);
        if (r >= 0) {
            Ps_Rank(r, l + 102.0f, y, 22.0f, 0x80);
        }
        Ps_CopyRaw(t, p->nick, 200);
        Om_Row(l + 118.0f, y, t, 0.8f, 170.0f, on ? 1 : 0);
        if (p->fav >= 0) {
            PortShop_CharaName(p->fav, t, 48);
        } else if (sFrTab == 0 || i < f.nIn) {
            Ps_Copy(t, "Random", 48);
        } else {
            t[0] = 0;
        }
        Ps_Text(l + 296.0f, Ps_TextTop(y, 0.5f), t, 0.5f, 110.0f, on ? 0 : 4);
        Ps_Align(2);
        Ps_Text(x1 - 40.0f, Ps_TextTop(y, 0.5f), u, 0.5f, 150.0f, on ? 0 : style);
        Ps_Align(0);
    }
    if (rows > OM_FR_ROWS) { /* more rows than shown: where we are */
        Om_Num(t, sFrCur + 1, 1, 0);
        Ps_Cat(t, " / ", 200);
        Om_Num(u, rows, 1, 0);
        Ps_Cat(t, u, 200);
        Ps_Align(2);
        Ps_Text(x1 - 22.0f, 296.0f, t, 0.5f, 120.0f, 3);
        Ps_Align(0);
    }
    /* the last action / the group invitation sent from here */
    t[0] = 0;
    if (sFrInvited && hp->outState == PORT_HUB_OUT_PENDING) {
        Om_NickLine(t, 200, "Group invitation sent to", hp->outNick, ". Waiting for the answer:");
        Ps_Cat(t, " ", 200);
        Om_Num(u, hp->outLeftS, 1, 0);
        Ps_Cat(t, u, 200);
        Ps_Cat(t, " s", 200);
    } else if (sFrInvited && hp->outState == PORT_HUB_OUT_REFUSED) {
        Om_InviteRefused(hp, t, 200);
    } else {
        OmFr_ActText(&f, t, 200);
    }
    if (t[0] != 0) {
        Om_FsBox(t, l + 24.0f, 296.0f, x1 - 120.0f, 0.5f, 13.0f, 0);
    }
}

static void OmFr_Help(char *out) {
    if (sOmPage == OM_KEYS) {
        return;
    }
    Ps_CopyRaw(out, sFrTab == 0 ? "Up to 10 friends. {X} invite to your group (or add a friend). {S} remove. {L1} {R1} requests."
                                : "Requests you got and sent (up to 10 each). {X} accept. {S} decline (he is not told) or cancel yours. {L1} {R1} friends.", 400);
}

static void OmFr_PopDraw(void) {
    char title[80], body[200], foot[120], a[40], b[40];
    f32 l = Ps_Left();
    if (!sFrPop) {
        return;
    }
    Ps_CopyRaw(title, "Remove friend?", 80);
    Om_NickLine(body, 200, "", sFrPopNick, "leaves your friend list (and you leave his). He is not told.");
    Ps_Copy(a, "Remove", 40);
    Ps_Copy(b, "Cancel", 40);
    Ps_CopyRaw(foot, "{X} ", 120);
    Ps_Cat(foot, a, 120);
    Ps_Cat(foot, "    {T} ", 120);
    Ps_Cat(foot, b, 120);
    Ps_Rect(l, 0.0f, 512.0f - l, 448.0f, Ps_Rgba(0, 0, 0, 0x60), Ps_Rgba(0, 0, 0, 0x60));
    Ps_Panel(TBO_KIT_WINDOW, 72.0f, 128.0f, 440.0f, 308.0f, 0x80);
    Ps_Align(1);
    Om_Row(256.0f, 152.0f, title, 0.8f, 340.0f, 1);
    Ps_Align(0);
    Om_FsBox(body, 90.0f, 172.0f, 422.0f, 0.6f, 17.0f, 0);
    Om_FsLine(256.0f, 280.0f, foot, 0.62f, 1, 0);
}

static void OmFr_Input(Pad *pad, const PortHubParty *hp) {
    PortFriends f;
    u32 pr = pad->gamePressed;
    s32 rows;
    Port_Friends_Get(&f);
    if (sFrPop) {
        if (pr & (PADG_CROSS | PADG_START)) {
            sFrPop = 0;
            if (sFrPopIdx < f.nFriends && OmFr_Same(f.friends[sFrPopIdx].nick, sFrPopNick) && Port_Friends_Remove(sFrPopIdx)) {
                Snd_PlaySe(1, 2);
                Port_OnlineProfile_TestSay("friends: remove asked", 1);
            } else {
                Snd_PlaySe(1, 7);
            }
        } else if (pr & (PADG_TRIANGLE | PADG_CIRCLE)) {
            sFrPop = 0;
            Snd_PlaySe(1, 2);
        }
        return;
    }
    rows = OmFr_Rows(&f);
    if (rows > 0) {
        Ps_Move(&sFrCur, rows);
    }
    if (pr & (PADG_L1 | PADG_R1)) {
        sFrTab ^= 1;
        sFrCur = sFrTop = 0;
        Snd_PlaySe(1, 0);
    } else if (pr & PADG_TRIANGLE) {
        sOmPage = OM_HUB;
        Snd_PlaySe(1, 2);
    } else if (f.state != PORT_FR_READY) {
        if (pr & (PADG_CROSS | PADG_SQUARE)) {
            Snd_PlaySe(1, 7);
        }
    } else if (sFrTab == 0 && sFrCur == 0 && (pr & PADG_CROSS)) { /* Add friend: the keyboard */
        if (f.nFriends >= f.maxFriends || f.nOut >= f.maxPending) {
            Snd_PlaySe(1, 7);
            return;
        }
        sOmKeyFor = 1;
        sOmKeyLen = 0;
        sOmKeyBuf[0] = 0;
        sOmKeyCur = 0;
        sOmKeyLower = 0;
        while (PortTbo_TextRead() != 0) {
        }
        sOmPage = OM_KEYS;
        Snd_PlaySe(1, 1);
    } else if (sFrTab == 0 && sFrCur > 0 && (pr & PADG_CROSS)) { /* invite this friend to the group (part R6's invitation) */
        const char *nick = f.friends[sFrCur - 1].nick;
        sFrInvited = 1;
        Ps_CopyRaw(sOmNick, nick, 20);
        if (Port_Hub_Invite(nick)) {
            Snd_PlaySe(1, 1);
            Port_OnlineProfile_TestSay("friends: group invitation sent", 1);
        } else {
            Snd_PlaySe(1, 7);
        }
    } else if (sFrTab == 0 && sFrCur > 0 && (pr & PADG_SQUARE)) {
        sFrPop = 1;
        sFrPopIdx = sFrCur - 1;
        Ps_CopyRaw(sFrPopNick, f.friends[sFrPopIdx].nick, 20);
        Snd_PlaySe(1, 1);
    } else if (sFrTab == 1 && rows > 0 && (pr & (PADG_CROSS | PADG_SQUARE))) {
        s32 ok;
        sFrInvited = 0;
        if (sFrCur < f.nIn) {
            ok = (pr & PADG_CROSS) ? Port_Friends_Accept(sFrCur) : Port_Friends_Decline(sFrCur);
        } else {
            ok = (pr & PADG_SQUARE) ? Port_Friends_Cancel(sFrCur - f.nIn) : 0;
        }
        Snd_PlaySe(1, ok ? ((pr & PADG_CROSS) ? 1 : 2) : 7);
        Port_OnlineProfile_TestSay("friends: request answered (1 = asked)", ok);
    } else if (pr & (PADG_CROSS | PADG_SQUARE)) {
        Snd_PlaySe(1, 7);
    }
    (void)hp;
}

/* The keyboard's OK for Add friend (Om_KeysDone): the request goes at once; back to Friends. */
static void OmFr_KeysDone(void) {
    sOmPage = OM_FRIENDS;
    sFrTab = 0;
    sFrInvited = 0;
    if (Port_Friends_Request(sOmKeyBuf)) {
        Snd_PlaySe(1, 1);
        Port_OnlineProfile_TestSay("friends: request sent, nick length", sOmKeyLen);
    } else {
        Snd_PlaySe(1, 7);
    }
}

/* ---------------------------------------------------------------- the friend request's notice at the bottom left */
static void OmFr_NoticeFrame(void) {
    PortFriends f;
    char n[20];
    Port_Friends_Get(&f);
    if (Port_Friends_TakeAccepted(n, 20)) {
        Om_ToastSet("", n, "accepted your friend request.");
        sOmToastFriends = 1;
    }
    if (sFrNoteT > 0) {
        sFrNoteT--;
        if (sFrNoteT == 0 || (!sFrNoteAsked && sFrNoteIdx >= f.nIn)) {
            sFrNoteIdx = -1;
            sFrNoteT = 0;
        }
        return;
    }
    if (sOmPage == OM_FRIENDS && sFrTab == 1) { /* (looking at the requests already: no notice) */
        return;
    }
    sFrNoteIdx = Port_Friends_NoticeNext();
    if (sFrNoteIdx >= 0) {
        Port_Friends_NoticeSeen(sFrNoteIdx);
        Ps_CopyRaw(sFrNoteId, f.in[sFrNoteIdx].id, 28);
        Ps_CopyRaw(sFrNoteNick, f.in[sFrNoteIdx].nick, 20);
        sFrNoteRank = f.in[sFrNoteIdx].rank;
        sFrNoteT = OM_FR_NOTE_FRAMES;
        sFrNoteAsked = 0;
        Snd_PlaySe(1, 1);
        Port_OnlineProfile_TestSay("friends: a friend request's notice (START accepts, CIRCLE declines)", 1);
    }
}
static s32 OmFr_NoticeOn(void) {
    return sFrNoteT > 0 && sFrNoteIdx >= 0;
}
static void OmFr_NoticeDraw(void) {
    f32 x0, x1;
    char t[200], u[40], a[40], b[40];
    Om_NoteBox(&x0, &x1);
    Ps_CopyRaw(t, "Friend request", 200);
    Om_Row(x0 + 12.0f, OM_NOTE_Y0 + 14.0f, t, 0.62f, x1 - x0 - 60.0f, 1);
    if (sFrNoteAsked) {
        Om_NickLine(t, 200, "", sFrNoteNick, "...");
    } else {
        Om_NickLine(t, 200, "", sFrNoteNick, "wants to be your friend.");
        if (sFrNoteRank != 0) {
            u[0] = sFrNoteRank;
            u[1] = 0;
            Ps_Cat(t, " ", 200);
            Ps_Copy(a, "Rank", 40);
            Ps_Cat(t, a, 200);
            Ps_Cat(t, " ", 200);
            Ps_Cat(t, u, 200);
            Ps_Cat(t, ".", 200);
        }
    }
    Om_FsBox(t, x0 + 12.0f, OM_NOTE_Y0 + 24.0f, x1 - 12.0f, 0.5f, 13.0f, 0);
    if (!sFrNoteAsked) {
        Ps_Copy(a, "Accept", 40);
        Ps_Copy(b, "Decline", 40);
        Ps_CopyRaw(t, "{ST} ", 200);
        Ps_Cat(t, a, 200);
        Ps_Cat(t, "   {O} ", 200);
        Ps_Cat(t, b, 200);
        Om_FsLine(x0 + 12.0f, OM_NOTE_Y1 - 19.0f, t, 0.55f, 0, 0);
    }
}
/* START accepts, Circle declines (as the group invitation's notice: ONLINE_DECISIONS 16 and 2026-11-25) */
static void OmFr_NoticeInput(Pad *pad) {
    PortFriends f;
    u32 pr = pad->gamePressed;
    s32 i, ok = 0;
    if (!OmFr_NoticeOn() || sFrNoteAsked || !(pr & (PADG_START | PADG_CIRCLE))) {
        return;
    }
    pad->gamePressed &= ~(u32)(PADG_START | PADG_CIRCLE);
    Port_Friends_Get(&f);
    for (i = 0; i < f.nIn; i++) {
        if (strcmp(f.in[i].id, sFrNoteId) == 0) {
            ok = (pr & PADG_START) ? Port_Friends_Accept(i) : Port_Friends_Decline(i);
            break;
        }
    }
    Snd_PlaySe(1, ok ? ((pr & PADG_START) ? 1 : 2) : 7);
    Port_OnlineProfile_TestSay((pr & PADG_START) ? "friends notice: START = accept" : "friends notice: CIRCLE = decline", ok);
    sFrNoteAsked = 1;
    sFrNoteT = ok ? 90 : 1; /* (its answer comes in the page's line / the list; the notice goes) */
}

/* -------------------------------------------------------------- the lobby's "invite a friend" window (L1 in the room) */
static void OmFr_PickOpen(const char *code) {
    if (code == NULL || code[0] == 0) {
        Snd_PlaySe(1, 7);
        return;
    }
    Ps_CopyRaw(sFrPickCode, code, 8);
    sFrPick = 1;
    sFrPickCur = 0;
    Port_Friends_Refresh();
    Snd_PlaySe(1, 1);
}
static s32 OmFr_PickUp(void) {
    return sFrPick;
}
/* the friends that can get it: online, in the menu (not in a match) */
static s32 OmFr_PickList(const PortFriends *f, s32 *idx) {
    s32 k, n = 0;
    for (k = 0; k < f->nFriends; k++) {
        if (f->friends[k].presence == PORT_FR_ON) {
            idx[n++] = k;
        }
    }
    return n;
}
static void OmFr_PickDraw(void) {
    PortFriends f;
    s32 idx[PORT_FR_MAX], n, i;
    f32 l = Ps_Left();
    char t[200], foot[120], a[40], b[40];
    if (sFrPickSaidT > 0) {
        sFrPickSaidT--;
    }
    if (!sFrPick) {
        return;
    }
    if (sOmPage != OM_LROOM) { /* (the room was left) */
        sFrPick = 0;
        return;
    }
    Port_Friends_Get(&f);
    n = OmFr_PickList(&f, idx);
    Ps_Rect(l, 0.0f, 512.0f - l, 448.0f, Ps_Rgba(0, 0, 0, 0x60), Ps_Rgba(0, 0, 0, 0x60));
    Ps_Panel(TBO_KIT_WINDOW, 72.0f, 70.0f, 440.0f, 330.0f, 0x80);
    Ps_CopyRaw(t, "Invite a friend", 200);
    Ps_Align(1);
    Om_Row(256.0f, 92.0f, t, 0.8f, 340.0f, 1);
    Ps_Align(0);
    if (n == 0) {
        Om_FsBox(f.state == PORT_FR_READY ? "None of your friends is in Dragon Online now (or they are in a match)." : "Loading your friends...",
                 96.0f, 150.0f, 416.0f, 0.55f, 15.0f, 0);
    }
    if (sFrPickCur >= n) {
        sFrPickCur = n > 0 ? n - 1 : 0;
    }
    for (i = 0; i < n && i < 6; i++) {
        f32 y = 124.0f + (f32)i * 30.0f;
        const PortFriend *p = &f.friends[idx[i]];
        s32 r = OmFr_RankIdx(p->rank);
        Om_Pill(96.0f, 416.0f, y, 12.0f, i == sFrPickCur, 0x80);
        if (i == sFrPickCur) {
            Om_Bug(92.0f, y - 14.0f, 118.0f, y + 14.0f);
        }
        OmFr_DrawPortrait(p->fav, 124.0f, y - 10.0f, 124.0f + 20.0f * 0.857f, y + 10.0f);
        if (r >= 0) {
            Ps_Rank(r, 156.0f, y, 18.0f, 0x80);
        }
        Ps_CopyRaw(t, p->nick, 200);
        Om_Row(170.0f, y, t, 0.7f, 200.0f, i == sFrPickCur ? 1 : 0);
    }
    if (sFrPickSaidT > 0) {
        Om_FsBox(sFrPickSaid, 96.0f, 300.0f, 416.0f, 0.5f, 13.0f, 0);
    }
    Ps_Copy(a, "Send the code", 40);
    Ps_Copy(b, "Back", 40);
    Ps_CopyRaw(foot, "{X} ", 120);
    Ps_Cat(foot, a, 120);
    Ps_Cat(foot, "    {T} ", 120);
    Ps_Cat(foot, b, 120);
    Om_FsLine(256.0f, 312.0f, foot, 0.6f, 1, 0);
}
static void OmFr_PickInput(Pad *pad) {
    PortFriends f;
    s32 idx[PORT_FR_MAX], n;
    u32 pr = pad->gamePressed;
    Port_Friends_Get(&f);
    n = OmFr_PickList(&f, idx);
    if (n > 0) {
        Ps_Move(&sFrPickCur, n > 6 ? 6 : n);
    }
    if (pr & (PADG_TRIANGLE | PADG_CIRCLE)) {
        sFrPick = 0;
        Snd_PlaySe(1, 2);
    } else if ((pr & PADG_CROSS) && n > 0) {
        char msg[96];
        const char *nick = f.friends[idx[sFrPickCur]].nick;
        sprintf(msg, "{\"t\":\"partyLobby\",\"code\":\"%.5s\",\"nick\":\"%.16s\"}", sFrPickCode, nick);
        if (Port_Hub_SendJson(msg) > 0) {
            Om_NickLine(sFrPickSaid, 160, "The code went to", nick, ".");
            Snd_PlaySe(1, 1);
            Port_OnlineProfile_TestSay("lobby: the code sent to a friend", 1);
        } else {
            Ps_Copy(sFrPickSaid, "Not connected to the online service.", 160);
            Snd_PlaySe(1, 7);
        }
        sFrPickSaidT = 180;
    } else if (pr & PADG_CROSS) {
        Snd_PlaySe(1, 7);
    }
}
/* the Hub's answers to the lobby's code to a friend (its errors) */
static void OmFr_HubEvent(const PortHubEvent *e) {
    if (e->kind == PORT_HUB_EV_ERROR && (strcmp(e->word, "not_friend_online") == 0 || strcmp(e->word, "party_lobby_wait") == 0)) {
        /* (limites13: 10 a second and 100 an hour per account, 5 s to the same friend; past the hour's, "hour":true) */
        Ps_Copy(sFrPickSaid, strcmp(e->word, "not_friend_online") == 0 ? "That friend is not in Dragon Online any more."
                             : strstr(e->text, "\"hour\":true") != NULL ? "You sent many lobby invitations in the last hour. Try again later."
                                                                       : "Wait a few seconds before sending it again.", 160);
        sFrPickSaidT = 180;
    }
}

/* ---------------------------------------------------------------------------------------------- the test driver */
/* (testing) the script's waits: a N friends, b N received, d N sent, y a friend notice shown (1) / not (0), z the first
   friend's presence N (PORT_FR_*), P the last action's state N (PORT_FR_ACT_*). Codes 800 + 20 * kind + N. */
static s32 OmFr_ScriptDone(s32 u) {
    PortFriends f;
    s32 kind = (u - 800) / 20, n = (u - 800) % 20;
    Port_Friends_Get(&f);
    if (kind < 3 && f.state != PORT_FR_READY) {
        return 0;
    }
    switch (kind) {
    case 0: return f.nFriends == n;
    case 1: return f.nIn == n;
    case 2: return f.nOut == n;
    case 3: return OmFr_NoticeOn() == n;
    case 4: return f.nFriends > 0 && f.friends[0].presence == n;
    default: return f.act == n;
    }
}
static void OmFr_ScriptCursor(s32 n) {
    sFrCur = n;
}
static s32 OmFr_ScriptKind(char op) {
    return op == 'a' ? 0 : op == 'b' ? 1 : op == 'd' ? 2 : op == 'y' ? 3 : op == 'z' ? 4 : op == 'P' ? 5 : -1;
}
#endif
