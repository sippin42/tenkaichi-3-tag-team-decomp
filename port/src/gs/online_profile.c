/* (part R2) The signed-in player's own numbers for the online menu: see online_profile.h. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "json_lite.h"
#include "net_http.h"
#include "online_profile.h"

static PortOnlineProfile sProf = { PORT_OPROF_NONE, 0, "", 0, 0, -1, -1, 0, 0 };
static int sMeId, sWalletId; /* the calls under way (0 none) */

static void forget_calls(void) {
    if (sMeId != 0) {
        NetHttp_Cancel(sMeId);
    }
    if (sWalletId != 0) {
        NetHttp_Cancel(sWalletId);
    }
    sMeId = sWalletId = 0;
}

static int submit(const char *path, const char *label) {
    NetHttpCall c;
    char why[96];
    int id;
    memset(&c, 0, sizeof(c));
    c.kind = NET_HTTP_API;
    c.method = "GET";
    c.target = path;
    c.auth = 1;
    c.idempotent = 1;
    c.maxBytes = 64 * 1024;
    c.label = label;
    id = NetHttp_Submit(&c, why, sizeof(why));
    if (id == 0) {
        fprintf(stderr, "bt3: online menu: %s not asked: %s\n", label, why);
    }
    return id;
}

void Port_OnlineProfile_Ask(void) {
    forget_calls();
    sMeId = submit("/tagteam/auth/me", "profile /me");
    sWalletId = submit("/tagteam/me/wallet", "profile wallet");
    if (sMeId != 0) {
        sProf.state = sProf.state == PORT_OPROF_READY ? PORT_OPROF_READY : PORT_OPROF_LOADING;
    } else if (sProf.state != PORT_OPROF_READY) {
        sProf.state = PORT_OPROF_ERROR;
    }
    fprintf(stderr, "bt3: online menu: the profile is asked for\n");
}

/* One finished call: 1 = its body parsed into `d` (Json_Free it), 0 = not usable (said in the log). */
static int take(int id, const char *label, JsonDoc *d, NetHttpResult *r) {
    if (!NetHttp_Take(id, r)) {
        return -1; /* (not finished) */
    }
    if (r->error != NETHTTP_OK || r->status != 200 || r->body == NULL ||
        Json_Parse(d, r->body, r->len, 0, 0) != JSON_OK || Json_Type(d, 0) != JSON_OBJECT) {
        fprintf(stderr, "bt3: online menu: %s: no answer to use (status %d%s%s%s%s)\n", label, r->status, r->why[0] ? ", " : "",
                r->why, r->code[0] ? ", " : "", r->code);
        return 0;
    }
    return 1;
}

void Port_OnlineProfile_Step(void) {
    JsonDoc d;
    NetHttpResult r;
    int got;

    if (sMeId != 0) {
        NetHttpResult p;
        if (NetHttp_Poll(sMeId, &p)) {
            sProf.waking = p.waking;
        }
        memset(&r, 0, sizeof(r));
        memset(&d, 0, sizeof(d));
        got = take(sMeId, "profile /me", &d, &r);
        if (got >= 0) {
            sMeId = 0;
            sProf.waking = 0;
            if (got == 1) {
                char rank[4];
                int64_t v;
                Json_String(&d, Json_Get(&d, 0, "nick"), sProf.nick, sizeof(sProf.nick));
                sProf.points = (int)Json_IntOr(&d, Json_Get(&d, 0, "points"), 0);
                sProf.rank = 0;
                if (Json_String(&d, Json_Get(&d, 0, "rank"), rank, sizeof(rank)) && rank[1] == 0 && strchr("ZSABCD", rank[0]) != NULL &&
                    rank[0] != 0) {
                    sProf.rank = rank[0];
                }
                v = Json_IntOr(&d, Json_Get(&d, 0, "favoriteCharacter"), -1);
                sProf.favChara = v >= 0 && v <= 160 ? (int)v : -1;
                v = Json_IntOr(&d, Json_Get(&d, 0, "favoriteMap"), -1);
                sProf.favMap = v >= 0 && v <= 34 ? (int)v : -1;
                sProf.state = PORT_OPROF_READY;
                fprintf(stderr, "bt3: online menu: profile: %s, %d points, rank %c, favourite %d, map %d\n", sProf.nick, sProf.points,
                        sProf.rank ? sProf.rank : '-', sProf.favChara, sProf.favMap);
                Json_Free(&d);
            } else if (sProf.state != PORT_OPROF_READY) {
                sProf.state = PORT_OPROF_ERROR;
            }
            NetHttp_ResultFree(&r);
        }
    }
    if (sWalletId != 0) {
        memset(&r, 0, sizeof(r));
        memset(&d, 0, sizeof(d));
        got = take(sWalletId, "profile wallet", &d, &r);
        if (got >= 0) {
            sWalletId = 0;
            if (got == 1) {
                int64_t v;
                if (Json_Int(&d, Json_Get(&d, 0, "balance"), &v) && v >= 0 && v < 1000000000) {
                    sProf.zeni = (int)v;
                    sProf.hasZeni = 1;
                    fprintf(stderr, "bt3: online menu: wallet: %d Zeni\n", sProf.zeni);
                }
                Json_Free(&d);
            }
            NetHttp_ResultFree(&r);
        }
    }
}

void Port_OnlineProfile_Get(PortOnlineProfile *out) {
    *out = sProf;
}

void Port_OnlineProfile_Forget(void) {
    forget_calls();
    memset(&sProf, 0, sizeof(sProf));
    sProf.state = PORT_OPROF_NONE;
    sProf.favChara = sProf.favMap = -1;
}

/* ---------- (part R6b) the group partner's favourite (his public profile: online_profile.h) ---------- */
enum { MATE_ASKING = 1, MATE_KNOWN = 2, MATE_FAILED = 3 };
#define MATE_SLOTS 8
#define MATE_KEEP_MS (10 * 60 * 1000)
#define MATE_RETRY_MS (20 * 1000)
#define MATE_TRIES 3                    /* the first call + 2 more after no answer */
#define MATE_CAP 6                      /* calls ... */
#define MATE_CAP_MS (10 * 60 * 1000)    /* ... in this time */
typedef struct {
    char nick[20]; /* lower case ("" = free) */
    int state, fav, tries;
    uint64_t at;   /* when it was known / when it failed (ms) */
} MateSlot;
static MateSlot sMate[MATE_SLOTS];
static int sMateId, sMateSlot = -1;     /* the call under way (one at a time) and its slot */
static uint64_t sMateCalls[MATE_CAP];  /* when the last MATE_CAP calls were made (ms; 0 none) */

static uint64_t mate_ms(void) {
    return SDL_GetTicks();
}

/* 3 to 16 letters / digits / _ / - (ONLINE_DECISIONS 21): nothing else is ever put into the path */
static int mate_nick_ok(const char *n) {
    size_t k, len = strlen(n);
    if (len < 3 || len > 16) {
        return 0;
    }
    for (k = 0; k < len; k++) {
        char c = n[k];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return 0;
        }
    }
    return 1;
}

static void mate_take(void) {
    NetHttpResult r;
    JsonDoc d;
    MateSlot *m;
    if (sMateId == 0 || !NetHttp_Take(sMateId, &r)) {
        return;
    }
    sMateId = 0;
    m = sMateSlot >= 0 ? &sMate[sMateSlot] : NULL;
    sMateSlot = -1;
    memset(&d, 0, sizeof(d));
    if (m != NULL && r.error == NETHTTP_OK && r.status == 404) { /* no such player (or deleted): no model */
        m->state = MATE_KNOWN;
        m->fav = -1;
        m->at = mate_ms();
        fprintf(stderr, "bt3: online menu: partner's profile: none (404)\n");
    } else if (m != NULL && r.error == NETHTTP_OK && r.status == 200 && r.body != NULL &&
               Json_Parse(&d, r.body, r.len, 0, 0) == JSON_OK && Json_Type(&d, 0) == JSON_OBJECT) {
        int f = Json_Get(&d, 0, "favoriteCharacter");
        int64_t v = -1;
        if (Json_Type(&d, f) == JSON_OBJECT) {
            v = Json_IntOr(&d, Json_Get(&d, f, "id"), -1);
        } else if (Json_Type(&d, f) == JSON_NUMBER) {
            v = Json_IntOr(&d, f, -1);
        }
        m->state = MATE_KNOWN;
        m->fav = v >= 0 && v <= 160 ? (int)v : -1;
        m->at = mate_ms();
        fprintf(stderr, "bt3: online menu: partner's profile: favourite %d\n", m->fav);
    } else if (m != NULL) {
        m->state = MATE_FAILED; /* (the last known favourite, if any, stays) */
        m->at = mate_ms();
        fprintf(stderr, "bt3: online menu: partner's profile: no answer to use (status %d%s%s), try %d of %d\n", r.status,
                r.why[0] ? ", " : "", r.why, m->tries, MATE_TRIES);
    }
    Json_Free(&d);
    NetHttp_ResultFree(&r);
}

int Port_OnlineProfile_MateFav(const char *nick) {
    char key[20];
    uint64_t now = mate_ms();
    int k, slot = -1, oldest = -1, used = 0;
    MateSlot *m;

    mate_take();
    if (nick == NULL || !mate_nick_ok(nick)) {
        return -1;
    }
    for (k = 0; nick[k] != 0 && k < (int)sizeof(key) - 1; k++) {
        key[k] = (char)SDL_tolower((unsigned char)nick[k]);
    }
    key[k] = 0;
    for (k = 0; k < MATE_SLOTS; k++) {
        if (sMate[k].nick[0] != 0 && strcmp(sMate[k].nick, key) == 0) {
            slot = k;
            break;
        }
        /* (a free slot, else the oldest; never the one of the call under way) */
        if (k != sMateSlot &&
            (oldest < 0 || sMate[k].nick[0] == 0 || (sMate[oldest].nick[0] != 0 && sMate[k].at < sMate[oldest].at))) {
            oldest = k;
        }
    }
    if (slot < 0) {
        if (oldest < 0) {
            return -1;
        }
        slot = oldest;
        memset(&sMate[slot], 0, sizeof(sMate[slot]));
        SDL_strlcpy(sMate[slot].nick, key, sizeof(sMate[slot].nick));
        sMate[slot].fav = -1;
        sMate[slot].state = MATE_FAILED; /* (not asked yet: tries 0) */
    }
    m = &sMate[slot];
    /* m->fav is the last known favourite (-1 none / not known): kept while it is asked again or a call fails */
    if (m->state == MATE_ASKING || sMateId != 0) {
        return m->fav; /* (one call at a time: this one is asked once the call under way ends) */
    }
    if (m->state == MATE_KNOWN && now - m->at < MATE_KEEP_MS) {
        return m->fav;
    }
    if (m->state == MATE_FAILED && m->tries > 0 && (m->tries >= MATE_TRIES || now - m->at < MATE_RETRY_MS)) {
        return m->fav;
    }
    if (m->state == MATE_KNOWN) { /* known 10 minutes ago: asked again (its favourite stays shown meanwhile) */
        m->tries = 0;
    }
    for (k = 0; k < MATE_CAP; k++) {
        if (sMateCalls[k] != 0 && now - sMateCalls[k] < MATE_CAP_MS) {
            used++;
        }
    }
    if (used >= MATE_CAP) {
        return m->fav;
    }
    {
        NetHttpCall c;
        char path[64], why[96];
        memset(&c, 0, sizeof(c));
        SDL_snprintf(path, sizeof(path), "/tagteam/public/players/%s", key);
        c.kind = NET_HTTP_API;
        c.method = "GET";
        c.target = path;
        c.auth = 0; /* (public: never with the player's token) */
        c.idempotent = 1;
        c.maxBytes = 256 * 1024;
        c.wakeBudgetMs = 30 * 1000; /* (the service is awake by then: the account's own /me came first) */
        c.label = "partner's public profile";
        sMateId = NetHttp_Submit(&c, why, sizeof(why));
        for (k = 1; k < MATE_CAP; k++) { /* (the oldest of the last calls' times to [0], then this one there) */
            if (sMateCalls[k] < sMateCalls[0]) {
                uint64_t t = sMateCalls[0];
                sMateCalls[0] = sMateCalls[k];
                sMateCalls[k] = t;
            }
        }
        sMateCalls[0] = now == 0 ? 1 : now;
        m->tries++;
        m->at = now;
        if (sMateId == 0) {
            m->state = MATE_FAILED;
            fprintf(stderr, "bt3: online menu: partner's profile not asked: %s\n", why);
        } else {
            m->state = MATE_ASKING;
            sMateSlot = slot;
            fprintf(stderr, "bt3: online menu: partner's profile is asked for (try %d)\n", m->tries);
        }
    }
    return m->fav;
}

/* "<scheme>127.0.0.1:<port>" and nothing after the port (not "127.0.0.1:8841.evil.example") */
static int local_origin(const char *u, const char *scheme) {
    size_t n = strlen(scheme), d;
    if (u == NULL || strncmp(u, scheme, n) != 0 || strncmp(u + n, "127.0.0.1:", 10) != 0) {
        return 0;
    }
    u += n + 10;
    d = strspn(u, "0123456789");
    return d >= 1 && d <= 5 && u[0] != '0' && (u[d] == '\0' || (u[d] == '/' && u[d + 1] == '\0'));
}

int Port_OnlineProfile_TestLocal(void) {
    /* (part R6) the menu connects to the Hub too (BT3_RELAY_URL): a test needs both local */
    return local_origin(SDL_getenv("BT3_BACKEND_URL"), "http://") && local_origin(SDL_getenv("BT3_RELAY_URL"), "ws://");
}

int Port_OnlineProfile_TestScript(char *out, int max) {
    const char *s = SDL_getenv("BT3_OM_SCRIPT");
    if (s == NULL || s[0] == 0 || max <= 0) {
        return 0;
    }
    SDL_strlcpy(out, s, (size_t)max);
    return 1;
}

void Port_OnlineProfile_TestEnd(int code) {
    fprintf(stderr, "bt3: online menu: test script: end (exit %d)\n", code);
    fflush(stderr);
    fflush(stdout);
    exit(code);
}

void Port_OnlineProfile_TestSay(const char *what, int n) {
    fprintf(stderr, "bt3: online menu: %s %d\n", what, n);
    fflush(stderr);
}
