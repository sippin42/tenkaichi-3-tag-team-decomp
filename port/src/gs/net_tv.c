/* (part tv15) The TV of replays, the program's side: see net_tv.h. Host memory and the backend only; nothing here is the
   game's state. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <SDL3/SDL.h>
#include "json_lite.h"
#include "net_http.h"
#include "net_cosm.h"
#include "update_sign.h"
#include "net_tv.h"
#include "../port_release.h"
#include "../../third_party/miniz/miniz.h"

extern void Port_TvCompat(char *version, size_t vsize, char *build, size_t bsize); /* gs/net_relay4.c */
extern int Port_DataFingerprint(unsigned long long *fp);                       /* gs/plat_fprint.c */
extern void Port_DataFingerprintNeed(void);                                    /* gs/plat_fprint.c */
/* the gameplay fingerprint, once known (it is computed on a thread of its own the first time it is needed) */
static int tv_fp(unsigned long long *fp) {
    Port_DataFingerprintNeed();
    return Port_DataFingerprint(fp) == 1;
}

enum { TV_PAD = 18, TV_BLANK = 4 * TV_PAD, TV_FIGHTS = 8, TV_REC_MAX = 24 << 20, TV_HEAD_MAX = 8192 };
#define TV_MAGIC "BT3TV1\0\0"

typedef struct {
    int n, serial, state; /* state: 0 none, 1 hashed, 2 uploading, 3 uploaded (or given up) */
    unsigned frames, start, open; /* (tv15b) open: the blank its opening began (0 = not known) */
    char hash[65], mid[72];
} TvFight;

typedef struct {
    uint8_t *buf;
    size_t len, cap;
    uint32_t blanks;
    int gen, over;
    unsigned long long fp;
    uint32_t seed;
    int looks[4][4], looksSet;
    TvFight f[TV_FIGHTS];
    int nf;
    uint64_t endedMs; /* 0 = the session runs */
    int polls;        /* GET /me/tv/uploads asked after the session */
} TvRec;

static SDL_Mutex *sM;
static TvRec sCur, sPrev;
static int sGen;
static struct { int serial; unsigned blank; } sLive[16], sClose[16], sOpen[16];
static int sUploads; /* uploads begun in this run (a cap) */
static volatile uint32_t sFlushAt; /* the newest fight close noted (NetTv_RecFlushAt) */

static void tv_lock(void) {
    if (sM == NULL) {
        sM = SDL_CreateMutex();
    }
    SDL_LockMutex(sM);
}
static void tv_unlock(void) {
    SDL_UnlockMutex(sM);
}
static uint64_t tv_ms(void) {
    uint64_t t = SDL_GetTicks();
    return t == 0 ? 1 : t;
}

static void rec_free(TvRec *r) {
    free(r->buf);
    memset(r, 0, sizeof(*r));
}

/* ------------------------------------------------------------------ recording */

void NetTv_RecBegin(void) {
    int k, keep = 0;
    tv_lock();
    for (k = 0; k < sCur.nf; k++) {
        keep |= sCur.f[k].state == 1 && sCur.f[k].mid[0] != '\0'; /* (a fight that may still be asked for: kept a while) */
    }
    if (keep) {
        rec_free(&sPrev);
        sPrev = sCur;
        if (sPrev.endedMs == 0) {
            sPrev.endedMs = tv_ms();
        }
        memset(&sCur, 0, sizeof(sCur));
    } else {
        rec_free(&sCur);
    }
    sCur.gen = ++sGen;
    for (k = 0; k < 16; k++) {
        sLive[k].serial = sClose[k].serial = sOpen[k].serial = 0;
    }
    sFlushAt = 0;
    tv_unlock();
}

int NetTv_RecGen(void) {
    return sCur.gen;
}

void NetTv_RecEnd(void) {
    tv_lock();
    if (sCur.gen != 0 && sCur.endedMs == 0) {
        sCur.endedMs = tv_ms();
        sCur.polls = 0;
    }
    tv_unlock();
}

void NetTv_RecFp(unsigned long long fp) {
    sCur.fp = fp;
}

void NetTv_RecAppend(uint32_t first, int count, const uint8_t *data, int len, const uint8_t *c, int clen) {
    uint8_t h[13];
    size_t need;
    if (count < 1 || count > 240 || len < 1 || len > 6000 || clen < 0 || clen > 200) {
        return;
    }
    tv_lock();
    if (sCur.over || first != sCur.blanks) {
        if (!sCur.over) {
            fprintf(stderr, "bt3: tv: the recording has a hole (blank %u, has %u): this session is not recorded further\n", (unsigned)first, (unsigned)sCur.blanks);
        }
        sCur.over = 1;
        tv_unlock();
        return;
    }
    need = sCur.len + sizeof(h) + (size_t)len + (size_t)clen;
    if (need > TV_REC_MAX) {
        sCur.over = 1;
        fprintf(stderr, "bt3: tv: the session's recording reached %u MB: not recorded further\n", (unsigned)(TV_REC_MAX >> 20));
        tv_unlock();
        return;
    }
    if (need > sCur.cap) {
        size_t nc = sCur.cap ? sCur.cap : 256 * 1024;
        uint8_t *m;
        while (nc < need) {
            nc *= 2;
        }
        m = (uint8_t *)realloc(sCur.buf, nc);
        if (m == NULL) {
            sCur.over = 1;
            tv_unlock();
            return;
        }
        sCur.buf = m;
        sCur.cap = nc;
    }
    h[0] = (uint8_t)first;
    h[1] = (uint8_t)(first >> 8);
    h[2] = (uint8_t)(first >> 16);
    h[3] = (uint8_t)(first >> 24);
    h[4] = (uint8_t)count;
    h[5] = (uint8_t)(count >> 8);
    h[6] = (uint8_t)len;
    h[7] = (uint8_t)(len >> 8);
    h[8] = (uint8_t)clen;
    memcpy(sCur.buf + sCur.len, h, 9);
    sCur.len += 9;
    memcpy(sCur.buf + sCur.len, data, (size_t)len);
    sCur.len += (size_t)len;
    if (clen > 0) {
        memcpy(sCur.buf + sCur.len, c, (size_t)clen);
        sCur.len += (size_t)clen;
    }
    sCur.blanks += (uint32_t)count;
    tv_unlock();
}

static void note_at(void *arr, int serial, unsigned blank) {
    struct { int serial; unsigned blank; } *a = arr;
    int k, free_ = -1;
    if (serial == 0) {
        return;
    }
    for (k = 0; k < 16; k++) {
        if (a[k].serial == serial) {
            a[k].blank = blank;
            return;
        }
        if (a[k].serial == 0 && free_ < 0) {
            free_ = k;
        }
    }
    if (free_ < 0) {
        memmove(a, a + 1, 15 * sizeof(a[0]));
        free_ = 15;
    }
    a[free_].serial = serial;
    a[free_].blank = blank;
}
static int note_of(void *arr, int serial, unsigned *blank) {
    struct { int serial; unsigned blank; } *a = arr;
    int k;
    for (k = 0; k < 16; k++) {
        if (a[k].serial == serial && serial != 0) {
            *blank = a[k].blank;
            return 1;
        }
    }
    return 0;
}
void NetTv_NoteLive(int serial, unsigned blank) {
    note_at(sLive, serial, blank);
}
void NetTv_NoteOpen(int serial, unsigned blank) {
    note_at(sOpen, serial, blank);
}
void NetTv_NoteClose(int serial, unsigned blank) {
    note_at(sClose, serial, blank);
    sFlushAt = blank; /* (the recorder closes its record there: the fight's blanks are all in records when its result goes) */
}
uint32_t NetTv_RecFlushAt(void) {
    return sFlushAt;
}

/* ------------------------------------------------------------------ the decoder (the backend's own is the same rules) */

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static unsigned rd16(const uint8_t *p) {
    return (unsigned)p[0] | (unsigned)p[1] << 8;
}

int NetTv_Decode(const uint8_t *rec, size_t len, uint8_t **padsOut, unsigned *blanksOut, uint32_t **noteTick, uint64_t **noteVal,
                 unsigned *notesOut, uint8_t *conf, int *confLen) {
    size_t at = 0;
    unsigned have = 0, cap = 0, notes = 0, ncap = 0;
    uint8_t *pads = NULL, prev[4][TV_PAD];
    uint32_t *nt = NULL;
    uint64_t *nv = NULL;
    memset(prev, 0, sizeof(prev));
    if (confLen != NULL) {
        *confLen = 0;
    }
    while (at < len) {
        uint32_t b;
        unsigned n, dl, cl, got = 0;
        size_t p, end;
        if (len - at < 9) {
            goto bad;
        }
        b = rd32(rec + at);
        n = rd16(rec + at + 4);
        dl = rd16(rec + at + 6);
        cl = rec[at + 8];
        at += 9;
        if (b != have || n < 1 || n > 240 || dl < 1 || dl > 6000 || cl > 200 || len - at < (size_t)dl + cl) {
            goto bad;
        }
        if (have + n > cap) {
            unsigned nc = cap ? cap : 65536;
            uint8_t *m;
            while (nc < have + n) {
                nc *= 2;
            }
            m = (uint8_t *)realloc(pads, (size_t)nc * TV_BLANK);
            if (m == NULL) {
                goto bad;
            }
            pads = m;
            cap = nc;
        }
        p = at;
        end = at + dl;
        while (p < end && got < n) {
            uint8_t x = rec[p++];
            unsigned reps = 1, k;
            if (x & 0x80) {
                reps = (unsigned)(x & 0x7F) + 1;
                if (got == 0) {
                    goto bad;
                }
            } else {
                if (got == 0 && x != 0x0F) {
                    goto bad;
                }
                for (k = 0; k < 4; k++) {
                    if (x & (1u << k)) {
                        if (p + TV_PAD > end) {
                            goto bad;
                        }
                        memcpy(prev[k], rec + p, TV_PAD);
                        p += TV_PAD;
                    }
                }
            }
            while (reps-- > 0 && got < n) {
                memcpy(pads + (size_t)(have + got) * TV_BLANK, prev, TV_BLANK);
                got++;
            }
        }
        if (got != n || p != end) {
            goto bad;
        }
        at = end;
        if (cl >= 2 && rec[at] == 1) { /* the c: the session's configuration (the first) and / or a check value */
            const uint8_t *c = rec + at;
            unsigned q = 2;
            if ((c[1] & 1) && cl >= q + 72) {
                if (conf != NULL && confLen != NULL && *confLen == 0) {
                    memcpy(conf, c, cl);
                    *confLen = (int)cl;
                }
                q += 72;
            }
            if ((c[1] & 2) && cl >= q + 12 && noteTick != NULL) {
                uint32_t t = rd32(c + q);
                uint64_t v = (uint64_t)rd32(c + q + 4) | (uint64_t)rd32(c + q + 8) << 32;
                if (t != 0 && (notes == 0 || nt[notes - 1] != t)) {
                    if (notes == ncap) {
                        unsigned nc2 = ncap ? ncap * 2 : 1024;
                        uint32_t *t2 = (uint32_t *)realloc(nt, nc2 * sizeof(uint32_t));
                        uint64_t *v2;
                        if (t2 == NULL) {
                            goto bad;
                        }
                        nt = t2;
                        v2 = (uint64_t *)realloc(nv, nc2 * sizeof(uint64_t));
                        if (v2 == NULL) {
                            goto bad;
                        }
                        nv = v2;
                        ncap = nc2;
                    }
                    nt[notes] = t;
                    nv[notes] = v;
                    notes++;
                }
            }
        }
        at += cl;
        have += n;
    }
    *padsOut = pads;
    *blanksOut = have;
    if (noteTick != NULL) {
        *noteTick = nt;
        *noteVal = nv;
        *notesOut = notes;
    } else {
        free(nt);
        free(nv);
    }
    return 1;
bad:
    free(pads);
    free(nt);
    free(nv);
    return 0;
}

void NetTv_HashPads(const uint8_t *pads, unsigned frames, char hex[65]) {
    UpdSha256_Hex(pads, (size_t)frames * TV_BLANK, hex);
}

/* ------------------------------------------------------------------ a fight's hash, the file */

int NetTv_FightHash(int n, int serial, uint32_t seed, const int looks[4][4], int looksSet, char hex[65], unsigned *frames) {
    unsigned close = 0, start = 0, open = 0, blanks = 0;
    uint8_t *pads = NULL;
    int k, ok = 0;
    TvFight *f;
    if (!note_of(sClose, serial, &close) || close == 0) {
        fprintf(stderr, "bt3: tv: fight %d: its close blank is not known: no TV hash\n", n);
        return 0;
    }
    if (!note_of(sLive, serial, &start) || start >= close) {
        start = 0;
    }
    if (!note_of(sOpen, serial, &open) || open >= start) { /* (tv15b) the fight's opening: before its start, else not known */
        open = 0;
    }
    tv_lock();
    if (sCur.over || sCur.blanks < close) {
        fprintf(stderr, "bt3: tv: fight %d: the recording has %u blanks, the fight closed at %u%s: no TV hash\n", n, (unsigned)sCur.blanks, close,
                sCur.over ? " (it stopped)" : "");
        tv_unlock();
        return 0;
    }
    if (NetTv_Decode(sCur.buf, sCur.len, &pads, &blanks, NULL, NULL, NULL, NULL, NULL) && blanks >= close) {
        NetTv_HashPads(pads, close, hex);
        ok = 1;
    }
    free(pads);
    if (ok) {
        sCur.seed = seed;
        memcpy(sCur.looks, looks, sizeof(sCur.looks));
        sCur.looksSet = looksSet;
        for (k = 0; k < sCur.nf && sCur.f[k].n != n; k++) {
        }
        if (k == sCur.nf && sCur.nf < TV_FIGHTS) {
            sCur.nf++;
        }
        if (k < TV_FIGHTS) {
            f = &sCur.f[k];
            memset(f, 0, sizeof(*f));
            f->n = n;
            f->serial = serial;
            f->state = 1;
            f->frames = close;
            f->start = start;
            f->open = open;
            SDL_strlcpy(f->hash, hex, sizeof(f->hash));
        }
        *frames = close;
        fprintf(stderr, "bt3: tv: fight %d: inputs hash %.16s... of blanks 0..%u (its opening began at %u, the fight at %u)\n", n, hex, close - 1, open,
                start);
    }
    tv_unlock();
    return ok;
}

void NetTv_FightMid(int n, const char *mid) {
    int k;
    tv_lock();
    for (k = 0; k < sCur.nf; k++) {
        if (sCur.f[k].n == n) {
            SDL_strlcpy(sCur.f[k].mid, mid, sizeof(sCur.f[k].mid));
        }
    }
    tv_unlock();
}

/* the whole file of fight f of r (under the lock): zlib of magic + header + the records. NULL on failure */
static uint8_t *tv_file(const TvRec *r, const TvFight *f, size_t *outLen) {
    char head[TV_HEAD_MAX], ver[40] = "", build[48] = "";
    int hl;
    size_t raw, packed = 0;
    uint8_t *plain, *z;
    Port_TvCompat(ver, sizeof(ver), build, sizeof(build));
    hl = SDL_snprintf(head, sizeof(head),
                      "{\"fmt\":1,\"gameVersion\":\"%s\",\"release\":%d,\"build\":\"%s\",\"fp\":\"%016llx\",\"fight\":%d,\"frames\":%u,\"startFrame\":%u,\"openFrame\":%u,"
                      "\"inputsHash\":\"%s\",\"seed\":%u,\"looksSet\":%d,\"looks\":[[%d,%d,%d,%d],[%d,%d,%d,%d],[%d,%d,%d,%d],[%d,%d,%d,%d]]}",
                      ver, PORT_RELEASE, build, r->fp, f->n, f->frames, f->start, f->open, f->hash, (unsigned)r->seed, r->looksSet, r->looks[0][0], r->looks[0][1],
                      r->looks[0][2], r->looks[0][3], r->looks[1][0], r->looks[1][1], r->looks[1][2], r->looks[1][3], r->looks[2][0], r->looks[2][1],
                      r->looks[2][2], r->looks[2][3], r->looks[3][0], r->looks[3][1], r->looks[3][2], r->looks[3][3]);
    if (hl <= 0 || hl >= (int)sizeof(head)) {
        return NULL;
    }
    raw = 12 + (size_t)hl + r->len;
    plain = (uint8_t *)malloc(raw);
    if (plain == NULL) {
        return NULL;
    }
    memcpy(plain, TV_MAGIC, 8);
    plain[8] = (uint8_t)hl;
    plain[9] = (uint8_t)(hl >> 8);
    plain[10] = plain[11] = 0;
    memcpy(plain + 12, head, (size_t)hl);
    memcpy(plain + 12 + hl, r->buf, r->len);
    z = (uint8_t *)tdefl_compress_mem_to_heap(plain, raw, &packed, 6 | TDEFL_WRITE_ZLIB_HEADER);
    free(plain);
    *outLen = packed;
    return z;
}

/* ------------------------------------------------------------------ uploads */

typedef struct {
    char id[28];
    int stage; /* 0 PUT, 1 POST uploaded */
    TvRec *rec;
    int fk;
} TvUp;

static void up_done(void *user, NetHttpResult *r);

static void up_mark(TvUp *u, int state) {
    tv_lock();
    if (u->rec->f[u->fk].state == 2) {
        u->rec->f[u->fk].state = state;
    }
    tv_unlock();
}

static void up_post(TvUp *u) {
    NetHttpCall c;
    char path[96], why[96];
    memset(&c, 0, sizeof(c));
    SDL_snprintf(path, sizeof(path), "/tagteam/me/tv/%s/uploaded", u->id);
    c.kind = NET_HTTP_API;
    c.method = "POST";
    c.target = path;
    c.body = "{}";
    c.auth = 1;
    c.idempotent = 1; /* (the backend's own rule: idempotent) */
    c.maxBytes = 8192;
    c.label = "tv: uploaded";
    c.done = up_done;
    c.user = u;
    u->stage = 1;
    if (NetHttp_Submit(&c, why, sizeof(why)) == 0) {
        fprintf(stderr, "bt3: tv: the upload's notice not sent: %s\n", why);
        up_mark(u, 3);
        free(u);
    }
}

static void up_done(void *user, NetHttpResult *r) {
    TvUp *u = (TvUp *)user;
    if (u->stage == 0) {
        if (r->error == NETHTTP_OK && r->status >= 200 && r->status < 300) {
            fprintf(stderr, "bt3: tv: fight %d's file uploaded\n", u->rec->f[u->fk].n);
            up_post(u);
            return;
        }
        fprintf(stderr, "bt3: tv: fight %d's file NOT uploaded (status %d, %s)\n", u->rec->f[u->fk].n, r->status, r->why);
        up_mark(u, 3);
        free(u);
        return;
    }
    {
        char st[16] = "", why[48] = "";
        JsonDoc d;
        memset(&d, 0, sizeof(d));
        if (r->error == NETHTTP_OK && r->status == 200 && r->body != NULL && Json_Parse(&d, r->body, r->len, 0, 0) == JSON_OK) {
            Json_String(&d, Json_Get(&d, 0, "status"), st, sizeof(st));
            Json_String(&d, Json_Get(&d, 0, "reason"), why, sizeof(why));
            Json_Free(&d);
        }
        fprintf(stderr, "bt3: tv: the backend about fight %d's file: %s%s%s (status %d)\n", u->rec->f[u->fk].n, st[0] ? st : "no answer", why[0] ? ", " : "", why,
                r->status);
        up_mark(u, 3);
        free(u);
    }
}

/* PUT the file of fight index fk of rec to url (the lock is NOT held) */
static void up_start(TvRec *rec, int fk, const char *id, const char *url, long maxBytes) {
    NetHttpCall c;
    char why[96];
    size_t len = 0;
    uint8_t *file;
    TvUp *u;
    tv_lock();
    if (rec->f[fk].state != 1 || sUploads >= 12) {
        tv_unlock();
        return;
    }
    file = tv_file(rec, &rec->f[fk], &len);
    if (file != NULL && (maxBytes <= 0 || (long)len <= maxBytes)) {
        rec->f[fk].state = 2;
    }
    tv_unlock();
    if (file == NULL || (maxBytes > 0 && (long)len > maxBytes)) {
        fprintf(stderr, "bt3: tv: fight %d's file %s\n", rec->f[fk].n, file == NULL ? "could not be made" : "is larger than the backend takes");
        mz_free(file);
        return;
    }
    u = (TvUp *)calloc(1, sizeof(*u));
    if (u == NULL) {
        mz_free(file);
        return;
    }
    SDL_strlcpy(u->id, id, sizeof(u->id));
    u->rec = rec;
    u->fk = fk;
    memset(&c, 0, sizeof(c));
    c.kind = NET_HTTP_DOWNLOAD; /* (a signed address: never the token) */
    c.method = "PUT";
    c.target = url;
    c.body = (const char *)file;
    c.bodyLen = len;
    c.binary = 1;
    c.maxBytes = 16384;
    c.timeoutMs = 120000;
    c.label = "tv: the fight's file";
    c.done = up_done;
    c.user = u;
    sUploads++;
    fprintf(stderr, "bt3: tv: uploading fight %d's file (%u bytes, %u blanks)\n", rec->f[fk].n, (unsigned)len, rec->f[fk].frames);
    if (NetHttp_Submit(&c, why, sizeof(why)) == 0) {
        fprintf(stderr, "bt3: tv: the upload not begun: %s\n", why);
        up_mark(u, 1);
        free(u);
    }
    mz_free(file);
}

void NetTv_UploadAsk(int n, const char *id, const char *url, long maxBytes) {
    int k;
    if (id == NULL || strlen(id) != 24 || url == NULL || url[0] == '\0') {
        return;
    }
    for (k = 0; k < sCur.nf; k++) {
        if (sCur.f[k].n == n && sCur.f[k].state == 1) {
            up_start(&sCur, k, id, url, maxBytes);
            return;
        }
    }
    fprintf(stderr, "bt3: tv: the meeting point asks for fight %d's file, which this copy does not have\n", n);
}

/* after a session: GET /me/tv/uploads at 20 s, 90 s and 240 s for the fights that may be asked for */
static int sUpCall;
static TvRec *sUpRec;
static void uploads_take(NetHttpResult *r) {
    JsonDoc d;
    int items, i, n;
    memset(&d, 0, sizeof(d));
    if (r->error != NETHTTP_OK || r->status != 200 || r->body == NULL || Json_Parse(&d, r->body, r->len, 0, 0) != JSON_OK) {
        fprintf(stderr, "bt3: tv: GET /me/tv/uploads: no answer to use (status %d)\n", r->status);
        return;
    }
    items = Json_Get(&d, 0, "items");
    n = Json_Count(&d, items);
    for (i = 0; i < n && i < 8; i++) {
        int it = Json_At(&d, items, i), k;
        char id[32] = "", mid[72] = "", url[2048];
        url[0] = '\0';
        Json_String(&d, Json_Get(&d, it, "id"), id, sizeof(id));
        Json_String(&d, Json_Get(&d, it, "matchId"), mid, sizeof(mid));
        Json_String(&d, Json_Get(&d, it, "uploadUrl"), url, sizeof(url));
        for (k = 0; sUpRec != NULL && k < sUpRec->nf; k++) {
            if (sUpRec->f[k].state == 1 && mid[0] != '\0' && strcmp(sUpRec->f[k].mid, mid) == 0) {
                up_start(sUpRec, k, id, url, (long)Json_IntOr(&d, Json_Get(&d, it, "maxBytes"), 0));
            }
        }
    }
    Json_Free(&d);
}

static void tv_play_step(void);
static int tv_done_peek(int *why);
int NetTv_TestLoad(const char *path, unsigned frames, unsigned start, int fight);
/* (testing) BT3_TEST_TV_FILE=<.bt3tv> + BT3_TEST_TV_META=<frames>,<startFrame>,<fight>: the online menu plays that file at
   once (no backend, no cosmetics); BT3_TEST_TV_EXIT=1: the program ends when the replay ends (its why in the log). */
static void tv_test_auto(void) {
    static int state;
    const char *f = getenv("BT3_TEST_TV_FILE"), *m = getenv("BT3_TEST_TV_META");
    static int calls;
    if (f == NULL || m == NULL || state == 2) {
        return;
    }
    if (state == 0 && ++calls < 180) { /* (the boot's state is kept first: Port_SessionCan) */
        return;
    }
    if (state == 0 && getenv("BT3_TEST_TV_AFTER") != NULL) {
        /* (part tv15b, testing) BT3_TEST_TV_AFTER=<n>: the file is played only once this process has played n sessions of
           the online menu and is back in the menu 5 s (a replay after a session played in the same process) */
        static uint64_t backAt;
        int want = atoi(getenv("BT3_TEST_TV_AFTER"));
        if (sCur.gen < want || sCur.endedMs == 0) {
            backAt = 0;
            return;
        }
        if (backAt == 0) {
            backAt = tv_ms();
            fprintf(stderr, "bt3: tv: (test) %d session(s) played in this process: the file in 5 s\n", sCur.gen);
        }
        if (tv_ms() - backAt < 5000) {
            return;
        }
    }
    if (state == 0) {
        unsigned long long fp;
        if (!tv_fp(&fp)) {
            return;
        }
    }
    if (state == 0) {
        unsigned fr = 0, st = 0;
        int fi = 1;
        extern int Port_NetTvSessionAsk(void);
        state = 1;
        sscanf(m, "%u,%u,%d", &fr, &st, &fi);
        if (!NetTv_TestLoad(f, fr, st, fi)) {
            fprintf(stderr, "bt3: tv: (test) the file %s could not be played\n", f);
            exit(3);
        }
        fprintf(stderr, "bt3: tv: (test) playing %s (fight %d, blanks %u..%u)\n", f, fi, st, fr);
        if (!Port_NetTvSessionAsk()) {
            fprintf(stderr, "bt3: tv: (test) no session\n");
            exit(3);
        }
        return;
    }
    {
        int why = 0;
        if (tv_done_peek(&why)) {
            state = 2;
            fprintf(stderr, "bt3: tv: (test) the replay ended: why %d\n", why);
            if (getenv("BT3_TEST_TV_EXIT") != NULL) {
                fflush(NULL);
                exit(why == 3 ? 0 : 4);
            }
        }
    }
}
void NetTv_MenuTick(void) {
    static const unsigned kAt[3] = {20000, 90000, 240000};
    TvRec *r = NULL;
    int k, want = 0;
    tv_test_auto();
    tv_play_step();
    if (sUpCall != 0) {
        NetHttpResult res;
        if (NetHttp_Take(sUpCall, &res)) {
            sUpCall = 0;
            uploads_take(&res);
            NetHttp_ResultFree(&res);
        }
        return;
    }
    tv_lock();
    for (k = 0; k < 2 && r == NULL; k++) {
        TvRec *c = k == 0 ? &sCur : &sPrev;
        int i, any = 0;
        if (c->endedMs == 0 || c->polls >= 3) {
            continue;
        }
        for (i = 0; i < c->nf; i++) {
            any |= c->f[i].state == 1 && c->f[i].mid[0] != '\0';
        }
        if (any && tv_ms() - c->endedMs >= kAt[c->polls]) {
            r = c;
        }
    }
    if (r != NULL) {
        r->polls++;
        want = 1;
    }
    tv_unlock();
    if (want) {
        NetHttpCall c;
        char why[96];
        memset(&c, 0, sizeof(c));
        c.kind = NET_HTTP_API;
        c.method = "GET";
        c.target = "/tagteam/me/tv/uploads";
        c.auth = 1;
        c.maxBytes = 64 * 1024;
        c.wakeBudgetMs = 60000;
        c.label = "tv: the uploads asked";
        sUpRec = r;
        sUpCall = NetHttp_Submit(&c, why, sizeof(why));
    }
}

/* ------------------------------------------------------------------ the list */

static NetTvList sList;
static uint64_t sListAt, sListFailUntil;
static int sListCall, sListFails, sListWant;

static void tv_compat_query(char *q, size_t size) {
    char ver[40] = "", build[48] = "";
    unsigned long long fp = 0;
    Port_TvCompat(ver, sizeof(ver), build, sizeof(build));
    Port_DataFingerprint(&fp);
    SDL_snprintf(q, size, "version=%s&build=%s&fp=%016llx", ver, build, fp);
}

void NetTv_ListAsk(int force) {
    NetHttpCall c;
    char path[200], q[160], why[96];
    uint64_t now = tv_ms();
    if (sListCall != 0) {
        return;
    }
    if (!force && sListAt != 0 && now - sListAt < 5 * 60 * 1000) {
        return;
    }
    if (!force && now < sListFailUntil) {
        return;
    }
    {
        unsigned long long fp;
        if (!tv_fp(&fp)) { /* (asked again by NetTv_List once the fingerprint is known) */
            sListWant = 1;
            if (sListAt == 0) {
                sList.state = NETTV_LOADING;
            }
            return;
        }
    }
    sListWant = 0;
    tv_compat_query(q, sizeof(q));
    SDL_snprintf(path, sizeof(path), "/tagteam/me/tv?%s", q);
    memset(&c, 0, sizeof(c));
    c.kind = NET_HTTP_API;
    c.method = "GET";
    c.target = path;
    c.auth = 1;
    c.idempotent = 1;
    c.maxBytes = 64 * 1024;
    c.label = "tv: the list";
    sListCall = NetHttp_Submit(&c, why, sizeof(why));
    if (sListCall == 0) {
        sList.state = NETTV_ERROR;
        return;
    }
    if (sListAt == 0) {
        sList.state = NETTV_LOADING;
    }
}

static void list_take(NetHttpResult *r) {
    JsonDoc d;
    int items, n, i;
    memset(&d, 0, sizeof(d));
    if (r->error != NETHTTP_OK || r->status != 200 || r->body == NULL || Json_Parse(&d, r->body, r->len, 0, 0) != JSON_OK || Json_Type(&d, 0) != JSON_OBJECT) {
        uint64_t back = 5000;
        for (i = 0; i < sListFails && back < 300000; i++) {
            back *= 2;
        }
        sListFails++;
        sListFailUntil = tv_ms() + (back > 300000 ? 300000 : back);
        if (sListAt == 0) {
            sList.state = NETTV_ERROR;
        }
        fprintf(stderr, "bt3: tv: the list: no answer to use (status %d%s%s)\n", r->status, r->why[0] ? ", " : "", r->why);
        return;
    }
    sListFails = 0;
    memset(&sList, 0, sizeof(sList));
    sList.enabled = Json_Bool(&d, Json_Get(&d, 0, "enabled"), 1);
    sList.hidden = (int)Json_IntOr(&d, Json_Get(&d, 0, "hiddenOtherVersion"), 0);
    sList.serverNow = (int)time(NULL);
    items = Json_Get(&d, 0, "items");
    n = Json_Count(&d, items);
    for (i = 0; i < n && sList.n < NETTV_ROWS; i++) {
        int it = Json_At(&d, items, i), pl = Json_Get(&d, it, "players"), k;
        NetTvRow *w = &sList.rows[sList.n];
        char at[40] = "";
        memset(w, 0, sizeof(*w));
        Json_String(&d, Json_Get(&d, it, "id"), w->id, sizeof(w->id));
        w->fight = (int)Json_IntOr(&d, Json_Get(&d, it, "fightIndex"), 1);
        w->durationSec = (int)Json_IntOr(&d, Json_Get(&d, it, "durationSec"), 0);
        w->score = (int)Json_IntOr(&d, Json_Get(&d, it, "score"), 0);
        w->stars = (int)Json_IntOr(&d, Json_Get(&d, it, "stars"), 1);
        w->map = (int)Json_IntOr(&d, Json_Get(&d, it, "map"), -1);
        w->winnerTeam = (int)Json_IntOr(&d, Json_Get(&d, it, "winnerTeam"), -1);
        w->frames = (unsigned)Json_IntOr(&d, Json_Get(&d, it, "frames"), 0);
        w->startFrame = (unsigned)Json_IntOr(&d, Json_Get(&d, it, "startFrame"), 0);
        w->bytes = (unsigned)Json_IntOr(&d, Json_Get(&d, it, "bytes"), 0);
        if (Json_String(&d, Json_Get(&d, it, "playedAt"), at, sizeof(at))) {
            int Y, M, D, h, m, s;
            if (sscanf(at, "%d-%d-%dT%d:%d:%d", &Y, &M, &D, &h, &m, &s) == 6) { /* (UTC: days from the civil date) */
                long long y = Y - (M <= 2), era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
                long long doy = (153 * (M + (M > 2 ? -3 : 9)) + 2) / 5 + D - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
                w->playedAt = (int)((era * 146097 + doe - 719468) * 86400 + h * 3600 + m * 60 + s);
            }
        }
        for (k = 0; k < 4; k++) {
            int p = Json_At(&d, pl, k);
            char rk[4] = "";
            w->slot[k] = (int)Json_IntOr(&d, Json_Get(&d, p, "slot"), k);
            w->team[k] = (int)Json_IntOr(&d, Json_Get(&d, p, "team"), k / 2);
            w->chara[k] = (int)Json_IntOr(&d, Json_Get(&d, p, "character"), -1);
            if (!Json_String(&d, Json_Get(&d, p, "nick"), w->nick[k], sizeof(w->nick[k]))) {
                w->nick[k][0] = '\0';
            }
            Json_String(&d, Json_Get(&d, p, "rank"), rk, sizeof(rk));
            w->rank[k] = rk[0] != '\0' && rk[1] == '\0' && strchr("ZSABCD", rk[0]) != NULL ? rk[0] : 0;
        }
        w->stars = w->stars < 1 ? 1 : w->stars > 5 ? 5 : w->stars;
        if (w->id[0] != '\0') {
            sList.n++;
        }
    }
    sList.state = NETTV_READY;
    sListAt = tv_ms();
    Json_Free(&d);
    fprintf(stderr, "bt3: tv: the list: %d fights, %d of another version hidden%s\n", sList.n, sList.hidden, sList.enabled ? "" : " (the TV is off)");
}

static void list_step(void) {
    NetHttpResult r, p;
    if (sListCall == 0) {
        return;
    }
    if (NetHttp_Poll(sListCall, &p)) {
        sList.waking = p.waking;
    }
    if (!NetHttp_Take(sListCall, &r)) {
        return;
    }
    sListCall = 0;
    sList.waking = 0;
    list_take(&r);
    NetHttp_ResultFree(&r);
}

void NetTv_List(NetTvList *out) {
    if (sListWant && sListCall == 0) {
        NetTv_ListAsk(1);
    }
    list_step();
    *out = sList;
}

void NetTv_ListForget(void) {
    if (sListCall != 0) {
        NetHttp_Cancel(sListCall);
    }
    sListCall = 0;
    memset(&sList, 0, sizeof(sList));
    sListAt = sListFailUntil = 0;
    sListFails = 0;
}

/* ------------------------------------------------------------------ playing a row */

static struct {
    NetTvPlay v;
    int call;
    char id[28], url[2048], sha[65];
    unsigned bytes, frames, start, open; /* (tv15b) open: the header's openFrame (0 = the file has none) */
    int fight;
    char nick[4][20];
    uint8_t *file; /* the downloaded file, until it is checked */
    size_t fileLen;
    char *cosm[4];
    int cosmSlot[4];
    uint8_t *pads;
    unsigned blanks;
    uint64_t skinsAt, askedAt;
    char items[32][PORT_COSM_ID];
    int nItems;
    int done, lastEnd;
} P;

static void play_fail(const char *why) {
    SDL_strlcpy(P.v.why, why, sizeof(P.v.why));
    P.v.state = NETTV_PLAY_FAILED;
    fprintf(stderr, "bt3: tv: the replay cannot be played: %s\n", why);
}

int NetTv_PlayStart(const char *id) {
    NetHttpCall c;
    char path[240], q[160], why[96];
    if (P.v.state == NETTV_PLAY_ASKING || P.v.state == NETTV_PLAY_DOWNLOADING || P.v.state == NETTV_PLAY_SKINS) {
        return 0;
    }
    NetTv_PlayCancel();
    SDL_strlcpy(P.id, id, sizeof(P.id));
    tv_compat_query(q, sizeof(q));
    SDL_snprintf(path, sizeof(path), "/tagteam/me/tv/%s/play?%s", id, q);
    memset(&c, 0, sizeof(c));
    c.kind = NET_HTTP_API;
    c.method = "GET";
    c.target = path;
    c.auth = 1;
    c.idempotent = 1;
    c.maxBytes = 512 * 1024;
    c.label = "tv: play";
    P.call = NetHttp_Submit(&c, why, sizeof(why));
    if (P.call == 0) {
        play_fail("network");
        return 1;
    }
    P.v.state = NETTV_PLAY_ASKING;
    P.v.percent = 0;
    P.askedAt = tv_ms();
    fprintf(stderr, "bt3: tv: playing replay %s: asked\n", id);
    return 1;
}

static void play_answer(NetHttpResult *r) {
    JsonDoc d;
    int cos, k, pl;
    memset(&d, 0, sizeof(d));
    if (r->error != NETHTTP_OK || r->body == NULL || Json_Parse(&d, r->body, r->len, 0, 0) != JSON_OK) {
        play_fail(r->status == 404 ? "not_found" : "network");
        return;
    }
    if (r->status != 200) {
        char code[40] = "";
        Json_String(&d, Json_Get(&d, 0, "code"), code, sizeof(code));
        Json_Free(&d);
        play_fail(code[0] ? code : r->status == 404 ? "not_found" : r->status == 409 ? "other_version" : "network");
        return;
    }
    Json_String(&d, Json_Get(&d, 0, "url"), P.url, sizeof(P.url));
    Json_String(&d, Json_Get(&d, 0, "sha256"), P.sha, sizeof(P.sha));
    P.bytes = (unsigned)Json_IntOr(&d, Json_Get(&d, 0, "bytes"), 0);
    P.frames = (unsigned)Json_IntOr(&d, Json_Get(&d, 0, "frames"), 0);
    P.start = (unsigned)Json_IntOr(&d, Json_Get(&d, 0, "startFrame"), 0);
    P.fight = (int)Json_IntOr(&d, Json_Get(&d, 0, "fightIndex"), 1);
    pl = Json_Get(&d, 0, "players");
    memset(P.nick, 0, sizeof(P.nick));
    for (k = 0; k < Json_Count(&d, pl); k++) {
        int p = Json_At(&d, pl, k), s = (int)Json_IntOr(&d, Json_Get(&d, p, "slot"), -1);
        if (s >= 0 && s < 4) {
            Json_String(&d, Json_Get(&d, p, "nick"), P.nick[s], sizeof(P.nick[s]));
        }
    }
    cos = Json_Get(&d, 0, "cosmetics");
    for (k = 0; k < Json_Count(&d, cos) && k < 4; k++) {
        int e = Json_At(&d, cos, k), m = Json_Get(&d, e, "msg"), s = (int)Json_IntOr(&d, Json_Get(&d, e, "slot"), -1);
        if (s >= 0 && s < 4 && Json_Type(&d, m) == JSON_OBJECT) {
            int a = d.tok[m].start, b = d.tok[m].end;
            if (b < (int)d.len && d.text[b] == '}') {
                b++;
            }
            if (a >= 0 && b > a && d.text[a] == '{') {
                P.cosm[k] = (char *)malloc((size_t)(b - a) + 1);
                if (P.cosm[k] != NULL) {
                    memcpy(P.cosm[k], d.text + a, (size_t)(b - a));
                    P.cosm[k][b - a] = '\0';
                    P.cosmSlot[k] = s;
                }
            }
        }
    }
    Json_Free(&d);
    if (P.url[0] == '\0' || strlen(P.sha) != 64 || P.bytes == 0 || P.bytes > (16u << 20) || P.frames == 0) {
        play_fail("bad_answer");
        return;
    }
    {   /* the file: the download (kept in memory only; it is small) */
        NetHttpCall c;
        char why[96];
        memset(&c, 0, sizeof(c));
        c.kind = NET_HTTP_DOWNLOAD;
        c.method = "GET";
        c.target = P.url;
        c.expectBytes = P.bytes;
        c.label = "tv: the replay's file";
        P.call = NetHttp_Submit(&c, why, sizeof(why));
        if (P.call == 0) {
            play_fail("network");
            return;
        }
        P.v.state = NETTV_PLAY_DOWNLOADING;
    }
}

/* the file: unpacked, its header and inputs checked; 1 ok */
static int play_check(const uint8_t *file, size_t len) {
    char sha[65], ver[40] = "", build[48] = "", hv[40] = "", hb[48] = "", hh[65] = "", hfp[24] = "";
    size_t raw = 0;
    uint8_t *plain;
    unsigned hl;
    JsonDoc d;
    int ok = 0;
    unsigned long long fp = 0, ffp = 0;
    UpdSha256_Hex(file, len, sha);
    if (strcmp(sha, P.sha) != 0) {
        play_fail("bad_file");
        return 0;
    }
    plain = (uint8_t *)tinfl_decompress_mem_to_heap(file, len, &raw, TINFL_FLAG_PARSE_ZLIB_HEADER);
    if (plain == NULL || raw < 12 || memcmp(plain, TV_MAGIC, 8) != 0 || (hl = rd32(plain + 8)) < 2 || hl > TV_HEAD_MAX || raw < 12 + hl || raw > (48u << 20)) {
        mz_free(plain);
        play_fail("bad_file");
        return 0;
    }
    memset(&d, 0, sizeof(d));
    if (Json_Parse(&d, (const char *)plain + 12, hl, 0, 0) == JSON_OK) {
        int lk = Json_Get(&d, 0, "looks"), k;
        Json_String(&d, Json_Get(&d, 0, "gameVersion"), hv, sizeof(hv));
        Json_String(&d, Json_Get(&d, 0, "build"), hb, sizeof(hb));
        Json_String(&d, Json_Get(&d, 0, "inputsHash"), hh, sizeof(hh));
        Json_String(&d, Json_Get(&d, 0, "fp"), hfp, sizeof(hfp));
        ffp = strtoull(hfp, NULL, 16);
        Port_TvCompat(ver, sizeof(ver), build, sizeof(build));
        Port_DataFingerprint(&fp);
        ok = Json_IntOr(&d, Json_Get(&d, 0, "fmt"), 0) == 1 && strcmp(hv, ver) == 0 && ffp == fp && (unsigned)Json_IntOr(&d, Json_Get(&d, 0, "frames"), 0) == P.frames;
        /* (tv15b) where the picture begins: the fight's opening (the blank its battle began, right after the stage's loading
           screen), noted by the players' copies; a file without it (an older one): a second before the fight, as before */
        P.open = (unsigned)Json_IntOr(&d, Json_Get(&d, 0, "openFrame"), 0);
        if (!ok) {
            fprintf(stderr, "bt3: tv: the file is of another game (version %s, fingerprint %s; this one %s, %016llx)\n", hv, hfp, ver, fp);
        } else {
            extern void Relay4_TvSessionSet(uint32_t seed, const int looks[4][4], int looksSet);
            int looks[4][4];
            for (k = 0; k < 4; k++) {
                int e = Json_At(&d, lk, k), j;
                for (j = 0; j < 4; j++) {
                    looks[k][j] = (int)Json_IntOr(&d, Json_At(&d, e, j), j == 0 || j == 3 ? -1 : 0);
                }
            }
            Relay4_TvSessionSet((uint32_t)Json_IntOr(&d, Json_Get(&d, 0, "seed"), 0), (const int(*)[4])looks, (int)Json_IntOr(&d, Json_Get(&d, 0, "looksSet"), 0));
        }
        Json_Free(&d);
    }
    if (!ok) {
        mz_free(plain);
        play_fail("other_version");
        return 0;
    }
    {
        uint32_t *nt = NULL;
        uint64_t *nv = NULL;
        unsigned notes = 0;
        uint8_t conf[256];
        int confLen = 0;
        char hex[65];
        free(P.pads);
        P.pads = NULL;
        if (!NetTv_Decode(plain + 12 + hl, raw - 12 - hl, &P.pads, &P.blanks, &nt, &nv, &notes, conf, &confLen) || P.blanks < P.frames || confLen == 0) {
            mz_free(plain);
            free(nt);
            free(nv);
            play_fail("bad_file");
            return 0;
        }
        NetTv_HashPads(P.pads, P.frames, hex);
        if (strcmp(hex, hh) != 0) {
            mz_free(plain);
            free(nt);
            free(nv);
            play_fail("bad_file");
            return 0;
        }
        {
            extern void Relay4_SpecFromFile(const uint8_t *pads, unsigned blanks, const uint32_t *noteTick, const uint64_t *noteVal, unsigned notes,
                                            const uint8_t *conf, int confLen);
            Relay4_SpecFromFile(P.pads, P.frames, nt, nv, notes, conf, confLen);
        }
        free(nt);
        free(nv);
    }
    mz_free(plain);
    fprintf(stderr, "bt3: tv: the replay's file checked: %u blanks, fight %d from blank %u (its opening %u) to %u (%u ms after asking)\n", P.blanks, P.fight,
            P.start, P.open, P.frames, (unsigned)(tv_ms() - P.askedAt));
    return 1;
}

/* the cosmetics of the 4 (the meeting point's manifests' format); their items waited for, at most 20 s */
static void play_skins(void) {
    int k;
    Port_Cosm_RelayReset();
    P.nItems = 0;
    for (k = 0; k < 4; k++) {
        JsonDoc d;
        if (P.cosm[k] == NULL) {
            continue;
        }
        Port_Cosm_RelayItems(P.cosmSlot[k], P.cosm[k], (int)strlen(P.cosm[k]));
        memset(&d, 0, sizeof(d));
        if (Json_Parse(&d, P.cosm[k], strlen(P.cosm[k]), 0, 0) == JSON_OK) {
            int items = Json_Get(&d, 0, "items"), i;
            for (i = 0; i < Json_Count(&d, items) && P.nItems < 32; i++) {
                int key = Json_KeyAt(&d, items, i);
                if (Json_String(&d, key, P.items[P.nItems], sizeof(P.items[0]))) {
                    Port_Cosm_Want(P.items[P.nItems], 5);
                    P.nItems++;
                }
            }
            Json_Free(&d);
        }
    }
    P.skinsAt = tv_ms();
    P.v.state = NETTV_PLAY_SKINS;
}

static void tv_play_step(void) {
    NetHttpResult r, p;
    if (P.v.state == NETTV_PLAY_SKINS) {
        int k, wait = 0, sum = 0;
        for (k = 0; k < P.nItems; k++) {
            int pc = 0, st = Port_Cosm_State(P.items[k], &pc);
            if (st == PORT_COSM_NONE || st == PORT_COSM_QUEUED || st == PORT_COSM_DOWNLOADING) {
                wait++;
                sum += pc;
            } else {
                sum += 100;
            }
        }
        P.v.percent = P.nItems ? sum / P.nItems : 100;
        if (wait == 0 || tv_ms() - P.skinsAt > 20000) {
            if (wait != 0) {
                fprintf(stderr, "bt3: tv: %d of the players' items not ready in 20 s: their base costumes\n", wait);
            }
            fprintf(stderr, "bt3: tv: the players' items: %d, waited %u ms (%u ms after asking)\n", P.nItems, (unsigned)(tv_ms() - P.skinsAt),
                    (unsigned)(tv_ms() - P.askedAt));
            P.v.state = NETTV_PLAY_READY;
        }
        return;
    }
    if (P.v.state == NETTV_PLAY_CHECKING && P.file != NULL) {
        unsigned long long fp;
        if (tv_fp(&fp)) {
            uint8_t *f = P.file;
            P.file = NULL;
            if (play_check(f, P.fileLen)) {
                play_skins();
            }
            NetHttp_FreeBody((char *)f, P.fileLen);
        }
        return;
    }
    if (P.call == 0) {
        return;
    }
    if (NetHttp_Poll(P.call, &p)) {
        P.v.waking = p.waking;
        if (P.v.state == NETTV_PLAY_DOWNLOADING && p.total > 0) {
            P.v.percent = (int)(p.got * 100 / p.total);
        }
    }
    if (!NetHttp_Take(P.call, &r)) {
        return;
    }
    P.call = 0;
    if (P.v.state == NETTV_PLAY_ASKING) {
        play_answer(&r);
    } else if (P.v.state == NETTV_PLAY_DOWNLOADING) {
        if (r.error != NETHTTP_OK || r.status != 200 || r.body == NULL || r.len != P.bytes) {
            play_fail("network");
        } else {
            P.v.state = NETTV_PLAY_CHECKING; /* (checked below, once the gameplay fingerprint is known) */
            P.file = (uint8_t *)r.body;
            P.fileLen = r.len;
            r.body = NULL;
        }
    }
    NetHttp_ResultFree(&r);
}

void NetTv_PlayGet(NetTvPlay *out) {
    *out = P.v;
}

void NetTv_PlayCancel(void) {
    int k;
    if (P.call != 0) {
        NetHttp_Cancel(P.call);
    }
    P.call = 0;
    for (k = 0; k < 4; k++) {
        free(P.cosm[k]);
        P.cosm[k] = NULL;
    }
    if (P.file != NULL) {
        NetHttp_FreeBody((char *)P.file, P.fileLen);
        P.file = NULL;
    }
    memset(&P.v, 0, sizeof(P.v));
}

int NetTv_PlayData(const uint8_t **pads, unsigned *blanks, unsigned *frames, unsigned *startFrame, int *fight) {
    if (P.pads == NULL || P.frames == 0) {
        return 0;
    }
    *pads = P.pads;
    *blanks = P.blanks;
    *frames = P.frames;
    *startFrame = P.start;
    *fight = P.fight;
    return 1;
}

unsigned NetTv_PlayOpen(void) {
    return P.open != 0 && P.open < P.start ? P.open : 0;
}

void NetTv_PlayNicks(char nick[4][20]) {
    memcpy(nick, P.nick, sizeof(P.nick));
}

void NetTv_PlaySetDone(int why) {
    P.done = 1;
    P.lastEnd = why;
}
static int tv_done_peek(int *why) {
    *why = P.lastEnd;
    return P.done;
}
int NetTv_PlayDone(void) {
    int d = P.done;
    P.done = 0;
    return d;
}
int NetTv_PlayLastEnd(void) {
    return P.lastEnd;
}

/* ------------------------------------------------------------------ testing: BT3_TEST_TV_FILE=<.bt3tv> plays a file without
   the backend (gs/net.c Port_NetTvTestAsk): the same checks, no download, no cosmetics */
int NetTv_TestLoad(const char *path, unsigned frames, unsigned start, int fight) {
    FILE *f = fopen(path, "rb");
    long n;
    uint8_t *buf;
    int ok;
    if (f == NULL) {
        return 0;
    }
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = (uint8_t *)malloc((size_t)(n > 0 ? n : 1));
    if (buf == NULL || n <= 0 || fread(buf, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        free(buf);
        return 0;
    }
    fclose(f);
    UpdSha256_Hex(buf, (size_t)n, P.sha);
    P.frames = frames;
    P.start = start;
    P.fight = fight;
    ok = play_check(buf, (size_t)n);
    free(buf);
    return ok;
}

/* testing: BT3_TEST_TV_SAVE=<folder>: each hashed fight's file is also written there (fight_<n>.bt3tv + .txt: frames start hash) */
void NetTv_TestSave(int n) {
    const char *dir = getenv("BT3_TEST_TV_SAVE");
    int k;
    if (dir == NULL || dir[0] == '\0') {
        return;
    }
    tv_lock();
    for (k = 0; k < sCur.nf; k++) {
        if (sCur.f[k].n == n) {
            size_t len = 0;
            uint8_t *file = tv_file(&sCur, &sCur.f[k], &len);
            char path[600];
            FILE *f;
            if (file == NULL) {
                break;
            }
            SDL_snprintf(path, sizeof(path), "%s/fight_%d.bt3tv", dir, n);
            f = fopen(path, "wb");
            if (f != NULL) {
                fwrite(file, 1, len, f);
                fclose(f);
            }
            SDL_snprintf(path, sizeof(path), "%s/fight_%d.txt", dir, n);
            f = fopen(path, "wb");
            if (f != NULL) {
                fprintf(f, "%u %u %s %u\n", sCur.f[k].frames, sCur.f[k].start, sCur.f[k].hash, sCur.f[k].open);
                fclose(f);
            }
            mz_free(file);
            fprintf(stderr, "bt3: tv: (test) fight %d's file written (%u bytes)\n", n, (unsigned)len);
            break;
        }
    }
    tv_unlock();
}
