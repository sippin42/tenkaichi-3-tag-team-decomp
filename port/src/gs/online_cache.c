/* online_cache.c - part T2 of the shop client: the encrypted shop files kept on disk. See online_cache.h.
 * Files through SDL's file calls (UTF-8 paths on every system); SHA-256 = the game's own (gs/update_sign.c). */
#include "online_cache.h"
#include "update_sign.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>

typedef struct {
    char kind;       /* 'c' / 'p' */
    char hash[65];
    uint8_t present; /* the file is there (0: only a pin waiting for it) */
    int pin;
    uint32_t size;
    uint64_t used;   /* the use counter's value at its last use */
} Entry;

static SDL_SpinLock sInitLock;
static SDL_Mutex *sM;
static struct {
    int open;
    char root[700];
    uint64_t cap, bytes, counter;
    Entry *e;
    int n;
    int dirty;
    uint64_t lastWriteMs;
    OCacheStats st;
} O;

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

static int is_hash(const char *s) {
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

static int good_kind(int k) {
    return k == OCACHE_CIPHER || k == OCACHE_PICTURE;
}

static void file_path(char *out, size_t size, int kind, const char *hash) {
    SDL_snprintf(out, size, "%s/%c/%s%s", O.root, kind, hash, kind == OCACHE_PICTURE ? ".png" : "");
}

static Entry *find(int kind, const char *hash) {
    int i;
    for (i = 0; i < O.n; i++) {
        if (O.e[i].kind == kind && memcmp(O.e[i].hash, hash, 64) == 0) {
            return &O.e[i];
        }
    }
    return NULL;
}

static Entry *add(int kind, const char *hash) {
    Entry *e;
    if (O.n >= OCACHE_ENTRIES_MAX) {
        return NULL;
    }
    e = &O.e[O.n++];
    memset(e, 0, sizeof(*e));
    e->kind = (char)kind;
    memcpy(e->hash, hash, 64);
    e->hash[64] = '\0';
    return e;
}

static void drop(Entry *e) {
    int i = (int)(e - O.e);
    if (e->present) {
        O.bytes -= e->size;
    }
    O.e[i] = O.e[O.n - 1];
    O.n--;
}

/* the file and its entry gone (an entry still pinned stays, as a pin waiting for the file) */
static void delete_file(Entry *e) {
    char path[800];
    file_path(path, sizeof(path), e->kind, e->hash);
    SDL_RemovePath(path);
    if (e->pin > 0) {
        if (e->present) {
            O.bytes -= e->size;
        }
        e->present = 0;
        e->size = 0;
    } else {
        drop(e);
    }
    O.dirty = 1;
}

static int move_over(const char *from, const char *to) {
    if (SDL_RenamePath(from, to)) {
        return 1;
    }
    SDL_RemovePath(to); /* (a system whose rename does not replace) */
    return SDL_RenamePath(from, to);
}

/* the whole of `data` into `path`, through a temporary file */
static int write_atomic(const char *path, const void *data, size_t len) {
    char tmp[820];
    SDL_IOStream *io;
    int ok;
    SDL_snprintf(tmp, sizeof(tmp), "%s.%" SDL_PRIx64 ".tmp", path, (Uint64)(SDL_GetTicksNS() & 0xFFFFFFFFFFull));
    io = SDL_IOFromFile(tmp, "wb");
    if (io == NULL) {
        return 0;
    }
    ok = len == 0 || SDL_WriteIO(io, data, len) == len;
    ok = SDL_CloseIO(io) && ok;
    if (!ok || !move_over(tmp, path)) {
        SDL_RemovePath(tmp);
        return 0;
    }
    return 1;
}

static void index_write(void) {
    char path[800], *text, *p;
    size_t cap = (size_t)O.n * 100 + 64;
    int i;
    if ((text = (char *)malloc(cap)) == NULL) {
        return;
    }
    p = text;
    p += SDL_snprintf(p, cap, "bt3-online-cache 1 %" SDL_PRIu64 "\n", (Uint64)O.counter);
    for (i = 0; i < O.n; i++) {
        if (O.e[i].present) {
            p += SDL_snprintf(p, cap - (size_t)(p - text), "%c %s %u %" SDL_PRIu64 "\n", O.e[i].kind, O.e[i].hash, (unsigned)O.e[i].size,
                              (Uint64)O.e[i].used);
        }
    }
    SDL_snprintf(path, sizeof(path), "%s/index.txt", O.root);
    if (write_atomic(path, text, (size_t)(p - text))) {
        O.dirty = 0;
        O.lastWriteMs = SDL_GetTicks();
    }
    free(text);
}

/* the least recently used unpinned files go until the total fits (keep = one not to delete: the one just put) */
static void trim(const Entry *keep) {
    while (O.bytes > O.cap) {
        Entry *old = NULL;
        int i;
        for (i = 0; i < O.n; i++) {
            Entry *e = &O.e[i];
            if (e->present && e->pin <= 0 && e != keep && (old == NULL || e->used < old->used)) {
                old = e;
            }
        }
        if (old == NULL) {
            break; /* (everything left is pinned: over the cap until they are let go) */
        }
        O.st.evicted++;
        delete_file(old);
    }
}

/* ---- opening: the index read back, then checked against the folder ---- */

typedef struct {
    char kind;
    char **junk;
    int nJunk, capJunk;
    int seen;
} Walk;

static void junk_add(Walk *w, const char *dir, const char *name) {
    size_t n = strlen(dir) + strlen(name) + 2;
    char *s;
    if (w->nJunk == w->capJunk) {
        int cap = w->capJunk ? w->capJunk * 2 : 32;
        char **j = (char **)realloc(w->junk, sizeof(char *) * (size_t)cap);
        if (j == NULL) {
            return;
        }
        w->junk = j;
        w->capJunk = cap;
    }
    if ((s = (char *)malloc(n)) != NULL) {
        SDL_snprintf(s, n, "%s%s", dir, name);
        w->junk[w->nJunk++] = s;
    }
}

static SDL_EnumerationResult SDLCALL walk_cb(void *u, const char *dir, const char *name) {
    Walk *w = (Walk *)u;
    char hash[65];
    size_t len = strlen(name);
    size_t want = w->kind == OCACHE_PICTURE ? 68 : 64;
    SDL_PathInfo info;
    char path[800];
    Entry *e;
    SDL_snprintf(path, sizeof(path), "%s%s", dir, name);
    if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE) {
        return SDL_ENUM_CONTINUE; /* (a folder someone made in there: left alone) */
    }
    if (len != want || (w->kind == OCACHE_PICTURE && strcmp(name + 64, ".png") != 0)) {
        junk_add(w, dir, name); /* a temporary file of an interrupted write, or anything else */
        return SDL_ENUM_CONTINUE;
    }
    memcpy(hash, name, 64);
    hash[64] = '\0';
    if (!is_hash(hash) || info.size <= 0 || (uint64_t)info.size > OCACHE_FILE_MAX) {
        junk_add(w, dir, name);
        return SDL_ENUM_CONTINUE;
    }
    e = find(w->kind, hash);
    if (e != NULL && e->present && e->size != (uint32_t)info.size) {
        junk_add(w, dir, name); /* (not what was written: cut short or changed) */
        O.bytes -= e->size;
        e->present = 2; /* (dropped below) */
        return SDL_ENUM_CONTINUE;
    }
    if (e == NULL && (e = add(w->kind, hash)) != NULL) { /* a file the index lost: the oldest */
        e->size = (uint32_t)info.size;
        e->used = 0;
        O.bytes += e->size;
        O.dirty = 1;
    }
    if (e != NULL) {
        e->present = 3; /* seen */
    }
    w->seen++;
    return SDL_ENUM_CONTINUE;
}

static void index_read(void) {
    char path[800];
    size_t len = 0;
    char *text, *line, *save = NULL;
    SDL_snprintf(path, sizeof(path), "%s/index.txt", O.root);
    text = (char *)SDL_LoadFile(path, &len);
    if (text == NULL) {
        return;
    }
    line = SDL_strtok_r(text, "\n", &save);
    if (line == NULL || strncmp(line, "bt3-online-cache 1 ", 19) != 0) {
        SDL_free(text);
        return; /* (an unknown index: the folder alone decides) */
    }
    O.counter = SDL_strtoull(line + 19, NULL, 10);
    while ((line = SDL_strtok_r(NULL, "\n", &save)) != NULL) {
        char kind, hash[65];
        unsigned size;
        Uint64 used = 0;
        const char *last = SDL_strrchr(line, ' ');
        Entry *e;
        if (last != NULL) {
            used = SDL_strtoull(last + 1, NULL, 10);
        }
        if (SDL_sscanf(line, "%c %64s %u ", &kind, hash, &size) != 3 || last == NULL || !good_kind(kind) || !is_hash(hash) || size == 0 ||
            size > OCACHE_FILE_MAX || find(kind, hash) != NULL || (e = add(kind, hash)) == NULL) {
            O.dirty = 1;
            continue;
        }
        e->present = 1;
        e->size = size;
        e->used = used;
        O.bytes += size;
        if (used > O.counter) {
            O.counter = used;
        }
    }
    SDL_free(text);
}

static void close_locked(void) {
    if (O.open) {
        if (O.dirty) {
            index_write();
        }
        free(O.e);
    }
    memset(&O, 0, sizeof(O));
}

static int open_locked(const char *root, uint64_t capBytes) {
    char dir[800];
    int i, k;
    close_locked();
    if (root != NULL && root[0] != '\0') {
        SDL_strlcpy(O.root, root, sizeof(O.root));
    } else {
        const char *s = getenv("BT3_SAVES");
        SDL_snprintf(O.root, sizeof(O.root), "%s/online_cache", s != NULL && s[0] != '\0' ? s : "saves");
    }
    O.cap = capBytes != 0 ? capBytes : OCACHE_CAP_DEFAULT;
    O.e = (Entry *)calloc(OCACHE_ENTRIES_MAX, sizeof(Entry));
    if (O.e == NULL) {
        return 0;
    }
    SDL_CreateDirectory(O.root); /* (makes the parents too) */
    for (k = 0; k < 2; k++) {
        SDL_snprintf(dir, sizeof(dir), "%s/%c", O.root, k == 0 ? OCACHE_CIPHER : OCACHE_PICTURE);
        SDL_CreateDirectory(dir);
    }
    {
        SDL_PathInfo info;
        SDL_snprintf(dir, sizeof(dir), "%s/%c", O.root, OCACHE_CIPHER);
        if (!SDL_GetPathInfo(dir, &info) || info.type != SDL_PATHTYPE_DIRECTORY) {
            fprintf(stderr, "bt3: online cache: cannot make %s: the shop's files are not kept between runs\n", O.root);
            free(O.e);
            memset(&O, 0, sizeof(O));
            return 0;
        }
    }
    O.open = 1;
    index_read();
    for (k = 0; k < 2; k++) {
        Walk w;
        memset(&w, 0, sizeof(w));
        w.kind = k == 0 ? OCACHE_CIPHER : OCACHE_PICTURE;
        SDL_snprintf(dir, sizeof(dir), "%s/%c", O.root, w.kind);
        SDL_EnumerateDirectory(dir, walk_cb, &w);
        for (i = 0; i < w.nJunk; i++) {
            SDL_RemovePath(w.junk[i]);
            free(w.junk[i]);
            O.dirty = 1;
        }
        free(w.junk);
    }
    for (i = O.n - 1; i >= 0; i--) { /* in the index but not (rightly) in the folder: forgotten */
        if (O.e[i].present == 3) {
            O.e[i].present = 1;
        } else {
            if (O.e[i].present == 1) {
                O.bytes -= O.e[i].size;
            }
            O.e[i].present = 0;
            drop(&O.e[i]);
            O.dirty = 1;
        }
    }
    trim(NULL);
    if (O.dirty) {
        index_write();
    }
    return 1;
}

static int ensure_open(void) {
    return O.open || open_locked(NULL, 0);
}

int OCache_Open(const char *root, uint64_t capBytes) {
    int ok;
    lk();
    ok = open_locked(root, capBytes);
    ulk();
    return ok;
}

void OCache_Close(void) {
    lk();
    close_locked();
    ulk();
}

static int sha_is(const void *data, size_t len, const char *hash) {
    char hex[65];
    UpdSha256_Hex(data, len, hex);
    return memcmp(hex, hash, 64) == 0;
}

int OCache_Get(int kind, const char *hash, size_t maxLen, uint8_t **data, size_t *len) {
    char path[800];
    Entry *e;
    SDL_IOStream *io;
    uint8_t *buf = NULL;
    Sint64 size;
    int ok = 0;
    *data = NULL;
    *len = 0;
    if (!good_kind(kind) || !is_hash(hash)) {
        return 0;
    }
    if (maxLen == 0 || maxLen > OCACHE_FILE_MAX) {
        maxLen = OCACHE_FILE_MAX;
    }
    lk();
    if (!ensure_open() || (e = find(kind, hash)) == NULL || !e->present) {
        O.st.misses++;
        ulk();
        return 0;
    }
    file_path(path, sizeof(path), kind, hash);
    io = SDL_IOFromFile(path, "rb");
    size = io != NULL ? SDL_GetIOSize(io) : -1;
    if (io != NULL && size == (Sint64)e->size && (size_t)size <= maxLen && (buf = (uint8_t *)malloc((size_t)size)) != NULL) {
        ok = SDL_ReadIO(io, buf, (size_t)size) == (size_t)size && sha_is(buf, (size_t)size, hash);
    }
    if (io != NULL) {
        SDL_CloseIO(io);
    }
    if (!ok) {
        free(buf);
        if (size >= 0 && (size_t)size > maxLen && size == (Sint64)e->size) {
            O.st.misses++; /* (only larger than this caller takes: the file is fine) */
        } else {
            fprintf(stderr, "bt3: online cache: %c/%.8s is damaged (or gone): deleted, it will be downloaded again\n", kind, hash);
            O.st.rejected++;
            delete_file(e);
            if (O.dirty) {
                index_write();
            }
        }
        ulk();
        return 0;
    }
    e->used = ++O.counter;
    O.dirty = 1;
    O.st.hits++;
    if (SDL_GetTicks() - O.lastWriteMs > 10000) {
        index_write();
    }
    ulk();
    *data = buf;
    *len = (size_t)size;
    return 1;
}

int OCache_Put(int kind, const char *hash, const void *data, size_t len) {
    char path[800];
    Entry *e;
    int ok;
    if (!good_kind(kind) || !is_hash(hash) || data == NULL || len == 0 || len > OCACHE_FILE_MAX || !sha_is(data, len, hash)) {
        return 0; /* (a file is kept only under its own hash) */
    }
    lk();
    if (!ensure_open() || (uint64_t)len > O.cap) {
        ulk();
        return 0;
    }
    e = find(kind, hash);
    if (e != NULL && e->present) {
        e->used = ++O.counter;
        O.dirty = 1;
        ulk();
        return 1;
    }
    if (e == NULL && (e = add(kind, hash)) == NULL) {
        ulk();
        return 0; /* (8192 files: the table is full) */
    }
    file_path(path, sizeof(path), kind, hash);
    ok = write_atomic(path, data, len);
    if (!ok) {
        fprintf(stderr, "bt3: online cache: cannot write %c/%.8s (disk full?): it stays in memory this run only\n", kind, hash);
        if (e->pin <= 0) {
            drop(e);
        }
        ulk();
        return 0;
    }
    e->present = 1;
    e->size = (uint32_t)len;
    e->used = ++O.counter;
    O.bytes += len;
    O.st.written++;
    trim(e);
    index_write();
    ulk();
    return 1;
}

int OCache_Has(int kind, const char *hash) {
    Entry *e;
    int has;
    if (!good_kind(kind) || !is_hash(hash)) {
        return 0;
    }
    lk();
    has = ensure_open() && (e = find(kind, hash)) != NULL && e->present;
    ulk();
    return has;
}

void OCache_Remove(int kind, const char *hash) {
    Entry *e;
    if (!good_kind(kind) || !is_hash(hash)) {
        return;
    }
    lk();
    if (ensure_open() && (e = find(kind, hash)) != NULL && e->present) {
        delete_file(e);
        index_write();
    }
    ulk();
}

void OCache_Pin(int kind, const char *hash, int delta) {
    Entry *e;
    if (!good_kind(kind) || !is_hash(hash)) {
        return;
    }
    lk();
    if (ensure_open()) {
        e = find(kind, hash);
        if (e == NULL && delta > 0) {
            e = add(kind, hash);
        }
        if (e != NULL) {
            e->pin += delta;
            if (e->pin < 0) {
                e->pin = 0;
            }
            if (e->pin == 0 && !e->present) {
                drop(e);
            } else if (e->pin == 0) {
                trim(NULL);
            }
        }
    }
    ulk();
}

void OCache_Stats(OCacheStats *out) {
    int i;
    lk();
    ensure_open();
    *out = O.st;
    out->files = 0;
    out->pinned = 0;
    for (i = 0; i < O.n; i++) {
        out->files += O.e[i].present != 0;
        out->pinned += O.e[i].pin > 0;
    }
    out->bytes = O.bytes;
    out->cap = O.cap;
    ulk();
}

void OCache_FreeData(uint8_t *data, size_t len) {
    if (data != NULL) {
        memset(data, 0, len);
        free(data);
    }
}
