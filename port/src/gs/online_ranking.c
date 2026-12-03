/* (part menus12) Ranked > Ranking's data: see online_ranking.h. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "json_lite.h"
#include "net_http.h"
#include "online_ranking.h"

#define RK_KEEP_MS (60 * 1000)
#define RK_CAP 20                   /* calls ... */
#define RK_CAP_MS (5 * 60 * 1000)   /* ... in this time */
#define RK_TOP_PAGES 10

typedef struct {
    uint64_t at; /* when it came (0 never) */
    int n;
    PortRankRow rows[PORT_RK_PAGE];
} RkPage;

static RkPage sTop[RK_TOP_PAGES];
static PortRanking sRk = { PORT_RK_NONE, 0, -1 };
static uint64_t sAroundAt;
static int sCallId, sCallWhat = -1; /* the call under way: 0..9 a page of the top 100, 100 "your top" */
static int sWantTop = -1, sWantAround;
static uint64_t sCalls[RK_CAP];
/* (part rachajuego13, the owner: "10 fps with the Top 10 open") after a call that gave nothing (401, 5xx, no answer) that kind of
   call (0 the top 100's pages, 1 your top) is not asked again before RK_BACK_MS x 2^(n-1), at most RK_BACK_MAX_MS; the Top 10
   asks once a frame, so without this a refused page was asked again at once, 20 times, then "too many calls" was written
   to the log on every frame. Hiding and showing the Top 10 (or opening Ranking) asks again at once (Port_Ranking_Retry). */
static uint64_t rk_ms(void);
#define RK_BACK_MS (5 * 1000)
#define RK_BACK_MAX_MS (5 * 60 * 1000)
static uint64_t sFailUntil[2];
static int sFailN[2], sCapSaid;
static void rk_failed(int kind) {
    uint64_t back = RK_BACK_MS;
    int k;
    sFailN[kind]++;
    for (k = 1; k < sFailN[kind] && back < RK_BACK_MAX_MS; k++) {
        back *= 2;
    }
    back = back > RK_BACK_MAX_MS ? RK_BACK_MAX_MS : back;
    sFailUntil[kind] = rk_ms() + back;
    fprintf(stderr, "bt3: online menu: ranking: not asked again for %u s (failure %d in a row)\n", (unsigned)(back / 1000), sFailN[kind]);
}
void Port_Ranking_Retry(void) {
    sFailUntil[0] = sFailUntil[1] = 0;
}

static uint64_t rk_ms(void) {
    uint64_t t = SDL_GetTicks();
    return t == 0 ? 1 : t;
}

static int rk_room(void) {
    uint64_t now = rk_ms();
    int k, used = 0;
    for (k = 0; k < RK_CAP; k++) {
        if (sCalls[k] != 0 && now - sCalls[k] < RK_CAP_MS) {
            used++;
        }
    }
    return used < RK_CAP;
}

static void rk_count(void) {
    int k, old = 0;
    for (k = 1; k < RK_CAP; k++) {
        if (sCalls[k] < sCalls[old]) {
            old = k;
        }
    }
    sCalls[old] = rk_ms();
}

static void rk_row(const JsonDoc *d, int t, PortRankRow *r) {
    char rank[4];
    int f = Json_Get(d, t, "favoriteCharacter");
    int64_t v = -1;
    memset(r, 0, sizeof(*r));
    r->pos = (int)Json_IntOr(d, Json_Get(d, t, "position"), 0);
    r->points = (int)Json_IntOr(d, Json_Get(d, t, "points"), 0);
    if (Json_String(d, Json_Get(d, t, "rank"), rank, sizeof(rank)) && rank[0] != 0 && rank[1] == 0 && strchr("ZSABCD", rank[0]) != NULL) {
        r->rank = rank[0];
    }
    if (Json_Type(d, f) == JSON_OBJECT) {
        v = Json_IntOr(d, Json_Get(d, f, "id"), -1);
    } else if (Json_Type(d, f) == JSON_NUMBER) {
        v = Json_IntOr(d, f, -1);
    }
    r->fav = v >= 0 && v <= 160 ? (int)v : -1;
    r->me = Json_Bool(d, Json_Get(d, t, "me"), 0);
    if (!Json_String(d, Json_Get(d, t, "nick"), r->nick, sizeof(r->nick))) {
        r->nick[0] = 0;
    }
}

static void rk_submit(int what) {
    NetHttpCall c;
    char path[96], why[96];
    memset(&c, 0, sizeof(c));
    if (what == 100) {
        SDL_snprintf(path, sizeof(path), "/tagteam/me/ranking/around?span=10");
        c.auth = 1;
        c.label = "ranking: your top";
    } else {
        SDL_snprintf(path, sizeof(path), "/tagteam/public/ranking?page=%d&pageSize=%d", what + 1, PORT_RK_PAGE);
        c.auth = 0; /* (public: never with the player's token) */
        c.label = "ranking: a page of the top 100";
    }
    c.kind = NET_HTTP_API;
    c.method = "GET";
    c.target = path;
    c.idempotent = 1;
    c.maxBytes = 64 * 1024;
    sCallId = NetHttp_Submit(&c, why, sizeof(why));
    rk_count();
    if (sCallId == 0) {
        fprintf(stderr, "bt3: online menu: %s not asked: %s\n", c.label, why);
        if (what == 100) {
            sRk.aState = PORT_RK_ERROR;
        } else {
            sRk.state = PORT_RK_ERROR;
        }
        rk_failed(what == 100);
        return;
    }
    sCapSaid = 0;
    sCallWhat = what;
    fprintf(stderr, "bt3: online menu: %s asked for (%s)\n", c.label, what == 100 ? "around" : "page");
}

/* the next call, if one is needed and allowed */
static void rk_next(void) {
    uint64_t now = rk_ms();
    if (sCallId != 0) {
        return;
    }
    if (sWantAround && (sAroundAt == 0 || now - sAroundAt >= RK_KEEP_MS)) {
        if (!rk_room()) {
            sRk.aState = sAroundAt != 0 ? PORT_RK_READY : PORT_RK_ERROR;
            sWantAround = 0;
            if (!sCapSaid) { /* (said once, not on every frame) */
                sCapSaid = 1;
                fprintf(stderr, "bt3: online menu: ranking: too many calls lately, not asked\n");
            }
            return;
        }
        sWantAround = 0;
        rk_submit(100);
        return;
    }
    sWantAround = 0;
    if (sWantTop >= 0) {
        int p = sWantTop;
        sWantTop = -1; /* (Port_Ranking_Top asks only for a page it does not keep) */
        if (!rk_room()) {
            sRk.state = sTop[p].at != 0 ? PORT_RK_READY : PORT_RK_ERROR;
            if (!sCapSaid) {
                sCapSaid = 1;
                fprintf(stderr, "bt3: online menu: ranking: too many calls lately, not asked\n");
            }
            return;
        }
        rk_submit(p);
    }
}

void Port_Ranking_Top(int page, int keepS) {
    uint64_t keep = (uint64_t)(keepS > 60 ? keepS : 60) * 1000u;
    if (page < 0 || page >= RK_TOP_PAGES) {
        return;
    }
    sRk.page = page;
    if (sTop[page].at != 0) {
        sRk.state = PORT_RK_READY;
        if (rk_ms() - sTop[page].at < keep) {
            return;
        }
    } else if (sCallWhat != page && rk_ms() < sFailUntil[0]) { /* (part rachajuego13) failed a moment ago: wait */
        sRk.state = PORT_RK_ERROR;
        return;
    } else {
        sRk.state = PORT_RK_LOADING;
    }
    if (rk_ms() < sFailUntil[0]) {
        return;
    }
    if (sCallWhat != page) {
        sWantTop = page;
    }
    rk_next();
}

void Port_Ranking_Around(void) {
    if (sAroundAt != 0) {
        sRk.aState = PORT_RK_READY;
        if (rk_ms() - sAroundAt < RK_KEEP_MS) {
            return;
        }
    } else if (sCallWhat != 100 && rk_ms() < sFailUntil[1]) { /* (part rachajuego13) */
        sRk.aState = PORT_RK_ERROR;
        return;
    } else {
        sRk.aState = PORT_RK_LOADING;
    }
    if (rk_ms() < sFailUntil[1]) {
        return;
    }
    if (sCallWhat != 100) {
        sWantAround = 1;
    }
    rk_next();
}

void Port_Ranking_Step(void) {
    NetHttpResult r, p;
    JsonDoc d;
    int what = sCallWhat, ok;
    if (sCallId == 0) {
        rk_next();
        return;
    }
    if (NetHttp_Poll(sCallId, &p)) {
        sRk.waking = p.waking;
    }
    if (!NetHttp_Take(sCallId, &r)) {
        return;
    }
    sCallId = 0;
    sCallWhat = -1;
    sRk.waking = 0;
    memset(&d, 0, sizeof(d));
    ok = r.error == NETHTTP_OK && r.status == 200 && r.body != NULL && Json_Parse(&d, r.body, r.len, 0, 0) == JSON_OK &&
         Json_Type(&d, 0) == JSON_OBJECT;
    if (!ok) {
        fprintf(stderr, "bt3: online menu: ranking: no answer to use (status %d%s%s)\n", r.status, r.why[0] ? ", " : "", r.why);
        rk_failed(what == 100); /* (part rachajuego13) */
        if (what == 100) {
            sRk.aState = sAroundAt != 0 ? PORT_RK_READY : PORT_RK_ERROR;
        } else if (what >= 0 && what == sRk.page) {
            sRk.state = sTop[what].at != 0 ? PORT_RK_READY : PORT_RK_ERROR;
        }
    } else {
        int items = Json_Get(&d, 0, "items"), k, n = Json_Count(&d, items);
        int64_t total = Json_IntOr(&d, Json_Get(&d, 0, "total"), -1);
        if (total >= 0) {
            sRk.total = (int)total;
        }
        sFailN[what == 100] = 0; /* (part rachajuego13) */
        sFailUntil[what == 100] = 0;
        if (what == 100) {
            sRk.eligible = Json_Bool(&d, Json_Get(&d, 0, "eligible"), 0);
            sRk.myPos = (int)Json_IntOr(&d, Json_Get(&d, 0, "position"), 0);
            sRk.mySeason = (int)Json_IntOr(&d, Json_Get(&d, 0, "rankedPlayedSeason"), 0);
            sRk.minMatches = (int)Json_IntOr(&d, Json_Get(&d, 0, "minRankedMatches"), 5);
            sRk.an = 0;
            for (k = 0; k < n && sRk.an < PORT_RK_AROUND; k++) {
                rk_row(&d, Json_At(&d, items, k), &sRk.around[sRk.an++]);
            }
            sAroundAt = rk_ms();
            sRk.aState = PORT_RK_READY;
            fprintf(stderr, "bt3: online menu: ranking: your top: in it %d, place %d, %d rows, %d in the ranking\n", sRk.eligible, sRk.myPos,
                    sRk.an, sRk.total);
        } else if (what >= 0 && what < RK_TOP_PAGES) {
            RkPage *pg = &sTop[what];
            pg->n = 0;
            for (k = 0; k < n && pg->n < PORT_RK_PAGE; k++) {
                rk_row(&d, Json_At(&d, items, k), &pg->rows[pg->n++]);
            }
            pg->at = rk_ms();
            if (what == sRk.page) {
                sRk.state = PORT_RK_READY;
            }
            fprintf(stderr, "bt3: online menu: ranking: page %d of the top 100: %d rows, %d in the ranking\n", what + 1, pg->n, sRk.total);
        }
        Json_Free(&d);
    }
    NetHttp_ResultFree(&r);
    rk_next();
}

static int rk_same(const char *a, const char *b) {
    return a != NULL && b != NULL && a[0] != 0 && SDL_strcasecmp(a, b) == 0;
}

void Port_Ranking_Get(PortRanking *out, const char *myNick) {
    int k;
    *out = sRk;
    out->n = sTop[sRk.page].n;
    memcpy(out->rows, sTop[sRk.page].rows, sizeof(out->rows));
    for (k = 0; k < out->n; k++) {
        out->rows[k].me = out->rows[k].me || rk_same(out->rows[k].nick, myNick);
    }
    for (k = 0; k < out->an; k++) {
        out->around[k].me = out->around[k].me || rk_same(out->around[k].nick, myNick);
    }
}

void Port_Ranking_Forget(void) {
    if (sCallId != 0) {
        NetHttp_Cancel(sCallId);
    }
    sCallId = 0;
    sCallWhat = sWantTop = -1;
    sWantAround = 0;
    memset(sTop, 0, sizeof(sTop));
    memset(&sRk, 0, sizeof(sRk));
    sRk.total = -1;
    sAroundAt = 0;
    sFailUntil[0] = sFailUntil[1] = 0; /* (part rachajuego13) */
    sFailN[0] = sFailN[1] = 0;
}

/* (the first page's Top 10, the approved mock's part 290m: a small file of its own, so the launchers' copies of the
   settings file never undo it) */
int Port_Ranking_Top10Pref(int set) {
    static int known = -1;
    char path[512];
    const char *root = (getenv)("BT3_SAVES") != NULL ? (getenv)("BT3_SAVES") : "saves"; /* (the C library's: a session changes it) */
    FILE *f;
    SDL_snprintf(path, sizeof(path), "%s/online_top10.txt", root);
    if (set < 0) {
        if (known < 0) {
            int c = -1;
            f = fopen(path, "rb");
            if (f != NULL) {
                c = fgetc(f);
                fclose(f);
            }
            known = c == '0' ? 0 : 1;
        }
        return known;
    }
    known = set != 0;
    f = fopen(path, "wb");
    if (f != NULL) {
        fputc(known ? '1' : '0', f);
        fputc('\n', f);
        fclose(f);
    } else {
        fprintf(stderr, "bt3: online menu: the Top 10's choice could not be kept (%s)\n", path);
    }
    return known;
}
