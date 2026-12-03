/* (parts G1, G2, G3 of the shop client) The shop's data for the online menu: see net_shop.h. */
#ifdef _WIN32
#define _CRT_RAND_S /* (rand_s: the system's random numbers, RtlGenRandom: a purchase's idemKey) */
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "json_lite.h"
#include "net_http.h"
#include "online_cache.h"
#include "tbo_card.h"
#include "menu_translation.h"
#include "net_shop.h"
#include "net_cosm.h"

/* (part G3) the accessories of the online menu's own model (port/src/bt3_accessory.c) */
extern int Bt3Acc_MenuWear(int part, const void *data, long len);
extern int Bt3Acc_MenuWearOn(int m, int part, const void *data, long len); /* (part menus12, B: 1 = the group partner's model) */
extern int Bt3Acc_MenuParts(void);
extern void Bt3Acc_MenuClear(void);

/* ------------------------------------------------------------------------------------------------ the things */
typedef struct {
    char id[PSHOP_ID_LEN];
    char slug[52];
    char nameEs[PSHOP_NAME_LEN], nameEn[PSHOP_NAME_LEN];
    int type, rarity, chara, costume, part;
    uint8_t allow[21], deny[21]; /* allowChars / denyChars as bits (a character in neither list: allowed) */
    int hasAllow, hasDeny;
    int owned, retired;
    char pvSha[65];              /* the preview's sha256 (its "?v="), "" none */
    char pvPath[200];            /* its route */
    int pvAuth;                  /* the inventory's own route needs the token */
    int pvState;                 /* 0 not asked, 1 wanted, 2 asked of the network, 3 a card, 4 failed */
    int pvCall, pvTries;
    int pvNet;                   /* (part shopfix) wanted and not on the disk (checked this frame): may be asked of the network */
    uint64_t pvWant, pvRetryAt;  /* the last frame it was wanted; when a failed one may be tried again */
} Thing;

static Thing sT[PSHOP_THINGS];
static int sTn;

typedef struct {
    int thing, price, salePrice, effective, featured, owned;
    int64_t saleEnds; /* the server's time in seconds, -1 none */
    int tab;
} Entry;

static Entry sE[PSHOP_ENTRIES];
static int sEn;

/* (bundles, PAQUETES_NOTAS.md) the shop's bundles: their own price, the price for this player (what he lacks), no
   quality; the card picture and the name are a thing of type PSHOP_BUNDLE ("B" + its id) */
typedef struct {
    char id[PSHOP_ID_LEN];
    int thing;
    int price, itemsPriceNow, savings, yourPrice, yourSavings, ownedAll, canBuy, featured, n;
    int64_t ends;
    int item[PSHOP_BUNDLE_ITEMS], itemOwned[PSHOP_BUNDLE_ITEMS];
} Bundle;
static Bundle sB[PSHOP_BUNDLES];
static int sBn;
static int sInv[PSHOP_THINGS], sInvN;

/* the loadout: per character, 4 skins (one per costume) then the 7 parts; a thing or -1 */
#define LROWS (4 + PSHOP_PARTS)
static short sSrv[PSHOP_CHARAS][LROWS], sEdit[PSHOP_CHARAS][LROWS];

static struct {
    int signedIn;
    int shop, inv, load;           /* PSHOP_* */
    int shopFresh, invFresh, loadFresh;
    int shopCall, invCall, loadCall;
    int waking, error;
    int dev, hasBalance, balance, cap;
    int season, reused;
    char seasonEs[PSHOP_NAME_LEN], seasonEn[PSHOP_NAME_LEN];
    int64_t seasonEnds, serverAt;  /* the server's time (seconds) of the shop's answer */
    uint64_t serverAtTicks;        /* SDL_GetTicks of that answer */
    int zeniValid, zeni;
    uint64_t frame;
    /* a purchase */
    PortShopBuy buy;
    int buyCall;
    char buyKey[40];
    char buyId[PSHOP_ID_LEN];
    int buyPrice, buyBundle; /* (bundles) buyBundle: the bundle's number + 1, 0 = an item */
    /* Customize's Save */
    PortShopSave save;
    int saveCall, saveChara;
    PortShopWearFn wear;
    void (*bought)(void);
} S;

static int64_t now_server(void);

static void loadout_clear(void) {
    int c, r;
    for (c = 0; c < PSHOP_CHARAS; c++) {
        for (r = 0; r < LROWS; r++) {
            sSrv[c][r] = sEdit[c][r] = -1;
        }
    }
}

static int find_thing(const char *id) {
    int i;
    for (i = 0; i < sTn; i++) {
        if (strcmp(sT[i].id, id) == 0) {
            return i;
        }
    }
    return -1;
}

static int intern(const char *id) {
    int i = find_thing(id);
    if (i >= 0) {
        return i;
    }
    if (sTn >= PSHOP_THINGS || id[0] == 0) {
        return -1;
    }
    i = sTn++;
    memset(&sT[i], 0, sizeof(sT[i]));
    SDL_strlcpy(sT[i].id, id, sizeof(sT[i].id));
    sT[i].chara = sT[i].costume = sT[i].part = -1;
    return i;
}

/* An item's id as the backend gives it (24 hex digits; a slug is never used as the key here). */
static int id_ok(const char *s) {
    int n = 0;
    for (; s[n] != 0; n++) {
        char c = s[n];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return 0;
        }
    }
    return n == 24;
}

/* A name in letters the game's font draws: ASCII and the 2-byte UTF-8 letters (accents, ñ, ¿ ¡) kept; a few
   punctuation marks of 3 bytes made plain; anything else left out. Control characters too. */
static void font_text(const char *in, char *out, size_t size) {
    size_t n = 0;
    const unsigned char *s = (const unsigned char *)in;
    while (*s != 0 && n + 3 < size) {
        if (*s < 0x20) {
            s++;
        } else if (*s < 0x80) {
            out[n++] = (char)*s++;
        } else if ((*s & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
            out[n++] = (char)s[0];
            out[n++] = (char)s[1];
            s += 2;
        } else if ((*s & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
            unsigned cp = ((unsigned)(s[0] & 0x0F) << 12) | ((unsigned)(s[1] & 0x3F) << 6) | (unsigned)(s[2] & 0x3F);
            if (cp == 0x2018 || cp == 0x2019) {
                out[n++] = '\'';
            } else if (cp == 0x201C || cp == 0x201D) {
                out[n++] = '"';
            } else if (cp == 0x2013 || cp == 0x2014) {
                out[n++] = '-';
            }
            s += 3;
        } else {
            s++;
            while ((*s & 0xC0) == 0x80) {
                s++;
            }
        }
    }
    out[n] = 0;
}

static int lang_es(void) {
    const char *l = MenuTranslation_Locale();
    return l != NULL && l[0] == 'e' && l[1] == 's';
}

static int parse_rarity(const JsonDoc *d, int t) {
    static const char *const k[5] = { "common", "rare", "special", "epic", "legendary" };
    int i;
    for (i = 0; i < 5; i++) {
        if (Json_StrEq(d, t, k[i])) {
            return i;
        }
    }
    return 0;
}

static int parse_part(const JsonDoc *d, int t) {
    static const char *const k[8] = { "head", "face", "neck", "back", "wrist_left", "wrist_right", "waist", "wrist_pair" };
    int i;
    for (i = 0; i < 8; i++) {
        if (Json_StrEq(d, t, k[i])) {
            return i;
        }
    }
    return -1;
}

static const char *part_key(int p) {
    static const char *const k[PSHOP_PARTS] = { "head", "face", "neck", "back", "wrist_left", "wrist_right", "waist" };
    return p >= 0 && p < PSHOP_PARTS ? k[p] : "";
}

/* "2027-02-01T03:00:00.000Z" -> seconds since 1970 (UTC), -1 if it is not that shape */
static int64_t iso_time(const char *s) {
    int y, mo, d, h, mi, se;
    int64_t days;
    unsigned yy, era, yoe, doy, doe;
    if (s == NULL || sscanf(s, "%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &h, &mi, &se) != 6 || mo < 1 || mo > 12 || d < 1 || d > 31) {
        return -1;
    }
    yy = (unsigned)(y - (mo <= 2));
    era = yy / 400;
    yoe = yy - era * 400;
    doy = (unsigned)((153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1);
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    days = (int64_t)era * 146097 + (int64_t)doe - 719468;
    return days * 86400 + h * 3600 + mi * 60 + se;
}

static int64_t json_time(const JsonDoc *d, int t) {
    char b[40];
    if (t < 0 || Json_Type(d, t) != JSON_STRING || !Json_String(d, t, b, sizeof(b))) {
        return -1;
    }
    return iso_time(b);
}

/* the names {es, en} of an object member into a thing's / the season's buffers */
static void read_names(const JsonDoc *d, int t, char *es, char *en) {
    char b[160];
    es[0] = en[0] = 0;
    if (Json_String(d, Json_Get(d, t, "es"), b, sizeof(b))) {
        font_text(b, es, PSHOP_NAME_LEN);
    }
    if (Json_String(d, Json_Get(d, t, "en"), b, sizeof(b))) {
        font_text(b, en, PSHOP_NAME_LEN);
    }
    if (es[0] == 0) {
        SDL_strlcpy(es, en, PSHOP_NAME_LEN);
    }
    if (en[0] == 0) {
        SDL_strlcpy(en, es, PSHOP_NAME_LEN);
    }
}

static void bits_read(const JsonDoc *d, int t, uint8_t *bits, int *has) {
    int i, n;
    memset(bits, 0, 21);
    *has = 0;
    if (t < 0 || Json_Type(d, t) != JSON_ARRAY) {
        return;
    }
    *has = 1;
    n = Json_Count(d, t);
    for (i = 0; i < n; i++) {
        int64_t c = Json_IntOr(d, Json_At(d, t, i), -1);
        if (c >= 0 && c < PSHOP_CHARAS) {
            bits[c >> 3] |= (uint8_t)(1u << (c & 7));
        }
    }
}

/* a preview route: "/tagteam/<...>/preview?v=<64 hex>" (the backend's own path), its sha256 */
static void read_preview(Thing *it, const JsonDoc *d, int t, int auth) {
    char p[200];
    const char *v;
    size_t k;
    if (!Json_String(d, t, p, sizeof(p)) || strncmp(p, "/tagteam/", 9) != 0 || (v = strstr(p, "?v=")) == NULL || strlen(v + 3) != 64) {
        return;
    }
    for (k = 0; p[k] != 0; k++) {
        char c = p[k];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == '-' || c == '_' || c == '?' ||
              c == '=' || c == '.')) {
            return;
        }
    }
    for (k = 3; v[k] != 0; k++) {
        if (!((v[k] >= '0' && v[k] <= '9') || (v[k] >= 'a' && v[k] <= 'f'))) {
            return;
        }
    }
    if (strcmp(it->pvSha, v + 3) != 0) { /* a new picture: asked for when drawn */
        SDL_strlcpy(it->pvSha, v + 3, sizeof(it->pvSha));
        if (it->pvCall != 0) {
            NetHttp_Cancel(it->pvCall);
        }
        it->pvCall = 0;
        it->pvState = 0;
        it->pvTries = 0;
    }
    if (!it->pvAuth || auth) { /* (the public route is kept for a thing in the shop; the inventory's otherwise) */
        SDL_strlcpy(it->pvPath, p, sizeof(it->pvPath));
        it->pvAuth = auth;
    }
}

/* What an item object says (the shop's entry or the inventory's item): its thing, or -1. */
static int read_item(const JsonDoc *d, int t, int fromInventory) {
    char id[40], b[64];
    int i, sk, ac;
    Thing *it;
    if (!Json_String(d, Json_Get(d, t, "itemId"), id, sizeof(id)) || !id_ok(id)) {
        return -1;
    }
    i = intern(id);
    if (i < 0) {
        return -1;
    }
    it = &sT[i];
    if (Json_String(d, Json_Get(d, t, "slug"), b, sizeof(b))) {
        SDL_strlcpy(it->slug, b, sizeof(it->slug));
    }
    it->type = Json_StrEq(d, Json_Get(d, t, "type"), "skin") ? PSHOP_SKIN : PSHOP_ACC;
    read_names(d, Json_Get(d, t, "name"), it->nameEs, it->nameEn);
    it->rarity = parse_rarity(d, Json_Get(d, t, "rarity"));
    sk = Json_Get(d, t, "skin");
    ac = Json_Get(d, t, "accessory");
    if (it->type == PSHOP_SKIN && Json_Type(d, sk) == JSON_OBJECT) {
        int64_t c = Json_IntOr(d, Json_Get(d, sk, "character"), -1), k = Json_IntOr(d, Json_Get(d, sk, "costume"), -1);
        it->chara = c >= 0 && c < PSHOP_CHARAS ? (int)c : -1;
        it->costume = k >= 0 && k <= 3 ? (int)k : -1;
        it->part = -1;
    } else if (it->type == PSHOP_ACC && Json_Type(d, ac) == JSON_OBJECT) {
        it->part = parse_part(d, Json_Get(d, ac, "part"));
        it->chara = it->costume = -1;
        if (fromInventory || Json_Get(d, ac, "allowChars") >= 0 || Json_Get(d, ac, "denyChars") >= 0) {
            bits_read(d, Json_Get(d, ac, "allowChars"), it->allow, &it->hasAllow);
            bits_read(d, Json_Get(d, ac, "denyChars"), it->deny, &it->hasDeny);
        }
    }
    read_preview(it, d, Json_Get(d, t, "preview"), fromInventory);
    if (fromInventory) {
        it->owned = 1;
        it->retired = Json_StrEq(d, Json_Get(d, t, "status"), "retired");
    }
    return i;
}

/* --------------------------------------------------------------------------------------------------- the calls */
static int submit(const char *method, const char *path, const char *body, int idempotent, size_t maxBytes, const char *label) {
    NetHttpCall c;
    char why[96];
    int id;
    memset(&c, 0, sizeof(c));
    c.kind = NET_HTTP_API;
    c.method = method;
    c.target = path;
    c.body = body;
    c.auth = 1;
    c.idempotent = idempotent;
    c.maxBytes = maxBytes;
    c.label = label;
    id = NetHttp_Submit(&c, why, sizeof(why));
    if (id == 0) {
        fprintf(stderr, "bt3: shop: %s not asked: %s\n", label, why);
    }
    return id;
}

/* the plain-words reason of an answer that is not what was wanted */
static int reason_of(const NetHttpResult *r) {
    if (r->error != NETHTTP_OK) {
        return r->error == NETHTTP_ERR_ASLEEP ? PSHOP_R_ASLEEP : r->error == NETHTTP_ERR_NO_TOKEN ? PSHOP_R_SIGNIN : PSHOP_R_NET;
    }
    if (r->status == 401) {
        return PSHOP_R_SIGNIN;
    }
    if (r->status == 402) {
        return PSHOP_R_NO_ZENI;
    }
    if (r->status == 429) {
        return PSHOP_R_RATE;
    }
    if (strcmp(r->code, "banned") == 0) {
        return PSHOP_R_BANNED;
    }
    if (strcmp(r->code, "dev_account") == 0) {
        return PSHOP_R_DEV;
    }
    if (strcmp(r->code, "maintenance") == 0) {
        return PSHOP_R_MAINT;
    }
    if (strcmp(r->code, "price_changed") == 0) {
        return PSHOP_R_PRICE;
    }
    if (strcmp(r->code, "already_owned") == 0) {
        return PSHOP_R_OWNED;
    }
    if (strcmp(r->code, "not_in_shop") == 0 || strcmp(r->code, "no_season") == 0 || strcmp(r->code, "item_not_found") == 0 ||
        strcmp(r->code, "bundle_not_found") == 0) {
        return PSHOP_R_GONE;
    }
    if (strcmp(r->code, "not_owned") == 0) {
        return PSHOP_R_NOT_OWNED;
    }
    if (strcmp(r->code, "wrong_slot") == 0 || strcmp(r->code, "part_not_allowed") == 0) {
        return PSHOP_R_SLOT;
    }
    if (r->status >= 500 && r->status <= 504) {
        return PSHOP_R_NET;
    }
    return PSHOP_R_OTHER;
}

/* A finished call: 1 = a 200 with a JSON object (in d: Json_Free it), 0 = an answer to say (r kept: NetHttp_ResultFree),
   -1 = not finished. */
static int take(int id, const char *label, JsonDoc *d, NetHttpResult *r) {
    memset(r, 0, sizeof(*r));
    memset(d, 0, sizeof(*d));
    if (!NetHttp_Take(id, r)) {
        return -1;
    }
    if (r->error == NETHTTP_OK && r->status == 200 && r->body != NULL && Json_Parse(d, r->body, r->len, 0, 0) == JSON_OK &&
        Json_Type(d, 0) == JSON_OBJECT) {
        return 1;
    }
    fprintf(stderr, "bt3: shop: %s: status %d%s%s%s%s\n", label, r->status, r->why[0] ? ", " : "", r->why, r->code[0] ? ", " : "",
            r->code);
    return 0;
}

static void poll_waking(int id) {
    NetHttpResult p;
    if (id != 0 && NetHttp_Poll(id, &p) && p.waking > S.waking) {
        S.waking = p.waking;
    }
}

/* ------------------------------------------------------------------------------------------------- the shop */
static void take_shop(const JsonDoc *d) {
    int i, n, es, t, ss;
    int64_t v;
    S.dev = Json_Bool(d, Json_Get(d, 0, "dev"), 0);
    if (Json_Int(d, Json_Get(d, 0, "balance"), &v) && v >= 0 && v < 1000000000) {
        S.hasBalance = 1;
        S.balance = (int)v;
        S.zeniValid = 1;
        S.zeni = S.balance;
    }
    S.cap = (int)Json_IntOr(d, Json_Get(d, 0, "cap"), 50000);
    S.reused = Json_Bool(d, Json_Get(d, 0, "reused"), 0);
    ss = Json_Get(d, 0, "season");
    S.season = 0;
    S.seasonEs[0] = S.seasonEn[0] = 0;
    S.seasonEnds = -1;
    if (Json_Type(d, ss) == JSON_OBJECT) {
        S.season = (int)Json_IntOr(d, Json_Get(d, ss, "number"), 0);
        read_names(d, Json_Get(d, ss, "name"), S.seasonEs, S.seasonEn);
        S.seasonEnds = json_time(d, Json_Get(d, ss, "endsAt"));
    }
    S.serverAt = json_time(d, Json_Get(d, 0, "serverTime"));
    S.serverAtTicks = SDL_GetTicks();
    sEn = 0;
    es = Json_Get(d, 0, "entries");
    n = Json_Count(d, es);
    for (i = 0; i < n && sEn < PSHOP_ENTRIES; i++) {
        int e = Json_At(d, es, i), th = read_item(d, e, 0);
        Entry *x;
        if (th < 0) {
            continue;
        }
        x = &sE[sEn++];
        x->thing = th;
        x->tab = sT[th].type;
        x->price = (int)Json_IntOr(d, Json_Get(d, e, "price"), 0);
        t = Json_Get(d, e, "salePrice");
        x->salePrice = Json_Type(d, t) == JSON_NUMBER ? (int)Json_IntOr(d, t, -1) : -1;
        x->effective = (int)Json_IntOr(d, Json_Get(d, e, "effectivePrice"), x->salePrice >= 0 ? x->salePrice : x->price);
        x->saleEnds = x->salePrice >= 0 ? json_time(d, Json_Get(d, e, "saleEndsAt")) : -1;
        x->featured = Json_Bool(d, Json_Get(d, e, "featured"), 0);
        x->owned = Json_Bool(d, Json_Get(d, e, "owned"), 0) || S.dev;
        if (x->owned) {
            sT[th].owned = 1;
        }
    }
    /* (bundles) the additive "bundles" array */
    sBn = 0;
    es = Json_Get(d, 0, "bundles");
    n = Json_Count(d, es);
    for (i = 0; i < n && sBn < PSHOP_BUNDLES; i++) {
        int b = Json_At(d, es, i), items = Json_Get(d, b, "items"), k, m;
        char id[40], key[40];
        Bundle *x;
        Thing *bt;
        if (!Json_String(d, Json_Get(d, b, "bundleId"), id, sizeof(id)) || !id_ok(id)) {
            continue;
        }
        SDL_snprintf(key, sizeof(key), "B%s", id);
        if ((t = intern(key)) < 0) {
            continue;
        }
        x = &sB[sBn++];
        memset(x, 0, sizeof(*x));
        SDL_strlcpy(x->id, id, sizeof(x->id));
        x->thing = t;
        bt = &sT[t];
        bt->type = PSHOP_BUNDLE;
        bt->chara = bt->costume = bt->part = -1;
        bt->rarity = 0;
        Json_String(d, Json_Get(d, b, "slug"), bt->slug, sizeof(bt->slug));
        read_names(d, Json_Get(d, b, "name"), bt->nameEs, bt->nameEn);
        read_preview(bt, d, Json_Get(d, b, "preview"), 0);
        x->price = (int)Json_IntOr(d, Json_Get(d, b, "price"), 0);
        x->itemsPriceNow = (int)Json_IntOr(d, Json_Get(d, b, "itemsPriceNow"), 0);
        x->savings = (int)Json_IntOr(d, Json_Get(d, b, "savings"), 0);
        x->yourPrice = (int)Json_IntOr(d, Json_Get(d, b, "yourPrice"), x->price);
        x->yourSavings = (int)Json_IntOr(d, Json_Get(d, b, "yourSavings"), x->savings);
        x->ownedAll = Json_Bool(d, Json_Get(d, b, "ownedAll"), 0);
        x->canBuy = Json_Bool(d, Json_Get(d, b, "canBuy"), !x->ownedAll && !S.dev);
        x->featured = Json_Bool(d, Json_Get(d, b, "featured"), 0);
        x->ends = json_time(d, Json_Get(d, b, "endsAt"));
        m = Json_Count(d, items);
        for (k = 0; k < m && x->n < PSHOP_BUNDLE_ITEMS; k++) {
            int it = Json_At(d, items, k), th = read_item(d, it, 0);
            if (th < 0) {
                continue;
            }
            x->item[x->n] = th;
            x->itemOwned[x->n] = Json_Bool(d, Json_Get(d, it, "owned"), 0) || S.dev;
            if (x->itemOwned[x->n]) {
                sT[th].owned = 1;
            }
            x->n++;
        }
    }
    fprintf(stderr, "bt3: shop: the shop: season %d, %d entries, %d bundles, balance %d%s (at %llu ms)\n", S.season, sEn, sBn, S.hasBalance ? S.balance : -1,
            S.dev ? ", developer account" : "", (unsigned long long)SDL_GetTicks());
}

/* ------------------------------------------------------------------------------------------------- the inventory */
static void take_inventory(const JsonDoc *d) {
    int i, n, items;
    if (Json_Bool(d, Json_Get(d, 0, "dev"), 0)) {
        S.dev = 1;
    }
    for (i = 0; i < sTn; i++) {
        sT[i].owned = 0; /* (what is not listed any more is not owned: a revoked item) */
    }
    sInvN = 0;
    items = Json_Get(d, 0, "items");
    n = Json_Count(d, items);
    for (i = 0; i < n && sInvN < PSHOP_THINGS; i++) {
        int th = read_item(d, Json_At(d, items, i), 1);
        if (th >= 0) {
            int k, dup = 0;
            for (k = 0; k < sInvN; k++) {
                dup |= sInv[k] == th;
            }
            if (!dup) {
                sInv[sInvN++] = th;
            }
        }
    }
    for (i = 0; i < sEn; i++) { /* the shop's cards follow */
        sE[i].owned = sT[sE[i].thing].owned || S.dev;
    }
    fprintf(stderr, "bt3: shop: the inventory: %d items%s\n", sInvN, S.dev ? " (developer account)" : "");
}

/* ------------------------------------------------------------------------------------------------- the loadout */
/* {"chars": {"14": {"skins": {"0": {"itemId", "slug"}}, "acc": {"head": {...}}}}}: the server's table */
static void take_loadout(const JsonDoc *d) {
    int chars = Json_Get(d, 0, "chars"), n = Json_Count(d, chars), i, c, r;
    short old[PSHOP_CHARAS][LROWS];
    memcpy(old, sSrv, sizeof(old));
    for (c = 0; c < PSHOP_CHARAS; c++) {
        for (r = 0; r < LROWS; r++) {
            sSrv[c][r] = -1;
        }
    }
    for (i = 0; i < n; i++) {
        int key = Json_KeyAt(d, chars, i), val = Json_ValueOfKey(d, key), sk, ac, k, m;
        char kb[16], id[40];
        int64_t ch;
        if (!Json_String(d, key, kb, sizeof(kb)) || (ch = SDL_strtol(kb, NULL, 10)) < 0 || ch >= PSHOP_CHARAS) {
            continue;
        }
        sk = Json_Get(d, val, "skins");
        m = Json_Count(d, sk);
        for (k = 0; k < m; k++) {
            int kk = Json_KeyAt(d, sk, k), vv = Json_ValueOfKey(d, kk), costume;
            if (!Json_String(d, kk, kb, sizeof(kb)) || kb[1] != 0 || kb[0] < '0' || kb[0] > '3') {
                continue;
            }
            costume = kb[0] - '0';
            if (Json_String(d, Json_Get(d, vv, "itemId"), id, sizeof(id)) && id_ok(id)) {
                int th = intern(id);
                if (th >= 0) {
                    sT[th].type = PSHOP_SKIN;
                    sSrv[ch][costume] = (short)th;
                }
            }
        }
        ac = Json_Get(d, val, "acc");
        m = Json_Count(d, ac);
        for (k = 0; k < m; k++) {
            int kk = Json_KeyAt(d, ac, k), vv = Json_ValueOfKey(d, kk), p;
            if ((p = parse_part(d, kk)) < 0 || p >= PSHOP_PARTS) {
                continue;
            }
            if (Json_String(d, Json_Get(d, vv, "itemId"), id, sizeof(id)) && id_ok(id)) {
                int th = intern(id);
                if (th >= 0) {
                    sSrv[ch][4 + p] = (short)th;
                }
            }
        }
    }
    /* the edited copy: a character without changes follows the server */
    for (c = 0; c < PSHOP_CHARAS; c++) {
        if (memcmp(sEdit[c], old[c], sizeof(old[c])) == 0) {
            memcpy(sEdit[c], sSrv[c], sizeof(sSrv[c]));
        }
    }
    fprintf(stderr, "bt3: shop: the loadout: %d characters\n", n);
}

/* ------------------------------------------------------------------------------------------------- the pictures */
/* (part shopfix, owner's option (a)) The pace of the pictures asked of the network: the visible page's at once (a burst
   of up to PV_BURST first tries), then one a second (PV_REFILL_MS); a retry of a failed one keeps the old slow pace
   (one each PV_SLOW_MS, 2 at a time). NEVER more than PV_MAX_MIN requests in any 60 s (the backend's limit on the public
   route is 60 a minute per address): every request really sent counts (NetHttp's own retries too: a running call
   reserves its worst case, PV_ATTEMPTS_MAX), and a failure stops new ones for a while (2 s doubling to 60 s, or the
   server's Retry-After). Outside S: a sign-out (forget) does not reset the window. The disk cache has no limit. */
#define PV_BURST 8
#define PV_REFILL_MS 1000u
#define PV_SLOW_MS 1500u
#define PV_MAX_MIN 40
#define PV_WINDOW_MS 60000u
#define PV_ATTEMPTS_MAX 4 /* one + two 429 tries + one 401 renewal (no waiting for a sleeping service: wakeBudgetMs -1) */
static struct {
    uint64_t sent[64]; /* when each of the last requests was sent (a ring) */
    int at, init;
    int64_t tokens;    /* the burst's tokens x 1000 */
    uint64_t tokensAt, holdUntil, lastSlow;
    int backoffMs;
} sPv;

static void pv_count(uint64_t now, int n) {
    while (n-- > 0) {
        sPv.sent[sPv.at] = now;
        sPv.at = (sPv.at + 1) % 64;
    }
}

static int pv_in_window(uint64_t now) {
    int i, n = 0;
    for (i = 0; i < 64; i++) {
        n += sPv.sent[i] != 0 && sPv.sent[i] + PV_WINDOW_MS > now;
    }
    return n;
}

static void preview_step(void) {
    int i, inflight = 0, best = -1, local = 0, slow;
    uint64_t now = SDL_GetTicks();
    if (!sPv.init) {
        sPv.init = 1;
        sPv.tokens = PV_BURST * 1000;
        sPv.tokensAt = now;
    }
    sPv.tokens += (int64_t)(now - sPv.tokensAt) * 1000 / PV_REFILL_MS;
    sPv.tokensAt = now;
    if (sPv.tokens > PV_BURST * 1000) {
        sPv.tokens = PV_BURST * 1000;
    }
    for (i = 0; i < sTn; i++) {
        Thing *t = &sT[i];
        if (t->pvState == 2) {
            NetHttpResult r;
            memset(&r, 0, sizeof(r));
            if (NetHttp_Take(t->pvCall, &r)) {
                char why[96];
                t->pvCall = 0;
                pv_count(now, r.attempts - 1); /* (the submit counted one) */
                if (r.error == NETHTTP_OK && r.status == 200 && r.body != NULL && PortCard_Put(t->pvSha, r.body, r.len, why, sizeof(why)) >= 0) {
                    OCache_Put(OCACHE_PICTURE, t->pvSha, r.body, r.len);
                    t->pvState = 3;
                    sPv.backoffMs = 0;
                    fprintf(stderr, "bt3: shop: preview %.8s: in at %llu ms (%d requests in the last 60 s)\n", t->pvSha, (unsigned long long)now,
                            pv_in_window(now));
                } else {
                    t->pvState = 4;
                    t->pvRetryAt = now + (t->pvTries < 3 ? 20000u : 600000u);
                    sPv.backoffMs = sPv.backoffMs < 2000 ? 2000 : sPv.backoffMs >= 30000 ? 60000 : sPv.backoffMs * 2;
                    sPv.holdUntil = now + (uint64_t)(r.retryAfterSec * 1000 > sPv.backoffMs ? r.retryAfterSec * 1000 : sPv.backoffMs);
                    sPv.tokens = 0;
                    fprintf(stderr, "bt3: shop: preview %.8s: status %d %s (no new picture for %d ms)\n", t->pvSha, r.status, r.why,
                            (int)(sPv.holdUntil - now));
                }
                NetHttp_ResultFree(&r);
            } else {
                inflight++;
            }
        }
    }
    for (i = 0; i < sTn; i++) {
        Thing *t = &sT[i];
        if (t->pvState == 4 && now >= t->pvRetryAt && t->pvWant + 2 >= S.frame) {
            t->pvState = 1;
        }
        if (t->pvState == 1 && t->pvWant + 2 >= S.frame) { /* (wanted in the last frames: on the screen) */
            uint8_t *data = NULL;
            size_t len = 0;
            if (local < 4 && OCache_Get(OCACHE_PICTURE, t->pvSha, TBO_CARD_PNG_MAX, &data, &len)) {
                char why[96];
                local++;
                t->pvState = PortCard_Put(t->pvSha, data, len, why, sizeof(why)) >= 0 ? 3 : 4;
                t->pvRetryAt = now + 600000u;
                OCache_FreeData(data, len);
                continue;
            }
            t->pvNet = local < 4 || !OCache_Has(OCACHE_PICTURE, t->pvSha); /* (on the disk but not read this frame: the next) */
        }
    }
    for (;;) { /* as many as the pace lets go now (the visible page's burst in one frame) */
        Thing *t;
        NetHttpCall c;
        char why[96], label[24];
        best = -1;
        for (i = 0; i < sTn; i++) {
            Thing *u = &sT[i];
            /* the newest wanted; among those, a first try before a retry */
            if (u->pvState == 1 && u->pvNet && u->pvWant + 2 >= S.frame &&
                (best < 0 || u->pvWant > sT[best].pvWant || (u->pvWant == sT[best].pvWant && u->pvTries == 0 && sT[best].pvTries > 0))) {
                best = i;
            }
        }
        slow = best >= 0 && sT[best].pvTries > 0;
        if (best < 0 || now < sPv.holdUntil || pv_in_window(now) + inflight * (PV_ATTEMPTS_MAX - 1) + PV_ATTEMPTS_MAX > PV_MAX_MIN ||
            !(slow ? inflight < 2 && now >= sPv.lastSlow + PV_SLOW_MS : inflight < PV_BURST && sPv.tokens >= 1000)) {
            break;
        }
        t = &sT[best];
        memset(&c, 0, sizeof(c));
        SDL_snprintf(label, sizeof(label), "preview %.8s", t->pvSha);
        c.kind = NET_HTTP_API;
        c.method = "GET";
        c.target = t->pvPath;
        c.auth = t->pvAuth;
        c.idempotent = 1;
        c.maxBytes = TBO_CARD_PNG_MAX;
        c.wakeBudgetMs = -1; /* (a sleeping service is waited for by the shop's own list, not by 8 pictures) */
        c.label = label;
        t->pvCall = NetHttp_Submit(&c, why, sizeof(why));
        t->pvTries++;
        if (slow) {
            sPv.lastSlow = now;
        } else {
            sPv.tokens -= 1000;
        }
        if (t->pvCall != 0) {
            inflight++;
            pv_count(now, 1);
            fprintf(stderr, "bt3: shop: preview %.8s: asked at %llu ms (%s, %d requests in the last 60 s)\n", t->pvSha, (unsigned long long)now,
                    slow ? "a retry" : "first try", pv_in_window(now));
        }
        t->pvState = t->pvCall != 0 ? 2 : 4;
        t->pvRetryAt = now + 20000u;
    }
}

int PortShop_Card(int thing) {
    Thing *t;
    int id;
    if (thing < 0 || thing >= sTn) {
        return -1;
    }
    t = &sT[thing];
    if (t->pvSha[0] == 0 || t->pvPath[0] == 0) {
        return -1;
    }
    t->pvWant = S.frame;
    id = PortCard_Find(t->pvSha);
    if (id >= 0) {
        t->pvState = 3;
        return id;
    }
    if (t->pvState == 0 || t->pvState == 3) { /* (never asked, or its place went to another card: the disk has it) */
        t->pvState = 1;
    }
    return -1;
}

/* ------------------------------------------------------------------------------------------------- buying */
static void new_key(char *out) {
    static const char hx[] = "0123456789abcdef";
    int i;
    for (i = 0; i < 4; i++) {
        uint32_t v = 0;
        int k;
#ifdef _WIN32
        unsigned int r;
        if (rand_s(&r) == 0) {
            v = (uint32_t)r;
        } else
#else
        FILE *f = fopen("/dev/urandom", "rb");
        if (f != NULL) {
            if (fread(&v, 1, sizeof(v), f) != sizeof(v)) {
                v = 0;
            }
            fclose(f);
        }
        if (v == 0)
#endif
        {
            v = (uint32_t)SDL_rand_bits() ^ (uint32_t)SDL_GetPerformanceCounter();
        }
        for (k = 0; k < 8; k++) {
            out[i * 8 + k] = hx[(v >> (k * 4)) & 15];
        }
    }
    out[32] = 0;
}

static void buy_send(void) {
    char body[200], q[64];
    Json_Quote(q, sizeof(q), S.buyId);
    SDL_snprintf(body, sizeof(body), "{\"%s\":%s,\"expectedPrice\":%d,\"idemKey\":\"%s\"}", S.buyBundle ? "bundleId" : "itemId", q, S.buyPrice,
                 S.buyKey);
    S.buyCall = submit("POST", S.buyBundle ? "/tagteam/me/purchase-bundle" : "/tagteam/me/purchase", body, 1, 64 * 1024, "purchase");
    S.buy.state = S.buyCall != 0 ? PSHOP_LOADING : PSHOP_FAILED;
    S.buy.result = S.buyCall != 0 ? PSHOP_R_OK : PSHOP_R_NET;
    S.buy.waking = 0;
    fprintf(stderr, "bt3: shop: purchase of %s for %d asked (key %.6s...)\n", S.buyId, S.buyPrice, S.buyKey);
}

int PortShop_BuyAt(int thing, int price) {
    if (thing < 0 || thing >= sTn || S.buy.state == PSHOP_LOADING || S.dev || !S.signedIn) {
        return 0;
    }
    memset(&S.buy, 0, sizeof(S.buy));
    S.buy.thing = thing;
    S.buy.price = price;
    S.buy.bundle = -1;
    S.buyBundle = 0;
    SDL_strlcpy(S.buyId, sT[thing].id, sizeof(S.buyId));
    S.buyPrice = price;
    if (sT[thing].type == PSHOP_BUNDLE) { /* (a bundle: its own route, its id without the "B") */
        int b;
        for (b = 0; b < sBn && sB[b].thing != thing; b++) {
        }
        if (b >= sBn) {
            return 0;
        }
        S.buyBundle = b + 1;
        S.buy.bundle = b;
        SDL_strlcpy(S.buyId, sB[b].id, sizeof(S.buyId));
    }
    new_key(S.buyKey); /* (a new purchase the player confirmed: a new key) */
    buy_send();
    return 1;
}

int PortShop_Buy(int tab, int entry) {
    PortShopEntry e;
    if (!PortShop_Entry(tab, entry, &e)) {
        return 0;
    }
    return PortShop_BuyAt(e.thing, e.effective);
}

int PortShop_BuyAgain(void) {
    if (S.buyKey[0] == 0 || S.buy.state == PSHOP_LOADING || S.buy.state == PSHOP_READY) {
        return 0;
    }
    buy_send(); /* (the same idemKey: the server answers the same purchase, never a second charge) */
    return 1;
}

void PortShop_BuyView(PortShopBuy *out) {
    *out = S.buy;
}

void PortShop_BuyClear(void) {
    if (S.buy.state != PSHOP_LOADING) {
        memset(&S.buy, 0, sizeof(S.buy));
        S.buyKey[0] = 0;
    }
}

static void buy_step(void) {
    JsonDoc d;
    NetHttpResult r;
    int got;
    if (S.buyCall == 0) {
        return;
    }
    {
        NetHttpResult p;
        if (NetHttp_Poll(S.buyCall, &p)) {
            S.buy.waking = p.waking;
        }
    }
    got = take(S.buyCall, "purchase", &d, &r);
    if (got < 0) {
        return;
    }
    S.buyCall = 0;
    S.buy.waking = 0;
    if (got == 1) {
        int64_t v;
        S.buy.state = PSHOP_READY;
        S.buy.result = PSHOP_R_OK;
        if (Json_Int(&d, Json_Get(&d, 0, "balance"), &v) && v >= 0) {
            S.buy.balance = (int)v;
            S.balance = (int)v;
            S.hasBalance = 1;
            S.zeniValid = 1;
            S.zeni = (int)v;
        }
        if (S.buyBundle) { /* (a bundle: what it delivered now, what was owned already) */
            int its = Json_Get(&d, 0, "items"), al = Json_Get(&d, 0, "alreadyOwned"), k, m = Json_Count(&d, its);
            char id[40];
            S.buy.delivered = m;
            S.buy.already = Json_Count(&d, al);
            for (k = 0; k < m; k++) {
                int th;
                if (Json_String(&d, Json_Get(&d, Json_At(&d, its, k), "id"), id, sizeof(id)) && (th = find_thing(id)) >= 0) {
                    sT[th].owned = 1;
                }
            }
        } else {
            sT[S.buy.thing].owned = 1;
        }
        {
            int i;
            for (i = 0; i < sEn; i++) {
                if (sT[sE[i].thing].owned) {
                    sE[i].owned = 1;
                }
            }
        }
        fprintf(stderr, "bt3: shop: bought %s for %d, balance %d\n", S.buyId, (int)Json_IntOr(&d, Json_Get(&d, 0, "pricePaid"), -1),
                S.buy.balance);
        Json_Free(&d);
        S.invFresh = S.loadFresh = 0; /* (the inventory has it now) */
        PortShop_Want(S.buyBundle ? 3 : 2, 1); /* (a bundle: the shop too, its prices for what is left) */
        if (S.bought != NULL) {
            S.bought();
        } else {
            Port_Cosm_Refresh(); /* (part G3) the cosmetics manager: the new item's files */
        }
    } else {
        S.buy.result = reason_of(&r);
        S.buy.state = PSHOP_FAILED;
        if (S.buy.result == PSHOP_R_PRICE && r.body != NULL && Json_Parse(&d, r.body, r.len, 0, 0) == JSON_OK) {
            S.buy.oldPrice = S.buyPrice;
            S.buy.price = (int)Json_IntOr(&d, Json_Get(&d, 0, "price"), S.buyPrice);
            Json_Free(&d);
        }
        if (S.buy.result == PSHOP_R_OWNED) {
            if (!S.buyBundle) {
                sT[S.buy.thing].owned = 1;
            }
            PortShop_Want(2, 1);
        }
        if (S.buy.result == PSHOP_R_GONE || S.buy.result == PSHOP_R_PRICE || S.buy.result == PSHOP_R_NO_ZENI || S.buy.result == PSHOP_R_OWNED) {
            S.shopFresh = 0;
            PortShop_Want(1, 1); /* (the shop again: its prices, the balance, what is sold) */
        }
        if (S.buy.result != PSHOP_R_NET && S.buy.result != PSHOP_R_ASLEEP) {
            S.buyKey[0] = 0; /* (an answer that is final for this purchase: a retry is a new purchase) */
        }
        fprintf(stderr, "bt3: shop: purchase not done: reason %d\n", S.buy.result);
    }
    NetHttp_ResultFree(&r);
}

/* ------------------------------------------------------------------------------------------------- Customize */
static int lrow(int costume, int row) {
    return row == 0 ? (costume & 3) : 3 + row;
}

int PortShop_CustGet(int chara, int costume, int row) {
    if (chara < 0 || chara >= PSHOP_CHARAS || row < 0 || row >= PSHOP_CROWS) {
        return -1;
    }
    return sEdit[chara][lrow(costume, row)];
}

int PortShop_CustServer(int chara, int costume, int row) {
    if (chara < 0 || chara >= PSHOP_CHARAS || row < 0 || row >= PSHOP_CROWS) {
        return -1;
    }
    return sSrv[chara][lrow(costume, row)];
}

int PortShop_Allowed(int thing, int chara) {
    const Thing *t;
    if (thing < 0 || thing >= sTn || chara < 0 || chara >= PSHOP_CHARAS) {
        return 0;
    }
    t = &sT[thing];
    if (t->type == PSHOP_SKIN) {
        return t->chara == chara;
    }
    if (t->hasAllow && !(t->allow[chara >> 3] & (1u << (chara & 7)))) {
        return 0;
    }
    if (t->hasDeny && (t->deny[chara >> 3] & (1u << (chara & 7)))) {
        return 0;
    }
    return 1;
}

static int fits(const Thing *t, int ti, int chara, int costume, int row) {
    if (!t->owned && !S.dev) {
        return 0;
    }
    if (row == 0) {
        return t->type == PSHOP_SKIN && t->chara == chara && t->costume == (costume & 3);
    }
    if (t->type != PSHOP_ACC || !PortShop_Allowed(ti, chara)) {
        return 0;
    }
    if (row - 1 == PSHOP_WRIST_L || row - 1 == PSHOP_WRIST_R) {
        return t->part == PSHOP_PAIR || t->part == row - 1; /* (the pair on both wrists; an old single wrist on its own side) */
    }
    return t->part == row - 1;
}

int PortShop_CustChoices(int chara, int costume, int row, int *out, int max) {
    int n = 0, i;
    if (max < 1) {
        return 0;
    }
    out[n++] = -1;
    for (i = 0; i < sInvN && n < max; i++) {
        int th = sInv[i];
        if (fits(&sT[th], th, chara, costume, row)) {
            out[n++] = th;
        }
    }
    {   /* what is worn there and not in the list (the inventory not in yet): kept as a choice */
        int cur = PortShop_CustGet(chara, costume, row), k, in = cur < 0;
        for (k = 0; k < n; k++) {
            in |= out[k] == cur;
        }
        if (!in && n < max) {
            out[n++] = cur;
        }
    }
    return n;
}

void PortShop_CustSet(int chara, int costume, int row, int thing) {
    if (chara < 0 || chara >= PSHOP_CHARAS || row < 0 || row >= PSHOP_CROWS || S.save.state == PSHOP_LOADING) {
        return;
    }
    sEdit[chara][lrow(costume, row)] = (short)(thing >= 0 && thing < sTn ? thing : -1);
    fprintf(stderr, "bt3: shop: Customize: character %d costume %d row %d -> %s\n", chara, costume, row, thing >= 0 && thing < sTn ? sT[thing].slug : "none");
}

int PortShop_CustDirtyChara(int chara) {
    return chara >= 0 && chara < PSHOP_CHARAS && memcmp(sEdit[chara], sSrv[chara], sizeof(sSrv[chara])) != 0;
}

int PortShop_CustDirty(void) {
    int c, n = 0;
    for (c = 0; c < PSHOP_CHARAS; c++) {
        n += PortShop_CustDirtyChara(c);
    }
    return n;
}

void PortShop_CustDiscard(void) {
    if (S.save.state != PSHOP_LOADING) {
        memcpy(sEdit, sSrv, sizeof(sSrv));
    }
}

/* the first character with changes: one PUT /tagteam/me/loadout with only what changed ({"character", "skins"?, "acc"?}) */
static void save_next(void) {
    char body[1024], q[64];
    int c, r, n, anyS = 0, anyA = 0;
    for (c = 0; c < PSHOP_CHARAS && !PortShop_CustDirtyChara(c); c++) {
    }
    if (c >= PSHOP_CHARAS) {
        S.save.state = PSHOP_READY;
        S.save.result = PSHOP_R_OK;
        fprintf(stderr, "bt3: shop: Customize saved (%d characters)\n", S.save.done);
        return;
    }
    n = SDL_snprintf(body, sizeof(body), "{\"character\":%d", c);
    for (r = 0; r < 4; r++) {
        int e = sEdit[c][r];
        if (e == sSrv[c][r]) {
            continue;
        }
        n += SDL_snprintf(body + n, sizeof(body) - n, "%s\"%d\":", anyS ? "," : ",\"skins\":{", r);
        anyS = 1;
        if (e >= 0) {
            Json_Quote(q, sizeof(q), sT[e].id);
            n += SDL_snprintf(body + n, sizeof(body) - n, "%s", q);
        } else {
            n += SDL_snprintf(body + n, sizeof(body) - n, "null");
        }
    }
    if (anyS) {
        n += SDL_snprintf(body + n, sizeof(body) - n, "}");
    }
    for (r = 4; r < LROWS; r++) {
        int e = sEdit[c][r];
        if (e == sSrv[c][r]) {
            continue;
        }
        n += SDL_snprintf(body + n, sizeof(body) - n, "%s\"%s\":", anyA ? "," : ",\"acc\":{", part_key(r - 4));
        anyA = 1;
        if (e >= 0) {
            Json_Quote(q, sizeof(q), sT[e].id); /* (a pair: its REAL id, on one wrist or both) */
            n += SDL_snprintf(body + n, sizeof(body) - n, "%s", q);
        } else {
            n += SDL_snprintf(body + n, sizeof(body) - n, "null");
        }
    }
    if (anyA) {
        n += SDL_snprintf(body + n, sizeof(body) - n, "}");
    }
    SDL_snprintf(body + n, sizeof(body) - n, "}");
    S.saveChara = c;
    S.saveCall = submit("PUT", "/tagteam/me/loadout", body, 1, 256 * 1024, "loadout save");
    if (S.saveCall == 0) {
        S.save.state = PSHOP_FAILED;
        S.save.result = PSHOP_R_NET;
    }
    fprintf(stderr, "bt3: shop: Customize: saving character %d\n", c);
}

int PortShop_CustSave(void) {
    int n = PortShop_CustDirty();
    if (n == 0 || S.save.state == PSHOP_LOADING || !S.signedIn) {
        return 0;
    }
    memset(&S.save, 0, sizeof(S.save));
    S.save.state = PSHOP_LOADING;
    S.save.total = n;
    S.save.failedChara = -1;
    save_next();
    return 1;
}

void PortShop_SaveView(PortShopSave *out) {
    *out = S.save;
}

void PortShop_SaveClear(void) {
    if (S.save.state != PSHOP_LOADING) {
        memset(&S.save, 0, sizeof(S.save));
        S.save.failedChara = -1;
    }
}

static void save_step(void) {
    JsonDoc d;
    NetHttpResult r;
    int got;
    if (S.saveCall == 0) {
        return;
    }
    {
        NetHttpResult p;
        if (NetHttp_Poll(S.saveCall, &p)) {
            S.save.waking = p.waking;
        }
    }
    got = take(S.saveCall, "loadout save", &d, &r);
    if (got < 0) {
        return;
    }
    S.saveCall = 0;
    S.save.waking = 0;
    if (got == 1) {
        short keep[LROWS];
        int c = S.saveChara;
        memcpy(keep, sEdit[c], sizeof(keep));
        take_loadout(&d); /* (the answer is the whole loadout, as the GET) */
        Json_Free(&d);
        if (memcmp(sSrv[c], keep, sizeof(keep)) != 0) { /* the server kept something else: shown as it is */
            fprintf(stderr, "bt3: shop: Customize: the server kept another loadout for character %d\n", c);
            memcpy(sEdit[c], sSrv[c], sizeof(keep));
        }
        S.save.done++;
        Port_Cosm_Refresh(); /* (part G3) what this player wears changed */
        save_next();
    } else {
        S.save.result = reason_of(&r);
        S.save.state = PSHOP_FAILED;
        if (r.status == 422) { /* not owned / wrong slot: that character back to what the server keeps */
            S.save.failedChara = S.saveChara;
            memcpy(sEdit[S.saveChara], sSrv[S.saveChara], sizeof(sSrv[0]));
            S.loadFresh = S.invFresh = 0;
            PortShop_Want(6, 1);
        }
    }
    NetHttp_ResultFree(&r);
}

/* ------------------------------------------------------------------------------------------------- the lists */
/* (part rachajuego13, the owner: "10 fps") the menu asks for the inventory and the loadout once a FRAME (PortShop_Frame:
   PortShop_Want(6, 0), "asked once"), but a failed answer (401, 5xx, no answer) cleared "fresh", so the next frame asked
   again: thousands of requests and log lines. Now a list that failed is not asked again by itself (again = 0) before 5 s,
   doubled at each failure in a row up to 5 minutes; a player's own action (again = 1) asks at once, as before. */
#define LIST_BACK_MS 5000u
#define LIST_BACK_MAX_MS (5u * 60u * 1000u)
static uint64_t sListRetryAt[3];
static int sListFails[3];
static int list_wait(int k, int again) {
    return !again && sListRetryAt[k] != 0 && SDL_GetTicks() < sListRetryAt[k];
}
/* (part rachajuego13) the player opened a page of the shop: a list that failed may be asked again at once */
void PortShop_RetryLists(void) {
    memset(sListRetryAt, 0, sizeof(sListRetryAt));
}
void PortShop_Want(int what, int again) {
    if (!S.signedIn) {
        return;
    }
    if ((what & 1) && S.shopCall == 0 && (again || !S.shopFresh) && !list_wait(0, again)) {
        S.shopCall = submit("GET", "/tagteam/me/shop", NULL, 1, 1024 * 1024, "shop");
        S.shopFresh = 1;
        S.shop = S.shop == PSHOP_READY ? PSHOP_READY : PSHOP_LOADING;
    }
    if ((what & 2) && S.invCall == 0 && (again || !S.invFresh) && !list_wait(1, again)) {
        S.invCall = submit("GET", "/tagteam/me/inventory", NULL, 1, 1024 * 1024, "inventory");
        S.invFresh = 1;
        S.inv = S.inv == PSHOP_READY ? PSHOP_READY : PSHOP_LOADING;
    }
    if ((what & 4) && S.loadCall == 0 && (again || !S.loadFresh) && !list_wait(2, again)) {
        S.loadCall = submit("GET", "/tagteam/me/loadout", NULL, 1, 512 * 1024, "loadout");
        S.loadFresh = 1;
        S.load = S.load == PSHOP_READY ? PSHOP_READY : PSHOP_LOADING;
    }
}

/* (fixb13, the owner: "al entrar al menu de inventario debería hacer el chequeo del inventario") Opening Inventory asks the
   inventory and the loadout again (not only once per visit of the online menu), and the cosmetics manager's own list (an
   item given / bought elsewhere gets its files). At most once a 5 s: going in and out quickly does not repeat it. */
void PortShop_InventoryOpened(void) {
    static uint64_t at;
    uint64_t now = SDL_GetTicks();
    if (!S.signedIn) {
        return;
    }
    if (at != 0 && now - at < 5000u) {
        PortShop_Want(6, 0);
        return;
    }
    at = now ? now : 1;
    PortShop_Want(6, 1);
    Port_Cosm_Refresh();
    fprintf(stderr, "bt3: shop: Inventory opened: the inventory, the loadout and the cosmetics list asked again\n");
}

static void list_step(int *call, int *state, int *fresh, const char *label, void (*fn)(const JsonDoc *)) {
    JsonDoc d;
    NetHttpResult r;
    int got, k = call == &S.shopCall ? 0 : call == &S.invCall ? 1 : 2;
    if (*call == 0) {
        return;
    }
    poll_waking(*call);
    got = take(*call, label, &d, &r);
    if (got < 0) {
        return;
    }
    *call = 0;
    if (got == 1) {
        fn(&d);
        Json_Free(&d);
        *state = PSHOP_READY;
        sListFails[k] = 0; /* (part rachajuego13) */
        sListRetryAt[k] = 0;
    } else {
        uint32_t back = LIST_BACK_MS;
        int i;
        S.error = reason_of(&r);
        *fresh = 0;
        sListFails[k]++; /* (part rachajuego13) not asked again by itself for a while */
        for (i = 1; i < sListFails[k] && back < LIST_BACK_MAX_MS; i++) {
            back *= 2u;
        }
        back = back > LIST_BACK_MAX_MS ? LIST_BACK_MAX_MS : back;
        sListRetryAt[k] = SDL_GetTicks() + back;
        fprintf(stderr, "bt3: shop: %s: not asked again by itself for %u s (failure %d in a row)\n", label, back / 1000u, sListFails[k]);
        if (*state != PSHOP_READY) {
            *state = PSHOP_FAILED;
        }
    }
    NetHttp_ResultFree(&r);
}

static void forget(void) {
    int i;
    memset(sListRetryAt, 0, sizeof(sListRetryAt)); /* (part rachajuego13) */
    memset(sListFails, 0, sizeof(sListFails));
    if (S.shopCall) {
        NetHttp_Cancel(S.shopCall);
    }
    if (S.invCall) {
        NetHttp_Cancel(S.invCall);
    }
    if (S.loadCall) {
        NetHttp_Cancel(S.loadCall);
    }
    if (S.buyCall) {
        NetHttp_Cancel(S.buyCall);
    }
    if (S.saveCall) {
        NetHttp_Cancel(S.saveCall);
    }
    for (i = 0; i < sTn; i++) {
        if (sT[i].pvCall) {
            NetHttp_Cancel(sT[i].pvCall);
        }
    }
    {
        PortShopWearFn w = S.wear;
        void (*b)(void) = S.bought;
        memset(&S, 0, sizeof(S));
        S.wear = w;
        S.bought = b;
    }
    S.save.failedChara = -1;
    sTn = sEn = sInvN = sBn = 0;
    loadout_clear();
}

void PortShop_Step(int signedIn) {
    static int once;
    if (!once) {
        once = 1;
        forget();
    }
    S.frame++;
    if (!signedIn) {
        if (S.signedIn) {
            fprintf(stderr, "bt3: shop: signed out: the shop's data forgotten\n");
            forget();
        }
        return;
    }
    S.signedIn = 1;
    S.waking = 0;
    list_step(&S.shopCall, &S.shop, &S.shopFresh, "shop", take_shop);
    list_step(&S.invCall, &S.inv, &S.invFresh, "inventory", take_inventory);
    list_step(&S.loadCall, &S.load, &S.loadFresh, "loadout", take_loadout);
    buy_step();
    save_step();
    preview_step();
}

void PortShop_MenuOpen(void) {
    S.zeniValid = 0; /* (the profile asks for the wallet again when the menu opens) */
    S.shopFresh = S.invFresh = S.loadFresh = 0;
}

void PortShop_MenuClose(void) {
    PortShop_WearOff();
    PortShop_MateWearOff(); /* (part menus12, B) */
    Bt3Acc_MenuClear(); /* (part G3) the menu model's pieces given back */
    if (S.shopCall) {
        NetHttp_Cancel(S.shopCall);
        S.shopCall = 0;
    }
    if (S.invCall) {
        NetHttp_Cancel(S.invCall);
        S.invCall = 0;
    }
    if (S.loadCall) {
        NetHttp_Cancel(S.loadCall);
        S.loadCall = 0;
    }
    if (S.shop == PSHOP_LOADING) {
        S.shop = PSHOP_NONE;
    }
    if (S.inv == PSHOP_LOADING) {
        S.inv = PSHOP_NONE;
    }
    if (S.load == PSHOP_LOADING) {
        S.load = PSHOP_NONE;
    }
}

int PortShop_Busy(void) {
    return S.shopCall != 0 || S.invCall != 0 || S.loadCall != 0 || S.buyCall != 0 || S.saveCall != 0;
}

static int64_t now_server(void) {
    if (S.serverAt < 0 || S.serverAtTicks == 0) {
        return -1;
    }
    return S.serverAt + (int64_t)((SDL_GetTicks() - S.serverAtTicks) / 1000u);
}

void PortShop_View(PortShopView *out) {
    int64_t now = now_server();
    int i;
    memset(out, 0, sizeof(*out));
    out->signedIn = S.signedIn;
    out->shop = S.shop;
    out->inv = S.inv;
    out->load = S.load;
    out->waking = S.waking;
    out->error = S.error;
    out->dev = S.dev;
    out->hasBalance = S.hasBalance;
    out->balance = S.balance;
    out->cap = S.cap;
    out->season = S.season;
    SDL_strlcpy(out->seasonName, lang_es() ? S.seasonEs : S.seasonEn, sizeof(out->seasonName));
    out->seasonLeft = now >= 0 && S.seasonEnds >= 0 ? (int)(S.seasonEnds - now > 0 ? S.seasonEnds - now : 0) : -1;
    out->reused = S.reused;
    for (i = 0; i < sEn; i++) {
        out->count[sE[i].tab]++;
    }
    for (i = 0; i < sInvN; i++) {
        if (sT[sInv[i]].type <= PSHOP_SKIN) {
            out->invCount[sT[sInv[i]].type]++;
        }
    }
    out->bundles = sBn;
}

int PortShop_Thing(int thing, PortShopThing *out) {
    const Thing *t;
    int c, r, worn = 0;
    memset(out, 0, sizeof(*out));
    if (thing < 0 || thing >= sTn) {
        return 0;
    }
    t = &sT[thing];
    SDL_strlcpy(out->name, lang_es() ? t->nameEs : t->nameEn, sizeof(out->name));
    if (out->name[0] == 0) {
        SDL_strlcpy(out->name, t->slug, sizeof(out->name));
    }
    out->type = t->type;
    out->rarity = t->rarity;
    out->chara = t->chara;
    out->costume = t->costume;
    out->part = t->part;
    out->owned = t->owned || S.dev;
    out->retired = t->retired;
    out->hasPreview = t->pvSha[0] != 0;
    for (c = 0; c < PSHOP_CHARAS; c++) {
        int on = 0;
        for (r = 0; r < LROWS; r++) {
            on |= sSrv[c][r] == thing;
        }
        worn += on;
    }
    out->worn = worn;
    return 1;
}

int PortShop_Count(int tab) {
    int i, n = 0;
    for (i = 0; i < sEn; i++) {
        n += sE[i].tab == tab;
    }
    return n;
}

int PortShop_Entry(int tab, int k, PortShopEntry *out) {
    int i, n = 0;
    int64_t now = now_server();
    memset(out, 0, sizeof(*out));
    for (i = 0; i < sEn; i++) {
        if (sE[i].tab != tab) {
            continue;
        }
        if (n++ == k) {
            const Entry *e = &sE[i];
            out->thing = e->thing;
            out->price = e->price;
            out->salePrice = e->salePrice;
            out->effective = e->effective;
            out->saleLeft = e->saleEnds >= 0 && now >= 0 ? (int)(e->saleEnds - now > 0 ? e->saleEnds - now : 0) : -1;
            out->featured = e->featured;
            out->owned = e->owned || sT[e->thing].owned || S.dev;
            return 1;
        }
    }
    out->thing = -1;
    return 0;
}

int PortShop_BundleCount(void) {
    return sBn;
}

int PortShop_Bundle(int i, PortShopBundle *out) {
    int64_t now = now_server();
    const Bundle *b;
    int k;
    memset(out, 0, sizeof(*out));
    out->thing = -1;
    if (i < 0 || i >= sBn) {
        return 0;
    }
    b = &sB[i];
    out->thing = b->thing;
    out->price = b->price;
    out->itemsPriceNow = b->itemsPriceNow;
    out->savings = b->savings;
    out->yourPrice = b->yourPrice;
    out->yourSavings = b->yourSavings;
    out->ownedAll = b->ownedAll || S.dev;
    out->canBuy = b->canBuy && !S.dev;
    out->featured = b->featured;
    out->endsLeft = b->ends >= 0 && now >= 0 ? (int)(b->ends - now > 0 ? b->ends - now : 0) : -1;
    out->n = b->n;
    for (k = 0; k < b->n; k++) {
        out->item[k] = b->item[k];
        out->itemOwned[k] = b->itemOwned[k] || sT[b->item[k]].owned || S.dev;
    }
    return 1;
}

int PortShop_InvCount(int tab) {
    int i, n = 0;
    for (i = 0; i < sInvN; i++) {
        n += sT[sInv[i]].type == tab;
    }
    return n;
}

int PortShop_InvAt(int tab, int k) {
    int i, n = 0;
    for (i = 0; i < sInvN; i++) {
        if (sT[sInv[i]].type == tab && n++ == k) {
            return sInv[i];
        }
    }
    return -1;
}

int PortShop_Zeni(int *has, int *zeni) {
    if (!S.zeniValid || !S.signedIn) {
        return 0;
    }
    *has = 1;
    *zeni = S.dev ? 0 : S.zeni;
    return 1;
}

/* ------------------------------------------------------------------------------------------------- the 3D hook */
void PortShop_Set3D(PortShopWearFn fn) {
    S.wear = fn;
}

void PortShop_SetBoughtHook(void (*fn)(void)) {
    S.bought = fn;
}

/* ---- (part G3) the menu model, from the cosmetics manager (gs/net_cosm.c): its checked files on View 2's viewer (a skin:
   menu_h_b.c V4_LookApply asks Port_ShopViewSkin for a look from 8 on) and on bt3_accessory.c's menu model ---- */
static struct {
    char key[PSHOP_PARTS][PORT_COSM_ID]; /* what each part shows now ("" none) */
    char skinKey[PORT_COSM_ID];
    int skinChara, skinCos, skinGen;
    char asked[32][PSHOP_ID_LEN];        /* previews asked this run (the backend's 20 / minute, 60 / hour) */
    int nAsked;
    uint64_t changedAt;
    int skinDmg;                         /* (fixb13) the skin's battle-damaged file is shown (its look's bit 4) */
} W = { { "" }, "", -1, 0, 0, { "" }, 0, 0, 0 };

/* (part menus12, B) the group partner's model on the first page (View 2's place 3): his saved skin and accessories from the
   Hub's groupCosmetics (gs/net_cosm.c Port_Cosm_MateWorn), on bt3_accessory.c's second menu model; his skin's looks are
   72 + 8 x a generation + 4 x battle-damaged + costume (V4_LookApply asks Port_ShopViewSkin for them as for 8..71) */
static struct {
    char key[PSHOP_PARTS][PORT_COSM_ID];
    char skinKey[PORT_COSM_ID];
    int skinChara, skinCos, skinGen, skinDmg;
} WM = { { "" }, "", -1, 0, 0, 0 };
#define MATE_LOOK0 72
/* (fixb13) View 2 of the online character select: each place's skin (what that player wears on the character and costume
   shown, from the session's manifests: gs/net_cosm.c Port_Cosm_SlotSkin); looks SEL_LOOK0 + 8 x (place x 4 + generation)
   + 4 x battle-damaged + costume */
#define SEL_LOOK0 136
#define SEL_LOOK_END (SEL_LOOK0 + 16 * 8)
static struct {
    char skinKey[4][PORT_COSM_ID];
    int skinChara[4], skinCos[4], skinDmg[4], skinGen[4];
} WS;

/* (fixb13) A skin's look carries its costume (bits 0-1) and its battle-damaged version (bit 2) over the 8 looks of a generation */
static int skin_look(int base, int gen, int dmg, int cos) {
    return base + (gen % (base == SEL_LOOK0 ? 4 : 8)) * 8 + (dmg ? 4 : 0) + (cos & 3);
}

/* (fixb13) The skin's file for that look is there: a battle-damaged look needs the skin's torn-clothes model (files 2); a skin
   without one is not worn on the damaged costume (as in a fight: plat_skin.c covers only the model file it was made for) */
static int skin_has_file(const char *key, int dmg) {
    PortCosmItem it;
    return Port_Cosm_Item(key, &it) && (dmg ? it.files >= 2 : it.files >= 1);
}

/* (fixb13, the owner: the favourite's skin never downloaded when Dragon Online opened) The cosmetics manager's own list
   (GET /tagteam/me/cosmetics, the files' keys) was asked only by a purchase, a saved loadout or an online session: an item
   this account owns that the manager does not know (or whose list never came / failed) asks the list now; at once the first
   time, then at most once a 30 s (the backend allows 30 a minute; Port_Cosm_Refresh itself waits 4 s between two). */
static void cosm_own_list_ask(void) {
    static uint64_t at;
    PortCosmView v;
    uint64_t now = SDL_GetTicks();
    Port_Cosm_View(&v);
    if (v.state == PORT_COSM_LIST_LOADING || v.state == PORT_COSM_LIST_WAKING) {
        return;
    }
    if (v.state != PORT_COSM_LIST_OFF && at != 0 && now - at < 30000u) {
        return;
    }
    at = now ? now : 1;
    Port_Cosm_Refresh();
    fprintf(stderr, "bt3: shop: 3D: an owned item the cosmetics manager has not got the keys of: its list asked (state %d)\n", v.state);
}

static void wear_key(int thing, int p, char *out) {
    const Thing *t = &sT[thing];
    if (t->type == PSHOP_ACC && t->part == PSHOP_PAIR) { /* a pair's hand: its delivery entry */
        SDL_snprintf(out, PORT_COSM_ID, "%s:%c", t->id, p == PSHOP_WRIST_R ? 'R' : 'L');
    } else {
        SDL_strlcpy(out, t->id, PORT_COSM_ID);
    }
}

/* the state of one wanted file: asks for it (owned: the manager's own list; not owned: a preview, once) */
static int wear_state(int thing, const char *key, int previewOnly, int *pct) {
    PortCosmItem it;
    int st, k;
    if (!Port_Cosm_Item(key, &it)) {
        if (previewOnly || !sT[thing].owned) {
            for (k = 0; k < W.nAsked && strcmp(W.asked[k], sT[thing].id) != 0; k++) {
            }
            if (k == W.nAsked && W.nAsked < 32) {
                SDL_strlcpy(W.asked[W.nAsked++], sT[thing].id, PSHOP_ID_LEN);
                Port_Cosm_PreviewWant(sT[thing].id);
                fprintf(stderr, "bt3: shop: 3D: a preview of %s asked\n", sT[thing].slug);
            } else if (k < W.nAsked) {
                char e[32];
                if (Port_Cosm_PreviewError(e, sizeof(e)) > 0) {
                    return PORT_COSM_FAILED;
                }
            }
        } else {
            cosm_own_list_ask(); /* (fixb13) owned, but the manager has not got it: its own list */
        }
        return PORT_COSM_QUEUED;
    }
    st = Port_Cosm_State(key, pct);
    if (st == PORT_COSM_NONE) {
        Port_Cosm_Want(key, 80);
    }
    if ((st == PORT_COSM_NONE || st == PORT_COSM_QUEUED) && !previewOnly && sT[thing].owned) {
        PortCosmView v;
        Port_Cosm_View(&v);
        if (v.state != PORT_COSM_LIST_READY) { /* (fixb13: known from a session, not from the own list: no key yet) */
            cosm_own_list_ask();
        }
    }
    return st;
}

static int wear_internal(int chara, int costume, int skin, const int acc[PSHOP_PARTS], int previewOnly, int *percent) {
    int p, loading = 0, rejected = 0, pct = 0, any = 0;
    static uint8_t buf[256 * 1024];
    /* the accessories, part by part */
    for (p = 0; p < PSHOP_PARTS; p++) {
        char key[PORT_COSM_ID];
        int th = acc != NULL ? acc[p] : -1, st, pc = 0;
        key[0] = 0;
        if (th >= 0 && th < sTn && PortShop_Allowed(th, chara)) {
            wear_key(th, p, key);
        }
        if (key[0] == 0) {
            if (W.key[p][0] != 0) {
                Bt3Acc_MenuWear(p, NULL, 0);
                W.key[p][0] = 0;
                W.changedAt = S.frame;
            }
            continue;
        }
        any = 1;
        st = wear_state(th, key, !(sT[th].owned || S.dev), &pc);
        if (st == PORT_COSM_READY) {
            if (strcmp(W.key[p], key) != 0) {
                int n = Port_Cosm_CopyFile(key, 0, buf, (int)sizeof(buf));
                if (n > 0 && n <= (int)sizeof(buf) && Bt3Acc_MenuWear(p, buf, n)) {
                    SDL_strlcpy(W.key[p], key, sizeof(W.key[p]));
                    fprintf(stderr, "bt3: shop: 3D: the menu model wears %s on part %d\n", key, p);
                } else {
                    rejected = 1;
                }
                W.changedAt = S.frame;
            }
        } else {
            if (W.key[p][0] != 0) { /* (what it wore there before goes off while the new one comes) */
                Bt3Acc_MenuWear(p, NULL, 0);
                W.key[p][0] = 0;
                W.changedAt = S.frame;
            }
            if (st == PORT_COSM_REJECTED) {
                rejected = 1;
            } else {
                loading = 1;
                pct = pc > pct ? pc : pct;
            }
        }
    }
    /* the skin: shown once its file is checked (a new look number for the viewer: it reads the model again) */
    if (skin >= 0 && skin < sTn && sT[skin].type == PSHOP_SKIN && sT[skin].chara == chara && sT[skin].costume == (costume & 3)) {
        int st, pc = 0, dmg = (costume >> 2) & 1; /* (fixb13: costume bit 2 = its battle-damaged version) */
        any = 1;
        st = wear_state(skin, sT[skin].id, !(sT[skin].owned || S.dev), &pc);
        if (st == PORT_COSM_READY && !skin_has_file(sT[skin].id, dmg)) {
            W.skinKey[0] = 0; /* (fixb13: no torn-clothes model in this skin: the costume's own battle-damaged model) */
        } else if (st == PORT_COSM_READY) {
            if (strcmp(W.skinKey, sT[skin].id) != 0 || W.skinChara != chara || W.skinCos != (costume & 3) || W.skinDmg != dmg) {
                SDL_strlcpy(W.skinKey, sT[skin].id, sizeof(W.skinKey));
                W.skinChara = chara;
                W.skinCos = costume & 3;
                W.skinDmg = dmg;
                W.skinGen++;
                W.changedAt = S.frame;
                fprintf(stderr, "bt3: shop: 3D: the menu model shows skin %s (character %d costume %d%s)\n", sT[skin].slug, chara, costume & 3,
                        dmg ? ", battle-damaged" : "");
            }
        } else if (st == PORT_COSM_REJECTED) {
            rejected = 1;
        } else {
            loading = 1;
            pct = pc > pct ? pc : pct;
        }
    } else {
        W.skinKey[0] = 0;
    }
    if (percent != NULL) {
        *percent = pct;
    }
    if (!any) {
        return PSHOP_3D_SHOWN;
    }
    if (loading) {
        return PSHOP_3D_LOADING;
    }
    if (rejected) {
        return PSHOP_3D_REJECTED;
    }
    if (S.frame > W.changedAt + 60) { /* a piece this character does not show (its anchor not shown), once it settled */
        int m = Bt3Acc_MenuParts();
        if ((m & 0x7F & ~(m >> 8)) != 0) {
            return PSHOP_3D_HIDDEN;
        }
    }
    return PSHOP_3D_SHOWN;
}

/* (game side) the look the viewer shows for (chara, costume 0..3 + 4 battle-damaged): the skin's look (8 + 8 x a generation +
   4 x battle-damaged + costume) once its file is checked, else the costume (and its battle-damaged version) */
int PortShop_ViewLook(int chara, int costume) {
    int dmg = (costume >> 2) & 1;
    if (W.skinKey[0] != 0 && W.skinChara == chara && W.skinCos == (costume & 3) && W.skinDmg == dmg) {
        return skin_look(8, W.skinGen, dmg, costume);
    }
    return costume & 7;
}

/* (fixb13) View 2 of the online select: place q (0..3) shows character `chara` in look `look` (0..3 a costume, + 4 its
   battle-damaged version) for the player of the session's meeting point slot `slot` (-1 none / a CPU): his skin's look once
   its file is checked (the session's manifests; a missing file is asked for in the background, gs/net_cosm.c), else `look`.
   Only drawing: nothing of the game's state. */
int PortShop_SelLook(int q, int slot, int chara, int look) {
    char key[PORT_COSM_ID];
    int cos = look & 3, dmg = (look >> 2) & 1, st;
    if (q < 0 || q > 3 || look < 0 || look > 7) {
        return look;
    }
    if (slot < 0 || chara < 0 || !Port_Cosm_SlotSkin(slot, chara, cos, key, (int)sizeof(key))) {
        WS.skinKey[q][0] = 0;
        return look;
    }
    st = Port_Cosm_State(key, NULL);
    if (st == PORT_COSM_NONE || st == PORT_COSM_QUEUED) {
        Port_Cosm_Want(key, 60); /* (the background: below a fight's 100 and the menu's 70 / 80; a no-op when asked already) */
    }
    if (st != PORT_COSM_READY || !skin_has_file(key, dmg)) {
        WS.skinKey[q][0] = 0; /* (still downloading, refused, or no torn-clothes model: the costume as it is) */
        return look;
    }
    if (strcmp(WS.skinKey[q], key) != 0 || WS.skinChara[q] != chara || WS.skinCos[q] != cos || WS.skinDmg[q] != dmg) {
        SDL_strlcpy(WS.skinKey[q], key, sizeof(WS.skinKey[q]));
        WS.skinChara[q] = chara;
        WS.skinCos[q] = cos;
        WS.skinDmg[q] = dmg;
        WS.skinGen[q]++;
        fprintf(stderr, "bt3: shop: 3D: the select's place %d shows skin %.8s (character %d costume %d%s)\n", q, key, chara, cos, dmg ? ", battle-damaged" : "");
    }
    return SEL_LOOK0 + (q * 4 + WS.skinGen[q] % 4) * 8 + dmg * 4 + cos;
}

/* (fixb13) the skin look's place in the select's table, -1 when not one */
static int sel_place(int look) {
    return look >= SEL_LOOK0 && look < SEL_LOOK_END ? ((look - SEL_LOOK0) / 8) / 4 : -1;
}

/* (menu_h_b.c V4_LookApply) the skin over the costume's model just read: only the file of the same size */
int Port_ShopViewSkin(int chara, int look, void *model, int size) {
    uint8_t *tmp;
    int n, dmg = ((look - 8) >> 2) & 1; /* (fixb13: bit 2 of the look = the skin's torn-clothes model) */
    if (sel_place(look) >= 0) { /* (fixb13) a place of the online select's View 2 */
        int q = sel_place(look);
        if (WS.skinKey[q][0] == 0 || chara != WS.skinChara[q] || ((look - 8) & 3) != WS.skinCos[q] || dmg != WS.skinDmg[q] || size <= 0 ||
            model == NULL || (tmp = (uint8_t *)malloc((size_t)size)) == NULL) {
            return 0;
        }
        n = Port_Cosm_CopyFile(WS.skinKey[q], dmg, tmp, size);
        if (n == size) {
            memcpy(model, tmp, (size_t)size);
            fprintf(stderr, "bt3: shop: 3D: the select's place %d model of character %d is skin %.8s%s (%d bytes)\n", q, chara, WS.skinKey[q],
                    dmg ? " torn clothes" : "", size);
        } else {
            fprintf(stderr, "bt3: shop: 3D: skin %.8s not put on the select's place %d (%d bytes, the model %d)\n", WS.skinKey[q], q, n, size);
        }
        memset(tmp, 0, (size_t)size);
        free(tmp);
        return n == size;
    }
    if (look >= MATE_LOOK0) { /* (part menus12, B) the group partner's skin */
        if (WM.skinKey[0] == 0 || chara != WM.skinChara || ((look - 8) & 3) != WM.skinCos || dmg != WM.skinDmg || size <= 0 || model == NULL ||
            (tmp = (uint8_t *)malloc((size_t)size)) == NULL) {
            return 0;
        }
        n = Port_Cosm_CopyFile(WM.skinKey, dmg, tmp, size);
        if (n == size) {
            memcpy(model, tmp, (size_t)size);
            fprintf(stderr, "bt3: shop: 3D: the group partner's model of character %d is skin %.8s (%d bytes)\n", chara, WM.skinKey, size);
        }
        memset(tmp, 0, (size_t)size);
        free(tmp);
        return n == size;
    }
    if (look < 8 || W.skinKey[0] == 0 || chara != W.skinChara || ((look - 8) & 3) != W.skinCos || dmg != W.skinDmg || size <= 0 || model == NULL ||
        (tmp = (uint8_t *)malloc((size_t)size)) == NULL) {
        return 0;
    }
    n = Port_Cosm_CopyFile(W.skinKey, dmg, tmp, size);
    if (n == size) {
        memcpy(model, tmp, (size_t)size);
        fprintf(stderr, "bt3: shop: 3D: the viewer's model of character %d is skin %.8s (%d bytes)\n", chara, W.skinKey, size);
    } else {
        fprintf(stderr, "bt3: shop: 3D: skin %.8s not put on the viewer's model (%d bytes, the model %d)\n", W.skinKey, n, size);
        n = 0;
    }
    memset(tmp, 0, (size_t)size);
    free(tmp);
    return n == size;
}

/* (part menus12, B) The group partner's model: off. */
void PortShop_MateWearOff(void) {
    int p;
    for (p = 0; p < PSHOP_PARTS; p++) {
        if (WM.key[p][0] != 0) {
            Bt3Acc_MenuWearOn(1, p, NULL, 0);
            WM.key[p][0] = 0;
        }
    }
    WM.skinKey[0] = 0;
}

/* (part menus12, B) The group partner's model (character `chara`, costume 0..3) wears what he saved for it (the Hub's
   groupCosmetics); his files are asked for here. Returns the look the viewer must show for his skin once its file is
   checked (72 + ...), else -1 (his costume as the menu says it). chara -1 = no partner model: everything off. */
int PortShop_MateWear(int chara, int costume) {
    static uint8_t buf[256 * 1024];
    PortCosmWorn w;
    int p, cos = costume & 3, dmg = (costume >> 2) & 1, st, pc = 0; /* (fixb13: costume bit 2 = his battle-damaged version) */
    if (chara < 0 || !Port_Cosm_MateWorn(chara, &w)) {
        PortShop_MateWearOff();
        return -1;
    }
    for (p = 0; p < PSHOP_PARTS && p < PORT_COSM_PARTS; p++) {
        const char *key = w.acc[p];
        if (key[0] == 0 || strcmp(WM.key[p], key) != 0) {
            if (WM.key[p][0] != 0) { /* (what he wore there before goes off while the new one comes) */
                Bt3Acc_MenuWearOn(1, p, NULL, 0);
                WM.key[p][0] = 0;
            }
            if (key[0] == 0) {
                continue;
            }
            st = Port_Cosm_State(key, &pc);
            if (st == PORT_COSM_NONE) {
                Port_Cosm_Want(key, 70);
            } else if (st == PORT_COSM_READY) {
                int n = Port_Cosm_CopyFile(key, 0, buf, (int)sizeof(buf));
                if (n > 0 && n <= (int)sizeof(buf) && Bt3Acc_MenuWearOn(1, p, buf, n)) {
                    SDL_strlcpy(WM.key[p], key, sizeof(WM.key[p]));
                    fprintf(stderr, "bt3: shop: 3D: the group partner's model wears %s on part %d\n", key, p);
                } else {
                    SDL_strlcpy(WM.key[p], key, sizeof(WM.key[p])); /* (refused by the check: not tried again each frame) */
                    fprintf(stderr, "bt3: shop: 3D: the group partner's %s not usable on part %d\n", key, p);
                }
            }
        }
    }
    if (w.skin[cos][0] != 0) {
        st = Port_Cosm_State(w.skin[cos], &pc);
        if (st == PORT_COSM_NONE) {
            Port_Cosm_Want(w.skin[cos], 70);
        } else if (st == PORT_COSM_READY && !skin_has_file(w.skin[cos], dmg)) {
            WM.skinKey[0] = 0; /* (fixb13: no torn-clothes model in his skin: his costume's own battle-damaged model) */
        } else if (st == PORT_COSM_READY && (strcmp(WM.skinKey, w.skin[cos]) != 0 || WM.skinChara != chara || WM.skinCos != cos || WM.skinDmg != dmg)) {
            SDL_strlcpy(WM.skinKey, w.skin[cos], sizeof(WM.skinKey));
            WM.skinChara = chara;
            WM.skinCos = cos;
            WM.skinDmg = dmg;
            WM.skinGen++;
            fprintf(stderr, "bt3: shop: 3D: the group partner's model shows skin %.8s (character %d costume %d%s)\n", WM.skinKey, chara, cos,
                    dmg ? ", battle-damaged" : "");
        }
    } else {
        WM.skinKey[0] = 0;
    }
    if (WM.skinKey[0] != 0 && WM.skinChara == chara && WM.skinCos == cos && WM.skinDmg == dmg) {
        return skin_look(MATE_LOOK0, WM.skinGen, dmg, cos);
    }
    return -1;
}

/* (game side) the pages without the model's own pieces: everything off it */
void PortShop_WearOff(void) {
    int p;
    for (p = 0; p < PSHOP_PARTS; p++) {
        if (W.key[p][0] != 0) {
            Bt3Acc_MenuWear(p, NULL, 0);
            W.key[p][0] = 0;
        }
    }
    W.skinKey[0] = 0;
}

int PortShop_Wear(int chara, int costume, int skin, const int acc[PSHOP_PARTS], int previewOnly, int *percent) {
    const char *ids[PSHOP_PARTS];
    int p;
    if (percent != NULL) {
        *percent = 0;
    }
    if (S.wear == NULL) {
        return wear_internal(chara, costume, skin, acc, previewOnly, percent);
    }
    for (p = 0; p < PSHOP_PARTS; p++) {
        ids[p] = acc != NULL && acc[p] >= 0 && acc[p] < sTn ? sT[acc[p]].id : "";
    }
    return S.wear(chara, costume, skin >= 0 && skin < sTn ? sT[skin].id : "", ids, previewOnly, percent);
}

/* ------------------------------------------------------------------------------------------------- names */
/* The fighters' names in English, by character id (the same lines as Tenkaichi Budokai Online's Train While Waiting
   list, src/menu/port_tbo.c sTbNames, so their translations are the ones the translation file already has). */
static const char *const kNames[PSHOP_CHARAS] = {
    "Goku (Early)",
    "Goku (Med)",
    "Goku (Med) Super Saiyan",
    "Goku (End)",
    "Goku (End) Super Saiyan",
    "Goku (End) Super Saiyan 2",
    "Goku (End) Super Saiyan 3",
    "Goku (GT)",
    "Goku (GT) Super Saiyan",
    "Goku (GT) Super Saiyan 3",
    "Goku (GT) Super Saiyan 4",
    "Kid Goku",
    "Great Ape",
    "Kid Gohan",
    "Teen Gohan",
    "Teen Gohan Super Saiyan",
    "Teen Gohan Super Saiyan 2",
    "Gohan",
    "Gohan Super Saiyan",
    "Gohan Super Saiyan 2",
    "Great Saiyaman",
    "Ultimate Gohan",
    "Piccolo (Early)",
    "Piccolo (End)",
    "Nail",
    "Krillin",
    "Yamcha",
    "Tien",
    "Chiaotzu",
    "Vegeta (Scouter)",
    "Vegeta (Scouter) Great Ape",
    "Vegeta",
    "Vegeta Super Saiyan",
    "Super Vegeta",
    "Vegeta (2nd Form)",
    "Vegeta (2nd Form) Super Saiyan",
    "Vegeta (2nd Form) Super Saiyan 2",
    "Majin Vegeta",
    "Vegeta (2nd Form) Super Saiyan 4",
    "Trunks (Sword)",
    "Trunks (Sword) Super Saiyan",
    "Trunks",
    "Trunks Super Saiyan",
    "Super Trunks",
    "Kid Trunks",
    "Kid Trunks Super Saiyan",
    "Goten",
    "Goten Super Saiyan",
    "Gotenks",
    "Gotenks Super Saiyan",
    "Gotenks Super Saiyan 3",
    "Vegito",
    "Super Vegito",
    "Super Gogeta",
    "Gogeta Super Saiyan 4",
    "Mr Satan",
    "Videl",
    "Great Saiyaman 2",
    "Supreme Kai",
    "Kibito Kai",
    "Yajirobe",
    "Paikuhan",
    "Tapion",
    "Pan",
    "Uub",
    "Majuub",
    "Master Roshi",
    "Master Roshi Full Power",
    "Grandpa Gohan",
    "Namu",
    "Hatchan",
    "King Vegeta",
    "King Vegeta Great Ape",
    "Bardock",
    "Bardock Great Ape",
    "Celipa",
    "Celipa Great Ape",
    "Raditz",
    "Raditz Great Ape",
    "Saibamen",
    "Nappa",
    "Nappa Great Ape",
    "Zarbon",
    "Zarbon Transformed",
    "Dodoria",
    "Cui",
    "Ginyu",
    "Recoome",
    "Burter",
    "Jeice",
    "Guldo",
    "Frieza 1st Form",
    "Frieza 2nd Form",
    "Frieza 3rd Form",
    "Frieza Final Form",
    "Frieza 100% Power",
    "Mecha Frieza",
    "King Cold",
    "Appule",
    "Frieza Soldier",
    "Android 16",
    "Android 17",
    "Android 18",
    "Android 19",
    "Android 2",
    "Cell 1st Form",
    "Cell 2nd Form",
    "Perfect Cell",
    "Super Perfect Cell",
    "Cell Jr",
    "Babidi",
    "Dabura",
    "Majin Buu",
    "Evil Buu",
    "Super Buu",
    "Super Buu Gotenks Absorbed",
    "Super Buu Gohan Absorbed",
    "Kid Buu",
    "Garlic Jr",
    "Super Garlic Jr",
    "Wheelo",
    "Turles",
    "Turles Great Ape",
    "Slug",
    "Slug Giant",
    "Sauza",
    "Cooler",
    "Cooler Final Form",
    "Metal Cooler",
    "Android 13",
    "Android 13 Fusion",
    "Broly",
    "Broly Super Saiyan",
    "Broly Legendary Super Saiyan",
    "Zangya",
    "Bojack",
    "Bojack 100% Power",
    "Janemba",
    "Super Janemba",
    "Hildegarn",
    "Baby Vegeta",
    "Super Baby 1",
    "Super Baby 2",
    "Super Baby Great Ape",
    "Super 17",
    "Nuova Shenron",
    "Shin Shenron",
    "Omega Shenron",
    "Taopaipai",
    "Cyborg Tao",
    "General Blue",
    "Akuman",
    "Pilaf Machine",
    "Pilaf Machine Fusion",
    "Tambourine",
    "Demon King Piccolo",
    "Arale",
    "Chichi",
    "Spopovich",
    "Future Gohan",
    "Future Gohan Super Saiyan",
};

void PortShop_CharaName(int chara, char *out, int max) {
    if (max <= 0) {
        return;
    }
    if (chara >= 0 && chara < PSHOP_CHARAS && kNames[chara] != NULL) {
        SDL_strlcpy(out, kNames[chara], (size_t)max);
    } else {
        out[0] = 0;
    }
}
