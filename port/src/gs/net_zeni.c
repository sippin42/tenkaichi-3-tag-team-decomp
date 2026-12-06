/* (part zeni15) This player's online Zeni of a Ranked fight, for the end menu: see net_zeni.h. */
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "net_zeni.h"
#include "net_points.h"

#define ZENI_BD_MAX_KEYS 16      /* the Worker's own check (tools/relay/src/cosmetics.js zeniMessage) */
#define ZENI_BD_MAX_ABS 1000000

static SDL_SpinLock sLock;
static struct {
    int gen;
    PortZeniView v;
} Z;

static const char *const kKeys[PORT_ZENI_OTHER] = {"base", "perfect", "mech", "dodge", "revive", "random", "win1v2", "noRevive"};

static int ws(const char *s, int i, int n) {
    while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) {
        i++;
    }
    return i;
}

/* {"key": whole number, ...} into v->has / v->amount; 0 = not that shape (nothing kept). */
static int read_breakdown(const char *s, int n, PortZeniView *v) {
    int i = ws(s, 0, n), count = 0, k;
    int has[PORT_ZENI_KEYS], amount[PORT_ZENI_KEYS];
    memset(has, 0, sizeof(has));
    memset(amount, 0, sizeof(amount));
    if (i >= n || s[i] != '{') {
        return 0;
    }
    i = ws(s, i + 1, n);
    if (i < n && s[i] == '}') {
        i++;
    } else {
        for (;;) {
            char key[33];
            int kl = 0, neg = 0, digits = 0;
            long long val = 0;
            if (i >= n || s[i] != '"' || ++count > ZENI_BD_MAX_KEYS) {
                return 0;
            }
            for (i++; i < n && s[i] != '"'; i++) {
                char c = s[i];
                if (kl >= 32 || !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) {
                    return 0;
                }
                key[kl++] = c;
            }
            if (i >= n || kl == 0) {
                return 0;
            }
            key[kl] = 0;
            i = ws(s, i + 1, n);
            if (i >= n || s[i] != ':') {
                return 0;
            }
            i = ws(s, i + 1, n);
            if (i < n && s[i] == '-') {
                neg = 1;
                i++;
            }
            for (; i < n && s[i] >= '0' && s[i] <= '9'; i++) {
                if (++digits > 8) {
                    return 0;
                }
                val = val * 10 + (s[i] - '0');
            }
            if (digits == 0 || val > ZENI_BD_MAX_ABS) {
                return 0;
            }
            if (neg) {
                val = -val;
            }
            for (k = 0; k < PORT_ZENI_OTHER && strcmp(key, kKeys[k]) != 0; k++) {
            }
            if (k < PORT_ZENI_OTHER && has[k]) {
                return 0; /* (the same key twice: not the backend's) */
            }
            has[k] = 1; /* (k == PORT_ZENI_OTHER: a key this game does not know, added up) */
            amount[k] += (int)val;
            i = ws(s, i, n);
            if (i < n && s[i] == ',') {
                i = ws(s, i + 1, n);
                continue;
            }
            if (i < n && s[i] == '}') {
                i++;
                break;
            }
            return 0;
        }
    }
    if (ws(s, i, n) != n) {
        return 0;
    }
    memcpy(v->has, has, sizeof(has));
    memcpy(v->amount, amount, sizeof(amount));
    return 1;
}

void Port_Zeni_SetStart(void) {
    SDL_LockSpinlock(&sLock);
    Z.gen = 0;
    memset(&Z.v, 0, sizeof(Z.v));
    SDL_UnlockSpinlock(&sLock);
}

void Port_Zeni_Took(int n, int applied, int delta, int capLost, int balance, int bdKind, const char *bd, int bdLen) {
    PortZeniView v;
    int k;
    memset(&v, 0, sizeof(v));
    v.n = n;
    v.applied = applied != 0;
    v.delta = delta;
    v.capLost = capLost > 0 ? capLost : 0;
    v.balance = balance >= 0 ? balance : -1;
    v.bdKind = bdKind;
    if (bdKind == PORT_ZENI_BD_OK && (bd == NULL || bdLen <= 0 || bdLen > 2048 || !read_breakdown(bd, bdLen, &v))) {
        v.bdKind = PORT_ZENI_BD_BAD;
    }
    if (v.bdKind != PORT_ZENI_BD_OK) {
        memset(v.has, 0, sizeof(v.has));
        memset(v.amount, 0, sizeof(v.amount));
    }
    SDL_LockSpinlock(&sLock);
    Z.gen++;
    Z.v = v;
    SDL_UnlockSpinlock(&sLock);
    Port_Points_ZeniTook(n, v.applied, v.delta, v.balance); /* (part zeni15b) the online menu's corner counts the Zeni too */
    fprintf(stderr, "bt3: zeni: fight %d: %s, %+d, %d lost to the cap, balance %d; breakdown %s", n, v.applied ? "applied" : "not applied", v.delta,
            v.capLost, v.balance, v.bdKind == PORT_ZENI_BD_OK ? "" : v.bdKind == PORT_ZENI_BD_NULL ? "null" : v.bdKind == PORT_ZENI_BD_BAD ? "not understood" : "not sent");
    for (k = 0; k < PORT_ZENI_KEYS && v.bdKind == PORT_ZENI_BD_OK; k++) {
        if (v.has[k]) {
            fprintf(stderr, " %s %+d", k < PORT_ZENI_OTHER ? kKeys[k] : "other", v.amount[k]);
        }
    }
    fprintf(stderr, "\n");
}

int Port_Zeni_Last(PortZeniView *v) {
    int g;
    SDL_LockSpinlock(&sLock);
    g = Z.gen;
    *v = Z.v;
    SDL_UnlockSpinlock(&sLock);
    return g;
}
