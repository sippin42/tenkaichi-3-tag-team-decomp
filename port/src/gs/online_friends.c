/* (part friends) The player's friends: see online_friends.h. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "json_lite.h"
#include "net_http.h"
#include "net_hub.h"
#include "net_login.h"
#include "online_friends.h"

#define FR_GAP_MS 3000u      /* two list requests at least this far apart (friendsDirty may come in bursts) */
#define FR_PRES_MAX 24       /* friends' presence kept (by nick, from the Hub) */

static SDL_Mutex *sMx;       /* the Hub's hook runs on net_hub.c's thread */
static PortFriends sF;       /* the game's view (game thread) */
static int sListId, sActId;  /* the calls under way */
static int sWantList;        /* a list asked for while one was under way / too soon */
static uint64_t sListAt;     /* when the last list was asked for */
static char sActKind[12], sActNick[20];
/* presence (written by the Hub's thread) */
static struct { char nick[20]; int s; } sPres[FR_PRES_MAX];
static int sPresN, sPresKnown, sDirty, sHooked;
/* notices: incoming request ids already shown; sent nicks that became friends */
static char sSeen[32][28];
static int sSeenN;
static char sAccepted[20];
static int sStatusSent = -1;
/* the end menu's own requests: nick (lower) -> 1 under way / 2 sent / 3 refused */
static struct { char nick[20]; int st; } sEnd[8];

static void lk(void) {
    if (sMx == NULL) {
        sMx = SDL_CreateMutex();
    }
    SDL_LockMutex(sMx);
}
static void ulk(void) {
    SDL_UnlockMutex(sMx);
}
static uint64_t ms(void) {
    return SDL_GetTicks();
}
static void lower(char *dst, const char *src, size_t size) {
    size_t k;
    for (k = 0; src[k] != 0 && k + 1 < size; k++) {
        dst[k] = (char)SDL_tolower((unsigned char)src[k]);
    }
    dst[k] = 0;
}
static int nick_ok(const char *n) {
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
static int id_ok(const char *id) {
    size_t k;
    if (strlen(id) != 24) {
        return 0;
    }
    for (k = 0; k < 24; k++) {
        if (!SDL_isxdigit((unsigned char)id[k])) {
            return 0;
        }
    }
    return 1;
}

/* ---------- the Hub's messages (net_hub.c's thread) ---------- */
static int pres_set(const char *nick, int s) {
    char key[20];
    int k;
    lower(key, nick, sizeof(key));
    for (k = 0; k < sPresN; k++) {
        if (strcmp(sPres[k].nick, key) == 0) {
            sPres[k].s = s;
            return 1;
        }
    }
    if (sPresN < FR_PRES_MAX) {
        SDL_strlcpy(sPres[sPresN].nick, key, sizeof(sPres[sPresN].nick));
        sPres[sPresN++].s = s;
    }
    return 1;
}
static int word_s(const JsonDoc *d, int t) {
    return Json_StrEq(d, t, "match") ? PORT_FR_MATCH : Json_StrEq(d, t, "on") ? PORT_FR_ON : PORT_FR_OFF;
}
static int hub_hook(const char *type, const char *json, int len) {
    JsonDoc d;
    int taken = 1;
    if (strcmp(type, "friends") != 0 && strcmp(type, "friendStatus") != 0 && strcmp(type, "friendsDirty") != 0) {
        return 0;
    }
    memset(&d, 0, sizeof(d));
    if (Json_Parse(&d, json, (size_t)len, 0, 0) != JSON_OK) {
        return 1;
    }
    lk();
    if (strcmp(type, "friendsDirty") == 0) {
        sDirty = 1;
    } else if (strcmp(type, "friendStatus") == 0) {
        char nick[20];
        if (Json_String(&d, Json_Get(&d, 0, "nick"), nick, sizeof(nick)) && nick[0] != 0) {
            pres_set(nick, word_s(&d, Json_Get(&d, 0, "s")));
        }
    } else { /* friends: the connected ones now (the others are offline) */
        int list = Json_Get(&d, 0, "list"), i, n = Json_Count(&d, list);
        sPresN = 0;
        sPresKnown = Json_Bool(&d, Json_Get(&d, 0, "known"), 0);
        for (i = 0; i < n && i < FR_PRES_MAX; i++) {
            int e = Json_At(&d, list, i);
            char nick[20];
            if (Json_String(&d, Json_Get(&d, e, "nick"), nick, sizeof(nick)) && nick[0] != 0) {
                pres_set(nick, word_s(&d, Json_Get(&d, e, "s")));
            }
        }
    }
    ulk();
    Json_Free(&d);
    fprintf(stderr, "bt3: friends: hub: %s\n", type);
    return taken;
}
static void hook_once(void) {
    if (!sHooked) {
        sHooked = 1;
        Port_Hub_SetOtherHook(hub_hook);
    }
}

int Port_Friends_HubText(const char *word, const char *text) {
    return hub_hook(word, text, (int)strlen(text));
}

/* ---------- the backend's routes ---------- */
static int submit(const char *method, const char *path, const char *body, const char *label) {
    NetHttpCall c;
    char why[96];
    int id;
    memset(&c, 0, sizeof(c));
    c.kind = NET_HTTP_API;
    c.method = method;
    c.target = path;
    c.body = body;
    c.auth = 1;
    c.idempotent = strcmp(method, "POST") != 0;
    c.maxBytes = 64 * 1024;
    c.label = label;
    id = NetHttp_Submit(&c, why, sizeof(why));
    if (id == 0) {
        fprintf(stderr, "bt3: friends: %s not asked: %s\n", label, why);
    }
    return id;
}

void Port_Friends_Refresh(void) {
    hook_once();
    if (sListId != 0 || (sListAt != 0 && ms() - sListAt < FR_GAP_MS)) {
        sWantList = 1;
        return;
    }
    sWantList = 0;
    sListAt = ms();
    sListId = submit("GET", "/tagteam/me/friends", NULL, "friends list");
    if (sListId != 0 && sF.state != PORT_FR_READY) {
        sF.state = PORT_FR_LOADING;
    } else if (sListId == 0 && sF.state != PORT_FR_READY) {
        sF.state = PORT_FR_ERROR;
    }
}

static int seen(const char *id) {
    int k;
    for (k = 0; k < sSeenN; k++) {
        if (strcmp(sSeen[k], id) == 0) {
            return 1;
        }
    }
    return 0;
}

static void card(JsonDoc *d, int e, PortFriend *f, int withCard) {
    char r[4];
    int fc;
    memset(f, 0, sizeof(*f));
    f->fav = -1;
    f->presence = PORT_FR_UNKNOWN;
    Json_String(d, Json_Get(d, e, "id"), f->id, sizeof(f->id));
    Json_String(d, Json_Get(d, e, "nick"), f->nick, sizeof(f->nick));
    if (!withCard) {
        return;
    }
    if (Json_String(d, Json_Get(d, e, "rank"), r, sizeof(r)) && r[1] == 0 && r[0] != 0 && strchr("ZSABCD", r[0]) != NULL) {
        f->rank = r[0];
    }
    fc = Json_Get(d, e, "favoriteCharacter");
    if (Json_Type(d, fc) == JSON_OBJECT) {
        int64_t v = Json_IntOr(d, Json_Get(d, fc, "id"), -1);
        f->fav = v >= 0 && v <= 160 ? (int)v : -1;
    }
}

static void take_list(void) {
    NetHttpResult r;
    JsonDoc d;
    PortFriends was = sF;
    int arr, i, n;
    if (sListId == 0) {
        return;
    }
    {
        NetHttpResult p;
        if (NetHttp_Poll(sListId, &p)) {
            sF.waking = p.waking;
        }
    }
    if (!NetHttp_Take(sListId, &r)) {
        return;
    }
    sListId = 0;
    sF.waking = 0;
    memset(&d, 0, sizeof(d));
    if (r.error != NETHTTP_OK || r.status != 200 || r.body == NULL || Json_Parse(&d, r.body, r.len, 0, 0) != JSON_OK ||
        Json_Type(&d, 0) != JSON_OBJECT) {
        fprintf(stderr, "bt3: friends: list: no answer to use (status %d%s%s)\n", r.status, r.why[0] ? ", " : "", r.why);
        if (sF.state != PORT_FR_READY) {
            sF.state = PORT_FR_ERROR;
        }
        NetHttp_ResultFree(&r);
        return;
    }
    sF.nFriends = sF.nIn = sF.nOut = 0;
    arr = Json_Get(&d, 0, "friends");
    for (i = 0, n = Json_Count(&d, arr); i < n && sF.nFriends < PORT_FR_MAX; i++) {
        card(&d, Json_At(&d, arr, i), &sF.friends[sF.nFriends], 1);
        if (nick_ok(sF.friends[sF.nFriends].nick) && id_ok(sF.friends[sF.nFriends].id)) {
            sF.nFriends++;
        }
    }
    arr = Json_Get(&d, 0, "incoming");
    for (i = 0, n = Json_Count(&d, arr); i < n && sF.nIn < PORT_FR_MAX; i++) {
        card(&d, Json_At(&d, arr, i), &sF.in[sF.nIn], 1);
        if (nick_ok(sF.in[sF.nIn].nick) && id_ok(sF.in[sF.nIn].id)) {
            sF.nIn++;
        }
    }
    arr = Json_Get(&d, 0, "outgoing");
    for (i = 0, n = Json_Count(&d, arr); i < n && sF.nOut < PORT_FR_MAX; i++) {
        card(&d, Json_At(&d, arr, i), &sF.out[sF.nOut], 0);
        if (id_ok(sF.out[sF.nOut].id)) {
            sF.nOut++;
        }
    }
    {
        int lim = Json_Get(&d, 0, "limits");
        int64_t a = Json_IntOr(&d, Json_Get(&d, lim, "maxFriends"), 10), b = Json_IntOr(&d, Json_Get(&d, lim, "maxPending"), 10);
        sF.maxFriends = a > 0 && a <= 200 ? (int)a : 10;
        sF.maxPending = b > 0 && b <= 200 ? (int)b : 10;
    }
    sF.state = PORT_FR_READY;
    /* a sent request that is a friend now (it was accepted): said once */
    if (was.state == PORT_FR_READY) {
        int k, j;
        for (k = 0; k < was.nOut; k++) {
            for (j = 0; j < sF.nFriends; j++) {
                if (SDL_strcasecmp(was.out[k].nick, sF.friends[j].nick) == 0) {
                    SDL_strlcpy(sAccepted, sF.friends[j].nick, sizeof(sAccepted));
                }
            }
        }
    }
    fprintf(stderr, "bt3: friends: list: %d friends, %d received, %d sent (limits %d / %d)\n", sF.nFriends, sF.nIn, sF.nOut, sF.maxFriends,
            sF.maxPending);
    Json_Free(&d);
    NetHttp_ResultFree(&r);
}

static void hub_ping(const char *nick) {
    char msg[64];
    if (!nick_ok(nick)) {
        return;
    }
    SDL_snprintf(msg, sizeof(msg), "{\"t\":\"friendPing\",\"nick\":\"%s\"}", nick);
    Port_Hub_SendJson(msg); /* (not connected: refused there, nothing sent; the other one sees it on his next list) */
}

static void end_set(const char *nick, int st) {
    char key[20];
    int k, slot = 0;
    lower(key, nick, sizeof(key));
    for (k = 0; k < 8; k++) {
        if (strcmp(sEnd[k].nick, key) == 0 || sEnd[k].nick[0] == 0) {
            slot = k;
            break;
        }
    }
    SDL_strlcpy(sEnd[slot].nick, key, sizeof(sEnd[slot].nick));
    sEnd[slot].st = st;
}

static void take_act(void) {
    NetHttpResult r;
    if (sActId == 0 || !NetHttp_Take(sActId, &r)) {
        return;
    }
    sActId = 0;
    sF.actCode[0] = 0;
    sF.actStatus = 0;
    if (r.error == NETHTTP_OK && r.status >= 200 && r.status < 300) {
        sF.act = PORT_FR_ACT_DONE;
        if (r.body != NULL && strstr(r.body, "\"accepted\"") != NULL && strcmp(sActKind, "request") == 0) {
            sF.actStatus = 2;
        } else if (strcmp(sActKind, "request") == 0) {
            sF.actStatus = 1;
        }
        hub_ping(sActNick);
        if (strcmp(sActKind, "request") == 0) {
            end_set(sActNick, 2);
        }
    } else {
        sF.act = PORT_FR_ACT_FAILED;
        SDL_strlcpy(sF.actCode, r.code[0] ? r.code : r.error != NETHTTP_OK ? "network" : "error", sizeof(sF.actCode));
        if (strcmp(sActKind, "request") == 0) {
            end_set(sActNick, 3);
        }
    }
    fprintf(stderr, "bt3: friends: %s: %s (status %d%s%s)\n", sActKind, sF.act == PORT_FR_ACT_DONE ? "done" : "failed", r.status,
            sF.actCode[0] ? ", " : "", sF.actCode);
    NetHttp_ResultFree(&r);
    sListAt = 0; /* the list again at once */
    Port_Friends_Refresh();
}

void Port_Friends_Step(void) {
    int dirty;
    take_list();
    take_act();
    lk();
    dirty = sDirty;
    sDirty = 0;
    ulk();
    if (dirty || (sWantList && sListId == 0 && ms() - sListAt >= FR_GAP_MS)) {
        Port_Friends_Refresh();
    }
}

void Port_Friends_Get(PortFriends *out) {
    int k, j;
    *out = sF;
    lk();
    out->hubKnown = sPresKnown;
    for (k = 0; k < out->nFriends; k++) {
        char key[20];
        lower(key, out->friends[k].nick, sizeof(key));
        out->friends[k].presence = sPresKnown ? PORT_FR_OFF : PORT_FR_UNKNOWN;
        for (j = 0; j < sPresN; j++) {
            if (strcmp(sPres[j].nick, key) == 0) {
                out->friends[k].presence = sPres[j].s;
            }
        }
    }
    ulk();
}

void Port_Friends_Forget(void) {
    if (sListId != 0) {
        NetHttp_Cancel(sListId);
    }
    if (sActId != 0) {
        NetHttp_Cancel(sActId);
    }
    sListId = sActId = 0;
    memset(&sF, 0, sizeof(sF));
    memset(sEnd, 0, sizeof(sEnd));
    sSeenN = 0;
    sAccepted[0] = 0;
    sStatusSent = -1;
    lk();
    sPresN = sPresKnown = 0;
    ulk();
}

static int act(const char *kind, const char *method, const char *path, const char *body, const char *nick) {
    if (sActId != 0) {
        return 0;
    }
    sActId = submit(method, path, body, kind);
    if (sActId == 0) {
        return 0;
    }
    SDL_strlcpy(sActKind, kind, sizeof(sActKind));
    SDL_strlcpy(sActNick, nick, sizeof(sActNick));
    SDL_strlcpy(sF.actWhat, kind, sizeof(sF.actWhat));
    SDL_strlcpy(sF.actNick, nick, sizeof(sF.actNick));
    sF.act = PORT_FR_ACT_BUSY;
    sF.actCode[0] = 0;
    return 1;
}

int Port_Friends_Request(const char *nick) {
    char body[64];
    if (!nick_ok(nick)) {
        return 0;
    }
    SDL_snprintf(body, sizeof(body), "{\"nick\":\"%s\"}", nick);
    if (!act("request", "POST", "/tagteam/me/friends/request", body, nick)) {
        return 0;
    }
    end_set(nick, 1);
    return 1;
}
static int act_id(const char *kind, const char *method, const char *fmt, const PortFriend *f) {
    char path[96];
    if (!id_ok(f->id)) {
        return 0;
    }
    SDL_snprintf(path, sizeof(path), fmt, f->id);
    return act(kind, method, path, strcmp(method, "POST") == 0 ? "{}" : NULL, f->nick);
}
int Port_Friends_Accept(int i) {
    return i >= 0 && i < sF.nIn && act_id("accept", "POST", "/tagteam/me/friends/%s/accept", &sF.in[i]);
}
int Port_Friends_Decline(int i) {
    return i >= 0 && i < sF.nIn && act_id("decline", "POST", "/tagteam/me/friends/%s/decline", &sF.in[i]);
}
int Port_Friends_Cancel(int i) {
    return i >= 0 && i < sF.nOut && act_id("cancel", "DELETE", "/tagteam/me/friends/requests/%s", &sF.out[i]);
}
int Port_Friends_Remove(int i) {
    return i >= 0 && i < sF.nFriends && act_id("remove", "DELETE", "/tagteam/me/friends/%s", &sF.friends[i]);
}

int Port_Friends_NoticeNext(void) {
    int k;
    if (sF.state != PORT_FR_READY) {
        return -1;
    }
    for (k = sF.nIn - 1; k >= 0; k--) { /* (the list is newest first: the oldest not shown) */
        if (!seen(sF.in[k].id)) {
            return k;
        }
    }
    return -1;
}
void Port_Friends_NoticeSeen(int i) {
    if (i < 0 || i >= sF.nIn || seen(sF.in[i].id)) {
        return;
    }
    if (sSeenN >= 32) {
        memmove(sSeen[0], sSeen[1], sizeof(sSeen[0]) * 31);
        sSeenN = 31;
    }
    SDL_strlcpy(sSeen[sSeenN++], sF.in[i].id, sizeof(sSeen[0]));
}

int Port_Friends_TakeAccepted(char *nick, int size) {
    if (sAccepted[0] == 0) {
        return 0;
    }
    SDL_strlcpy(nick, sAccepted, (size_t)size);
    sAccepted[0] = 0;
    return 1;
}

int Port_Friends_SentState(const char *nick) {
    char key[20];
    int k;
    lower(key, nick, sizeof(key));
    for (k = 0; k < 8; k++) {
        if (sEnd[k].nick[0] != 0 && strcmp(sEnd[k].nick, key) == 0) {
            return sEnd[k].st;
        }
    }
    return 0;
}

int Port_Friends_CanAdd(const char *nick) {
    PortLoginStatus st;
    int k;
    Port_Login_Status(&st);
    if (st.state != PORT_LOGIN_SIGNED_IN || sF.state != PORT_FR_READY || !nick_ok(nick)) {
        return 0;
    }
    if (SDL_strcasecmp(nick, st.nick) == 0) {
        return 0;
    }
    if (SDL_strncasecmp(nick, "guest-", 6) == 0) { /* (a player without an account: the meeting point's guest-<number>) */
        return 0;
    }
    if (sF.nFriends >= sF.maxFriends || sF.nOut >= sF.maxPending) {
        return 0;
    }
    for (k = 0; k < sF.nFriends; k++) {
        if (SDL_strcasecmp(sF.friends[k].nick, nick) == 0) {
            return 0;
        }
    }
    for (k = 0; k < sF.nOut; k++) {
        if (SDL_strcasecmp(sF.out[k].nick, nick) == 0) {
            return 0;
        }
    }
    return Port_Friends_SentState(nick) == 0;
}

void Port_Friends_HubStatus(int inMatch) {
    PortHubView v;
    hook_once();
    Port_Hub_View(&v);
    if (v.state < PORT_HUB_IDLE || v.state > PORT_HUB_MATCHED) {
        sStatusSent = -1; /* (a new connection starts as "in the menu") */
        return;
    }
    if (sStatusSent < 0) {
        sStatusSent = 0;
    }
    if (inMatch != sStatusSent) {
        if (Port_Hub_SendJson(inMatch ? "{\"t\":\"status\",\"s\":\"match\"}" : "{\"t\":\"status\",\"s\":\"menu\"}")) {
            sStatusSent = inMatch;
            fprintf(stderr, "bt3: friends: status %s sent\n", inMatch ? "match" : "menu");
        }
    }
}
