/* (part R2) The signed-in player's own numbers for the online menu: see online_profile.h. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "json_lite.h"
#include "net_http.h"
#include "online_profile.h"

static PortOnlineProfile sProf = { PORT_OPROF_NONE, 0, "", 0, 0, -1, -1, 0, 0, 0, 0 };
static int sMeId, sWalletId; /* the calls under way (0 none) */
static int sMeGen; /* (part puntos15) the /me answers taken (Port_OnlineProfile_Gen) */
int Port_OnlineProfile_Gen(void) {
    return sMeGen;
}
static int sWalletGen; /* (part zeni15b) the wallet answers with a balance taken */
int Port_OnlineProfile_WalletGen(void) {
    return sWalletGen;
}

static int mate_nick_ok(const char *n); /* (part menus12: below) */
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
                v = Json_IntOr(&d, Json_Get(&d, 0, "favoriteCostume"), 0); /* (part menus12) */
                sProf.favCostume = v >= 0 && v <= 3 ? (int)v : 0;
                sProf.favDamaged = Json_Bool(&d, Json_Get(&d, 0, "favoriteDamaged"), 0) ? 1 : 0;
                sProf.state = PORT_OPROF_READY;
                sMeGen++; /* (part puntos15) */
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
                    sWalletGen++; /* (part zeni15b) */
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
    extern void Port_OnlineProfile_StatsForget(void);
    forget_calls();
    memset(&sProf, 0, sizeof(sProf));
    sProf.state = PORT_OPROF_NONE;
    sProf.favChara = sProf.favMap = -1;
    Port_OnlineProfile_StatsForget(); /* (part menus12) */
}

/* ---------- (part menus12) Profile's numbers and its Save (online_profile.h) ---------- */
#define PST_KEEP_MS (60 * 1000)
#define PST_CAP 10
#define PST_CAP_MS (10 * 60 * 1000)
static PortProfileStats sStats;
static uint64_t sStatsAt, sStatsCalls[PST_CAP];
static int sStatsId, sSaveId, sSaveState;
static char sSaveCode[32];
static int sSaveFav, sSaveCos, sSaveDmg, sSaveMap;
static char sSaveNick[20];

static int pst_room(void) {
    uint64_t now = SDL_GetTicks();
    int k, used = 0, old = 0;
    for (k = 0; k < PST_CAP; k++) {
        if (sStatsCalls[k] != 0 && now - sStatsCalls[k] < PST_CAP_MS) {
            used++;
        }
        if (sStatsCalls[k] < sStatsCalls[old]) {
            old = k;
        }
    }
    if (used >= PST_CAP) {
        return 0;
    }
    sStatsCalls[old] = now == 0 ? 1 : now;
    return 1;
}

void Port_OnlineProfile_AskStats(void) {
    uint64_t now = SDL_GetTicks();
    if (sStatsId != 0 || (sStatsAt != 0 && now - sStatsAt < PST_KEEP_MS)) {
        return;
    }
    if (!pst_room()) {
        fprintf(stderr, "bt3: online menu: profile's numbers: too many calls lately, not asked\n");
        return;
    }
    sStatsId = submit("/tagteam/me/profile", "profile's numbers");
    if (sStats.state != PORT_PSTAT_READY) {
        sStats.state = sStatsId != 0 ? PORT_PSTAT_LOADING : PORT_PSTAT_ERROR;
    }
}

static void pst_nick(const JsonDoc *d, int t, char *out, int size) {
    if (!Json_String(d, Json_Get(d, t, "nick"), out, (size_t)size)) {
        SDL_strlcpy(out, "-", (size_t)size);
    }
}

/* (part rachajuego13) a JSON number like 1.1 / 1.05 in hundredths (110, 105); 0 when it is not one from 1 to 9.99 */ int pst_hundredths(const JsonDoc *d, int t) {
    char num[24];
    int whole = 0, frac = 0, k, len, dot = -1;
    if (Json_Type(d, t) != JSON_NUMBER || (len = d->tok[t].end - d->tok[t].start) <= 0 || len >= (int)sizeof(num)) {
        return 0;
    }
    memcpy(num, d->text + d->tok[t].start, (size_t)len);
    num[len] = 0;
    for (k = 0; k < len; k++) {
        if (num[k] == '.' && dot < 0) {
            dot = k;
        } else if (num[k] < '0' || num[k] > '9') {
            return 0;
        } else if (dot < 0) {
            whole = whole * 10 + (num[k] - '0');
        } else if (k - dot <= 2) {
            frac += (num[k] - '0') * (k - dot == 1 ? 10 : 1);
        } else if (k - dot == 3 && num[k] >= '5') {
            frac++;
        }
        if (whole > 9) {
            return 0;
        }
    }
    return whole >= 1 ? whole * 100 + frac : 0;
}
 Port_OnlineProfile_StatsStale(void) {
    sStatsAt = 0;
}
 void pst_take(void) {
    JsonDoc d;
    NetHttpResult r;
    int got;
    if (sStatsId == 0) {
        return;
    }
    memset(&d, 0, sizeof(d));
    memset(&r, 0, sizeof(r));
    got = take(sStatsId, "profile's numbers", &d, &r);
    if (got < 0) {
        return;
    }
    sStatsId = 0;
    if (got == 1) {
        int rec = Json_Get(&d, 0, "recentMatches"), k, n = Json_Count(&d, rec);
        PortProfileStats s;
        memset(&s, 0, sizeof(s));
        s.state = PORT_PSTAT_READY;
        s.position = (int)Json_IntOr(&d, Json_Get(&d, 0, "position"), 0);
        s.played = (int)Json_IntOr(&d, Json_Get(&d, 0, "rankedPlayed"), 0);
        s.wins = (int)Json_IntOr(&d, Json_Get(&d, 0, "rankedWins"), 0);
        s.perfects = (int)Json_IntOr(&d, Json_Get(&d, 0, "rankedPerfects"), 0);
        s.wins1v2 = (int)Json_IntOr(&d, Json_Get(&d, 0, "ranked1v2Wins"), 0);
        s.revives = (int)Json_IntOr(&d, Json_Get(&d, 0, "rankedRevives"), 0);
        s.streak = (int)Json_IntOr(&d, Json_Get(&d, 0, "winStreak"), 0); /* (part rachajuego13) */
        s.streak = s.streak < 0 || s.streak > 100000 ? 0 : s.streak;
        s.streakMult = pst_hundredths(&d, Json_Get(&d, 0, "winStreakMult"));
        for (k = 0; k < n && s.nRecent < 3; k++) {
            int m = Json_At(&d, rec, k), pl = Json_Get(&d, m, "players"), j, np = Json_Count(&d, pl), r1 = 0;
            int64_t my = Json_IntOr(&d, Json_Get(&d, m, "myTeam"), -1), win = Json_IntOr(&d, Json_Get(&d, m, "winnerTeam"), -1);
            PortProfileFight *f = &s.recent[s.nRecent++];
            f->result = win != 0 && win != 1 ? -1 : win == my ? 1 : 0;
            f->delta = (int)Json_IntOr(&d, Json_Get(&d, m, "myPointsDelta"), 0);
            SDL_strlcpy(f->mate, "-", sizeof(f->mate));
            SDL_strlcpy(f->rival1, "-", sizeof(f->rival1));
            SDL_strlcpy(f->rival2, "-", sizeof(f->rival2));
            for (j = 0; j < np; j++) {
                int p = Json_At(&d, pl, j);
                int64_t team = Json_IntOr(&d, Json_Get(&d, p, "team"), -1);
                char nk[20];
                pst_nick(&d, p, nk, sizeof(nk));
                if (team == my) {
                    if (SDL_strcasecmp(nk, sProf.nick) != 0) {
                        SDL_strlcpy(f->mate, nk, sizeof(f->mate));
                    }
                } else if (r1++ == 0) {
                    SDL_strlcpy(f->rival1, nk, sizeof(f->rival1));
                } else {
                    SDL_strlcpy(f->rival2, nk, sizeof(f->rival2));
                }
            }
        }
        sStats = s;
        sStatsAt = SDL_GetTicks();
        fprintf(stderr, "bt3: online menu: profile's numbers: place %d, %d ranked, %d wins, %d perfects, %d 2 vs 1, %d revives, %d fights, win streak %d (x%d.%02d)\n",
                s.position, s.played, s.wins, s.perfects, s.wins1v2, s.revives, s.nRecent, s.streak, s.streakMult / 100, s.streakMult % 100);
        Json_Free(&d);
    } else if (sStats.state != PORT_PSTAT_READY) {
        sStats.state = PORT_PSTAT_ERROR;
    }
    NetHttp_ResultFree(&r);
}

void Port_OnlineProfile_Stats(PortProfileStats *out) {
    pst_take();
    *out = sStats;
}

void Port_OnlineProfile_StatsForget(void) {
    if (sStatsId != 0) {
        NetHttp_Cancel(sStatsId);
    }
    if (sSaveId != 0) {
        NetHttp_Cancel(sSaveId);
    }
    sStatsId = sSaveId = 0;
    memset(&sStats, 0, sizeof(sStats));
    sStatsAt = 0;
    sSaveState = PORT_PSAVE_NONE;
}

int Port_OnlineProfile_Save(int fav, int costume, int damaged, int map, const char *nick) {
    NetHttpCall c;
    char body[200], part[64], why[96];
    if (sSaveId != 0) {
        return 0;
    }
    body[0] = 0;
    if (fav >= 0 && fav <= 160) {
        SDL_snprintf(body, sizeof(body), "{\"favoriteCharacter\":%d,\"favoriteCostume\":%d,\"favoriteDamaged\":%s", fav,
                     costume >= 0 && costume <= 3 ? costume : 0, damaged ? "true" : "false");
    } else {
        SDL_strlcpy(body, "{\"favoriteCharacter\":null", sizeof(body));
    }
    if (map >= 0 && map <= 34) {
        SDL_snprintf(part, sizeof(part), ",\"favoriteMap\":%d", map);
    } else {
        SDL_strlcpy(part, ",\"favoriteMap\":null", sizeof(part));
    }
    SDL_strlcat(body, part, sizeof(body));
    if (nick != NULL && nick[0] != 0) {
        if (!mate_nick_ok(nick)) {
            sSaveState = PORT_PSAVE_FAILED;
            SDL_strlcpy(sSaveCode, "nick_format", sizeof(sSaveCode));
            return 0;
        }
        SDL_snprintf(part, sizeof(part), ",\"nick\":\"%s\"", nick); /* (letters, digits, _ and - only: checked above) */
        SDL_strlcat(body, part, sizeof(body));
    }
    SDL_strlcat(body, "}", sizeof(body));
    memset(&c, 0, sizeof(c));
    c.kind = NET_HTTP_API;
    c.method = "PATCH";
    c.target = "/tagteam/me/profile";
    c.body = body;
    c.auth = 1;
    c.idempotent = 1; /* (the same values again change nothing) */
    c.maxBytes = 64 * 1024;
    c.label = "profile save";
    sSaveId = NetHttp_Submit(&c, why, sizeof(why));
    if (sSaveId == 0) {
        fprintf(stderr, "bt3: online menu: profile save not sent: %s\n", why);
        sSaveState = PORT_PSAVE_FAILED;
        SDL_strlcpy(sSaveCode, "network", sizeof(sSaveCode));
        return 0;
    }
    sSaveFav = fav;
    sSaveCos = costume;
    sSaveDmg = damaged;
    sSaveMap = map;
    SDL_strlcpy(sSaveNick, nick != NULL ? nick : "", sizeof(sSaveNick));
    sSaveState = PORT_PSAVE_BUSY;
    sSaveCode[0] = 0;
    fprintf(stderr, "bt3: online menu: profile save sent (favourite %d, costume %d, damaged %d, map %d, nick %s)\n", fav, costume, damaged,
            map, nick != NULL && nick[0] != 0 ? "changed" : "kept");
    return 1;
}

int Port_OnlineProfile_SaveState(char *code, int size) {
    NetHttpResult r;
    if (sSaveId != 0 && NetHttp_Take(sSaveId, &r)) {
        sSaveId = 0;
        if (r.error == NETHTTP_OK && r.status == 200) {
            sSaveState = PORT_PSAVE_DONE;
            sProf.favChara = sSaveFav >= 0 && sSaveFav <= 160 ? sSaveFav : -1;
            sProf.favCostume = sProf.favChara >= 0 ? sSaveCos : 0;
            sProf.favDamaged = sProf.favChara >= 0 ? sSaveDmg : 0;
            sProf.favMap = sSaveMap >= 0 && sSaveMap <= 34 ? sSaveMap : -1;
            if (sSaveNick[0] != 0) {
                SDL_strlcpy(sProf.nick, sSaveNick, sizeof(sProf.nick));
            }
            sStatsAt = 0; /* (the numbers' nicks: asked again next time) */
            fprintf(stderr, "bt3: online menu: profile saved\n");
        } else {
            sSaveState = PORT_PSAVE_FAILED;
            SDL_strlcpy(sSaveCode, r.code[0] ? r.code : r.status == 429 ? "rate_limited" : r.status == 401 ? "session" : r.error != NETHTTP_OK ? "network" : "server",
                        sizeof(sSaveCode));
            fprintf(stderr, "bt3: online menu: profile not saved (status %d, %s)\n", r.status, sSaveCode);
        }
        NetHttp_ResultFree(&r);
    }
    if (code != NULL && size > 0) {
        SDL_strlcpy(code, sSaveCode, (size_t)size);
    }
    return sSaveState;
}

void Port_OnlineProfile_MapName(int id, char *out, int max) {
    extern const char *const *MenuTranslation_StageNames(void);
    const char *const *names = MenuTranslation_StageNames();
    if (max <= 0) {
        return;
    }
    out[0] = 0;
    if (id >= 0 && id <= 34 && names != NULL && names[id] != NULL) {
        SDL_strlcpy(out, names[id], (size_t)max);
    }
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
