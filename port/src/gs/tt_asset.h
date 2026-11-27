/* A shop file as the backend delivers it (part T2, SHOP_CLIENT_RECON.md 2.1 / 3.1; bto-back TAGTEAM_API.md section 8
 * "DeliveredFile", src/tagteam/assets/tt-asset-crypto.ts): tt_asset.c.
 *
 *   { "role": "main" | "damaged", "sha256": "<plain file>", "size": 614464, "sha256Cipher": "<stored object>",
 *     "sizeCipher": 614480, "alg": "AES-256-GCM", "iv": "<12 bytes base64>", "key": "<32 bytes base64>", "url": "..." }
 *
 * The stored object (R2 c/<sha256Cipher>, the cache's online_cache/c/<sha256Cipher>) is the AES-256-GCM ciphertext of
 * the file with the 16-byte tag at its end, no AAD: sizeCipher = size + 16. TtAsset_Open checks, in this order: the
 * object's length, its SHA-256 (sha256Cipher), the GCM tag (gs/tt_gcm.c: before any plaintext is written), the
 * plaintext's length and SHA-256 (sha256). Only then the plaintext is handed out.
 *
 * The key lives only here, in memory: TtAsset_Wipe forgets it. Never logged (only 8 hex digits of a hash are).
 * Any thread; no game state. */
#ifndef TT_ASSET_H
#define TT_ASSET_H
#include <stddef.h>
#include <stdint.h>
#include "json_lite.h"
#ifdef __cplusplus
extern "C" {
#endif

#define TT_ASSET_MAX_SIZE (16u << 20) /* no shop file comes near (a skin is at most 843 776 B) */

typedef struct {
    char role[12];         /* "main" / "damaged" */
    char sha256[65];       /* of the plain file, 64 lower-case hex digits */
    char sha256Cipher[65]; /* of the stored object */
    uint32_t size, sizeCipher;
    uint8_t key[32];       /* SECRET */
    uint8_t iv[12];
    char url[2048];        /* the presigned address as given (never logged) */
} TtAssetFile;

enum {
    TT_ASSET_OK = 0,
    TT_ASSET_BAD_FIELDS,  /* a field missing / of the wrong shape (alg not AES-256-GCM, key not 32 bytes, iv not 12...) */
    TT_ASSET_BAD_LENGTH,  /* the object is not sizeCipher long */
    TT_ASSET_BAD_CIPHER,  /* its SHA-256 is not sha256Cipher (corrupt download / cache) */
    TT_ASSET_BAD_TAG,     /* GCM refused it (wrong key / iv, or the object was changed) */
    TT_ASSET_BAD_PLAIN,   /* the plaintext's length / SHA-256 is not size / sha256 */
    TT_ASSET_NO_MEMORY
};

/* A DeliveredFile object (token `t` of a parsed answer) into f. TT_ASSET_OK or TT_ASSET_BAD_FIELDS. On failure f is
   wiped. */
int TtAsset_FromJson(const JsonDoc *d, int t, TtAssetFile *f);
/* The checks above over `cipher` (n bytes). TT_ASSET_OK: *plain = the file (size bytes, malloc'd: TtAsset_FreePlain).
   Anything else: *plain = NULL and nothing in clear is left in memory. */
int TtAsset_Open(const TtAssetFile *f, const uint8_t *cipher, size_t n, uint8_t **plain);
/* Wipes and frees a plaintext TtAsset_Open gave. */
void TtAsset_FreePlain(uint8_t *plain, size_t n);
/* Forgets the key (and everything else) of f. */
void TtAsset_Wipe(TtAssetFile *f);
/* A name for a result, for the log. */
const char *TtAsset_ErrorName(int e);

/* Strict standard base64 (with '=' padding, no line breaks) into out: the decoded length, or -1 (bad text / does not
   fit). */
int TtAsset_Base64(const char *in, size_t inLen, uint8_t *out, size_t outSize);
/* 1 when s is exactly 64 lower-case hex digits. */
int TtAsset_IsHash(const char *s);

#ifdef __cplusplus
}
#endif
#endif
