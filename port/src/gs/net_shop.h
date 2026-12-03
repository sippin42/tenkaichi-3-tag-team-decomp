/* The shop's data for the online menu's Shop, Inventory and Customize pages (parts G1, G2, G3 of the shop client,
 * SHOP_CLIENT_RECON.md section 4): net_shop.c.
 *
 * The backend's routes (bto-back TAGTEAM_API.md sections 5, 6 and 8), with the player's access token (gs/net_http.c,
 * gs/net_login.c): GET /tagteam/me/shop (this season's shop, the balance, what is owned), GET /tagteam/me/inventory (what
 * the account owns; a wrist pair once), GET /tagteam/me/loadout (what each character wears), POST /tagteam/me/purchase
 * (idempotent by its idemKey: a retry of the same purchase never charges twice) and PUT /tagteam/me/loadout (Customize's
 * Save: one call per character changed). The cards' pictures (the items' preview PNGs, public and not encrypted) by their
 * sha256: the online cache (online_cache p/<sha256>.png) or the backend, then gs/tbo_card.c (part G4).
 *
 * Everything is asked for and taken on the game's thread (PortShop_Step, once a frame while the online menu is up);
 * the calls run on net_http's threads. Only plain numbers and letters cross to the game's code (its pointers are 4 bytes:
 * no pointers in these structures, no system headers here). Nothing here is the game's state: it is only drawn and
 * sent. Never logged: tokens, bodies.
 *
 * The items are "things": a number for each item the shop, the inventory or the loadout named during this run (stable
 * until sign-out), so the game keeps numbers, never ids.
 *
 * The 3D hook (part G3 / Customize's model, waiting for the cosmetics manager, part T3 = gs/net_cosm.c): PortShop_Wear
 * says what the menu's model should wear; without a provider (PortShop_Set3D) it answers PSHOP_3D_NONE and the pages
 * say the piece is not shown on the model yet (the picture is shown instead). */
#ifndef NET_SHOP_H
#define NET_SHOP_H
#ifdef __cplusplus
extern "C" {
#endif

#define PSHOP_THINGS 256  /* items known in one run, at most */
#define PSHOP_ENTRIES 128 /* the shop's entries, at most */
#define PSHOP_CHARAS 161
#define PSHOP_ID_LEN 28   /* 24 hex digits (+ ":L" / ":R" in a delivery) */
#define PSHOP_NAME_LEN 64
#define PSHOP_BUNDLES 32      /* (bundles) the shop's bundles, at most */
#define PSHOP_BUNDLE_ITEMS 10 /* items in one bundle, at most */

enum { PSHOP_ACC = 0, PSHOP_SKIN = 1, PSHOP_BUNDLE = 2 }; /* (a bundle is a thing too: its name and picture) */
/* the seven parts a fighter wears (the .bt3acc's own numbers and the loadout's acc:<part> slots), and the item kind of
   an accessory that is a wrist PAIR (one item, worn on the left wrist, the right one or both) */
enum { PSHOP_HEAD, PSHOP_FACE, PSHOP_NECK, PSHOP_BACK, PSHOP_WRIST_L, PSHOP_WRIST_R, PSHOP_WAIST, PSHOP_PARTS, PSHOP_PAIR = 7 };
enum { PSHOP_COMMON, PSHOP_RARE, PSHOP_SPECIAL, PSHOP_EPIC, PSHOP_LEGENDARY };
/* a list's state */
enum { PSHOP_NONE, PSHOP_LOADING, PSHOP_READY, PSHOP_FAILED };
/* what went wrong, said in plain words by the menu */
enum {
    PSHOP_R_OK = 0,
    PSHOP_R_NO_ZENI,   /* 402 insufficient_zeni */
    PSHOP_R_PRICE,     /* 409 price_changed (price / oldPrice say both) */
    PSHOP_R_OWNED,     /* 409 already_owned */
    PSHOP_R_GONE,      /* 409 not_in_shop / no_season, 404 item_not_found */
    PSHOP_R_DEV,       /* 403 dev_account */
    PSHOP_R_BANNED,    /* 403 banned */
    PSHOP_R_MAINT,     /* 503 maintenance */
    PSHOP_R_RATE,      /* 429 */
    PSHOP_R_NET,       /* no answer / the service could not be reached */
    PSHOP_R_ASLEEP,    /* the service did not wake up in time */
    PSHOP_R_SIGNIN,    /* no session / it could not be renewed (401) */
    PSHOP_R_NOT_OWNED, /* 422 not_owned (Save) */
    PSHOP_R_SLOT,      /* 422 wrong_slot / part_not_allowed (Save) */
    PSHOP_R_OTHER
};
/* the 3D hook's answers */
enum { PSHOP_3D_NONE, PSHOP_3D_LOADING, PSHOP_3D_SHOWN, PSHOP_3D_REJECTED, PSHOP_3D_HIDDEN };

typedef struct {
    int signedIn;
    int shop, inv, load;   /* PSHOP_* of each list */
    int waking;            /* > 0: the service has not answered yet (Render's free plan may be asleep) */
    int error;             /* PSHOP_R_* of the last list that failed */
    int dev;               /* a developer account: everything unlocked, nothing bought */
    int hasBalance, balance, cap;
    int season;            /* its number, 0 = none */
    char seasonName[PSHOP_NAME_LEN];
    int seasonLeft;        /* seconds until it ends (the server's clock), -1 unknown */
    int reused;            /* the shop of an earlier season is the one sold */
    int count[2];          /* the shop's entries: accessories, skins */
    int bundles;           /* (bundles) the shop's bundles */
    int invCount[2];       /* owned: accessories, skins */
} PortShopView;

typedef struct {
    char name[PSHOP_NAME_LEN]; /* in the game's language (es / en), letters the font has */
    int type, rarity;
    int chara, costume;        /* a skin's character 0..160 and costume 0..3; -1 for an accessory */
    int part;                  /* an accessory's part PSHOP_HEAD.. or PSHOP_PAIR; -1 for a skin */
    int owned;                 /* in the inventory (a developer account: everything) */
    int worn;                  /* how many characters wear it (the server's loadout) */
    int retired;               /* owned, but no longer sold */
    int hasPreview;
} PortShopThing;

typedef struct {
    int thing;
    int price;                 /* the normal price */
    int salePrice;             /* -1 none */
    int effective;             /* what is charged now */
    int saleLeft;              /* seconds left of the sale, -1 none / until the season ends */
    int featured, owned;
} PortShopEntry;

typedef struct {
    int state;                 /* PSHOP_NONE, PSHOP_LOADING (sending), PSHOP_READY (done), PSHOP_FAILED */
    int waking;
    int result;                /* PSHOP_R_* */
    int thing, price, oldPrice;
    int balance;               /* after a purchase */
    int bundle;                /* (bundles) the bundle bought, -1 an item */
    int delivered, already;    /* a bundle's items delivered now / owned already */
} PortShopBuy;

/* (bundles, PAQUETES_NOTAS.md) a bundle of the shop: no quality; its price for this player is the server's */
typedef struct {
    int thing;                 /* its name and picture (PortShop_Thing / PortShop_Card) */
    int price;                 /* its list price */
    int itemsPriceNow;         /* the items bought one by one today */
    int savings;
    int yourPrice;             /* what this player pays (what he lacks): the expectedPrice */
    int yourSavings;
    int ownedAll, canBuy, featured;
    int endsLeft;              /* seconds until it ends, -1 none */
    int n;
    int item[PSHOP_BUNDLE_ITEMS], itemOwned[PSHOP_BUNDLE_ITEMS];
} PortShopBundle;

typedef struct {
    int state;                 /* as PortShopBuy's */
    int waking, result;
    int done, total;           /* characters saved / to save */
    int failedChara;           /* the character a 422 was for (its changes put back), -1 none */
} PortShopSave;

/* once a frame while the online menu is up (the game's thread): takes the answers; signed out = everything forgotten */
void PortShop_Step(int signedIn);
void PortShop_MenuOpen(void);
void PortShop_MenuClose(void);
/* asks for the lists in `what` (1 the shop, 2 the inventory, 4 the loadout) when not loaded yet, or always with `again` */
void PortShop_Want(int what, int again);
/* (part rachajuego13) a page of the shop opened by the player: the lists that failed are asked again at once (else they wait their backoff) */
void PortShop_RetryLists(void);
void PortShop_View(PortShopView *out);
int PortShop_Busy(void); /* (testing) a list, a purchase or a Save under way */

int PortShop_Thing(int thing, PortShopThing *out); /* 0 = no such thing */
int PortShop_Allowed(int thing, int chara);        /* an accessory's allowChars / denyChars */
void PortShop_CharaName(int chara, char *out, int max);

int PortShop_Count(int tab);                       /* tab PSHOP_ACC / PSHOP_SKIN */
int PortShop_Entry(int tab, int i, PortShopEntry *out);
int PortShop_BundleCount(void);
int PortShop_Bundle(int i, PortShopBundle *out);
int PortShop_InvCount(int tab);
int PortShop_InvAt(int tab, int i);                /* the thing, -1 */

/* the card picture of a thing (TBO_CARD_BASE + place, gs/tbo_card.h), -1 while there is none; asks for it (the ones
   asked for last come first, two at a time, at most one every 1.5 s from the network: the backend's limits) */
int PortShop_Card(int thing);

/* the zeni the online menu shows at the top right: 1 = the shop knows a newer balance than the profile (opening the
   menu forgets it) */
int PortShop_Zeni(int *has, int *zeni);

/* Buying (an item or, with a bundle's thing, a bundle: POST /tagteam/me/purchase-bundle): a new purchase (a new idemKey) at the price shown / at `price` (after "the price changed"); Again = the same
   purchase sent again (the same idemKey: never charged twice). */
int PortShop_Buy(int entryTab, int entry);
int PortShop_BuyAt(int thing, int price);
int PortShop_BuyAgain(void);
void PortShop_BuyView(PortShopBuy *out);
void PortShop_BuyClear(void);

/* Customize: rows of a character (0 its costume's skin, 1 + part PSHOP_HEAD.. the parts). What it wears there as
   edited (a thing, -1 none); the choices (-1 = none first, then owned things that fit: a skin of this character AND
   costume, an accessory of this part allowed for the character; a pair on both wrist rows); set one. */
#define PSHOP_CROWS (1 + PSHOP_PARTS)
int PortShop_CustGet(int chara, int costume, int row);
int PortShop_CustChoices(int chara, int costume, int row, int *out, int max);
void PortShop_CustSet(int chara, int costume, int row, int thing);
int PortShop_CustServer(int chara, int costume, int row); /* what the server keeps there */
int PortShop_CustDirty(void);                             /* characters with changes not saved */
int PortShop_CustDirtyChara(int chara);
void PortShop_CustDiscard(void);
int PortShop_CustSave(void);                              /* 0 = nothing to save */
void PortShop_SaveView(PortShopSave *out);
void PortShop_SaveClear(void);

/* the menu's model: what it should wear now (things, -1 none); the answer PSHOP_3D_*, percent of a download. Without a
   provider of its own (PortShop_Set3D) it is the cosmetics manager's (gs/net_cosm.c): the checked files on the viewer */
int PortShop_Wear(int chara, int costume, int skin, const int acc[PSHOP_PARTS], int previewOnly, int *percent);
/* (part G3) the look View 2's viewer shows for (chara, costume): a skin's look (8 + ...) once it is checked, else the
   costume; WearOff = the model wears nothing of the shop (the pages without it) */
int PortShop_ViewLook(int chara, int costume);
void PortShop_WearOff(void);
/* (part menus12, B) the group partner's model (View 2's place 3): his saved skin and accessories (the Hub's
   groupCosmetics); returns his skin's look once checked (72 + ...), else -1. chara -1 = everything off. */
int PortShop_MateWear(int chara, int costume);
void PortShop_MateWearOff(void);
/* (fixb13) costume / look here = 0..3, + 4 its battle-damaged version (a skin's torn-clothes model, when it has one).
   View 2 of the online select: place q's look for the player of meeting point slot `slot` (-1 none): his skin's look once
   its file is checked (asked in the background meanwhile), else `look`. Only drawing. */
int PortShop_SelLook(int q, int slot, int chara, int look);
/* (fixb13) Inventory opened: the inventory, the loadout and the cosmetics manager's list asked again (at most once a 5 s) */
void PortShop_InventoryOpened(void);
/* (menu_h_b.c V4_LookApply) the skin's file over the model just read for a look from 8 on: 1 = put */
int Port_ShopViewSkin(int chara, int look, void *model, int size);

#ifndef PORT_SHOP_GAME_SIDE
/* (the port's side only) the 3D provider: the cosmetics manager (part T3) registers this. `skinId` / `accIds[p]` are the
   items' REAL ids ("" none; a pair's real id on PSHOP_WRIST_L / PSHOP_WRIST_R: its "<id>:L" / "<id>:R" delivery entry
   is the provider's to find); previewOnly = not owned (GET /tagteam/me/cosmetics/preview/:item). Returns PSHOP_3D_*. */
typedef int (*PortShopWearFn)(int chara, int costume, const char *skinId, const char *const accIds[7], int previewOnly,
                              int *percent);
void PortShop_Set3D(PortShopWearFn fn);
/* (the port's side) called after a purchase went through: the cosmetics manager asks for /me/cosmetics again */
void PortShop_SetBoughtHook(void (*fn)(void));
#endif

#ifdef __cplusplus
}
#endif
#endif
