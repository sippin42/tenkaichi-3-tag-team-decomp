#include "common.h"
#include "menu/menu_a.h"
#include "menu/menu_e.h"
#include "sys/pad.h"
#include "menu/port_screen.h"
#include "menu/port_shop.h"

#ifdef PORT
/*
 * PC only (parts G1, G2, G3 of the shop client, SHOP_CLIENT_RECON.md section 4): the online menu's Shop, Inventory and
 * Customize pages and the item view with Square, with REAL data (port/src/gs/net_shop.c: the backend's /tagteam/me/shop,
 * /me/inventory, /me/loadout, the purchase and Customize's Save). The drawing is the approved mock's (branch p290m,
 * src/menu/port_screen.c P257_DrawShop / P257_DrawInventory / the Customize rows / the view page, parts 271m to 293m),
 * with the online menu's own pieces (src/menu/online_menu.c PortOm_*): the Versus Menu's window, Ultimate Training's
 * pills, Ultimate Battle's ladybug, the Zeni card of Evolution Z's shop, the game's font and button icons.
 *
 *  - Shop: this season's shop as cards, 4 across and 2 rows seen at a time, Accessories / Skins (L1 / R1); each card
 *    its picture (the item's preview, part G4), name, quality in its colour (Common, Rare, Special, Epic, Legendary),
 *    price in online Zeni (a sale: the normal price struck through and the sale's), or "Owned". Cross buys (asks first;
 *    the purchase is the server's, idempotent: a retry never charges twice); the server's refusals in plain words.
 *    A developer account sees everything as its own.
 *  - Inventory: what the account owns (a wrist pair once: "Wrists (pair)"), its part or character, quality, how many
 *    characters wear it; Cross opens Customize on it, Square the view.
 *  - Customize: a character (Left / Right), its costume, the costume's skin and one accessory per part (Head, Face,
 *    Neck, Back, Left wrist, Right wrist, Waist; a wrist pair can go on one wrist or both), only owned items that fit
 *    (allowChars / denyChars). The changes are uploaded with Save (PUT /tagteam/me/loadout: what the other three see in a
 *    fight comes from the server); leaving with changes asks: save, discard or keep editing.
 *  - The view (Square): the item's character (a skin) or the character being dressed / the favourite (an accessory)
 *    on the model, its picture and its details. The model wearing it needs the cosmetics manager (part T3): until it
 *    registers its 3D hook (net_shop.h PortShop_Set3D), the page says the piece is not on the model yet.
 *
 * The lines are English and go through the translation file (whole lines as drawn: Ps_Text / PortOm_Row; Ps_Copy for a
 * line put together). The items' names come from the server in the game's language (es / en) and are never
 * translated. Nothing here is the game's state (every variable PORT_HOST). The game's code has 32-bit pointers: no
 * table of pointers to strings, no printf of a string.
 */
#include "menu/tbo_art.h"
#include "menu/tbo_card.h"
#include "../../port/src/port_host.h"
#define PORT_SHOP_GAME_SIDE
#include "../../port/src/gs/net_shop.h"

extern long Port_GameFileSize(int id);
extern void Ps_CardFit(s32 id, f32 x0, f32 y0, f32 x1, f32 y1, s32 alpha); /* src/menu/port_cards.c */
extern int printf(const char *, ...);
extern s32 Port_View4SelObjId(s32 q);         /* menu_h_b.c (part G3) */
extern void Bt3Acc_MenuObject(int id);        /* port/src/bt3_accessory.c (part G3) */

enum { PS_SHOP, PS_INV, PS_CUST, PS_VIEW };
enum { PP_NONE, PP_BUY, PP_BUYING, PP_INFO, PP_LEAVE, PP_SAVING, PP_BUNDLE };
enum { PI_NOZENI, PI_DEV, PI_OWNED, PI_OWNEDALL };
#define PS_TAB_BUNDLES 2 /* (bundles) the Shop's third tab */
#define PS_COLS 4
#define PS_CUST_ROWS (3 + PSHOP_PARTS + 1) /* Character, Costume, Skin, the 7 parts, Save */
#define PS_CUST_SAVE (PS_CUST_ROWS - 1)
#define PS_CHOICES 96

static const char kPsRarity[5][12] = { "Common", "Rare", "Special", "Epic", "Legendary" };
static const char kPsPart[PSHOP_PARTS + 1][16] = { "Head", "Face", "Neck", "On the back", "Left wrist", "Right wrist", "Waist", "Wrists (pair)" };

static s32 sPg PORT_HOST, sPop PORT_HOST, sPopArg PORT_HOST, sFrom PORT_HOST;
static s32 sShopTab PORT_HOST, sShopCur PORT_HOST, sInvTab PORT_HOST, sInvCur PORT_HOST;
static s32 sCustRow PORT_HOST, sCustChar PORT_HOST = -1, sCustCos PORT_HOST, sCustLeave PORT_HOST;
static s32 sFavLook PORT_HOST; /* (part menus12) the profile's favourite look: costume 0..3, + 4 battle-damaged */
static s32 sViewThing PORT_HOST = -1, sViewChara PORT_HOST, sViewCos PORT_HOST, sViewOwned PORT_HOST;
static s32 sFav PORT_HOST = -1, sFrames PORT_HOST;
static s32 sBuyThing PORT_HOST = -1, sBuyPrice PORT_HOST, sBuyBundle PORT_HOST = -1;

/* ---------------------------------------------------------------------------------------------- small pieces */
/* A quality's name in its colour (the mock's: white, green, cyan, purple, orange). */
static void Psh_Rarity(f32 x, f32 y, s32 rar, f32 scale, f32 width) {
    char t[16];
    if (rar < 0 || rar > 4) {
        rar = 0;
    }
    Ps_CopyRaw(t, kPsRarity[rar], 16);
    if (rar == PSHOP_EPIC) {
        Ps_TextEx(x, y, t, scale, width, Ps_Rgba(0xF4, 0xE0, 0xFF, 0x80), Ps_Rgba(0xC0, 0x78, 0xFF, 0x80), Ps_Rgba(0x30, 0x08, 0x50, 0x80));
    } else if (rar == PSHOP_LEGENDARY) {
        Ps_TextEx(x, y, t, scale, width, Ps_Rgba(0xFF, 0xDC, 0xB8, 0x80), Ps_Rgba(0xD8, 0x80, 0x40, 0x80), Ps_Rgba(0x48, 0x1C, 0x04, 0x80));
    } else {
        Ps_Text(x, y, t, scale, width, rar == PSHOP_RARE ? 5 : rar == PSHOP_SPECIAL ? 3 : 0);
    }
}

/* "accessory" / "skin" / a part's name, translated */
static void Psh_PartName(s32 part, char *out, s32 max) {
    char t[16];
    Ps_CopyRaw(t, kPsPart[part >= 0 && part <= PSHOP_PAIR ? part : 0], 16);
    Ps_Copy(out, t, max);
}

/* a character's name (the translation file's, as Train While Waiting's list) */
static void Psh_Chara(s32 chara, char *out, s32 max) {
    char t[48];
    PortShop_CharaName(chara, t, 48);
    Ps_Copy(out, t[0] != 0 ? t : "?", max);
}

/* a time left as "12 d 4 h" / "5 h 20 min" / "40 min" */
static void Psh_Left(s32 sec, char *out, s32 max) {
    char n[16];
    s32 d = sec / 86400, h = (sec / 3600) % 24, m = (sec / 60) % 60;
    out[0] = 0;
    if (d > 0) {
        PortOm_Num(n, d, 1, 0);
        Ps_Cat(out, n, max);
        Ps_Cat(out, " d ", max);
        PortOm_Num(n, h, 1, 0);
        Ps_Cat(out, n, max);
        Ps_Cat(out, " h", max);
    } else if (h > 0) {
        PortOm_Num(n, h, 1, 0);
        Ps_Cat(out, n, max);
        Ps_Cat(out, " h ", max);
        PortOm_Num(n, m, 1, 0);
        Ps_Cat(out, n, max);
        Ps_Cat(out, " min", max);
    } else {
        PortOm_Num(n, m > 0 ? m : 1, 1, 0);
        Ps_Cat(out, n, max);
        Ps_Cat(out, " min", max);
    }
}

/* How many costumes the character has on the disc (1 to 4: an empty pack is a costume it does not have). */
static s32 Psh_Costumes(s32 chara) {
    s32 l, n = 1;
    for (l = 1; l < 4; l++) {
        if (Port_GameFileSize(chara * 10 + l + 0x590) >= 0x800) {
            n = l + 1;
        }
    }
    return n;
}

/* the page in the middle of the screen (the shop's, as the ranking's) */
static void Psh_LoadingLine(const PortShopView *v, s32 state, f32 x, f32 y, f32 width) {
    char t[200];
    t[0] = 0;
    if (state == PSHOP_LOADING || state == PSHOP_NONE) {
        Ps_Copy(t, v->waking > 0 ? "The online service is waking up (this can take up to a minute)..." : "Loading...", 200);
    } else if (state == PSHOP_FAILED) {
        Ps_Copy(t, v->error == PSHOP_R_SIGNIN ? "Your session is not valid any more. Sign in again in Profile."
                   : v->error == PSHOP_R_BANNED ? "This account is suspended."
                   : v->error == PSHOP_R_RATE ? "Too many requests. Wait a moment and try again."
                   : v->error == PSHOP_R_NET || v->error == PSHOP_R_ASLEEP ? "Could not reach the online service. Check your internet connection. {X} try again."
                                                                            : "The online service had a problem. {X} try again.",
                200);
    }
    if (t[0] != 0) {
        PortOm_FsBox(t, x, y, x + width, 0.6f, 17.0f, 0);
    }
}

/* The online Zeni with the shop's card, at (x, mid), left aligned. */
static f32 Psh_Price(f32 x, f32 mid, s32 v, f32 scale, s32 style) {
    char t[20];
    PortOm_Num(t, v, 1, 1);
    PortOm_Zeni(x, mid - 6.0f, x + 11.0f, mid + 6.0f);
    Ps_Text(x + 14.0f, Ps_TextTop(mid, scale), t, scale, 80.0f, style);
    return 14.0f + Ps_TextWidth(t, scale);
}

/* (part menus12; the owner: "limitar el maximo del nombre que se muestra sino queda muy apretado los nombres largos") a
   server's name cut to fit `width` at `scale` with "..." (whole letters: a 2- or 3-byte UTF-8 letter goes out whole),
   never squeezed */
static void Psh_Fit(char *t, f32 scale, f32 width) {
    s32 n = Ps_Len(t); /* (t holds 80 or more: n + 3 always fits) */
    if (Ps_TextWidth(t, scale) <= width) {
        return;
    }
    n = n > 72 ? 72 : n;
    while (n > 0) {
        n--;
        while (n > 0 && ((u8)t[n] & 0xC0) == 0x80) { /* (back to the start of a letter) */
            n--;
        }
        while (n > 0 && t[n - 1] == ' ') {
            n--;
        }
        t[n] = 0;
        t[n] = (char)46;
        t[n + 1] = (char)46;
        t[n + 2] = (char)46;
        t[n + 3] = 0;
        if (Ps_TextWidth(t, scale) <= width) {
            return;
        }
        t[n] = 0;
    }
}

/* ---------------------------------------------------------------------------------------------------- Shop */
static void Psh_Tabs(f32 x0, f32 x1, f32 y, s32 tab, s32 tabs) {
    f32 w = (x1 - x0 + 8.0f) / (f32)tabs;
    s32 i;
    for (i = 0; i < tabs; i++) {
        PortOm_Pill(x0 + (f32)i * w, x0 + (f32)(i + 1) * w - 8.0f, y, 9.0f, tab == i, 0x80);
    }
    Ps_Align(1);
    Ps_Text(x0 + 0.5f * w - 4.0f, Ps_TextTop(y, 0.5f), "Accessories", 0.5f, w - 20.0f, 0);
    Ps_Text(x0 + 1.5f * w - 4.0f, Ps_TextTop(y, 0.5f), "Skins", 0.5f, w - 20.0f, 0);
    if (tabs > 2) {
        Ps_Text(x0 + 2.5f * w - 4.0f, Ps_TextTop(y, 0.5f), "Bundles", 0.5f, w - 20.0f, 0);
    }
    Ps_Align(0);
}

/* (bundles) a card's numbers for a bundle: the items bought one by one today struck through, the price for this player
   (what he lacks), "Owned" when he has everything */
static s32 Psh_ShopEntry(s32 tab, s32 k, PortShopEntry *e, s32 *items) {
    PortShopBundle b;
    *items = -1;
    if (tab != PS_TAB_BUNDLES) {
        return PortShop_Entry(tab, k, e);
    }
    if (!PortShop_Bundle(k, &b)) {
        return 0;
    }
    e->thing = b.thing;
    e->price = b.itemsPriceNow;
    e->effective = b.yourPrice;
    e->salePrice = b.yourPrice < b.itemsPriceNow ? b.yourPrice : -1;
    e->saleLeft = b.endsLeft;
    e->featured = b.featured;
    e->owned = b.ownedAll;
    *items = b.n;
    return 1;
}

static s32 Psh_ShopCount(s32 tab) {
    return tab == PS_TAB_BUNDLES ? PortShop_BundleCount() : PortShop_Count(tab);
}

/* (part menus12; the owner, 2026-11-29: the cards "sin el corte de la izquierda ... una textura totalmente redonda", "el
   precio ... y las ofertas ... no tan pegadas al borde de abajo", "cambiarle los colores al fondo y a las tarjetitas a
   otros 2 que peguen entre si") the shop's own window (TBO_KIT_WINDOW_SHOP: the kit's window in the look's colour) under
   the full pages' veil, and the cards: a box round all round (TBO_KIT_CARD, port/tools/card_art.py) in the look's other
   colour (BT3_SHOP_LOOK: port/src/gs/gs_draw.c), its lines higher so the price has room under it. */
#define PSH_CARD_TOP 104.0f /* the first row's top (was 106) */
#define PSH_CARD_H 110.0f   /* a card's height (was 108; two rows end at 328, the window at 332) */
static void Psh_FullPanel(f32 p) {
    f32 l = Ps_Left();
    Ps_Rect(l, 56.0f, 512.0f - l, 448.0f, Ps_Rgba(0, 0, 0, 0x50), Ps_Rgba(0, 0, 0, 0x50));
    Ps_Panel(TBO_KIT_WINDOW_SHOP, p + 8.0f, 60.0f, 512.0f - p - 8.0f, 332.0f, 0x80);
}

static void Psh_DrawShop(const PortShopView *v) {
    f32 l = 64.0f, x0 = l + 8.0f, x1 = 512.0f - l - 8.0f;
    f32 cw = (x1 - x0 - 16.0f - 6.0f * (PS_COLS - 1)) / PS_COLS, ch = PSH_CARD_H;
    s32 n = Psh_ShopCount(sShopTab), k, top, rows = (n + PS_COLS - 1) / PS_COLS;
    char t[80], u[40];
    Psh_FullPanel(l);
    /* the heading: the season and its time left (the server's clock); a developer account says so */
    if (v->season > 0) {
        Ps_CopyRaw(t, v->seasonName, 80);
        Ps_Text(x0 + 12.0f, 66.0f, t, 0.6f, 160.0f, 2);
    } else if (v->shop == PSHOP_READY) {
        Ps_Text(x0 + 12.0f, 66.0f, "No season right now", 0.6f, 160.0f, 4);
    }
    Ps_Align(2);
    if (v->dev) {
        Ps_Text(x1 - 12.0f, 69.0f, "Developer account: everything unlocked", 0.42f, 200.0f, 5);
    } else if (v->seasonLeft >= 0) {
        Ps_Copy(t, "Ends in", 80);
        Ps_Cat(t, " ", 80);
        Psh_Left(v->seasonLeft, u, 40);
        Ps_Cat(t, u, 80);
        Ps_Text(x1 - 12.0f, 69.0f, t, 0.42f, 160.0f, 4);
    }
    Ps_Align(0);
    Psh_Tabs(x0 + 30.0f, x1 - 30.0f, 92.0f, sShopTab, 3);
    if (n == 0) {
        if (v->shop == PSHOP_READY) {
            Ps_Align(1);
            Ps_Text(256.0f, 190.0f, sShopTab == 0 ? "No accessories in this season's shop." : sShopTab == 1 ? "No skins in this season's shop." : "No bundles in this season's shop.",
                    0.55f, 300.0f, 4);
            Ps_Align(0);
        } else {
            Psh_LoadingLine(v, v->shop, x0 + 24.0f, 150.0f, x1 - x0 - 48.0f);
        }
        return;
    }
    if (sShopCur >= n) {
        sShopCur = n - 1;
    }
    top = sShopCur / PS_COLS - 1; /* (the chosen card's row is the second one shown, when it can) */
    if (top > rows - 2) {
        top = rows - 2;
    }
    if (top < 0) {
        top = 0;
    }
    for (k = top * PS_COLS; k < n && k < (top + 2) * PS_COLS; k++) {
        f32 cx = x0 + 8.0f + (f32)(k % PS_COLS) * (cw + 6.0f), cy = PSH_CARD_TOP + (f32)(k / PS_COLS - top) * (ch + 4.0f);
        f32 iw = 54.0f * 0.857f, ix = cx + (cw - iw) * 0.5f;
        s32 on = k == sShopCur, card, items;
        f32 yName = cy + 68.0f, yRar = cy + 81.0f, yPrice = cy + 94.0f; /* (was 76 / 89 / 101 of 108: now 16 over the bottom) */
        PortShopEntry e;
        PortShopThing th;
        if (!Psh_ShopEntry(sShopTab, k, &e, &items) || !PortShop_Thing(e.thing, &th)) {
            continue;
        }
        Ps_Panel(TBO_KIT_CARD, cx, cy, cx + cw, cy + ch, on ? 0x80 : 0x6C);
        card = PortShop_Card(e.thing);
        if (card >= 0) {
            Ps_CardFit(card, ix - 6.0f, cy + 7.0f, ix + iw + 6.0f, cy + 59.0f, 0x80);
        }
        PortOm_Pill(cx + 5.0f, cx + cw - 5.0f, yName, 8.5f, on, 0x80);
        Ps_Align(1);
        Ps_CopyRaw(t, th.name, 80);
        Psh_Fit(t, 0.46f, cw - 20.0f); /* (part menus12: long names cut with "...", not squeezed) */
        Ps_TextEx(cx + cw * 0.5f, Ps_TextTop(yName, 0.46f), t, 0.46f, cw - 14.0f, Ps_Rgba(0xFF, 0xFF, 0xFF, 0x80),
                  Ps_Rgba(0xE4, 0xD8, 0xFF, 0x80), Ps_Rgba(0x40, 0x14, 0x64, 0x80)); /* (a server's name: never looked up) */
        if (items >= 0) { /* (a bundle has no quality: how many items it has) */
            char nb[12];
            PortOm_Num(nb, items, 1, 0);
            Ps_Copy(u, "items", 40);
            Ps_CopyRaw(t, nb, 80);
            Ps_Cat(t, " ", 80);
            Ps_Cat(t, u, 80);
            Ps_Text(cx + cw * 0.5f, Ps_TextTop(yRar, 0.42f), t, 0.42f, cw - 8.0f, 3);
        } else {
            Psh_Rarity(cx + cw * 0.5f, Ps_TextTop(yRar, 0.42f), th.rarity, 0.42f, cw - 8.0f);
        }
        if (e.owned) {
            Ps_Text(cx + cw * 0.5f, Ps_TextTop(yPrice, 0.46f), "Owned", 0.46f, cw - 8.0f, 5);
            Ps_Align(0);
        } else {
            s32 poor = v->hasBalance && e.effective > v->balance;
            Ps_Align(0);
            if (e.salePrice >= 0) { /* a sale: the normal price struck through, then the sale's */
                f32 w0, w1, px;
                PortOm_Num(t, e.price, 1, 1);
                w0 = Ps_TextWidth(t, 0.38f);
                PortOm_Num(u, e.effective, 1, 1);
                w1 = Ps_TextWidth(u, 0.46f);
                px = cx + (cw - (w0 + 6.0f + 14.0f + w1)) * 0.5f;
                Ps_Text(px, Ps_TextTop(yPrice, 0.38f), t, 0.38f, 40.0f, 4);
                Ps_Rect(px - 1.0f, yPrice - 0.5f, px + w0 + 1.0f, yPrice + 1.0f, Ps_Rgba(0xFF, 0x50, 0x40, 0x80), Ps_Rgba(0xFF, 0x50, 0x40, 0x80));
                Psh_Price(px + w0 + 6.0f, yPrice, e.effective, 0.46f, poor ? 4 : 5);
            } else {
                f32 pw;
                PortOm_Num(t, e.effective, 1, 1);
                pw = Ps_TextWidth(t, 0.46f) + 14.0f;
                Psh_Price(cx + (cw - pw) * 0.5f, yPrice, e.effective, 0.46f, poor ? 4 : 1);
            }
        }
        if (on) { /* the ladybug on the chosen card's corner */
            PortOm_Bug(cx - 6.0f, cy - 6.0f, cx + 22.0f, cy + 22.0f);
        }
    }
    Ps_Align(1); /* more rows above / below */
    if (top > 0) {
        Ps_Text(256.0f, 98.0f, "^", 0.6f, 0.0f, 1);
    }
    if (top + 2 < rows) {
        Ps_Text(256.0f, 325.0f, "v", 0.6f, 0.0f, 1);
    }
    Ps_Align(0);
}

/* ---------------------------------------------------------------------------------------------------- Inventory */
static f32 Psh_SidePanel(void) {
    f32 p = Ps_Left() * 0.25f + 8.0f; /* (the mock's side window at the left, the model at the right) */
    Ps_Panel(TBO_KIT_WINDOW, p, 60.0f, 300.0f, 332.0f, 0x80);
    return p;
}

static void Psh_DrawInventory(const PortShopView *v) {
    s32 n = PortShop_InvCount(sInvTab), i, top = 0, shown = 6;
    f32 x0 = Psh_SidePanel(), x1 = 300.0f;
    char t[80];
    Psh_Tabs(x0 + 14.0f, x1 - 14.0f, 78.0f, sInvTab, 2);
    if (sInvCur >= n) {
        sInvCur = n > 0 ? n - 1 : 0;
    }
    if (sInvCur > shown - 1) {
        top = sInvCur - shown + 1;
    }
    for (i = top; i < n && i < top + shown; i++) {
        f32 y = 112.0f + (f32)(i - top) * 36.0f;
        s32 on = i == sInvCur;
        PortOm_Pill(x0 + 6.0f, x1 - 6.0f, y, 15.0f, on, 0x80);
        if (on) {
            PortOm_Bug(x0 + 6.0f, y - 18.0f, x0 + 42.0f, y + 18.0f);
        }
    }
    for (i = top; i < n && i < top + shown; i++) {
        f32 y = 112.0f + (f32)(i - top) * 36.0f, w;
        s32 on = i == sInvCur, it = PortShop_InvAt(sInvTab, i), card;
        PortShopThing th;
        if (!PortShop_Thing(it, &th)) {
            continue;
        }
        /* the name, then (smaller) its part or character and how many characters wear it; the quality at the right,
           the item's picture before it */
        Ps_CopyRaw(t, th.name, 80);
        w = Ps_TextWidth(t, 0.55f);
        if (w > 120.0f) {
            w = 120.0f;
        }
        Ps_TextEx(x0 + 44.0f, Ps_TextTop(y - 5.0f, 0.55f), t, 0.55f, 120.0f, on ? Ps_Rgba(0xFF, 0xEC, 0xB8, 0x80) : Ps_Rgba(0xFF, 0xFF, 0xFF, 0x80),
                  on ? Ps_Rgba(0xFF, 0x94, 0x30, 0x80) : Ps_Rgba(0xE4, 0xD8, 0xFF, 0x80), on ? Ps_Rgba(0x5C, 0x24, 0x08, 0x80) : Ps_Rgba(0x40, 0x14, 0x64, 0x80));
        if (th.type == PSHOP_SKIN) {
            Psh_Chara(th.chara, t, 80);
        } else {
            Psh_PartName(th.part, t, 80);
        }
        Ps_Text(x0 + 46.0f, Ps_TextTop(y + 8.0f, 0.4f), t, 0.4f, 100.0f, on ? 0 : 4);
        if (th.worn > 0) {
            char u[40], nb[12];
            Ps_Copy(u, th.worn == 1 ? "Worn by 1" : "Worn by", 40);
            if (th.worn > 1) {
                PortOm_Num(nb, th.worn, 1, 0);
                Ps_Cat(u, " ", 40);
                Ps_Cat(u, nb, 40);
            }
            Ps_Text(x0 + 150.0f, Ps_TextTop(y + 8.0f, 0.4f), u, 0.4f, 60.0f, 5);
        }
        card = PortShop_Card(it);
        if (card >= 0) {
            Ps_CardFit(card, x1 - 98.0f, y - 14.0f, x1 - 66.0f, y + 14.0f, 0x80);
        }
        Ps_Align(2);
        Psh_Rarity(x1 - 14.0f, Ps_TextTop(y, 0.44f), th.rarity, 0.44f, 60.0f);
        Ps_Align(0);
        (void)w;
    }
    if (n == 0) {
        if (v->inv == PSHOP_READY) {
            PortOm_FsBox(sInvTab == 0 ? "No accessories yet: the Shop has this season's." : "No skins yet: the Shop has this season's.", x0 + 16.0f, 110.0f,
                         x1 - 12.0f, 0.55f, 16.0f, 0);
        } else {
            Psh_LoadingLine(v, v->inv, x0 + 16.0f, 110.0f, x1 - x0 - 28.0f);
        }
    }
    if (n > shown) {
        Ps_Align(1);
        if (top > 0) {
            Ps_Text((x0 + x1) * 0.5f, 92.0f, "^", 0.6f, 0.0f, 1);
        }
        if (top + shown < n) {
            Ps_Text((x0 + x1) * 0.5f, 318.0f, "v", 0.6f, 0.0f, 1);
        }
        Ps_Align(0);
    }
}

/* ---------------------------------------------------------------------------------------------------- Customize */
static void Psh_CustFix(void) {
    s32 n;
    if (sCustChar < 0 || sCustChar >= PSHOP_CHARAS) {
        sCustChar = sFav >= 0 && sFav < PSHOP_CHARAS ? sFav : 0;
    }
    n = Psh_Costumes(sCustChar);
    if (sCustCos >= n) {
        sCustCos = 0;
    }
}

/* the value of row i: "< text >" (the item's name never looked up; "None" and the character's name translated) */
static void Psh_CustVal(s32 i, char *out, s32 max, s32 *grey) {
    char t[80];
    *grey = 0;
    out[0] = 0;
    if (i == 0) {
        Psh_Chara(sCustChar, t, 80);
    } else if (i == 1) {
        PortOm_Num(t, sCustCos + 1, 1, 0);
    } else if (i < PS_CUST_SAVE) {
        s32 th = PortShop_CustGet(sCustChar, sCustCos, i - 2), ch[PS_CHOICES];
        PortShopThing x;
        if (th >= 0 && PortShop_Thing(th, &x)) {
            Ps_CopyRaw(t, x.name, 80);
        } else {
            Ps_Copy(t, "None", 80);
        }
        *grey = PortShop_CustChoices(sCustChar, sCustCos, i - 2, ch, PS_CHOICES) <= 1;
    } else {
        return;
    }
    Ps_CopyRaw(out, *grey ? "" : "< ", max);
    Ps_Cat(out, t, max);
    Ps_Cat(out, *grey ? "" : " >", max);
}

static void Psh_CustItem(s32 i, char *out) {
    if (i == 0) {
        Ps_Copy(out, "Character", 40);
    } else if (i == 1) {
        Ps_Copy(out, "Costume", 40);
    } else if (i == 2) {
        Ps_Copy(out, "Skin", 40);
    } else if (i < PS_CUST_SAVE) {
        Psh_PartName(i - 3, out, 40);
    } else {
        Ps_Copy(out, "Save", 40);
    }
}

static void Psh_DrawCustomize(const PortShopView *v) {
    f32 left = Ps_Left(), s = (512.0f - 2.0f * left) / 512.0f;
    f32 y0 = 84.0f, step = 22.5f, half = 10.0f, k = 0.56f, valR = left + 300.0f;
    s32 i, dirty = PortShop_CustDirty();
    char text[40], val[96];
    Psh_CustFix();
    for (i = 0; i < PS_CUST_ROWS; i++) { /* the pills, the ladybug: then the texts (no pill over an earlier row's letters) */
        f32 y = y0 + (f32)i * step;
        s32 on = i == sCustRow, locked = i == PS_CUST_SAVE && dirty == 0;
        PortOm_Pill(left + 6.0f * s, valR + 22.0f, y, half, on, locked ? 0x50 : 0x80);
        if (on) {
            PortOm_Bug(left + 8.0f * s, y - half - 5.0f, left + 8.0f * s + 2.0f * half + 10.0f, y + half + 5.0f);
        }
    }
    for (i = 0; i < PS_CUST_ROWS; i++) {
        f32 y = y0 + (f32)i * step;
        s32 on = i == sCustRow, grey, locked = i == PS_CUST_SAVE && dirty == 0;
        Psh_CustItem(i, text);
        PortOm_Row(left + 47.0f * s, y, text, k, 120.0f, on ? 1 : locked ? 4 : 0);
        Psh_CustVal(i, val, 96, &grey);
        if (val[0] != 0) {
            s32 changed = i >= 2 && i < PS_CUST_SAVE &&
                          PortShop_CustGet(sCustChar, sCustCos, i - 2) != PortShop_CustServer(sCustChar, sCustCos, i - 2);
            Ps_Align(2);
            Ps_TextEx(valR, Ps_TextTop(y, 0.62f), val, 0.62f, 150.0f,
                      grey ? Ps_Rgba(0xC8, 0xC8, 0xD4, 0x80) : changed ? Ps_Rgba(0xD8, 0xFF, 0xC0, 0x80) : Ps_Rgba(0xFF, 0xEC, 0xB8, 0x80),
                      grey ? Ps_Rgba(0x98, 0x98, 0xAC, 0x80) : changed ? Ps_Rgba(0x60, 0xE8, 0x50, 0x80) : Ps_Rgba(0xFF, 0x94, 0x30, 0x80),
                      grey ? Ps_Rgba(0x30, 0x30, 0x44, 0x80) : changed ? Ps_Rgba(0x08, 0x40, 0x10, 0x80) : Ps_Rgba(0x5C, 0x24, 0x08, 0x80));
            Ps_Align(0);
        } else if (i == PS_CUST_SAVE && dirty > 0) {
            char nb[12];
            Ps_Copy(val, dirty == 1 ? "1 character not saved" : "characters not saved", 96);
            if (dirty > 1) {
                char w[96];
                PortOm_Num(nb, dirty, 1, 0);
                Ps_CopyRaw(w, nb, 96);
                Ps_Cat(w, " ", 96);
                Ps_Cat(w, val, 96);
                Ps_CopyRaw(val, w, 96);
            }
            Ps_Align(2);
            Ps_Text(valR, Ps_TextTop(y, 0.5f), val, 0.5f, 150.0f, 5);
            Ps_Align(0);
        }
    }
    if (v->inv != PSHOP_READY || v->load != PSHOP_READY) {
        s32 st = v->inv == PSHOP_FAILED || v->load == PSHOP_FAILED ? PSHOP_FAILED : PSHOP_LOADING;
        Psh_LoadingLine(v, st, left + 20.0f, y0 + (f32)PS_CUST_ROWS * step - 4.0f, 280.0f);
    }
}

/* the model's note under its feet: what it wears and whether the model can show it yet */
static void Psh_ModelNote(s32 chara, s32 costume, s32 skin, const s32 *acc, s32 previewOnly) {
    s32 pct = 0, any = skin >= 0, p, st;
    for (p = 0; p < PSHOP_PARTS; p++) {
        any |= acc[p] >= 0;
    }
    st = PortShop_Wear(chara, costume, skin, (const int *)acc, previewOnly, (int *)&pct);
    if (!any) {
        return;
    }
    Ps_Align(1);
    if (st == PSHOP_3D_NONE) {
        Ps_Text(373.0f, 322.0f, "Not shown on the model yet: coming with an update.", 0.42f, 200.0f, 4);
    } else if (st == PSHOP_3D_LOADING) {
        char t[60], n[12];
        Ps_Copy(t, "Downloading...", 60);
        if (pct > 0) {
            PortOm_Num(n, pct, 1, 0);
            Ps_Cat(t, " ", 60);
            Ps_Cat(t, n, 60);
            Ps_Cat(t, "%", 60);
        }
        Ps_Text(373.0f, 322.0f, t, 0.45f, 200.0f, 4);
    } else if (st == PSHOP_3D_REJECTED) {
        Ps_Text(373.0f, 322.0f, "Not usable with your game data.", 0.45f, 200.0f, 4);
    } else if (st == PSHOP_3D_HIDDEN) {
        Ps_Text(373.0f, 322.0f, "Not shown on this character yet.", 0.45f, 200.0f, 4);
    }
    Ps_Align(0);
}

/* (fixb13) Customize shows the favourite in its saved costume: + 4 when that is its battle-damaged version (else 0) */
static s32 Psh_CustDmg(void) {
    return sCustChar >= 0 && sCustChar == sFav && sCustCos == (sFavLook & 3) && (sFavLook & 4) ? 4 : 0;
}

static void Psh_CustWear(s32 *skin, s32 *acc) {
    s32 p;
    *skin = PortShop_CustGet(sCustChar, sCustCos, 0);
    for (p = 0; p < PSHOP_PARTS; p++) {
        acc[p] = PortShop_CustGet(sCustChar, sCustCos, 1 + p);
    }
}

/* ---------------------------------------------------------------------------------------------------- the view (G3) */
/* Square on an item: its character (a skin: the skin's character and costume; an accessory: the character being
   dressed in Customize, else the favourite) on the model, what it wears there with this item on, its picture. */
static void Psh_ViewOpen(s32 thing, s32 from) {
    PortShopThing x;
    if (!PortShop_Thing(thing, &x)) {
        Snd_PlaySe(1, 7);
        return;
    }
    sViewThing = thing;
    sFrom = from;
    sViewOwned = x.owned;
    if (x.type == PSHOP_SKIN) {
        sViewChara = x.chara >= 0 ? x.chara : 0;
        sViewCos = x.costume >= 0 ? x.costume : 0;
    } else {
        sViewChara = from == PS_CUST ? sCustChar : sFav >= 0 ? sFav : 3;
        sViewCos = from == PS_CUST ? sCustCos : 0;
    }
    sPg = PS_VIEW;
    Snd_PlaySe(1, 1);
}

static void Psh_ViewWear(s32 *skin, s32 *acc) {
    PortShopThing x;
    s32 p;
    *skin = PortShop_CustGet(sViewChara, sViewCos, 0);
    for (p = 0; p < PSHOP_PARTS; p++) {
        acc[p] = PortShop_CustGet(sViewChara, sViewCos, 1 + p);
    }
    if (!PortShop_Thing(sViewThing, &x)) {
        return;
    }
    if (x.type == PSHOP_SKIN) {
        *skin = sViewThing;
    } else if (x.part == PSHOP_PAIR) {
        acc[PSHOP_WRIST_L] = acc[PSHOP_WRIST_R] = sViewThing; /* (a pair is seen on both wrists) */
    } else if (x.part >= 0 && x.part < PSHOP_PARTS) {
        acc[x.part] = sViewThing;
    }
}

static void Psh_DrawView(void) {
    f32 vx = Ps_Left() * 0.25f + 8.0f;
    char t[80], u[80];
    PortShopThing x;
    s32 card;
    if (!PortShop_Thing(sViewThing, &x)) {
        return;
    }
    Ps_Panel(TBO_KIT_WINDOW, vx, 80.0f, vx + 210.0f, 214.0f, 0x80);
    Ps_CopyRaw(t, x.name, 80);
    Ps_TextEx(vx + 14.0f, Ps_TextTop(100.0f, 0.7f), t, 0.7f, 182.0f, Ps_Rgba(0xFF, 0xEC, 0xB8, 0x80), Ps_Rgba(0xFF, 0x94, 0x30, 0x80),
              Ps_Rgba(0x5C, 0x24, 0x08, 0x80));
    if (x.type == PSHOP_SKIN) {
        Ps_Copy(t, "Skin of", 80);
        Ps_Cat(t, " ", 80);
        Psh_Chara(x.chara, u, 80);
        Ps_Cat(t, u, 80);
        Ps_Text(vx + 16.0f, 120.0f, t, 0.5f, 180.0f, 0);
        Ps_Copy(t, "Costume", 80);
        Ps_Cat(t, " ", 80);
        PortOm_Num(u, x.costume + 1, 1, 0);
        Ps_Cat(t, u, 80);
        Ps_Text(vx + 16.0f, 136.0f, t, 0.5f, 180.0f, 0);
    } else {
        Psh_PartName(x.part, t, 80);
        Ps_Text(vx + 16.0f, 120.0f, t, 0.5f, 180.0f, 0);
        Ps_Copy(t, "Equipped on", 80); /* (a line of its own: the short On of Quick Match and the Tag Team menu is translated Yes) */
        Ps_Cat(t, " ", 80);
        Psh_Chara(sViewChara, u, 80);
        Ps_Cat(t, u, 80);
        Ps_Text(vx + 16.0f, 136.0f, t, 0.5f, 180.0f, 0);
    }
    Psh_Rarity(vx + 16.0f, 154.0f, x.rarity, 0.5f, 180.0f);
    Ps_Text(vx + 16.0f, 172.0f, x.owned ? "Owned" : "In the shop", 0.5f, 180.0f, x.owned ? 5 : 4);
    if (x.type == PSHOP_ACC && x.owned && !PortShop_Allowed(sViewThing, sViewChara)) {
        Ps_Text(vx + 16.0f, 190.0f, "This character cannot wear it.", 0.44f, 182.0f, 4);
    } else {
        Ps_Text(vx + 16.0f, 190.0f, "Only a look: nothing is bought or put on.", 0.44f, 182.0f, 4);
    }
    /* its picture */
    Ps_Panel(TBO_KIT_WINDOW, vx, 220.0f, vx + 210.0f, 332.0f, 0x80);
    card = PortShop_Card(sViewThing);
    if (card >= 0) {
        Ps_CardFit(card, vx + 12.0f, 228.0f, vx + 198.0f, 324.0f, 0x80);
    } else {
        Ps_Align(1);
        Ps_Text(vx + 105.0f, 270.0f, x.hasPreview ? "Loading the picture..." : "No picture", 0.45f, 180.0f, 4);
        Ps_Align(0);
    }
}

/* ---------------------------------------------------------------------------------------------------- the windows */
static void Psh_PopOpen(s32 kind, s32 arg) {
    sPop = kind;
    sPopArg = arg;
}

/* the words of a refusal (the purchase's, Save's): title and body, translated */
static void Psh_Reason(s32 r, s32 price, s32 oldPrice, char *title, char *body) {
    char n[20], m[20];
    switch (r) {
    case PSHOP_R_NO_ZENI:
        Ps_Copy(title, "Not enough Zeni", 80);
        Ps_Copy(body, "Online Zeni come from ranked fights and their bonuses.", 400);
        break;
    case PSHOP_R_PRICE:
        Ps_Copy(title, "The price changed", 80);
        Ps_Copy(body, "It costs", 400);
        PortOm_Num(n, price, 1, 1);
        PortOm_Num(m, oldPrice, 1, 1);
        Ps_Cat(body, " ", 400);
        Ps_Cat(body, n, 400);
        Ps_Cat(body, " ", 400);
        {
            char w[60];
            Ps_Copy(w, "Zeni now (it was", 60);
            Ps_Cat(body, w, 400);
        }
        Ps_Cat(body, " ", 400);
        Ps_Cat(body, m, 400);
        Ps_Cat(body, ").", 400);
        break;
    case PSHOP_R_OWNED:
        Ps_Copy(title, "You already have it", 80);
        Ps_Copy(body, "It is in your Inventory: nothing was charged.", 400);
        break;
    case PSHOP_R_GONE:
        Ps_Copy(title, "No longer in the shop", 80);
        Ps_Copy(body, "This item is not sold any more (the season changed, or it was taken out). Nothing was charged.", 400);
        break;
    case PSHOP_R_DEV:
        Ps_Copy(title, "Developer account", 80);
        Ps_Copy(body, "A developer account has everything unlocked and buys nothing.", 400);
        break;
    case PSHOP_R_BANNED:
        Ps_Copy(title, "Account suspended", 80);
        Ps_Copy(body, "This account is suspended.", 400);
        break;
    case PSHOP_R_MAINT:
        Ps_Copy(title, "The shop is closed", 80);
        Ps_Copy(body, "The shop is closed for maintenance. Try again later. Nothing was charged.", 400);
        break;
    case PSHOP_R_RATE:
        Ps_Copy(title, "Too many tries", 80);
        Ps_Copy(body, "Wait a moment and try again.", 400);
        break;
    case PSHOP_R_NET:
    case PSHOP_R_ASLEEP:
        Ps_Copy(title, "No answer", 80);
        Ps_Copy(body, "Could not reach the online service. If it went through, trying again does not charge twice.", 400);
        break;
    case PSHOP_R_SIGNIN:
        Ps_Copy(title, "Sign in again", 80);
        Ps_Copy(body, "Your session is not valid any more. Sign in again in Profile.", 400);
        break;
    case PSHOP_R_NOT_OWNED:
    case PSHOP_R_SLOT:
        Ps_Copy(title, "Not saved", 80);
        Ps_Copy(body, "The server did not take this character's choices (an item you do not have, or one that does not fit it): they are back to the saved ones.", 400);
        break;
    default:
        Ps_Copy(title, "Something went wrong", 80);
        Ps_Copy(body, "The online service had a problem. Try again in a moment.", 400);
        break;
    }
}

/* (bundles) A bundle's window: its items (the quality of each, "Owned" on the ones the player has), its list price and what
   the items cost one by one today, the price FOR HIM (what he lacks: the server's), the saving, when it ends. */
static void Psh_DrawBundlePop(void) {
    PortShopBundle b;
    PortShopThing x, it;
    char t[96], u[40], n[20];
    f32 l = Ps_Left(), y;
    s32 k;
    if (!PortShop_Bundle(sBuyBundle, &b) || !PortShop_Thing(b.thing, &x)) {
        return;
    }
    Ps_Rect(l, 0.0f, 512.0f - l, 448.0f, Ps_Rgba(0, 0, 0, 0x60), Ps_Rgba(0, 0, 0, 0x60));
    Ps_Panel(TBO_KIT_WINDOW, 64.0f, 62.0f, 448.0f, 334.0f, 0x80);
    Ps_Align(1);
    Ps_CopyRaw(t, x.name, 96);
    Ps_TextEx(256.0f, Ps_TextTop(82.0f, 0.75f), t, 0.75f, 340.0f, Ps_Rgba(0xFF, 0xEC, 0xB8, 0x80), Ps_Rgba(0xFF, 0x94, 0x30, 0x80),
              Ps_Rgba(0x5C, 0x24, 0x08, 0x80));
    Ps_Align(0);
    y = 104.0f;
    for (k = 0; k < b.n; k++, y += 16.0f) {
        if (!PortShop_Thing(b.item[k], &it)) {
            continue;
        }
        Ps_CopyRaw(t, it.name, 96);
        Psh_Fit(t, 0.48f, 150.0f); /* (part menus12) */
        Ps_TextEx(88.0f, Ps_TextTop(y, 0.48f), t, 0.48f, 150.0f, Ps_Rgba(0xFF, 0xFF, 0xFF, 0x80), Ps_Rgba(0xE4, 0xD8, 0xFF, 0x80),
                  Ps_Rgba(0x40, 0x14, 0x64, 0x80));
        if (it.type == PSHOP_SKIN) {
            Psh_Chara(it.chara, t, 96);
        } else {
            Psh_PartName(it.part, t, 96);
        }
        Ps_Text(244.0f, Ps_TextTop(y, 0.42f), t, 0.42f, 96.0f, 4);
        Psh_Rarity(344.0f, Ps_TextTop(y, 0.42f), it.rarity, 0.42f, 60.0f);
        if (b.itemOwned[k]) {
            Ps_Text(400.0f, Ps_TextTop(y, 0.42f), "Owned", 0.42f, 40.0f, 5);
        }
    }
    y = 104.0f + (f32)PSHOP_BUNDLE_ITEMS * 16.0f + 4.0f;
    if (b.ownedAll) {
        Ps_Align(1);
        Ps_Text(256.0f, Ps_TextTop(y, 0.6f), "You already have everything in it.", 0.6f, 340.0f, 5);
        Ps_Align(0);
    } else {
        f32 w;
        Ps_Copy(t, "Price for you:", 96);
        Ps_Text(88.0f, Ps_TextTop(y, 0.6f), t, 0.6f, 150.0f, 1);
        w = Ps_TextWidth(t, 0.6f);
        Psh_Price(88.0f + w + 8.0f, y, b.yourPrice, 0.6f, 1);
        Ps_Copy(t, "One by one today:", 96);
        PortOm_Num(n, b.itemsPriceNow, 1, 1);
        Ps_Cat(t, " ", 96);
        Ps_Cat(t, n, 96);
        if (b.yourSavings > 0) {
            Ps_Copy(u, "you save", 40);
            Ps_Cat(t, " - ", 96);
            Ps_Cat(t, u, 96);
            PortOm_Num(n, b.yourSavings, 1, 1);
            Ps_Cat(t, " ", 96);
            Ps_Cat(t, n, 96);
        }
        Ps_Text(88.0f, Ps_TextTop(y + 16.0f, 0.44f), t, 0.44f, 330.0f, 5);
        if (b.yourPrice != b.price) {
            Ps_Copy(t, "Only what you lack is charged (list price", 96);
            PortOm_Num(n, b.price, 1, 1);
            Ps_Cat(t, " ", 96);
            Ps_Cat(t, n, 96);
            Ps_Cat(t, ").", 96);
            Ps_Text(88.0f, Ps_TextTop(y + 30.0f, 0.42f), t, 0.42f, 330.0f, 4);
        }
    }
    if (b.endsLeft >= 0) {
        Ps_Copy(t, "Ends in", 96);
        Ps_Cat(t, " ", 96);
        Psh_Left(b.endsLeft, u, 40);
        Ps_Cat(t, u, 96);
        Ps_Align(2);
        Ps_Text(432.0f, Ps_TextTop(82.0f, 0.42f), t, 0.42f, 120.0f, 4);
        Ps_Align(0);
    }
    {
        char foot[160], a[60];
        foot[0] = 0;
        if (b.canBuy && !b.ownedAll) {
            Ps_Copy(a, "buy", 60);
            Ps_CopyRaw(foot, "{X} ", 160);
            Ps_Cat(foot, a, 160);
            Ps_Cat(foot, "    ", 160);
        }
        Ps_Copy(a, "back", 60);
        Ps_Cat(foot, "{T} ", 160);
        Ps_Cat(foot, a, 160);
        PortOm_FsLine(256.0f, 314.0f, foot, 0.62f, 1, 0);
    }
}

void PortShop_DrawPop(void) {
    char title[80], body[400], foot[160], a[60], b[60];
    f32 l = Ps_Left();
    PortShopThing x;
    title[0] = body[0] = foot[0] = 0;
    if (sPop == PP_NONE) {
        return;
    }
    if (sPop == PP_BUNDLE) {
        Psh_DrawBundlePop();
        return;
    }
    switch (sPop) {
    case PP_BUY: {
        char n[20];
        PortShopView v;
        PortShop_View(&v);
        PortShop_Thing(sBuyThing, &x);
        Ps_Copy(a, "Buy", 60);
        Ps_CopyRaw(title, a, 80);
        Ps_Cat(title, " ", 80);
        Ps_Cat(title, x.name, 80);
        Ps_Cat(title, "?", 80);
        Ps_CopyRaw(a, kPsRarity[x.rarity >= 0 && x.rarity <= 4 ? x.rarity : 0], 60);
        Ps_Copy(body, a, 400);
        Ps_Cat(body, " - ", 400);
        if (x.type == PSHOP_SKIN) {
            Ps_Copy(a, "skin of", 60);
            Ps_Cat(body, a, 400);
            Ps_Cat(body, " ", 400);
            Psh_Chara(x.chara, b, 60);
            Ps_Cat(body, b, 400);
        } else {
            Psh_PartName(x.part, a, 60);
            Ps_Cat(body, a, 400);
        }
        Ps_Cat(body, ". ", 400);
        Ps_Copy(a, "Price:", 60);
        Ps_Cat(body, a, 400);
        Ps_Cat(body, " ", 400);
        PortOm_Num(n, sBuyPrice, 1, 1);
        Ps_Cat(body, n, 400);
        Ps_Cat(body, " Zeni", 400);
        if (v.hasBalance) {
            Ps_Copy(a, "(you have", 60);
            Ps_Cat(body, " ", 400);
            Ps_Cat(body, a, 400);
            Ps_Cat(body, " ", 400);
            PortOm_Num(n, v.balance, 1, 1);
            Ps_Cat(body, n, 400);
            Ps_Cat(body, ")", 400);
        }
        Ps_Cat(body, ". ", 400);
        {
            char c[200];
            Ps_Copy(c, x.part == PSHOP_PAIR ? "One purchase: wear it on the left wrist, the right one or both." : "It goes to your Inventory and cannot be given away.", 200);
            Ps_Cat(body, c, 400);
        }
        Ps_Copy(a, "buy", 60);
        Ps_Copy(b, "cancel", 60);
        Ps_CopyRaw(foot, "{X} ", 160);
        Ps_Cat(foot, a, 160);
        Ps_Cat(foot, "    {T} ", 160);
        Ps_Cat(foot, b, 160);
        break;
    }
    case PP_BUYING: {
        PortShopBuy by;
        PortShop_BuyView(&by);
        PortShop_Thing(by.thing, &x);
        if (by.state == PSHOP_LOADING) {
            Ps_Copy(title, "Buying...", 80);
            Ps_Copy(body, by.waking > 0 ? "The online service is waking up (this can take up to a minute). Do not worry: it is never charged twice."
                                        : "A moment...", 400);
        } else if (by.state == PSHOP_READY) {
            char n[20];
            Ps_Copy(title, "Bought!", 80);
            Ps_CopyRaw(body, x.name, 400);
            if (by.bundle >= 0) { /* (bundles) what came, what was owned already */
                char c[200];
                PortOm_Num(n, by.delivered, 1, 0);
                Ps_Copy(c, by.delivered == 1 ? "1 item is now in your Inventory." : "items are now in your Inventory.", 200);
                Ps_Cat(body, ": ", 400);
                if (by.delivered != 1) {
                    Ps_Cat(body, n, 400);
                    Ps_Cat(body, " ", 400);
                }
                Ps_Cat(body, c, 400);
                if (by.already > 0) {
                    PortOm_Num(n, by.already, 1, 0);
                    Ps_Copy(c, "you had already (not charged).", 200);
                    Ps_Cat(body, " ", 400);
                    Ps_Cat(body, n, 400);
                    Ps_Cat(body, " ", 400);
                    Ps_Cat(body, c, 400);
                }
                Ps_Copy(c, "Put them on in Customize.", 200);
                Ps_Cat(body, " ", 400);
                Ps_Cat(body, c, 400);
                Ps_Copy(c, "Zeni left:", 200);
                Ps_Cat(body, " ", 400);
                Ps_Cat(body, c, 400);
            } else {
                char c[200];
                Ps_Copy(c, "is in your Inventory. Put it on in Customize.", 200);
                Ps_Cat(body, " ", 400);
                Ps_Cat(body, c, 400);
                Ps_Copy(c, "Zeni left:", 200);
                Ps_Cat(body, " ", 400);
                Ps_Cat(body, c, 400);
            }
            Ps_Cat(body, " ", 400);
            PortOm_Num(n, by.balance, 1, 1);
            Ps_Cat(body, n, 400);
            Ps_Copy(a, "OK", 60);
            Ps_CopyRaw(foot, "{X} ", 160);
            Ps_Cat(foot, a, 160);
        } else {
            Psh_Reason(by.result, by.price, by.oldPrice, title, body);
            if (by.bundle >= 0 && by.result == PSHOP_R_OWNED) {
                Ps_Copy(body, "You already have everything in this bundle: nothing was charged.", 400);
            } else if (by.bundle >= 0 && by.result == PSHOP_R_GONE) {
                Ps_Copy(body, "This bundle is not sold any more (it ended, or one of its items was taken out). Nothing was charged.", 400);
            }
            if (by.result == PSHOP_R_PRICE) {
                char n[20];
                Ps_Copy(a, "buy for", 60);
                PortOm_Num(n, by.price, 1, 1);
                Ps_CopyRaw(foot, "{X} ", 160);
                Ps_Cat(foot, a, 160);
                Ps_Cat(foot, " ", 160);
                Ps_Cat(foot, n, 160);
                Ps_Copy(b, "cancel", 60);
                Ps_Cat(foot, "    {T} ", 160);
                Ps_Cat(foot, b, 160);
            } else if (by.result == PSHOP_R_NET || by.result == PSHOP_R_ASLEEP) {
                Ps_Copy(a, "try again", 60);
                Ps_Copy(b, "close", 60);
                Ps_CopyRaw(foot, "{X} ", 160);
                Ps_Cat(foot, a, 160);
                Ps_Cat(foot, "    {T} ", 160);
                Ps_Cat(foot, b, 160);
            } else {
                Ps_Copy(a, "OK", 60);
                Ps_CopyRaw(foot, "{X} ", 160);
                Ps_Cat(foot, a, 160);
            }
        }
        break;
    }
    case PP_INFO:
        if (sPopArg == PI_NOZENI) {
            char n[20];
            PortShopView v;
            PortShop_View(&v);
            Ps_Copy(title, "Not enough Zeni", 80);
            Ps_Copy(body, "It costs", 400);
            Ps_Cat(body, " ", 400);
            PortOm_Num(n, sBuyPrice, 1, 1);
            Ps_Cat(body, n, 400);
            Ps_Copy(a, "Zeni and you have", 60);
            Ps_Cat(body, " ", 400);
            Ps_Cat(body, a, 400);
            Ps_Cat(body, " ", 400);
            PortOm_Num(n, v.balance, 1, 1);
            Ps_Cat(body, n, 400);
            Ps_Cat(body, ". ", 400);
            {
                char c[200];
                Ps_Copy(c, "Online Zeni come from ranked fights and their bonuses.", 200);
                Ps_Cat(body, c, 400);
            }
        } else if (sPopArg == PI_OWNEDALL) {
            Ps_Copy(title, "You already have it", 80);
            Ps_Copy(body, "You already have everything in this bundle.", 400);
        } else if (sPopArg == PI_DEV) {
            Ps_Copy(title, "Developer account", 80);
            Ps_Copy(body, "A developer account has everything unlocked and buys nothing.", 400);
        } else {
            Ps_Copy(title, "You already have it", 80);
            Ps_Copy(body, "Put it on in Customize.", 400);
        }
        Ps_Copy(a, "OK", 60);
        Ps_CopyRaw(foot, "{X} ", 160);
        Ps_Cat(foot, a, 160);
        break;
    case PP_LEAVE:
        Ps_Copy(title, "Save your changes?", 80);
        Ps_Copy(body, "You changed what your characters wear and did not save it. Save it (everyone sees it in your fights), or discard the changes: they go back to the saved ones.", 400);
        Ps_Copy(a, "save", 60);
        Ps_Copy(b, "discard", 60);
        Ps_CopyRaw(foot, "{X} ", 160);
        Ps_Cat(foot, a, 160);
        Ps_Cat(foot, "    {S} ", 160);
        Ps_Cat(foot, b, 160);
        Ps_Copy(a, "keep editing", 60);
        Ps_Cat(foot, "    {T} ", 160);
        Ps_Cat(foot, a, 160);
        break;
    case PP_SAVING: {
        PortShopSave sv;
        PortShop_SaveView(&sv);
        if (sv.state == PSHOP_LOADING) {
            Ps_Copy(title, "Saving...", 80);
            Ps_Copy(body, sv.waking > 0 ? "The online service is waking up (this can take up to a minute)..." : "A moment...", 400);
        } else if (sv.state == PSHOP_READY) {
            Ps_Copy(title, "Saved", 80);
            Ps_Copy(body, "Your characters wear this in your online fights: the other players see it too.", 400);
            Ps_Copy(a, "OK", 60);
            Ps_CopyRaw(foot, "{X} ", 160);
            Ps_Cat(foot, a, 160);
        } else {
            Psh_Reason(sv.result, 0, 0, title, body);
            if (sv.result != PSHOP_R_NOT_OWNED && sv.result != PSHOP_R_SLOT) {
                Ps_Copy(body, "Could not reach the online service. Your changes are kept here: try Save again.", 400);
            }
            Ps_Copy(a, "OK", 60);
            Ps_CopyRaw(foot, "{X} ", 160);
            Ps_Cat(foot, a, 160);
        }
        break;
    }
    }
    Ps_Rect(l, 0.0f, 512.0f - l, 448.0f, Ps_Rgba(0, 0, 0, 0x60), Ps_Rgba(0, 0, 0, 0x60));
    Ps_Panel(TBO_KIT_WINDOW, 72.0f, 128.0f, 440.0f, 308.0f, 0x80);
    Ps_Align(1);
    {
        char tt[80];
        Ps_CopyRaw(tt, title, 80);
        Ps_TextEx(256.0f, Ps_TextTop(152.0f, 0.8f), tt, 0.8f, 340.0f, Ps_Rgba(0xFF, 0xEC, 0xB8, 0x80), Ps_Rgba(0xFF, 0x94, 0x30, 0x80),
                  Ps_Rgba(0x5C, 0x24, 0x08, 0x80));
    }
    Ps_Align(0);
    PortOm_FsBox(body, 90.0f, 172.0f, 422.0f, 0.6f, 17.0f, 0);
    if (foot[0] != 0) {
        PortOm_FsLine(256.0f, 280.0f, foot, 0.62f, 1, 0);
    }
}

/* ---------------------------------------------------------------------------------------------------- input */
static void Psh_ShopCross(void) {
    PortShopEntry e;
    PortShopView v;
    s32 items;
    PortShop_View(&v);
    if (!Psh_ShopEntry(sShopTab, sShopCur, &e, &items)) {
        if (v.shop == PSHOP_FAILED) {
            PortShop_Want(1, 1);
            Snd_PlaySe(1, 1);
        } else {
            Snd_PlaySe(1, 7);
        }
        return;
    }
    if (v.dev) {
        Psh_PopOpen(PP_INFO, PI_DEV);
        Snd_PlaySe(1, 7);
        return;
    }
    if (e.owned) {
        Psh_PopOpen(PP_INFO, sShopTab == PS_TAB_BUNDLES ? PI_OWNEDALL : PI_OWNED);
        Snd_PlaySe(1, 7);
        return;
    }
    sBuyThing = e.thing;
    sBuyPrice = e.effective;
    if (sShopTab == PS_TAB_BUNDLES) { /* (bundles) its window: what it has, the price for you; Cross there buys */
        sBuyBundle = sShopCur;
        Psh_PopOpen(PP_BUNDLE, 0);
        Snd_PlaySe(1, 1);
        return;
    }
    if (v.hasBalance && e.effective > v.balance) { /* (the balance the shop showed: nothing asked) */
        Psh_PopOpen(PP_INFO, PI_NOZENI);
        Snd_PlaySe(1, 7);
        return;
    }
    Psh_PopOpen(PP_BUY, 0);
    Snd_PlaySe(1, 1);
}

static void Psh_PopInput(Pad *pad) {
    u32 pr = pad->gamePressed;
    switch (sPop) {
    case PP_BUNDLE: {
        PortShopBundle b;
        PortShopView v;
        PortShop_View(&v);
        if (!PortShop_Bundle(sBuyBundle, &b)) {
            sPop = PP_NONE;
            break;
        }
        if ((pr & PADG_CROSS) && b.canBuy && !b.ownedAll) {
            sBuyThing = b.thing;
            sBuyPrice = b.yourPrice;
            if (v.hasBalance && b.yourPrice > v.balance) {
                Psh_PopOpen(PP_INFO, PI_NOZENI);
                Snd_PlaySe(1, 7);
            } else if (PortShop_BuyAt(b.thing, b.yourPrice)) { /* (a new purchase: a new idemKey) */
                Psh_PopOpen(PP_BUYING, 0);
                Snd_PlaySe(1, 1);
            } else {
                Snd_PlaySe(1, 7);
            }
        } else if (pr & PADG_CROSS) {
            Snd_PlaySe(1, 7);
        } else if (pr & (PADG_TRIANGLE | PADG_CIRCLE)) {
            sPop = PP_NONE;
            Snd_PlaySe(1, 2);
        }
        break;
    }
    case PP_BUY:
        if (pr & PADG_CROSS) {
            if (PortShop_BuyAt(sBuyThing, sBuyPrice)) { /* (a new purchase: a new idemKey) */
                Psh_PopOpen(PP_BUYING, 0);
                Snd_PlaySe(1, 1);
            } else {
                Snd_PlaySe(1, 7);
            }
        } else if (pr & (PADG_TRIANGLE | PADG_CIRCLE)) {
            sPop = PP_NONE;
            Snd_PlaySe(1, 2);
        }
        break;
    case PP_BUYING: {
        PortShopBuy by;
        PortShop_BuyView(&by);
        if (by.state == PSHOP_LOADING) {
            break; /* (no second purchase while one is under way) */
        }
        if (by.state == PSHOP_FAILED && by.result == PSHOP_R_PRICE && (pr & PADG_CROSS)) {
            sBuyPrice = by.price;
            PortShop_BuyClear();
            if (PortShop_BuyAt(sBuyThing, sBuyPrice)) { /* (the new price: a new purchase, a new key) */
                Snd_PlaySe(1, 1);
            }
        } else if (by.state == PSHOP_FAILED && (by.result == PSHOP_R_NET || by.result == PSHOP_R_ASLEEP) && (pr & PADG_CROSS)) {
            PortShop_BuyAgain(); /* (the same purchase, the same key: never charged twice) */
            Snd_PlaySe(1, 1);
        } else if (pr & (PADG_CROSS | PADG_TRIANGLE | PADG_CIRCLE)) {
            PortShop_BuyClear();
            sPop = PP_NONE;
            Snd_PlaySe(1, (pr & PADG_CROSS) ? 1 : 2);
        }
        break;
    }
    case PP_INFO:
        if (pr & (PADG_CROSS | PADG_TRIANGLE | PADG_CIRCLE)) {
            sPop = PP_NONE;
            Snd_PlaySe(1, 2);
        }
        break;
    case PP_LEAVE:
        if (pr & PADG_CROSS) {
            if (PortShop_CustSave()) {
                Psh_PopOpen(PP_SAVING, 1);
                Snd_PlaySe(1, 1);
            }
        } else if (pr & PADG_SQUARE) {
            PortShop_CustDiscard();
            sPop = PP_NONE;
            sCustLeave = 1; /* (back to the first page, the next frame) */
            Snd_PlaySe(1, 2);
        } else if (pr & (PADG_TRIANGLE | PADG_CIRCLE)) {
            sPop = PP_NONE;
            Snd_PlaySe(1, 2);
        }
        break;
    case PP_SAVING: {
        PortShopSave sv;
        PortShop_SaveView(&sv);
        if (sv.state == PSHOP_LOADING) {
            break;
        }
        if (pr & (PADG_CROSS | PADG_TRIANGLE | PADG_CIRCLE)) {
            if (sv.state == PSHOP_READY && sPopArg == 1) {
                sCustLeave = 1; /* (saved on the way out: leave) */
            }
            PortShop_SaveClear();
            sPop = PP_NONE;
            Snd_PlaySe(1, 1);
        }
        break;
    }
    default:
        sPop = PP_NONE;
        break;
    }
}

static void Psh_CustStep(s32 side) {
    s32 r = sCustRow;
    if (r == 0) {
        sCustChar = (sCustChar + side + PSHOP_CHARAS) % PSHOP_CHARAS;
        sCustCos = 0;
        Snd_PlaySe(1, 0);
    } else if (r == 1) {
        s32 n = Psh_Costumes(sCustChar);
        sCustCos = (sCustCos + side + n) % n;
        Snd_PlaySe(1, n > 1 ? 0 : 7);
    } else if (r < PS_CUST_SAVE) {
        s32 ch[PS_CHOICES], n = PortShop_CustChoices(sCustChar, sCustCos, r - 2, ch, PS_CHOICES), k, at = 0, cur;
        PortShopSave sv;
        PortShop_SaveView(&sv);
        if (n <= 1 || sv.state == PSHOP_LOADING) {
            Snd_PlaySe(1, 7);
            return;
        }
        cur = PortShop_CustGet(sCustChar, sCustCos, r - 2);
        for (k = 0; k < n; k++) {
            if (ch[k] == cur) {
                at = k;
            }
        }
        PortShop_CustSet(sCustChar, sCustCos, r - 2, ch[(at + side + n) % n]);
        Snd_PlaySe(1, 0);
    }
}

s32 PortShop_Input(Pad *pad) {
    u32 pr = pad->gamePressed;
    s32 side = Ps_Side();
    if (sCustLeave) {
        sCustLeave = 0;
        return 0;
    }
    if (sPop != PP_NONE) {
        Psh_PopInput(pad);
        return 1;
    }
    switch (sPg) {
    case PS_SHOP: {
        s32 n = Psh_ShopCount(sShopTab);
        if (pr & (PADG_L1 | PADG_R1)) {
            sShopTab = (sShopTab + ((pr & PADG_R1) ? 1 : 2)) % 3;
            sShopCur = 0;
            Snd_PlaySe(1, 0);
        } else if (side != 0) {
            s32 to = sShopCur + (side > 0 ? 1 : -1);
            if (to >= 0 && to < n && (to / PS_COLS) == (sShopCur / PS_COLS)) {
                sShopCur = to;
                Snd_PlaySe(1, 0);
            }
        } else if (pad->gameRepeat & (PADG_UP | PADG_UP2)) {
            if (sShopCur >= PS_COLS) {
                sShopCur -= PS_COLS;
                Snd_PlaySe(1, 0);
            }
        } else if (pad->gameRepeat & (PADG_DOWN | PADG_DOWN2)) {
            if (sShopCur + PS_COLS < n) {
                sShopCur += PS_COLS;
                Snd_PlaySe(1, 0);
            } else if (sShopCur / PS_COLS < (n - 1) / PS_COLS) {
                sShopCur = n - 1;
                Snd_PlaySe(1, 0);
            }
        } else if ((pr & PADG_SQUARE) && sShopTab == PS_TAB_BUNDLES) { /* (bundles: Square opens its window too) */
            Psh_ShopCross();
        } else if (pr & PADG_SQUARE) {
            PortShopEntry e;
            if (PortShop_Entry(sShopTab, sShopCur, &e)) {
                Psh_ViewOpen(e.thing, PS_SHOP);
            } else {
                Snd_PlaySe(1, 7);
            }
        } else if (pr & PADG_CROSS) {
            Psh_ShopCross();
        } else if (pr & (PADG_TRIANGLE | PADG_CIRCLE)) {
            Snd_PlaySe(1, 2);
            return 0;
        }
        break;
    }
    case PS_INV: {
        s32 n = PortShop_InvCount(sInvTab);
        Ps_Move(&sInvCur, n > 0 ? n : 1);
        if (pr & (PADG_L1 | PADG_R1)) {
            sInvTab ^= 1;
            sInvCur = 0;
            Snd_PlaySe(1, 0);
        } else if ((pr & PADG_SQUARE) && n > 0) {
            Psh_ViewOpen(PortShop_InvAt(sInvTab, sInvCur), PS_INV);
        } else if ((pr & PADG_CROSS) && n > 0) { /* put it on in Customize: its character (a skin) or the favourite */
            PortShopThing x;
            if (PortShop_Thing(PortShop_InvAt(sInvTab, sInvCur), &x)) {
                if (x.type == PSHOP_SKIN && x.chara >= 0) {
                    sCustChar = x.chara;
                    sCustCos = x.costume >= 0 ? x.costume : 0;
                    sCustRow = 2;
                } else {
                    sCustChar = sFav >= 0 ? sFav : sCustChar;
                    sCustCos = 0;
                    sCustRow = 3 + (x.part == PSHOP_PAIR ? PSHOP_WRIST_L : x.part >= 0 ? x.part : 0);
                }
                PortShop_Want(6, 0);
                sPg = PS_CUST;
                Snd_PlaySe(1, 1);
            }
        } else if (pr & PADG_CROSS) {
            PortShopView v;
            PortShop_View(&v);
            if (v.inv == PSHOP_FAILED) {
                PortShop_Want(6, 1);
            }
            Snd_PlaySe(1, 7);
        } else if (pr & (PADG_TRIANGLE | PADG_CIRCLE)) {
            Snd_PlaySe(1, 2);
            return 0;
        }
        break;
    }
    case PS_CUST:
        Psh_CustFix();
        Ps_Move(&sCustRow, PS_CUST_ROWS);
        if (side != 0) {
            Psh_CustStep(side);
        } else if ((pr & PADG_SQUARE) && sCustRow >= 2 && sCustRow < PS_CUST_SAVE) {
            s32 th = PortShop_CustGet(sCustChar, sCustCos, sCustRow - 2);
            if (th >= 0) {
                Psh_ViewOpen(th, PS_CUST);
            } else {
                Snd_PlaySe(1, 7);
            }
        } else if ((pr & PADG_CROSS) && sCustRow == PS_CUST_SAVE) {
            if (PortShop_CustSave()) {
                Psh_PopOpen(PP_SAVING, 0);
                Snd_PlaySe(1, 1);
            } else {
                Snd_PlaySe(1, 7);
            }
        } else if (pr & PADG_CROSS) {
            PortShopView v;
            PortShop_View(&v);
            if (v.inv == PSHOP_FAILED || v.load == PSHOP_FAILED) {
                PortShop_Want(6, 1);
                Snd_PlaySe(1, 1);
            }
        } else if (pr & (PADG_TRIANGLE | PADG_CIRCLE)) {
            if (PortShop_CustDirty() > 0) {
                Psh_PopOpen(PP_LEAVE, 0);
                Snd_PlaySe(1, 1);
            } else {
                Snd_PlaySe(1, 2);
                return 0;
            }
        }
        break;
    case PS_VIEW:
        if (pr & (PADG_TRIANGLE | PADG_CIRCLE)) {
            sPg = sFrom;
            Snd_PlaySe(1, 2);
        }
        break;
    }
    return 1;
}

/* ---------------------------------------------------------------------------------------------------- the page */
void PortShop_Open(s32 which, s32 fav, s32 favLook) {
    sFav = fav;
    sFavLook = favLook >= 0 ? favLook & 7 : 0;
    sPop = PP_NONE;
    sCustLeave = 0;
    PortShop_RetryLists(); /* (part rachajuego13) */
    if (which == PORT_SHOP_SHOP) {
        sPg = PS_SHOP;
        PortShop_Want(1, 0);
    } else if (which == PORT_SHOP_INVENTORY) {
        sPg = PS_INV;
        PortShop_InventoryOpened(); /* (fixb13: checked again each time it opens) */
    } else {
        sPg = PS_CUST;
        if (PortShop_CustDirty() == 0) {
            sCustChar = fav;
            sCustCos = fav >= 0 ? sFavLook & 3 : 0; /* (part menus12, the owner: the favourite's costume too; Psh_CustFix keeps it within the character's) */
        }
        Psh_CustFix();
        PortShop_Want(6, 0);
    }
    printf("bt3: shop: page %d opened%c", (int)sPg, 10);
}

void PortShop_Draw(s32 frames) {
    PortShopView v;
    sFrames = frames;
    PortShop_View(&v);
    switch (sPg) {
    case PS_SHOP:
        Psh_DrawShop(&v);
        break;
    case PS_INV:
        Psh_DrawInventory(&v);
        break;
    case PS_CUST:
        Psh_DrawCustomize(&v);
        {
            s32 skin, acc[PSHOP_PARTS];
            Psh_CustWear(&skin, acc);
            Psh_ModelNote(sCustChar, sCustCos + Psh_CustDmg(), skin, acc, 0); /* (fixb13: the favourite's battle-damaged version too) */
        }
        break;
    case PS_VIEW:
        Psh_DrawView();
        {
            s32 skin, acc[PSHOP_PARTS];
            Psh_ViewWear(&skin, acc);
            Psh_ModelNote(sViewChara, sViewCos, skin, acc, !sViewOwned);
        }
        break;
    }
}

void PortShop_Title(char *out) {
    Ps_CopyRaw(out, sPg == PS_SHOP ? "Shop" : sPg == PS_INV ? "Inventory" : sPg == PS_CUST ? "Customize" : "Item", 40);
}

void PortShop_Help(char *out) {
    PortShopView v;
    const char *s = "";
    PortShop_View(&v);
    switch (sPg) {
    case PS_SHOP:
        s = v.dev ? "A developer account: everything is unlocked. {S} see it on the model. {L1} {R1} accessories / skins. {UD} more cards. {T} back."
            : sShopTab == PS_TAB_BUNDLES ? "Bundles: several items for one price. If you have some of them already, you pay only for what you lack. {X} see it and buy. {L1} {R1} accessories / skins. {T} back."
            : sShopTab == 0 ? "This season's shop, paid with the online Zeni you win in ranked. {X} buy. {S} see it on your favourite. {L1} {R1} skins. {UD} more cards. {T} back."
                            : "This season's skins, paid with the online Zeni you win in ranked. {X} buy. {S} see it on its character. {L1} {R1} accessories. {UD} more cards. {T} back.";
        break;
    case PS_INV:
        s = sInvTab == 0 ? "Your accessories. {X} put it on in Customize. {S} see it on your favourite. {L1} {R1} skins. {T} back."
                         : "Your skins. {X} put it on in Customize. {S} see it on its character. {L1} {R1} accessories. {T} back.";
        break;
    case PS_CUST:
        s = sCustRow == 0 ? "{LR} the character to dress. Your choices are saved to your account with Save: the other players see them in your online fights."
            : sCustRow == 1 ? "{LR} the costume. The accessories go on all of the character's costumes; a skin is for one costume."
            : sCustRow == 2 ? "{LR} which of your skins this costume wears, or none. {S} see it."
            : sCustRow == 3 + PSHOP_WRIST_L || sCustRow == 3 + PSHOP_WRIST_R
                ? "{LR} this wrist's accessory: a wrist pair can go on one wrist or on both. {S} see it."
            : sCustRow < PS_CUST_SAVE ? "{LR} this body part's accessory, from the ones you own that fit this character: one per part. {S} see it."
                                      : "{X} save: what your characters wear goes to your account. Leaving with changes not saved asks first.";
        break;
    case PS_VIEW:
        s = "The item on the model, as in a fight. Right stick: turn it. {T} back.";
        break;
    }
    Ps_CopyRaw(out, s, 400);
}

s32 PortShop_Model(s32 fav, s32 *chara, s32 *look) {
    sFav = fav;
    if (sPg == PS_CUST) {
        Psh_CustFix();
        *chara = sCustChar;
        /* (part G3: its skin once checked; part menus12: the favourite in its saved costume, its battle-damaged version too, as
           saved; fixb13: also with a skin, its torn-clothes model) */
        *look = PortShop_ViewLook(sCustChar, sCustCos + Psh_CustDmg());
        return 1;
    }
    if (sPg == PS_VIEW) {
        *chara = sViewChara;
        *look = PortShop_ViewLook(sViewChara, sViewCos);
        return 1;
    }
    *chara = fav;
    *look = 0;
    return sPg == PS_INV && fav >= 0;
}

/* (part G3) once a frame: on Customize and the item view the menu model (the viewer's place 1) wears the shop's pieces;
   anywhere else nothing of the shop is on any model */
s32 PortShop_Frame(s32 onStore, s32 chara, s32 look) {
    if (onStore && (sPg == PS_CUST || sPg == PS_VIEW)) {
        Bt3Acc_MenuObject(Port_View4SelObjId(1));
        return look;
    }
    if (chara >= 0 && chara < PSHOP_CHARAS) {
        /* (part menus12, the owner: "deberían verse en el menu siempre si es que están así guardados") the saved skin and
           accessories of the model shown, on every page that shows it (the lists asked once: PortShop_Want does not repeat) */
        s32 acc[PSHOP_PARTS], skin, p, any, cos = look & 3, wl;
        s32 dmg = look >= 0 && look < 8 ? look & 4 : 0; /* (fixb13: the battle-damaged version, + 4: a skin's torn-clothes model) */
        PortShop_Want(6, 0);
        skin = PortShop_CustServer(chara, cos, 0);
        any = skin >= 0;
        for (p = 0; p < PSHOP_PARTS; p++) {
            acc[p] = PortShop_CustServer(chara, cos, 1 + p);
            any |= acc[p] >= 0;
        }
        if (any) {
            s32 pct = 0;
            PortShop_Wear(chara, cos + dmg, skin, (const int *)acc, 0, (int *)&pct);
            Bt3Acc_MenuObject(Port_View4SelObjId(1));
            wl = PortShop_ViewLook(chara, cos + dmg);
            return wl >= 8 ? wl : look; /* (a skin once checked; else the costume, with its battle-damaged version) */
        }
    }
    Bt3Acc_MenuObject(-1);
    PortShop_WearOff();
    return look;
}

void PortShop_ScriptCursor(s32 n) {
    if (sPg == PS_SHOP) {
        sShopCur = n;
    } else if (sPg == PS_INV) {
        sInvCur = n;
    } else if (sPg == PS_CUST) {
        sCustRow = n % PS_CUST_ROWS;
    }
}

s32 PortShop_TauntOk(void) {
    return (sPg == PS_CUST || sPg == PS_VIEW) && sPop == PP_NONE;
}

s32 PortShop_ScriptState(void) {
    return sPg * 16 + sPop;
}
#endif
