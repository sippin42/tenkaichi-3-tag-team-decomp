/* Shop client tests (parts T1, T2, G4; SHOP_CLIENT_RECON.md "Partes T1, T2 y G4"): port/tests/shop/run.sh builds and runs
 * this with the game's own modules (gs/json_lite.c, net_http.c, tt_gcm.c, tt_asset.c, online_cache.c, tbo_card.c,
 * update_sign.c), Linux with AddressSanitizer + UndefinedBehaviorSanitizer, Windows natively (WinHTTP, its files).
 *   test_shop <data dir> <scratch dir> [http port] [folder of card PNGs]
 * <data dir> = port/tests/shop (vectors.txt, blobs.json from make_data.mjs). The http part needs server.py on that
 * port (127.0.0.1 only) serving files from <scratch dir>/blobs. Prints one line per check; exit 0 = all good. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "../../src/gs/json_lite.h"
#include "../../src/gs/net_http.h"
#include "../../src/gs/online_cache.h"
#include "../../src/gs/tbo_card.h"
#include "../../src/gs/tt_asset.h"
#include "../../src/gs/tt_gcm.h"
#include "../../src/gs/update_sign.h"
#include "../../../include/menu/tbo_card.h"

static int sBad, sGood;
#define CHECK(cond, ...)                         \
    do {                                         \
        if (cond) {                              \
            sGood++;                             \
        } else {                                 \
            sBad++;                              \
            printf("  FAILED line %d: ", __LINE__); \
            printf(__VA_ARGS__);                 \
            printf("\n");                        \
        }                                        \
    } while (0)

static char sData[600], sTmp[600];

/* the deterministic inputs of make_data.mjs: SHA-256 of "<tag>:<n>" blocks */
static uint8_t *gen(const char *tag, size_t n) {
    uint8_t *out = (uint8_t *)malloc(n + 32), blk[32];
    size_t got = 0;
    int c = 0;
    while (got < n) {
        char s[96];
        UpdSha256 h;
        size_t k;
        SDL_snprintf(s, sizeof(s), "%s:%d", tag, c++);
        UpdSha256_Init(&h);
        UpdSha256_Add(&h, s, strlen(s));
        UpdSha256_End(&h, blk);
        k = n - got < 32 ? n - got : 32;
        memcpy(out + got, blk, k);
        got += k;
    }
    return out;
}

static int unhex(const char *h, uint8_t *out, size_t n) {
    return Upd_HexBytes(h, out, n);
}

static char *slurp(const char *path, size_t *n) {
    size_t len = 0;
    void *d = SDL_LoadFile(path, &len);
    char *c;
    if (d == NULL) {
        return NULL;
    }
    c = (char *)malloc(len + 1);
    memcpy(c, d, len);
    c[len] = '\0';
    SDL_free(d);
    if (n != NULL) {
        *n = len;
    }
    return c;
}

/* ---------------------------------------------------------------- JSON */
static void t_json(void) {
    static const char *const good[] = {"{}", "[]", "0", "-0.5e+3", "\"a\\u00e9\\ud83d\\ude00\"", "true", " null ", "{\"a\":[1,{\"b\":null}],\"c\":\"x\"}",
                                       "[[[[[[[[1]]]]]]]]"};
    static const char *const bad[] = {"", "{", "[1,]", "{\"a\":}", "{\"a\" 1}", "01", "1.", "-", "\"\\x\"", "\"a\nb\"", "tru", "[1] 2",
                                      "{\"a\":1,}", "\"\\u12g4\"", "'a'", "[1 2]", "{1:2}", "nul", "\"abc"};
    JsonDoc d;
    char s[64];
    int64_t v;
    size_t i;
    printf("json:\n");
    for (i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
        CHECK(Json_Parse(&d, good[i], strlen(good[i]), 0, 0) == JSON_OK, "good %u refused", (unsigned)i);
        Json_Free(&d);
    }
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        CHECK(Json_Parse(&d, bad[i], strlen(bad[i]), 0, 0) != JSON_OK, "bad %u taken: %s", (unsigned)i, bad[i]);
        Json_Free(&d);
    }
    {
        const char *t = "{\"dev\":false,\"n\":-12,\"big\":9223372036854775807,\"over\":9223372036854775808,\"f\":1.5,"
                        "\"items\":[{\"itemId\":\"a1\",\"files\":[{\"sha\":\"x\"}]},{\"itemId\":\"b\\\"2\"}],\"k\\u0065y\":\"v\"}";
        CHECK(Json_Parse(&d, t, strlen(t), 0, 0) == JSON_OK, "doc refused");
        CHECK(Json_Bool(&d, Json_Get(&d, 0, "dev"), 7) == 0, "dev");
        CHECK(Json_Int(&d, Json_Get(&d, 0, "n"), &v) && v == -12, "n");
        CHECK(Json_Int(&d, Json_Get(&d, 0, "big"), &v) && v == INT64_C(9223372036854775807), "big");
        CHECK(!Json_Int(&d, Json_Get(&d, 0, "over"), &v), "over taken");
        CHECK(!Json_Int(&d, Json_Get(&d, 0, "f"), &v), "fraction taken as int");
        CHECK(Json_Count(&d, Json_Get(&d, 0, "items")) == 2, "items");
        CHECK(Json_String(&d, Json_Path(&d, 0, "items.1.itemId"), s, sizeof(s)) && strcmp(s, "b\"2") == 0, "escaped string");
        CHECK(Json_StrEq(&d, Json_Path(&d, 0, "items.0.files.0.sha"), "x"), "path");
        CHECK(Json_Path(&d, 0, "items.2") < 0 && Json_Path(&d, 0, "nope.x") < 0, "missing path");
        CHECK(Json_String(&d, Json_Get(&d, 0, "key"), s, sizeof(s)) && strcmp(s, "v") == 0, "escaped key");
        CHECK(!Json_String(&d, Json_Get(&d, 0, "items"), s, sizeof(s)), "array as string");
        CHECK(!Json_String(&d, Json_Path(&d, 0, "items.1.itemId"), s, 3), "too small buffer taken");
        CHECK(Json_Get(&d, -1, "x") == -1 && Json_Type(&d, -1) == JSON_NONE, "-1");
        Json_Free(&d);
    }
    {
        const char *t = "\"\\u00e9\\ud83d\\ude00\"", *lone = "\"\\ud83d\"", *nul = "\"a\\u0000\"";
        CHECK(Json_Parse(&d, t, strlen(t), 0, 0) == JSON_OK && Json_String(&d, 0, s, sizeof(s)) && strcmp(s, "\xC3\xA9\xF0\x9F\x98\x80") == 0, "utf-8");
        Json_Free(&d);
        CHECK(Json_Parse(&d, lone, strlen(lone), 0, 0) == JSON_OK && !Json_String(&d, 0, s, sizeof(s)), "lone surrogate taken");
        Json_Free(&d);
        CHECK(Json_Parse(&d, nul, strlen(nul), 0, 0) == JSON_OK && !Json_String(&d, 0, s, sizeof(s)), "\\u0000 taken");
        Json_Free(&d);
    }
    { /* limits */
        char deep[200];
        int k;
        for (k = 0; k < 40; k++) {
            deep[k] = '[';
        }
        for (k = 0; k < 40; k++) {
            deep[40 + k] = ']';
        }
        CHECK(Json_Parse(&d, deep, 80, 0, 0) == JSON_ERR_DEPTH, "depth 40 taken");
        Json_Free(&d);
        CHECK(Json_Parse(&d, deep, 80, 0, 64) == JSON_OK, "depth 40 with limit 64 refused");
        Json_Free(&d);
        CHECK(Json_Parse(&d, "[1,2,3,4,5]", 11, 4, 0) == JSON_ERR_TOKENS, "token limit");
        Json_Free(&d);
        CHECK(Json_Parse(&d, "[1]", (size_t)JSON_MAX_TEXT + 1, 0, 0) == JSON_ERR_SIZE, "size limit");
        Json_Free(&d);
    }
    { /* a large document (a dev account's whole catalogue): 3000 items */
        size_t cap = 3000 * 80 + 16, n = 0;
        char *big = (char *)malloc(cap);
        int k;
        n += (size_t)SDL_snprintf(big + n, cap - n, "{\"items\":[");
        for (k = 0; k < 3000; k++) {
            n += (size_t)SDL_snprintf(big + n, cap - n, "%s{\"itemId\":\"i%d\",\"price\":%d}", k ? "," : "", k, k * 10);
        }
        n += (size_t)SDL_snprintf(big + n, cap - n, "]}");
        CHECK(Json_Parse(&d, big, n, 0, 0) == JSON_OK && Json_Count(&d, Json_Get(&d, 0, "items")) == 3000 &&
                  Json_IntOr(&d, Json_Path(&d, 0, "items.2999.price"), -1) == 29990, "large document");
        Json_Free(&d);
        free(big);
    }
    {
        char q[32];
        CHECK(Json_Quote(q, sizeof(q), "a\"b\\c\n") > 0 && strcmp(q, "\"a\\\"b\\\\c\\u000a\"") == 0, "quote: %s", q);
        CHECK(Json_Quote(q, 5, "abcdef") < 0 && q[0] == '\0', "quote overflow");
    }
    { /* random bytes never crash the parser (ASan watches) */
        uint8_t *r = gen("fuzz", 4096);
        int k;
        for (k = 0; k < 2000; k++) {
            size_t len = (size_t)(r[k % 4096] % 64) + 1, off = (size_t)(k * 7) % 4000, j;
            char buf[80];
            for (j = 0; j < len; j++) {
                buf[j] = "{}[]\",:01-.etrufalsn\\u "[r[(off + j) % 4096] % 24];
            }
            Json_Parse(&d, buf, len, 0, 0);
            Json_String(&d, 0, buf, sizeof(buf));
            Json_Free(&d);
        }
        free(r);
        CHECK(1, "fuzz");
    }
}

/* ---------------------------------------------------------------- AES-256-GCM */
static void t_gcm(void) {
    struct {
        const char *k, *iv, *a, *p, *c, *t;
    } v[] = {{"0000000000000000000000000000000000000000000000000000000000000000", "000000000000000000000000", "", "", "",
              "530f8afbc74536b9a963b4f1c4cb738b"},
             {"0000000000000000000000000000000000000000000000000000000000000000", "000000000000000000000000", "",
              "00000000000000000000000000000000", "cea7403d4d606b6e074ec5d3baf39d18", "d0d1c8a799996bf0265b98b5d48ab919"},
             {"feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308", "cafebabefacedbaddecaf888", "",
              "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b391aafd255",
              "522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662898015ad",
              "b094dac5d93471bdec1a502270e3cc6c"},
             {"feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308", "cafebabefacedbaddecaf888",
              "feedfacedeadbeeffeedfacedeadbeefabaddad2",
              "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39",
              "522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662",
              "76fc6ece0f4e1768cddf8853bb2d551b"}};
    char path[700], *text, *line, *save = NULL;
    int i, n = 0, good = 0;
    printf("aes-256-gcm:\n");
    for (i = 0; i < 4; i++) {
        uint8_t k[32], iv[12], a[64], p[64], c[80], o[80];
        size_t an = strlen(v[i].a) / 2, pn = strlen(v[i].p) / 2, cn = strlen(v[i].c) / 2;
        unhex(v[i].k, k, 32);
        unhex(v[i].iv, iv, 12);
        unhex(v[i].a, a, an);
        unhex(v[i].p, p, pn);
        unhex(v[i].c, c, cn);
        unhex(v[i].t, c + cn, 16);
        TtGcm_Seal(k, iv, a, an, p, pn, o);
        CHECK(memcmp(o, c, cn + 16) == 0, "NIST case %d seal", 13 + i);
        memset(o, 0xEE, sizeof(o));
        CHECK(TtGcm_Open(k, iv, a, an, c, cn + 16, o) && memcmp(o, p, pn) == 0, "NIST case %d open", 13 + i);
        c[cn + 15] ^= 1;
        memset(o, 0xEE, sizeof(o));
        CHECK(!TtGcm_Open(k, iv, a, an, c, cn + 16, o) && o[0] == 0xEE, "NIST case %d tampered tag taken / plaintext written", 13 + i);
    }
    CHECK(!TtGcm_Open((const uint8_t *)"0123456789abcdef0123456789abcdef", (const uint8_t *)"0123456789ab", NULL, 0,
                      (const uint8_t *)"short", 5, NULL), "short input taken");
    SDL_snprintf(path, sizeof(path), "%s/vectors.txt", sData);
    text = slurp(path, NULL);
    CHECK(text != NULL, "no %s", path);
    for (line = text != NULL ? SDL_strtok_r(text, "\n", &save) : NULL; line != NULL; line = SDL_strtok_r(NULL, "\n", &save)) {
        int idx, aadLen, plainLen;
        char shaHex[65], tagHex[33], tag[64], hex[65];
        uint8_t *key, *iv, *aad, *plain, *ct, *out, want[16];
        if (SDL_sscanf(line, "%d %d %d %64s %32s", &idx, &aadLen, &plainLen, shaHex, tagHex) != 5) {
            continue;
        }
        n++;
        SDL_snprintf(tag, sizeof(tag), "v%d:key", idx);
        key = gen(tag, 32);
        SDL_snprintf(tag, sizeof(tag), "v%d:iv", idx);
        iv = gen(tag, 12);
        SDL_snprintf(tag, sizeof(tag), "v%d:aad", idx);
        aad = gen(tag, (size_t)aadLen);
        SDL_snprintf(tag, sizeof(tag), "v%d:plain", idx);
        plain = gen(tag, (size_t)plainLen);
        ct = (uint8_t *)malloc((size_t)plainLen + 16);
        out = (uint8_t *)malloc((size_t)plainLen + 1);
        unhex(tagHex, want, 16);
        TtGcm_Seal(key, iv, aad, (size_t)aadLen, plain, (size_t)plainLen, ct);
        UpdSha256_Hex(ct, (size_t)plainLen, hex);
        if (strcmp(hex, shaHex) == 0 && memcmp(ct + plainLen, want, 16) == 0 &&
            TtGcm_Open(key, iv, aad, (size_t)aadLen, ct, (size_t)plainLen + 16, out) && memcmp(out, plain, (size_t)plainLen) == 0) {
            ct[plainLen / 2] ^= 0x80; /* (a changed byte: the ciphertext's middle, or the tag when empty) */
            if (!TtGcm_Open(key, iv, aad, (size_t)aadLen, ct, (size_t)plainLen + 16, out)) {
                good++;
            }
        }
        free(key), free(iv), free(aad), free(plain), free(ct), free(out);
    }
    free(text);
    CHECK(n == 200 && good == 200, "OpenSSL vectors: %d / %d good", good, n);
    printf("  NIST/McGrew-Viega 13-16 4/4, OpenSSL vectors %d/%d\n", good, n);
}

/* ---------------------------------------------------------------- the backend's blobs */
typedef struct {
    char name[16];
    TtAssetFile f;
    uint8_t *plain, *cipher;
} Blob;
static Blob sBlobs[4];
static int sBlobCount;

static void t_asset(void) {
    char path[700], *text;
    size_t len;
    JsonDoc d;
    int i, files;
    printf("blobs of the backend (tt-asset-crypto.ts):\n");
    { /* base64 */
        uint8_t o[8];
        CHECK(TtAsset_Base64("YWJj", 4, o, 8) == 3 && memcmp(o, "abc", 3) == 0, "b64");
        CHECK(TtAsset_Base64("YWI=", 4, o, 8) == 2 && TtAsset_Base64("YQ==", 4, o, 8) == 1, "b64 padding");
        CHECK(TtAsset_Base64("YWJ", 3, o, 8) < 0 && TtAsset_Base64("YW=j", 4, o, 8) < 0 && TtAsset_Base64("YR==", 4, o, 8) < 0 &&
                  TtAsset_Base64("YWJj", 4, o, 2) < 0 && TtAsset_Base64("Y\nJj", 4, o, 8) < 0, "bad b64 taken");
    }
    SDL_snprintf(path, sizeof(path), "%s/blobs.json", sData);
    text = slurp(path, &len);
    CHECK(text != NULL && Json_Parse(&d, text, len, 0, 0) == JSON_OK, "blobs.json");
    if (text == NULL) {
        return;
    }
    files = Json_Get(&d, 0, "files");
    for (i = 0; i < Json_Count(&d, files) && i < 4; i++) {
        Blob *b = &sBlobs[sBlobCount];
        int it = Json_At(&d, files, i), rc;
        uint8_t *open = NULL, *alt;
        char tag[48], hex[65];
        TtAssetFile wrong;
        Json_String(&d, Json_Get(&d, it, "name"), b->name, sizeof(b->name));
        rc = TtAsset_FromJson(&d, Json_Get(&d, it, "file"), &b->f);
        CHECK(rc == TT_ASSET_OK, "%s: fields refused", b->name);
        if (rc != TT_ASSET_OK) {
            continue;
        }
        SDL_snprintf(tag, sizeof(tag), "blob:%s", b->name);
        b->plain = gen(tag, b->f.size);
        b->cipher = (uint8_t *)malloc(b->f.sizeCipher);
        TtGcm_Seal(b->f.key, b->f.iv, NULL, 0, b->plain, b->f.size, b->cipher);
        UpdSha256_Hex(b->cipher, b->f.sizeCipher, hex);
        CHECK(strcmp(hex, b->f.sha256Cipher) == 0, "%s: not the backend's object", b->name);
        {
            uint64_t t0 = SDL_GetTicksNS();
            rc = TtAsset_Open(&b->f, b->cipher, b->f.sizeCipher, &open);
            printf("  %s: %u B -> %s (%.1f ms for both SHA-256 and GCM)\n", b->name, (unsigned)b->f.size, TtAsset_ErrorName(rc),
                   (double)(SDL_GetTicksNS() - t0) / 1e6);
        }
        CHECK(rc == TT_ASSET_OK && open != NULL && memcmp(open, b->plain, b->f.size) == 0, "%s: open", b->name);
        TtAsset_FreePlain(open, b->f.size);
        /* the three alterations of the recon: a byte of the middle, the tag's last byte, a bit of the key */
        alt = (uint8_t *)malloc(b->f.sizeCipher);
        memcpy(alt, b->cipher, b->f.sizeCipher);
        alt[b->f.size / 2] ^= 0x01;
        CHECK(TtAsset_Open(&b->f, alt, b->f.sizeCipher, &open) == TT_ASSET_BAD_CIPHER && open == NULL, "%s: changed byte (sha)", b->name);
        CHECK(!TtGcm_Open(b->f.key, b->f.iv, NULL, 0, alt, b->f.sizeCipher, alt), "%s: changed byte (tag)", b->name);
        wrong = b->f; /* the object's hash made to match: the tag alone must refuse it */
        UpdSha256_Hex(alt, b->f.sizeCipher, wrong.sha256Cipher);
        CHECK(TtAsset_Open(&wrong, alt, b->f.sizeCipher, &open) == TT_ASSET_BAD_TAG && open == NULL, "%s: changed byte, hash matched", b->name);
        memcpy(alt, b->cipher, b->f.sizeCipher);
        alt[b->f.sizeCipher - 1] ^= 0x80;
        CHECK(TtAsset_Open(&b->f, alt, b->f.sizeCipher, &open) == TT_ASSET_BAD_CIPHER, "%s: changed tag (sha)", b->name);
        UpdSha256_Hex(alt, b->f.sizeCipher, wrong.sha256Cipher);
        CHECK(TtAsset_Open(&wrong, alt, b->f.sizeCipher, &open) == TT_ASSET_BAD_TAG, "%s: changed tag", b->name);
        wrong = b->f;
        wrong.key[7] ^= 0x10;
        CHECK(TtAsset_Open(&wrong, b->cipher, b->f.sizeCipher, &open) == TT_ASSET_BAD_TAG && open == NULL, "%s: wrong key", b->name);
        wrong = b->f;
        wrong.sha256[0] = wrong.sha256[0] == 'a' ? 'b' : 'a';
        CHECK(TtAsset_Open(&wrong, b->cipher, b->f.sizeCipher, &open) == TT_ASSET_BAD_PLAIN && open == NULL, "%s: wrong plain hash", b->name);
        CHECK(TtAsset_Open(&b->f, b->cipher, b->f.sizeCipher - 1, &open) == TT_ASSET_BAD_LENGTH, "%s: short object", b->name);
        TtAsset_Wipe(&wrong);
        free(alt);
        sBlobCount++;
    }
    CHECK(sBlobCount == 4, "4 blobs (%d)", sBlobCount);
    { /* fields of the wrong shape */
        static const char *const bad[] = {
            "{\"alg\":\"AES-128-GCM\",\"sha256\":\"%s\",\"sha256Cipher\":\"%s\",\"size\":1,\"sizeCipher\":17,\"key\":\"%s\",\"iv\":\"AAAAAAAAAAAAAAAA\"}",
            "{\"alg\":\"AES-256-GCM\",\"sha256\":\"%s\",\"sha256Cipher\":\"%s\",\"size\":1,\"sizeCipher\":18,\"key\":\"%s\",\"iv\":\"AAAAAAAAAAAAAAAA\"}",
            "{\"alg\":\"AES-256-GCM\",\"sha256\":\"%s\",\"sha256Cipher\":\"%s\",\"size\":1,\"sizeCipher\":17,\"key\":\"%s\",\"iv\":\"AAAAAAAAAAAAAAAAAAAA\"}",
            "{\"alg\":\"AES-256-GCM\",\"sha256\":\"%s\",\"sha256Cipher\":\"%s\",\"size\":1,\"sizeCipher\":17,\"key\":\"AAAA%s\",\"iv\":\"AAAAAAAAAAAAAAAA\"}",
            "{\"alg\":\"AES-256-GCM\",\"sha256\":\"%s\",\"sha256Cipher\":\"../../%s\",\"size\":1,\"sizeCipher\":17,\"key\":\"%s\",\"iv\":\"AAAAAAAAAAAAAAAA\"}"};
        const char *h = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", *k = "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=";
        char js[600];
        TtAssetFile f;
        JsonDoc e;
        size_t j;
        SDL_snprintf(js, sizeof(js), "{\"alg\":\"AES-256-GCM\",\"sha256\":\"%s\",\"sha256Cipher\":\"%s\",\"size\":1,\"sizeCipher\":17,\"key\":\"%s\",\"iv\":\"AAAAAAAAAAAAAAAA\"}", h, h, k);
        CHECK(Json_Parse(&e, js, strlen(js), 0, 0) == JSON_OK && TtAsset_FromJson(&e, 0, &f) == TT_ASSET_OK, "a good file refused");
        Json_Free(&e);
        for (j = 0; j < sizeof(bad) / sizeof(bad[0]); j++) {
            SDL_snprintf(js, sizeof(js), bad[j], h, h, k);
            CHECK(Json_Parse(&e, js, strlen(js), 0, 0) == JSON_OK && TtAsset_FromJson(&e, 0, &f) == TT_ASSET_BAD_FIELDS, "bad file %u taken",
                  (unsigned)j);
            Json_Free(&e);
        }
    }
    Json_Free(&d);
    free(text);
}

/* ---------------------------------------------------------------- the cache */
typedef struct {
    int id, ok, ops;
} Worker;

static int SDLCALL cache_worker(void *u) {
    Worker *w = (Worker *)u;
    int k;
    w->ok = 1;
    for (k = 0; k < 150; k++) {
        char tag[32], hex[65];
        size_t n;
        uint8_t *d, *got = NULL;
        size_t gl = 0;
        SDL_snprintf(tag, sizeof(tag), "cw%d", (k + w->id) % 24); /* (the threads share names: they race on purpose) */
        n = 3000 + (size_t)(((k + w->id) % 24) % 9) * 1000;
        d = gen(tag, n);
        UpdSha256_Hex(d, n, hex);
        switch ((k * 7 + w->id) % 5) {
        case 0:
        case 1:
            if (!OCache_Put(OCACHE_CIPHER, hex, d, n)) {
                w->ok = 0;
            }
            break;
        case 2:
        case 3:
            if (OCache_Get(OCACHE_CIPHER, hex, 0, &got, &gl) && (gl != n || memcmp(got, d, n) != 0)) {
                w->ok = 0; /* a read gives the right bytes, or nothing */
            }
            OCache_FreeData(got, gl);
            break;
        default:
            OCache_Remove(OCACHE_CIPHER, hex);
            break;
        }
        w->ops++;
        free(d);
    }
    return 0;
}

static int count_files(const char *dir) {
    char **names = SDL_GlobDirectory(dir, NULL, 0, NULL);
    int n = 0;
    if (names != NULL) {
        while (names[n] != NULL) {
            n++;
        }
        SDL_free(names);
    }
    return n;
}

static void t_cache(void) {
    char root[700], hex[65], path[800];
    uint8_t *d[12], *got;
    size_t gl, n = 10000;
    OCacheStats st;
    int i;
    printf("cache:\n");
    SDL_snprintf(root, sizeof(root), "%s/cache", sTmp);
    CHECK(OCache_Open(root, 100000), "open");
    OCache_Stats(&st);
    CHECK(st.files == 0 && st.cap == 100000, "not empty: %d", st.files);
    /* bad names / bytes refused */
    d[0] = gen("c0", n);
    UpdSha256_Hex(d[0], n, hex);
    CHECK(!OCache_Put(OCACHE_CIPHER, "../../etc/passwd", d[0], n), "path traversal taken");
    CHECK(!OCache_Put(OCACHE_CIPHER, "E3B0C44298FC1C149AFBF4C8996FB92427AE41E4649B934CA495991B7852B855", d[0], n), "upper case name taken");
    CHECK(!OCache_Put('x', hex, d[0], n), "unknown kind taken");
    {
        char other[65];
        memcpy(other, hex, 65);
        other[3] = other[3] == '0' ? '1' : '0';
        CHECK(!OCache_Put(OCACHE_CIPHER, other, d[0], n), "bytes under another hash taken (a plaintext could hide so)");
    }
    /* fill: 12 files of 10 000 B in a 100 000 B cache: the oldest go */
    for (i = 0; i < 12; i++) {
        char tag[16];
        SDL_snprintf(tag, sizeof(tag), "c%d", i);
        if (i > 0) {
            d[i] = gen(tag, n);
        }
        UpdSha256_Hex(d[i], n, hex);
        if (i == 1) {
            OCache_Pin(OCACHE_CIPHER, hex, 1); /* pinned before it arrives: never evicted */
        }
        CHECK(OCache_Put(OCACHE_CIPHER, hex, d[i], n), "put %d", i);
        if (i == 4) { /* file 0 used again: it is no longer the oldest */
            UpdSha256_Hex(d[0], n, hex);
            CHECK(OCache_Get(OCACHE_CIPHER, hex, 0, &got, &gl) && gl == n && memcmp(got, d[0], n) == 0, "get 0");
            OCache_FreeData(got, gl);
        }
    }
    OCache_Stats(&st);
    CHECK(st.bytes <= 100000 && st.files == 10 && st.evicted == 2, "eviction: %d files, %u B, %u evicted", st.files, (unsigned)st.bytes, st.evicted);
    for (i = 0; i < 12; i++) {
        int has;
        UpdSha256_Hex(d[i], n, hex);
        has = OCache_Has(OCACHE_CIPHER, hex);
        CHECK(has == !(i == 2 || i == 3), "file %d %s (LRU: 2 and 3 go; 0 was used, 1 pinned)", i, has ? "kept" : "gone");
    }
    /* a file damaged on disk: cut short, then a byte changed */
    UpdSha256_Hex(d[5], n, hex);
    SDL_snprintf(path, sizeof(path), "%s/c/%s", root, hex);
    {
        SDL_IOStream *io = SDL_IOFromFile(path, "wb");
        SDL_WriteIO(io, d[5], n / 2);
        SDL_CloseIO(io);
    }
    CHECK(!OCache_Get(OCACHE_CIPHER, hex, 0, &got, &gl) && got == NULL && !OCache_Has(OCACHE_CIPHER, hex), "cut file taken");
    UpdSha256_Hex(d[6], n, hex);
    SDL_snprintf(path, sizeof(path), "%s/c/%s", root, hex);
    {
        SDL_IOStream *io = SDL_IOFromFile(path, "wb");
        d[6][100] ^= 1;
        SDL_WriteIO(io, d[6], n);
        d[6][100] ^= 1;
        SDL_CloseIO(io);
    }
    CHECK(!OCache_Get(OCACHE_CIPHER, hex, 0, &got, &gl) && !OCache_Has(OCACHE_CIPHER, hex), "changed file taken");
    CHECK(!SDL_GetPathInfo(path, NULL), "damaged file left on disk");
    UpdSha256_Hex(d[7], n, hex);
    CHECK(OCache_Get(OCACHE_CIPHER, hex, 100, &got, &gl) == 0 && OCache_Has(OCACHE_CIPHER, hex), "maxLen: refused but kept");
    /* reopen: leftovers of an interrupted write and foreign files are deleted, the index is kept */
    OCache_Close();
    {
        SDL_IOStream *io;
        SDL_snprintf(path, sizeof(path), "%s/c/%s.1234.tmp", root, hex);
        io = SDL_IOFromFile(path, "wb");
        SDL_WriteIO(io, "half", 4);
        SDL_CloseIO(io);
        SDL_snprintf(path, sizeof(path), "%s/c/notahash", root);
        io = SDL_IOFromFile(path, "wb");
        SDL_WriteIO(io, "x", 1);
        SDL_CloseIO(io);
    }
    CHECK(OCache_Open(root, 100000), "reopen");
    SDL_snprintf(path, sizeof(path), "%s/c", root);
    OCache_Stats(&st);
    CHECK(st.files == 8 && count_files(path) == 8, "after reopen: %d files known, %d on disk", st.files, count_files(path));
    UpdSha256_Hex(d[7], n, hex);
    CHECK(OCache_Get(OCACHE_CIPHER, hex, 0, &got, &gl) && gl == n && memcmp(got, d[7], n) == 0, "get after reopen");
    OCache_FreeData(got, gl);
    /* a damaged index: the folder decides */
    OCache_Close();
    SDL_snprintf(path, sizeof(path), "%s/index.txt", root);
    {
        SDL_IOStream *io = SDL_IOFromFile(path, "wb");
        SDL_WriteIO(io, "garbage\n\x01\x02", 10);
        SDL_CloseIO(io);
    }
    CHECK(OCache_Open(root, 100000), "reopen with a bad index");
    OCache_Stats(&st);
    CHECK(st.files == 8, "bad index: %d files", st.files);
    /* pictures */
    UpdSha256_Hex(d[8], n, hex);
    CHECK(OCache_Put(OCACHE_PICTURE, hex, d[8], n), "picture put");
    SDL_snprintf(path, sizeof(path), "%s/p/%s.png", root, hex);
    CHECK(SDL_GetPathInfo(path, NULL), "p/<sha256>.png");
    /* unpinning lets the cap work again */
    UpdSha256_Hex(d[1], n, hex);
    OCache_Pin(OCACHE_CIPHER, hex, -1);
    OCache_Close();
    for (i = 0; i < 12; i++) {
        free(d[i]);
    }
    /* threads: 4 at once on 24 names in a 60 KB cache (eviction all the time) */
    SDL_snprintf(root, sizeof(root), "%s/cache2", sTmp);
    CHECK(OCache_Open(root, 60000), "open 2");
    {
        Worker w[4];
        SDL_Thread *t[4];
        int ok = 1, ops = 0;
        for (i = 0; i < 4; i++) {
            w[i].id = i;
            w[i].ok = 0;
            w[i].ops = 0;
            t[i] = SDL_CreateThread(cache_worker, "cw", &w[i]);
        }
        for (i = 0; i < 4; i++) {
            SDL_WaitThread(t[i], NULL);
            ok = ok && w[i].ok;
            ops += w[i].ops;
        }
        OCache_Stats(&st);
        SDL_snprintf(path, sizeof(path), "%s/c", root);
        CHECK(ok && ops == 600, "threads: a read gave wrong bytes or a put failed");
        CHECK(st.bytes <= 60000 && count_files(path) == st.files, "threads: %u B, %d files known, %d on disk", (unsigned)st.bytes, st.files,
              count_files(path));
        printf("  threads: %d operations, %d files at the end, %u evicted, %u written\n", ops, st.files, st.evicted, st.written);
    }
    OCache_Close();
}

/* ---------------------------------------------------------------- HTTP */
static int sTokCalls, sInvalidated;
static int tok_get(char *out, size_t size, int timeoutMs, char *why, size_t whySize) {
    (void)timeoutMs, (void)why, (void)whySize;
    sTokCalls++;
    SDL_strlcpy(out, sInvalidated ? "tok-two" : "tok-one", size);
    return 1;
}
static void tok_invalidate(void) {
    sInvalidated = 1;
}
static int tok_none(char *out, size_t size, int timeoutMs, char *why, size_t whySize) {
    (void)timeoutMs;
    out[0] = '\0';
    (void)size;
    SDL_strlcpy(why, "signed out", whySize);
    return 0;
}

static int call(int kind, const char *method, const char *target, const char *body, int auth, size_t expect, size_t max, int timeoutMs,
                int wakeMs, NetHttpResult *r) {
    NetHttpCall c;
    memset(&c, 0, sizeof(c));
    c.kind = kind;
    c.method = method;
    c.target = target;
    c.body = body;
    c.auth = auth;
    c.expectBytes = expect;
    c.maxBytes = max;
    c.timeoutMs = timeoutMs;
    c.wakeBudgetMs = wakeMs;
    return NetHttp_Sync(&c, r);
}

static SDL_AtomicInt sDone;
static void on_done(void *u, NetHttpResult *r) {
    (void)u;
    if (r->error == NETHTTP_OK && r->status == 200) {
        SDL_AtomicIncRef(&sDone);
    }
}

static void t_http(int port) {
    NetHttpResult r;
    char t[300], logPath[700];
    int i;
    uint64_t t0;
    printf("http (server on 127.0.0.1:%d):\n", port);
    SDL_snprintf(logPath, sizeof(logPath), "%s/http_log.txt", sTmp);
    fflush(stderr);
    if (freopen(logPath, "w", stderr) == NULL) {
        printf("  (cannot catch the log)\n");
    }
    NetHttp_SetTokenSource(tok_get, tok_invalidate);
    CHECK(call(NET_HTTP_API, "GET", "/tagteam/ok", NULL, 1, 0, 0, 0, 0, &r) && r.status == 200 && strstr(r.body, "\"auth\":\"yes\"") != NULL,
          "GET ok: %d %s", r.status, r.why);
    NetHttp_ResultFree(&r);
    CHECK(call(NET_HTTP_API, "POST", "/tagteam/ok", "{\"a\":1}", 0, 0, 0, 0, 0, &r) && strstr(r.body, "\"method\":\"POST\"") && strstr(r.body, "\"len\":7"),
          "POST");
    NetHttp_ResultFree(&r);
    CHECK(call(NET_HTTP_API, "PUT", "/tagteam/ok", "{\"b\":2}", 0, 0, 0, 0, 0, &r) && strstr(r.body, "\"method\":\"PUT\""), "PUT");
    NetHttp_ResultFree(&r);
    CHECK(call(NET_HTTP_API, "DELETE", "/tagteam/ok", NULL, 0, 0, 0, 0, 0, &r) && strstr(r.body, "\"method\":\"DELETE\""), "DELETE");
    NetHttp_ResultFree(&r);
    CHECK(!call(NET_HTTP_API, "PATCH", "/tagteam/ok", NULL, 0, 0, 0, 0, 0, &r) && r.error == NETHTTP_ERR_CONFIG, "PATCH taken");
    NetHttp_ResultFree(&r);
    /* 401 -> renewed once */
    sTokCalls = sInvalidated = 0;
    CHECK(call(NET_HTTP_API, "GET", "/tagteam/need2", NULL, 1, 0, 0, 0, 0, &r) && r.status == 200 && r.attempts == 2 && sTokCalls == 3,
          "401 renewal: %d after %d attempts", r.status, r.attempts);
    NetHttp_ResultFree(&r);
    NetHttp_SetTokenSource(tok_get, NULL); /* (no invalidation and the same token: the 401 is the answer, one attempt) */
    sInvalidated = 0;
    CHECK(call(NET_HTTP_API, "GET", "/tagteam/need2", NULL, 1, 0, 0, 0, 0, &r) && r.status == 401 && r.attempts == 1, "401 without renewal");
    NetHttp_ResultFree(&r);
    NetHttp_SetTokenSource(tok_none, NULL);
    CHECK(!call(NET_HTTP_API, "GET", "/tagteam/ok", NULL, 1, 0, 0, 0, 0, &r) && r.error == NETHTTP_ERR_NO_TOKEN && r.attempts == 0, "no session");
    NetHttp_ResultFree(&r);
    NetHttp_SetTokenSource(tok_get, tok_invalidate);
    /* 429 twice with Retry-After: 1 -> 200 after ~2 s */
    t0 = SDL_GetTicks();
    CHECK(call(NET_HTTP_API, "GET", "/tagteam/r429?k=a&n=2", NULL, 0, 0, 0, 0, 0, &r) && r.status == 200 && r.attempts == 3 && SDL_GetTicks() - t0 >= 1900,
          "429 x2: %d, %d attempts", r.status, r.attempts);
    NetHttp_ResultFree(&r);
    CHECK(call(NET_HTTP_API, "GET", "/tagteam/r429?k=b&n=9", NULL, 0, 0, 0, 0, 0, &r) && r.status == 429 && r.attempts == 3 && r.retryAfterSec == 1,
          "429 x9 is the answer after 3: %d %d", r.status, r.attempts);
    NetHttp_ResultFree(&r);
    /* a sleeping service: 503 pages twice, then up (5 s steps) */
    t0 = SDL_GetTicks();
    CHECK(call(NET_HTTP_API, "GET", "/tagteam/asleep?k=c&n=2", NULL, 0, 0, 0, 0, 30000, &r) && r.status == 200 && r.attempts == 3 &&
              SDL_GetTicks() - t0 >= 9500, "asleep x2: %d %d", r.status, r.attempts);
    NetHttp_ResultFree(&r);
    CHECK(!call(NET_HTTP_API, "GET", "/tagteam/asleep?k=d&n=99", NULL, 0, 0, 0, 0, 12000, &r) && r.error == NETHTTP_ERR_ASLEEP && r.attempts == 3,
          "never wakes (budget 12 s): err %d after %d", r.error, r.attempts);
    NetHttp_ResultFree(&r);
    CHECK(call(NET_HTTP_API, "GET", "/tagteam/maint", NULL, 0, 0, 0, 0, 30000, &r) && r.status == 503 && r.attempts == 1 && strcmp(r.code, "maintenance") == 0,
          "the backend's own 503 is not waited for: %d %d %s", r.status, r.attempts, r.code);
    NetHttp_ResultFree(&r);
    CHECK(call(NET_HTTP_API, "POST", "/tagteam/error409", "{}", 0, 0, 0, 0, 0, &r) && r.status == 409 && strcmp(r.code, "price_changed") == 0, "409 code");
    NetHttp_ResultFree(&r);
    /* too slow: one request's time limit */
    CHECK(!call(NET_HTTP_API, "GET", "/tagteam/slow?ms=4000", NULL, 0, 0, 0, 1500, -1, &r) && r.error == NETHTTP_ERR_NO_ANSWER, "slow: err %d", r.error);
    NetHttp_ResultFree(&r);
    /* a POST that went out without an answer is not sent again; a PUT is */
    CHECK(!call(NET_HTTP_API, "POST", "/tagteam/drop?k=p", "{}", 0, 0, 0, 0, 12000, &r) && r.error == NETHTTP_ERR_NO_ANSWER && r.attempts == 1,
          "POST dropped: err %d after %d", r.error, r.attempts);
    NetHttp_ResultFree(&r);
    CHECK(!call(NET_HTTP_API, "PUT", "/tagteam/drop?k=u", "{}", 0, 0, 0, 0, 7000, &r) && r.error == NETHTTP_ERR_ASLEEP && r.attempts == 2, "PUT dropped: %d %d",
          r.error, r.attempts);
    NetHttp_ResultFree(&r);
    call(NET_HTTP_API, "GET", "/tagteam/count?k=p", NULL, 0, 0, 0, 0, 0, &r);
    CHECK(r.body != NULL && strstr(r.body, "\"count\":1") != NULL, "the POST was sent %s", r.body != NULL ? r.body : "?");
    NetHttp_ResultFree(&r);
    /* sizes: too big (with and without Content-Length), cut, redirect */
    CHECK(!call(NET_HTTP_API, "GET", "/tagteam/big?n=5000000", NULL, 0, 0, 0, 0, 0, &r) && r.error == NETHTTP_ERR_TOO_BIG && r.body == NULL, "5 MB taken");
    NetHttp_ResultFree(&r);
    CHECK(!call(NET_HTTP_API, "GET", "/tagteam/bigclose?n=300000", NULL, 0, 0, 100000, 0, 0, &r) && r.error == NETHTTP_ERR_TOO_BIG, "300 KB without length: %d",
          r.error);
    NetHttp_ResultFree(&r);
    CHECK(call(NET_HTTP_API, "GET", "/tagteam/bigclose?n=3000", NULL, 0, 0, 0, 0, 0, &r) && r.len == 3000, "3000 B without length: %u", (unsigned)r.len);
    NetHttp_ResultFree(&r);
    CHECK(!call(NET_HTTP_DOWNLOAD, "GET", "/tagteam/cut", NULL, 0, 1000, 0, 0, 0, &r) && r.error == NETHTTP_ERR_NO_ANSWER && r.attempts == 4,
          "cut download: err %d after %d", r.error, r.attempts);
    NetHttp_ResultFree(&r);
    CHECK(!call(NET_HTTP_API, "GET", "/tagteam/redirect", NULL, 0, 0, 0, 0, 0, &r) && r.error == NETHTTP_ERR_REDIRECT && r.status == 302, "redirect: %d %d",
          r.error, r.status);
    NetHttp_ResultFree(&r);
    /* addresses refused before anything is sent */
    {
        static const char *const badApi[] = {"tagteam/ok", "/tagteam/../x", "/tagteam/ok\r\nX: 1", "/tagteam/ok#x", "//evil.com/x", "/a b"};
        static const char *const badDl[] = {"https://evil.example.com/c/x", "http://evil.example.com/x", "/other/x", "file:///etc/passwd",
                                            "https://x.r2.cloudflarestorage.com.evil.com/x", "http://x.r2.cloudflarestorage.com/x",
                                            "https://127.0.0.1:1/x", "https://a..r2.cloudflarestorage.com/x"};
        size_t k;
        for (k = 0; k < sizeof(badApi) / sizeof(badApi[0]); k++) {
            CHECK(!call(NET_HTTP_API, "GET", badApi[k], NULL, 0, 0, 0, 0, 0, &r) && r.error == NETHTTP_ERR_CONFIG && r.attempts == 0, "api %s taken",
                  badApi[k]);
            NetHttp_ResultFree(&r);
        }
        for (k = 0; k < sizeof(badDl) / sizeof(badDl[0]); k++) {
            CHECK(!call(NET_HTTP_DOWNLOAD, "GET", badDl[k], NULL, 0, 0, 0, 0, 0, &r) && r.error == NETHTTP_ERR_CONFIG && r.attempts == 0, "download %s taken",
                  badDl[k]);
            NetHttp_ResultFree(&r);
        }
    }
    /* the full way of a shop file: download -> cache -> decrypt, from the backend's own blobs */
    {
        char dir[700];
        SDL_snprintf(dir, sizeof(dir), "%s/blobs", sTmp);
        SDL_snprintf(t, sizeof(t), "%s/cache3", sTmp);
        OCache_Open(t, 0);
        for (i = 0; i < sBlobCount; i++) {
            Blob *b = &sBlobs[i];
            uint8_t *c = NULL, *plain = NULL;
            size_t cl = 0;
            int rc;
            char url[2100];
            SDL_snprintf(t, sizeof(t), "%s/%s", dir, b->f.sha256Cipher);
            {
                SDL_IOStream *io = SDL_IOFromFile(t, "wb");
                SDL_WriteIO(io, b->cipher, b->f.sizeCipher);
                SDL_CloseIO(io);
            }
            CHECK(!OCache_Get(OCACHE_CIPHER, b->f.sha256Cipher, 0, &c, &cl), "%s cached before", b->name);
            CHECK(call(NET_HTTP_DOWNLOAD, "GET", b->f.url, NULL, 1 /* (auth asked: never sent for a download) */, b->f.sizeCipher, 0, 0, 0, &r) &&
                      r.status == 200 && r.len == b->f.sizeCipher, "%s download: %d %s", b->name, r.status, r.why);
            CHECK(r.body != NULL && OCache_Put(OCACHE_CIPHER, b->f.sha256Cipher, r.body, r.len), "%s cache put", b->name);
            NetHttp_ResultFree(&r);
            CHECK(OCache_Get(OCACHE_CIPHER, b->f.sha256Cipher, b->f.sizeCipher, &c, &cl), "%s cache get", b->name);
            rc = TtAsset_Open(&b->f, c, cl, &plain);
            CHECK(rc == TT_ASSET_OK && memcmp(plain, b->plain, b->f.size) == 0, "%s decrypted: %s", b->name, TtAsset_ErrorName(rc));
            TtAsset_FreePlain(plain, b->f.size);
            OCache_FreeData(c, cl);
            /* a server sending more than sizeCipher, an expired address */
            SDL_snprintf(url, sizeof(url), "/tagteam/files/c/%s?extra=1", b->f.sha256Cipher);
            CHECK(!call(NET_HTTP_DOWNLOAD, "GET", url, NULL, 0, b->f.sizeCipher, 0, 0, 0, &r) && (r.error == NETHTTP_ERR_SIZE || r.error == NETHTTP_ERR_TOO_BIG),
                  "%s extra bytes taken: %d", b->name, r.error);
            NetHttp_ResultFree(&r);
            SDL_snprintf(url, sizeof(url), "http://127.0.0.1:%d/tagteam/files/c/%s?bad=1", port, b->f.sha256Cipher);
            CHECK(call(NET_HTTP_DOWNLOAD, "GET", url, NULL, 0, b->f.sizeCipher, 0, 0, 0, &r) && r.status == 403 && strcmp(r.code, "bad_signature") == 0 &&
                      r.attempts == 1, "%s expired: %d %s", b->name, r.status, r.code);
            NetHttp_ResultFree(&r);
        }
        OCache_Close();
    }
    /* the queue: 20 calls from the game's thread, polled; a cancelled one; callbacks */
    {
        int ids[20], done = 0, k, guard = 0;
        NetHttpCall c;
        memset(&c, 0, sizeof(c));
        c.kind = NET_HTTP_API;
        c.target = "/tagteam/ok";
        for (k = 0; k < 20; k++) {
            c.priority = k % 3;
            ids[k] = NetHttp_Submit(&c, NULL, 0);
        }
        CHECK(ids[0] > 0 && ids[19] > 0, "submit");
        NetHttp_Cancel(ids[19]);
        CHECK(!NetHttp_Poll(ids[19], &r), "cancelled call still there");
        while (done < 19 && guard++ < 2000) {
            for (k = 0; k < 19; k++) {
                if (ids[k] != 0 && NetHttp_Poll(ids[k], &r) && r.state == NET_HTTP_DONE) {
                    CHECK(NetHttp_Take(ids[k], &r) && r.status == 200 && r.body != NULL, "take %d", k);
                    NetHttp_ResultFree(&r);
                    ids[k] = 0;
                    done++;
                }
            }
            SDL_Delay(10);
        }
        CHECK(done == 19, "queue: %d / 19", done);
        c.done = on_done;
        SDL_SetAtomicInt(&sDone, 0);
        for (k = 0; k < 10; k++) {
            NetHttp_Submit(&c, NULL, 0);
        }
        for (guard = 0; SDL_GetAtomicInt(&sDone) < 10 && guard < 500; guard++) {
            SDL_Delay(10);
        }
        CHECK(SDL_GetAtomicInt(&sDone) == 10, "callbacks %d", SDL_GetAtomicInt(&sDone));
        /* a slow one cancelled while running */
        c.done = NULL;
        c.target = "/tagteam/slow?ms=3000";
        k = NetHttp_Submit(&c, NULL, 0);
        SDL_Delay(300);
        NetHttp_Cancel(k);
        CHECK(!NetHttp_Poll(k, &r), "running call cancelled");
        /* 64 waiting: the 65th refused */
        c.target = "/tagteam/slow?ms=200";
        for (k = 0, done = 0; k < 70; k++) {
            done += NetHttp_Submit(&c, NULL, 0) > 0;
        }
        CHECK(done <= 64 && done >= 60, "queue limit: %d taken", done);
    }
    NetHttp_Shutdown();
    /* the log: never a token, a signature, a query */
    fflush(stderr);
#ifdef _WIN32
    if (freopen("NUL", "w", stderr) == NULL) {} /* (closes the log: Windows does not share a file open for writing) */
#else
    if (freopen("/dev/null", "w", stderr) == NULL) {}
#endif
    {
        size_t ln;
        char *log = slurp(logPath, &ln);
        CHECK(log != NULL && strstr(log, "tok-one") == NULL && strstr(log, "tok-two") == NULL && strstr(log, "sig=") == NULL &&
                  strstr(log, "extra=1") == NULL && strstr(log, "k=a") == NULL && strstr(log, "shop-net:") != NULL,
              "the log holds a secret or a query");
        free(log);
    }
}

/* ---------------------------------------------------------------- cards (G4) */
static void t_cards(const char *dir) {
    char **names = dir != NULL ? SDL_GlobDirectory(dir, "*.png", 0, NULL) : NULL;
    char why[96], hex[65];
    int i, n = 0, ids[20];
    printf("cards:\n");
    CHECK(getenv("BT3_TEST_CARDS") != NULL || PortCards_TestLoad() == -1, "without BT3_TEST_CARDS the test screen must not open");
    { /* refused: not a PNG, too large by its header, too many bytes */
        uint8_t fake[64];
        memset(fake, 0, sizeof(fake));
        CHECK(PortCard_Put("k", fake, sizeof(fake), why, sizeof(why)) < 0, "zeros taken");
        memcpy(fake, "\x89PNG\r\n\x1a\n\0\0\0\x0dIHDR\0\0\x10\0\0\0\x10\0\x08\x06\0\0\0", 29);
        CHECK(PortCard_Put("k", fake, sizeof(fake), why, sizeof(why)) < 0 && strstr(why, "1024") != NULL, "4096 x 4096 taken: %s", why);
        memcpy(fake + 16, "\0\0\0\x10\0\0\0\x10", 8);
        CHECK(PortCard_Put("k", fake, sizeof(fake), why, sizeof(why)) < 0, "broken 16 x 16 taken");
        CHECK(PortCard_Put("../x", fake, sizeof(fake), why, sizeof(why)) < 0, "bad key taken");
    }
    if (names == NULL) {
        printf("  (no folder of PNGs: the rest skipped)\n");
        return;
    }
    for (i = 0; names[i] != NULL && n < 20; i++) {
        char path[900];
        size_t len;
        void *data;
        int id, wh;
        SDL_snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
        data = SDL_LoadFile(path, &len);
        if (data == NULL) {
            continue;
        }
        UpdSha256_Hex(data, len, hex);
        id = PortCard_Put(hex, data, len, why, sizeof(why));
        wh = PortCard_Size(id);
        CHECK(id >= TBO_CARD_BASE && id < TBO_CARD_BASE + TBO_CARD_SLOTS && wh != 0 && (wh >> 16) <= 512 && (wh & 0xFFFF) <= 512, "%s: %d %s", names[i], id,
              why);
        CHECK(PortCard_Put(hex, data, len, why, sizeof(why)) == id, "same key, other place");
        {
            uint32_t v, w = 0, h = 0, *px = TboCard_Pixels((uint32_t)id, &v, &w, &h);
            uint32_t k, maxA = 0;
            for (k = 0; px != NULL && k < w * h; k++) {
                maxA = (px[k] >> 24) > maxA ? (px[k] >> 24) : maxA;
            }
            CHECK(px != NULL && w == (uint32_t)(wh >> 16) && maxA <= 0x80 && v == TboCard_Version((uint32_t)id), "%s: pixels", names[i]);
            free(px);
        }
        SDL_free(data);
        ids[n++] = id;
    }
    printf("  %d PNG(s) taken\n", n);
    if (n > 0) { /* 17 more of the same picture under other keys: the least recently used places go */
        char path[900];
        size_t len;
        void *data;
        int first;
        SDL_snprintf(path, sizeof(path), "%s/%s", dir, names[0]);
        data = SDL_LoadFile(path, &len);
        PortCard_DropAll();
        for (i = 0; i < TBO_CARD_SLOTS; i++) {
            SDL_snprintf(hex, sizeof(hex), "key%02d", i);
            ids[i] = PortCard_Put(hex, data, len, why, sizeof(why));
            SDL_Delay(20);
        }
        first = ids[0];
        SDL_Delay(20);
        CHECK(PortCard_Find("key00") == first, "find"); /* key00 used again: key01 is now the oldest */
        SDL_Delay(20);
        CHECK(PortCard_Put("newone", data, len, why, sizeof(why)) == ids[1] && PortCard_Find("key01") < 0 && PortCard_Find("key00") == first,
              "least recently used place taken");
        {
            uint32_t v0 = TboCard_Version((uint32_t)first), v, w, h, *px;
            PortCard_Drop("key00");
            px = TboCard_Pixels((uint32_t)first, &v, &w, &h);
            CHECK(px == NULL && v != v0 && PortCard_Size(first) == 0, "dropped place");
        }
        SDL_free(data);
        PortCard_DropAll();
    }
    SDL_free(names);
}

/* points the module at 127.0.0.1:port and makes sure it took it: never a real service (exits otherwise) */
static void local_backend(int port) {
    char base[64], got[300];
    SDL_snprintf(base, sizeof(base), "http://127.0.0.1:%d", port);
    SDL_setenv_unsafe("BT3_BACKEND_URL", base, 1);
#ifdef _WIN32
    _putenv_s("BT3_BACKEND_URL", base);
#else
    setenv("BT3_BACKEND_URL", base, 1);
#endif
    NetHttp_BackendOrigin(got, sizeof(got));
    if (strcmp(got, base) != 0) {
        printf("ABORT: the module's backend is \"%s\", not %s: no HTTP test is made\n", got, base);
        exit(3);
    }
}

int main(int argc, char **argv) {
    int port = argc > 3 ? atoi(argv[3]) : 0;
    if (argc < 3) {
        printf("usage: test_shop <data dir> <scratch dir> [http port] [cards dir]\n");
        return 2;
    }
    SDL_strlcpy(sData, argv[1], sizeof(sData));
    SDL_strlcpy(sTmp, argv[2], sizeof(sTmp));
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc <= 3 || strncmp(argv[3], "refused:", 8) != 0) {
        t_json();
        t_gcm();
        t_asset();
        t_cache();
    }
    if (argc > 3 && strncmp(argv[3], "refused:", 8) == 0) { /* nothing listens on that port */
        char base[64];
        NetHttpResult r;
        uint64_t t0 = SDL_GetTicks();
        port = atoi(argv[3] + 8);
        (void)base;
        local_backend(port);
        printf("connection refused (127.0.0.1:%d):\n", port);
        CHECK(!call(NET_HTTP_API, "GET", "/tagteam/ok", NULL, 0, 0, 0, 0, -1, &r) && r.error == NETHTTP_ERR_CONNECT && r.attempts == 1, "no wait: %d %d",
              r.error, r.attempts);
        NetHttp_ResultFree(&r);
        CHECK(!call(NET_HTTP_API, "POST", "/tagteam/ok", "{}", 0, 0, 0, 0, 7000, &r) && r.error == NETHTTP_ERR_ASLEEP && r.attempts >= 1, "waited: %d %d" /* (Windows takes 2 s to give up a refused connection) */,
              r.error, r.attempts);
        NetHttp_ResultFree(&r);
        CHECK(!call(NET_HTTP_DOWNLOAD, "GET", "/tagteam/files/c/x", NULL, 0, 10, 0, 0, 0, &r) && r.error == NETHTTP_ERR_CONNECT && r.attempts == 4,
              "download: %d %d", r.error, r.attempts);
        NetHttp_ResultFree(&r);
        printf("  %u ms\n", (unsigned)(SDL_GetTicks() - t0));
        port = 0;
    } else if (port > 0) {
        char base[64];
        (void)base;
        local_backend(port);
        t_http(port);
    } else {
        printf("http: skipped (no port)\n");
    }
    t_cards(argc > 4 ? argv[4] : NULL);
    {
        int i;
        for (i = 0; i < sBlobCount; i++) {
            free(sBlobs[i].plain);
            free(sBlobs[i].cipher);
            TtAsset_Wipe(&sBlobs[i].f);
        }
    }
    SDL_Quit();
    printf("%s: %d checks good, %d failed\n", sBad ? "FAILED" : "ALL GOOD", sGood, sBad);
    return sBad ? 1 : 0;
}
