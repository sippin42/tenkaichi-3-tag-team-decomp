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
 * Part M2 (291): ATTRIBUTION, what each player did to the others ("v":2; v1's keys stay first, unchanged):
 *  - Damage dealt: the caller of BtlMember_Damage names the attacker right before the call (bt3_matchstats.h; one line
 *    each: a blow / its guard chip / a grab's queued damage / a drain, btl_char_hit.c, btl_char_member.c; a ki blast,
 *    a skill, a technique and their guard chips, btl_char_coll_b.c; a beam struggle's loser and its assistant, the
 *    clashes of blows, btl_char_flag_clash.c / btl_act_e.c; the Tag Team's connection-cinematic extras; a crash into
 *    the ground / a wall, btl_char_coll_b.c / btl_act_a.c / btl_act_h_b.c, to the last foe that touched the fighter
 *    within MS_V2_CRASH_FRAMES), BtlMember_Damage takes it on entry and credits the health it really took (its return
 *    value) on exit. A damage with no foe behind it (own techniques' costs and recoils, the test hooks, a crash long
 *    after the last touch) is nobody's ("un", in the log only); one from a teammate likewise ("mate", log only).
 *  - The other counts at the point the game decides them: BtlHit_ApplyHit (a blow connected), BtlHit_ApplyGuard (its
 *    result), BtlHit_CheckDodge / BtlColl_TryDodge / BtlHit_CheckRush (a dodge that worked), BtlHit_CheckThrowBreak /
 *    BtlHit_CheckRush (flag 0x79), BtlClash_UpdateA / B / C (winner, loser), BtlRevive_Run (a revive given).
 *  - The same rules as M1: only while the fight counts (not practice, not closed), only the player's own deeds (from
 *    the frame the CPU takes a fighter that was a player's, nothing more is credited to it).
 * v2 keys behind cpu, per fighter: do damage dealt (= dm + dk + d2 + du + dx), dm melee (blows and their guard chips,
 *   grabs / throws), dk ki blasts, d2 Blast 2, du Ultimates (by the technique's slot, or the class of the action the
 *   attacker is in), dx other (Blast 1 skills, clashes of blows, crashes after a foe's touch, connection-cinematic
 *   extras), hl light blows connected (the Square rush chain, actions 0x44..0x46), hh heavy blows connected (0x47..0x66:
 *   smashes, dash smashes, flying kick / lift strike, vanish attacks, rush finishers), mc its best run of hits inside one
 *   combo of the game's counter on one victim, kd knock-outs dealt (its damage took the last health), gg timed guards
 *   (guard results 2..4), zc counters Z (guard result 8: flag 0x7B, Up + Square in time, also the New mechanics' war
 *   counter), ev dodges that worked (melee vanish / dodge, a technique dodged, a rush dodged), tb grabs broken (a throw
 *   or a rush technique's catch: flag 0x79), cw / cl clashes won / lost (beam struggle, clash of blows, chase clash),
 *   rm revives given to a teammate.
 *
 * Part M3 (decomp/tagteam_pc_port/TAGS_RECON.md "Parte M3"): three root arrays behind "p", one value per slot, still
 *   "v":2: rnd (Random character picked: the online select's draw, part randsel), x1 (the last 1 vs 2 stretch:
 *   one_vs_two) and k0 (times the ki went from > 0 to 0: gauges). 2 vs 2 = 198 keys. fu measured: one fusion = 1, to the
 *   fighter that asked (action 0xF1 the dance OR 0xF2 Potara: one of the two per fusion), 0 to the merged teammate.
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
#include "bt3_matchstats.h"
#include "bt3_newmech.h" /* (M3: BT3_REVIVE_COST, Bt3NewMech_ReviveOn) */
#include "bt3_tags.h"    /* (G-T1: BT3_TEST_TAGS, the awards in the log) */

#define MS_FIGHTERS 6
#define MS_V1_COMBO_MIN 3 /* (v1, provisional, unused in M1: a "combo" for M2's counts = 3 hits or more) */
#define MS_EMIT_BLANKS 60 /* live blanks the close must stand before the summary is written (rollback window: 8) */
/* (M2) kinds of damage dealt: by the action / slot that dealt it, as the game says (bt3_matchstats.h) */
#define MS_BYACT 0 /* (the caller's argument: the kind from the attacker's current action) */
#define MS_DM 1    /* melee: blows, guard chips of blows, grabs / throws */
#define MS_DK 2    /* ki blasts (the character's ki blast records) */
#define MS_D2 3    /* Blast 2 (technique slots 2 / 3) */
#define MS_DU 4    /* Ultimate (technique slot 4) */
#define MS_DX 5    /* other: Blast 1 skills (slots 0 / 1), clashes of blows, crashes into the ground / a wall after a foe's
                      touch, the Tag Team's connection-cinematic extras (D5 / second victim) */
#define MS_KINDS 6
#define MS_V2_CRASH_FRAMES 180 /* (v2, provisional) a crash's damage is the last foe's who touched the fighter at most 6 s
                                  before (the game's knockback / launch); later: nobody's */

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
extern int BtlFuse_PortMerged(int f); /* src/battle/btl_char_action.c (part 95): fighter f is merged (absorbed) in a fusion */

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
    /* part M2 (291): what it DID to the others (attribution) */
    int dmg[MS_KINDS]; /* damage dealt by kind (MS_DM..MS_DX; [0] unused): do = the sum */
    int hl, hh, mc, kd, gg, zc, ev, tb, cw, cl, rm;
    int run[MS_FIGHTERS]; /* (as a victim) the hits each fighter landed in its current combo (mc) */
    int lastBy, lastAt;   /* (as a victim) the last foe that touched it and the fight frame (crash damage's owner) */
    int un, mate;         /* (as a victim; log only, not in the summary) health lost with no foe behind it (its own
                             techniques' costs and recoils, test hooks, a crash long after the last touch) / to a teammate */
    /* part M3: root arrays of the summary (one value per slot) */
    int k0;               /* times its ki went from > 0 to 0 ("Bateria baja") */
    int x1;               /* its last 1 vs 2 stretch: 0 none, 1 alone with no chance to revive, 2 had the chance, 3 revived */
    int alone, gone;      /* in a 1 vs 2 stretch now; its teammate's body was disintegrated in it (revive blocked) */
} MsFighter;

/* GAME STATE (make_state.py PORT_STATE): the counters of the fight in progress or just closed. */
static struct {
    int serial;    /* fights reset since the start (a new number = a new fight for the host's writer) */
    int used;      /* this fight counted (a fight frame of a counted mode was seen) */
    int practice;  /* a training mode / the demo: nothing counts, no summary */
    int closed;
    int fr, sec, end, win, cb[2][2];
    int srcF, srcKind;   /* (M2) who the damage about to be dealt is from (set by the caller, -1 none) */
    int curF, curKind;   /* (M2) the same, taken by BtlMember_Damage on entry (the pending one is then cleared) */
    int curHits;         /* (M2) the victim's combo hits on entry */
    MsFighter f[MS_FIGHTERS];
} sMS;

/* (part randsel) the root array "rnd": bit q = fighter q got its character by Random in the select of 4 (the online
   select's draw, src/menu/menu_e_b.c TeamSel_PortParRandDraw). Set when the Tag Team select is left (game state there,
   the same on the 4 copies); NOT cleared by a new fight: the rematches of the same select keep their characters. */
static int sRndMask;

void Bt3MatchStats_SetRandom(int mask) {
    sRndMask = mask & 0x3F;
}

void Bt3MatchStats_Reset(void) {
    int serial = sMS.serial + 1, i;
    memset(&sMS, 0, sizeof sMS);
    sMS.serial = serial;
    sMS.srcF = sMS.curF = -1;
    for (i = 0; i < MS_FIGHTERS; i++) {
        sMS.f[i].lastBy = -1;
    }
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
    if (m->kiWas > 0 && g[2] <= 0) { /* (M3: k0, the ki emptied) */
        m->k0++;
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
        int g[6], merged;
        if (!m->seen) {
            continue;
        }
        /* (integration 8, the stats bug of part M1) a teammate merged in its team's fusion is hidden, its gauges read 0: not a
           knock-out, nor damage, nor ki emptied. Its counters stay as they were when it merged (Bt3MatchStats_Tick) and its
           health is the one it had then (the fusion's photo, given back if it defuses). */
        merged = BtlFuse_PortMerged(i);
        if (m->cpu == 0 && !merged) {
            gauges(m, chr);
        }
        BtlMember_PortGauges(chr, g);
        m->hp = merged ? m->hpWas : g[0];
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

/* (part M3) x1, the 1 vs 2 stretch (bto-back TAGTEAM_API.md 7, the owner's rule of ONLINE_DECISIONS 2026-11-25: "para
   revivir al companero hacen falta 4 PUNTOS DE BLAST..."). Fighter f (alive, its deeds counting) is ALONE when every
   teammate present in the fight is knocked out (one merged in a fusion is not: fusefix); the stretch starts only against 2
   or more living foes (a merged foe counts as living; a 1 vs 1 after both sides lost one is not a 1 vs 2) and lasts while
   f lives and its teammates stay down. A new
   stretch sets x1 = 1 (the last stretch is the one told); in it: the body disintegrated (action 0xEB / flag 0xB, the revive
   code's own test) or the revive option off -> stays 1 (no chance); else f holding 4 skill points (BT3_REVIVE_COST) at any
   frame -> 2 (had the chance); f's revive given in it (Bt3MatchStats_Revive) -> 3. Reads only. */
static void one_vs_two(int f, MsFighter *m) {
    extern int BtlChar_IsDead(void *chr);
    int k, n = BtlChar_GetCount(), mates = 0, down = 0, foes = 0, gone = 0;
    if (BtlChar_IsDead(BtlChar_Get(f))) {
        m->alone = m->gone = 0;
        return;
    }
    for (k = 0; k < n && k < MS_FIGHTERS; k++) {
        void *c = BtlChar_Get(k);
        if (k == f || Bt3TagTeam_Absent(k)) {
            continue;
        }
        /* (fusefix) a fighter merged in a fusion is hidden with health 0 and the merge's action 0xEB, but it is not knocked
           out: it is inside the fused fighter (the two together, their health summed) and comes back at the defusion. So
           it counts as a living teammate (a fused fighter is not alone) and as a living foe (a fusion faced is its two
           fighters). */
        if (Bt3TagTeam_Team(k) == Bt3TagTeam_Team(f)) {
            mates++;
            if (BtlChar_IsDead(c) && !BtlFuse_PortMerged(k)) {
                down++;
                gone |= BtlAct_GetCurrent(c) == 0xEB || BtlChar_TestFlag(c, 0xB);
            }
        } else if (!BtlChar_IsDead(c) || BtlFuse_PortMerged(k)) {
            foes++;
        }
    }
    if (mates == 0 || down < mates) {
        m->alone = m->gone = 0;
        return;
    }
    if (!m->alone) {
        if (foes < 2) {
            return;
        }
        m->alone = 1;
        m->gone = 0;
        m->x1 = 1;
    }
    m->gone |= gone || !Bt3NewMech_ReviveOn();
    if (m->x1 == 1 && !m->gone && m->blWas >= BT3_REVIVE_COST) { /* (4 skill points) */
        m->x1 = 2;
    }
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
    if (BtlFuse_PortMerged(f)) { /* (integration 8) merged in a fusion: hidden, its gauges read 0; nothing of it counts until
                                     it defuses with the health / ki / blast it had (the fusion's photo), so no false
                                     knock-out, damage, revive or ki emptied, and its frames are not its own ones */
        return;
    }
    gauges(m, chr);
    one_vs_two(f, m);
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

/* (fusefix) src/battle/btl_char_action.c BtlFuse_Restore, at the defusion: fighter chr's gauges were set back to the
   fusion's photo (was = before, now = after; BtlMember_PortGauges order). That change is the fusion's, not a deed of the
   fighter: the fused health falling to the photo's is no damage taken (di), the fused ki falling to the photo's no ki spent
   or emptied (kis, k0), the blast stock set back no blast spent (bls), and a rise none gained (kig). So the last look
   (hpWas / kiWas / blWas) moves by the same change: whatever else changed since that look still counts at the next one.
   The merged teammate is skipped: it has not been looked at while merged (Bt3MatchStats_Tick), its last look is already
   the photo's. Reads only. */
void Bt3MatchStats_FuseRestore(void *chr, const int *was, const int *now) {
    int f = chr != NULL ? *(int *)((char *)chr + 8) : -1; /* (the fighter's index, as fid below) */
    MsFighter *m;
    if (f < 0 || f >= MS_FIGHTERS || sMS.closed || BtlFuse_PortMerged(f)) {
        return;
    }
    m = &sMS.f[f];
    if (!m->seen || m->cpu != 0) {
        return;
    }
    m->hpWas += now[0] - was[0];
    m->kiWas += now[2] - was[2];
    m->blWas += now[4] - was[4];
}

/* ---- Part M2 (291): attribution, who did what to whom. Called from the game's code at the points it decides (one line
   each, read only, bt3_matchstats.h); they count also in a re-simulation, as the observer. ---- */

static int fid(void *chr) {
    return chr != NULL ? *(int *)((char *)chr + 8) : -1;
}

/* Fighter f's deeds count now: a counted fight not closed, f seen, and still its player's (part 266: not taken by the
   CPU; the input check covers the frame before the observer has seen the take). */
static int counts(int f) {
    const MsFighter *m;
    int ctrl;
    if (f < 0 || f >= MS_FIGHTERS || !sMS.used || sMS.closed) {
        return 0;
    }
    m = &sMS.f[f];
    if (!m->seen || m->cpu != 0) {
        return 0;
    }
    ctrl = BtlChar_PortRecCtrl(f);
    return !(m->human && ctrl >= 0 && (ctrl & 0x100));
}

static int foes(int a, int b) {
    return a >= 0 && a < MS_FIGHTERS && b >= 0 && b < MS_FIGHTERS && a != b && Bt3TagTeam_Team(a) != Bt3TagTeam_Team(b);
}

/* The kind of damage by the attacker's current action (BtlAct_GetIdClass): Ultimate 0x105 / class 4, Blast 2 class 2 / 3
   (0x106..0x13B), Blast 1 0xFD..0x102 (other), anything else melee. */
static int kind_of_action(void *chr) {
    int act = BtlAct_GetCurrent(chr);
    if (act == 0x105) {
        return MS_DU;
    }
    if (in(act, 0xFD, 0x102)) {
        return MS_DX;
    }
    if (in(act, 0x106, 0x13B)) {
        return (act - 0x106) % 3 + 2 == 4 ? MS_DU : MS_D2;
    }
    return MS_DM;
}

/* The damage the caller deals next (its BtlMember_Damage) is attacker's, of this kind (MS_BYACT: by its action). */
void Bt3MatchStats_DmgBy(void *attacker, int kind) {
    sMS.srcF = fid(attacker);
    sMS.srcKind = kind == MS_BYACT && attacker != NULL ? kind_of_action(attacker) : kind;
}

/* The same for a technique's slot (BtlCollOwner.slot): 0 / 1 Blast 1 (other), 2 / 3 Blast 2, 4 Ultimate. */
void Bt3MatchStats_DmgBySlot(void *attacker, int slot) {
    Bt3MatchStats_DmgBy(attacker, slot == 4 ? MS_DU : slot >= 2 ? MS_D2 : MS_DX);
}

/* The same for a fighter index. */
void Bt3MatchStats_DmgByIdx(int f, int kind) {
    sMS.srcF = f;
    sMS.srcKind = kind;
}

/* The damage fighter f takes next is from the last foe that touched it (other): a crash into the ground / a wall
   (window 1: only within MS_V2_CRASH_FRAMES of that touch) or the end of a connection cinematic (window 0). */
void Bt3MatchStats_DmgByLast(int f, int window) {
    sMS.srcF = -1;
    sMS.srcKind = MS_DX;
    if (f >= 0 && f < MS_FIGHTERS && sMS.f[f].lastBy >= 0 &&
        (!window || BtlChar_GetFrame() - sMS.f[f].lastAt <= MS_V2_CRASH_FRAMES)) {
        sMS.srcF = sMS.f[f].lastBy;
    }
}

static void touched(int v, int a) {
    if (foes(a, v)) {
        sMS.f[v].lastBy = a;
        sMS.f[v].lastAt = BtlChar_GetFrame();
    }
}

/* btl_char_member.c BtlMember_Damage, on entry (before any of its early returns): takes the pending owner. */
void Bt3MatchStats_DmgEnter(void *victim) {
    sMS.curF = sMS.srcF;
    sMS.curKind = sMS.srcKind;
    sMS.srcF = -1;
    sMS.curHits = *(int *)((char *)victim + 0xD44); /* (BtlMemberCombo.hits) */
}

PORT_HOST static int sTraceDmg = -1; /* BT3_TRACE_MSDMG (testing): every counted damage and whose it was */

/* btl_char_member.c BtlMember_Damage, after the health is taken (lost = health before - after, as its return). */
void Bt3MatchStats_DmgExit(void *victim, int lost) {
    int v = fid(victim), a = sMS.curF, kind = sMS.curKind, hits = *(int *)((char *)victim + 0xD44), g[6], k;
    MsFighter *mv;
    sMS.curF = -1;
    if (v < 0 || v >= MS_FIGHTERS || !sMS.used || sMS.closed || !sMS.f[v].seen) {
        return;
    }
    if (sTraceDmg < 0) {
        sTraceDmg = getenv("BT3_TRACE_MSDMG") != NULL;
    }
    if (sTraceDmg && lost != 0) {
        printf("bt3: msdmg: fighter %d lost %d: %s %d, kind %d%s, fight frame %d%c", v, lost,
               foes(a, v) ? "from foe" : a >= 0 && a < MS_FIGHTERS && a != v ? "from TEAMMATE" : "nobody's", a, kind,
               foes(a, v) && !counts(a) ? " (not counted: the attacker's deeds stopped)" : "", BtlChar_GetFrame(), 10);
    }
    mv = &sMS.f[v];
    if (hits != sMS.curHits && hits == 1) { /* (a new combo on it: every fighter's run starts again) */
        for (k = 0; k < MS_FIGHTERS; k++) {
            mv->run[k] = 0;
        }
    }
    if (!foes(a, v)) {
        if (a >= 0 && a < MS_FIGHTERS && a != v) {
            mv->mate += lost;
        } else {
            mv->un += lost;
        }
        return;
    }
    touched(v, a);
    if (!counts(a)) {
        return;
    }
    if (kind < MS_DM || kind > MS_DX) {
        kind = MS_DX;
    }
    sMS.f[a].dmg[kind] += lost;
    if (hits != sMS.curHits && hits > 0) { /* (a hit of the game's combo counter: the attacker's own run in it) */
        if (++mv->run[a] > sMS.f[a].mc) {
            sMS.f[a].mc = mv->run[a];
        }
    }
    BtlMember_PortGauges(victim, g);
    if (lost > 0 && g[0] <= 0) { /* (this damage knocked it out) */
        sMS.f[a].kd++;
    }
}

/* btl_char_hit.c BtlHit_ApplyHit: a blow of attacker connected on victim (not avoided, not guarded). Light = the Square
   rush chain (actions 0x44..0x46), heavy = smashes, dash smashes, flying kick / lift strike, vanish attacks and rush
   finishers (0x47..0x66); other blows (grabs, vanish-war blows, ...) are neither. */
void Bt3MatchStats_Blow(void *attacker, void *victim) {
    int a = fid(attacker), v = fid(victim), act;
    touched(v, a);
    if (!foes(a, v) || !counts(a)) {
        return;
    }
    act = BtlAct_GetCurrent(attacker);
    if (in(act, 0x44, 0x46)) {
        sMS.f[a].hl++;
    } else if (in(act, 0x47, 0x66)) {
        sMS.f[a].hh++;
    }
}

/* btl_char_hit.c BtlHit_ApplyGuard: the defender's guard result (2..4 the timed guards, 8 the counter Z: flag 0x7B). */
void Bt3MatchStats_Guard(void *attacker, void *defender, int result) {
    int a = fid(attacker), d = fid(defender);
    if (!foes(a, d) || !counts(d)) {
        return;
    }
    if (result >= 2 && result <= 4) {
        sMS.f[d].gg++;
    } else if (result == 8) {
        sMS.f[d].zc++;
    }
}

/* A dodge that worked (melee vanish / dodge, a power dodged, a rush dodged): the defender's. */
void Bt3MatchStats_Evade(void *attacker, void *defender) {
    int a = fid(attacker), d = fid(defender);
    if (foes(a, d) && counts(d)) {
        sMS.f[d].ev++;
    }
}

/* A grab broken by the defender (flag 0x79: a throw, or a rush technique's catch). */
void Bt3MatchStats_ThrowBreak(void *attacker, void *defender) {
    int a = fid(attacker), d = fid(defender);
    if (foes(a, d) && counts(d)) {
        sMS.f[d].tb++;
    }
}

/* btl_char_flag_clash.c: a clash decided (A beam struggle, B clash of blows, C chase): winner and loser of the pair. */
void Bt3MatchStats_Clash(void *winner, void *loser) {
    int w = fid(winner), l = fid(loser);
    if (!foes(w, l)) {
        return;
    }
    if (counts(w)) {
        sMS.f[w].cw++;
    }
    if (counts(l)) {
        sMS.f[l].cl++;
    }
}

/* btl_char_action.c BtlRevive_Run: fighter f revived its teammate t (the revive was paid and given). */
void Bt3MatchStats_Revive(int f, int t) {
    if (f != t && t >= 0 && t < MS_FIGHTERS && counts(f) && !foes(f, t)) {
        sMS.f[f].rm++;
        if (sMS.f[f].alone) { /* (M3: x1, revived in its 1 vs 2 stretch) */
            sMS.f[f].x1 = 3;
        }
    }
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
    at = put(out, at, size, "{\"v\":2,\"fr\":%d,\"sec\":%d", sMS.fr, sMS.sec);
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
        at = put(out, at, size, ",\"near\":%d,\"cpu\":%d", permille(m->nearTicks, m->ticks), m->cpu);
        /* v2 (part M2): attribution, behind v1's keys (v1's keys, their order and meaning unchanged) */
        at = put(out, at, size, ",\"do\":%d,\"dm\":%d", m->dmg[MS_DM] + m->dmg[MS_DK] + m->dmg[MS_D2] + m->dmg[MS_DU] +
                 m->dmg[MS_DX], m->dmg[MS_DM]);
        at = put(out, at, size, ",\"dk\":%d,\"d2\":%d", m->dmg[MS_DK], m->dmg[MS_D2]);
        at = put(out, at, size, ",\"du\":%d,\"dx\":%d", m->dmg[MS_DU], m->dmg[MS_DX]);
        at = put(out, at, size, ",\"hl\":%d,\"hh\":%d", m->hl, m->hh);
        at = put(out, at, size, ",\"mc\":%d,\"kd\":%d", m->mc, m->kd);
        at = put(out, at, size, ",\"gg\":%d,\"zc\":%d", m->gg, m->zc);
        at = put(out, at, size, ",\"ev\":%d,\"tb\":%d", m->ev, m->tb);
        at = put(out, at, size, ",\"cw\":%d,\"cl\":%d", m->cw, m->cl);
        at = put(out, at, size, ",\"rm\":%d}", m->rm, 0);
    }
    /* part M3: three root arrays, one value per slot 0..the last fighter seen (a fighter not seen: 0), behind "p"; still
       "v":2 (the backend accepts only v 1 / 2 today, bto-back tt-game-stats.ts GAME_SUMMARY_VERSIONS; rnd / x1 are read at
       any v; k0 counts for the awards from v 2 since the rules v3, Bateria baja need 2: TAGS_RECON.md "Parte M3").
       2 vs 2: 195 + 3 = 198 keys (limit 200).
       rnd: 1 = that slot picked the Random character (part randsel: the online select's Random, sRndMask; 0 before, when
       that select refused Random); x1: its last 1 vs 2 stretch (one_vs_two); k0: times its ki went from > 0 to 0. */
    {
        int last = -1, a;
        for (i = 0; i < MS_FIGHTERS; i++) {
            last = sMS.f[i].seen ? i : last;
        }
        for (a = 0; a < 3; a++) {
            at = put(out, at, size, a == 0 ? "],\"rnd\":[" : a == 1 ? "],\"x1\":[" : "],\"k0\":[", 0, 0);
            for (i = 0; i <= last; i++) {
                const MsFighter *m = &sMS.f[i];
                at = put(out, at, size, i ? ",%d" : "%d", !m->seen ? 0 : a == 0 ? (sRndMask >> i) & 1 : a == 1 ? m->x1 : m->k0, 0);
            }
        }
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

/* (part 289) Read-only views for the meeting point's report (gs/net_relay4.c, host side). A counted fight in progress (not
   closed, not practice): its serial, else 0. */
int Bt3MatchStats_Live(void) {
    return sMS.used && !sMS.closed && !sMS.practice ? sMS.serial : 0;
}

/* Fighter i (= slot i of a session of 4) as counted: its team, its character at its first counted frame, the fight frame
   the CPU took it (0 never). 0 = not seen in this fight. */
int Bt3MatchStats_Fighter(int i, int *team, int *c0, int *cpu) {
    if (i < 0 || i >= MS_FIGHTERS || !sMS.f[i].seen) {
        return 0;
    }
    *team = Bt3TagTeam_Team(i);
    *c0 = sMS.f[i].c0;
    *cpu = sMS.f[i].cpu;
    return 1;
}

/* The closed fight's winning team (-1 none) and battle clock seconds. */
void Bt3MatchStats_Outcome(int *win, int *sec) {
    *win = sMS.win;
    *sec = sMS.sec;
}

PORT_HOST static int sEnv = -1;          /* BT3_MATCH_SUMMARY: -1 not read, 0 unset, 1 log only, 2 file */
PORT_HOST static const char *sPath;
PORT_HOST static int sWatchSerial, sWatchBlanks, sDoneSerial;
PORT_HOST static char sText[4096];
PORT_HOST static int sTags = -1;         /* BT3_TEST_TAGS=1 (testing, part G-T1): -1 not read */

/* (part G-T1, testing) BT3_TEST_TAGS=1: the awards of the closed fight (port/src/bt3_tags.c, the default rules built in,
   gBt3TagRulesDefault) computed from the summary's own text, one log line per fighter of the summary. Host side, reads
   only the text. Players = the fighters of the summary (none marked "left": its cpu > 0 says it). */
static void tags_log(int serial, int n) {
    const Bt3TagRules *r = &gBt3TagRulesDefault;
    Bt3TagPlayer pl[MS_FIGHTERS];
    Bt3TagSlot out[MS_FIGHTERS];
    int i, k, np = 0;
    for (i = 0; i < MS_FIGHTERS; i++) {
        if (sMS.f[i].seen) {
            pl[np].slot = i;
            pl[np].left = 0;
            np++;
        }
    }
    Bt3Tags_Evaluate(r, sText, n, pl, np, out);
    printf("bt3: tags: fight %d: rules v%d, %d s, %d fighters%c", serial, r->version, sMS.sec, np, 10);
    for (i = 0; i < np; i++) {
        char line[400];
        int at = snprintf(line, sizeof line, "bt3: tags: slot %d (team %d):", out[i].slot, Bt3TagTeam_Team(out[i].slot));
        for (k = 0; k < out[i].nAwards && at < (int)sizeof line; k++) {
            at += snprintf(line + at, sizeof line - at, " %s %lld", r->tags[out[i].awards[k].rule].id, out[i].awards[k].value);
        }
        if (out[i].nAwards == 0 && at < (int)sizeof line) {
            at += snprintf(line + at, sizeof line - at, " -");
        }
        if (at < (int)sizeof line) {
            at += snprintf(line + at, sizeof line - at, " | qualified%s", out[i].evaluated ? ":" : ": not evaluated");
        }
        for (k = 0; k < out[i].nQualified && at < (int)sizeof line; k++) {
            at += snprintf(line + at, sizeof line - at, " %s", r->tags[out[i].qualified[k]].id);
        }
        printf("%s%c", line, 10);
    }
}

/* plat_stub.c Port_VBlank, at its top (the state the last blank left): writes the summary once per fight, with
   BT3_MATCH_SUMMARY only (and BT3_TEST_TAGS=1: the awards, tags_log). */
void Bt3MatchStats_HostBlank(void) {
    extern void Relay4_FightBlank(void); /* gs/net_relay4.c (part 289): each fight's start and result to the meeting point */
    int serial, n;
    unsigned long long h;
    Relay4_FightBlank();
    if (sEnv < 0) {
        const char *e = getenv("BT3_MATCH_SUMMARY");
        sEnv = e == NULL || e[0] == 0 ? 0 : (e[0] == '1' && e[1] == 0) ? 1 : 2;
        sPath = e;
    }
    if (sTags < 0) {
        const char *e = getenv("BT3_TEST_TAGS");
        sTags = e != NULL && e[0] == '1' && e[1] == 0;
    }
    if (sEnv == 0 && sTags == 0) {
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
    if (sTags) {
        tags_log(serial, n);
    }
    if (sEnv == 0) {
        fflush(stdout);
        return;
    }
    h = Bt3MatchStats_Hash(sText, n);
    printf("bt3: summary: fight %d (fight frame %d): fnv1a64 %08x%08x, %d bytes%s%s%c", serial, sMS.fr,
           (unsigned)(h >> 32), (unsigned)h, n,
           sEnv == 2 ? " -> " : "", sEnv == 2 ? sPath : "", 10);
    printf("bt3: summary json: %s%c", sText, 10);
    {   /* (M2, testing) the attribution's check: per team the damage its players dealt (do) against what the other
           team's players lost (di), the part of it with no foe behind it (un: own technique costs / recoils, test
           hooks, late crashes) and from a teammate (mate); log only, not in the summary */
        int t, i, sum[2][4];
        memset(sum, 0, sizeof sum);
        for (i = 0; i < MS_FIGHTERS; i++) {
            const MsFighter *m = &sMS.f[i];
            int tm = Bt3TagTeam_Team(i) & 1, k, d = 0;
            if (!m->seen) {
                continue;
            }
            for (k = MS_DM; k <= MS_DX; k++) {
                d += m->dmg[k];
            }
            sum[tm][0] += d;
            sum[tm][1] += m->di;
            sum[tm][2] += m->un;
            sum[tm][3] += m->mate;
            printf("bt3: summary m2: fighter %d (team %d): do %d, di %d, un %d, mate %d%c", i, tm, d, m->di, m->un, m->mate, 10);
        }
        for (t = 0; t < 2; t++) {
            int o = t ^ 1;
            printf("bt3: summary check: team %d do %d; team %d di %d - un %d - mate %d = %d: difference %d%c", t, sum[t][0], o,
                   sum[o][1], sum[o][2], sum[o][3], sum[o][1] - sum[o][2] - sum[o][3],
                   sum[t][0] - (sum[o][1] - sum[o][2] - sum[o][3]), 10);
        }
    }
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
