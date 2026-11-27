/* AES-256-GCM for the shop's files (part T2 of the shop client, SHOP_CLIENT_RECON.md section 2): tt_gcm.c.
 *
 * The backend (bto-back src/tagteam/assets/tt-asset-crypto.ts) encrypts every file with its own random 32-byte key and
 * 12-byte iv, AES-256-GCM, no AAD; the stored object is the ciphertext followed by the 16-byte tag. This is our own
 * plain C implementation (FIPS-197 AES-256, NIST SP 800-38D GCM with a 96-bit iv), the only way the game decrypts, on
 * every system: no library. It only DECRYPTS what the backend sealed; TtGcm_Seal exists for the tests alone (compiled
 * only with TT_GCM_SEAL defined: port/tests/shop).
 *
 * Rules: the tag is checked BEFORE a single plaintext byte is written (two passes over the input), the comparison
 * does not stop at the first difference, the expanded key and the hash key are wiped before returning. AES itself is
 * table-driven (not constant time): accepted in the recon (the only one who could time it is the player, who holds
 * the key already). Thread-safe: no state outside the call (the tables are constant). No game state. */
#ifndef TT_GCM_H
#define TT_GCM_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define TT_GCM_KEY 32
#define TT_GCM_IV 12
#define TT_GCM_TAG 16

/* Verifies the tag at the end of `in` (inLen = ciphertext + 16) over `aad` and the ciphertext, and only when it is
   right decrypts the inLen - 16 bytes into `out` (may be `in` itself). 1 = good; 0 = wrong tag, too short (out is
   left untouched). */
int TtGcm_Open(const uint8_t key[TT_GCM_KEY], const uint8_t iv[TT_GCM_IV], const uint8_t *aad, size_t aadLen,
               const uint8_t *in, size_t inLen, uint8_t *out);

#ifdef TT_GCM_SEAL
/* Tests only: out = ciphertext || tag (inLen + 16 bytes). */
void TtGcm_Seal(const uint8_t key[TT_GCM_KEY], const uint8_t iv[TT_GCM_IV], const uint8_t *aad, size_t aadLen,
                const uint8_t *in, size_t inLen, uint8_t *out);
#endif

/* Overwrites memory with zeros in a way the compiler keeps. */
void TtGcm_Wipe(void *p, size_t n);

#ifdef __cplusplus
}
#endif
#endif
