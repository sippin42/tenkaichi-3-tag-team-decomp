/* The match summary, part M1 (part 276; design A of decomp/tagteam_pc_port/MATCH_ANALYSIS_RECON.md, its "Parte 276").
 *
 * Simple counters of one fight, PER FIGHTER (= per player: the owner, 2026-11-25: "hay que tener posibilidad de separar lo
 * que hace cada jugador por separado"), read from the fight and never written to it:
 *  - GAME STATE: this file is listed in port/tools/make_state.py PORT_STATE, so the counters are saved, restored and
 *    compared with the rest of the game (rollback, SYNCTEST, TAS slots). A rollback takes them back with everything
 *    else: a re-simulated frame counts once, and the four copies of an online session hold the same numbers.
 *  - Read only: Bt3MatchStats_Tick (src/battle/btl_char_mgr.c, the end of BtlChar_RaiseEvents, once a fight frame per
 *    fighter that is not stopped) reads gauges, flags, the action and the AI / assist tables through the game's own
 *    readers; no random numbers, no drawing, no sound, no settings, nothing of this copy (its slot, pad, view), nothing
 *    PORT_HOST. It counts also while a rollback re-simulates (gPortResim), online and offline alike.
 *  - Bt3MatchStats_Reset (btl_char_mgr.c BtlChar_ResetAll, with the fighters): a new fight, new counters.
 *  - Closed (frozen) on the first fight frame the result is decided (the battle sequence's state 4..6): what happens in the
 *    poses and the end menu does not count. The close also takes the result (end kind, winning team) and the game's own
 *    best combo per side.
 *  - A player who leaves in the middle of a fight (part 266, src/menu/port_netend.c): from the fight frame the CPU took
 *    his fighter (the fighter's input turned to injected) his counters stop; `cpu` says from which frame. What the CPU
 *    did after that is not credited to anybody.
 *  - Practice does not count: the training modes (Battle_GetMode() 5 / 6: the training menu, its scenarios) and the
 *    attract demo (7) leave everything at zero and no summary is written.
 *
 * The summary (HOST side, Bt3MatchStats_HostBlank from port/src/plat_stub.c Port_VBlank): a canonical JSON (fixed key
 * order, integers only, no spaces) of the closed counters, its FNV-1a 64 hash, ONLY with BT3_MATCH_SUMMARY set (testing,
 * M1): written once per fight, 60 live blanks after the close was first seen (far past any rollback window: a close
 * that a rollback undoes and redoes is seen again), as one line appended to the file BT3_MATCH_SUMMARY names
 * (BT3_MATCH_SUMMARY=1: the log only) plus the log lines "bt3: summary: ..." and "bt3: summary json: ...". Unset:
 * nothing is printed or written (the counters still run: they are state). The emission to the server (when the result
 * is sure, gs/net.c) is part M3; attribution (damage dealt per player) is part M2: per-fighter blocks leave room for it.
 *
 * Format v1 (key list of MATCH_ANALYSIS_RECON.md 3.4 / M1, without the per-team block: the owner's decision 2 of
 * 2026-11-25, "sin el bloque por equipo (que se deduce de los jugadores)"):
 *   {"v":1,"fr":<fight frames to the close>,"sec":<battle clock seconds>,"end":<0 other, 1 K.O., 2 time up, 3 ring out /
 *    forced defeat, 4 a team left>,"win":<winning team, -1 none>,"cb":[[<team 0 best combo hits>,<its damage>],[team 1]],
 *    "p":[{per fighter, in fighter order = slot order of the session of 4},...]}
 *   per fighter: s slot (fighter index), t team, c0 / c1 character at its first counted frame / at the close, hp / hpm
 *   health and maximum at the close, di health lost, hi hits taken, ko times its health reached 0, rv times it came back
 *   from 0, kis / kig ki spent / gained, bls blast stock spent (1000 = one bar), kb ki blasts, b1 Blast 1 skills, b2 Blast 2
 *   techniques, ul Ultimates, tr transformations, fu fusions, sp sparkings (max power), kx times out of ki (guard broken),
 *   gd guards, ds dashes (homing 0x19, dragon 0x1A, circle 0x33), vn vanishing steps and vanish behind (0x20..0x24), th
 *   grabs tried (0xB4), bs beam struggles (clash A entered), as clash assists given (Tag Team), air / near per mille of
 *   its counted frames in flight (flag 0xE) / close to its opponent (flag 0x13), cpu the fight frame the CPU took it
 *   (0 never).
 * Provisional definitions of v1 (the owner: "se deciden cuando haya entrenamientos grabados"; a change = a new "v"):
 *   "near" is the game's own close range (flag 0x13, the lock-on's close distance): no threshold of ours. M1 has no combo
 *   count, so no "minimum combo" yet (MS_V1_COMBO_MIN below is kept for M2 with the version). */
#include <stdio.h>
#include <string.h>
#include "port_host.h"

#define MS_FIGHTERS 6
#define MS_V1_COMBO_MIN 3 /* (v1, provisional, unused in M1: a "combo" for M2's counts = 3 hits or more) */
#define MS_EMIT_BLANKS 60 /* live blanks the close must stand before the summary is written (rollback window: 8) */

extern char *getenv(const char *name);
extern int atoi(const char *s);
extern int BtlChar_GetFrame(void);
extern int BtlChar_GetCount(void);
extern void *BtlChar_Get(int i);
extern int BtlChar_TestFlag(void *chr, int n);
extern int BtlChar_IsFlagRaised(void *chr, int n);
extern int BtlChar_PortRecCtrl(int i); /* btl_char_mgr.c: 0x100 = the fighter takes injected (CPU) input */
extern int BtlAct_GetCurrent(void *chr);
extern void BtlMember_PortGauges(void *chr, int *out); /* health, max, ki, max, blast, max */
extern int BtlCharApi_GetChara(int objId);
extern int BtlSeq_GetState(void);
extern int BtlSeq_PortClockSeconds(void);
extern int Battle_GetMode(void);
extern void *Battle_GetResult(void);
extern int Bt3TagTeam_Team(int f);
extern int Bt3TagTeam_Absent(int f);
extern int Bt3TagTeam_AssistOf(int i);
extern int PortNetEnd_ForfeitTeam(void); /* src/menu/port_netend.c (part 266): the team that lost by leaving, -1 none */
extern int PortNetEnd_CpuFrame(int k);   /* (the same) the fight frame the CPU took slot k's fighter, 0 never */
extern int gPortResim;

typedef struct {
    int seen;      /* counted from its first fight frame */
    int human;     /* its input was not injected at that frame (a player's, not a CPU's) */
    int cpu;       /* the fight frame the CPU took it (0 never): its counters stop there */
    int pad;       /* its controller at that frame */
    int objId;
    int c0, c1, hp, hpm;
    int hpWas, kiWas, blWas, hitsWas, actWas, assistWas;
    int di, hi, ko, rv, kis, kig, bls, kb, b1, b2, ul, tr, fu, sp, kx, gd, ds, vn, th, bs, as;
    int ticks, airTicks, nearTicks;
} MsFighter;

/* GAME STATE (make_state.py PORT_STATE): the counters of the fight in progress or just closed. */
static struct {
    int serial;    /* fights reset since the start (a new number = a new fight for the host's writer) */
    int used;      /* this fight counted (a fight frame of a counted mode was seen) */
    int practice;  /* a training mode / the demo: nothing counts, no summary */
    int closed;
    int fr, sec, end, win, cb[2][2];
    MsFighter f[MS_FIGHTERS];
} sMS;

void Bt3MatchStats_Reset(void) {
    int serial = sMS.serial + 1;
    memset(&sMS, 0, sizeof sMS);
    sMS.serial = serial;
}

static int in(int a, int lo, int hi) {
    return a >= lo && a <= hi;
}

/* The gauges' and the taken combo's changes since the last look (also at the close, for the frame that decided it). */
static void gauges(MsFighter *m, void *chr) {
    int g[6], hits = *(int *)((char *)chr + 0xD44); /* (BtlMemberCombo.hits of the fighter being hit, +0xD40 + 4) */
    BtlMember_PortGauges(chr, g);
    if (g[0] < m->hpWas) {
        m->di += m->hpWas - g[0];
    }
    if (m->hpWas > 0 && g[0] <= 0) {
        m->ko++;
    } else if (m->hpWas <= 0 && g[0] > 0) {
        m->rv++;
    }
    if (g[2] < m->kiWas) {
        m->kis += m->kiWas - g[2];
    } else {
        m->kig += g[2] - m->kiWas;
    }
    if (g[4] < m->blWas) {
        m->bls += m->blWas - g[4];
    }
    if (hits > m->hitsWas) {
        m->hi += hits - m->hitsWas;
    } else if (hits < m->hitsWas && hits > 0) { /* (a new combo began after the last one ended) */
        m->hi += hits;
    }
    m->hpWas = g[0];
    m->kiWas = g[2];
    m->blWas = g[4];
    m->hitsWas = hits;
}

static void close_fight(void) {
    int i, *res = (int *)Battle_GetResult(); /* BattleResult: winner +0, reason +4, best combo damage +0x1C[2], hits +0x24[2] */
    int forfeit = PortNetEnd_ForfeitTeam();
    for (i = 0; i < MS_FIGHTERS && i < BtlChar_GetCount(); i++) {
        MsFighter *m = &sMS.f[i];
        void *chr = BtlChar_Get(i);
        int g[6];
        if (!m->seen) {
            continue;
        }
        if (m->cpu == 0) {
            gauges(m, chr);
        }
        BtlMember_PortGauges(chr, g);
        m->hp = g[0];
        m->hpm = g[1];
        m->c1 = BtlCharApi_GetChara(m->objId);
    }
    sMS.fr = BtlChar_GetFrame();
    sMS.sec = BtlSeq_PortClockSeconds();
    sMS.win = (res[0] & 1) ? 0 : (res[0] & 2) ? 1 : -1;
    sMS.end = forfeit >= 0 ? 4 : (res[1] & 1) ? 1 : (res[1] & 2) ? 2 : (res[1] & 4) ? 3 : 0;
    for (i = 0; i < 2; i++) {
        sMS.cb[i][0] = res[9 + i];  /* (+0x24: hits) */
        sMS.cb[i][1] = res[7 + i];  /* (+0x1C: damage) */
    }
    sMS.closed = 1;
}

/* btl_char_mgr.c BtlChar_RaiseEvents, after the original code: one fighter's fight frame. Reads only. */
void Bt3MatchStats_Tick(void *chr, int objId) {
    int f = *(int *)((char *)chr + 8), state, act, ctrl, assist;
    MsFighter *m;

    if (sMS.closed || f < 0 || f >= MS_FIGHTERS) {
        return;
    }
    {
        int mode = Battle_GetMode();
        if (mode == 5 || mode == 6 || mode == 7) {
            sMS.practice = 1;
            return;
        }
    }
    state = BtlSeq_GetState();
    if (state >= 4 && state <= 6) {
        if (sMS.used) {
            close_fight();
        }
        return;
    }
    if (state != 3 || Bt3TagTeam_Absent(f)) { /* (3: the fight itself; not the entrances) */
        return;
    }
    sMS.used = 1;
    m = &sMS.f[f];
    ctrl = BtlChar_PortRecCtrl(f);
    act = BtlAct_GetCurrent(chr);
    assist = Bt3TagTeam_AssistOf(f);
    if (!m->seen) {
        int g[6];
        BtlMember_PortGauges(chr, g);
        m->seen = 1;
        m->objId = objId;
        m->human = ctrl >= 0 && !(ctrl & 0x100);
        m->pad = ctrl & 0xFF; /* (its controller = its slot in a session of 4) */
        m->c0 = m->c1 = BtlCharApi_GetChara(objId);
        m->hpWas = g[0];
        m->kiWas = g[2];
        m->blWas = g[4];
        m->hitsWas = *(int *)((char *)chr + 0xD44);
        m->actWas = act;
        m->assistWas = assist;
        return;
    }
    if (m->cpu != 0) {
        return;
    }
    if (m->human && ctrl >= 0 && (ctrl & 0x100)) { /* (part 266: a player left, the CPU took his fighter) */
        int at = PortNetEnd_CpuFrame(m->pad); /* (the frame port_netend.c took it: this look can come a frame later) */
        m->cpu = at > 0 && at <= BtlChar_GetFrame() ? at : BtlChar_GetFrame() > 0 ? BtlChar_GetFrame() : 1;
        return;
    }
    gauges(m, chr);
    m->sp += BtlChar_IsFlagRaised(chr, 6) != 0;
    m->kx += BtlChar_IsFlagRaised(chr, 0xBE) != 0;
    if (BtlChar_TestFlag(chr, 8)) { /* (an action entered this frame) */
        if (in(act, 0xAE, 0xB3)) {
            m->kb++;
        } else if (in(act, 0xFD, 0x102) && !in(m->actWas, 0xFD, 0x102)) {
            m->b1++;
        } else if (in(act, 0x105, 0x12C) && !in(m->actWas, 0x105, 0x13B)) {
            int cls = act == 0x105 ? 4 : (act - 0x106) % 3 + 2; /* (BtlAct_GetIdClass) */
            if (cls == 4) {
                m->ul++;
            } else {
                m->b2++;
            }
        } else if (in(act, 0x130, 0x132) && !in(m->actWas, 0x130, 0x132)) {
            m->bs++;
        } else if (in(act, 0xEC, 0xF0)) {
            m->tr++;
        } else if (act == 0xF1 || act == 0xF2) {
            m->fu++;
        } else if (act == 0x38) {
            m->gd++;
        } else if (act == 0x19 || act == 0x1A || act == 0x33) {
            m->ds++;
        } else if (in(act, 0x20, 0x24)) {
            m->vn++;
        } else if (act == 0xB4) {
            m->th++;
        }
    }
    if (m->assistWas < 0 && assist >= 0) {
        m->as++;
    }
    m->ticks++;
    m->airTicks += BtlChar_TestFlag(chr, 0xE) != 0;
    m->nearTicks += BtlChar_TestFlag(chr, 0x13) != 0;
    m->actWas = act;
    m->assistWas = assist;
}

/* ---- HOST side: the summary's text, its hash and (testing) its output. Nothing here writes the game's state. ---- */

static int put(char *out, int at, int size, const char *fmt, int a, int b) {
    int n;
    if (at < 0 || at >= size) {
        return -1;
    }
    n = snprintf(out + at, size - at, fmt, a, b);
    return n < 0 || n >= size - at ? -1 : at + n;
}

static int permille(int part, int whole) {
    return whole > 0 ? (int)((long long)part * 1000 / whole) : 0;
}

/* The canonical JSON of the closed summary (a pure function of the state): its length, -1 when it did not fit. */
int Bt3MatchStats_Json(char *out, int size) {
    int at = 0, i, first = 1;
    at = put(out, at, size, "{\"v\":1,\"fr\":%d,\"sec\":%d", sMS.fr, sMS.sec);
    at = put(out, at, size, ",\"end\":%d,\"win\":%d", sMS.end, sMS.win);
    at = put(out, at, size, ",\"cb\":[[%d,%d],", sMS.cb[0][0], sMS.cb[0][1]);
    at = put(out, at, size, "[%d,%d]],\"p\":[", sMS.cb[1][0], sMS.cb[1][1]);
    for (i = 0; i < MS_FIGHTERS; i++) {
        const MsFighter *m = &sMS.f[i];
        if (!m->seen) {
            continue;
        }
        at = put(out, at, size, first ? "{\"s\":%d,\"t\":%d" : ",{\"s\":%d,\"t\":%d", i, Bt3TagTeam_Team(i));
        first = 0;
        at = put(out, at, size, ",\"c0\":%d,\"c1\":%d", m->c0, m->c1);
        at = put(out, at, size, ",\"hp\":%d,\"hpm\":%d", m->hp, m->hpm);
        at = put(out, at, size, ",\"di\":%d,\"hi\":%d", m->di, m->hi);
        at = put(out, at, size, ",\"ko\":%d,\"rv\":%d", m->ko, m->rv);
        at = put(out, at, size, ",\"kis\":%d,\"kig\":%d", m->kis, m->kig);
        at = put(out, at, size, ",\"bls\":%d,\"kb\":%d", m->bls / 100, m->kb); /* (1 bar = 100000: x1000 per bar) */
        at = put(out, at, size, ",\"b1\":%d,\"b2\":%d", m->b1, m->b2);
        at = put(out, at, size, ",\"ul\":%d,\"tr\":%d", m->ul, m->tr);
        at = put(out, at, size, ",\"fu\":%d,\"sp\":%d", m->fu, m->sp);
        at = put(out, at, size, ",\"kx\":%d,\"gd\":%d", m->kx, m->gd);
        at = put(out, at, size, ",\"ds\":%d,\"vn\":%d", m->ds, m->vn);
        at = put(out, at, size, ",\"th\":%d,\"bs\":%d", m->th, m->bs);
        at = put(out, at, size, ",\"as\":%d,\"air\":%d", m->as, permille(m->airTicks, m->ticks));
        at = put(out, at, size, ",\"near\":%d,\"cpu\":%d}", permille(m->nearTicks, m->ticks), m->cpu);
    }
    if (at < 0 || at + 3 > size) {
        return -1;
    }
    memcpy(out + at, "]}", 3);
    return at + 2;
}

/* FNV-1a 64 (as gs/net.c's digest) of the summary's bytes. */
unsigned long long Bt3MatchStats_Hash(const char *s, int n) {
    unsigned long long h = 0xCBF29CE484222325ull;
    int i;
    for (i = 0; i < n; i++) {
        h = (h ^ (unsigned char)s[i]) * 0x100000001B3ull;
    }
    return h;
}

/* The fight's summary is closed and ready (not practice): its serial, else 0. */
int Bt3MatchStats_Ready(void) {
    return sMS.closed && sMS.used && !sMS.practice ? sMS.serial : 0;
}

PORT_HOST static int sEnv = -1;          /* BT3_MATCH_SUMMARY: -1 not read, 0 unset, 1 log only, 2 file */
PORT_HOST static const char *sPath;
PORT_HOST static int sWatchSerial, sWatchBlanks, sDoneSerial;
PORT_HOST static char sText[4096];

/* plat_stub.c Port_VBlank, at its top (the state the last blank left): writes the summary once per fight, with
   BT3_MATCH_SUMMARY only. */
void Bt3MatchStats_HostBlank(void) {
    int serial, n;
    unsigned long long h;
    if (sEnv < 0) {
        const char *e = getenv("BT3_MATCH_SUMMARY");
        sEnv = e == NULL || e[0] == 0 ? 0 : (e[0] == '1' && e[1] == 0) ? 1 : 2;
        sPath = e;
    }
    if (sEnv == 0) {
        return;
    }
    serial = Bt3MatchStats_Ready();
    if (serial == 0 || serial != sWatchSerial) {
        sWatchSerial = serial;
        sWatchBlanks = 0;
        return;
    }
    if (serial == sDoneSerial || gPortResim) {
        return;
    }
    if (++sWatchBlanks < MS_EMIT_BLANKS) {
        return;
    }
    sDoneSerial = serial;
    n = Bt3MatchStats_Json(sText, sizeof sText);
    if (n < 0) {
        printf("bt3: summary: fight %d: does not fit in %d bytes%c", serial, (int)sizeof sText, 10);
        return;
    }
    h = Bt3MatchStats_Hash(sText, n);
    printf("bt3: summary: fight %d (fight frame %d): fnv1a64 %08x%08x, %d bytes%s%s%c", serial, sMS.fr,
           (unsigned)(h >> 32), (unsigned)h, n,
           sEnv == 2 ? " -> " : "", sEnv == 2 ? sPath : "", 10);
    printf("bt3: summary json: %s%c", sText, 10);
    if (sEnv == 2) {
        FILE *fp = fopen(sPath, "ab");
        if (fp != NULL) {
            fwrite(sText, 1, n, fp);
            fputc('\n', fp);
            fclose(fp);
        } else {
            printf("bt3: summary: cannot write %s%c", sPath, 10);
        }
    }
    fflush(stdout);
}
