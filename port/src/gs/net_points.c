/* (part puntos15) The ranked points of a set, for the end menu and the online menu's corner: see net_points.h.
   (part zeni15b) The corner's Zeni (the wallet) counts the same way, with the very same code: two counters (PtsSet /
   PtsCorner), one for the points and one for the Zeni. */
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "online_profile.h"
#include "net_points.h"
#include "net_zeni.h"

#define PTS_ANIM_MS 1200u        /* the count up / down: quick, not instant (the owner) */
#define PTS_ANIM_DELAY_MS 400u   /* after the menu's fade in, so that it is seen */
#define PTS_ASK_EVERY_MS 45000u  /* the profile asked again while the set's result is not in it ... */
#define PTS_WAIT_MAX_MS 600000u  /* ... for at most 10 minutes (a surrender's real result: up to ~7 min) */

/* One number of the corner during a set (the relay's thread writes it). */
typedef struct {
    int fromOk, from;   /* the number before the set: the menu's last one, then the first message's own */
    char fromRank;
    int fromMsg;        /* from came from a message (exact) */
    int toOk, to;       /* the last known number after */
    int preview;        /* to is a surrender's preview (points only) */
    int pvBefore;       /* the preview's own "before" */
    int msgN;           /* the last fight whose message came */
    /* what the online menu drew last (the next set's "before" when no message says it) */
    int menuOk, menuValue;
    char menuRank;
} PtsSet;

static SDL_SpinLock sLock;
static struct {
    /* the set (the relay's thread writes them) */
    int set;            /* sets begun (0 none yet) */
    int over;           /* the set's session ended (the online menu takes it only then: it keeps drawing while the
                           session starts) */
    int expectN;        /* the last fight whose result is coming (fightDone ok, or this copy left it) */
    int lastGen, lastN, lastApplied, lastDelta, lastAfter; /* the end menu's line */
    PtsSet pts, zeni;   /* (part zeni15b) the points and the Zeni */
} P;

static void set_begin(PtsSet *c) {
    c->fromOk = c->menuOk;
    c->from = c->menuValue;
    c->fromRank = c->menuRank;
    c->fromMsg = 0;
    c->toOk = 0;
    c->preview = 0;
    c->msgN = 0;
}

/* a fight's number: `before` = the number before it when it is known exactly (else -1: after - delta) */
static void set_took(PtsSet *c, int n, int applied, int delta, int after, int preview, int before) {
    if (applied) {
        if (!c->fromMsg) { /* the set's first: its own "before" is exact (the menu's number may be an older one) */
            c->from = preview ? before : after - delta;
            c->fromOk = 1;
            c->fromMsg = 1;
        }
        c->to = after;
        c->toOk = 1;
        c->preview = preview;
        c->pvBefore = before;
    }
    if (n > c->msgN) {
        c->msgN = n;
    }
}

void Port_Points_SetStart(void) {
    SDL_LockSpinlock(&sLock);
    P.set++;
    P.over = 0;
    set_begin(&P.pts);
    set_begin(&P.zeni);
    P.expectN = 0;
    P.lastGen = 0;
    P.lastN = 0;
    SDL_UnlockSpinlock(&sLock);
    Port_Zeni_SetStart(); /* (part zeni15) the end menu's Zeni too: the last set's is forgotten */
    fprintf(stderr, "bt3: points: a ranked set begins (the menu showed %d points%s, %d Zeni%s)\n", P.pts.menuValue, P.pts.menuOk ? "" : ": not known",
            P.zeni.menuValue, P.zeni.menuOk ? "" : ": not known");
}

void Port_Points_Took(int n, int applied, int delta, int after, int preview, int before, const char *reason) {
    SDL_LockSpinlock(&sLock);
    set_took(&P.pts, n, applied, delta, after, preview, before);
    P.lastGen++;
    P.lastN = n;
    P.lastApplied = applied;
    P.lastDelta = applied ? delta : 0;
    P.lastAfter = applied ? after : -1;
    SDL_UnlockSpinlock(&sLock);
    if (applied) {
        fprintf(stderr, "bt3: points: fight %d: %+d, %d after%s\n", n, delta, after, preview ? " (the surrender's preview)" : "");
    } else {
        fprintf(stderr, "bt3: points: fight %d gives no points (%s)\n", n, reason != NULL && reason[0] ? reason : "-");
    }
}

void Port_Points_ZeniTook(int n, int applied, int delta, int balance) {
    SDL_LockSpinlock(&sLock);
    /* a fight that moved the wallet says its balance after it; none (null: nothing moved, or not applied): no change,
       as a fight without points */
    set_took(&P.zeni, n, applied && balance >= 0, delta, balance, 0, -1);
    SDL_UnlockSpinlock(&sLock);
}

void Port_Points_SetOver(void) {
    SDL_LockSpinlock(&sLock);
    P.over = 1;
    SDL_UnlockSpinlock(&sLock);
}

void Port_Points_Expect(int n) {
    SDL_LockSpinlock(&sLock);
    if (n > P.expectN) {
        P.expectN = n;
    }
    SDL_UnlockSpinlock(&sLock);
}

int Port_Points_Last(int *n, int *applied, int *delta, int *after) {
    int g;
    SDL_LockSpinlock(&sLock);
    g = P.lastGen;
    *n = P.lastN;
    *applied = P.lastApplied;
    *delta = P.lastDelta;
    *after = P.lastAfter;
    SDL_UnlockSpinlock(&sLock);
    return g;
}

/* ---------- the online menu's corner (the game's thread only) ---------- */
typedef struct {
    const char *what;   /* (the log's word) */
    int took;           /* the set the menu took (P.set) */
    int active;         /* a set's number is being shown / waited for */
    int from, to, toKnown, preview, settled;
    int waitOld, stale; /* waitOld: the profile may still show `stale` (the set's last result not registered yet) */
    char fromRank;
    int genAt;          /* the profile's answers seen */
    Uint64 since, nextAsk;
    int animFrom, animTo;
    Uint64 animAt;      /* 0: no count */
} PtsCorner;

static PtsCorner sMPts = {"points"}, sMZeni = {"zeni"};
static Uint64 sAskedAt; /* (both counters wait for the same answers: asked once for the two) */

static int anim_value(const PtsCorner *M, Uint64 now, int *running) {
    float t, e;
    *running = 0;
    if (M->animAt == 0 || M->animFrom == M->animTo) {
        return M->animTo;
    }
    if (now < M->animAt) {
        *running = 1;
        return M->animFrom;
    }
    if (now - M->animAt >= PTS_ANIM_MS) {
        return M->animTo;
    }
    *running = 1;
    t = (float)(now - M->animAt) / (float)PTS_ANIM_MS;
    e = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); /* (ease out: fast first, settles on the number) */
    return M->animFrom + (int)((float)(M->animTo - M->animFrom) * e);
}

static void anim_to(PtsCorner *M, Uint64 now, int value, int target, Uint64 delay) {
    M->animFrom = value;
    M->animTo = target;
    M->animAt = now + delay;
    if (value != target) {
        fprintf(stderr, "bt3: %s: the online menu counts %d -> %d\n", M->what, value, target);
    }
}

/* The corner's number this frame: *value / *rank come in as the profile's and go out as the ones to show (rank NULL:
   no letter). gen = the profile's answers of this number. */
static void corner_shown(PtsCorner *M, PtsSet *c, int gen, int *value, char *rank) {
    Uint64 now = SDL_GetTicks();
    int set, over, fromOk, from, toOk, to, preview, pvBefore, missing, running = 0, v;
    char fromRank, profRank = rank != NULL ? *rank : 0;
    int prof = *value;

    SDL_LockSpinlock(&sLock);
    set = P.set, over = P.over, fromOk = c->fromOk, from = c->from, toOk = c->toOk, to = c->to, preview = c->preview, fromRank = c->fromRank;
    pvBefore = c->pvBefore, missing = P.expectN > c->msgN;
    SDL_UnlockSpinlock(&sLock);
    if (set != M->took && over) { /* back in the menu after a set: take it once */
        M->took = set;
        /* nothing to show: the number before the set is not known, or no fight of it moved it (all annulled, none
           played) and none is coming */
        M->active = fromOk && (toOk || missing);
        M->from = from;
        M->fromRank = fromRank;
        M->to = toOk ? to : from;
        M->toKnown = toOk;
        M->preview = preview;
        M->settled = 0;
        /* the profile still shows the old number while the last result is not registered: a surrender's preview (its
           "before"), a fight whose message never came here (this copy left first; an older meeting point), none at all */
        M->waitOld = preview || missing;
        M->stale = preview ? pvBefore : toOk ? to : from;
        M->genAt = gen;
        M->since = now;
        M->nextAsk = now + PTS_ASK_EVERY_MS;
        M->animAt = 0;
        M->animFrom = M->animTo = M->from;
        if (M->active) {
            anim_to(M, now, M->from, M->to, PTS_ANIM_DELAY_MS);
            fprintf(stderr, "bt3: %s: the set ended: %d -> %d%s\n", M->what, M->from, M->to,
                    !toOk ? " (no message: waiting for the profile)" : preview ? " (the surrender's preview: the real result checked with the profile)"
                  : missing ? " (the last fight's message did not come: waiting for the profile)" : "");
        }
    }
    if (M->active) {
        v = anim_value(M, now, &running);
        if (!M->settled && gen != M->genAt) { /* a new answer of the profile */
            M->genAt = gen;
            /* every real result came here: the profile's answer is the truth; else it is when it left the old number */
            if (!M->waitOld || prof != M->stale) {
                M->settled = 1;
                if (prof != M->animTo) {
                    anim_to(M, now, v, prof, 0);
                    fprintf(stderr, "bt3: %s: the profile says %d (it rules)\n", M->what, prof);
                }
            }
        }
        if (!M->settled && now - M->since >= PTS_WAIT_MAX_MS) { /* nothing came: the profile's number from now on */
            M->settled = 1;
            if (prof != v) {
                anim_to(M, now, v, prof, 0);
            }
            fprintf(stderr, "bt3: %s: the set's result never reached the profile: its %d is shown\n", M->what, prof);
        }
        if (!M->settled && now >= M->nextAsk) {
            M->nextAsk = now + PTS_ASK_EVERY_MS;
            if (sAskedAt == 0 || now - sAskedAt >= 1000u) {
                sAskedAt = now;
                Port_OnlineProfile_Ask();
            }
        }
        v = anim_value(M, now, &running);
        if (M->settled && !running && v == prof) {
            M->active = 0; /* done: the profile's own number again */
        }
        *value = v;
        /* the letter: the one before the set while the number moves; the profile's once it shows the profile's points */
        if (rank != NULL) {
            *rank = running || v != prof ? M->fromRank : profRank;
        }
    }
    SDL_LockSpinlock(&sLock);
    c->menuOk = 1;
    c->menuValue = *value;
    c->menuRank = rank != NULL ? *rank : 0;
    SDL_UnlockSpinlock(&sLock);
}

void Port_Points_Shown(int *points, char *rank) {
    corner_shown(&sMPts, &P.pts, Port_OnlineProfile_Gen(), points, rank);
}

void Port_Points_ZeniShown(int *zeni) {
    corner_shown(&sMZeni, &P.zeni, Port_OnlineProfile_WalletGen(), zeni, NULL);
}
