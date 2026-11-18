#include "common.h"
#include "battle/btl_char_ctl.h"

/*
 * Character change requests and the "time stopped" word: 0x1D60A0..0x1D6438.
 *
 * The roster holds a ring of up to 7 requests (roster + 0x138, 0x140 bytes). A fighter that transforms, fuses,
 * switches member or needs an extra object pushes a request (BtlChange_RequestChara / BtlChange_RequestObject,
 * called from the fighter state machine); the battle loader (src/battle/battle_load.c) serves one at a time:
 *
 *   state 0  idle
 *   state 1  BtlChange_Update (end of every frame, also while paused) popped the request: it is now `cur`
 *   state 2  BtlChange_SetTaken   the loader created its job (through BtlChange_NotifyTaken)
 *   state 3  BtlChange_SetLoaded  the files are in memory (through BtlChange_NotifyLoaded); `loaded` = 1
 *   state 4  BtlChange_SetReady   the owning fighter allows the swap (the loader waits for this, BtlChange_IsReady)
 *   state 5  BtlChange_SetDone    the owning fighter is finished; the next BtlChange_Update clears `cur`
 *
 * roster + 0x274 (`timeStop`, BtlChars_IsTimeStopped) is written only by BtlChange_Update and BtlChange_Reset:
 * it is 1 on every frame that ends with an active request and 0 otherwise. A request that finishes and a queued
 * one that starts in the same BtlChange_Update keep it at 1 without a gap.
 */

extern void *memset(void *dst, s32 c, u32 n);

extern BtlCtlRoster *gBtlChars;
#ifdef PORT
s32 BtlChange_PortPairMask(void);

/*
 * Part 83 (user's playtest of the clash assist: the two losers' torn-clothes sequences ran one after the other, the
 * white flash twice as long as a single loss). A SECOND change lane, port only, for exactly that case: when a fighter
 * in its loss action 0x104 asks for its model change while another loser of the same connected sequence, of the
 * OTHER half of the fighters (0 / 1 vs 2 / 3: their model reloads have separate staging, btl_obj.c BtlRes_Reload /
 * BtlRes_ReloadBig), already has one active or waiting in the ring, the request goes to this lane instead of the
 * ring and is served at the same time (battle_load.c BtlLoad_PortStepLane2). It is a model-only reload (the torn
 * costume of the same character: the animations, voice bank and data stay; the shared voice bank buffer is never
 * touched by this lane). The owner sees the same protocol (BtlChange_IsLoadedFor / SetReady / SetDone). Game state.
 */
static BtlChangeReq sPortLane2Req;
static s32 sPortLane2State; /* BTL_CHANGE_*: IDLE (free), STARTED, TAKEN, LOADED, READY, DONE */
static s32 sPortLane2Stop;  /* its time-stop word: raised / lowered by BtlChange_Update, as the queue's own */

/* 1 while the lane holds a request (from its start to the owner's SetDone). */
s32 BtlChange_PortLane2Active(void) {
    return sPortLane2State != BTL_CHANGE_IDLE;
}

/* The lane's owner, -1 none. */
s32 BtlChange_PortLane2Player(void) {
    return sPortLane2State != BTL_CHANGE_IDLE ? sPortLane2Req.player : -1;
}

/* For the loader: 1 (and the request's words) when the lane's request waits to be taken. */
s32 BtlChange_PortLane2Pending(s32 *player, s32 *chara, s32 *costume, s32 *variant) {
    if (sPortLane2State != BTL_CHANGE_STARTED) {
        return 0;
    }
    *player = sPortLane2Req.player;
    *chara = sPortLane2Req.chara;
    *costume = sPortLane2Req.costume;
    *variant = sPortLane2Req.variant;
    return 1;
}

s32 BtlChange_PortLane2State(void) {
    return sPortLane2State;
}

void BtlChange_PortLane2Set(s32 state) {
    sPortLane2State = state;
}

static void BtlChange_PortLane2Trace(const char *what) {
    extern char *getenv(const char *);
    extern int printf(const char *, ...);
    extern s32 BtlChar_GetFrame(void);
    if (getenv("BT3_TRACE_SEQ") != NULL || getenv("BT3_TRACE_ASSIST") != NULL) {
        printf("bt3: change lane 2: fighter %d %s, fight frame %d%c", (int)sPortLane2Req.player, what, (int)BtlChar_GetFrame(), 10);
    }
}

/* Whether a CHARA request of fighter `player` goes to the second lane (see above). */
static s32 BtlChange_PortLane2Takes(s32 player) {
    extern int Bt3TagTeam_Enabled(void), Bt3TagTeam_InSeqWith(int a, int b);
    extern s32 BtlAct_GetCurrent(void *chr);
    extern void *BtlChar_Get(s32 i);
    extern s32 BtlChar_GetCount(void);
    BtlChangeQueue *q = &gBtlChars->change;
    s32 x, r, has;

    if (Bt3TagTeam_Enabled() && sPortLane2State == BTL_CHANGE_IDLE && player >= 0 && player <= 3) {
        extern int Bt3TagTeam_AssistCine(int a);
        if (Bt3TagTeam_AssistCine(player) == 2) {
            return 1; /* (part 89: a connection cinematic's second victim, at the same time as the victim) */
        }
    }
    if (!Bt3TagTeam_Enabled() || sPortLane2State != BTL_CHANGE_IDLE || player < 0 || player > 3 ||
        BtlAct_GetCurrent(BtlChar_Get(player)) != 0x104) {
        return 0;
    }
    for (x = 0; x < 4 && x < BtlChar_GetCount(); x++) {
        if (x == player || (x < 2) == (player < 2) || !Bt3TagTeam_InSeqWith(player, x) ||
            BtlAct_GetCurrent(BtlChar_Get(x)) != 0x104) {
            continue;
        }
        has = q->cur != NULL && q->state != BTL_CHANGE_DONE && q->cur->player == x && q->cur->kind == BTL_CHANGE_KIND_CHARA;
        for (r = q->read; r != q->write && !has; r = (r + 1) % BTL_CHANGE_RING) {
            has = q->req[r].player == x && q->req[r].kind == BTL_CHANGE_KIND_CHARA;
        }
        if (has) {
            return 1;
        }
    }
    return 0;
}
#endif

/* Reserves the next slot of the request ring, or returns NULL when it is full. */
BtlChangeReq *BtlChange_Alloc(void) {
    BtlChangeQueue *q = &gBtlChars->change;
    s32 w = q->write;

    if ((w + 1) % BTL_CHANGE_RING == q->read) {
        return NULL;
    }
    q->write = (w + 1) % BTL_CHANGE_RING;
    return &q->req[w];
}

/* Takes the oldest request out of the ring, or returns NULL when it is empty. */
BtlChangeReq *BtlChange_Pop(void) {
    BtlChangeQueue *q = &gBtlChars->change;
    s32 r = q->read;

    if (q->write == r) {
        return NULL;
    }
    q->read = (r + 1) % BTL_CHANGE_RING;
    return &q->req[r];
}

/* Empties the request queue and clears the time-stop word. */
void BtlChange_Reset(void) {
    memset(&gBtlChars->change, 0, sizeof(BtlChangeQueue));
#ifdef PORT
    sPortLane2State = BTL_CHANGE_IDLE; /* (part 83) */
    sPortLane2Stop = 0;
#endif
}

/* Once per frame: retires a finished request, starts the next one, and sets the time-stop word while one is active. */
void BtlChange_Update(void) {
    BtlChangeQueue *q = &gBtlChars->change;

#ifdef PORT
    if (sPortLane2State == BTL_CHANGE_DONE) { /* (part 83: the second lane's request is retired the same way) */
        BtlChange_PortLane2Trace("done (lane free)");
        sPortLane2State = BTL_CHANGE_IDLE;
    }
    sPortLane2Stop = sPortLane2State != BTL_CHANGE_IDLE; /* (from the frame after the request, as the queue's word) */
#endif

    if (q->state == BTL_CHANGE_DONE) {
        q->state = BTL_CHANGE_IDLE;
        q->loaded = 0;
        q->cur = NULL;
    }
    if (q->cur == NULL) {
        q->cur = BtlChange_Pop();
        if (q->cur == NULL) {
            q->timeStop = 0;
        } else {
            q->state = BTL_CHANGE_STARTED;
            q->loaded = 0;
            q->timeStop = 1;
        }
    } else {
        q->timeStop = 1;
    }
#ifdef PORT
    {   /* BT3_TRACE_SEQ (testing): every change of the time-stop word / its owner, and whether it is a pair-only stop */
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        extern int fflush(void *);
        extern s32 BtlChar_GetFrame(void);
        static s32 lastStop = 0, lastOwner = -1;
        s32 owner = q->cur != NULL ? q->cur->player : -1;
        if ((q->timeStop != lastStop || owner != lastOwner) && getenv("BT3_TRACE_SEQ") != NULL) {
            printf("bt3: timestop: %d owner %d pair mask %d at fight frame %d%c", (int)q->timeStop, (int)owner,
                   (int)BtlChange_PortPairMask(), (int)BtlChar_GetFrame(), 10);
            fflush(NULL);
        }
        lastStop = q->timeStop;
        lastOwner = owner;
    }
#endif
}

/* Queues a character model change (transformation, fusion, member switch) for a player. */
void BtlChange_RequestChara(s32 player, s32 chara, s32 costume, s32 variant, s32 animChara, s32 unk18, s32 voiceChara) {
    BtlChangeReq *req;
#ifdef PORT
    if (BtlChange_PortLane2Takes(player)) { /* (part 83: a second loser's torn clothes, at the same time as the first's) */
        sPortLane2Req.player = player;
        sPortLane2Req.kind = BTL_CHANGE_KIND_CHARA;
        sPortLane2Req.chara = chara;
        sPortLane2Req.costume = costume;
        sPortLane2Req.variant = variant;
        sPortLane2Req.animChara = animChara;
        sPortLane2Req.unk18 = unk18;
        sPortLane2Req.voiceChara = voiceChara;
        sPortLane2Req.slot = 0;
        sPortLane2State = BTL_CHANGE_STARTED;
        BtlChange_PortLane2Trace("asks for its model change: second lane");
        return;
    }
#endif
    req = BtlChange_Alloc();
#ifdef PORT
    {   /* BT3_TRACE_SEQ (testing): every model change asked for */
        extern char *getenv(const char *);
        extern int printf(const char *, ...);
        if (getenv("BT3_TRACE_SEQ") != NULL) {
            printf("bt3: change: player %d chara %d costume %d variant %d%s%c", (int)player, (int)chara, (int)costume,
                   (int)variant, req == NULL ? " (NO SLOT)" : "", 10);
        }
    }
#endif

    if (req != NULL) {
        req->player = player;
        req->chara = chara;
        req->costume = costume;
        req->variant = variant;
        req->animChara = animChara;
        req->unk18 = unk18;
        req->voiceChara = voiceChara;
        req->kind = BTL_CHANGE_KIND_CHARA;
        req->slot = 0;
    }
#ifdef PORT
    {   /* (part 89) the victim of a connection cinematic with a second victim: the second victim's torn clothes are asked
           for now too (the second lane) */
        extern int Bt3TagTeam_Enabled(void), Bt3TagTeam_AssistCine(int a), Bt3TagTeam_AssistOf(int a);
        extern void BtlAct_PortSecondVictimTear(void *chr);
        extern void *BtlChar_Get(s32 i);
        s32 f;
        if (req != NULL && Bt3TagTeam_Enabled()) {
            extern s32 BtlChar_GetCount(void);
            for (f = 0; f < BtlChar_GetCount() && f < 6; f++) { /* (part 138: fighters 4 / 5 too) */
                if (f != player && Bt3TagTeam_AssistCine(f) == 2 && Bt3TagTeam_AssistOf(f) == player) {
                    BtlAct_PortSecondVictimTear(BtlChar_Get(f));
                }
            }
        }
    }
#endif
}

/* Queues the load of an extra object for a player. */
void BtlChange_RequestObject(s32 player, s32 id, s32 costume, s32 variant, s32 slot) {
    BtlChangeReq *req = BtlChange_Alloc();

    if (req != NULL) {
        req->player = player;
        req->kind = BTL_CHANGE_KIND_OBJECT;
        req->id = id;
        req->costume = costume;
        req->variant = variant;
        req->animChara = -1;
        req->unk18 = -1;
        req->voiceChara = -1;
        req->slot = slot;
    }
}

/* The loader has picked up the active request. */
void BtlChange_SetTaken(void) {
    BtlChangeQueue *q = &gBtlChars->change;

    if (q->cur != NULL) {
        q->state = BTL_CHANGE_TAKEN;
    }
}

/* The files of the active request are in memory. */
void BtlChange_SetLoaded(void) {
    BtlChangeQueue *q = &gBtlChars->change;

    if (q->cur != NULL) {
        q->state = BTL_CHANGE_LOADED;
        q->loaded = 1;
    }
}

/* Tells a player whether the files of its own active request are in memory. */
s32 BtlChange_IsLoadedFor(s32 player) {
    BtlChangeQueue *q = &gBtlChars->change;

#ifdef PORT
    if (sPortLane2State != BTL_CHANGE_IDLE && sPortLane2Req.player == player) { /* (part 83) */
        return sPortLane2State >= BTL_CHANGE_LOADED;
    }
#endif

    if (q->cur == NULL) {
        return 0;
    }
    if (q->cur->player != player) {
        return 0;
    }
    return q->loaded;
}

/* Tells whether the files of the active request are in memory. */
s32 BtlChange_IsLoaded(void) {
    BtlChangeQueue *q = &gBtlChars->change;

    if (q->cur != NULL) {
        return q->loaded;
    }
    return 0;
}

#ifdef PORT
/* Phase 1, sub-step 6b (part 55, owner's rule: a CONNECTION cinematic stops only its two fighters). A model change asked
   for inside a connected sequence (the victim's torn clothes at an ultimate's connection, Genkidama; an object a
   technique loads) raised the time-stop word for EVERYONE until the cinematic let it go: the fighters outside the pair
   took no input and did not move ("they just cannot move"). With Tag Team, when the active request's owner (the
   fighter, BTLCHG_WHO) is in a connected sequence, the stop is the pair's only: the mask of the two fighters, else 0
   (no stop, or a stop for everyone: transformations and other changes outside a sequence, as the original). Game
   state only (the queue and the sequence pairs). BT3_NO_TSFIX=1 (testing) turns it off for comparison. */
s32 BtlChange_PortPairMask(void) {
    extern int Bt3TagTeam_Enabled(void), Bt3TagTeam_SeqMask(int i);
    extern char *getenv(const char *);
    static s32 off = -1;
    BtlChangeQueue *q = &gBtlChars->change;
    s32 who;
    s32 partner;

    if (q->timeStop == 0 || q->cur == NULL || !Bt3TagTeam_Enabled()) {
        return 0;
    }
    if (off < 0) {
        off = getenv("BT3_NO_TSFIX") != NULL;
    }
    who = q->cur->player;
    if (off || who < 0 || who > 5) { /* (part 138: a change of fighter 4 / 5 in a sequence stops only its sequence, as 0..3's) */
        return 0;
    }
    /* (part 79, P1: every member of the sequence, the pair plus whoever assists it -- the pair alone: the same two bits;
       0 in none) */
    partner = Bt3TagTeam_SeqMask(who);
    {   /* (part 82, user's playtest of the clash assist: the losing fighter and its losing assistant fell one after the
           other: the torn-clothes reload of the first stopped the other in the middle of its own backwards fall. The
           game serves one model change at a time, so the reloads stay one after the other, but another member of the
           sequence that is itself in its loss action 0x104 is not stopped by this one: both falls run together) */
        extern s32 BtlAct_GetCurrent(void *chr);
        extern void *BtlChar_Get(s32 i);
        extern s32 BtlChar_GetCount(void);
        s32 j;
        for (j = 0; j < 6 && j < BtlChar_GetCount(); j++) { /* (part 138: fighters 4 / 5 too) */
            if (j != who && ((partner >> j) & 1) && BtlAct_GetCurrent(BtlChar_Get(j)) == 0x104) {
                partner &= ~(1 << j);
            }
        }
    }
    return partner;
}

/* Part 59: 1 when fighter `who` has a change request WAITING in the ring behind another fighter's active one (its
   transformation cannot go on before that one is served). Game state only. */
s32 BtlChange_PortWaitsBehind(s32 who) {
    BtlChangeQueue *q = &gBtlChars->change;
    s32 r;

    if (q->cur == NULL || q->cur->player == who) {
        return 0;
    }
    for (r = q->read; r != q->write; r = (r + 1) % BTL_CHANGE_RING) {
        if (q->req[r].player == who) {
            return 1;
        }
    }
    return 0;
}

/* Part 60: 1 when a change of ANOTHER fighter than `who` is active or waiting in the ring. Game state only. */
s32 BtlChange_PortOtherBusy(s32 who) {
    BtlChangeQueue *q = &gBtlChars->change;
    s32 r;

    if (q->cur != NULL && q->cur->player != who) {
        return 1;
    }
    for (r = q->read; r != q->write; r = (r + 1) % BTL_CHANGE_RING) {
        if (q->req[r].player != who) {
            return 1;
        }
    }
    if (sPortLane2State != BTL_CHANGE_IDLE && sPortLane2Req.player != who) { /* (part 83: the second lane too) */
        return 1;
    }
    return 0;
}

/* (part 83) The fighters the second lane's change stops: its owner's connected sequence (pair + assistants), but not
   another member that is itself in its loss action 0x104 (as BtlChange_PortPairMask). */
static s32 BtlChange_PortLane2Mask(void) {
    extern int Bt3TagTeam_SeqMask(int i);
    extern s32 BtlAct_GetCurrent(void *chr);
    extern void *BtlChar_Get(s32 i);
    extern s32 BtlChar_GetCount(void);
    s32 who, mask, j;

    if (sPortLane2State == BTL_CHANGE_IDLE) {
        return 0;
    }
    who = sPortLane2Req.player;
    mask = Bt3TagTeam_SeqMask(who) | (1 << who);
    for (j = 0; j < 6 && j < BtlChar_GetCount(); j++) { /* (part 138: fighters 4 / 5 too) */
        if (j != who && ((mask >> j) & 1) && BtlAct_GetCurrent(BtlChar_Get(j)) == 0x104) {
            mask &= ~(1 << j);
        }
    }
    return mask;
}

/* The time-stop word as seen by one fighter (offset 8 = the fighter index): the pair-only stop of a connected sequence's
   change (BtlChange_PortPairMask) stops only that pair; otherwise the word itself. */
s32 BtlChars_PortTimeStopFor(void *chr) {
    s32 mask = BtlChange_PortPairMask();
    s32 f = *(s32 *)((u8 *)chr + 8);

    if (sPortLane2Stop && sPortLane2State != BTL_CHANGE_IDLE && f >= 0 && f < 6 && ((BtlChange_PortLane2Mask() >> f) & 1)) { /* (part 138: 4 / 5 too) */
        return 1; /* (part 83: the second lane's change stops its sequence as the first's does) */
    }
    if (mask == 0) {
        return gBtlChars->change.timeStop;
    }
    return f >= 0 && f < 6 && ((mask >> f) & 1) ? gBtlChars->change.timeStop : 0; /* (part 138: 4 / 5 too) */
}
#endif

/* Returns the time-stop word: non-zero while a change request is active. */
s32 BtlChars_IsTimeStopped(void) {
#ifdef PORT
    /* (part 55: a pair-only stop does not stop the world: the frame counter, the random generators and every fighter
       outside the pair go on; the pair's own code asks BtlChars_PortTimeStopFor) */
    if (BtlChange_PortPairMask() != 0) {
        return 0;
    }
#endif
    return gBtlChars->change.timeStop;
}

/* Returns the player that owns the active request, or -1. */
s32 BtlChange_GetPlayer(void) {
    BtlChangeReq *cur = gBtlChars->change.cur;

    if (cur != NULL) {
        return cur->player;
    }
    return -1;
}

#ifdef PORT
/* (part 89) 1 when fighter player has no character change in the ring, or its active one is READY or over (its new model
   swapped in): the second victim's swap follows the victim's. */
s32 BtlChange_PortRingSwapped(s32 player) {
    BtlChangeQueue *q = &gBtlChars->change;
    s32 r;
    if (q->cur != NULL && q->cur->player == player) {
        return q->state >= BTL_CHANGE_READY;
    }
    for (r = q->read; r != q->write; r = (r + 1) % BTL_CHANGE_RING) {
        if (q->req[r].player == player) {
            return 0;
        }
    }
    return 1;
}
#endif

/* The owning fighter is ready for the new model to be swapped in. */
void BtlChange_SetReady(s32 player) {
    BtlChangeQueue *q = &gBtlChars->change;

#ifdef PORT
    if (sPortLane2State != BTL_CHANGE_IDLE && sPortLane2Req.player == player) { /* (part 83) */
        if (sPortLane2State == BTL_CHANGE_LOADED) {
            sPortLane2State = BTL_CHANGE_READY;
            BtlChange_PortLane2Trace("ready for the swap");
        }
        return;
    }
#endif

    if (q->cur != NULL && q->cur->player == player) {
        q->state = BTL_CHANGE_READY;
#ifdef PORT
        {   /* BT3_TRACE_SEQ / BT3_TRACE_ASSIST (testing, part 89): the frame a model change of the queue is swapped in */
            extern char *getenv(const char *);
            extern int printf(const char *, ...);
            extern s32 BtlChar_GetFrame(void);
            if (getenv("BT3_TRACE_SEQ") != NULL || getenv("BT3_TRACE_ASSIST") != NULL) {
                printf("bt3: change: fighter %d ready for the swap (queue), fight frame %d%c", (int)player, (int)BtlChar_GetFrame(), 10);
            }
        }
        {   /* (part 89) a connection cinematic's second victim of this fighter whose torn model waits in the second lane is
               swapped in the same frame */
            extern int Bt3TagTeam_AssistCine(int a), Bt3TagTeam_AssistOf(int a);
            if (sPortLane2State == BTL_CHANGE_LOADED && Bt3TagTeam_AssistCine(sPortLane2Req.player) == 2 &&
                Bt3TagTeam_AssistOf(sPortLane2Req.player) == player) {
                sPortLane2State = BTL_CHANGE_READY;
                BtlChange_PortLane2Trace("ready for the swap, with the victim's (same frame)");
            }
        }
#endif
    }
}

/* The owning fighter has finished with the request; BtlChange_Update retires it. */
void BtlChange_SetDone(s32 player) {
    BtlChangeQueue *q = &gBtlChars->change;

#ifdef PORT
    if (sPortLane2State != BTL_CHANGE_IDLE && sPortLane2Req.player == player) { /* (part 83) */
        sPortLane2State = BTL_CHANGE_DONE;
        return;
    }
#endif

    if (q->cur != NULL && q->cur->player == player) {
        q->state = BTL_CHANGE_DONE;
    }
}

#ifdef PORT
/* Phase 1, sub-step 6b (the softlock watchdog, port/src/headless.c): the queue as numbers. out[0] state, [1] loaded,
   [2] read, [3] write, [4] the active request's kind, [5] its character / object id, [6] the waiting requests' owners
   as decimal digits, oldest first (-1: none). */
void BtlChange_PortDescribe(s32 *out) {
    BtlChangeQueue *q = &gBtlChars->change;
    s32 r, digits = -1;

    out[0] = q->state;
    out[1] = q->loaded;
    out[2] = q->read;
    out[3] = q->write;
    out[4] = q->cur != NULL ? q->cur->kind : -1;
    out[5] = q->cur != NULL ? q->cur->chara : -1;
    for (r = q->read; r != q->write; r = (r + 1) % BTL_CHANGE_RING) {
        digits = (digits < 0 ? 0 : digits * 10) + q->req[r].player;
    }
    out[6] = digits;
}
#endif
