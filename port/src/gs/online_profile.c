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
