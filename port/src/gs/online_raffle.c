/* (part sorteo15) The weekly draw for the online menu: see online_raffle.h. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "json_lite.h"
#include "menu_translation.h"
#include "net_http.h"
#include "online_raffle.h"

#define RF_CAP 8                       /* calls ... */
#define RF_CAP_MS (10 * 60 * 1000)     /* ... in this time */
#define RF_STALE1_MS (8 * 1000)        /* after a ranked session: asked again then, */
#define RF_STALE2_MS (30 * 1000)       /* and once more (the fight reaches the backend a little after the session) */

static PortRaffleView sV = { PORT_RAFFLE_NONE, 0, 0, 5, -1, 0, 0, 0, "" };
static int sId, sSeenId;
static char sCycle[12];                /* this week's cycle ("2026-12-13") */
static char sNoticeCycle[12];          /* the notice's cycle (for /seen) */
static int sKnown;                     /* an answer came this run (a number that was there already is not "new") */
static uint64_t sCalls[RF_CAP], sStale1, sStale2;

static int rf_room(void) {
    uint64_t now = SDL_GetTicks();
    int k, used = 0, old = 0;
    for (k = 0; k < RF_CAP; k++) {
        if (sCalls[k] != 0 && now - sCalls[k] < RF_CAP_MS) {
            used++;
        }
        if (sCalls[k] < sCalls[old]) {
            old = k;
        }
    }
    if (used >= RF_CAP) {
        return 0;
    }
    sCalls[old] = now == 0 ? 1 : now;
    return 1;
}

void Port_Raffle_Ask(void) {
    NetHttpCall c;
    char why[96];
    if (sId != 0) {
        return; /* (one at a time: the answer under way is as new) */
    }
    if (!rf_room()) {
        fprintf(stderr, "bt3: online menu: weekly draw: too many calls lately, not asked\n");
        return;
    }
    memset(&c, 0, sizeof(c));
    c.kind = NET_HTTP_API;
    c.method = "GET";
    c.target = "/tagteam/me/raffle";
    c.auth = 1;
    c.idempotent = 1;
    c.maxBytes = 64 * 1024;
    c.label = "weekly draw";
    sId = NetHttp_Submit(&c, why, sizeof(why));
    if (sId == 0) {
        fprintf(stderr, "bt3: online menu: weekly draw not asked: %s\n", why);
        if (sV.state != PORT_RAFFLE_READY) {
            sV.state = PORT_RAFFLE_ERROR;
        }
        return;
    }
    if (sV.state != PORT_RAFFLE_READY && sV.state != PORT_RAFFLE_OFF) {
        sV.state = PORT_RAFFLE_LOADING;
    }
}

void Port_Raffle_Stale(void) {
    uint64_t now = SDL_GetTicks();
    sStale1 = now + RF_STALE1_MS;
    sStale2 = now + RF_STALE2_MS;
}

/* "2026-12-13T23:00:00.000Z" -> seconds since 1970 (UTC), -1 if not that shape */
static int64_t rf_time(const char *s) {
    int y, mo, d, h, mi, se;
    int64_t days, yy;
    if (sscanf(s, "%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &h, &mi, &se) != 6 || mo < 1 || mo > 12 || d < 1 || d > 31) {
        return -1;
    }
    yy = y - (mo <= 2 ? 1 : 0);
    {   /* days from civil (Howard Hinnant's) */
        int64_t era = (yy >= 0 ? yy : yy - 399) / 400;
        int64_t yoe = yy - era * 400;
        int64_t doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
        int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        days = era * 146097 + doe - 719468;
    }
    return days * 86400 + h * 3600 + mi * 60 + se;
}

/* The backend's text into the font's letters: 2-byte UTF-8 kept (the font has Spanish's letters), longer ones dropped
   (curly quotes and dashes made plain), "N.º" written "Nro." (the font may not have º). */
static void rf_text(const char *in, char *out, size_t size) {
    size_t n = 0;
    const unsigned char *s = (const unsigned char *)in;
    while (*s != 0 && n + 5 < size) {
        if (s[0] == 'N' && s[1] == '.' && s[2] == 0xC2 && s[3] == 0xBA) {
            memcpy(out + n, "Nro.", 4);
            n += 4;
            s += 4;
        } else if (*s < 0x20) {
            s++;
        } else if (*s < 0x80) {
            out[n++] = (char)*s++;
        } else if ((*s & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
            out[n++] = (char)s[0];
            out[n++] = (char)s[1];
            s += 2;
        } else if ((*s & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
            unsigned cp = ((unsigned)(s[0] & 0x0F) << 12) | ((unsigned)(s[1] & 0x3F) << 6) | (unsigned)(s[2] & 0x3F);
            if (cp == 0x2018 || cp == 0x2019) {
                out[n++] = '\'';
            } else if (cp == 0x201C || cp == 0x201D) {
                out[n++] = '"';
            } else if (cp == 0x2013 || cp == 0x2014) {
                out[n++] = '-';
            }
            s += 3;
        } else {
            s++;
            while ((*s & 0xC0) == 0x80) {
                s++;
            }
        }
    }
    out[n] = 0;
}

static int rf_es(void) {
    const char *l = MenuTranslation_Locale();
    return l != NULL && l[0] == 'e' && l[1] == 's';
}

static void rf_take(void) {
    NetHttpResult r;
    JsonDoc d;
    if (sId == 0 || !NetHttp_Take(sId, &r)) {
        return;
    }
    sId = 0;
    memset(&d, 0, sizeof(d));
    if (r.error == NETHTTP_OK && r.status == 404) { /* an old backend: no draw at all */
        sV.state = PORT_RAFFLE_OFF;
        fprintf(stderr, "bt3: online menu: weekly draw: the backend has none (404)\n");
    } else if (r.error == NETHTTP_OK && r.status == 200 && r.body != NULL && Json_Parse(&d, r.body, r.len, 0, 0) == JSON_OK &&
               Json_Type(&d, 0) == JSON_OBJECT) {
        int cur = Json_Get(&d, 0, "current"), last = Json_Get(&d, 0, "last");
        int enabled = Json_Bool(&d, Json_Get(&d, 0, "enabled"), 0);
        int64_t v;
        char a[40], b[40];
        int was = sV.number;
        if (!enabled) {
            sV.state = PORT_RAFFLE_OFF;
            sV.number = 0;
            sV.hasNotice = 0;
            sV.newNumber = 0;
        } else {
            char cyc[12];
            cyc[0] = 0;
            Json_String(&d, Json_Get(&d, cur, "cycleId"), cyc, sizeof(cyc));
            v = Json_IntOr(&d, Json_Get(&d, cur, "number"), 0);
            sV.number = v > 0 && v < 1000000 ? (int)v : 0;
            v = Json_IntOr(&d, Json_Get(&d, cur, "seasonValidWins"), 0);
            sV.wins = v >= 0 && v < 100000 ? (int)v : 0;
            v = Json_IntOr(&d, Json_Get(&d, cur, "minSeasonWins"), 5);
            sV.need = v >= 1 && v <= 100 ? (int)v : 5;
            sV.drawIn = -1;
            if (Json_String(&d, Json_Get(&d, 0, "serverTime"), a, sizeof(a)) && Json_String(&d, Json_Get(&d, cur, "endsAt"), b, sizeof(b))) {
                int64_t t0 = rf_time(a), t1 = rf_time(b);
                sV.drawIn = t0 >= 0 && t1 >= t0 && t1 - t0 < 8 * 86400 ? (int)(t1 - t0) : -1;
            }
            /* "you got your number": a number where this run's last answer of the same week had none */
            if (sKnown && sV.number > 0 && was == 0 && strcmp(cyc, sCycle) == 0) {
                sV.newNumber = 1;
            }
            SDL_strlcpy(sCycle, cyc, sizeof(sCycle));
            sV.hasNotice = 0;
            if (Json_Type(&d, last) == JSON_OBJECT) {
                char txt[1024];
                int tx = Json_Get(&d, last, "text");
                if (Json_String(&d, Json_Get(&d, tx, rf_es() ? "es" : "en"), txt, sizeof(txt)) && txt[0] != 0 &&
                    Json_String(&d, Json_Get(&d, last, "cycleId"), sNoticeCycle, sizeof(sNoticeCycle))) {
                    rf_text(txt, sV.notice, sizeof(sV.notice));
                    sV.noticeWon = Json_Bool(&d, Json_Get(&d, last, "won"), 0);
                    sV.hasNotice = 1;
                }
            }
            sV.state = PORT_RAFFLE_READY;
            sKnown = 1;
        }
        fprintf(stderr, "bt3: online menu: weekly draw: on %d, number %d, wins %d of %d, draw in %d s, notice %d (won %d)\n", enabled,
                sV.number, sV.wins, sV.need, sV.drawIn, sV.hasNotice, sV.noticeWon);
        Json_Free(&d);
    } else {
        fprintf(stderr, "bt3: online menu: weekly draw: no answer to use (status %d%s%s)\n", r.status, r.why[0] ? ", " : "", r.why);
        if (sV.state != PORT_RAFFLE_READY && sV.state != PORT_RAFFLE_OFF) {
            sV.state = PORT_RAFFLE_ERROR;
        }
    }
    NetHttp_ResultFree(&r);
}

void Port_Raffle_Step(void) {
    uint64_t now = SDL_GetTicks();
    rf_take();
    if (sSeenId != 0) {
        NetHttpResult r;
        if (NetHttp_Take(sSeenId, &r)) {
            sSeenId = 0;
            fprintf(stderr, "bt3: online menu: weekly draw: notice marked seen (status %d)\n", r.status);
            NetHttp_ResultFree(&r);
        }
    }
    if (sStale1 != 0 && now >= sStale1) {
        sStale1 = 0;
        Port_Raffle_Ask();
    } else if (sStale2 != 0 && now >= sStale2 && sId == 0) {
        sStale2 = 0;
        Port_Raffle_Ask();
    }
}

void Port_Raffle_Get(PortRaffleView *out) {
    *out = sV;
}

void Port_Raffle_Seen(void) {
    NetHttpCall c;
    char body[48], why[96];
    if (!sV.hasNotice) {
        return;
    }
    sV.hasNotice = 0;
    if (sSeenId != 0 || sNoticeCycle[0] == 0) {
        return;
    }
    SDL_snprintf(body, sizeof(body), "{\"cycleId\":\"%s\"}", sNoticeCycle); /* (digits and '-' only: from the server's own id) */
    memset(&c, 0, sizeof(c));
    c.kind = NET_HTTP_API;
    c.method = "POST";
    c.target = "/tagteam/me/raffle/seen";
    c.body = body;
    c.auth = 1;
    c.idempotent = 1; /* (marking it twice changes nothing) */
    c.maxBytes = 4 * 1024;
    c.label = "weekly draw seen";
    sSeenId = NetHttp_Submit(&c, why, sizeof(why));
    if (sSeenId == 0) {
        fprintf(stderr, "bt3: online menu: weekly draw seen not sent: %s\n", why);
    }
}

void Port_Raffle_TakeNew(void) {
    sV.newNumber = 0;
}

void Port_Raffle_Forget(void) {
    if (sId != 0) {
        NetHttp_Cancel(sId);
    }
    sId = 0;
    memset(&sV, 0, sizeof(sV));
    sV.state = PORT_RAFFLE_NONE;
    sV.need = 5;
    sV.drawIn = -1;
    sCycle[0] = sNoticeCycle[0] = 0;
    sKnown = 0;
    sStale1 = sStale2 = 0;
}
