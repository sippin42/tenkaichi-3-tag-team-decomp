/* (part R3) The client of the matchmaker's Hub (the Worker's /v1/hub, tools/relay/PROTOCOL.md section 10): see net_hub.h.
 *
 * Threads: the game's thread calls the API (it only reads / writes H under H.m and queues messages); this file's own
 * thread (hub_thread) holds the WebSocket (gs/net_relay4.c Relay4_Ws*), sends hello and what was queued, reads every
 * message, keeps the state and queues the events for the game's thread. Nothing blocks the game's thread.
 *
 * Costs (the owner's rule: Cloudflare charges by use): one connection; the messages the Hub counts are hello + one per
 * thing the player does (search, cancel, accept, decline); "ping" only after 60 s without any message (Cloudflare
 * answers it without waking the Hub); at most PORT_HUB_OUT_N messages in 10 s whatever is asked; reconnections with an
 * exponential wait and a cap (net_hub.h), none after a refusal that would only repeat. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "json_lite.h"
#include "net_relay4.h"
#include "net_login.h"
#include "net_hub.h"
#include "net_cosm.h" /* (part menus12, B) the group partner's cosmetics */

extern int Port_DataFingerprint(unsigned long long *out); /* plat_fprint.c: 1 = known */
extern int Port_DataFingerprintNeed(void);
extern int Port_NetMenuSessionAsk(void); /* gs/net.c (part R4's test steps room / roomleave: the menu's session) */
extern int Port_NetSessionsEnded(void);
extern int Port_NetMenuLastLeave(void);

#define HUB_PATH "/v1/hub"
enum { HUB_JTOKS = 768, HUB_DEPTH = 12, HUB_EVENTS = 64, HUB_OUTQ = 16 };
#define PING_IDLE_NS 60000000000ull     /* a "ping" after 60 s without any message (PROTOCOL.md 1 and 10) */
#define PONG_WAIT_NS 30000000000ull     /* no "pong" in 30 s: the line is dead */
#define WELCOME_WAIT_NS 130000000000ull /* hello within 30 s + the backend's 90 s of waking + a margin */
#define RESTORE_WAIT_NS 3000000000ull   /* after a reconnection during a search: its queued / found comes with the welcome */
#define OUT_WINDOW_NS 10000000000ull
#define BACKOFF_FIRST_MS 1000
#define BACKOFF_MAX_MS 30000
#define LIVED_NS 60000000000ull        /* a connection that lasted this long starts a new series of attempts */

static uint64_t now_ns(void) {
    return SDL_GetTicksNS();
}

static struct {
    SDL_Mutex *m;
    volatile int alive; /* the thread runs */
    int stop;
    char origin[300];
    char token[4200]; /* (a given token: wiped when the thread ends; never logged) */
    int ownToken;
    PortHubView v;
    int welcomed;
    int lookSent, lookC, lookCos, lookDmg; /* (part menus12, B) the look last told the Hub (this connection) */
    char key[40];         /* the open Match found's key */
    int hasSince;
    int64_t since;        /* the Hub's since (its clock, ms) */
    int64_t offsetMs;     /* the Hub's clock - this one's (ms), from the welcome */
    uint64_t foundUntilNs;
    uint64_t restoreNs;
    int prevState;        /* the state when the last connection was lost */
    char lastFatal[32];   /* the last fatal error's code of this connection */
    PortHubEvent ev[HUB_EVENTS];
    int evHead, evN, evLost;
    char *out[HUB_OUTQ];
    int outN;
    uint64_t sentNs[PORT_HUB_OUT_N]; /* when the last PORT_HUB_OUT_N messages were queued (the cap) */
    int sentAt;
    PortHubOtherHook hook;
    /* (part R6) the group and the invitations (PortHubParty; the clocks and ids kept here, never shown) */
    PortHubParty P;
    int guest;                       /* the welcome said ranked "guest": no account (no invitations) */
    char outId[24];                  /* our open invitation's id */
    char lostOutId[24];              /* the one a reconnection cancelled here (the Hub may still have it: its answer is taken) */
    uint64_t outUntilNs;             /* PENDING: when the Hub's 60 s end */
    uint64_t invAtNs[PORT_HUB_INVITES_PER_MIN]; /* when the last invitations were sent (the per-minute cap) */
    int invAt;
    struct { char key[48]; uint64_t untilNs; } said_no[8]; /* nicks that said no lately (the 5 min) */
    char inId[PORT_HUB_INVITES_IN][24];
    uint64_t inUntilNs[PORT_HUB_INVITES_IN];
    uint64_t partyRestoreNs;         /* a reconnection with a group: its "party" should come within 3 s */
} H;

static void h_lock(void) {
    SDL_LockMutex(H.m);
}
static void h_unlock(void) {
    SDL_UnlockMutex(H.m);
}
static int64_t local_ms(void) {
    return (int64_t)(SDL_GetTicksNS() / 1000000ull);
}

/* ---- events (under H.m) ---- */
static PortHubEvent *ev_new(int kind) {
    PortHubEvent *e;
    if (H.evN == HUB_EVENTS) { /* (nobody read them: the oldest goes) */
        H.evHead = (H.evHead + 1) % HUB_EVENTS;
        H.evN--;
        H.evLost++;
    }
    e = &H.ev[(H.evHead + H.evN) % HUB_EVENTS];
    H.evN++;
    memset(e, 0, sizeof(*e));
    e->kind = kind;
    return e;
}
static void ev_word(int kind, const char *word, int local) {
    PortHubEvent *e = ev_new(kind);
    SDL_strlcpy(e->word, word, sizeof(e->word));
    e->local = local;
}
static void local_error(const char *word) {
    ev_word(PORT_HUB_EV_ERROR, word, 1);
    fprintf(stderr, "bt3: hub: not sent: %s\n", word);
}

/* ---- the send cap (under H.m): PORT_HUB_OUT_N messages in 10 s ---- */
static int out_room(void) {
    uint64_t oldest = H.sentNs[H.sentAt];
    return oldest == 0 || now_ns() - oldest >= OUT_WINDOW_NS;
}
static void out_mark(void) {
    H.sentNs[H.sentAt] = now_ns();
    H.sentAt = (H.sentAt + 1) % PORT_HUB_OUT_N;
}
/* A message for the thread to send (under H.m). 1 = queued. */
static int out_queue(const char *json) {
    size_t n = strlen(json);
    if (!H.alive || !H.welcomed) {
        local_error("not_connected");
        return 0;
    }
    if (n == 0 || n > PORT_HUB_OUT_MAX) {
        local_error("too_big");
        return 0;
    }
    if (!out_room() || H.outN >= HUB_OUTQ) {
        local_error("out_rate");
        return 0;
    }
    H.out[H.outN++] = SDL_strdup(json);
    out_mark();
    return 1;
}

/* ---- small readers ---- */
static int mode_of(const JsonDoc *d, int t) {
    return Json_StrEq(d, t, "ranked") ? PORT_HUB_MODE_RANKED : Json_StrEq(d, t, "quick") ? PORT_HUB_MODE_QUICK : PORT_HUB_MODE_NONE;
}
static int nm_of(const JsonDoc *d, int t) {
    return Json_StrEq(d, t, "on") ? PORT_HUB_NM_ON : Json_StrEq(d, t, "off") ? PORT_HUB_NM_OFF : PORT_HUB_NM_ANY;
}
static int int_of(const JsonDoc *d, int t, int def, int lo, int hi) {
    int64_t v;
    if (!Json_Int(d, t, &v) || v < lo || v > hi) {
        return def;
    }
    return (int)v;
}
static int hex_ok(const char *s, size_t len) {
    size_t i;
    if (strlen(s) != len) {
        return 0;
    }
    for (i = 0; i < len; i++) {
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f') || (s[i] >= 'A' && s[i] <= 'F'))) {
            return 0;
        }
    }
    return 1;
}
static const char *mode_name(int m) {
    return m == PORT_HUB_MODE_RANKED ? "ranked" : m == PORT_HUB_MODE_QUICK ? "quick" : "-";
}
static void since_take(const JsonDoc *d) {
    int64_t s;
    if (Json_Int(d, Json_Get(d, 0, "since"), &s) && s > 0) {
        H.since = s;
        H.hasSince = 1;
    }
}
static void search_clear(void) {
    H.v.mode = H.v.nm = H.v.group = H.v.waitS = H.v.suggested = 0;
    H.v.window = -1;
    H.hasSince = 0;
    H.key[0] = '\0';
    H.v.acceptLeftMs = H.v.accepted = H.v.of = H.v.iAccepted = 0;
    H.v.fill = 0; /* (part buscando102: the Hub says it again for the next search, or after a requeue) */
    memset(H.v.teamNick, 0, sizeof(H.v.teamNick));
    memset(H.v.teamLetter, 0, sizeof(H.v.teamLetter));
}
static void matched_clear(void) {
    Port_Login_Wipe(H.v.pass, sizeof(H.v.pass));
    H.v.url[0] = H.v.rules[0] = '\0';
    H.v.slot = H.v.team = -1;
    H.v.maxFights = 0;
}

/* (part rachajuego13) a JSON number like 1.1 / 1.05 / 1 in hundredths (110, 105, 100); 0 when it is not one from 1 to 10 */
static int hundredths(const JsonDoc *d, int t) {
    const char *p;
    int whole = 0, frac = 0, k, digits = 0;
    if (Json_Type(d, t) != JSON_NUMBER) {
        return 0;
    }
    p = d->text + d->tok[t].start;
    for (k = d->tok[t].start; k < d->tok[t].end && *p >= '0' && *p <= '9' && whole < 100; k++, p++) {
        whole = whole * 10 + (*p - '0');
    }
    if (k < d->tok[t].end && *p == '.') {
        for (k++, p++; k < d->tok[t].end && *p >= '0' && *p <= '9'; k++, p++) {
            if (digits < 2) {
                frac = frac * 10 + (*p - '0');
            } else if (digits == 2 && *p >= '5') {
                frac++;
            }
            digits++;
        }
        frac = digits == 1 ? frac * 10 : frac;
    }
    if (k != d->tok[t].end || whole < 1 || whole > 9) {
        return 0;
    }
    return whole * 100 + frac;
}

/* The errors after which trying again would only repeat the refusal (the Hub closes after them). */
static int permanent(const char *code) {
    static const char *const k[] = {"banned", "version_too_old", "maintenance", "tagteam_off", "protocol_mismatch", "guests_disabled",
                                    "too_many_guests" /* (part menus12) */, "server_not_configured", "bad_message", "too_big", "hello_first"};
    size_t i;
    for (i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        if (strcmp(code, k[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

/* ================================================================================================================
 * (part R6) Groups of 2 and invitations by nick (PROTOCOL.md 10 "Grupos" and 11; net_hub.h). Everything under H.m.
 * ================================================================================================================ */
#define INVITE_RATE_NS 60000000000ull   /* the per-minute cap's minute */
#define PARTY_RESTORE_NS 3000000000ull  /* after a reconnection with a group: its "party" comes with the welcome */
#define OUT_LATE_NS 15000000000ull      /* our invitation's answer this long after its 60 s: it is not coming */
#define IN_LATE_NS 5000000000ull        /* one we got, this long after its time: gone (the Hub says it too) */

static int id_ok(const char *s) {
    size_t n = strlen(s);
    return n >= 4 && n < sizeof(H.outId) && hex_ok(s, n);
}
/* a nick as the game's keyboards make it: 3 to 16 letters, digits, _ or - (ONLINE_DECISIONS 21) */
static int nick_ok(const char *s) {
    size_t i, n = strlen(s);
    if (n < PORT_HUB_NICK_MIN || n > PORT_HUB_NICK_MAX) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) {
            return 0;
        }
    }
    return 1;
}
static PortHubEvent *party_ev(int kind, const char *word, const char *nick, int local) {
    PortHubEvent *e = ev_new(kind);
    SDL_strlcpy(e->word, word, sizeof(e->word));
    SDL_strlcpy(e->detail, nick, sizeof(e->detail));
    e->local = local;
    e->group = H.P.members;
    return e;
}
static void party_clear(const char *why) {
    H.P.members = H.P.leader = H.P.mateLeader = 0;
    H.P.code[0] = H.P.mateNick[0] = '\0';
    SDL_strlcpy(H.P.why, why, sizeof(H.P.why));
}
static void in_remove(int k) {
    int i;
    for (i = k; i + 1 < H.P.inN; i++) {
        H.P.in[i] = H.P.in[i + 1];
        memcpy(H.inId[i], H.inId[i + 1], sizeof(H.inId[i]));
        H.inUntilNs[i] = H.inUntilNs[i + 1];
    }
    if (H.P.inN > 0) {
        H.P.inN--;
        memset(&H.P.in[H.P.inN], 0, sizeof(H.P.in[0]));
        H.inId[H.P.inN][0] = '\0';
        H.inUntilNs[H.P.inN] = 0;
    }
}
static int in_find(const char *id) {
    int k;
    for (k = 0; k < H.P.inN; k++) {
        if (strcmp(H.inId[k], id) == 0) {
            return k;
        }
    }
    return -1;
}
static void out_end(int state, const char *word) {
    H.P.outState = state;
    SDL_strlcpy(H.P.outWord, word, sizeof(H.P.outWord));
    H.P.outRetryS = 0;
    H.outId[0] = '\0';
    H.outUntilNs = 0;
}
static int out_open(void) {
    return H.P.outState == PORT_HUB_OUT_ASKED || H.P.outState == PORT_HUB_OUT_PENDING;
}
/* the 5 minutes after a "no" (the Hub's INVITE_DECLINE_COOL_MS): the nick, lower case */
static void said_no_add(const char *nick) {
    int k, best = 0;
    char key[48];
    SDL_strlcpy(key, nick, sizeof(key));
    for (k = 0; key[k] != '\0'; k++) {
        key[k] = (char)SDL_tolower((unsigned char)key[k]);
    }
    for (k = 0; k < 8; k++) {
        if (strcmp(H.said_no[k].key, key) == 0 || H.said_no[k].untilNs < H.said_no[best].untilNs) {
            best = k;
            if (strcmp(H.said_no[k].key, key) == 0) {
                break;
            }
        }
    }
    SDL_strlcpy(H.said_no[best].key, key, sizeof(H.said_no[best].key));
    H.said_no[best].untilNs = now_ns() + (uint64_t)PORT_HUB_INVITE_AGAIN_S * 1000000000ull;
}
static int said_no_left_ms(const char *nick) {
    int k;
    uint64_t now = now_ns();
    for (k = 0; k < 8; k++) {
        if (H.said_no[k].key[0] != '\0' && SDL_strcasecmp(H.said_no[k].key, nick) == 0 && H.said_no[k].untilNs > now) {
            return (int)((H.said_no[k].untilNs - now) / 1000000ull);
        }
    }
    return 0;
}
static int invite_room_ms(void) { /* 0 = another invitation may go now, else the ms before it may */
    uint64_t oldest = H.invAtNs[H.invAt], now = now_ns();
    return oldest == 0 || now - oldest >= INVITE_RATE_NS ? 0 : (int)((INVITE_RATE_NS - (now - oldest)) / 1000000ull);
}
static int party_type(const char *type) {
    return strcmp(type, "party") == 0 || strcmp(type, "inviteSent") == 0 || strcmp(type, "invited") == 0 || strcmp(type, "inviteResult") == 0 ||
           strcmp(type, "inviteExpired") == 0;
}
/* One of the group's messages (party_type). */
static void party_message(const char *type, const JsonDoc *d) {
    char id[40] = "", w[48] = "";
    Json_String(d, Json_Get(d, 0, "id"), id, sizeof(id));
    if (strcmp(type, "party") == 0) {
        int code = Json_Get(d, 0, "code"), mem = Json_Get(d, 0, "members"), i, n;
        char why[24] = "", mate[48];
        Json_String(d, Json_Get(d, 0, "why"), why, sizeof(why));
        H.partyRestoreNs = 0;
        if (Json_Type(d, code) != JSON_STRING) { /* code null: no group */
            int had = H.P.members;
            SDL_strlcpy(mate, H.P.mateNick, sizeof(mate));
            if (H.P.outState == PORT_HUB_OUT_ACCEPTED) {
                H.P.outState = PORT_HUB_OUT_NONE;
            }
            party_clear(why[0] != '\0' ? why : had ? "left" : "");
            party_ev(PORT_HUB_EV_PARTY, H.P.why, mate, 0);
            fprintf(stderr, "bt3: hub: <- party: no group%s%s%s\n", H.P.why[0] ? " (" : "", H.P.why, H.P.why[0] ? ")" : "");
            return;
        }
        Json_String(d, code, w, sizeof(w));
        if (w[0] == '\0' || strlen(w) >= sizeof(H.P.code) || Json_Type(d, mem) != JSON_ARRAY) {
            fprintf(stderr, "bt3: hub: <- party without a usable code / members: ignored\n");
            return;
        }
        n = Json_Count(d, mem);
        n = n < 1 ? 1 : n > 2 ? 2 : n;
        if (n < 2 && H.P.outState == PORT_HUB_OUT_ACCEPTED) {
            H.P.outState = PORT_HUB_OUT_NONE; /* (the one who joined left: "he said yes" is over) */
        }
        /* (the Hub says a member's nick only while it knows it: after a restart of its own the partner may come as
           null until he is back; the nick known for the same group is kept) */
        SDL_strlcpy(mate, strcmp(H.P.code, w) == 0 ? H.P.mateNick : "", sizeof(mate));
        SDL_strlcpy(H.P.code, w, sizeof(H.P.code));
        H.P.leader = Json_Bool(d, Json_Get(d, 0, "leader"), 0);
        H.P.members = n;
        H.P.mateNick[0] = '\0';
        H.P.mateLeader = 0;
        for (i = 0; i < n; i++) {
            int m = Json_At(d, mem, i), lead = Json_Bool(d, Json_Get(d, m, "leader"), 0);
            char nick[48] = "";
            Json_String(d, Json_Get(d, m, "nick"), nick, sizeof(nick));
            /* the partner: the one whose "leader" is not ours (the Hub does not say which member we are) */
            if (n == 2 && (lead != H.P.leader || (H.P.mateNick[0] == '\0' && i == 1 && SDL_strcasecmp(nick, H.v.nick) != 0))) {
                SDL_strlcpy(H.P.mateNick, nick, sizeof(H.P.mateNick));
                H.P.mateLeader = lead;
            }
        }
        if (n == 2 && H.P.mateNick[0] == '\0' && mate[0] != '\0') {
            SDL_strlcpy(H.P.mateNick, mate, sizeof(H.P.mateNick));
            H.P.mateLeader = !H.P.leader;
        }
        SDL_strlcpy(H.P.why, why, sizeof(H.P.why));
        if (n == 2) { /* the group is full: the invitations we got are over (the Hub cancels them) */
            while (H.P.inN > 0) {
                in_remove(0);
            }
            if (H.P.outState == PORT_HUB_OUT_ACCEPTED || out_open()) {
                H.P.outState = PORT_HUB_OUT_ACCEPTED;
                H.outId[0] = '\0';
            }
        }
        party_ev(PORT_HUB_EV_PARTY, why, H.P.mateNick, 0);
        fprintf(stderr, "bt3: hub: <- party: %d member(s), %s%s%s%s%s\n", n, H.P.leader ? "we lead" : "the partner leads",
                H.P.mateNick[0] ? ", partner \"" : "", H.P.mateNick, H.P.mateNick[0] ? "\"" : "", why[0] ? " (partner left)" : "");
    } else if (strcmp(type, "inviteSent") == 0) {
        int s = int_of(d, Json_Get(d, 0, "expiresInS"), 60, 1, 300);
        if (H.P.outState != PORT_HUB_OUT_ASKED || !id_ok(id)) {
            fprintf(stderr, "bt3: hub: <- inviteSent not for an invitation asked now: ignored\n");
            return;
        }
        SDL_strlcpy(H.outId, id, sizeof(H.outId));
        H.P.outState = PORT_HUB_OUT_PENDING;
        H.outUntilNs = now_ns() + (uint64_t)s * 1000000000ull;
        party_ev(PORT_HUB_EV_INVITE_SENT, "", H.P.outNick, 0)->acceptInS = s;
        fprintf(stderr, "bt3: hub: <- inviteSent: waiting %d s for the answer\n", s);
    } else if (strcmp(type, "invited") == 0) {
        int from = Json_Get(d, 0, "from"), s = int_of(d, Json_Get(d, 0, "expiresInS"), 60, 0, 300), k;
        char letter[4] = "";
        Json_String(d, Json_Get(d, from, "nick"), w, sizeof(w));
        Json_String(d, Json_Get(d, from, "letter"), letter, sizeof(letter));
        if (!id_ok(id) || w[0] == '\0' || s <= 0) {
            fprintf(stderr, "bt3: hub: <- invited without a usable id / nick / time: ignored\n");
            return;
        }
        if (in_find(id) >= 0 || H.P.members >= 2) {
            fprintf(stderr, "bt3: hub: <- invited: %s: ignored\n", H.P.members >= 2 ? "our group is full" : "already here");
            return;
        }
        if (H.P.inN >= PORT_HUB_INVITES_IN) {
            fprintf(stderr, "bt3: hub: <- invited: %d invitations waiting already: this one is left to expire\n", H.P.inN);
            return;
        }
        k = H.P.inN++;
        memset(&H.P.in[k], 0, sizeof(H.P.in[k]));
        SDL_strlcpy(H.P.in[k].nick, w, sizeof(H.P.in[k].nick));
        SDL_strlcpy(H.P.in[k].letter, letter, sizeof(H.P.in[k].letter));
        SDL_strlcpy(H.inId[k], id, sizeof(H.inId[k]));
        H.inUntilNs[k] = now_ns() + (uint64_t)s * 1000000000ull;
        party_ev(PORT_HUB_EV_INVITED, "", w, 0)->acceptInS = s;
        fprintf(stderr, "bt3: hub: <- invited by \"%s\" (%s), %d s to answer (%d waiting)\n", w, letter[0] ? letter : "-", s, H.P.inN);
    } else if (strcmp(type, "inviteResult") == 0) {
        Json_String(d, Json_Get(d, 0, "result"), w, sizeof(w));
        if (!out_open() && H.lostOutId[0] != '\0' && strcmp(H.lostOutId, id) == 0) {
            /* (the Worker itself restarted: the Hub never saw us leave and kept our invitation; its answer counts) */
            H.P.outState = PORT_HUB_OUT_PENDING;
            SDL_strlcpy(H.outId, id, sizeof(H.outId));
            H.lostOutId[0] = '\0';
        }
        if (!out_open() || (H.outId[0] != '\0' && strcmp(H.outId, id) != 0)) {
            fprintf(stderr, "bt3: hub: <- inviteResult of another invitation: ignored\n");
            return;
        }
        if (strcmp(w, "accepted") == 0) {
            H.P.outState = PORT_HUB_OUT_ACCEPTED;
            H.outId[0] = '\0';
        } else if (strcmp(w, "declined") == 0) {
            said_no_add(H.P.outNick);
            out_end(PORT_HUB_OUT_DECLINED, "");
        } else if (strcmp(w, "cancelled") == 0) {
            out_end(PORT_HUB_OUT_CANCELLED, "");
        } else {
            out_end(PORT_HUB_OUT_NO_ANSWER, "");
            SDL_strlcpy(w, "no_answer", sizeof(w));
        }
        party_ev(PORT_HUB_EV_INVITE_RESULT, w, H.P.outNick, 0);
        fprintf(stderr, "bt3: hub: <- inviteResult: %s\n", w);
    } else { /* inviteExpired */
        int k = in_find(id);
        char nick[48];
        Json_String(d, Json_Get(d, 0, "why"), w, sizeof(w));
        if (k < 0) {
            fprintf(stderr, "bt3: hub: <- inviteExpired of an invitation not here: ignored\n");
            return;
        }
        SDL_strlcpy(nick, H.P.in[k].nick, sizeof(nick));
        in_remove(k);
        party_ev(PORT_HUB_EV_INVITE_EXPIRED, w[0] ? w : "timeout", nick, 0);
        fprintf(stderr, "bt3: hub: <- inviteExpired: %s\n", w[0] ? w : "timeout");
    }
}
/* A non-fatal error of the Hub: the one an invitation / reply / leave of ours got. */
static void party_error(const char *code, int retryInMs) {
    static const char *const inv[] = {"bad_invite", "invite_self", "invite_needs_account", "invite_rate", "invite_pending", "party_full", "not_leader", "already_searching"};
    size_t i;
    if (H.P.outState == PORT_HUB_OUT_ASKED) {
        for (i = 0; i < sizeof(inv) / sizeof(inv[0]); i++) {
            if (strcmp(code, inv[i]) == 0) {
                out_end(PORT_HUB_OUT_REFUSED, code);
                H.P.outRetryS = (retryInMs + 999) / 1000;
                return;
            }
        }
    }
    if (strcmp(code, "no_such_invite") == 0) {
        int k;
        for (k = 0; k < H.P.inN; k++) {
            if (H.P.in[k].replied) { /* (our answer came too late: it is gone) */
                in_remove(k);
                return;
            }
        }
        if (H.P.outState == PORT_HUB_OUT_PENDING) {
            out_end(PORT_HUB_OUT_CANCELLED, "");
        }
    } else if (strcmp(code, "no_party") == 0) {
        party_clear("");
    }
}
/* A welcome: a reconnection's group comes back with it (else it is gone, see party_tick); ours is cancelled. */
static void party_welcome(void) {
    H.guest = strcmp(H.v.rankedWhy, "guest") == 0;
    H.lostOutId[0] = '\0';
    if (out_open()) {
        char nick[48];
        SDL_strlcpy(nick, H.P.outNick, sizeof(nick));
        SDL_strlcpy(H.lostOutId, H.outId, sizeof(H.lostOutId));
        out_end(PORT_HUB_OUT_CANCELLED, "reconnected");
        party_ev(PORT_HUB_EV_INVITE_RESULT, "cancelled", nick, 1);
        fprintf(stderr, "bt3: hub: our invitation did not survive the reconnection (cancelled)\n");
    }
    H.partyRestoreNs = H.P.members > 0 ? now_ns() : 0;
}
/* The clocks (the game's thread, from Port_Hub_Party / Port_Hub_NextEvent). */
static void party_tick(void) {
    uint64_t now = now_ns();
    int k;
    if (H.partyRestoreNs != 0 && H.welcomed && now > H.partyRestoreNs + PARTY_RESTORE_NS) {
        char mate[48];
        H.partyRestoreNs = 0;
        SDL_strlcpy(mate, H.P.mateNick, sizeof(mate));
        party_clear("gone");
        if (H.P.outState == PORT_HUB_OUT_ACCEPTED) {
            H.P.outState = PORT_HUB_OUT_NONE;
        }
        party_ev(PORT_HUB_EV_PARTY, "gone", mate, 1);
        fprintf(stderr, "bt3: hub: the group was not there any more after the reconnection\n");
    }
    if (H.P.outState == PORT_HUB_OUT_PENDING && H.outUntilNs != 0 && now > H.outUntilNs + OUT_LATE_NS) {
        out_end(PORT_HUB_OUT_NO_ANSWER, "");
        party_ev(PORT_HUB_EV_INVITE_RESULT, "no_answer", H.P.outNick, 1);
        fprintf(stderr, "bt3: hub: our invitation got no result from the Hub: taken as no answer\n");
    }
    for (k = H.P.inN - 1; k >= 0; k--) {
        if (now > H.inUntilNs[k] + IN_LATE_NS) {
            char nick[48];
            SDL_strlcpy(nick, H.P.in[k].nick, sizeof(nick));
            in_remove(k);
            party_ev(PORT_HUB_EV_INVITE_EXPIRED, "timeout", nick, 1);
        }
    }
}
static void party_reset(void) {
    memset(&H.P, 0, sizeof(H.P));
    memset(H.inId, 0, sizeof(H.inId));
    memset(H.inUntilNs, 0, sizeof(H.inUntilNs));
    H.outId[0] = H.lostOutId[0] = '\0';
    H.outUntilNs = H.partyRestoreNs = 0;
    H.guest = 0;
}

/* ---- one message of the Hub (the thread; `s` NUL-ended) ---- */
static void on_message(const char *s, int n) {
    JsonDoc d;
    char type[24], w1[48];
    int rc;
    PortHubEvent *e;
    PortHubOtherHook hook;
    memset(&d, 0, sizeof(d));
    if (n > 21 && n <= PORT_HUB_IN_MAX && memcmp(s, "{\"t\":\"groupCosmetics\"", 21) == 0) {
        /* (part menus12, B) the group partner's look and manifest: the cosmetics manager reads it (its own reader: a
           manifest has more tokens than this one takes) */
        Port_Cosm_MateItems(s, n);
        fprintf(stderr, "bt3: hub: <- groupCosmetics (%d bytes)\n", n);
        return;
    }
    if (n > PORT_HUB_IN_MAX) {
        fprintf(stderr, "bt3: hub: a message of %d bytes (more than %d): ignored\n", n, PORT_HUB_IN_MAX);
        return;
    }
    rc = Json_Parse(&d, s, (size_t)n, HUB_JTOKS, HUB_DEPTH);
    if (rc != JSON_OK) {
        fprintf(stderr, "bt3: hub: a message was not understood (%d bytes, %s): ignored\n", n,
                rc == JSON_ERR_TOKENS ? "more than 768 JSON tokens" : rc == JSON_ERR_DEPTH ? "too deep" : "not JSON");
        return;
    }
    if (Json_Type(&d, 0) != JSON_OBJECT || !Json_String(&d, Json_Get(&d, 0, "t"), type, sizeof(type)) || type[0] == '\0') {
        fprintf(stderr, "bt3: hub: a message without a usable \"t\" (%d bytes): ignored\n", n);
        Json_Free(&d);
        return;
    }
    if (party_type(type)) { /* (part R6) the group and the invitations */
        int alone;
        h_lock();
        party_message(type, &d);
        alone = H.P.members < 2;
        h_unlock();
        if (alone && strcmp(type, "party") == 0) {
            Port_Cosm_MateReset(); /* (part menus12, B) no partner: his look and cosmetics are forgotten */
        }
        Json_Free(&d);
        return;
    }
    if (strcmp(type, "wait") != 0 && strcmp(type, "welcome") != 0 && strcmp(type, "queued") != 0 && strcmp(type, "suggest") != 0 &&
        strcmp(type, "found") != 0 && strcmp(type, "foundStatus") != 0 && strcmp(type, "requeued") != 0 && strcmp(type, "dropped") != 0 &&
        strcmp(type, "matched") != 0 && strcmp(type, "error") != 0 && strcmp(type, "queueCounts") != 0 && strcmp(type, "searchFill") != 0) {
        /* not this client's: a later part's hook (outside the lock: it may call the API), else an OTHER event */
        h_lock();
        hook = H.hook;
        h_unlock();
        if (hook == NULL || !hook(type, s, n)) {
            h_lock();
            e = ev_new(PORT_HUB_EV_OTHER);
            SDL_strlcpy(e->word, type, sizeof(e->word));
            e->n = n;
            if (n < (int)sizeof(e->text)) {
                memcpy(e->text, s, (size_t)n);
                e->text[n] = '\0';
            }
            h_unlock();
        }
        fprintf(stderr, "bt3: hub: <- %s (%d bytes; not this client's: passed on)\n", type, n);
        Json_Free(&d);
        return;
    }
    h_lock();
    if (strcmp(type, "wait") == 0) {
        e = ev_new(PORT_HUB_EV_WAIT);
        e->attempt = int_of(&d, Json_Get(&d, 0, "attempt"), 0, 0, 1000);
        e->retryInMs = int_of(&d, Json_Get(&d, 0, "retryInMs"), 0, 0, 600000);
        H.v.waking = e->attempt > 0 ? e->attempt : 1;
        fprintf(stderr, "bt3: hub: <- wait: the BTLeague server is waking up (attempt %d, next in %d ms)\n", e->attempt, e->retryInMs);
    } else if (strcmp(type, "welcome") == 0) {
        int me = Json_Get(&d, 0, "me"), cfg = Json_Get(&d, 0, "cfg"), rk = Json_Get(&d, 0, "ranked"), cm = Json_Get(&d, cfg, "connMs");
        int64_t st, cd;
        H.welcomed = 1;
        H.lookSent = 0; /* (part menus12, B) this connection has not been told the look yet */
        H.v.waking = 0;
        H.v.attempt = 0;
        H.v.retryInMs = 0;
        H.v.nick[0] = '\0';
        Json_String(&d, Json_Get(&d, 0, "nick"), H.v.nick, sizeof(H.v.nick));
        if (Json_Int(&d, Json_Get(&d, 0, "serverTime"), &st) && st > 0) {
            H.offsetMs = st - local_ms();
        }
        H.v.points = int_of(&d, Json_Get(&d, me, "points"), -1, 0, 100000000);
        H.v.rank[0] = H.v.letter[0] = '\0';
        Json_String(&d, Json_Get(&d, me, "rank"), H.v.rank, sizeof(H.v.rank));
        Json_String(&d, Json_Get(&d, me, "letter"), H.v.letter, sizeof(H.v.letter));
        H.v.rankedPlayed = int_of(&d, Json_Get(&d, me, "rankedPlayedSeason"), 0, 0, 1000000);
        H.v.dev = Json_Bool(&d, Json_Get(&d, me, "dev"), 0);
        H.v.cooldownS = 0;
        if (Json_Int(&d, Json_Get(&d, me, "cooldownUntil"), &cd) && Json_Int(&d, Json_Get(&d, 0, "serverTime"), &st) && cd > st) {
            H.v.cooldownS = (int)((cd - st + 999) / 1000);
        }
        H.v.qc = Json_Bool(&d, Json_Get(&d, 0, "qc"), 0); /* (part buscando102) an older Hub leaves it out: nothing is shown */
        H.v.qRanked = H.v.qQuick = -1;
        H.v.rankedOn = Json_Bool(&d, Json_Get(&d, rk, "enabled"), 0);
        H.v.rankedWhy[0] = '\0';
        Json_String(&d, Json_Get(&d, rk, "why"), H.v.rankedWhy, sizeof(H.v.rankedWhy));
        H.v.quickOn = Json_Bool(&d, Json_Path(&d, 0, "quick.enabled"), 0);
        H.v.acceptS = int_of(&d, Json_Get(&d, cfg, "acceptS"), 10, 1, 600);
        H.v.suggestQuickS = int_of(&d, Json_Get(&d, cfg, "suggestQuickS"), 300, 0, 100000);
        H.v.maxFightsRanked = int_of(&d, Json_Get(&d, cfg, "maxFights"), 0, 0, 100);
        H.v.connBestMs = int_of(&d, Json_Get(&d, cm, "best"), 0, 0, 100000);
        H.v.connGoodMs = int_of(&d, Json_Get(&d, cm, "good"), 0, 0, 100000);
        {   /* (part rachajuego13) the ranked win streak and the table of Ranked > Rules (TAGTEAM_API.md section 12) */
            int ws = Json_Get(&d, cfg, "winStreak"), steps = Json_Get(&d, ws, "steps"), k, n = Json_Count(&d, steps);
            H.v.streak = int_of(&d, Json_Get(&d, me, "winStreak"), 0, 0, 100000);
            H.v.streakMult = hundredths(&d, Json_Get(&d, me, "winStreakMult"));
            H.v.wsOn = Json_Type(&d, ws) == JSON_OBJECT ? (Json_Bool(&d, Json_Get(&d, ws, "on"), 0) ? 1 : 0) : -1;
            H.v.wsN = 0;
            for (k = 0; H.v.wsOn >= 0 && k < n && H.v.wsN < 20; k++) {
                int e = Json_At(&d, steps, k);
                int from = int_of(&d, Json_At(&d, e, 0), -1, 2, 1000), mult = int_of(&d, Json_At(&d, e, 1), -1, 100, 300);
                if (from > 0 && mult > 0) {
                    H.v.wsFrom[H.v.wsN] = from;
                    H.v.wsMult[H.v.wsN++] = mult;
                }
            }
            fprintf(stderr, "bt3: hub: <- welcome: win streak %d (x%d.%02d); the streak table %s, %d steps\n", H.v.streak, H.v.streakMult / 100,
                    H.v.streakMult % 100, H.v.wsOn < 0 ? "not said" : H.v.wsOn ? "on" : "off", H.v.wsN);
        }
        /* a reconnection: a search that was open comes back right after the welcome (queued / found), or it is gone */
        search_clear();
        H.v.state = H.prevState == PORT_HUB_MATCHED ? PORT_HUB_MATCHED : PORT_HUB_IDLE;
        H.restoreNs = H.prevState == PORT_HUB_ASKED || H.prevState == PORT_HUB_SEARCHING || H.prevState == PORT_HUB_FOUND ? now_ns() : 0;
        H.prevState = PORT_HUB_OFF;
        ev_new(PORT_HUB_EV_WELCOME);
        party_welcome(); /* (part R6; after the WELCOME event: what it says comes after it) */
        fprintf(stderr, "bt3: hub: <- welcome: \"%s\", %d points, rank \"%s\", letter \"%s\", ranked %s%s%s, quick %s; accept in %d s, ranked cap %d fights\n",
                H.v.nick, H.v.points, H.v.rank, H.v.letter, H.v.rankedOn ? "on" : "off", H.v.rankedWhy[0] ? " " : "", H.v.rankedWhy,
                H.v.quickOn ? "on" : "off", H.v.acceptS, H.v.maxFightsRanked);
    } else if (strcmp(type, "queued") == 0) {
        int win = Json_Get(&d, 0, "window");
        H.v.state = PORT_HUB_SEARCHING;
        H.restoreNs = 0;
        H.v.mode = mode_of(&d, Json_Get(&d, 0, "mode"));
        H.v.nm = nm_of(&d, Json_Get(&d, 0, "nm"));
        H.v.waitS = int_of(&d, Json_Get(&d, 0, "waitS"), 0, 0, 1000000);
        H.v.window = Json_Type(&d, win) == JSON_NUMBER ? int_of(&d, win, -1, 0, 100000000) : -1;
        H.v.group = Json_Bool(&d, Json_Get(&d, 0, "group"), 0);
        since_take(&d);
        e = ev_new(PORT_HUB_EV_QUEUED);
        e->mode = H.v.mode;
        e->nm = H.v.nm;
        e->waitS = H.v.waitS;
        e->window = H.v.window;
        e->group = H.v.group;
        fprintf(stderr, "bt3: hub: <- queued: %s, waiting %d s, window %d%s\n", mode_name(H.v.mode), H.v.waitS, H.v.window, H.v.group ? ", a group" : "");
    } else if (strcmp(type, "suggest") == 0) {
        H.v.suggested = 1;
        e = ev_new(PORT_HUB_EV_SUGGEST);
        e->waitS = int_of(&d, Json_Get(&d, 0, "waitS"), 0, 0, 1000000);
        fprintf(stderr, "bt3: hub: <- suggest: quick (after %d s)\n", e->waitS);
    } else if (strcmp(type, "found") == 0) {
        int teams = Json_Get(&d, 0, "teams"), a, b;
        w1[0] = '\0';
        Json_String(&d, Json_Get(&d, 0, "key"), w1, sizeof(w1));
        if (w1[0] == '\0' || strlen(w1) > 32 || !hex_ok(w1, strlen(w1))) {
            fprintf(stderr, "bt3: hub: <- found without a usable key: ignored\n");
        } else {
            SDL_strlcpy(H.key, w1, sizeof(H.key));
            H.v.state = PORT_HUB_FOUND;
            H.restoreNs = 0;
            H.v.mode = mode_of(&d, Json_Get(&d, 0, "mode"));
            H.v.nm = nm_of(&d, Json_Get(&d, 0, "nm"));
            H.v.acceptLeftMs = int_of(&d, Json_Get(&d, 0, "acceptInS"), 10, 0, 600) * 1000;
            H.foundUntilNs = now_ns() + (uint64_t)H.v.acceptLeftMs * 1000000ull;
            H.v.accepted = int_of(&d, Json_Get(&d, 0, "accepted"), 0, 0, 4);
            H.v.of = int_of(&d, Json_Get(&d, 0, "of"), 4, 1, 4);
            H.v.iAccepted = 0;
            memset(H.v.teamNick, 0, sizeof(H.v.teamNick));
            memset(H.v.teamLetter, 0, sizeof(H.v.teamLetter));
            for (a = 0; a < 2; a++) {
                for (b = 0; b < 2; b++) {
                    int m = Json_At(&d, Json_At(&d, teams, a), b);
                    Json_String(&d, Json_Get(&d, m, "nick"), H.v.teamNick[a][b], sizeof(H.v.teamNick[a][b]));
                    Json_String(&d, Json_Get(&d, m, "letter"), H.v.teamLetter[a][b], sizeof(H.v.teamLetter[a][b]));
                }
            }
            e = ev_new(PORT_HUB_EV_FOUND);
            e->mode = H.v.mode;
            e->nm = H.v.nm;
            e->acceptInS = H.v.acceptLeftMs / 1000;
            e->accepted = H.v.accepted;
            e->of = H.v.of;
            fprintf(stderr, "bt3: hub: <- found: %s, accept within %d s (%d of %d accepted); teams %s %s / %s %s vs %s %s / %s %s\n",
                    mode_name(H.v.mode), e->acceptInS, H.v.accepted, H.v.of, H.v.teamNick[0][0], H.v.teamLetter[0][0], H.v.teamNick[0][1],
                    H.v.teamLetter[0][1], H.v.teamNick[1][0], H.v.teamLetter[1][0], H.v.teamNick[1][1], H.v.teamLetter[1][1]);
        }
    } else if (strcmp(type, "foundStatus") == 0) {
        w1[0] = '\0';
        Json_String(&d, Json_Get(&d, 0, "key"), w1, sizeof(w1));
        if (H.key[0] != '\0' && strcmp(w1, H.key) == 0) {
            H.v.accepted = int_of(&d, Json_Get(&d, 0, "accepted"), H.v.accepted, 0, 4);
            H.v.of = int_of(&d, Json_Get(&d, 0, "of"), H.v.of, 1, 4);
            e = ev_new(PORT_HUB_EV_FOUNDSTATUS);
            e->accepted = H.v.accepted;
            e->of = H.v.of;
            fprintf(stderr, "bt3: hub: <- foundStatus: %d of %d accepted\n", H.v.accepted, H.v.of);
        } else {
            fprintf(stderr, "bt3: hub: <- foundStatus of another Match found: ignored\n");
        }
    } else if (strcmp(type, "requeued") == 0) {
        int mode = H.v.mode, nm = H.v.nm, group = H.v.group, window = H.v.window;
        search_clear();
        H.v.mode = mode;
        H.v.nm = nm;
        H.v.group = group;
        H.v.window = window; /* (the next queued says the new one) */
        H.v.state = PORT_HUB_SEARCHING;
        H.v.waitS = int_of(&d, Json_Get(&d, 0, "waitS"), 0, 0, 1000000);
        since_take(&d);
        e = ev_new(PORT_HUB_EV_REQUEUED);
        Json_String(&d, Json_Get(&d, 0, "reason"), e->word, sizeof(e->word));
        e->mode = mode;
        e->waitS = H.v.waitS;
        fprintf(stderr, "bt3: hub: <- requeued: %s (waiting %d s, the time kept)\n", e->word, H.v.waitS);
    } else if (strcmp(type, "dropped") == 0) {
        e = ev_new(PORT_HUB_EV_DROPPED);
        Json_String(&d, Json_Get(&d, 0, "reason"), e->word, sizeof(e->word));
        e->mode = H.v.mode;
        search_clear();
        if (H.v.state != PORT_HUB_MATCHED) {
            H.v.state = PORT_HUB_IDLE;
        }
        fprintf(stderr, "bt3: hub: <- dropped: %s\n", e->word);
    } else if (strcmp(type, "matched") == 0) {
        char url[80] = "", pass[40] = "";
        int mf = Json_Get(&d, 0, "maxFights"), ru = Json_Get(&d, 0, "rules");
        int slot = int_of(&d, Json_Get(&d, 0, "slot"), -1, 0, 3), team = int_of(&d, Json_Get(&d, 0, "team"), -1, 0, 1);
        Json_String(&d, Json_Get(&d, 0, "url"), url, sizeof(url));
        Json_String(&d, Json_Get(&d, 0, "pass"), pass, sizeof(pass));
        if (strncmp(url, "/v1/match/", 10) != 0 || !hex_ok(url + 10, 32) || !hex_ok(pass, 32) || slot < 0 || team < 0) {
            Port_Login_Wipe(pass, sizeof(pass));
            fprintf(stderr, "bt3: hub: <- matched without a usable room (url / pass / slot / team): ignored\n");
            ev_word(PORT_HUB_EV_ERROR, "bad_matched", 1);
        } else {
            int mode = H.v.mode, nm = H.v.nm;
            search_clear();
            matched_clear();
            H.v.mode = mode_of(&d, Json_Get(&d, 0, "mode"));
            H.v.nm = nm_of(&d, Json_Get(&d, 0, "nm"));
            if (H.v.mode == PORT_HUB_MODE_NONE) {
                H.v.mode = mode;
                H.v.nm = nm;
            }
            SDL_strlcpy(H.v.url, url, sizeof(H.v.url));
            SDL_strlcpy(H.v.pass, pass, sizeof(H.v.pass));
            Port_Login_Wipe(pass, sizeof(pass));
            H.v.slot = slot;
            H.v.team = team;
            /* (as net_relay4.c's start.mm: ranked = a whole number >= 1; quick = the key left out = no cap) */
            H.v.maxFights = Json_Type(&d, mf) == JSON_NUMBER ? int_of(&d, mf, 0, 1, 100) : 0;
            if (Json_Type(&d, ru) == JSON_OBJECT) {
                JsonTok *t = &d.tok[ru];
                int len = t->end - t->start;
                if (len > 0 && len < (int)sizeof(H.v.rules)) {
                    memcpy(H.v.rules, s + t->start, (size_t)len);
                    H.v.rules[len] = '\0';
                }
            }
            H.v.state = PORT_HUB_MATCHED;
            e = ev_new(PORT_HUB_EV_MATCHED);
            e->mode = H.v.mode;
            e->nm = H.v.nm;
            e->slot = slot;
            e->team = team;
            e->maxFights = H.v.maxFights;
            fprintf(stderr, "bt3: hub: <- matched: %s, slot %d, team %d, room %.18s..., fights cap %d%s, rules %d bytes\n", mode_name(H.v.mode), slot, team,
                    H.v.url, H.v.maxFights, H.v.maxFights == 0 ? " (none: quick)" : "", (int)strlen(H.v.rules));
        }
    } else if (strcmp(type, "queueCounts") == 0) { /* (part buscando102) how many search, for the online menu (presentation) */
        if (H.v.qc) {
            H.v.qRanked = int_of(&d, Json_Get(&d, 0, "ranked"), -1, 0, 1000000);
            H.v.qQuick = int_of(&d, Json_Get(&d, 0, "quick"), -1, 0, 1000000);
            fprintf(stderr, "bt3: hub: <- queueCounts: ranked %d, quick %d\n", H.v.qRanked, H.v.qQuick);
        }
    } else if (strcmp(type, "searchFill") == 0) { /* (part buscando102) the search page's boxes (never 4: that is "found") */
        if (H.v.qc && H.v.state == PORT_HUB_SEARCHING) {
            H.v.fill = int_of(&d, Json_Get(&d, 0, "n"), 0, 1, 3);
            fprintf(stderr, "bt3: hub: <- searchFill: %d of 4\n", H.v.fill);
        }
    } else { /* error */
        int fat = Json_Get(&d, 0, "fatal");
        e = ev_new(PORT_HUB_EV_ERROR);
        Json_String(&d, Json_Get(&d, 0, "code"), e->word, sizeof(e->word));
        e->fatal = !(Json_Type(&d, fat) == JSON_FALSE);
        e->retryInMs = int_of(&d, Json_Get(&d, 0, "retryInMs"), 0, 0, 3600000);
        e->untilS = int_of(&d, Json_Get(&d, 0, "untilS"), 0, 0, 100000000);
        if (!Json_String(&d, Json_Get(&d, 0, "detail"), e->detail, sizeof(e->detail)) &&
            !Json_String(&d, Json_Get(&d, 0, "who"), e->detail, sizeof(e->detail))) {
            Json_String(&d, Json_Get(&d, 0, "type"), e->detail, sizeof(e->detail));
        }
        if (e->fatal) {
            SDL_strlcpy(H.lastFatal, e->word[0] ? e->word : "error", sizeof(H.lastFatal));
        } else {
            int wasOut = H.P.outState == PORT_HUB_OUT_ASKED;
            party_error(e->word, e->retryInMs); /* (part R6) an invitation's / reply's / leave's refusal */
            if (H.v.state == PORT_HUB_ASKED && !(wasOut && H.P.outState == PORT_HUB_OUT_REFUSED)) {
                H.v.state = PORT_HUB_IDLE; /* (the search was refused) */
                search_clear();
            }
        }
        fprintf(stderr, "bt3: hub: <- error %s%s%s%s (%s); retry in %d ms, for %d s\n", e->word, e->detail[0] ? " (" : "", e->detail,
                e->detail[0] ? ")" : "", e->fatal ? "fatal: the Hub closes" : "the connection stays", e->retryInMs, e->untilS);
    }
    h_unlock();
    Json_Free(&d);
}

/* 1 when `token` looks like an access token (or "guest" for a Worker with guests) */
static int token_ok(const char *token) {
    size_t i;
    for (i = 0; token[i] != '\0'; i++) {
        char c = token[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) {
            return 0;
        }
    }
    return i <= 4096 && (i >= 16 || strcmp(token, "guest") == 0);
}

static int stopped(void) {
    int s;
    h_lock();
    s = H.stop;
    h_unlock();
    return s;
}

/* One connection, from hello to its end. Returns 1 if it was welcomed. `why` = why it ended; *fatal: do not try again;
   *hintMs: the server asked to wait at least that long. */
static int session(void *w, char *hello, char *why, size_t whySize, int *fatal, int *hintMs) {
    static char buf[65536];
    uint64_t helloNs = now_ns(), lastIo = helloNs, pingNs = 0;
    int welcomed = 0;
    h_lock();
    out_mark(); /* (the hello counts in the cap) */
    H.lastFatal[0] = '\0';
    h_unlock();
    if (!Relay4_WsSend(w, hello)) {
        Port_Login_Wipe(hello, strlen(hello));
        SDL_strlcpy(why, "send", whySize);
        return 0;
    }
    Port_Login_Wipe(hello, strlen(hello)); /* (the token: not kept) */
    for (;;) {
        char *out[HUB_OUTQ];
        int outN, i, n, stop;
        uint64_t now;
        n = Relay4_WsRecv(w, buf, sizeof(buf), 100);
        now = now_ns();
        if (n > 0) {
            lastIo = now;
            if (n - 1 == 4 && memcmp(buf, "pong", 4) == 0) {
                if (pingNs != 0) {
                    int ms = (int)((now - pingNs) / 1000000ull);
                    h_lock();
                    H.v.pingMs = ms;
                    h_unlock();
                    pingNs = 0;
                    fprintf(stderr, "bt3: hub: <- pong (%d ms)\n", ms);
                }
            } else {
                on_message(buf, n - 1);
            }
        } else if (n < 0) {
            int code = Relay4_WsCloseCode(w);
            char fat[32];
            h_lock();
            SDL_strlcpy(fat, H.lastFatal, sizeof(fat));
            welcomed = H.welcomed;
            h_unlock();
            if (code == 4001) {
                SDL_strlcpy(why, "replaced", whySize);
                *fatal = 1; /* (another copy signed in with this account took the connection: going back would only swap them) */
            } else if (fat[0] != '\0') {
                SDL_strlcpy(why, fat, whySize);
                *fatal = permanent(fat);
                if (strcmp(fat, "rate_limited") == 0) {
                    *hintMs = 30000;
                } else if (strcmp(fat, "backend_unavailable") == 0) {
                    *hintMs = 15000;
                }
            } else {
                SDL_snprintf(why, whySize, "lost%s%d", code != 0 ? ", close code " : "", code);
                if (code == 0) {
                    SDL_strlcpy(why, "lost", whySize);
                }
            }
            break;
        }
        h_lock();
        welcomed = H.welcomed;
        stop = H.stop;
        outN = 0;
        if (welcomed) {
            outN = H.outN;
            memcpy(out, H.out, sizeof(out[0]) * (size_t)outN);
            H.outN = 0;
        }
        /* (a fresh clock: the welcome just read set restoreNs after `now` was taken) */
        if (H.restoreNs != 0 && now_ns() > H.restoreNs + RESTORE_WAIT_NS) {
            H.restoreNs = 0;
            if (H.v.state == PORT_HUB_IDLE) {
                ev_word(PORT_HUB_EV_DROPPED, "gone", 1);
                fprintf(stderr, "bt3: hub: the search was not there any more after the reconnection (dropped: gone)\n");
            }
        }
        h_unlock();
        for (i = 0; i < outN; i++) {
            if (!stop && !Relay4_WsSend(w, out[i])) {
                fprintf(stderr, "bt3: hub: a message could not be sent\n");
            }
            SDL_free(out[i]);
        }
        if (outN > 0) {
            lastIo = now;
        }
        if (stop) {
            SDL_strlcpy(why, "stop", whySize);
            break;
        }
        if (welcomed && pingNs == 0 && now - lastIo > PING_IDLE_NS) {
            if (Relay4_WsSend(w, "ping")) {
                pingNs = now;
                lastIo = now;
                fprintf(stderr, "bt3: hub: -> ping (60 s without a message)\n");
            }
        }
        if (pingNs != 0 && now - pingNs > PONG_WAIT_NS) {
            SDL_strlcpy(why, "no_pong", whySize);
            break;
        }
        if (!welcomed && now - helloNs > WELCOME_WAIT_NS) {
            SDL_strlcpy(why, "no_welcome", whySize);
            break;
        }
    }
    return welcomed;
}

static int SDLCALL hub_thread(void *arg) {
    static char tok[4200], hello[4600];
    char why[300], version[40], origin[300], end[32] = "";
    unsigned long long fp = 0;
    int tries = 0, connects = 0, fatal = 0, badSessionAgain = 1;
    uint64_t t0;
    (void)arg;
    h_lock();
    SDL_strlcpy(origin, H.origin, sizeof(origin));
    h_unlock();
    /* this game's gameplay fingerprint (the Hub's queues never mix two) */
    Port_DataFingerprintNeed();
    for (t0 = now_ns(); Port_DataFingerprint(&fp) != 1;) {
        if (stopped()) {
            goto out;
        }
        if (now_ns() - t0 > 180000000000ull) {
            SDL_strlcpy(end, "fingerprint", sizeof(end));
            fatal = 1;
            goto out;
        }
        SDL_Delay(20);
    }
    Relay4_GameVersion(version, sizeof(version));
    for (;;) {
        void *w;
        int welcomed = 0, hintMs = 0, own, delay;
        uint64_t until, began;
        if (stopped()) {
            break;
        }
        if (connects >= PORT_HUB_CONNECTS) {
            SDL_strlcpy(end, "gave_up", sizeof(end));
            fprintf(stderr, "bt3: hub: %d connections already: no more (Port_Hub_Connect again to start over)\n", connects);
            fatal = 1;
            break;
        }
        h_lock();
        own = H.ownToken;
        if (own) {
            SDL_strlcpy(tok, H.token, sizeof(tok));
        }
        h_unlock();
        if (!own && !Port_Login_GetAccessToken(tok, sizeof(tok), 120000, why, sizeof(why))) {
            fprintf(stderr, "bt3: hub: no Tag Team session: %s\n", why);
            SDL_strlcpy(end, "no_token", sizeof(end));
            fatal = 1;
            break;
        }
        if (!token_ok(tok)) {
            Port_Login_Wipe(tok, sizeof(tok));
            fprintf(stderr, "bt3: hub: the Tag Team session token does not look like one\n");
            SDL_strlcpy(end, "bad_token", sizeof(end));
            fatal = 1;
            break;
        }
        {   /* (part espect12: the contract "pc", gs/net_relay4.c) */
            extern int Port_PcId(char out[33]);
            extern void Port_PcHashField(char *out, size_t size); /* gs/net_relay4.c (part antitrampas14, A7) */
            extern void Port_GameBuildField(char *out, size_t size); /* gs/net_relay4.c (part rachajuego13): ,"build":"<commit>" */
            char pcid[33], bfield[64], pch[80];
            Port_PcId(pcid);
            Port_PcHashField(pch, sizeof(pch));
            Port_GameBuildField(bfield, sizeof(bfield));
            SDL_snprintf(hello, sizeof(hello), "{\"t\":\"hello\",\"p\":1,\"token\":\"%s\",\"pc\":\"%s\"%s,\"caps\":[\"mm\",\"qc\"],\"game\":{\"version\":\"%s\",\"fp\":\"%016" SDL_PRIx64 "\"%s}}", tok,
                         pcid, pch, version, (Uint64)fp, bfield);
        }
        Port_Login_Wipe(tok, sizeof(tok));
        connects++;
        h_lock();
        H.welcomed = 0;
        H.v.qc = 0; /* (part buscando102) until this connection's welcome says so again (no number left from the last one) */
        H.v.state = PORT_HUB_CONNECTING;
        H.v.attempt = tries + 1;
        H.v.retryInMs = 0;
        H.v.waking = 0;
        while (H.outN > 0) { /* (what was asked on the connection before is not sent on this one) */
            SDL_free(H.out[--H.outN]);
        }
        h_unlock();
        fprintf(stderr, "bt3: hub: connecting to %s%s (attempt %d of %d in a row, connection %d of %d; game %s, gameplay fingerprint %016" SDL_PRIx64 ")\n", origin,
                HUB_PATH, tries + 1, PORT_HUB_TRIES, connects, PORT_HUB_CONNECTS, version, (Uint64)fp);
        why[0] = '\0';
        w = Relay4_WsOpen(origin, HUB_PATH, why, sizeof(why));
        if (w == NULL) {
            const char *ra = strstr(why, "retryAfterS");
            Port_Login_Wipe(hello, sizeof(hello));
            fprintf(stderr, "bt3: hub: cannot connect: %s\n", why);
            if (strstr(why, "HTTP 429") != NULL) {
                hintMs = 60000;
                if (ra != NULL && strchr(ra, ':') != NULL) {
                    int s = atoi(strchr(ra, ':') + 1);
                    hintMs = s > 0 && s < 600 ? s * 1000 : 60000;
                }
                SDL_strlcpy(why, "too_many_connections", sizeof(why));
            } else {
                SDL_strlcpy(why, "connect", sizeof(why));
            }
        } else {
            began = now_ns();
            welcomed = session(w, hello, why, sizeof(why), &fatal, &hintMs);
            welcomed = welcomed && now_ns() - began >= LIVED_NS;
            Relay4_WsClose(w);
            h_lock();
            H.prevState = H.v.state;
            H.welcomed = 0;
            h_unlock();
            if (strcmp(why, "stop") == 0) {
                break;
            }
            if (strcmp(why, "bad_session") == 0) {
                /* the player's own sign-in: one more go with a renewed token; a given token (a test copy's) is not tried again */
                fatal = own || !badSessionAgain;
                badSessionAgain = 0;
            }
            fprintf(stderr, "bt3: hub: the connection ended: %s%s\n", why, fatal ? " (not tried again)" : "");
        }
        if (fatal) {
            SDL_strlcpy(end, why, sizeof(end));
            break;
        }
        /* a new series only after a connection that was welcomed and lasted: one that keeps being cut right after its
           welcome waits longer each time and counts in the attempts in a row like a failed one */
        tries = welcomed ? 1 : tries + 1;
        if (tries >= PORT_HUB_TRIES) {
            fprintf(stderr, "bt3: hub: %d attempts in a row without a connection that lasted: given up\n", tries);
            SDL_strlcpy(end, "gave_up", sizeof(end));
            fatal = 1;
            break;
        }
        delay = BACKOFF_FIRST_MS << (tries - 1);
        if (delay > BACKOFF_MAX_MS) {
            delay = BACKOFF_MAX_MS;
        }
        delay += (int)SDL_rand((Sint32)(delay / 4 + 1));
        if (hintMs > delay) {
            delay = hintMs;
        }
        h_lock();
        {
            PortHubEvent *e = ev_new(PORT_HUB_EV_LOST);
            SDL_strlcpy(e->word, why, sizeof(e->word));
            e->attempt = tries;
            e->retryInMs = delay;
        }
        H.v.state = PORT_HUB_RETRY;
        H.v.qc = 0; /* (part buscando102) */
        H.v.attempt = tries;
        H.v.retryInMs = delay;
        h_unlock();
        fprintf(stderr, "bt3: hub: next attempt (%d of %d) in %d ms\n", tries + 1, PORT_HUB_TRIES, delay);
        for (until = now_ns() + (uint64_t)delay * 1000000ull; now_ns() < until;) {
            if (stopped()) {
                goto out;
            }
            h_lock();
            H.v.retryInMs = (int)((until - now_ns()) / 1000000ull);
            h_unlock();
            SDL_Delay(50);
        }
    }
out:
    Port_Login_Wipe(tok, sizeof(tok));
    Port_Login_Wipe(hello, sizeof(hello));
    h_lock();
    Port_Login_Wipe(H.token, sizeof(H.token));
    H.welcomed = 0;
    while (H.outN > 0) {
        SDL_free(H.out[--H.outN]);
    }
    if (fatal && !H.stop) {
        H.v.state = PORT_HUB_FAILED;
        SDL_strlcpy(H.v.failWord, end, sizeof(H.v.failWord));
        ev_word(PORT_HUB_EV_FAILED, end, 0);
        fprintf(stderr, "bt3: hub: stopped: %s\n", end);
    } else {
        H.v.state = PORT_HUB_OFF;
        fprintf(stderr, "bt3: hub: disconnected\n");
    }
    H.alive = 0;
    h_unlock();
    return 0;
}

/* ================================================================================================================
 * The API (the game's thread)
 * ================================================================================================================ */
static void ensure_mutex(void) {
    if (H.m == NULL) {
        H.m = SDL_CreateMutex();
    }
}

int Port_Hub_Connect(const char *origin, const char *token) {
    SDL_Thread *th;
    const char *o = origin;
    ensure_mutex();
    h_lock();
    if (H.alive) {
        h_unlock();
        return 0;
    }
    if (o == NULL || o[0] == '\0') {
        o = SDL_getenv("BT3_RELAY_URL");
        if (o == NULL || o[0] == '\0') {
            o = Relay4_DefaultUrl();
        }
    }
    memset(&H.v, 0, sizeof(H.v));
    H.v.points = H.v.pingMs = H.v.window = -1;
    H.v.slot = H.v.team = -1;
    H.evHead = H.evN = 0;
    H.restoreNs = 0;
    H.prevState = PORT_HUB_OFF;
    H.key[0] = '\0';
    party_reset(); /* (part R6: the Hub says the group again after the welcome, if it kept it) */
    if (strlen(o) >= sizeof(H.origin) || !(strncmp(o, "ws://", 5) == 0 || strncmp(o, "wss://", 6) == 0 || strncmp(o, "http://", 7) == 0 || strncmp(o, "https://", 8) == 0) ||
        (token != NULL && strlen(token) >= sizeof(H.token))) {
        H.v.state = PORT_HUB_FAILED;
        SDL_strlcpy(H.v.failWord, token != NULL && strlen(token) >= sizeof(H.token) ? "bad_token" : "url", sizeof(H.v.failWord));
        ev_word(PORT_HUB_EV_FAILED, H.v.failWord, 1);
        h_unlock();
        fprintf(stderr, "bt3: hub: not connected: %s\n", token != NULL && strlen(token) >= sizeof(H.token) ? "the token is too long" : "the meeting point's address is not ws://, wss://, http:// or https://");
        return -1;
    }
    SDL_strlcpy(H.origin, o, sizeof(H.origin));
    H.ownToken = token != NULL;
    if (token != NULL) {
        SDL_strlcpy(H.token, token, sizeof(H.token));
    }
    H.stop = 0;
    H.v.state = PORT_HUB_CONNECTING;
    H.alive = 1;
    th = SDL_CreateThread(hub_thread, "hub", NULL);
    if (th == NULL) {
        H.alive = 0;
        Port_Login_Wipe(H.token, sizeof(H.token));
        H.v.state = PORT_HUB_FAILED;
        SDL_strlcpy(H.v.failWord, "thread", sizeof(H.v.failWord));
        ev_word(PORT_HUB_EV_FAILED, "thread", 1);
        h_unlock();
        return -1;
    }
    SDL_DetachThread(th);
    h_unlock();
    return 1;
}

void Port_Hub_Disconnect(void) {
    if (H.m == NULL) {
        return;
    }
    h_lock();
    if (H.alive) {
        H.stop = 1;
    }
    H.welcomed = 0;
    if (H.v.state != PORT_HUB_FAILED) {
        H.v.state = PORT_HUB_OFF;
    }
    matched_clear();
    party_reset(); /* (part R6) */
    h_unlock();
}

int Port_Hub_Search(int mode, int rank, int conn, int nm) {
    static const char *const ranks[] = {"similar", "higher", "any"}, *const conns[] = {"best", "good", "any"}, *const nms[] = {"any", "on", "off"};
    char json[200];
    int ok = 0;
    ensure_mutex();
    h_lock();
    if ((mode != PORT_HUB_MODE_RANKED && mode != PORT_HUB_MODE_QUICK) || rank < 0 || rank > 2 || conn < 0 || conn > 2 || nm < 0 || nm > 2) {
        local_error("bad_search");
    } else if (!H.alive || !H.welcomed) {
        local_error("not_connected");
    } else if (H.v.state != PORT_HUB_IDLE && H.v.state != PORT_HUB_MATCHED) {
        local_error("searching");
    } else if (mode == PORT_HUB_MODE_RANKED && !H.v.rankedOn) {
        local_error(H.v.rankedWhy[0] != '\0' ? H.v.rankedWhy : "ranked_off");
    } else if (mode == PORT_HUB_MODE_QUICK && !H.v.quickOn) {
        local_error("quick_off");
    } else {
        SDL_snprintf(json, sizeof(json), "{\"t\":\"search\",\"mode\":\"%s\",\"prefs\":{\"rank\":\"%s\",\"conn\":\"%s\",\"nm\":\"%s\"}}",
                     mode == PORT_HUB_MODE_RANKED ? "ranked" : "quick", ranks[rank], conns[conn], nms[nm]);
        if (out_queue(json)) {
            search_clear();
            matched_clear();
            H.v.state = PORT_HUB_ASKED;
            H.v.mode = mode;
            H.v.nm = mode == PORT_HUB_MODE_QUICK ? nm : PORT_HUB_NM_ON;
            ok = 1;
            fprintf(stderr, "bt3: hub: -> search %s (rank %s, conn %s, nm %s)\n", mode == PORT_HUB_MODE_RANKED ? "ranked" : "quick", ranks[rank], conns[conn], nms[nm]);
        }
    }
    h_unlock();
    return ok;
}

int Port_Hub_Cancel(void) {
    int ok = 0;
    ensure_mutex();
    h_lock();
    if (H.v.state != PORT_HUB_ASKED && H.v.state != PORT_HUB_SEARCHING && H.v.state != PORT_HUB_FOUND) {
        local_error(H.welcomed ? "not_searching" : "not_connected");
    } else if (out_queue("{\"t\":\"cancel\"}")) {
        ok = 1;
        fprintf(stderr, "bt3: hub: -> cancel\n");
    }
    h_unlock();
    return ok;
}

static int found_reply(int accept) {
    char json[96];
    int ok = 0;
    ensure_mutex();
    h_lock();
    if (H.v.state != PORT_HUB_FOUND || H.key[0] == '\0') {
        local_error(H.welcomed ? "no_found" : "not_connected");
    } else if (accept && H.v.iAccepted) {
        local_error("already_accepted");
    } else {
        SDL_snprintf(json, sizeof(json), "{\"t\":\"%s\",\"key\":\"%s\"}", accept ? "accept" : "decline", H.key);
        if (out_queue(json)) {
            ok = 1;
            if (accept) {
                H.v.iAccepted = 1;
            }
            fprintf(stderr, "bt3: hub: -> %s\n", accept ? "accept" : "decline");
        }
    }
    h_unlock();
    return ok;
}
int Port_Hub_Accept(void) {
    return found_reply(1);
}
int Port_Hub_Decline(void) {
    return found_reply(0);
}

void Port_Hub_View(PortHubView *v) {
    if (H.m == NULL) {
        memset(v, 0, sizeof(*v));
        v->points = v->pingMs = v->window = v->slot = v->team = -1;
        return;
    }
    h_lock();
    *v = H.v;
    if (H.hasSince && (H.v.state == PORT_HUB_SEARCHING || H.v.state == PORT_HUB_FOUND)) {
        int64_t w = (local_ms() + H.offsetMs - H.since) / 1000;
        v->waitS = w < 0 ? 0 : w > 100000000 ? 100000000 : (int)w;
    }
    if (H.v.state == PORT_HUB_FOUND) {
        uint64_t now = now_ns();
        v->acceptLeftMs = now >= H.foundUntilNs ? 0 : (int)((H.foundUntilNs - now) / 1000000ull);
    }
    h_unlock();
}

/* (part R4) The room of the last "matched", for gs/net_relay4.c Relay4_MenuOpenMatch (host to host: the pass never
   reaches the game's memory through this): its url and pass copied out and the pass wiped here (one use). 1 = given. */
int Port_Hub_MatchTicket(char *url, int urlSize, char *pass, int passSize) {
    int ok = 0;
    if (H.m == NULL || url == NULL || pass == NULL || urlSize < 44 || passSize < 33) {
        return 0;
    }
    h_lock();
    if (H.v.state == PORT_HUB_MATCHED && H.v.url[0] != '\0' && H.v.pass[0] != '\0') {
        SDL_strlcpy(url, H.v.url, (size_t)urlSize);
        SDL_strlcpy(pass, H.v.pass, (size_t)passSize);
        Port_Login_Wipe(H.v.pass, sizeof(H.v.pass));
        ok = 1;
    }
    h_unlock();
    return ok;
}

int Port_Hub_NextEvent(PortHubEvent *e) {
    int got = 0;
    if (H.m == NULL) {
        return 0;
    }
    h_lock();
    party_tick(); /* (part R6: the group's clocks make events too) */
    if (H.evN > 0) {
        *e = H.ev[H.evHead];
        H.evHead = (H.evHead + 1) % HUB_EVENTS;
        H.evN--;
        got = 1;
    }
    h_unlock();
    return got;
}

int Port_Hub_SendJson(const char *json) {
    JsonDoc d;
    char type[24];
    int ok = 0;
    size_t n = json != NULL ? strlen(json) : 0;
    ensure_mutex();
    memset(&d, 0, sizeof(d));
    if (n == 0 || n > PORT_HUB_OUT_MAX) {
        h_lock();
        local_error("too_big");
        h_unlock();
        return 0;
    }
    if (Json_Parse(&d, json, n, HUB_JTOKS, HUB_DEPTH) != JSON_OK || Json_Type(&d, 0) != JSON_OBJECT ||
        !Json_String(&d, Json_Get(&d, 0, "t"), type, sizeof(type)) || type[0] == '\0' || strcmp(type, "hello") == 0) {
        Json_Free(&d);
        h_lock();
        local_error("bad_json");
        h_unlock();
        return 0;
    }
    Json_Free(&d);
    h_lock();
    if (out_queue(json)) {
        ok = 1;
        fprintf(stderr, "bt3: hub: -> %s (%d bytes, sent as it is)\n", type, (int)n);
    }
    h_unlock();
    return ok;
}

void Port_Hub_SetOtherHook(PortHubOtherHook hook) {
    ensure_mutex();
    h_lock();
    H.hook = hook;
    h_unlock();
}

/* ---- (part R6) groups and invitations ---- */
static void local_error_ms(const char *word, int retryInMs) {
    local_error(word);
    H.ev[(H.evHead + H.evN - 1) % HUB_EVENTS].retryInMs = retryInMs;
}

void Port_Hub_Party(PortHubParty *p) {
    uint64_t now;
    int k;
    if (H.m == NULL) {
        memset(p, 0, sizeof(*p));
        return;
    }
    h_lock();
    party_tick();
    *p = H.P;
    now = now_ns();
    p->outLeftS = H.P.outState == PORT_HUB_OUT_PENDING && H.outUntilNs > now ? (int)((H.outUntilNs - now + 999999999ull) / 1000000000ull) : 0;
    for (k = 0; k < H.P.inN; k++) {
        p->in[k].leftS = H.inUntilNs[k] > now ? (int)((H.inUntilNs[k] - now + 999999999ull) / 1000000000ull) : 0;
    }
    p->nextInviteS = (invite_room_ms() + 999) / 1000;
    h_unlock();
}

int Port_Hub_Invite(const char *nick) {
    char json[96];
    int ok = 0, ms;
    ensure_mutex();
    h_lock();
    if (!H.alive || !H.welcomed) {
        local_error("not_connected");
    } else if (H.guest) {
        local_error("invite_needs_account");
    } else if (nick == NULL || !nick_ok(nick)) {
        local_error("bad_invite");
    } else if (H.v.nick[0] != '\0' && SDL_strcasecmp(nick, H.v.nick) == 0) {
        local_error("invite_self");
    } else if (H.v.state == PORT_HUB_ASKED || H.v.state == PORT_HUB_SEARCHING || H.v.state == PORT_HUB_FOUND) {
        local_error("already_searching");
    } else if (H.P.members > 0 && !H.P.leader) {
        local_error("not_leader");
    } else if (H.P.members >= 2) {
        local_error("party_full");
    } else if (out_open()) {
        local_error("invite_busy"); /* (PORT_HUB_INVITE_OPEN: one at a time) */
    } else if ((ms = invite_room_ms()) > 0) {
        local_error_ms("invite_rate", ms);
    } else if ((ms = said_no_left_ms(nick)) > 0) {
        local_error_ms("invite_again", ms);
    } else {
        SDL_snprintf(json, sizeof(json), "{\"t\":\"invite\",\"nick\":\"%s\"}", nick); /* (nick_ok: nothing to escape) */
        if (out_queue(json)) {
            ok = 1;
            H.invAtNs[H.invAt] = now_ns();
            H.invAt = (H.invAt + 1) % PORT_HUB_INVITES_PER_MIN;
            H.P.outState = PORT_HUB_OUT_ASKED;
            SDL_strlcpy(H.P.outNick, nick, sizeof(H.P.outNick));
            H.P.outWord[0] = '\0';
            H.P.outRetryS = 0;
            H.outId[0] = H.lostOutId[0] = '\0';
            fprintf(stderr, "bt3: hub: -> invite \"%s\"\n", nick);
        }
    }
    if (!ok && H.P.outState != PORT_HUB_OUT_ASKED && H.P.outState != PORT_HUB_OUT_PENDING && nick != NULL) {
        /* (what the page shows: the refusal and its wait) */
        PortHubEvent *e = &H.ev[(H.evHead + H.evN - 1) % HUB_EVENTS];
        if (H.evN > 0 && e->kind == PORT_HUB_EV_ERROR && e->local) {
            H.P.outState = PORT_HUB_OUT_REFUSED;
            SDL_strlcpy(H.P.outNick, nick, sizeof(H.P.outNick));
            SDL_strlcpy(H.P.outWord, e->word, sizeof(H.P.outWord));
            H.P.outRetryS = (e->retryInMs + 999) / 1000;
        }
    }
    h_unlock();
    return ok;
}

int Port_Hub_InviteCancel(void) {
    char json[80];
    int ok = 0;
    ensure_mutex();
    h_lock();
    if (H.P.outState != PORT_HUB_OUT_PENDING || H.outId[0] == '\0') {
        local_error(H.welcomed ? "no_invite" : "not_connected");
    } else {
        SDL_snprintf(json, sizeof(json), "{\"t\":\"inviteCancel\",\"id\":\"%s\"}", H.outId);
        if (out_queue(json)) {
            ok = 1;
            fprintf(stderr, "bt3: hub: -> inviteCancel\n");
        }
    }
    h_unlock();
    return ok;
}

int Port_Hub_InviteReply(int accept) {
    char json[96];
    int ok = 0;
    ensure_mutex();
    h_lock();
    party_tick();
    if (H.P.inN == 0 || H.P.in[0].replied) {
        local_error(H.welcomed ? "no_invite" : "not_connected");
    } else {
        SDL_snprintf(json, sizeof(json), "{\"t\":\"inviteReply\",\"id\":\"%s\",\"accept\":%s}", H.inId[0], accept ? "true" : "false");
        if (out_queue(json)) {
            ok = 1;
            fprintf(stderr, "bt3: hub: -> inviteReply %s to \"%s\"\n", accept ? "yes" : "no", H.P.in[0].nick);
            if (accept) {
                H.P.in[0].replied = 1; /* (the group follows, or inviteExpired "unavailable") */
            } else {
                in_remove(0); /* (the Hub tells the one who invited; nothing comes back to us) */
            }
        }
    }
    h_unlock();
    return ok;
}

/* (part menus12, B) This player's saved favourite for the group partner's menu ({t:"look"}): sent once a connection and
   whenever it changes (the menu calls it every frame; nothing goes while it is the same). 1 = sent. */
int Port_Hub_Look(int c, int cos, int dmg) {
    char j[80];
    int send;
    ensure_mutex();
    c = c >= 0 && c <= 160 ? c : -1;
    cos = c >= 0 && cos >= 0 && cos <= 3 ? cos : 0;
    dmg = c >= 0 && dmg != 0;
    h_lock();
    send = H.welcomed && (!H.lookSent || H.lookC != c || H.lookCos != cos || H.lookDmg != dmg);
    if (send) {
        H.lookSent = 1;
        H.lookC = c;
        H.lookCos = cos;
        H.lookDmg = dmg;
    }
    h_unlock();
    if (!send) {
        return 0;
    }
    SDL_snprintf(j, sizeof(j), "{\"t\":\"look\",\"c\":%d,\"cos\":%d,\"dmg\":%s}", c, cos, dmg ? "true" : "false");
    fprintf(stderr, "bt3: hub: -> look: character %d, costume %d%s\n", c, cos, dmg ? " (battle-damaged)" : "");
    return Port_Hub_SendJson(j);
}

int Port_Hub_PartyLeave(void) {
    int ok = 0;
    ensure_mutex();
    h_lock();
    if (H.P.members == 0) {
        local_error(H.welcomed ? "no_party" : "not_connected");
    } else if (out_queue("{\"t\":\"party\",\"op\":\"leave\"}")) {
        ok = 1;
        fprintf(stderr, "bt3: hub: -> party leave\n");
    }
    h_unlock();
    return ok;
}

/* ================================================================================================================
 * (testing) BT3_TEST_HUB=<script>: the client driven WITHOUT a screen, on the game's thread (plat_stub.c Port_VBlank
 * every blank, as gs/net.c Port_NetMenuTest); every event in the log ("bt3: hub test: ..."), the end with exit 0.
 * Refused BEFORE any request (exit 3) unless the meeting point is a local one (BT3_RELAY_URL = ws://127.0.0.1:<port>,
 * read with SDL_getenv) and the token a test copy's (BT3_TT_TOKEN): a test never reaches the real Worker or sign-in.
 * Steps, separated by ",", arguments by ":":
 *   connect | disconnect | search:<ranked|quick>[:<similar|higher|any>[:<best|good|any>[:<any|on|off>]]] | cancel |
 *   accept | decline | wait:<event>[:<seconds, 60>[:<word>]] (event = wait welcome queued suggest found foundStatus
 *   requeued dropped matched error lost failed other; with a word, only an event with that word / reason / code) |
 *   state:<off|connecting|idle|asked|searching|found|matched|retry|failed> (the state now must be that: else exit 6) |
 *   view (the state now, only shown) |
 *   sleep:<seconds> | send:<unknown|big|bad|hello|search|badkey|cancel> (Port_Hub_SendJson with a test message) |
 *   flood:<n> (n unknown messages at once: the send cap refuses the extra) | say:<text> | end[:<exit code>]
 *   (part R6) invite:<nick> | rawinvite:<nick> (sent as it is, past this client's checks: the Hub's rules) | invcancel |
 *   reply:<yes|no> | leave | party (the group now, only shown) | (part menus12, B) look:<c>:<cos>:<dmg> (Port_Hub_Look) |
 *   partywant:<members>[:<leader 0|1>[:<partner>]] | outwant:<our invitation's state>[:<word>] | inwant:<count>[:<nick>]
 *   (exit 6 when not so) | bot:<nick> (the last step: see bot_step); wait: also party inviteSent invited inviteResult
 *   inviteExpired (the word: the result / why)
 *   (part R4) room[:<seconds, 120>] (after "matched": the matchmaker's room entered as the online menu does,
 *   Relay4_MenuOpenMatch; its session asked when it begins, Port_NetMenuSessionAsk, and the script goes on when the
 *   session is over, or at once when the room ended before it) | roomleave:<seconds> (the room entered, then left
 *   that many seconds later if its session has not begun: a player who does not come) | goto:<k> (on from the k-th
 *   step, 0 the first) | mmbot:<quick|ranked|alt>[:<n>[:<s>]] (alt: quick, and every s seconds (40) in the queue
 *   cancelled for the other mode) (the last step: from then on it searches when idle, accepts every
 *   Match found 1.5 s later (declines the first n), enters the room and plays its session, and searches again, until
 *   the Hub gives up or BT3_TEST_HUB_CAP: the other players for a person at a window, match_tests mode_r4.cmd)
 * BT3_TEST_HUB_CAP = the run's cap in seconds (default 900: exit 5). Unset: it returns at once.
 * ================================================================================================================ */
static const char *ev_name(int k) {
    static const char *const n[] = {"none", "wait", "welcome", "queued", "suggest", "found", "foundStatus", "requeued", "dropped",
                                    "matched", "error", "lost", "failed", "other",
                                    "party", "inviteSent", "invited", "inviteResult", "inviteExpired"}; /* (part R6) */
    return k >= 0 && k <= PORT_HUB_EV_LAST ? n[k] : "?";
}
static const char *out_name(int s) {
    static const char *const n[] = {"none", "asked", "pending", "accepted", "declined", "no_answer", "cancelled", "refused"};
    return s >= 0 && s <= PORT_HUB_OUT_REFUSED ? n[s] : "?";
}
static void party_show(const char *want) {
    PortHubParty p;
    Port_Hub_Party(&p);
    fprintf(stderr, "bt3: hub test: party%s%s: members %d leader %d code %s mate \"%s\" mateLeader %d why \"%s\" out %s \"%s\" left %d word \"%s\" retry %d next %d in %d%s%s%s\n",
            want[0] ? " (want " : "", want[0] ? want : "", p.members, p.leader, p.code[0] ? "(6 letters)" : "-", p.mateNick, p.mateLeader, p.why,
            out_name(p.outState), p.outNick, p.outLeftS, p.outWord, p.outRetryS, p.nextInviteS, p.inN, p.inN ? " first \"" : "",
            p.inN ? p.in[0].nick : "", p.inN ? "\"" : "");
}
/* (part R6, testing) BT3_TEST_HUB step bot:<nick>: from then on this copy plays "the other account" for a person at a
   window (match_tests mode_r6.cmd): it answers every invitation it gets 3 s later, no the first time, yes the next,
   and so on; in a group with a partner it leads it leaves after 45 s; in the partner's group it stays; alone it invites
   <nick> 20 s after starting and again 30 s after each invitation of its own ends (this client's caps apply: after a
   "no" from <nick>, 5 min). It ends (exit 0) when the Hub gives up (the Worker closed) or at BT3_TEST_HUB_CAP. */
static void test_exit(int code);
static void bot_step(const char *target) {
    static uint64_t replyNs, leaveNs, inviteNs;
    static int answers, lastOut = -1;
    PortHubView v;
    PortHubParty p;
    uint64_t now = now_ns();
    Port_Hub_View(&v);
    if (v.state == PORT_HUB_FAILED) {
        fprintf(stderr, "bt3: hub test: bot: the Hub gave up (%s): done\n", v.failWord);
        test_exit(0);
    }
    if (v.state != PORT_HUB_IDLE) {
        return;
    }
    Port_Hub_Party(&p);
    if (p.outState != lastOut) {
        if (lastOut == PORT_HUB_OUT_PENDING || lastOut == PORT_HUB_OUT_ASKED) {
            inviteNs = now + 30000000000ull; /* (an invitation of its own ended) */
        }
        lastOut = p.outState;
    }
    if (inviteNs == 0) {
        inviteNs = now + 20000000000ull;
    }
    if (p.inN > 0 && !p.in[0].replied) {
        if (replyNs == 0) {
            replyNs = now + 3000000000ull;
        } else if (now >= replyNs) {
            int yes = answers % 2 == 1;
            answers++;
            fprintf(stderr, "bt3: hub test: bot: answers %s to \"%s\" -> %d\n", yes ? "yes" : "no", p.in[0].nick, Port_Hub_InviteReply(yes));
            replyNs = 0;
        }
        return;
    }
    replyNs = 0;
    if (p.members == 2 && p.leader) {
        if (leaveNs == 0) {
            leaveNs = now + 45000000000ull;
        } else if (now >= leaveNs) {
            fprintf(stderr, "bt3: hub test: bot: leaves its group -> %d\n", Port_Hub_PartyLeave());
            leaveNs = 0;
            inviteNs = now + 30000000000ull;
        }
        return;
    }
    leaveNs = 0;
    if (p.members == 2 || p.outState == PORT_HUB_OUT_ASKED || p.outState == PORT_HUB_OUT_PENDING) {
        return;
    }
    if (now >= inviteNs) {
        fprintf(stderr, "bt3: hub test: bot: invites \"%s\" -> %d\n", target, Port_Hub_Invite(target));
        inviteNs = now + 30000000000ull;
    }
}
static const char *state_name(int s) {
    static const char *const n[] = {"off", "connecting", "idle", "asked", "searching", "found", "matched", "retry", "failed"};
    return s >= 0 && s <= PORT_HUB_FAILED ? n[s] : "?";
}
static void test_exit(int code) {
    fprintf(stderr, "bt3: hub test: end (exit %d)\n", code);
    fflush(NULL);
    exit(code);
}

void Port_HubTest(void) {
    static int on = -1, pos, waiting, waitKind, sleeping;
    static char script[1600], waitWord[32];
    static uint64_t startNs, capNs, untilNs, waitNs;
    static struct { int kind; char word[32]; } back[64];
    static int backN;
    static char botTarget[48]; /* (part R6) bot:<nick>: "" = off */
    static int roomSt, roomEnded;     /* (part R4) room: 1 opening, 2 in the room, 3 its session */
    static uint64_t roomUntilNs, roomLeaveNs;
    static int mmBot, mmDeclines, mmAnswered, mmAltS; /* (part R4) mmbot:<quick|ranked|alt>[:<declines>[:<seconds>]] */
    static uint64_t mmAnswerNs, mmNextNs, mmSearchNs;
    PortHubEvent e;
    char step[200], *arg[5];
    int na, k;
    size_t len;

    if (on == 0) {
        return;
    }
    if (on < 0) {
        const char *s = SDL_getenv("BT3_TEST_HUB"), *url = SDL_getenv("BT3_RELAY_URL"), *tok = SDL_getenv("BT3_TT_TOKEN"), *cap = SDL_getenv("BT3_TEST_HUB_CAP");
        size_t n;
        on = s != NULL && s[0] != '\0';
        if (!on) {
            return;
        }
        n = url != NULL ? strlen(url) : 0;
        if (url == NULL || strncmp(url, "ws://127.0.0.1:", 15) != 0 || n == 15 || n > 20 || strspn(url + 15, "0123456789") != n - 15 || url[15] == '0' ||
            tok == NULL || tok[0] == '\0' || strlen(s) >= sizeof(script)) {
            fprintf(stderr, "bt3: hub test: refused: it needs BT3_RELAY_URL=ws://127.0.0.1:<port> (a local meeting point) and BT3_TT_TOKEN "
                            "(a test copy's), and a script under %d characters: nothing was asked of anyone\n", (int)sizeof(script));
            fflush(NULL);
            exit(3);
        }
        SDL_strlcpy(script, s, sizeof(script));
        startNs = now_ns();
        capNs = (uint64_t)(cap != NULL && atoi(cap) > 0 ? atoi(cap) : 900) * 1000000000ull;
        fprintf(stderr, "bt3: hub test: script \"%s\" against %s\n", script, url);
    }
    /* every event, in order; those no wait has taken yet are kept (a wait takes the first one of its kind that came after
       the event the wait before it took: two messages that come in one blank are both seen) */
    while (Port_Hub_NextEvent(&e)) {
        if (backN == (int)(sizeof(back) / sizeof(back[0]))) {
            memmove(back, back + 1, sizeof(back[0]) * (size_t)(backN - 1));
            backN--;
        }
        back[backN].kind = e.kind;
        SDL_strlcpy(back[backN].word, e.word, sizeof(back[backN].word));
        backN++;
        fprintf(stderr, "bt3: hub test: event %s%s%s%s%s mode %s waitS %d window %d acceptInS %d accepted %d/%d slot %d team %d maxFights %d attempt %d retryInMs %d untilS %d fatal %d local %d group %d%s%s\n",
                ev_name(e.kind), e.word[0] ? " " : "", e.word, e.detail[0] ? " " : "", e.detail, mode_name(e.mode), e.waitS, e.window, e.acceptInS, e.accepted, e.of,
                e.slot, e.team, e.maxFights, e.attempt, e.retryInMs, e.untilS, e.fatal, e.local, e.group, e.kind == PORT_HUB_EV_OTHER ? " text " : "",
                e.kind == PORT_HUB_EV_OTHER ? e.text : "");
    }
    if (roomSt != 0) { /* (part R4) room / roomleave: the matchmaker's room, then its session, as the online menu does */
        Relay4MenuView rv;
        uint64_t now = now_ns();
        if (roomSt == 1) {
            int r = Relay4_MenuOpenMatch();
            if (r > 0) {
                fprintf(stderr, "bt3: hub test: room: entering the matchmaker's room\n");
                roomSt = 2;
            } else if (r < 0) {
                Relay4_MenuView(&rv);
                fprintf(stderr, "bt3: hub test: room: not entered (end %d %s)\n", rv.end, rv.endWord);
                roomSt = 0;
            }
            return;
        }
        if (roomSt == 2) {
            Relay4_MenuView(&rv);
            if (rv.phase == 3) {
                roomEnded = Port_NetSessionsEnded();
                fprintf(stderr, "bt3: hub test: room: the session begins (slot %d of the room) -> %d\n", rv.slot, Port_NetMenuSessionAsk());
                roomSt = 3;
            } else if (rv.phase == -1) {
                fprintf(stderr, "bt3: hub test: room: ended before its session (end %d %s, slots %x)\n", rv.end, rv.endWord, rv.endSlots);
                Relay4_MenuLeave();
                roomSt = 0;
            } else if (roomLeaveNs != 0 && now >= roomLeaveNs) {
                fprintf(stderr, "bt3: hub test: roomleave: this copy leaves the room before its session (phase %d)\n", rv.phase);
                Relay4_MenuLeave();
                roomSt = 0;
            } else if (now >= roomUntilNs) {
                fprintf(stderr, "bt3: hub test: TIMEOUT: the room's session did not begin\n");
                Relay4_MenuLeave();
                test_exit(4);
            }
            return;
        }
        if (Port_NetSessionsEnded() != roomEnded) {
            Relay4_MenuView(&rv);
            fprintf(stderr, "bt3: hub test: room: back from the session (end %d %s, slots %x; this player left: %d)\n", rv.end, rv.endWord, rv.endSlots,
                    Port_NetMenuLastLeave());
            roomSt = 0;
        }
        return;
    }
    if (mmBot != 0) { /* (part R4) mmbot: searches, accepts (declines the first N), enters the room, again; no more steps */
        PortHubView v;
        uint64_t now = now_ns();
        if (now - startNs > capNs) {
            fprintf(stderr, "bt3: hub test: the run's cap (BT3_TEST_HUB_CAP) was reached\n");
            test_exit(5);
        }
        Port_Hub_View(&v);
        if (v.state == PORT_HUB_FAILED) {
            fprintf(stderr, "bt3: hub test: mmbot: the Hub gave up (%s): done\n", v.failWord);
            test_exit(0);
        }
        if (v.state == PORT_HUB_FOUND || v.state == PORT_HUB_MATCHED) {
            mmSearchNs = now; /* (alt: the time in the queue starts again after a Match found) */
        }
        if (v.state == PORT_HUB_FOUND && !v.iAccepted && !mmAnswered) {
            if (mmAnswerNs == 0) {
                mmAnswerNs = now + 1500000000ull; /* (a person's moment) */
            } else if (now >= mmAnswerNs) {
                mmAnswered = 1;
                mmAnswerNs = 0;
                if (mmDeclines > 0) {
                    mmDeclines--;
                    fprintf(stderr, "bt3: hub test: mmbot: declines -> %d\n", Port_Hub_Decline());
                    mmNextNs = now + 6000000000ull;
                } else {
                    fprintf(stderr, "bt3: hub test: mmbot: accepts -> %d\n", Port_Hub_Accept());
                }
            }
            return;
        }
        if (v.state != PORT_HUB_FOUND) {
            mmAnswered = 0;
            mmAnswerNs = 0;
        }
        if (v.state == PORT_HUB_MATCHED && v.pass[0] != '\0') {
            fprintf(stderr, "bt3: hub test: mmbot: matched: entering the room\n");
            roomSt = 1;
            roomLeaveNs = 0;
            roomUntilNs = now + 120000000000ull;
            mmNextNs = now + 4000000000ull;
            return;
        }
        if (mmAltS > 0 && v.state == PORT_HUB_SEARCHING && mmSearchNs != 0 && now - mmSearchNs > (uint64_t)mmAltS * 1000000000ull) {
            fprintf(stderr, "bt3: hub test: mmbot: %d s in the queue: cancels, the other mode next -> %d\n", mmAltS, Port_Hub_Cancel());
            mmBot = mmBot == PORT_HUB_MODE_RANKED ? PORT_HUB_MODE_QUICK : PORT_HUB_MODE_RANKED;
            mmSearchNs = 0;
            mmNextNs = now + 4000000000ull; /* (the Hub's 3 s after a cancel) */
            return;
        }
        if ((v.state == PORT_HUB_IDLE || v.state == PORT_HUB_MATCHED) && now >= mmNextNs) {
            fprintf(stderr, "bt3: hub test: mmbot: searches %s -> %d\n", mmBot == PORT_HUB_MODE_RANKED ? "ranked" : "quick",
                    Port_Hub_Search(mmBot, PORT_HUB_RANK_ANY, PORT_HUB_CONN_ANY, PORT_HUB_NM_ANY));
            mmNextNs = now + 5000000000ull;
            mmSearchNs = now;
        }
        return;
    }
    if (botTarget[0] != '\0') { /* (part R6) the bot: no more steps */
        if (now_ns() - startNs > capNs) {
            fprintf(stderr, "bt3: hub test: the run's cap (BT3_TEST_HUB_CAP) was reached\n");
            test_exit(5);
        }
        bot_step(botTarget);
        return;
    }
    if (waiting) {
        for (k = 0; k < backN; k++) {
            if (back[k].kind == waitKind && (waitWord[0] == '\0' || strcmp(waitWord, back[k].word) == 0)) {
                memmove(back, back + k + 1, sizeof(back[0]) * (size_t)(backN - k - 1));
                backN -= k + 1;
                waiting = 0;
                fprintf(stderr, "bt3: hub test: got %s%s%s after %d ms\n", ev_name(waitKind), waitWord[0] ? " " : "", waitWord, (int)((now_ns() - waitNs) / 1000000ull));
                break;
            }
        }
    }
    if (now_ns() - startNs > capNs) {
        fprintf(stderr, "bt3: hub test: the run's cap (BT3_TEST_HUB_CAP) was reached\n");
        test_exit(5);
    }
    if (waiting) {
        if (now_ns() > untilNs) {
            fprintf(stderr, "bt3: hub test: TIMEOUT waiting for %s%s%s\n", ev_name(waitKind), waitWord[0] ? " " : "", waitWord);
            test_exit(4);
        }
        return;
    }
    if (sleeping) {
        if (now_ns() < untilNs) {
            return;
        }
        sleeping = 0;
    }
    /* the next step */
    len = strlen(script);
    if ((size_t)pos >= len) {
        test_exit(0);
    }
    k = 0;
    while ((size_t)pos < len && script[pos] != ',' && k < (int)sizeof(step) - 1) {
        step[k++] = script[pos++];
    }
    step[k] = '\0';
    while ((size_t)pos < len && script[pos] != ',') {
        pos++;
    }
    if ((size_t)pos < len) {
        pos++;
    }
    for (na = 0, arg[0] = step; na < 5;) {
        char *c = strchr(arg[na], ':');
        na++;
        if (c == NULL || na == 5) {
            break;
        }
        *c = '\0';
        arg[na] = c + 1;
    }
    for (k = na; k < 5; k++) {
        arg[k] = (char *)"";
    }
    fprintf(stderr, "bt3: hub test: step %s%s%s\n", arg[0], arg[1][0] ? " " : "", arg[1]);
    if (strcmp(arg[0], "connect") == 0) {
        fprintf(stderr, "bt3: hub test: connect -> %d\n", Port_Hub_Connect(SDL_getenv("BT3_RELAY_URL"), SDL_getenv("BT3_TT_TOKEN")));
    } else if (strcmp(arg[0], "disconnect") == 0) {
        Port_Hub_Disconnect();
    } else if (strcmp(arg[0], "search") == 0) {
        static const char *const rk[] = {"similar", "higher", "any"}, *const cn[] = {"best", "good", "any"}, *const nm[] = {"any", "on", "off"};
        int m = strcmp(arg[1], "ranked") == 0 ? PORT_HUB_MODE_RANKED : strcmp(arg[1], "quick") == 0 ? PORT_HUB_MODE_QUICK : PORT_HUB_MODE_NONE;
        int r = 0, c = 2, n = 0, i;
        for (i = 0; i < 3; i++) {
            if (strcmp(arg[2], rk[i]) == 0) {
                r = i;
            }
            if (strcmp(arg[3], cn[i]) == 0) {
                c = i;
            }
            if (strcmp(arg[4], nm[i]) == 0) {
                n = i;
            }
        }
        fprintf(stderr, "bt3: hub test: search -> %d\n", Port_Hub_Search(m, r, c, n));
    } else if (strcmp(arg[0], "cancel") == 0) {
        fprintf(stderr, "bt3: hub test: cancel -> %d\n", Port_Hub_Cancel());
    } else if (strcmp(arg[0], "accept") == 0) {
        fprintf(stderr, "bt3: hub test: accept -> %d\n", Port_Hub_Accept());
    } else if (strcmp(arg[0], "decline") == 0) {
        fprintf(stderr, "bt3: hub test: decline -> %d\n", Port_Hub_Decline());
    } else if (strcmp(arg[0], "wait") == 0) {
        int s = arg[2][0] ? atoi(arg[2]) : 60;
        waitKind = -1;
        for (k = 1; k <= PORT_HUB_EV_LAST; k++) {
            if (strcmp(arg[1], ev_name(k)) == 0) {
                waitKind = k;
            }
        }
        if (waitKind < 0) {
            fprintf(stderr, "bt3: hub test: no such event \"%s\"\n", arg[1]);
            test_exit(6);
        }
        SDL_strlcpy(waitWord, arg[3], sizeof(waitWord));
        waiting = 1;
        waitNs = now_ns();
        untilNs = waitNs + (uint64_t)(s > 0 ? s : 60) * 1000000000ull;
    } else if (strcmp(arg[0], "state") == 0 || strcmp(arg[0], "view") == 0) {
        PortHubView v;
        Port_Hub_View(&v);
        if (arg[0][0] == 'v') {
            arg[1] = (char *)state_name(v.state); /* (view: only shown, whatever the state) */
        }
        fprintf(stderr, "bt3: hub test: state %s (want %s): nick \"%s\" points %d letter \"%s\" ranked %d quick %d mode %s waitS %d window %d acceptLeftMs %d accepted %d/%d slot %d team %d maxFights %d url %s pass %s rules %s fail \"%s\" attempt %d pingMs %d\n",
                state_name(v.state), arg[1], v.nick, v.points, v.letter, v.rankedOn, v.quickOn, mode_name(v.mode), v.waitS, v.window, v.acceptLeftMs, v.accepted, v.of, v.slot,
                v.team, v.maxFights, v.url[0] ? "yes" : "-", v.pass[0] ? "(32 hex, not shown)" : "-", v.rules[0] ? v.rules : "-", v.failWord, v.attempt, v.pingMs);
        if (strcmp(state_name(v.state), arg[1]) != 0) {
            fprintf(stderr, "bt3: hub test: WRONG STATE\n");
            test_exit(6);
        }
    } else if (strcmp(arg[0], "sleep") == 0) {
        sleeping = 1;
        untilNs = now_ns() + (uint64_t)(atoi(arg[1]) > 0 ? atoi(arg[1]) : 1) * 1000000000ull;
    } else if (strcmp(arg[0], "send") == 0) {
        static char big[PORT_HUB_OUT_MAX + 200];
        const char *j = "{\"t\":\"zzz_test\",\"n\":1}";
        if (strcmp(arg[1], "big") == 0) {
            memset(big, 'x', sizeof(big) - 1);
            memcpy(big, "{\"t\":\"zzz_test\",\"pad\":\"", 23);
            big[sizeof(big) - 3] = '"';
            big[sizeof(big) - 2] = '}';
            big[sizeof(big) - 1] = '\0';
            j = big;
        } else if (strcmp(arg[1], "bad") == 0) {
            j = "{\"t\":\"zzz_test\",";
        } else if (strcmp(arg[1], "hello") == 0) {
            j = "{\"t\":\"hello\",\"p\":1}";
        } else if (strcmp(arg[1], "search") == 0) {
            j = "{\"t\":\"search\",\"mode\":\"quick\"}";
        } else if (strcmp(arg[1], "badkey") == 0) {
            j = "{\"t\":\"accept\",\"key\":\"0000000000000000\"}";
        } else if (strcmp(arg[1], "cancel") == 0) {
            j = "{\"t\":\"cancel\"}";
        }
        fprintf(stderr, "bt3: hub test: send %s -> %d\n", arg[1], Port_Hub_SendJson(j));
    } else if (strcmp(arg[0], "flood") == 0) {
        int n = atoi(arg[1]), i, sent = 0;
        for (i = 0; i < n && i < 100; i++) {
            sent += Port_Hub_SendJson("{\"t\":\"zzz_flood\"}");
        }
        fprintf(stderr, "bt3: hub test: flood %d -> %d queued, %d refused here\n", n, sent, n - sent);
    } else if (strcmp(arg[0], "invite") == 0) { /* (part R6) */
        fprintf(stderr, "bt3: hub test: invite %s -> %d\n", arg[1], Port_Hub_Invite(arg[1]));
    } else if (strcmp(arg[0], "rawinvite") == 0) { /* (the Hub's own rules: an invite sent past this client's checks) */
        char j[96];
        SDL_snprintf(j, sizeof(j), "{\"t\":\"invite\",\"nick\":\"%.32s\"}", arg[1]);
        fprintf(stderr, "bt3: hub test: rawinvite %s -> %d\n", arg[1], Port_Hub_SendJson(j));
    } else if (strcmp(arg[0], "invcancel") == 0) {
        fprintf(stderr, "bt3: hub test: invcancel -> %d\n", Port_Hub_InviteCancel());
    } else if (strcmp(arg[0], "reply") == 0) {
        fprintf(stderr, "bt3: hub test: reply %s -> %d\n", arg[1], Port_Hub_InviteReply(strcmp(arg[1], "yes") == 0));
    } else if (strcmp(arg[0], "look") == 0) { /* (part menus12, B) look:<c>:<cos>:<dmg 0|1>: this copy's saved favourite */
        fprintf(stderr, "bt3: hub test: look -> %d\n", Port_Hub_Look(arg[1] ? SDL_atoi(arg[1]) : -1, arg[2] ? SDL_atoi(arg[2]) : 0, arg[3] ? SDL_atoi(arg[3]) : 0));
    } else if (strcmp(arg[0], "leave") == 0) {
        fprintf(stderr, "bt3: hub test: leave -> %d\n", Port_Hub_PartyLeave());
    } else if (strcmp(arg[0], "party") == 0) {
        party_show("");
    } else if (strcmp(arg[0], "partywant") == 0 || strcmp(arg[0], "outwant") == 0 || strcmp(arg[0], "inwant") == 0) {
        /* partywant:<members>[:<leader 0|1>[:<partner's nick>]] | outwant:<none|asked|pending|accepted|declined|no_answer|cancelled|refused>[:<word>] |
           inwant:<count>[:<first's nick>]: the state now must be that (else exit 6) */
        PortHubParty p;
        int bad;
        char want[120];
        Port_Hub_Party(&p);
        SDL_snprintf(want, sizeof(want), "%s %s%s%s%s%s", arg[0], arg[1], arg[2][0] ? ":" : "", arg[2], arg[3][0] ? ":" : "", arg[3]);
        party_show(want);
        if (arg[0][0] == 'p') {
            bad = p.members != atoi(arg[1]) || (arg[2][0] && p.leader != atoi(arg[2])) || (arg[3][0] && SDL_strcasecmp(arg[3], p.mateNick) != 0);
        } else if (arg[0][0] == 'o') {
            bad = strcmp(out_name(p.outState), arg[1]) != 0 || (arg[2][0] && strcmp(arg[2], p.outWord) != 0);
        } else {
            bad = p.inN != atoi(arg[1]) || (arg[2][0] && (p.inN == 0 || SDL_strcasecmp(arg[2], p.in[0].nick) != 0));
        }
        if (bad) {
            fprintf(stderr, "bt3: hub test: WRONG PARTY STATE\n");
            test_exit(6);
        }
    } else if (strcmp(arg[0], "room") == 0 || strcmp(arg[0], "roomleave") == 0) { /* (part R4) */
        int s = atoi(arg[1]);
        roomSt = 1;
        roomLeaveNs = arg[0][4] == 'l' ? now_ns() + (uint64_t)(s > 0 ? s : 1) * 1000000000ull : 0;
        roomUntilNs = now_ns() + (uint64_t)(arg[0][4] != 'l' && s > 0 ? s : 120) * 1000000000ull;
    } else if (strcmp(arg[0], "mmbot") == 0) { /* (part R4) the last step: see above */
        mmBot = strcmp(arg[1], "ranked") == 0 ? PORT_HUB_MODE_RANKED : PORT_HUB_MODE_QUICK;
        mmDeclines = atoi(arg[2]);
        mmAltS = strcmp(arg[1], "alt") == 0 ? (atoi(arg[3]) > 0 ? atoi(arg[3]) : 40) : 0; /* alt: quick, then ranked, then quick... */
        fprintf(stderr, "bt3: hub test: mmbot on: %s, accepts every Match found (declines the first %d), enters the room, searches again\n",
                mmBot == PORT_HUB_MODE_RANKED ? "ranked" : "quick", mmDeclines);
    } else if (strcmp(arg[0], "goto") == 0) { /* (part R4) goto:<k>: on from the script's k-th step (0 = the first), a bot's loop */
        int want = atoi(arg[1]), n = 0;
        size_t i;
        for (i = 0, pos = 0; i < len && n < want; i++) {
            if (script[i] == ',') {
                n++;
                pos = (int)i + 1;
            }
        }
    } else if (strcmp(arg[0], "bot") == 0) {
        SDL_strlcpy(botTarget, arg[1][0] ? arg[1] : "nobody", sizeof(botTarget));
        fprintf(stderr, "bt3: hub test: bot on: it invites \"%s\" and answers invitations (no, yes, no...) until the Hub gives up\n", botTarget);
    } else if (strcmp(arg[0], "say") == 0) {
        fprintf(stderr, "bt3: hub test: say %s\n", arg[1]);
    } else if (strcmp(arg[0], "end") == 0) {
        test_exit(arg[1][0] ? atoi(arg[1]) : 0);
    } else {
        fprintf(stderr, "bt3: hub test: unknown step \"%s\"\n", arg[0]);
        test_exit(6);
    }
}
