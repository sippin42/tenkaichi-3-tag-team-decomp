/* tt_asset.c - a shop file delivered by the backend, checked and decrypted in memory (part T2). See tt_asset.h.
 * SHA-256: the game's own (gs/update_sign.c UpdSha256_*, used as it is). AES-256-GCM: gs/tt_gcm.c. */
#include "tt_asset.h"
#include "tt_gcm.h"
#include "update_sign.h"
#include <stdlib.h>
#include <string.h>

int TtAsset_IsHash(const char *s) {
    int i;
    if (s == NULL) {
        return 0;
    }
    for (i = 0; i < 64; i++) {
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) {
            return 0;
        }
    }
    return s[64] == '\0';
}

static int b64v(char c) {
    return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
}

int TtAsset_Base64(const char *in, size_t inLen, uint8_t *out, size_t outSize) {
    size_t i, o = 0;
    if (in == NULL || inLen % 4 != 0) {
        return -1;
    }
    for (i = 0; i < inLen; i += 4) {
        int a = b64v(in[i]), b = b64v(in[i + 1]), c, d, last = i + 4 == inLen;
        int pad2 = last && in[i + 2] == '=' && in[i + 3] == '=', pad1 = last && !pad2 && in[i + 3] == '=';
        uint32_t v;
        c = pad2 ? 0 : b64v(in[i + 2]);
        d = pad2 || pad1 ? 0 : b64v(in[i + 3]);
        if (a < 0 || b < 0 || c < 0 || d < 0) {
            return -1;
        }
        v = (uint32_t)a << 18 | (uint32_t)b << 12 | (uint32_t)c << 6 | (uint32_t)d;
        if (pad2 && (b & 15) != 0) {
            return -1; /* (bits after the last byte must be zero: one text per value) */
        }
        if (pad1 && (c & 3) != 0) {
            return -1;
        }
        if (o + (size_t)(pad2 ? 1 : pad1 ? 2 : 3) > outSize) {
            return -1;
        }
        out[o++] = (uint8_t)(v >> 16);
        if (!pad2) {
            out[o++] = (uint8_t)(v >> 8);
        }
        if (!pad2 && !pad1) {
            out[o++] = (uint8_t)v;
        }
    }
    return (int)o;
}

void TtAsset_Wipe(TtAssetFile *f) {
    if (f != NULL) {
        TtGcm_Wipe(f, sizeof(*f));
    }
}

/* a JSON string of at most size - 1 bytes (as base64: no escapes) */
static int field_b64(const JsonDoc *d, int t, uint8_t *out, size_t want) {
    char text[64];
    int n;
    if (!Json_String(d, t, text, sizeof(text))) {
        return 0;
    }
    n = TtAsset_Base64(text, strlen(text), out, want);
    TtGcm_Wipe(text, sizeof(text));
    return n == (int)want;
}

int TtAsset_FromJson(const JsonDoc *d, int t, TtAssetFile *f) {
    int64_t size, sizeCipher;
    memset(f, 0, sizeof(*f));
    if (Json_Type(d, t) != JSON_OBJECT || !Json_StrEq(d, Json_Get(d, t, "alg"), "AES-256-GCM") ||
        !Json_String(d, Json_Get(d, t, "sha256"), f->sha256, sizeof(f->sha256)) || !TtAsset_IsHash(f->sha256) ||
        !Json_String(d, Json_Get(d, t, "sha256Cipher"), f->sha256Cipher, sizeof(f->sha256Cipher)) || !TtAsset_IsHash(f->sha256Cipher) ||
        !Json_Int(d, Json_Get(d, t, "size"), &size) || !Json_Int(d, Json_Get(d, t, "sizeCipher"), &sizeCipher) || size < 0 ||
        size > (int64_t)TT_ASSET_MAX_SIZE || sizeCipher != size + TT_GCM_TAG || !field_b64(d, Json_Get(d, t, "key"), f->key, sizeof(f->key)) ||
        !field_b64(d, Json_Get(d, t, "iv"), f->iv, sizeof(f->iv))) {
        TtAsset_Wipe(f);
        return TT_ASSET_BAD_FIELDS;
    }
    f->size = (uint32_t)size;
    f->sizeCipher = (uint32_t)sizeCipher;
    if (!Json_String(d, Json_Get(d, t, "role"), f->role, sizeof(f->role))) {
        strcpy(f->role, "main");
    }
    Json_String(d, Json_Get(d, t, "url"), f->url, sizeof(f->url)); /* (may be absent: a cached object needs none) */
    return TT_ASSET_OK;
}

void TtAsset_FreePlain(uint8_t *plain, size_t n) {
    if (plain != NULL) {
        TtGcm_Wipe(plain, n);
        free(plain);
    }
}

int TtAsset_Open(const TtAssetFile *f, const uint8_t *cipher, size_t n, uint8_t **plain) {
    char hex[65];
    uint8_t *out;
    *plain = NULL;
    if (f == NULL || cipher == NULL || f->sizeCipher != f->size + TT_GCM_TAG || f->size > TT_ASSET_MAX_SIZE) {
        return TT_ASSET_BAD_FIELDS;
    }
    if (n != f->sizeCipher) {
        return TT_ASSET_BAD_LENGTH;
    }
    UpdSha256_Hex(cipher, n, hex);
    if (memcmp(hex, f->sha256Cipher, 64) != 0) {
        return TT_ASSET_BAD_CIPHER;
    }
    if ((out = (uint8_t *)malloc(f->size > 0 ? f->size : 1)) == NULL) {
        return TT_ASSET_NO_MEMORY;
    }
    if (!TtGcm_Open(f->key, f->iv, NULL, 0, cipher, n, out)) {
        free(out); /* (nothing was written into it) */
        return TT_ASSET_BAD_TAG;
    }
    UpdSha256_Hex(out, f->size, hex);
    if (memcmp(hex, f->sha256, 64) != 0) {
        TtAsset_FreePlain(out, f->size);
        return TT_ASSET_BAD_PLAIN;
    }
    *plain = out;
    return TT_ASSET_OK;
}

const char *TtAsset_ErrorName(int e) {
    static const char *const n[] = {"ok", "bad_fields", "bad_length", "bad_cipher_sha256", "bad_tag", "bad_plain_sha256", "no_memory"};
    return e >= 0 && e < (int)(sizeof(n) / sizeof(n[0])) ? n[e] : "?";
}
