/* The cosmetics manager (parts T3 / T4, SHOP_CLIENT_RECON.md 3.1 / 3.7): gs/net_cosm.c.
 *
 * What it does: it knows what this player OWNS and WEARS (GET /tagteam/me/cosmetics, with the file keys) and what the
 * other 3 players of an online session wear (the meeting point's "cosmetics" messages, gs/net_relay4.c), downloads each
 * file it needs on ONE thread of its own (gs/net_http.c), keeps only the encrypted object on disk (gs/online_cache.c,
 * saves/online_cache, 128 MB), decrypts it in memory (gs/tt_asset.c, AES-256-GCM), checks it against the game's data
 * (a skin: plat_skin.c Port_Skin_Check; an accessory: bt3_accessory.c Bt3Acc_Check) and, when a fight is loaded
 * (Port_Cosm_FightBegin, from plat_skin.c Port_Skin_Freeze), gives each fighter what it wears: its skins to
 * Port_Skin_AssignFighter (S1) and its accessories to Bt3Acc_AssignFighter. Whatever is not ready then is the base
 * costume for that WHOLE fight (owner's rule 489-3); it is for the next one.
 * Never blocks the game; nothing here is the game's state (presentation only: the fight and the online digest are the
 * same with or without cosmetics). Keys only in memory, never logged; a log line names a file by 8 hex digits.
 *
 * The screens (Shop / Inventory / Customize, the game's code: src/menu/port_shop.c) read it through the calls below,
 * which COPY into the caller's structs (no pointers inside, no system headers: the game's code includes this file). */
#ifndef NET_COSM_H
#define NET_COSM_H

#ifdef __cplusplus
extern "C" {
#endif

enum { PORT_COSM_ID = 32 };  /* an item id: 24 hex digits, or a wrist pair's hand "<24 hex>:L" / ":R" (26), + NUL; room to spare */
enum { PORT_COSM_SLUG = 64, PORT_COSM_PARTS = 7, PORT_COSM_COSTUMES = 4 };

/* a file's / an item's state (Port_Cosm_State) */
enum {
    PORT_COSM_NONE = 0,     /* not known, or nothing asked for it yet */
    PORT_COSM_QUEUED,       /* asked for, waiting its turn */
    PORT_COSM_DOWNLOADING,  /* being downloaded / read from the disk cache / decrypted / checked */
    PORT_COSM_READY,        /* checked: it will be worn */
    PORT_COSM_REJECTED,     /* the game's check refused it (another shape of model, not a .bt3acc, another part...): never worn */
    PORT_COSM_FAILED        /* could not be had now (network, expired address, bad key / hash): base costume; tried again later */
};

/* the list of owned items (Port_Cosm_View.state) */
enum {
    PORT_COSM_LIST_OFF = 0, /* never asked (no sign-in yet) */
    PORT_COSM_LIST_LOADING, /* GET /me/cosmetics on its way */
    PORT_COSM_LIST_WAKING,  /* the online service is waking up (Render): "Waking up the online service..." */
    PORT_COSM_LIST_READY,
    PORT_COSM_LIST_NO_SESSION, /* not signed in */
    PORT_COSM_LIST_ERROR       /* no answer / refused (error says the code: "banned", "network", "maintenance"...) */
};

enum { PORT_COSM_ACCESSORY = 1, PORT_COSM_SKIN = 2 };

typedef struct PortCosmView {
    int state;        /* PORT_COSM_LIST_* */
    int waking;       /* attempts while the service sleeps */
    int dev;          /* a dev account: the whole catalog is "owned" (files downloaded only on demand) */
    int owned;        /* items in the list (Port_Cosm_OwnedAt 0..owned-1); a wrist pair counts as its two hands */
    int relaySlots;   /* online session: slots whose manifest arrived (bits 0..3) */
    int bytesRam;     /* decrypted bytes kept in memory now */
    int cacheFiles;   /* encrypted objects in saves/online_cache */
    int cacheMb;
    char error[32];
} PortCosmView;

typedef struct PortCosmItem {
    char itemId[PORT_COSM_ID];   /* the delivery key ("<id>:L" / ":R" for a wrist pair's hand) */
    char pairOf[PORT_COSM_ID];   /* a wrist pair's hand: the pair's REAL id (the one PUT /me/loadout takes); else "" */
    char slug[PORT_COSM_SLUG];
    int type;                    /* PORT_COSM_ACCESSORY / PORT_COSM_SKIN */
    int version;
    int chara, costume;          /* a skin's character 0..160 / costume 0..3; -1 for an accessory */
    int part;                    /* an accessory's part 0..6 (head, face, neck, back, wrist_left, wrist_right, waist); -1 skin */
    int available;               /* the backend can deliver its files today */
    int files;                   /* 1 or 2 (a skin's torn-clothes model) */
    int state;                   /* PORT_COSM_* (the item: its worst file) */
    int percent;                 /* while DOWNLOADING: 0..100 */
} PortCosmItem;

/* What one character wears (own loadout from /me/cosmetics): the item ids by costume (skins) and by part (accessories),
   "" = nothing. */
typedef struct PortCosmWorn {
    char skin[PORT_COSM_COSTUMES][PORT_COSM_ID];
    char acc[PORT_COSM_PARTS][PORT_COSM_ID];
} PortCosmWorn;

/* ---- the screens (game thread; every call returns at once) ---- */
/* Asks GET /tagteam/me/cosmetics again (opening the menu, after a purchase / a loadout change). At most once a 4 s. */
void Port_Cosm_Refresh(void);
void Port_Cosm_View(PortCosmView *out);
/* Owned item i (0..owned-1): 1 = filled. */
int Port_Cosm_OwnedAt(int i, PortCosmItem *out);
/* An item by its id (owned, previewed or a rival's): 1 = known. */
int Port_Cosm_Item(const char *itemId, PortCosmItem *out);
/* What this player wears on character `chara` (own loadout); 1 = the list is there (even if nothing is worn). */
int Port_Cosm_Worn(int chara, PortCosmWorn *out);
/* Download / decrypt / check it (the menu's favourite, a Square view); priority: higher first (0 = background). */
void Port_Cosm_Want(const char *itemId, int priority);
/* PORT_COSM_* of an item (and its download in percent, may be NULL). */
int Port_Cosm_State(const char *itemId, int *percent);
/* (G3) See an item of the shop without owning it: GET /tagteam/me/cosmetics/preview/<item> (the backend's 20 / minute and
   60 / hour cap apply: the answer 429 preview_limit shows as FAILED with Port_Cosm_PreviewError "preview_limit"). The
   item then has its files as any other; for the menu's viewer only, never worn in a fight. */
void Port_Cosm_PreviewWant(const char *itemIdOrSlug);
int Port_Cosm_PreviewError(char *out, int size); /* the last preview's error code ("" none); returns its length */
/* (G3) The decrypted file of a READY item for the menu's viewer: copies at most `size` bytes into out; the file's size
   (0 = not ready). damaged = its torn-clothes model. */
int Port_Cosm_CopyFile(const char *itemId, int damaged, void *out, int size);

/* ---- the online session (gs/net_relay4.c, the WebSocket's thread) ---- */
/* One "cosmetics" message of the meeting point about slot `slot` (its whole text; chunks are joined here).
   slot = PORT_COSM_SLOT_IN_TEXT: read it from the message (one the relay's own reader could not take whole). */
enum { PORT_COSM_SLOT_IN_TEXT = 99 };
void Port_Cosm_RelayItems(int slot, const char *json, int len);
/* A new session begins / the session ended: the other players' manifests and their keys are forgotten. */
void Port_Cosm_RelayReset(void);
/* (part menus12, B) The Hub's "groupCosmetics" (the group partner's manifest), no partner any more, and what the partner
   wears on a character (as Port_Cosm_Worn; 1 = his manifest is there). */
void Port_Cosm_MateItems(const char *json, int len);
void Port_Cosm_MateReset(void);
int Port_Cosm_MateWorn(int chara, PortCosmWorn *out);
/* (part menus12, B) his look as the Hub said it (c -1 = no favourite): 1 = said, 0 = not yet (the menu uses his public profile). */
int Port_Cosm_MateLook(int *c, int *cos, int *dmg);
/* (fixb13) the skin the player of the session's meeting point slot wears on (chara, costume 0..3): 1 = its item id in out */
int Port_Cosm_SlotSkin(int slot, int chara, int costume, char *out, int size);

/* ---- the fight (plat_skin.c Port_Skin_Freeze / Port_Skin_Thaw: game thread, at Battle_Load / Battle_Unload) ---- */
void Port_Cosm_FightBegin(void);
void Port_Cosm_FightEnd(void);

#ifdef __cplusplus
}
#endif
#endif
