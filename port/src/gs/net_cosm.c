/* net_cosm.c - the cosmetics manager (parts T3 / T4 of SHOP_CLIENT_RECON.md; the interface and the rules: net_cosm.h).
 *
 * Sources of items (one table, by delivery key: 24 hex digits, or a wrist pair's hand "<id>:L" / "<id>:R"):
 *   - OWN: GET /tagteam/me/cosmetics (Bearer: the player's access token; a test copy's BT3_TT_TOKEN) = what this account
 *     owns, with the keys of its files, and what it wears on each character (loadout.chars);
 *   - RELAY: the meeting point's "cosmetics" messages (gs/net_relay4.c, part C1 of the Worker): per slot of the session,
 *     what that player wears (chars) and the items with their keys and 10-minute addresses; its own slot ("self") by
 *     id and sha256 only (its own keys come from /me/cosmetics). A slot's manifest may come in several messages
 *     ("chunk" of "chunks", each complete in itself): they are joined by (n, slot). The Worker sends one when the
 *     session starts and after each fight (part C1b: before the selection closes) and, if that one is stale, another at
 *     the fight's start;
 *   - PREVIEW: GET /tagteam/me/cosmetics/preview/<item> (the shop's Square view, G3): never worn in a fight.
 * Per file: the disk cache (online_cache c/<sha256Cipher>, the encrypted object as stored) or the download (no token,
 * at most sizeCipher bytes), then TtAsset_Open (length, sha256 of the object, the GCM tag before any plaintext, length
 * and sha256 of the file), then the game's check (a skin's model file: Port_Skin_Check; an accessory: Bt3Acc_Check and
 * its part = the item's part). READY keeps the file in memory (at most 48 MB; past it the file is read again from the
 * cache when a fight needs it). Errors (SHOP_CLIENT_RECON 3.3): an expired address (403 / past expiresAt) of an OWN
 * file asks /me/cosmetics again (at most once a 30 s); a rival's waits for the next manifest; no answer / 5xx: tried
 * again 15 s, 60 s, 4 min later (4 tries a session); a bad object in the cache is deleted and downloaded once more;
 * a bad tag / plaintext: FAILED, no retry; the game's check refusing it: REJECTED until its sha256 changes.
 *
 * Downloads: one at a time, on this module's own thread (gs/net_http.c does the network). What it fetches without being
 * asked (prefetch): the items each player of the session wears on ANY character (the selection is not known when the
 * manifest arrives), the fight's character first, accessories before skins; at most 64 MB of downloads a session (the
 * cache makes the next sessions free). A dev account (the whole catalog is "owned") never prefetches its catalog: only
 * what it wears and what a screen asks.
 *
 * The fight (Port_Cosm_FightBegin, game thread, Battle_Load -> Port_Skin_Freeze): only in an online session (or the test
 * hook below); for each fighter, its slot of the meeting point (Relay4_CosmSlotOfFighter), its character and costume
 * (the battle setup), and what that slot wears: the skins of that costume on its character and on the other characters
 * of its loadout (its forms / fusion results are other character ids with their own model files; plat_skin.c puts a
 * skin only over the model file it was made for), and the accessories of its character (worn on all its forms). What is
 * not READY then: base costume the whole fight, and it is asked first for the next fight. Never in a re-run blank.
 *
 * Testing (never in a player's game; refused unless BT3_BACKEND_URL is http://127.0.0.1 / localhost):
 *   BT3_TEST_COSM=<file>    lines of "cosmetics" messages (as the meeting point sends them), read at the first fight's
 *                           load as if an online session had sent them; slot k = fighter k. Files from the cache (or the
 *                           local backend). BT3_TEST_COSM_WAIT=<ms> (default 20000) waits that long at that first load
 *                           for the files to settle (test only: a player's game never waits).
 *   BT3_TEST_COSM_DELAY=<ms> the meeting point's "cosmetics" messages are taken that long after they arrive (a late
 *                           manifest, test (c)).
 *   BT3_TEST_COSM_ME=<s>    at the first fight's load (no session needed): /me/cosmetics and every owned item fetched,
 *                           waited for at most <s> seconds, one summary line (sleeping backend, changed cache file, no disk).
 *   BT3_TEST_COSM_BADSIG=1  each file's first address is spoiled (its "sig="): the local backend answers 403 bad_signature
 *                           (an expired address: own files ask /me/cosmetics again after 30 s).
 * A test copy (BT3_TT_TOKEN set) asks /me/cosmetics with that token, and only of a local backend.
 * Nothing here is the game's state; the lock is this module's (SDL mutex); no call blocks the game's thread on the network. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <SDL3/SDL.h>
#include "net_cosm.h"
#include "net_http.h"
#include "json_lite.h"
#include "online_cache.h"
#include "tt_asset.h"
#include "../plat_skin.h"

/* bt3_accessory.c (part T3) */
extern const char *Bt3Acc_Check(const void *data, long len, int *part, char *name, char *why, int whySize);
extern int Bt3Acc_AssignFighter(int fighter, const char *partName, const void *data, long len, const char *label);
extern void Bt3Acc_ClearFighter(int fighter);
extern void Bt3Acc_Freeze(void);
extern void Bt3Acc_Thaw(void);
/* gs/net_relay4.c (part T4) */
extern int Relay4_CosmSlotOfFighter(int fighter); /* the meeting point's slot of fighter f in this online session, -1 none */
/* the fight's fighters (game) */
extern int Bt3TagTeam_RealFighterCount(void);
extern int Bt3TagTeam_Side(int f);
extern int Bt3TagTeam_Member(int f);
extern int BattleSide_GetMemberChara(int side, int idx);
extern int BattleSide_GetMemberCostume(int side, int idx);
extern int BattleSide_GetMemberCount(int side);
extern int Port_GameFilesNamed(void); /* plat_file.c: the game can read its model files by number */

enum { MAX_ITEMS = 512, CHARS = 161, FIGHTERS = 6, SLOTS = 4 };
#define RAM_CAP ((size_t)48 << 20)           /* decrypted bytes kept in memory */
#define PREFETCH_CAP ((uint64_t)64 << 20)    /* downloads a session without being asked */
#define REFRESH_MIN_MS 4000u                 /* /me/cosmetics at most once a 4 s (the backend allows 30 a minute) */
#define REFRESH_EXPIRED_MS 30000u            /* ... and for an expired own address once a 30 s */
#define TRIES_MAX 4                          /* downloads of one file a session (after the first: 15 s, 60 s, 4 min) */
#define MSG_MAX (40 * 1024)                  /* a "cosmetics" message (the Worker's are < 32 KB) */
#define ME_MAX ((size_t)4 << 20)             /* /me/cosmetics (a dev account's whole catalog: ~1.5 KB an item) */
#define PRIO_FIGHT 100
#define PRIO_PREVIEW 80

static const char *const kPart[PORT_COSM_PARTS] = {"head", "face", "neck", "back", "wrist_left", "wrist_right", "waist"};
enum { SRC_OWN = 1, SRC_RELAY = 2, SRC_PREVIEW = 4, SRC_MATE = 8 }; /* (part menus12, B: SRC_MATE the group partner's, from the Hub) */

typedef struct CFile {
    TtAssetFile a;          /* hashes, sizes, key (SECRET), iv, url */
    int keyed;              /* a key and an address came (else: only its hashes, the "self" message) */
    int damaged;
    int state;              /* PORT_COSM_* */
    int gen;                /* changes when the key / address is replaced or wiped (a running job's result is dropped) */
    uint8_t *plain;         /* READY and kept in memory (size bytes) */
    uint32_t got;           /* download progress */
    int64_t until;          /* its address is good until (unix seconds; 0 unknown) */
    int tries, expired;
    int tampered;           /* (test BT3_TEST_COSM_BADSIG: its first address was spoiled once) */
    int checked;            /* READY and the game's check passed (a skin met before the game named its files: not yet) */
    uint64_t retryAt;       /* SDL_GetTicks ms */
    char why[64];
} CFile;

typedef struct CItem {
    char id[PORT_COSM_ID], pairOf[PORT_COSM_ID], slug[PORT_COSM_SLUG];
    int type, version, chara, costume, part, available, nfiles;
    uint32_t allow[6], deny[6];
    int hasAllow, hasDeny;
    unsigned src;           /* SRC_* */
    int prio;               /* -1 nobody asked; else the highest priority asked */
    int prefetch;           /* asked without a screen / fight asking (counts in the session's prefetch cap) */
    CFile file[2];
} CItem;

typedef struct CWear {
    short skin[CHARS][PORT_COSM_COSTUMES]; /* item index, -1 none */
    short acc[CHARS][PORT_COSM_PARTS];
} CWear;

typedef struct RSlot {
    int state;     /* 0 nothing yet, 1 ok, 2 "none" (base costume) */
    int self;
    int n, early, chunks, gotChunks;
    int character; /* the slot's character of the fight the manifest was made for, -1 */
    CWear wear;
} RSlot;

typedef struct Delayed {
    struct Delayed *next;
    uint64_t at;
    int slot, len;
    char text[1];
} Delayed;

static struct {
    SDL_Mutex *m;
    SDL_Condition *c;
    SDL_Thread *thread;
    int started, stop;
    CItem *item[MAX_ITEMS];
    int items;
    /* own */
    int listState, waking, dev, ownOk, refreshAsk, refreshBusy, expiredPending;
    uint64_t lastRefresh, lastExpiredRefresh;
    char listError[32];
    CWear own;
    /* relay */
    RSlot slot[SLOTS];
    RSlot mate; /* (part menus12, B) the group partner's (the Hub's groupCosmetics): not a session's, never reset by one */
    int mateC, mateCos, mateDmg, mateLook; /* (part menus12, B) his look (character -1 none); mateLook 1 = the Hub said it */
    int relayOn;
    uint64_t prefetched;
    Delayed *delayed;
    /* preview */
    char previewAsk[PORT_COSM_ID * 2 + 8];
    char previewError[32];
    /* memory */
    size_t ram;
    /* test */
    int testDone;
} C;

static uint64_t now_ms(void) { return SDL_GetTicks(); }

static const char *envs(const char *n) {
    const char *v = SDL_getenv(n);
    return v != NULL && v[0] != '\0' ? v : NULL;
}

/* The backend is this machine's (tests). */
static int backend_local(void) {
    const char *b = envs("BT3_BACKEND_URL"), *p;
    if (b == NULL || (strncmp(b, "http://127.0.0.1:", 17) != 0 && strncmp(b, "http://localhost:", 17) != 0)) {
        return 0;
    }
    for (p = b + 17; *p >= '0' && *p <= '9'; p++) {
    }
    return p > b + 17 && (*p == '\0' || (*p == '/' && p[1] == '\0')); /* (only a port: "127.0.0.1:8931.evil.invalid" is not local) */
}

static void lock(void) { SDL_LockMutex(C.m); }
static void unlock(void) { SDL_UnlockMutex(C.m); }

static void wear_clear(CWear *w) { memset(w, 0xFF, sizeof(*w)); }

/* "2026-11-26T21:10:00.000Z" -> unix seconds, 0 if not that shape */
static int64_t iso_secs(const char *s) {
    int y, mo, d, h, mi, se;
    int64_t days;
    if (s == NULL || sscanf(s, "%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &h, &mi, &se) != 6 || mo < 1 || mo > 12) {
        return 0;
    }
    y -= mo <= 2;
    days = (int64_t)365 * y + y / 4 - y / 100 + y / 400 + (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1 - 719468;
    return days * 86400 + h * 3600 + mi * 60 + se;
}

static void short8(const char *hash, char out[9]) {
    memcpy(out, hash, 8);
    out[8] = '\0';
}

/* ------------------------------------------------------------------------------------------------- the item table */

static int item_find(const char *id) {
    int i;
    for (i = 0; i < C.items; i++) {
        if (strcmp(C.item[i]->id, id) == 0) {
            return i;
        }
    }
    return -1;
}

static void file_drop_plain(CFile *f) {
    if (f->plain != NULL) {
        TtAsset_FreePlain(f->plain, f->a.size);
        C.ram -= f->a.size;
        f->plain = NULL;
    }
}

static void file_wipe(CFile *f) {
    file_drop_plain(f);
    TtAsset_Wipe(&f->a);
    f->keyed = 0;
    f->gen++;
}

/* An item slot for `id` (new or existing); -1 when the table is full of items someone uses. */
static int item_get(const char *id) {
    int i = item_find(id);
    CItem *it;
    if (i >= 0) {
        return i;
    }
    if (C.items >= MAX_ITEMS) {
        for (i = 0; i < C.items; i++) { /* (a relay-only item nobody asks for any more: reused) */
            if (C.item[i]->src == SRC_RELAY && C.item[i]->prio < 0 && C.item[i]->file[0].state != PORT_COSM_DOWNLOADING &&
                C.item[i]->file[1].state != PORT_COSM_DOWNLOADING) {
                file_wipe(&C.item[i]->file[0]);
                file_wipe(&C.item[i]->file[1]);
                break;
            }
        }
        if (i == C.items) {
            return -1;
        }
        it = C.item[i];
    } else if ((it = (CItem *)SDL_calloc(1, sizeof(CItem))) == NULL) {
        return -1;
    } else {
        i = C.items;
        C.item[C.items++] = it;
    }
    {
        int g0 = it->file[0].gen, g1 = it->file[1].gen;
        memset(it, 0, sizeof(*it));
        it->file[0].gen = g0 + 1;
        it->file[1].gen = g1 + 1;
    }
    SDL_strlcpy(it->id, id, sizeof(it->id));
    it->prio = -1;
    it->chara = it->costume = it->part = -1;
    return i;
}

/* an item's state: its worst file (REJECTED, then FAILED, NONE, QUEUED, DOWNLOADING; READY only when all are) */
static int item_state(const CItem *it) {
    static const int order[] = {PORT_COSM_REJECTED, PORT_COSM_FAILED, PORT_COSM_NONE, PORT_COSM_QUEUED, PORT_COSM_DOWNLOADING};
    int k, o;
    if (!it->available) {
        return PORT_COSM_FAILED;
    }
    if (it->nfiles == 0) {
        return PORT_COSM_NONE;
    }
    for (o = 0; o < 5; o++) {
        for (k = 0; k < it->nfiles; k++) {
            if (it->file[k].state == order[o]) {
                return order[o];
            }
        }
    }
    return PORT_COSM_READY;
}

/* a file that is to be fetched again (new key / address): QUEUED when someone asked for its item, else NONE */
static void requeue(const CItem *it, CFile *f) {
    f->state = it->prio >= 0 ? PORT_COSM_QUEUED : PORT_COSM_NONE;
    f->tries = 0;
    f->retryAt = 0;
}

static void bits_from(const JsonDoc *d, int arr, uint32_t *bits, int *has) {
    int i;
    memset(bits, 0, 6 * sizeof(uint32_t));
    *has = Json_Type(d, arr) == JSON_ARRAY;
    for (i = 0; *has && i < Json_Count(d, arr); i++) {
        int64_t c;
        if (Json_Int(d, Json_At(d, arr, i), &c) && c >= 0 && c < CHARS) {
            bits[c >> 5] |= 1u << (c & 31);
        }
    }
}

static int part_of(const char *s) {
    int p;
    for (p = 0; p < PORT_COSM_PARTS; p++) {
        if (strcmp(kPart[p], s) == 0) {
            return p;
        }
    }
    return -1;
}

/* A delivery key: 24 lower-case hex digits, + ":L" / ":R" (a wrist pair's hand) */
static int id_ok(const char *s) {
    int i;
    for (i = 0; i < 24; i++) {
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) {
            return 0;
        }
    }
    return s[24] == '\0' || (s[24] == ':' && (s[25] == 'L' || s[25] == 'R') && s[26] == '\0');
}

/* One DeliveredItem (object token t) into the table (under the lock). `key` = its key in the answer (may be NULL: the
   item's itemId). expiresAt: the addresses' end. Returns the item's index, -1 if unusable. */
static int merge_item(const JsonDoc *d, int t, const char *key, unsigned src, int64_t until) {
    char id[PORT_COSM_ID] = "", type[16] = "", part[24] = "";
    int i, k, files;
    CItem *it;
    if (Json_Type(d, t) != JSON_OBJECT || !Json_String(d, Json_Get(d, t, "itemId"), id, sizeof(id)) || !id_ok(id) ||
        (key != NULL && strcmp(key, id) != 0) || !Json_String(d, Json_Get(d, t, "type"), type, sizeof(type)) ||
        (strcmp(type, "skin") != 0 && strcmp(type, "accessory") != 0)) {
        return -1;
    }
    if ((i = item_get(id)) < 0) {
        return -1;
    }
    it = C.item[i];
    it->src |= src;
    Json_String(d, Json_Get(d, t, "slug"), it->slug, sizeof(it->slug));
    Json_String(d, Json_Get(d, t, "pairOf"), it->pairOf, sizeof(it->pairOf));
    it->version = (int)Json_IntOr(d, Json_Get(d, t, "version"), it->version);
    it->type = strcmp(type, "skin") == 0 ? PORT_COSM_SKIN : PORT_COSM_ACCESSORY;
    if (it->type == PORT_COSM_SKIN) {
        int sk = Json_Get(d, t, "skin");
        if (Json_Type(d, sk) == JSON_OBJECT) {
            it->chara = (int)Json_IntOr(d, Json_Get(d, sk, "character"), -1);
            it->costume = (int)Json_IntOr(d, Json_Get(d, sk, "costume"), -1);
        }
        if (it->chara < 0 || it->chara >= CHARS || it->costume < 0 || it->costume > 3) {
            it->chara = it->costume = -1;
        }
    } else {
        int ac = Json_Get(d, t, "accessory");
        if (Json_Type(d, ac) == JSON_OBJECT) {
            Json_String(d, Json_Get(d, ac, "part"), part, sizeof(part));
            it->part = part_of(part);
            bits_from(d, Json_Get(d, ac, "allowChars"), it->allow, &it->hasAllow);
            bits_from(d, Json_Get(d, ac, "denyChars"), it->deny, &it->hasDeny);
        }
        if (id[24] == ':' && it->part != (id[25] == 'L' ? 4 : 5)) {
            it->part = -1; /* (a pair's hand in another part: never worn) */
        }
    }
    files = Json_Get(d, t, "files");
    it->available = Json_Bool(d, Json_Get(d, t, "available"), 1) && Json_Type(d, files) == JSON_ARRAY && Json_Count(d, files) >= 1;
    if (!it->available) {
        return i;
    }
    for (k = 0; k < Json_Count(d, files) && k < 2; k++) {
        int ft = Json_At(d, files, k);
        TtAssetFile a;
        CFile *f;
        int damaged = Json_StrEq(d, Json_Get(d, ft, "role"), "damaged");
        f = &it->file[damaged && it->type == PORT_COSM_SKIN ? 1 : 0];
        if (TtAsset_FromJson(d, ft, &a) == TT_ASSET_OK && a.url[0] != '\0') {
            /* a keyed file: a new address (or a first one); a new sha256 = another file: everything about it again */
            if (!f->keyed || strcmp(f->a.sha256, a.sha256) != 0 || strcmp(f->a.sha256Cipher, a.sha256Cipher) != 0) {
                file_drop_plain(f);
                requeue(it, f); /* (a running download of it is dropped: gen changes below) */
            } else if (f->state == PORT_COSM_FAILED && f->expired) {
                requeue(it, f); /* (a new address for an expired one) */
            }
            f->a = a;
            f->keyed = 1;
            f->expired = 0;
            f->until = until;
            f->gen++;
            f->damaged = damaged;
            TtAsset_Wipe(&a);
        } else {
            /* hashes only ("self"): the file it should be; a different one known with a key stays as it is */
            char sha[65] = "";
            Json_String(d, Json_Get(d, ft, "sha256"), sha, sizeof(sha));
            if (!f->keyed && TtAsset_IsHash(sha)) {
                SDL_strlcpy(f->a.sha256, sha, sizeof(f->a.sha256));
                f->a.size = (uint32_t)Json_IntOr(d, Json_Get(d, ft, "size"), 0);
                f->damaged = damaged;
            }
        }
    }
    it->nfiles = it->file[1].a.sha256[0] != '\0' ? 2 : 1;
    return i;
}

/* chars ({"<character>": {skins: {"<costume>": id}, acc: {"<part>": id}}}) into a wear table (under the lock); ids
   must name items of the table */
static void merge_chars(const JsonDoc *d, int chars, CWear *w) {
    int i, j;
    for (i = 0; i < Json_Count(d, chars); i++) {
        int kt = Json_KeyAt(d, chars, i), v = Json_ValueOfKey(d, kt), sk, ac;
        char cs[8] = "", ks[24], id[PORT_COSM_ID];
        long ch;
        if (!Json_String(d, kt, cs, sizeof(cs)) || Json_Type(d, v) != JSON_OBJECT) {
            continue;
        }
        ch = strtol(cs, NULL, 10);
        if (ch < 0 || ch >= CHARS) {
            continue;
        }
        sk = Json_Get(d, v, "skins");
        for (j = 0; j < Json_Count(d, sk); j++) {
            int k2 = Json_KeyAt(d, sk, j), idx;
            if (Json_String(d, k2, ks, sizeof(ks)) && ks[0] >= '0' && ks[0] <= '3' && ks[1] == '\0' &&
                Json_String(d, Json_ValueOfKey(d, k2), id, sizeof(id)) && (idx = item_find(id)) >= 0 && C.item[idx]->type == PORT_COSM_SKIN) {
                w->skin[ch][ks[0] - '0'] = (short)idx;
            }
        }
        ac = Json_Get(d, v, "acc");
        for (j = 0; j < Json_Count(d, ac); j++) {
            int k2 = Json_KeyAt(d, ac, j), idx, p;
            if (Json_String(d, k2, ks, sizeof(ks)) && (p = part_of(ks)) >= 0 && Json_String(d, Json_ValueOfKey(d, k2), id, sizeof(id)) &&
                (idx = item_find(id)) >= 0 && C.item[idx]->type == PORT_COSM_ACCESSORY) {
                CItem *it = C.item[idx];
                if (it->part < 0 && !it->file[0].keyed && (id[24] == '\0' || p == (id[25] == 'L' ? 4 : 5))) {
                    it->part = p; /* ("self" names no part: its slot says it; the file's own part is checked when it is had) */
                }
                if (it->part == p) {
                    w->acc[ch][p] = (short)idx;
                }
            }
        }
    }
}

/* ask for an item (under the lock) */
static void want(int idx, int prio, int prefetch) {
    CItem *it;
    int k;
    if (idx < 0 || idx >= C.items) {
        return;
    }
    it = C.item[idx];
    if (prio > it->prio) {
        it->prio = prio;
    }
    it->prefetch |= prefetch && it->prio < PRIO_PREVIEW;
    for (k = 0; k < it->nfiles; k++) {
        CFile *f = &it->file[k];
        if (f->state == PORT_COSM_NONE) {
            f->state = PORT_COSM_QUEUED;
        } else if (f->state == PORT_COSM_FAILED && !f->expired && f->tries < TRIES_MAX && prio >= PRIO_FIGHT && f->retryAt > now_ms() + 15000) {
            f->retryAt = now_ms() + 15000; /* (the fight asks: no longer than 15 s more) */
        }
    }
}

/* the items a wear table names, asked for in the background: the fight's character first, accessories, then skins */
static void want_wear(const CWear *w, int character) {
    int ch, k;
    for (ch = 0; ch < CHARS; ch++) {
        int base = ch == character ? 20 : 0;
        for (k = 0; k < PORT_COSM_PARTS; k++) {
            want(w->acc[ch][k], 40 + base, 1);
        }
        for (k = 0; k < PORT_COSM_COSTUMES; k++) {
            want(w->skin[ch][k], 30 + base, 1);
        }
    }
}

/* ------------------------------------------------------------------------------------------------ the thread */

static int SDLCALL cosm_thread(void *arg);

static int tt_token(char *out, size_t size, int timeoutMs, char *why, size_t whySize) {
    const char *t = envs("BT3_TT_TOKEN");
    (void)timeoutMs;
    if (t == NULL || strlen(t) + 1 > size) {
        if (whySize) {
            SDL_snprintf(why, whySize, "no test token");
        }
        return 0;
    }
    SDL_strlcpy(out, t, size);
    return 1;
}

static void start(void) {
    static SDL_AtomicInt once;
    if (SDL_GetAtomicInt(&once) == 2) {
        return;
    }
    if (SDL_CompareAndSwapAtomicInt(&once, 0, 1)) {
        int s, i;
        C.m = SDL_CreateMutex();
        C.c = SDL_CreateCondition();
        wear_clear(&C.own);
        for (s = 0; s < SLOTS; s++) {
            wear_clear(&C.slot[s].wear);
            C.slot[s].character = -1;
        }
        wear_clear(&C.mate.wear);
        C.mate.character = -1;
        (void)i;
        if (envs("BT3_TT_TOKEN") != NULL) {
            NetHttp_SetTokenSource(tt_token, NULL); /* (a test copy: its own token, BT3_TT_TOKEN) */
        }
        C.thread = SDL_CreateThread(cosm_thread, "bt3-cosm", NULL);
        C.started = 1;
        SDL_SetAtomicInt(&once, 2);
    } else {
        while (SDL_GetAtomicInt(&once) != 2) {
            SDL_Delay(1);
        }
    }
}

static void wake(void) {
    SDL_SignalCondition(C.c);
}

/* GET /tagteam/me/cosmetics (this thread) */
static void do_refresh(void) {
    NetHttpCall call;
    NetHttpResult r;
    JsonDoc d;
    char why[96] = "", until[40] = "";
    int id, items, i, ok = 0;
    uint64_t t0 = now_ms();
    if (envs("BT3_TT_TOKEN") != NULL && !backend_local()) {
        lock();
        C.listState = PORT_COSM_LIST_ERROR;
        SDL_strlcpy(C.listError, "not_local", sizeof(C.listError));
        unlock();
        fprintf(stderr, "bt3: cosm: a test copy (BT3_TT_TOKEN) asks /me/cosmetics only of a local backend (BT3_BACKEND_URL http://127.0.0.1:<port>): not asked\n");
        return;
    }
    memset(&call, 0, sizeof(call));
    call.kind = NET_HTTP_API;
    call.target = "/tagteam/me/cosmetics";
    call.auth = 1;
    call.maxBytes = ME_MAX;
    call.label = "GET /tagteam/me/cosmetics";
    lock();
    C.listState = C.ownOk ? PORT_COSM_LIST_READY : PORT_COSM_LIST_LOADING;
    C.refreshBusy = 1;
    unlock();
    if ((id = NetHttp_Submit(&call, why, sizeof(why))) == 0) {
        lock();
        C.listState = PORT_COSM_LIST_ERROR;
        SDL_strlcpy(C.listError, "busy", sizeof(C.listError));
        C.refreshBusy = 0;
        unlock();
        return;
    }
    memset(&r, 0, sizeof(r));
    for (;;) {
        NetHttpResult p;
        if (NetHttp_Take(id, &r)) {
            break;
        }
        if (NetHttp_Poll(id, &p)) {
            lock();
            C.waking = p.waking;
            if (p.waking > 0 && !C.ownOk) {
                C.listState = PORT_COSM_LIST_WAKING;
            }
            unlock();
        }
        SDL_Delay(50);
    }
    lock();
    C.refreshBusy = 0;
    C.waking = 0;
    if (r.error == NETHTTP_ERR_NO_TOKEN) {
        C.listState = PORT_COSM_LIST_NO_SESSION;
        SDL_strlcpy(C.listError, "no_session", sizeof(C.listError));
    } else if (r.error != NETHTTP_OK || r.status != 200) {
        C.listState = C.ownOk ? PORT_COSM_LIST_READY : PORT_COSM_LIST_ERROR;
        SDL_strlcpy(C.listError, r.error != NETHTTP_OK ? "network" : r.code[0] ? r.code : r.status == 401 ? "no_session" : "server", sizeof(C.listError));
    } else if (Json_Parse(&d, r.body, r.len, 200000, 0) != JSON_OK || Json_Type(&d, 0) != JSON_OBJECT) {
        C.listState = C.ownOk ? PORT_COSM_LIST_READY : PORT_COSM_LIST_ERROR;
        SDL_strlcpy(C.listError, "bad_answer", sizeof(C.listError));
        Json_Free(&d);
    } else {
        int64_t u;
        Json_String(&d, Json_Get(&d, 0, "expiresAt"), until, sizeof(until));
        u = iso_secs(until);
        C.dev = Json_Bool(&d, Json_Get(&d, 0, "dev"), 0);
        items = Json_Get(&d, 0, "items");
        for (i = 0; i < C.items; i++) {
            C.item[i]->src &= ~(unsigned)SRC_OWN; /* (what is no longer owned: no longer listed) */
        }
        for (i = 0; i < Json_Count(&d, items); i++) {
            merge_item(&d, Json_At(&d, items, i), NULL, SRC_OWN, u);
        }
        wear_clear(&C.own);
        merge_chars(&d, Json_Path(&d, 0, "loadout.chars"), &C.own);
        C.ownOk = 1;
        C.listState = PORT_COSM_LIST_READY;
        C.listError[0] = '\0';
        ok = 1;
        Json_Free(&d);
    }
    {
        int n = 0;
        for (i = 0; i < C.items; i++) {
            n += (C.item[i]->src & SRC_OWN) != 0;
        }
        fprintf(stderr, "bt3: cosm: /me/cosmetics: %s (status %d, %d attempt(s), %u ms): %d owned item(s)%s\n", ok ? "ok" : C.listError, r.status, r.attempts,
                (unsigned)(now_ms() - t0), n, C.dev ? " (dev account: the catalog; files only on demand)" : "");
    }
    unlock();
    NetHttp_ResultFree(&r); /* (wipes: the answer held keys) */
}

/* GET /tagteam/me/cosmetics/preview/<item> (this thread) */
static void do_preview(const char *item) {
    NetHttpCall call;
    NetHttpResult r;
    JsonDoc d;
    char path[160];
    int i, items;
    SDL_snprintf(path, sizeof(path), "/tagteam/me/cosmetics/preview/%s", item);
    memset(&call, 0, sizeof(call));
    call.kind = NET_HTTP_API;
    call.target = path;
    call.auth = 1;
    call.maxBytes = 256 * 1024;
    call.label = "GET /tagteam/me/cosmetics/preview";
    memset(&r, 0, sizeof(r));
    NetHttp_Sync(&call, &r);
    lock();
    if (r.error != NETHTTP_OK || r.status != 200) {
        SDL_strlcpy(C.previewError, r.error != NETHTTP_OK ? "network" : r.code[0] ? r.code : "server", sizeof(C.previewError));
    } else if (Json_Parse(&d, r.body, r.len, 0, 0) == JSON_OK) {
        char until[40] = "";
        Json_String(&d, Json_Get(&d, 0, "expiresAt"), until, sizeof(until));
        items = Json_Get(&d, 0, "items");
        if (Json_Type(&d, items) != JSON_ARRAY) {
            items = -1;
        }
        for (i = 0; items >= 0 ? i < Json_Count(&d, items) : i < 1; i++) {
            int x = merge_item(&d, items >= 0 ? Json_At(&d, items, i) : Json_Get(&d, 0, "item"), NULL, SRC_PREVIEW, iso_secs(until));
            want(x, PRIO_PREVIEW, 0);
        }
        C.previewError[0] = '\0';
        Json_Free(&d);
    } else {
        SDL_strlcpy(C.previewError, "bad_answer", sizeof(C.previewError));
    }
    fprintf(stderr, "bt3: cosm: preview of an item: status %d %s\n", r.status, C.previewError);
    unlock();
    NetHttp_ResultFree(&r);
}

/* the next file to fetch (under the lock): the highest priority first; -1 none */
static int pick(int *fileOut) {
    int i, k, best = -1, bk = 0, bp = -1;
    uint64_t now = now_ms();
    for (i = 0; i < C.items; i++) {
        CItem *it = C.item[i];
        if (it->prio < 0 || !it->available) {
            continue;
        }
        if (it->prefetch && it->prio < PRIO_PREVIEW && C.prefetched >= PREFETCH_CAP) {
            continue;
        }
        for (k = 0; k < it->nfiles; k++) {
            CFile *f = &it->file[k];
            int ready = f->state == PORT_COSM_QUEUED || (f->state == PORT_COSM_FAILED && !f->expired && f->tries > 0 && f->tries < TRIES_MAX && now >= f->retryAt);
            if (ready && it->prio > bp && f->keyed) { /* (no key yet, e.g. "self" before /me/cosmetics: waits for it) */
                best = i, bk = k, bp = it->prio;
            }
        }
    }
    *fileOut = bk;
    return best;
}

/* one file: cache or download, open, check (this thread) */
static void fetch(int idx, int k) {
    CItem *it = C.item[idx];
    CFile *f = &it->file[k];
    TtAssetFile a;
    uint8_t *cipher = NULL, *plain = NULL;
    size_t clen = 0;
    int gen, e, from = 0, status = 0, type, chara, costume, part, prefetch, keyed = f->keyed, checked = 0;
    char h8[9], label[24], why[96] = "", name[33] = "";
    uint64_t t0 = now_ms();
    int64_t until;

    a = f->a;
    gen = f->gen;
    until = f->until;
    type = it->type, chara = it->chara, costume = it->costume, part = it->part, prefetch = it->prefetch && it->prio < PRIO_PREVIEW;
    f->state = PORT_COSM_DOWNLOADING;
    f->got = 0;
    unlock();

    short8(a.sha256Cipher, h8);
    SDL_snprintf(label, sizeof(label), "c/%s", h8);
    if (OCache_Get(OCACHE_CIPHER, a.sha256Cipher, a.sizeCipher, &cipher, &clen)) {
        from = 1; /* (the cache checked its sha256: its name) */
    } else if (!keyed || a.url[0] == '\0') {
        SDL_strlcpy(why, "not in the cache and no address", sizeof(why));
    } else if (until != 0 && (int64_t)time(NULL) > until - 15) {
        SDL_strlcpy(why, "its address expired", sizeof(why));
        status = 403;
    } else {
        NetHttpCall call;
        NetHttpResult r;
        int id;
        memset(&call, 0, sizeof(call));
        call.kind = NET_HTTP_DOWNLOAD;
        if (envs("BT3_TEST_COSM_BADSIG") != NULL && backend_local() && !f->tampered && strstr(a.url, "sig=") != NULL) {
            char *sg = strstr(a.url, "sig=") + 4;
            *sg = *sg == 'A' ? 'B' : 'A'; /* (test (a): an expired / spoiled address, the backend answers 403 bad_signature) */
            f->tampered = 1;
            fprintf(stderr, "bt3: cosm: (test) %s: its address is spoiled on purpose\n", label);
        }
        call.target = a.url;
        call.expectBytes = a.sizeCipher;
        call.maxBytes = a.sizeCipher;
        call.label = label;
        memset(&r, 0, sizeof(r));
        if ((id = NetHttp_Submit(&call, why, sizeof(why))) != 0) {
            for (;;) {
                NetHttpResult p;
                if (NetHttp_Take(id, &r)) {
                    break;
                }
                if (NetHttp_Poll(id, &p)) {
                    lock();
                    if (f->gen == gen) {
                        f->got = (uint32_t)p.got;
                    }
                    unlock();
                }
                SDL_Delay(40);
            }
            status = r.status;
            if (r.error == NETHTTP_OK && r.status == 200 && r.len == a.sizeCipher) {
                cipher = (uint8_t *)r.body;
                clen = r.len;
                r.body = NULL;
                from = 2;
                if (!OCache_Put(OCACHE_CIPHER, a.sha256Cipher, cipher, clen)) {
                    fprintf(stderr, "bt3: cosm: %s: not kept in the disk cache (no room / the disk refused): kept in memory this session\n", label);
                }
            } else {
                SDL_snprintf(why, sizeof(why), "%s", r.error != NETHTTP_OK ? r.why : r.status == 403 ? "its address expired or is not valid (403)" : "the server said no");
            }
            NetHttp_ResultFree(&r);
        }
    }
    e = -1;
    if (cipher != NULL) {
        e = TtAsset_Open(&a, cipher, clen, &plain);
        if (e == TT_ASSET_BAD_CIPHER || e == TT_ASSET_BAD_LENGTH) {
            OCache_Remove(OCACHE_CIPHER, a.sha256Cipher);
        }
        if (e != TT_ASSET_OK) {
            SDL_snprintf(why, sizeof(why), "%s", TtAsset_ErrorName(e));
            if (e == TT_ASSET_BAD_TAG || e == TT_ASSET_BAD_PLAIN) {
                OCache_Remove(OCACHE_CIPHER, a.sha256Cipher);
            }
        }
        if (from == 2) {
            NetHttp_FreeBody((char *)cipher, clen);
        } else {
            OCache_FreeData(cipher, clen);
        }
    }
    if (plain != NULL) { /* the game's check */
        const char *w = NULL;
        if (type == PORT_COSM_SKIN) {
            if (chara < 0) {
                w = "no character / costume";
            } else if (Port_GameFilesNamed()) {
                w = Port_Skin_Check(chara, costume, k == 1, plain, a.size, why, sizeof(why));
                checked = w == NULL;
            } else {
                w = NULL; /* (the game has not named its files yet: checked later, at the latest when the fight assigns it) */
            }
        } else {
            int p = -1;
            w = Bt3Acc_Check(plain, (long)a.size, &p, name, why, (int)sizeof(why));
            checked = w == NULL;
            if (w == NULL && p != part) {
                w = "the piece is for another part than the item's";
                SDL_strlcpy(why, w, sizeof(why));
            }
        }
        if (w != NULL) {
            e = 99;
        }
    }
    TtAsset_Wipe(&a);
    lock();
    if (f->gen != gen) {
        /* the item changed meanwhile (a new address / key, the session ended): this result is not its own */
        if (plain != NULL) {
            TtAsset_FreePlain(plain, a.size);
        }
        if (f->state == PORT_COSM_DOWNLOADING) {
            f->state = f->keyed ? PORT_COSM_QUEUED : PORT_COSM_NONE;
        }
        return;
    }
    if (from == 2 && prefetch) {
        C.prefetched += clen;
    }
    if (e == TT_ASSET_OK) {
        f->state = PORT_COSM_READY;
        f->checked = checked;
        f->why[0] = '\0';
        if (C.ram + f->a.size <= RAM_CAP) {
            f->plain = plain;
            C.ram += f->a.size;
        } else {
            TtAsset_FreePlain(plain, f->a.size); /* (read again from the cache when a fight needs it) */
        }
    } else {
        if (plain != NULL) {
            TtAsset_FreePlain(plain, f->a.size);
        }
        SDL_strlcpy(f->why, why, sizeof(f->why));
        if (e == 99) {
            f->state = PORT_COSM_REJECTED;
        } else if (status == 403) {
            f->state = PORT_COSM_FAILED;
            f->expired = 1;
            if (it->src & (SRC_OWN | SRC_PREVIEW)) {
                C.expiredPending = 1; /* (own: new addresses from /me/cosmetics, at most once a 30 s: the thread's loop) */
            }
        } else {
            f->state = PORT_COSM_FAILED;
            f->tries++;
            if (e == TT_ASSET_BAD_TAG || e == TT_ASSET_BAD_PLAIN || e == TT_ASSET_BAD_FIELDS) {
                f->tries = TRIES_MAX; /* (a wrong key / file of the server: not again this session) */
            } else if (e == TT_ASSET_BAD_CIPHER || e == TT_ASSET_BAD_LENGTH) {
                f->retryAt = now_ms(); /* (a bad copy in the cache, deleted: from the network now) */
            } else {
                f->retryAt = now_ms() + (f->tries == 1 ? 15000u : f->tries == 2 ? 60000u : 240000u);
            }
        }
    }
    fprintf(stderr, "bt3: cosm: %s '%s' %s%s (%u bytes) from %s in %u ms: %s%s%s%s\n", it->type == PORT_COSM_SKIN ? "skin" : "accessory", it->slug,
            it->id, k == 1 ? " torn clothes" : "", (unsigned)f->a.size, from == 1 ? "the disk cache" : from == 2 ? "the network" : "nowhere",
            (unsigned)(now_ms() - t0), f->state == PORT_COSM_READY ? "READY" : f->state == PORT_COSM_REJECTED ? "REJECTED" : "FAILED",
            f->state == PORT_COSM_READY ? (name[0] ? " \"" : "") : ": ", f->state == PORT_COSM_READY ? (name[0] ? name : "") : f->why,
            f->state == PORT_COSM_READY && name[0] ? "\"" : "");
}

static void take_delayed(void) {
    uint64_t now = now_ms();
    for (;;) {
        Delayed *d = NULL, **pp;
        lock();
        for (pp = &C.delayed; *pp != NULL; pp = &(*pp)->next) {
            if ((*pp)->at <= now) {
                d = *pp;
                *pp = d->next;
                break;
            }
        }
        unlock();
        if (d == NULL) {
            return;
        }
        Port_Cosm_RelayItems(-1 - d->slot, d->text, d->len); /* (slot < 0: the delayed copy, taken now) */
        SDL_memset(d->text, 0, (size_t)d->len);
        SDL_free(d);
    }
}

/* (under the lock) a READY skin file met before the game had named its files: the game's check now (one a call). 1 = did one */
static int recheck(void) {
    int i, k;
    if (!Port_GameFilesNamed()) {
        return 0;
    }
    for (i = 0; i < C.items; i++) {
        CItem *it = C.item[i];
        for (k = 0; it->type == PORT_COSM_SKIN && k < it->nfiles; k++) {
            CFile *f = &it->file[k];
            char why[96] = "";
            if (f->state != PORT_COSM_READY || f->checked || f->plain == NULL) {
                continue;
            }
            f->checked = 1;
            if (Port_Skin_Check(it->chara, it->costume, k == 1, f->plain, f->a.size, why, sizeof(why)) != NULL) {
                f->state = PORT_COSM_REJECTED;
                SDL_strlcpy(f->why, why, sizeof(f->why));
                file_drop_plain(f);
            }
            fprintf(stderr, "bt3: cosm: skin '%s' %s%s checked against the game's model file now: %s%s\n", it->slug, it->id, k == 1 ? " torn clothes" : "",
                    f->state == PORT_COSM_READY ? "READY" : "REJECTED: ", f->state == PORT_COSM_READY ? "" : f->why);
            return 1;
        }
    }
    return 0;
}

static int SDLCALL cosm_thread(void *arg) {
    (void)arg;
    OCache_Open(NULL, 0);
    lock();
    for (;;) {
        int k = 0, idx;
        if (C.stop) {
            break;
        }
        if (C.delayed != NULL) {
            unlock();
            take_delayed();
            lock();
        }
        if (C.expiredPending && (C.lastExpiredRefresh == 0 || now_ms() - C.lastExpiredRefresh >= REFRESH_EXPIRED_MS)) {
            C.expiredPending = 0;
            C.lastExpiredRefresh = now_ms();
            C.refreshAsk = 1;
            fprintf(stderr, "bt3: cosm: own file addresses expired: /me/cosmetics asked again for new ones\n");
        }
        if (C.refreshAsk && now_ms() - C.lastRefresh >= REFRESH_MIN_MS) {
            C.refreshAsk = 0;
            C.lastRefresh = now_ms();
            unlock();
            do_refresh();
            lock();
            continue;
        }
        if (C.previewAsk[0] != '\0') {
            char item[sizeof(C.previewAsk)];
            SDL_strlcpy(item, C.previewAsk, sizeof(item));
            C.previewAsk[0] = '\0';
            unlock();
            do_preview(item);
            lock();
            continue;
        }
        if ((idx = pick(&k)) >= 0) {
            fetch(idx, k); /* (unlocks around the work, returns locked) */
            continue;
        }
        if (recheck()) {
            continue;
        }
        SDL_WaitConditionTimeout(C.c, C.m, 500);
    }
    unlock();
    return 0;
}

/* ------------------------------------------------------------------------------------------------ the screens */

void Port_Cosm_Refresh(void) {
    start();
    lock();
    C.refreshAsk = 1;
    if (C.listState == PORT_COSM_LIST_OFF) {
        C.listState = PORT_COSM_LIST_LOADING;
    }
    wake();
    unlock();
}

void Port_Cosm_View(PortCosmView *out) {
    int i, n = 0;
    OCacheStats st;
    memset(out, 0, sizeof(*out));
    if (!C.started) {
        return;
    }
    OCache_Stats(&st);
    lock();
    for (i = 0; i < C.items; i++) {
        n += (C.item[i]->src & SRC_OWN) != 0;
    }
    out->state = C.listState;
    out->waking = C.waking;
    out->dev = C.dev;
    out->owned = n;
    for (i = 0; i < SLOTS; i++) {
        out->relaySlots |= (C.slot[i].state != 0) << i;
    }
    out->bytesRam = (int)C.ram;
    out->cacheFiles = st.files;
    out->cacheMb = (int)(st.bytes >> 20);
    SDL_strlcpy(out->error, C.listError, sizeof(out->error));
    unlock();
}

static void fill(const CItem *it, PortCosmItem *out) {
    uint32_t got = 0, total = 0;
    int k;
    memset(out, 0, sizeof(*out));
    SDL_strlcpy(out->itemId, it->id, sizeof(out->itemId));
    SDL_strlcpy(out->pairOf, it->pairOf, sizeof(out->pairOf));
    SDL_strlcpy(out->slug, it->slug, sizeof(out->slug));
    out->type = it->type;
    out->version = it->version;
    out->chara = it->chara;
    out->costume = it->costume;
    out->part = it->part;
    out->available = it->available;
    out->files = it->nfiles;
    out->state = item_state(it);
    for (k = 0; k < it->nfiles; k++) {
        got += it->file[k].state == PORT_COSM_READY ? it->file[k].a.sizeCipher : it->file[k].got;
        total += it->file[k].a.sizeCipher;
    }
    out->percent = total ? (int)((uint64_t)got * 100 / total) : 0;
}

int Port_Cosm_OwnedAt(int i, PortCosmItem *out) {
    int k, n = 0, ok = 0;
    if (!C.started || i < 0) {
        return 0;
    }
    lock();
    for (k = 0; k < C.items; k++) {
        if ((C.item[k]->src & SRC_OWN) && n++ == i) {
            fill(C.item[k], out);
            ok = 1;
            break;
        }
    }
    unlock();
    return ok;
}

int Port_Cosm_Item(const char *itemId, PortCosmItem *out) {
    int i, ok = 0;
    if (!C.started || itemId == NULL) {
        return 0;
    }
    lock();
    if ((i = item_find(itemId)) >= 0) {
        fill(C.item[i], out);
        ok = 1;
    }
    unlock();
    return ok;
}

int Port_Cosm_Worn(int chara, PortCosmWorn *out) {
    int k, ok;
    memset(out, 0, sizeof(*out));
    if (!C.started || chara < 0 || chara >= CHARS) {
        return 0;
    }
    lock();
    for (k = 0; k < PORT_COSM_COSTUMES; k++) {
        if (C.own.skin[chara][k] >= 0) {
            SDL_strlcpy(out->skin[k], C.item[C.own.skin[chara][k]]->id, sizeof(out->skin[k]));
        }
    }
    for (k = 0; k < PORT_COSM_PARTS; k++) {
        if (C.own.acc[chara][k] >= 0) {
            SDL_strlcpy(out->acc[k], C.item[C.own.acc[chara][k]]->id, sizeof(out->acc[k]));
        }
    }
    ok = C.ownOk;
    unlock();
    return ok;
}

void Port_Cosm_Want(const char *itemId, int priority) {
    if (itemId == NULL) {
        return;
    }
    start();
    lock();
    want(item_find(itemId), priority < 0 ? 0 : priority > 99 ? 99 : priority, 0);
    wake();
    unlock();
}

int Port_Cosm_State(const char *itemId, int *percent) {
    PortCosmItem v;
    if (percent != NULL) {
        *percent = 0;
    }
    if (!Port_Cosm_Item(itemId, &v)) {
        return PORT_COSM_NONE;
    }
    if (percent != NULL) {
        *percent = v.percent;
    }
    return v.state;
}

void Port_Cosm_PreviewWant(const char *itemIdOrSlug) {
    size_t i, n = itemIdOrSlug != NULL ? strlen(itemIdOrSlug) : 0;
    if (n == 0 || n >= sizeof(C.previewAsk)) {
        return;
    }
    for (i = 0; i < n; i++) { /* (it goes into a path: [A-Za-z0-9._-] only) */
        char c = itemIdOrSlug[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) {
            return;
        }
    }
    start();
    lock();
    SDL_strlcpy(C.previewAsk, itemIdOrSlug, sizeof(C.previewAsk));
    C.previewError[0] = '\0';
    wake();
    unlock();
}

int Port_Cosm_PreviewError(char *out, int size) {
    int n = 0;
    if (out == NULL || size <= 0) {
        return 0;
    }
    out[0] = '\0';
    if (!C.started) {
        return 0;
    }
    lock();
    SDL_strlcpy(out, C.previewError, (size_t)size);
    n = (int)strlen(out);
    unlock();
    return n;
}

/* the decrypted file of a READY file, from memory or the cache (caller frees with TtAsset_FreePlain when *own) */
static const uint8_t *plain_of(CFile *f, int *own) {
    uint8_t *c = NULL, *p = NULL;
    size_t n = 0;
    *own = 0;
    if (f->state != PORT_COSM_READY) {
        return NULL;
    }
    if (f->plain != NULL) {
        return f->plain;
    }
    if (!f->keyed || !OCache_Get(OCACHE_CIPHER, f->a.sha256Cipher, f->a.sizeCipher, &c, &n)) {
        return NULL;
    }
    if (TtAsset_Open(&f->a, c, n, &p) != TT_ASSET_OK) {
        p = NULL;
    }
    OCache_FreeData(c, n);
    *own = p != NULL;
    return p;
}

int Port_Cosm_CopyFile(const char *itemId, int damaged, void *out, int size) {
    int i, n = 0, own;
    const uint8_t *p;
    if (!C.started || itemId == NULL || out == NULL || size <= 0) {
        return 0;
    }
    lock();
    i = item_find(itemId);
    if (i >= 0 && (damaged ? 1 : 0) < C.item[i]->nfiles) {
        CFile *f = &C.item[i]->file[damaged ? 1 : 0];
        if ((p = plain_of(f, &own)) != NULL) {
            n = (int)f->a.size;
            memcpy(out, p, (size_t)(n < size ? n : size));
            if (own) {
                TtAsset_FreePlain((uint8_t *)p, f->a.size);
            }
        }
    }
    unlock();
    return n;
}

/* ------------------------------------------------------------------------------------------------ the relay */

void Port_Cosm_RelayReset(void) {
    int i, s, k;
    Delayed *d;
    start();
    lock();
    for (s = 0; s < SLOTS; s++) {
        memset(&C.slot[s], 0, sizeof(C.slot[s]));
        wear_clear(&C.slot[s].wear);
        C.slot[s].character = -1;
    }
    for (i = 0; i < C.items; i++) {
        CItem *it = C.item[i];
        if (it->src & SRC_RELAY) {
            it->src &= ~(unsigned)SRC_RELAY;
            if (it->src == 0) { /* a rival's only: its keys forgotten (the encrypted copy stays in the cache) */
                for (k = 0; k < 2; k++) {
                    file_wipe(&it->file[k]);
                    if (it->file[k].state != PORT_COSM_DOWNLOADING) {
                        it->file[k].state = PORT_COSM_NONE;
                    }
                }
                it->prio = -1;
                it->prefetch = 0;
            }
        }
    }
    while ((d = C.delayed) != NULL) {
        C.delayed = d->next;
        SDL_free(d);
    }
    C.relayOn = 1;
    C.prefetched = 0;
    C.refreshAsk = 1; /* (own keys for the "self" slot) */
    wake();
    unlock();
}

void Port_Cosm_RelayItems(int slot, const char *json, int len) {
    JsonDoc d;
    char st[16] = "", until[40] = "";
    int n, chunk, chunks, early, self, items, i, delayedCopy = slot < 0;
    RSlot *rs;
    int64_t u;
    if (delayedCopy) {
        slot = -1 - slot;
    }
    if (slot == PORT_COSM_SLOT_IN_TEXT && json != NULL && len > 0 && len <= MSG_MAX) {
        if (Json_Parse(&d, json, (size_t)len, 8192, 8) != JSON_OK) {
            fprintf(stderr, "bt3: cosm: a \"cosmetics\" message was not understood (%d bytes): base costume\n", len);
            return;
        }
        slot = (int)Json_IntOr(&d, Json_Get(&d, 0, "slot"), -1);
        Json_Free(&d);
    }
    if (json == NULL || len <= 0 || len > MSG_MAX || slot < 0 || slot >= SLOTS) {
        return;
    }
    start();
    if (!delayedCopy && envs("BT3_TEST_COSM_DELAY") != NULL) { /* (test (c): a late manifest) */
        Delayed *dl = (Delayed *)SDL_malloc(sizeof(Delayed) + (size_t)len);
        if (dl != NULL) {
            memcpy(dl->text, json, (size_t)len);
            dl->text[len] = '\0';
            dl->len = len;
            dl->slot = slot;
            dl->at = now_ms() + (uint64_t)SDL_atoi(envs("BT3_TEST_COSM_DELAY"));
            lock();
            dl->next = C.delayed;
            C.delayed = dl;
            unlock();
            fprintf(stderr, "bt3: cosm: (test) the manifest of slot %d is taken %s ms late\n", slot, envs("BT3_TEST_COSM_DELAY"));
        }
        return;
    }
    if (Json_Parse(&d, json, (size_t)len, 8192, 8) != JSON_OK) {
        fprintf(stderr, "bt3: cosm: a \"cosmetics\" message of slot %d was not understood (%d bytes): base costume\n", slot, len);
        return;
    }
    n = (int)Json_IntOr(&d, Json_Get(&d, 0, "n"), 0);
    chunk = (int)Json_IntOr(&d, Json_Get(&d, 0, "chunk"), 1);
    chunks = (int)Json_IntOr(&d, Json_Get(&d, 0, "chunks"), 1);
    early = Json_Bool(&d, Json_Get(&d, 0, "early"), 0);
    self = Json_Bool(&d, Json_Get(&d, 0, "self"), 0);
    Json_String(&d, Json_Get(&d, 0, "state"), st, sizeof(st));
    Json_String(&d, Json_Get(&d, 0, "expiresAt"), until, sizeof(until));
    u = iso_secs(until);
    if (chunks < 1 || chunks > 4 || chunk < 1 || chunk > chunks) {
        Json_Free(&d);
        return;
    }
    lock();
    rs = &C.slot[slot];
    if (strcmp(st, "ok") != 0 && rs->state == 1) {
        char why[24] = "";
        Json_String(&d, Json_Get(&d, 0, "why"), why, sizeof(why));
        if (strcmp(why, "rate") == 0 || strcmp(why, "unavailable") == 0) {
            /* the backend could not be asked again (its cap, or it is down): what this slot wore by the last manifest
               of the session still holds (its keys stay; files already in the cache need no address) */
            fprintf(stderr, "bt3: cosm: the meeting point's manifest of slot %d (fight %d): none (%s): the session's last one is kept\n", slot, n, why);
            unlock();
            Json_Free(&d);
            return;
        }
    }
    if (chunk == 1 || rs->n != n || rs->early != early || rs->chunks != chunks) {
        /* a new manifest of this slot: what it wore before is replaced (its items and their keys stay for the session) */
        wear_clear(&rs->wear);
        rs->n = n;
        rs->early = early;
        rs->chunks = chunks;
        rs->gotChunks = 0;
    }
    rs->gotChunks++;
    rs->self = self;
    rs->character = (int)Json_IntOr(&d, Json_Get(&d, 0, "character"), -1);
    if (strcmp(st, "ok") != 0) {
        rs->state = 2;
    } else {
        int cnt = 0;
        rs->state = 1;
        items = Json_Get(&d, 0, "items");
        for (i = 0; i < Json_Count(&d, items) && i < 64; i++) {
            char key[PORT_COSM_ID] = "";
            int kt = Json_KeyAt(&d, items, i);
            if (Json_String(&d, kt, key, sizeof(key)) && merge_item(&d, Json_ValueOfKey(&d, kt), key, self ? 0 : SRC_RELAY, u) >= 0) {
                cnt++;
            }
        }
        merge_chars(&d, Json_Get(&d, 0, "chars"), &rs->wear);
        /* asked in the background (the selection is not known yet); "self" = what the others see of me, drawn from my own
           files (their keys come from /me/cosmetics) */
        want_wear(&rs->wear, rs->character);
        {
            int ch, k2, worn = 0;
            for (ch = 0; ch < CHARS; ch++) {
                for (k2 = 0; k2 < PORT_COSM_PARTS; k2++) {
                    worn += rs->wear.acc[ch][k2] >= 0;
                }
                for (k2 = 0; k2 < PORT_COSM_COSTUMES; k2++) {
                    worn += rs->wear.skin[ch][k2] >= 0;
                }
            }
            fprintf(stderr, "bt3: cosm: the meeting point's manifest of slot %d%s (fight %d%s, part %d of %d): %d item(s), %d worn on its characters%s\n", slot,
                    self ? " (this copy, \"self\")" : "", n, early ? ", before the selection" : "", chunk, chunks, cnt, worn,
                    Json_Bool(&d, Json_Get(&d, 0, "partial"), 0) ? " (partial: the Worker left some out)" : "");
        }
    }
    if (rs->state == 2) {
        char why[24] = "";
        Json_String(&d, Json_Get(&d, 0, "why"), why, sizeof(why));
        fprintf(stderr, "bt3: cosm: the meeting point's manifest of slot %d (fight %d): none (%s): base costume\n", slot, n, why);
    }
    wake();
    unlock();
    Json_Free(&d);
}

/* ------------------------------------------------------------------------------------------------ the group partner */

/* (part menus12, B) The Hub's "groupCosmetics" about this player's group partner (gs/net_hub.c, its WebSocket's thread):
   the same manifest as a session's "cosmetics" (PROTOCOL.md 17), kept apart from the sessions' slots (a session's start
   or end does not forget it; its items are SRC_MATE). Its files are asked for at once (the menu shows the partner's
   model now), the partner's character first. */
void Port_Cosm_MateItems(const char *json, int len) {
    JsonDoc d;
    char st[16] = "", until[40] = "";
    int chunk, chunks, items, i, cnt = 0;
    int64_t u;
    if (json == NULL || len <= 0 || len > MSG_MAX) {
        return;
    }
    start();
    if (Json_Parse(&d, json, (size_t)len, 8192, 8) != JSON_OK) {
        fprintf(stderr, "bt3: cosm: the Hub's \"groupCosmetics\" was not understood (%d bytes): the partner's base costume\n", len);
        return;
    }
    chunk = (int)Json_IntOr(&d, Json_Get(&d, 0, "chunk"), 1);
    chunks = (int)Json_IntOr(&d, Json_Get(&d, 0, "chunks"), 1);
    Json_String(&d, Json_Get(&d, 0, "state"), st, sizeof(st));
    Json_String(&d, Json_Get(&d, 0, "expiresAt"), until, sizeof(until));
    u = iso_secs(until);
    if (chunks < 1 || chunks > 4 || chunk < 1 || chunk > chunks) {
        Json_Free(&d);
        return;
    }
    lock();
    if (chunk == 1) { /* (his look: in every message; read once) */
        int lk = Json_Get(&d, 0, "look");
        C.mateLook = 1;
        C.mateC = lk >= 0 && Json_Type(&d, lk) == JSON_OBJECT ? (int)Json_IntOr(&d, Json_Get(&d, lk, "c"), -1) : -1;
        C.mateC = C.mateC >= 0 && C.mateC < CHARS ? C.mateC : -1;
        C.mateCos = C.mateC >= 0 ? (int)Json_IntOr(&d, Json_Get(&d, lk, "cos"), 0) & 3 : 0;
        C.mateDmg = C.mateC >= 0 && Json_Bool(&d, Json_Get(&d, lk, "dmg"), 0);
    }
    if (strcmp(st, "ok") != 0 && C.mate.state == 1) {
        char why[24] = "";
        Json_String(&d, Json_Get(&d, 0, "why"), why, sizeof(why));
        if (strcmp(why, "rate") == 0 || strcmp(why, "unavailable") == 0) { /* (the backend could not be asked: what he wore stays) */
            unlock();
            Json_Free(&d);
            return;
        }
    }
    if (chunk == 1) {
        wear_clear(&C.mate.wear);
        C.mate.chunks = chunks;
        C.mate.gotChunks = 0;
    }
    C.mate.gotChunks++;
    C.mate.character = (int)Json_IntOr(&d, Json_Get(&d, 0, "character"), -1);
    if (strcmp(st, "ok") != 0) {
        C.mate.state = 2;
        wear_clear(&C.mate.wear);
    } else {
        C.mate.state = 1;
        items = Json_Get(&d, 0, "items");
        for (i = 0; i < Json_Count(&d, items) && i < 64; i++) {
            char key[PORT_COSM_ID] = "";
            int kt = Json_KeyAt(&d, items, i);
            if (Json_String(&d, kt, key, sizeof(key)) && merge_item(&d, Json_ValueOfKey(&d, kt), key, SRC_MATE, u) >= 0) {
                cnt++;
            }
        }
        merge_chars(&d, Json_Get(&d, 0, "chars"), &C.mate.wear);
        if (C.mate.character >= 0 && C.mate.character < CHARS) {
            int k;
            for (k = 0; k < PORT_COSM_PARTS; k++) {
                want(C.mate.wear.acc[C.mate.character][k], 60, 0);
            }
            for (k = 0; k < PORT_COSM_COSTUMES; k++) {
                want(C.mate.wear.skin[C.mate.character][k], 60, 0);
            }
        }
    }
    fprintf(stderr, "bt3: cosm: the group partner's manifest (part %d of %d): %s, %d item(s), character %d\n", chunk, chunks,
            C.mate.state == 1 ? "ok" : "none (base costume)", cnt, C.mate.character);
    wake();
    unlock();
    Json_Free(&d);
}

/* (part menus12, B) No group partner any more: what he wore is forgotten (his items' keys stay until the program ends; the
   encrypted copies stay in the cache). */
void Port_Cosm_MateReset(void) {
    start();
    lock();
    memset(&C.mate, 0, sizeof(C.mate));
    wear_clear(&C.mate.wear);
    C.mate.character = -1;
    C.mateLook = C.mateC = C.mateCos = C.mateDmg = 0;
    unlock();
}

/* (part menus12, B) The group partner's look as the Hub said it: 1 = said (*c -1 = no favourite), 0 = not yet. */
int Port_Cosm_MateLook(int *c, int *cos, int *dmg) {
    int ok;
    start();
    lock();
    ok = C.mateLook;
    *c = C.mateC;
    *cos = C.mateCos;
    *dmg = C.mateDmg;
    unlock();
    return ok;
}

/* (part menus12, B) What the group partner wears on `chara`, as Port_Cosm_Worn: 1 = his manifest is there. */
/* (fixb13) the skin the player of the session's meeting point slot `slot` wears on (chara, costume): its item id into out,
   1 = one (the slot's manifest names it); 0 = none / no manifest yet. For the online select's View 2 (only drawing). */
int Port_Cosm_SlotSkin(int slot, int chara, int costume, char *out, int size) {
    int ok = 0, idx;
    if (out != NULL && size > 0) {
        out[0] = '\0';
    }
    if (!C.started || out == NULL || size <= 0 || slot < 0 || slot >= SLOTS || chara < 0 || chara >= CHARS || costume < 0 || costume > 3) {
        return 0;
    }
    lock();
    idx = C.slot[slot].state == 1 ? C.slot[slot].wear.skin[chara][costume] : -1;
    if (idx >= 0 && idx < C.items && C.item[idx]->type == PORT_COSM_SKIN) {
        SDL_strlcpy(out, C.item[idx]->id, (size_t)size);
        ok = 1;
    }
    unlock();
    return ok;
}

int Port_Cosm_MateWorn(int chara, PortCosmWorn *out) {
    int k, ok;
    memset(out, 0, sizeof(*out));
    if (!C.started || chara < 0 || chara >= CHARS) {
        return 0;
    }
    lock();
    for (k = 0; k < PORT_COSM_COSTUMES; k++) {
        if (C.mate.wear.skin[chara][k] >= 0) {
            SDL_strlcpy(out->skin[k], C.item[C.mate.wear.skin[chara][k]]->id, sizeof(out->skin[k]));
        }
    }
    for (k = 0; k < PORT_COSM_PARTS; k++) {
        if (C.mate.wear.acc[chara][k] >= 0) {
            SDL_strlcpy(out->acc[k], C.item[C.mate.wear.acc[chara][k]]->id, sizeof(out->acc[k]));
        }
    }
    ok = C.mate.state == 1;
    unlock();
    return ok;
}

/* ------------------------------------------------------------------------------------------------ the fight */

static int allowed(const CItem *it, int chara) {
    int in = (it->allow[chara >> 5] >> (chara & 31)) & 1, out = (it->deny[chara >> 5] >> (chara & 31)) & 1;
    return (!it->hasAllow || in) && !(it->hasDeny && out);
}

/* (test) BT3_TEST_COSM: the manifest lines, once */
static int test_load(void) {
    const char *path = envs("BT3_TEST_COSM");
    FILE *fp;
    static char line[MSG_MAX + 2];
    int lines = 0;
    if (path == NULL || C.testDone) {
        return C.testDone == 2; /* (taken: every fight of the run maps slot k to fighter k) */
    }
    C.testDone = 1;
    if (!backend_local()) {
        fprintf(stderr, "bt3: cosm: (test) BT3_TEST_COSM needs BT3_BACKEND_URL=http://127.0.0.1:<port> (a local backend): not used\n");
        return 0;
    }
    if ((fp = fopen(path, "rb")) == NULL) {
        fprintf(stderr, "bt3: cosm: (test) %s cannot be read\n", path);
        return 0;
    }
    Port_Cosm_RelayReset();
    while (fgets(line, sizeof(line), fp) != NULL) {
        JsonDoc d;
        int s = -1;
        size_t n = strlen(line);
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) {
            line[--n] = '\0';
        }
        if (n == 0) {
            continue;
        }
        if (Json_Parse(&d, line, n, 8192, 8) == JSON_OK) {
            s = (int)Json_IntOr(&d, Json_Get(&d, 0, "slot"), -1);
            Json_Free(&d);
        }
        if (s >= 0 && s < SLOTS) {
            Port_Cosm_RelayItems(s, line, (int)n);
            lines++;
        }
    }
    fclose(fp);
    {   /* wait for the files (test only) */
        const char *w = envs("BT3_TEST_COSM_WAIT");
        uint64_t limit = now_ms() + (uint64_t)(w != NULL ? SDL_atoi(w) : 20000);
        int busy = 1;
        while (busy && now_ms() < limit) {
            int i, k;
            busy = 0;
            lock();
            for (i = 0; i < C.items; i++) {
                for (k = 0; k < C.item[i]->nfiles; k++) {
                    busy |= C.item[i]->prio >= 0 && (C.item[i]->file[k].state == PORT_COSM_QUEUED || C.item[i]->file[k].state == PORT_COSM_DOWNLOADING);
                }
            }
            unlock();
            SDL_Delay(busy ? 20 : 0);
        }
    }
    fprintf(stderr, "bt3: cosm: (test) BT3_TEST_COSM: %d manifest line(s) taken (slot k = fighter k)\n", lines);
    C.testDone = 2;
    return 1;
}

static unsigned sAssigned; /* the fighters this module assigned skins / accessories to (game thread) */

/* (test) BT3_TEST_COSM_ME=<seconds>: at the first fight's load, /me/cosmetics and every owned item fetched (the test of
   SHOP_CLIENT_RECON 3.3: a sleeping backend, a spoiled address, a changed cache file, no disk); one line per file and a
   summary; waits at most that long (test only). Local backend only. */
static void test_me(void) {
    static int done;
    const char *w = envs("BT3_TEST_COSM_ME");
    uint64_t limit;
    int i, k, busy = 1, n[6] = {0};
    if (w == NULL || done) {
        return;
    }
    done = 1;
    if (!backend_local()) {
        fprintf(stderr, "bt3: cosm: (test) BT3_TEST_COSM_ME needs a local backend: not used\n");
        return;
    }
    limit = now_ms() + (uint64_t)SDL_atoi(w) * 1000u;
    Port_Cosm_Refresh();
    while (now_ms() < limit && (C.listState != PORT_COSM_LIST_READY || busy)) {
        SDL_Delay(100);
        lock();
        busy = C.listState != PORT_COSM_LIST_READY;
        if (C.dev && C.ownOk) {
            want_wear(&C.own, -1); /* (a dev account "owns" the whole catalog: only what it wears, as in a session) */
        }
        for (i = 0; i < C.items; i++) {
            if (C.item[i]->src & SRC_OWN) {
                if (!C.dev) {
                    want(i, 50, 0);
                }
                for (k = 0; k < C.item[i]->nfiles; k++) {
                    int st = C.item[i]->file[k].state;
                    busy |= st == PORT_COSM_QUEUED || st == PORT_COSM_DOWNLOADING ||
                            (st == PORT_COSM_FAILED && (C.item[i]->file[k].expired || (C.item[i]->file[k].tries > 0 && C.item[i]->file[k].tries < TRIES_MAX)));
                }
            }
        }
        wake();
        unlock();
    }
    lock();
    for (i = 0; i < C.items; i++) {
        if (C.item[i]->src & SRC_OWN) {
            n[item_state(C.item[i])]++;
        }
    }
    fprintf(stderr, "bt3: cosm: (test) BT3_TEST_COSM_ME: list %d (%s), owned items: %d READY, %d REJECTED, %d FAILED, %d other; disk cache %s\n", C.listState,
            C.listError, n[PORT_COSM_READY], n[PORT_COSM_REJECTED], n[PORT_COSM_FAILED], n[0] + n[1] + n[2], busy ? "(still busy at the time limit)" : "");
    unlock();
}

void Port_Cosm_FightBegin(void) {
    int f, nf, test = 0;
    /* (called only when plat_skin.c's table is not frozen, i.e. once per fight load; also when that load runs in a pass that
       will be undone, as the SYNCTEST's first pass: the table then stays frozen for the real pass, which sees the same) */
    if (envs("BT3_TEST_COSM_ME") != NULL) {
        test_me();
    }
    if (envs("BT3_TEST_COSM") != NULL) {
        test = test_load();
    }
    if (!C.started) {
        return; /* (no online session ever began, no test: the fight is exactly as before) */
    }
    lock();
    if (!C.relayOn) {
        unlock();
        return;
    }
    nf = Bt3TagTeam_RealFighterCount();
    nf = nf > FIGHTERS ? FIGHTERS : nf < 0 ? 0 : nf;
    for (f = 0; f < FIGHTERS; f++) {
        int k = test ? (f < SLOTS ? f : -1) : Relay4_CosmSlotOfFighter(f), side, mem, chara, costume, p, ch, nfiles = 0, nacc = 0;
        PortSkinFile files[PORT_SKIN_FILES];
        uint8_t *owned[PORT_SKIN_FILES];
        int ownedN = 0;
        char line[600], skinLabel[PORT_COSM_SLUG] = "";
        size_t at = 0;
        RSlot *rs;
        if ((sAssigned >> f) & 1) { /* (only what this module gave: another's assignment, e.g. BT3_FIGHT_SKINS, is left) */
            Port_Skin_ClearFighter(f);
            Bt3Acc_ClearFighter(f);
            sAssigned &= ~(1u << f);
        }
        if (f >= nf || k < 0 || k >= SLOTS) {
            continue;
        }
        Port_Skin_ClearFighter(f);
        Bt3Acc_ClearFighter(f);
        sAssigned |= 1u << f;
        side = Bt3TagTeam_Side(f), mem = Bt3TagTeam_Member(f);
        if (side < 0 || side > 1 || mem < 0 || mem >= BattleSide_GetMemberCount(side)) {
            continue;
        }
        chara = BattleSide_GetMemberChara(side, mem);
        costume = BattleSide_GetMemberCostume(side, mem);
        rs = &C.slot[k];
        at += (size_t)SDL_snprintf(line + at, sizeof(line) - at, "fighter %d (slot %d%s, character %d costume %d):", f, k, rs->self ? ", this copy" : "", chara, costume);
        if (chara < 0 || chara >= CHARS || costume < 0 || costume > 3 || rs->state != 1) {
            SDL_snprintf(line + at, sizeof(line) - at, " %s", rs->state == 0 ? "no manifest yet: base costume this fight" : rs->state == 2 ? "nothing (none)" : "?");
            fprintf(stderr, "bt3: cosm: fight: %s\n", line);
            continue;
        }
        /* skins of this costume: its character first, then the others of its loadout (forms, fusion results) */
        for (p = -1; p < CHARS && nfiles + 2 <= PORT_SKIN_FILES; p++) {
            int c2 = p < 0 ? chara : p, idx, j;
            CItem *it;
            if ((p >= 0 && p == chara) || (idx = rs->wear.skin[c2][costume]) < 0) {
                continue;
            }
            it = C.item[idx];
            if (it->chara != c2 || it->costume != costume) {
                continue;
            }
            if (!it->available || it->file[0].state != PORT_COSM_READY) {
                /* (its model file: a torn-clothes file that is not ready / refused leaves only that model as the game's) */
                if (it->available && it->file[0].state != PORT_COSM_REJECTED) {
                    want(idx, PRIO_FIGHT, 0);
                }
                at += (size_t)SDL_snprintf(line + at, sizeof(line) - at, " skin '%s' for %d not ready (%d);", it->slug, c2, item_state(it));
                continue;
            }
            if (item_state(it) != PORT_COSM_READY) {
                if (it->file[1].state != PORT_COSM_REJECTED) {
                    want(idx, PRIO_FIGHT, 0);
                }
                at += (size_t)SDL_snprintf(line + at, sizeof(line) - at, " (its torn clothes %s)", it->file[1].state == PORT_COSM_REJECTED ? "refused" : "not ready");
            }
            for (j = 0; j < it->nfiles; j++) {
                int own;
                const uint8_t *pl = it->file[j].state == PORT_COSM_READY ? plain_of(&it->file[j], &own) : NULL;
                if (pl == NULL) {
                    continue;
                }
                files[nfiles].chara = c2;
                files[nfiles].costume = costume;
                files[nfiles].damaged = j == 1;
                files[nfiles].data = pl;
                files[nfiles].size = it->file[j].a.size;
                nfiles++;
                if (own) {
                    owned[ownedN++] = (uint8_t *)pl;
                }
            }
            if (skinLabel[0] == '\0') {
                SDL_snprintf(skinLabel, sizeof(skinLabel), "%s%s", it->slug, p < 0 ? "" : " (+ other characters')");
            }
            at += (size_t)SDL_snprintf(line + at, sizeof(line) - at, " skin '%s' for %d (%d file%s);", it->slug, c2, it->nfiles, it->nfiles > 1 ? "s" : "");
        }
        if (nfiles > 0) {
            char report[300];
            int acc = Port_Skin_AssignFighter(f, chara, costume, files, nfiles, skinLabel, report, sizeof(report));
            at += (size_t)SDL_snprintf(line + at, sizeof(line) - at, " %d of %d model file(s) taken;", acc, nfiles);
        }
        for (ch = 0; ch < ownedN; ch++) {
            size_t sz = 0;
            int q;
            for (q = 0; q < nfiles; q++) {
                if (files[q].data == owned[ch]) {
                    sz = files[q].size;
                }
            }
            TtAsset_FreePlain(owned[ch], sz);
        }
        /* accessories of its character (worn on all its forms) */
        for (p = 0; p < PORT_COSM_PARTS; p++) {
            int idx = rs->wear.acc[chara][p], own;
            CItem *it;
            const uint8_t *pl;
            if (idx < 0) {
                continue;
            }
            it = C.item[idx];
            if (!allowed(it, chara)) {
                at += (size_t)SDL_snprintf(line + at, sizeof(line) - at, " %s '%s' not for this character;", kPart[p], it->slug);
                continue;
            }
            if (item_state(it) != PORT_COSM_READY || (pl = plain_of(&it->file[0], &own)) == NULL) {
                want(idx, PRIO_FIGHT, 0);
                at += (size_t)SDL_snprintf(line + at, sizeof(line) - at, " %s '%s' not ready (%d);", kPart[p], it->slug, item_state(it));
                continue;
            }
            if (Bt3Acc_AssignFighter(f, kPart[p], pl, (long)it->file[0].a.size, it->slug)) {
                nacc++;
                at += (size_t)SDL_snprintf(line + at, sizeof(line) - at, " %s '%s';", kPart[p], it->slug);
            }
            if (own) {
                TtAsset_FreePlain((uint8_t *)pl, it->file[0].a.size);
            }
        }
        if (at >= sizeof(line) - 1) {
            line[sizeof(line) - 2] = '+';
        }
        fprintf(stderr, "bt3: cosm: fight: %s%s\n", line, nfiles == 0 && nacc == 0 ? " nothing worn" : "");
    }
    wake();
    unlock();
    Bt3Acc_Freeze();
}

void Port_Cosm_FightEnd(void) {
    Bt3Acc_Thaw();
}
