/* tbo_card.c - part G4 of the shop client: the shop's card pictures, decoded and kept for the menus. See tbo_card.h. */
#include "tbo_card.h"
#include "update_sign.h"
#include "../../../include/menu/tbo_card.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>

typedef struct {
    char key[65];
    uint32_t *px; /* RGBA, alpha 0..255 */
    uint32_t w, h;
    uint32_t version; /* changes whenever the place changes (filled or emptied) */
    uint64_t usedMs;
} Card;

static SDL_SpinLock sInitLock;
static SDL_Mutex *sM;
static Card sCards[TBO_CARD_SLOTS];
static uint32_t sVersion;

static void lk(void) {
    if (sM == NULL) {
        SDL_LockSpinlock(&sInitLock);
        if (sM == NULL) {
            sM = SDL_CreateMutex();
        }
        SDL_UnlockSpinlock(&sInitLock);
    }
    SDL_LockMutex(sM);
}
static void ulk(void) {
    SDL_UnlockMutex(sM);
}

static uint32_t next_version(void) {
    if (++sVersion == 0) {
        sVersion = 1;
    }
    return sVersion;
}

static int good_key(const char *k) {
    size_t i, n = k != NULL ? strlen(k) : 0;
    if (n == 0 || n > 64) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        char c = k[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '.' || c == '-')) {
            return 0;
        }
    }
    return 1;
}

static void setwhy(char *why, size_t size, const char *s) {
    if (why != NULL && size > 0) {
        SDL_strlcpy(why, s, size);
    }
}

static uint32_t be32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* half the size, each pixel the average of 2 x 2, colour weighted by alpha (no dark rims round what is cut out) */
static uint32_t *halve(const uint32_t *src, uint32_t w, uint32_t h, uint32_t *ow, uint32_t *oh) {
    uint32_t nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1, x, y;
    uint32_t *dst = (uint32_t *)malloc((size_t)nw * nh * 4);
    if (dst == NULL) {
        return NULL;
    }
    for (y = 0; y < nh; y++) {
        for (x = 0; x < nw; x++) {
            uint32_t x0 = x * 2 < w ? x * 2 : w - 1, x1 = x * 2 + 1 < w ? x * 2 + 1 : w - 1;
            uint32_t y0 = y * 2 < h ? y * 2 : h - 1, y1 = y * 2 + 1 < h ? y * 2 + 1 : h - 1;
            uint32_t c[4], aw = 0, out = 0, ch;
            int k;
            c[0] = src[y0 * w + x0];
            c[1] = src[y0 * w + x1];
            c[2] = src[y1 * w + x0];
            c[3] = src[y1 * w + x1];
            for (k = 0; k < 4; k++) {
                aw += c[k] >> 24;
            }
            for (ch = 0; ch < 24; ch += 8) {
                uint32_t sum = 0;
                for (k = 0; k < 4; k++) {
                    sum += ((c[k] >> ch) & 0xFF) * ((c[k] >> 24) + (aw == 0 ? 1 : 0));
                }
                out |= (aw != 0 ? sum / aw : sum / 4) << ch;
            }
            dst[y * nw + x] = out | ((aw + 2) / 4) << 24;
        }
    }
    *ow = nw;
    *oh = nh;
    return dst;
}

/* the PNG to RGBA pixels (alpha 0..255), at most TBO_CARD_KEEP_SIDE a side */
static uint32_t *decode(const uint8_t *png, size_t len, uint32_t *ow, uint32_t *oh, char *why, size_t wsz) {
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    SDL_IOStream *io;
    SDL_Surface *s, *rgba;
    uint32_t w, h, y, *px;
    if (png == NULL || len < 33 || memcmp(png, sig, 8) != 0 || be32(png + 8) != 13 || memcmp(png + 12, "IHDR", 4) != 0) {
        setwhy(why, wsz, "not a PNG");
        return NULL;
    }
    if (len > TBO_CARD_PNG_MAX) {
        setwhy(why, wsz, "the PNG is larger than 512 KB");
        return NULL;
    }
    w = be32(png + 16);
    h = be32(png + 20);
    if (w == 0 || h == 0 || w > TBO_CARD_SIDE_MAX || h > TBO_CARD_SIDE_MAX) { /* (before decoding: no huge allocation) */
        setwhy(why, wsz, "the picture is larger than 1024 x 1024");
        return NULL;
    }
    if ((io = SDL_IOFromConstMem(png, len)) == NULL || (s = SDL_LoadPNG_IO(io, true)) == NULL) {
        setwhy(why, wsz, "the PNG cannot be read");
        return NULL;
    }
    rgba = (uint32_t)s->w == w && (uint32_t)s->h == h ? SDL_ConvertSurface(s, SDL_PIXELFORMAT_RGBA32) : NULL;
    SDL_DestroySurface(s);
    if (rgba == NULL) {
        setwhy(why, wsz, "the PNG cannot be read");
        return NULL;
    }
    px = (uint32_t *)malloc((size_t)w * h * 4);
    for (y = 0; px != NULL && y < h; y++) {
        memcpy(px + (size_t)y * w, (const uint8_t *)rgba->pixels + (size_t)y * (size_t)rgba->pitch, (size_t)w * 4);
    }
    SDL_DestroySurface(rgba);
    while (px != NULL && (w > TBO_CARD_KEEP_SIDE || h > TBO_CARD_KEEP_SIDE)) {
        uint32_t *half = halve(px, w, h, &w, &h);
        free(px);
        px = half;
    }
    if (px == NULL) {
        setwhy(why, wsz, "out of memory");
        return NULL;
    }
    *ow = w;
    *oh = h;
    return px;
}

int PortCard_Put(const char *key, const void *png, size_t len, char *why, size_t whySize) {
    uint32_t w = 0, h = 0, *px;
    int i, place = -1;
    if (!good_key(key)) {
        setwhy(why, whySize, "not a card's key");
        return -1;
    }
    lk();
    for (i = 0; i < TBO_CARD_SLOTS; i++) {
        if (sCards[i].px != NULL && strcmp(sCards[i].key, key) == 0) {
            sCards[i].usedMs = SDL_GetTicks();
            ulk();
            return TBO_CARD_BASE + i;
        }
    }
    ulk();
    px = decode((const uint8_t *)png, len, &w, &h, why, whySize); /* (outside the lock: it takes a while) */
    if (px == NULL) {
        return -1;
    }
    lk();
    for (i = 0; i < TBO_CARD_SLOTS; i++) {
        if (sCards[i].px != NULL && strcmp(sCards[i].key, key) == 0) { /* (another thread put it meanwhile) */
            ulk();
            free(px);
            return TBO_CARD_BASE + i;
        }
        if (sCards[i].px == NULL && place < 0) {
            place = i;
        }
    }
    if (place < 0) { /* every place in use: the one asked for least recently */
        place = 0;
        for (i = 1; i < TBO_CARD_SLOTS; i++) {
            if (sCards[i].usedMs < sCards[place].usedMs) {
                place = i;
            }
        }
        free(sCards[place].px);
    }
    SDL_strlcpy(sCards[place].key, key, sizeof(sCards[place].key));
    sCards[place].px = px;
    sCards[place].w = w;
    sCards[place].h = h;
    sCards[place].usedMs = SDL_GetTicks();
    sCards[place].version = next_version();
    ulk();
    return TBO_CARD_BASE + place;
}

int PortCard_Find(const char *key) {
    int i, id = -1;
    if (key == NULL) {
        return -1;
    }
    lk();
    for (i = 0; i < TBO_CARD_SLOTS; i++) {
        if (sCards[i].px != NULL && strcmp(sCards[i].key, key) == 0) {
            sCards[i].usedMs = SDL_GetTicks();
            id = TBO_CARD_BASE + i;
            break;
        }
    }
    ulk();
    return id;
}

int PortCard_Size(int id) {
    int v = 0, i = id - TBO_CARD_BASE;
    if (i < 0 || i >= TBO_CARD_SLOTS) {
        return 0;
    }
    lk();
    if (sCards[i].px != NULL) {
        v = (int)(sCards[i].w << 16 | sCards[i].h);
    }
    ulk();
    return v;
}

static void empty(Card *c) {
    free(c->px);
    c->px = NULL;
    c->key[0] = '\0';
    c->w = c->h = 0;
    c->version = next_version();
}

void PortCard_Drop(const char *key) {
    int i;
    if (key == NULL) {
        return;
    }
    lk();
    for (i = 0; i < TBO_CARD_SLOTS; i++) {
        if (sCards[i].px != NULL && strcmp(sCards[i].key, key) == 0) {
            empty(&sCards[i]);
        }
    }
    ulk();
}

void PortCard_DropAll(void) {
    int i;
    lk();
    for (i = 0; i < TBO_CARD_SLOTS; i++) {
        if (sCards[i].px != NULL) {
            empty(&sCards[i]);
        }
    }
    ulk();
}

uint32_t TboCard_Version(uint32_t id) {
    uint32_t v = 0, i = id - TBO_CARD_BASE;
    if (i >= TBO_CARD_SLOTS) {
        return 0;
    }
    lk();
    v = sCards[i].version;
    ulk();
    return v;
}

uint32_t *TboCard_Pixels(uint32_t id, uint32_t *version, uint32_t *w, uint32_t *h) {
    uint32_t i = id - TBO_CARD_BASE, *out = NULL;
    size_t k, n;
    if (i >= TBO_CARD_SLOTS) {
        return NULL;
    }
    lk();
    *version = sCards[i].version;
    if (sCards[i].px != NULL) {
        n = (size_t)sCards[i].w * sCards[i].h;
        out = (uint32_t *)malloc(n * 4);
        for (k = 0; out != NULL && k < n; k++) {
            uint32_t c = sCards[i].px[k], a = c >> 24;
            out[k] = (c & 0xFFFFFFu) | ((a * 128 + 127) / 255) << 24; /* the GS's alpha: 0x80 is opaque */
        }
        *w = sCards[i].w;
        *h = sCards[i].h;
    }
    ulk();
    return out;
}

/* ---- BT3_TEST_CARDS ---- */

#define TEST_CARDS 8
static struct {
    int loaded, count;
    char key[TEST_CARDS][65];
    char name[TEST_CARDS][48];
} T;

typedef struct {
    char names[64][256];
    int n;
} Listing;

static SDL_EnumerationResult SDLCALL list_cb(void *u, const char *dir, const char *name) {
    Listing *l = (Listing *)u;
    size_t n = strlen(name);
    (void)dir;
    if (n > 4 && n < 256 && SDL_strcasecmp(name + n - 4, ".png") == 0 && l->n < 64) {
        SDL_strlcpy(l->names[l->n++], name, 256);
    }
    return SDL_ENUM_CONTINUE;
}

static int cmp_names(const void *a, const void *b) {
    return strcmp((const char *)a, (const char *)b);
}

int PortCards_TestLoad(void) {
    const char *dir = getenv("BT3_TEST_CARDS");
    Listing *l;
    int i;
    if (dir == NULL || dir[0] == '\0') {
        return -1; /* (no test: the game's side goes straight on with the boot) */
    }
    if (T.loaded) {
        return T.count;
    }
    T.loaded = 1;
    if ((l = (Listing *)calloc(1, sizeof(Listing))) == NULL) {
        return 0;
    }
    if (!SDL_EnumerateDirectory(dir, list_cb, l)) {
        fprintf(stderr, "bt3: cards: BT3_TEST_CARDS=%s cannot be read\n", dir);
    }
    SDL_qsort(l->names, (size_t)l->n, sizeof(l->names[0]), cmp_names);
    for (i = 0; i < l->n && T.count < TEST_CARDS; i++) {
        char path[1200], why[96], hex[65];
        SDL_PathInfo info;
        void *data;
        size_t len = 0;
        int id;
        SDL_snprintf(path, sizeof(path), "%s/%s", dir, l->names[i]);
        if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE || info.size > (Sint64)TBO_CARD_PNG_MAX) {
            fprintf(stderr, "bt3: cards: %s: not taken (not a file, or larger than 512 KB)\n", l->names[i]);
            continue;
        }
        if ((data = SDL_LoadFile(path, &len)) == NULL) {
            fprintf(stderr, "bt3: cards: %s: cannot be read\n", l->names[i]);
            continue;
        }
        UpdSha256_Hex(data, len, hex);
        id = PortCard_Put(hex, data, len, why, sizeof(why));
        SDL_free(data);
        if (id < 0) {
            fprintf(stderr, "bt3: cards: %s: not taken (%s)\n", l->names[i], why);
            continue;
        }
        SDL_strlcpy(T.key[T.count], hex, sizeof(T.key[0]));
        SDL_snprintf(T.name[T.count], sizeof(T.name[0]), "%.*s", (int)(strlen(l->names[i]) - 4), l->names[i]);
        {
            int wh = PortCard_Size(id);
            fprintf(stderr, "bt3: cards: %s (%.8s, %u B) -> place %d, kept at %d x %d\n", l->names[i], hex, (unsigned)len, id - TBO_CARD_BASE,
                    wh >> 16, wh & 0xFFFF);
        }
        T.count++;
    }
    free(l);
    fprintf(stderr, "bt3: cards: BT3_TEST_CARDS: %d card(s) for the test grid\n", T.count);
    return T.count;
}

int PortCards_TestId(int i) {
    return i >= 0 && i < T.count ? PortCard_Find(T.key[i]) : -1;
}

int PortCards_TestName(int i, char *out, int size) {
    if (out == NULL || size <= 0) {
        return 0;
    }
    out[0] = '\0';
    if (i < 0 || i >= T.count) {
        return 0;
    }
    SDL_strlcpy(out, T.name[i], (size_t)size);
    return 1;
}
