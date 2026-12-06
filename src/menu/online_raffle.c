/*
 * PC only (part sorteo15): Dragon Online's weekly draw (SORTEO_SEMANAL_ESPECIFICACION.md; the owner's decisions of
 * 2026-12-04). This file is PART OF src/menu/online_menu.c (OM_RF_INSIDE: included before online_prof.c), so it draws
 * with the same pieces and shares its state. Compiled alone it is empty.
 *
 *  - The first page's top row (the Zeni's row, left of the TV's place; mock tv_ui_recon_datos\maqueta_menu_16x9_tv_R1_
 *    sorteo_R2.png): the font's R2 icon, the golden coupon (tbo/ui/raffle.png, TBO_RAFFLE: the port's own art, drawn with
 *    room for its glow) and "No. 17"; without a number this week, the season's wins "3/5" (or "--") dimmed. Only signed
 *    in and with the draw on (gs/online_raffle.c: GET /tagteam/me/raffle).
 *  - R2 on the first page opens the help (OM_RAFFLE, as Ranked > Rules: 2 pages, Left / Right, Triangle or R2 back).
 *  - The last draw's notice at the bottom left (won / not won, its text written by the backend), once per draw: START
 *    hides it and marks it seen on the server. Invitations, the partner's lobby and friend requests come first.
 *  - "You got your number": the short notice (toast) when a number appears after a ranked session.
 *  - Profile: the number at the top right of its window.
 */
#ifdef OM_RF_INSIDE
#include "../../port/src/gs/online_raffle.h"

#define OM_RF_PAGES 2
static s32 sRfPage PORT_HOST;

/* the draw is shown: signed in, the backend answered and the draw is on */
static s32 OmRf_On(const PortLoginStatus *st, const PortRaffleView *v) {
    return Om_SignedIn(st) && v->state == PORT_RAFFLE_READY;
}

/* "No. 17" (Spanish "Nro. 17") */
static void OmRf_NumText(char *out, s32 max, s32 n) {
    char u[16];
    Ps_Copy(out, "No.", max);
    Ps_Cat(out, " ", max);
    Om_Num(u, n, 1, 0);
    Ps_Cat(out, u, max);
}

/* Once a frame (Om_Run): the answers, and the toast when a number just came. */
static void OmRf_Frame(void) {
    PortRaffleView v;
    Port_Raffle_Step();
    Port_Raffle_Get(&v);
    if (v.newNumber && v.state == PORT_RAFFLE_READY && v.number > 0) {
        char n[24];
        OmRf_NumText(n, 24, v.number);
        Om_ToastSet("You got your number for the weekly draw:", n, ".");
        sOmToastRaffle = 1;
        Port_Raffle_TakeNew();
        Snd_PlaySe(1, 1);
        Port_OnlineProfile_TestSay("weekly draw: number got (the toast), number", v.number);
    }
}

/* The first page's top row: R2, the coupon, the number (page x 224..330, y 8..38, the mock's place). */
static void OmRf_DrawTop(const PortLoginStatus *st) {
    PortRaffleView v;
    char t[32], u[16];
    Port_Raffle_Get(&v);
    if (!OmRf_On(st, &v)) {
        return;
    }
    /* (the owner, 2026-12-04: R2 and the coupon were too close) R2 a little left, the coupon a little right; the text ends by x 329:
       the room between it and the Zeni is the TV's ([R1] TV, part tv15) */
    Om_FsLine(221.0f, 16.0f, "{R2}", 0.6f, 0, 0);
    Ps_Icon(TBO_RAFFLE, 263.0f, 23.0f, 36.0f, 0x80);
    if (v.number > 0) {
        OmRf_NumText(t, 32, v.number);
        Ps_Text(280.0f, 13.0f, t, 0.7f, 49.0f, 0);
    } else if (v.wins < v.need) {
        Om_Num(t, v.wins, 1, 0);
        Ps_Cat(t, "/", 32);
        Om_Num(u, v.need, 1, 0);
        Ps_Cat(t, u, 32);
        Ps_Text(280.0f, 15.0f, t, 0.6f, 49.0f, 4);
    } else {
        Ps_CopyRaw(t, "--", 32);
        Ps_Text(280.0f, 15.0f, t, 0.6f, 49.0f, 4);
    }
}

/* R2 on the first page (online_menu.c's OM_HUB): the help. 1 = taken. */
static s32 OmRf_HubInput(Pad *pad, const PortLoginStatus *st) {
    PortRaffleView v;
    if (!(pad->gamePressed & PADG_R2)) {
        return 0;
    }
    Port_Raffle_Get(&v);
    if (!OmRf_On(st, &v)) {
        return 0;
    }
    pad->gamePressed &= ~(u32)PADG_R2;
    sRfPage = 0;
    sOmPage = OM_RAFFLE;
    Snd_PlaySe(1, 1);
    Port_OnlineProfile_TestSay("weekly draw: R2, the help", 1);
    return 1;
}

/* one paragraph translated on its own (a translated line is at most 511 bytes), after the others */
static void OmRf_Para(char *body, const char *s) {
    char t[512];
    Ps_Copy(t, s, 512);
    if (body[0] != 0) {
        Ps_Cat(body, "|", 1000);
    }
    Ps_Cat(body, t, 1000);
}

static void OmRf_Text(s32 pg, char *title, char *body) {
    PortRaffleView v;
    char t[200], u[24];
    Port_Raffle_Get(&v);
    body[0] = 0;
    if (pg == 0) {
        Ps_Copy(title, "WEEKLY DRAW", 60);
        OmRf_Para(body, "Every week the prizes the owner chooses from the shop (skins and accessories) are drawn among the players with a draw number.");
        OmRf_Para(body, "How to get your number: win a Ranked fight that lasts at least 1 minute, without surrendering or leaving. You need at least 5 Ranked wins in the season (the one that gives you the number counts).");
        OmRf_Para(body, "One number per draw: winning more fights does not give you more numbers.");
        OmRf_Para(body, "The draw is on Sunday at 20:00 (Argentina time). Then every number is deleted: your first Ranked win after the draw gives you a new number for the next one.");
        OmRf_Para(body, "The prizes go straight to the winner's inventory (a prize he already has is paid in Zeni) and the winner is published in BTLeague's News. The 5 wins start again with each season.");
        return;
    }
    Ps_Copy(title, "YOUR NUMBER", 60);
    if (v.number > 0) {
        Ps_Copy(t, "Your number this week:", 200);
        Ps_Cat(t, " ", 200);
        OmRf_NumText(u, 24, v.number);
        Ps_Cat(t, u, 200);
        Ps_Cat(t, ".", 200);
        Ps_Cat(body, t, 1000);
    } else if (v.wins < v.need) {
        Ps_Copy(t, "Valid Ranked wins this season:", 200);
        Ps_Cat(t, " ", 200);
        Om_Num(u, v.wins, 1, 0);
        Ps_Cat(t, u, 200);
        Ps_Cat(t, " / ", 200);
        Om_Num(u, v.need, 1, 0);
        Ps_Cat(t, u, 200);
        Ps_Cat(t, ".", 200);
        Ps_Cat(body, t, 1000);
        OmRf_Para(body, "When you reach them, your next Ranked win gives you your number.");
    } else {
        OmRf_Para(body, "You have no number this week yet: win a Ranked fight to get one.");
    }
    if (v.drawIn >= 0) {
        s32 d = v.drawIn / 86400, h = (v.drawIn % 86400) / 3600, m = (v.drawIn % 3600) / 60;
        Ps_Copy(t, "Next draw in:", 200);
        Ps_Cat(t, " ", 200);
        if (d > 0) {
            Om_Num(u, d, 1, 0);
            Ps_Cat(t, u, 200);
            Ps_Cat(t, " d ", 200);
        }
        Om_Num(u, h, 1, 0);
        Ps_Cat(t, u, 200);
        Ps_Cat(t, " h ", 200);
        Om_Num(u, m, 1, 0);
        Ps_Cat(t, u, 200);
        Ps_Cat(t, " min.", 200);
        Ps_Cat(body, "|", 1000);
        Ps_Cat(body, t, 1000);
    }
    OmRf_Para(body, "Fights that do not count: Quick Match and Lobby, fights shorter than 1 minute, fights where a copy of the game did not agree with the others, and fights the online service flagged as suspicious.");
}

static void OmRf_Draw(void) {
    /* (the owner, 2026-12-04: the small letter made ':' and '.' look like ';' and ',') as large as fits: 0.62 first */
    f32 l = 16.0f, sc = 0.62f, st = 17.0f;
    char title[60], body[1000], t[40], u[12];
    s32 pg = sRfPage < 0 ? 0 : sRfPage >= OM_RF_PAGES ? OM_RF_PAGES - 1 : sRfPage;
    Om_FullPanel(l);
    OmRf_Text(pg, title, body);
    Ps_Icon(TBO_RAFFLE, l + 40.0f, 74.0f, 40.0f, 0x80);
    Ps_Text(l + 62.0f, 70.0f, title, 0.62f, 300.0f, 2);
    sOmFsDry = 1;
    if ((f32)Om_FsBox(body, l + 26.0f, 0.0f, 512.0f - l - 26.0f, sc, st, 0) * st > 206.0f) {
        sc = 0.55f;
        st = 15.0f;
    }
    if ((f32)Om_FsBox(body, l + 26.0f, 0.0f, 512.0f - l - 26.0f, sc, st, 0) * st > 206.0f) {
        sc = 0.5f;
        st = 13.5f;
        if ((f32)Om_FsBox(body, l + 26.0f, 0.0f, 512.0f - l - 26.0f, sc, st, 0) * st > 206.0f) {
            sc = 0.45f;
            st = 12.0f;
        }
    }
    sOmFsDry = 0;
    Om_FsBox(body, l + 26.0f, 96.0f, 512.0f - l - 26.0f, sc, st, 0);
    Ps_Copy(t, "Page", 40);
    Ps_Cat(t, " ", 40);
    Om_Num(u, pg + 1, 1, 0);
    Ps_Cat(t, u, 40);
    Ps_Cat(t, " / ", 40);
    Om_Num(u, OM_RF_PAGES, 1, 0);
    Ps_Cat(t, u, 40);
    Ps_Align(2);
    Ps_Text(512.0f - l - 22.0f, 310.0f, t, 0.5f, 160.0f, 3);
    Ps_Align(0);
}

static void OmRf_Input(Pad *pad) {
    s32 side = Ps_Side();
    if (side != 0) {
        sRfPage = (sRfPage + side + OM_RF_PAGES) % OM_RF_PAGES;
        Snd_PlaySe(1, 0);
    } else if (pad->gamePressed & (PADG_TRIANGLE | PADG_R2)) {
        pad->gamePressed &= ~(u32)PADG_R2;
        sOmPage = OM_HUB;
        Snd_PlaySe(1, 2);
    }
}

static void OmRf_Help(char *out) {
    Ps_CopyRaw(out, "How the weekly draw works. {LR} page. {T} back.", 400);
}

/* ------------------------------------------------------------------ the last draw's notice (bottom left) */
static s32 OmRf_NoticeOn(void) {
    PortRaffleView v;
    Port_Raffle_Get(&v);
    return v.state == PORT_RAFFLE_READY && v.hasNotice;
}

static void OmRf_NoticeDraw(void) {
    PortRaffleView v;
    f32 l = Ps_Left(), x0 = l + 8.0f, x1 = l + 250.0f, y0;
    char t[200], a[40];
    s32 lines;
    Port_Raffle_Get(&v);
    sOmFsDry = 1; /* (as tall as its text: the backend writes it) */
    lines = Om_FsBox(v.notice, x0 + 12.0f, 0.0f, x1 - 12.0f, 0.46f, 12.0f, 0);
    sOmFsDry = 0;
    lines = lines < 2 ? 2 : lines > 9 ? 9 : lines;
    y0 = OM_NOTE_Y1 - 26.0f - 12.0f * (f32)lines - 22.0f;
    Om_Panel9(x0, y0, x1, OM_NOTE_Y1, 0x78);
    Ps_CopyRaw(t, v.noticeWon ? "You won the weekly draw!" : "Weekly draw", 200);
    Om_Row(x0 + 12.0f, y0 + 14.0f, t, 0.62f, x1 - x0 - 24.0f, 1);
    Om_FsBox(v.notice, x0 + 12.0f, y0 + 26.0f, x1 - 12.0f, 0.46f, 12.0f, 0);
    Ps_Copy(a, "OK", 40);
    Ps_CopyRaw(t, "{ST} ", 200);
    Ps_Cat(t, a, 200);
    Om_FsLine(x0 + 12.0f, OM_NOTE_Y1 - 19.0f, t, 0.55f, 0, 0);
}

/* START on the notice: hidden, marked seen. 1 = taken. */
static s32 OmRf_NoticeInput(Pad *pad) {
    if (!OmRf_NoticeOn() || !(pad->gamePressed & PADG_START)) {
        return 0;
    }
    pad->gamePressed &= ~(u32)PADG_START;
    Port_Raffle_Seen();
    Snd_PlaySe(1, 1);
    Port_OnlineProfile_TestSay("weekly draw: the notice read (START)", 1);
    return 1;
}

/* Profile: the number at the top right of its window (right-aligned at xr, its middle at y). */
static void OmRf_ProfileLine(const PortLoginStatus *st, f32 xr, f32 y) {
    PortRaffleView v;
    char t[40];
    f32 w;
    Port_Raffle_Get(&v);
    if (!OmRf_On(st, &v) || v.number <= 0) {
        return;
    }
    OmRf_NumText(t, 40, v.number);
    w = Ps_TextWidth(t, 0.55f);
    Ps_Align(2);
    Ps_Text(xr, Ps_TextTop(y, 0.55f), t, 0.55f, 80.0f, 0);
    Ps_Align(0);
    Ps_Icon(TBO_RAFFLE, xr - w - 14.0f, y, 30.0f, 0x80);
}

/* (testing) QN: wait for 1 the draw's answer, 2 its notice shown, 3 a number this week, 0 the notice gone */
static s32 OmRf_ScriptDone(s32 n) {
    PortRaffleView v;
    Port_Raffle_Get(&v);
    return n == 1 ? v.state == PORT_RAFFLE_READY || v.state == PORT_RAFFLE_OFF
         : n == 2 ? v.state == PORT_RAFFLE_READY && v.hasNotice
         : n == 3 ? v.number > 0
                  : !v.hasNotice;
}
#endif
