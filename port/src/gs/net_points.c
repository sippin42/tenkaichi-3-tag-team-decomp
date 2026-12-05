/* (part puntos15) The ranked points of a set, for the end menu and the online menu's corner: see net_points.h. */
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

static SDL_SpinLock sLock;
static struct {
    /* the set (the relay's thread writes them) */
    int set;            /* sets begun (0 none yet) */
    int over;           /* the set's session ended (the online menu takes it only then: it keeps drawing while the
                           session starts) */
    int fromOk, from;   /* the points before the set: the menu's last number, then the first message's own */
    char fromRank;
    int fromMsg;        /* from came from a message (exact) */
    int toOk, to;       /* the last known points after */
    int preview;        /* to is a surrender's preview */
    int pvBefore;       /* the preview's own "before" */
    int expectN, msgN;  /* the last fight whose points are coming (fightDone ok, or this copy left it); the last told */
    int lastGen, lastN, lastApplied, lastDelta, lastAfter; /* the end menu's line */
    /* what the online menu drew last (the next set's "before" when no message says it) */
    int menuOk, menuPoints;
    char menuRank;
} P;

void Port_Points_SetStart(void) {
    SDL_LockSpinlock(&sLock);
    P.set++;
    P.over = 0;
    P.fromOk = P.menuOk;
    P.from = P.menuPoints;
    P.fromRank = P.menuRank;
    P.fromMsg = 0;
    P.toOk = 0;
    P.preview = 0;
    P.expectN = P.msgN = 0;
    P.lastGen = 0;
    P.lastN = 0;
    SDL_UnlockSpinlock(&sLock);
    Port_Zeni_SetStart(); /* (part zeni15) the end menu's Zeni too: the last set's is forgotten */
    fprintf(stderr, "bt3: points: a ranked set begins (the menu showed %d points%s)\n", P.menuPoints, P.menuOk ? "" : ": not known");
}

void Port_Points_Took(int n, int applied, int delta, int after, int preview, int before, const char *reason) {
    SDL_LockSpinlock(&sLock);
    if (applied) {
        if (!P.fromMsg) { /* the set's first: its own "before" is exact (the menu's number may be an older one) */
            P.from = preview ? before : after - delta;
            P.fromOk = 1;
            P.fromMsg = 1;
        }
        P.to = after;
        P.toOk = 1;
        P.preview = preview;
        P.pvBefore = before;
    }
    if (n > P.msgN) {
        P.msgN = n;
    }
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
static struct {
    int took;           /* the set the menu took (P.set) */
    int active;         /* a set's number is being shown / waited for */
    int from, to, toKnown, preview, settled;
    int waitOld, stale; /* waitOld: the profile may still show `stale` (the set's last result not registered yet) */
    char fromRank;
    int genAt;          /* the profile's answers seen */
    Uint64 since, nextAsk;
    int animFrom, animTo;
    Uint64 animAt;      /* 0: no count */
} M;

static int anim_value(Uint64 now, int *running) {
    float t, e;
    *running = 0;
    if (M.animAt == 0 || M.animFrom == M.animTo) {
        return M.animTo;
    }
    if (now < M.animAt) {
        *running = 1;
        return M.animFrom;
    }
    if (now - M.animAt >= PTS_ANIM_MS) {
        return M.animTo;
    }
    *running = 1;
    t = (float)(now - M.animAt) / (float)PTS_ANIM_MS;
    e = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); /* (ease out: fast first, settles on the number) */
    return M.animFrom + (int)((float)(M.animTo - M.animFrom) * e);
}

static void anim_to(Uint64 now, int value, int target, Uint64 delay) {
    M.animFrom = value;
    M.animTo = target;
    M.animAt = now + delay;
    if (value != target) {
        fprintf(stderr, "bt3: points: the online menu counts %d -> %d\n", value, target);
    }
}

void Port_Points_Shown(int *points, char *rank) {
    Uint64 now = SDL_GetTicks();
    int set, over, fromOk, from, toOk, to, preview, pvBefore, missing, running = 0, value, gen = Port_OnlineProfile_Gen();
    char fromRank, profRank = *rank;
    int prof = *points;

    SDL_LockSpinlock(&sLock);
    set = P.set, over = P.over, fromOk = P.fromOk, from = P.from, toOk = P.toOk, to = P.to, preview = P.preview, fromRank = P.fromRank;
    pvBefore = P.pvBefore, missing = P.expectN > P.msgN;
    SDL_UnlockSpinlock(&sLock);
    if (set != M.took && over) { /* back in the menu after a set: take it once */
        M.took = set;
        /* nothing to show: the points before the set are not known, or no fight of it has points (all annulled, none
           played) and none is coming */
        M.active = fromOk && (toOk || missing);
        M.from = from;
        M.fromRank = fromRank;
        M.to = toOk ? to : from;
        M.toKnown = toOk;
        M.preview = preview;
        M.settled = 0;
        /* the profile still shows the old points while the last result is not registered: a surrender's preview (its
           "before"), a fight whose points never came here (this copy left first; an older meeting point), none at all */
        M.waitOld = preview || missing;
        M.stale = preview ? pvBefore : toOk ? to : from;
        M.genAt = gen;
        M.since = now;
        M.nextAsk = now + PTS_ASK_EVERY_MS;
        M.animAt = 0;
        M.animFrom = M.animTo = M.from;
        if (M.active) {
            anim_to(now, M.from, M.to, PTS_ANIM_DELAY_MS);
            fprintf(stderr, "bt3: points: the set ended: %d -> %d%s\n", M.from, M.to,
                    !toOk ? " (no points message: waiting for the profile)" : preview ? " (the surrender's preview: the real result checked with the profile)"
                  : missing ? " (the last fight's points did not come: waiting for the profile)" : "");
        }
    }
    if (M.active) {
        value = anim_value(now, &running);
        if (!M.settled && gen != M.genAt) { /* a new answer of the profile */
            M.genAt = gen;
            /* every real result came here: the profile's answer is the truth; else it is when it left the old points */
            if (!M.waitOld || prof != M.stale) {
                M.settled = 1;
                if (prof != M.animTo) {
                    anim_to(now, value, prof, 0);
                    fprintf(stderr, "bt3: points: the profile says %d (it rules)\n", prof);
                }
            }
        }
        if (!M.settled && now - M.since >= PTS_WAIT_MAX_MS) { /* nothing came: the profile's number from now on */
            M.settled = 1;
            if (prof != value) {
                anim_to(now, value, prof, 0);
            }
            fprintf(stderr, "bt3: points: the set's result never reached the profile: its %d is shown\n", prof);
        }
        if (!M.settled && now >= M.nextAsk) {
            M.nextAsk = now + PTS_ASK_EVERY_MS;
            Port_OnlineProfile_Ask();
        }
        value = anim_value(now, &running);
        if (M.settled && !running && value == prof) {
            M.active = 0; /* done: the profile's own numbers again */
        }
        *points = value;
        /* the letter: the one before the set while the number moves; the profile's once it shows the profile's points */
        *rank = running || value != prof ? M.fromRank : profRank;
    }
    SDL_LockSpinlock(&sLock);
    P.menuOk = 1;
    P.menuPoints = *points;
    P.menuRank = *rank;
    SDL_UnlockSpinlock(&sLock);
}
