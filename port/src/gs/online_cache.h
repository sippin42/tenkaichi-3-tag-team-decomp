/* The shop's files kept on disk between runs (part T2, SHOP_CLIENT_RECON.md 3.4; owner's decision: saves/online_cache,
 * at most 128 MB, ONLY the encrypted objects exactly as R2 holds them): online_cache.c.
 *
 *   <BT3_SAVES or saves>/online_cache/c/<sha256Cipher>   a stored object as it came (ciphertext + tag; no key, no header)
 *   <BT3_SAVES or saves>/online_cache/p/<sha256>.png     a card picture of the shop (public, not encrypted)
 *   <BT3_SAVES or saves>/online_cache/index.txt          one line a file: kind, hash, size, last use (a counter)
 * A file is named by the SHA-256 of its own bytes, so it never changes; reading one checks that SHA-256 again (a file
 * cut short, changed by hand or damaged is deleted and the read fails: the caller downloads it again). Keys never come
 * here: the API takes no key, and a file is accepted only when its bytes hash to its name (callers give the CIPHER).
 * Writes go to a temporary file first and are moved over (a crash leaves no half file under a real name; leftovers are
 * deleted at the next open). Past the cap the least recently used files go first, never a pinned one (what the coming
 * fight or the open menu needs). Names are only ever 64 lower-case hex digits: no path from outside gets in.
 * Any thread (one lock, held during each operation: a file is at most a few hundred KB). No game state. */
#ifndef ONLINE_CACHE_H
#define ONLINE_CACHE_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define OCACHE_CAP_DEFAULT ((uint64_t)128 << 20)
#define OCACHE_FILE_MAX ((size_t)16 << 20) /* the largest file it keeps */
#define OCACHE_ENTRIES_MAX 8192

enum { OCACHE_CIPHER = 'c', OCACHE_PICTURE = 'p' };

typedef struct {
    int files;
    uint64_t bytes, cap;
    int pinned;
    unsigned hits, misses, rejected, evicted, written; /* since the open */
} OCacheStats;

/* Opens (creates) the folder: `root` NULL = <BT3_SAVES or saves>/online_cache; capBytes 0 = 128 MB. Reconciles the
   index with the folder (unknown / temporary files deleted, missing ones forgotten) and trims to the cap. 1 = usable.
   Called again: closes the one open first. The other calls open the default by themselves when nothing is open. */
int OCache_Open(const char *root, uint64_t capBytes);
/* Writes the index and forgets everything in memory (the files stay). */
void OCache_Close(void);

/* The file `hash` of `kind` (OCACHE_CIPHER / OCACHE_PICTURE): *data = its bytes (malloc'd: OCache_FreeData), checked
   against its name. `maxLen`: refuse a file longer than that (0 = OCACHE_FILE_MAX). 0 = not there (or it was bad and
   is now deleted). */
int OCache_Get(int kind, const char *hash, size_t maxLen, uint8_t **data, size_t *len);
/* Keeps `len` bytes as file `hash` of `kind`, only when they hash to `hash`. 1 = kept (or there already). 0 = refused
   (wrong hash / name, larger than the cap) or the disk failed (the caller just goes on without the cache). */
int OCache_Put(int kind, const char *hash, const void *data, size_t len);
/* 1 when the file is known (not read, not checked). */
int OCache_Has(int kind, const char *hash);
/* Deletes the file (a cached object whose key / tag turned out wrong). */
void OCache_Remove(int kind, const char *hash);
/* Pins (+1) or unpins (-1) a file against eviction: the coming fight / the menu use it. A name not there yet is pinned
   for when it arrives. */
void OCache_Pin(int kind, const char *hash, int delta);
void OCache_Stats(OCacheStats *out);
void OCache_FreeData(uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif
#endif
