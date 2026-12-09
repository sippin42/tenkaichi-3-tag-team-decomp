// Part W1: the matchmaker's pure rules (no I/O, no clock of its own): configuration with the owner's defaults, the
// points window by waiting time, the rank letter by points, the latency estimate from Cloudflare's location, and the
// two planners (ranked: balanced by points; quick: by order of arrival). The Hub Durable Object (hub.js) calls them.
// Design: tagteam_pc_port/MATCHMAKER_RECON.md sections 4 and "Parte W1".

import { canMatch, canPartner, teamKey } from "./ranked_history.mjs";

// Defaults approved by the owner (2026-11-27). The backend's GET /tagteam/ingest/mm/config may override any of them.
export const MM_DEFAULTS = Object.freeze({
    rankedEnabled: true,
    quickEnabled: true,
    // [waiting seconds, largest allowed difference between the two teams' averages; null = no limit] (P2)
    windows: [[0, 500], [10, 1000], [20, 1500], [30, 2240], [60, 4480], [120, null]],
    acceptS: 10,               // "Match found": X within 10 s (P1)
    missLimit: 3,              // 3 misses in 15 min = 5 min without ranked: applied by the BACKEND (reported as accept_miss)
    missWindowS: 900,
    missCooldownS: 300,
    suggestQuickS: 300,        // ranked: after 5 min the game suggests quick match (the search goes on)
    connMs: { best: 150, good: 250 },  // "very good" / "good" connection: worst of the 6 links (P3)
    latencyMarginMs: 20,       // measured worst link may exceed the cap by this much (noise) before the room is closed
    maxFights: 3,              // a match = up to 3 fights with the same 4 (the first + 2 rematches)
    selectMaxS: 240,           // no fight 1 this long after "start": the room closes without blame (stuck selector)
    historyLength: 2,
    partnerHistoryLength: 2,
    maxGroupRankGap: 2,
    ranks: { C: 3240, B: 5480, A: 7720, S: 9960 },
    // the fixed rules of every matchmaker fight (ONLINE_DECISIONS l.58 and l.274); quick: newMechanics from the queue
    rules: { newMechanics: true, revive: true, fusion: true, fusionSec: 30, fusionBuffs: true, twoVsOneBuffs: true, timeSec: 360 },
});

const isObj = (v) => v !== null && typeof v === "object" && !Array.isArray(v);
const intIn = (v, lo, hi) => Number.isInteger(v) && v >= lo && v <= hi;

// The backend's matchmaking block -> a complete configuration. Anything missing or malformed keeps its default.
export function readConfig(j) {
    const c = structuredClone(MM_DEFAULTS);
    if (!isObj(j)) return c;
    const src = isObj(j.matchmaking) ? { ...j.matchmaking } : { ...j };
    // the names of the real backend (B8, bto-back eda40be: tt_config.matchmaking + ranks beside it)
    for (const [b8, mine] of [["acceptMissLimit", "missLimit"], ["acceptMissWindowS", "missWindowS"], ["acceptMissCooldownS", "missCooldownS"], ["maxFightsPerMatch", "maxFights"]]) {
        if (src[mine] === undefined && src[b8] !== undefined) src[mine] = src[b8];
    }
    if (Array.isArray(src.windows)) src.windows = src.windows.map((w) => (isObj(w) ? [w.afterS, w.maxDiff ?? null] : w));
    if (src.ranks === undefined && isObj(j.ranks)) src.ranks = j.ranks;
    for (const k of ["rankedEnabled", "quickEnabled"]) if (typeof src[k] === "boolean") c[k] = src[k];
    for (const [k, lo, hi] of [["acceptS", 3, 60], ["missLimit", 1, 20], ["missWindowS", 60, 86400], ["missCooldownS", 0, 86400],
        ["suggestQuickS", 30, 3600], ["latencyMarginMs", 0, 200], ["maxFights", 1, 10], ["selectMaxS", 60, 900],
        ["historyLength", 0, 10], ["partnerHistoryLength", 0, 10], ["maxGroupRankGap", 0, 5]]) {
        if (intIn(src[k], lo, hi)) c[k] = src[k];
    }
    if (Array.isArray(src.windows) && src.windows.length >= 1 && src.windows.length <= 12 &&
        src.windows.every((w) => Array.isArray(w) && w.length === 2 && intIn(w[0], 0, 3600) && (w[1] === null || intIn(w[1], 0, 1_000_000)))) {
        const ws = src.windows.map((w) => [w[0], w[1]]).sort((a, b) => a[0] - b[0]);
        if (ws[0][0] === 0) c.windows = ws;
    }
    if (isObj(src.connMs) && intIn(src.connMs.best, 20, 1000) && intIn(src.connMs.good, 20, 1000)) c.connMs = { best: src.connMs.best, good: src.connMs.good };
    if (isObj(src.ranks) && ["C", "B", "A", "S"].every((k) => intIn(src.ranks[k], 0, 1_000_000)) &&
        src.ranks.C < src.ranks.B && src.ranks.B < src.ranks.A && src.ranks.A < src.ranks.S) c.ranks = { C: src.ranks.C, B: src.ranks.B, A: src.ranks.A, S: src.ranks.S };
    if (isObj(src.rules)) for (const k of Object.keys(c.rules)) if (typeof src.rules[k] === typeof c.rules[k]) c.rules[k] = src.rules[k];
    c.winStreak = readWinStreak(j.winStreak ?? src.winStreak);
    return c;
}

// (part rachajuego13) the win streak table of GET /ingest/mm/config (TAGTEAM_API.md section 12): {on, steps: [[from, mult in
// hundredths], ...]} (compact: it goes in the Hub's welcome for Ranked > Rules), or null when the backend has none (an older
// one: the game then writes its fixed default table). The backend's own validation, repeated: 1..20 steps, from 2..1000
// rising, mult 1.00..3.00 not falling.
export function readWinStreak(w) {
    if (!isObj(w) || typeof w.enabled !== "boolean" || !Array.isArray(w.steps) || w.steps.length > 20) return null;
    const steps = [];
    for (const x of w.steps) {
        if (!isObj(x) || !intIn(x.from, 2, 1000) || typeof x.mult !== "number" || !Number.isFinite(x.mult)) return null;
        const m = Math.round(x.mult * 100);
        if (m < 100 || m > 300) return null;
        if (steps.length && (x.from <= steps.at(-1)[0] || m < steps.at(-1)[1])) return null;
        steps.push([x.from, m]);
    }
    return { on: w.enabled, steps };
}

// Allowed difference between the two teams after `waitS` seconds (Infinity = no limit).
export function windowAt(windows, waitS) {
    let w = windows[0][1];
    for (const [s, pts] of windows) if (waitS >= s) w = pts;
    return w === null ? Infinity : w;
}

// When the window of a ticket that joined at `joinedAt` widens next (ms), or null once it is unlimited.
export function nextStepAt(windows, joinedAt, now) {
    for (const [s, pts] of windows) {
        const t = joinedAt + s * 1000;
        if (t > now) return t;
        if (pts === null) return null;
    }
    return null;
}

// The letter the points give (P6: also for whoever has < 5 ranked games; Z is only ever what the backend says).
export function letterFor(points, ranks, backendRank) {
    if (backendRank === "Z") return "Z";
    const p = Number(points) || 0;
    if (p >= ranks.S) return "S";
    if (p >= ranks.A) return "A";
    if (p >= ranks.B) return "B";
    if (p >= ranks.C) return "C";
    return "D";
}

// ---------- latency estimate before connecting (MATCHMAKER_RECON 4.4) ----------
// Cloudflare's location of each connection (request.cf latitude / longitude), rounded to 1 degree, only while the
// search lasts. RTT ~ 20 ms + 0.02 ms per km (own model, NOT measured): Buenos Aires - Santiago ~ 43 ms.
export function roundGeo(lat, lon) {
    const a = Number(lat), b = Number(lon);
    if (!Number.isFinite(a) || !Number.isFinite(b) || Math.abs(a) > 90 || Math.abs(b) > 180) return null;
    return { lat: Math.round(a), lon: Math.round(b) };
}
export function estRttMs(g1, g2) {
    if (!g1 || !g2) return null;
    const r = Math.PI / 180, dLat = (g2.lat - g1.lat) * r, dLon = (g2.lon - g1.lon) * r;
    const h = Math.sin(dLat / 2) ** 2 + Math.cos(g1.lat * r) * Math.cos(g2.lat * r) * Math.sin(dLon / 2) ** 2;
    const km = 2 * 6371 * Math.asin(Math.min(1, Math.sqrt(h)));
    return Math.round(20 + 0.02 * km);
}
// Worst estimated pair of a set of accounts (pairs with an unknown location do not block: the real measurement will).
export function worstEstimate(accounts, geoOf) {
    let worst = null;
    for (let i = 0; i < accounts.length; i++) for (let j = i + 1; j < accounts.length; j++) {
        const e = estRttMs(geoOf(accounts[i]), geoOf(accounts[j]));
        if (e !== null && (worst === null || e > worst)) worst = e;
    }
    return worst;
}
export const pairKey = (a, b) => (a < b ? `${a}|${b}` : `${b}|${a}`);

// ---------- tickets ----------
// A ticket (what the planners see):
//   { id, joinedAt, seq (arrival order on equal times), accounts: [1 or 2 ids], points: {acc: n}, geo: {acc: {lat,lon}|null}, rankPref: "similar"|"higher"|"any",
//     capMs: number|null (the player's connection choice), nm: "on"|"off"|"any" (quick) }
// Context: { now, cfg, hist: {opponents, partners}, unresolved: [...], incompat: Set(pairKey) }

function capOf(units) {
    const caps = units.map((u) => u.capMs).filter((c) => Number.isFinite(c));
    return caps.length ? Math.min(...caps) : null;
}
function connOk(units, ctx) {
    const accs = units.flatMap((u) => u.accounts);
    for (let i = 0; i < accs.length; i++) for (let j = i + 1; j < accs.length; j++) if (ctx.incompat?.has(pairKey(accs[i], accs[j]))) return { ok: false };
    const cap = capOf(units);
    const geoOf = (a) => units.find((u) => u.accounts.includes(a))?.geo?.[a] ?? null;
    const est = worstEstimate(accs, geoOf);
    if (cap !== null && est !== null && est > cap) return { ok: false };
    return { ok: true, cap, est };
}
function avg(team, pts) {
    return (pts(team[0]) + pts(team[1])) / 2;
}
function combos(list, need, start, picked, out, limit) {
    if (out.length >= limit) return;
    if (need === 0) { out.push(picked.slice()); return; }
    for (let i = start; i < list.length; i++) {
        if (list[i].accounts.length <= need) {
            picked.push(list[i]);
            combos(list, need - list[i].accounts.length, i + 1, picked, out, limit);
            picked.pop();
        }
    }
}

// The splits of 4 accounts into 2 teams that keep each group together, best first:
// 2 groups or a group + 2 solos -> 1 split; 4 solos -> (1st + 4th) vs (2nd + 3rd) by points (decided), then the other
// two by smaller difference (tried when a history blocks the first).
export function rankedSplits(units, pts) {
    const groups = units.filter((u) => u.accounts.length === 2).map((u) => u.accounts.slice());
    const solos = units.filter((u) => u.accounts.length === 1).map((u) => u.accounts[0]);
    if (groups.length === 2) return [[groups[0], groups[1]]];
    if (groups.length === 1) return [[groups[0], solos]];
    const s = solos.slice().sort((a, b) => pts(b) - pts(a) || (a < b ? -1 : 1));
    const all = [[[s[0], s[3]], [s[1], s[2]]], [[s[0], s[2]], [s[1], s[3]]], [[s[0], s[1]], [s[2], s[3]]]];
    const first = all[0];
    const rest = all.slice(1).sort((x, y) => Math.abs(avg(x[0], pts) - avg(x[1], pts)) - Math.abs(avg(y[0], pts) - avg(y[1], pts)));
    return [first, ...rest];
}

function soloPairsOf(units, split) {
    const solo = new Set(units.filter((u) => u.accounts.length === 1).map((u) => u.accounts[0]));
    return split.filter((t) => solo.has(t[0]) && solo.has(t[1])).map((t) => t.slice());
}

// RANKED: for the ticket that waited most, the best set of 4 accounts among the next candidates of its queue.
// Hard filters first (never opened): histories (rivals, partners; unresolved sessions count), connection choice and
// incompatible pairs. Then the points window (the one of the ticket that waited LEAST, so nobody drags a newcomer) and
// the spread of the 4 (at most 2 x window while it is finite). Among what passes, the smallest difference wins;
// "higher" puts first the options whose rivals average at least its own team's.
export function planRanked(tickets, ctx) {
    const cfg = ctx.cfg, now = ctx.now, limit = ctx.candidates ?? 16;
    const sorted = tickets.slice().sort((a, b) => a.joinedAt - b.joinedAt || (a.seq ?? 0) - (b.seq ?? 0) || (a.id < b.id ? -1 : 1));
    const pts = (acc) => {
        for (const t of sorted) if (t.points && Object.hasOwn(t.points, acc)) return Number(t.points[acc]) || 0;
        return 0;
    };
    const hopts = { historyLength: cfg.historyLength, unresolved: ctx.unresolved ?? [] };
    const popts = { ...hopts, partnerHistoryLength: cfg.partnerHistoryLength };
    const used = new Set(), matches = [];
    for (let i = 0; i < sorted.length; i++) {
        const anchor = sorted[i];
        if (used.has(anchor.id)) continue;
        const rest = [];
        for (let j = 0; j < sorted.length && rest.length < limit; j++) if (j !== i && !used.has(sorted[j].id)) rest.push(sorted[j]);
        const opts = [];
        combos(rest, 4 - anchor.accounts.length, 0, [], opts, 5000);
        let best = null;
        for (const others of opts) {
            const units = [anchor, ...others];
            const accs = units.flatMap((u) => u.accounts);
            if (new Set(accs).size !== 4) continue;
            const conn = connOk(units, ctx);
            if (!conn.ok) continue;
            const w = Math.min(...units.map((u) => (u.rankPref === "any" ? Infinity : windowAt(cfg.windows, (now - u.joinedAt) / 1000))));
            const p = accs.map(pts);
            if (Number.isFinite(w) && Math.max(...p) - Math.min(...p) > 2 * w) continue;
            for (const split of rankedSplits(units, pts)) {
                const diff = Math.abs(avg(split[0], pts) - avg(split[1], pts));
                if (diff > w) continue;
                const groupKeys = units.filter((u) => u.accounts.length === 2).map((u) => teamKey(u.accounts));
                const bothGroups = groupKeys.includes(teamKey(split[0])) && groupKeys.includes(teamKey(split[1]));
                if (!canMatch(split[0], split[1], ctx.hist?.opponents ?? {}, { ...hopts, bothGroups })) continue;
                const soloPairs = soloPairsOf(units, split);
                if (!soloPairs.every((t) => canPartner(t[0], t[1], ctx.hist?.partners ?? {}, popts))) continue;
                // anchor's own side first
                const mine = split[0].includes(anchor.accounts[0]) ? 0 : 1;
                const higherMiss = anchor.rankPref === "higher" && avg(split[1 - mine], pts) < avg(split[mine], pts) ? 1 : 0;
                const score = [higherMiss, diff];
                if (!best || score[0] < best.score[0] || (score[0] === best.score[0] && score[1] < best.score[1])) {
                    best = { score, units, split, soloPairs, conn, diff };
                }
                break; // the first split that passes is this set's split (the decided order)
            }
        }
        if (best) {
            best.units.forEach((u) => used.add(u.id));
            matches.push({ tickets: best.units.map((u) => u.id), teams: best.split, soloPairs: best.soloPairs, diff: Math.round(best.diff), capMs: best.conn.cap, estMs: best.conn.est });
        }
    }
    return matches;
}

// ---------- (part buscando102) "who could play with me": the search page's four boxes ----------
// Could tickets a and b ever be in the same match of `mode`? The filters of the planners that can be decided on a PAIR
// (a necessary condition, never the 4 of a match): distinct accounts and 4 at most; quick: New mechanics (equal or one of
// them "any"); both: the connection choice and the incompatible pairs (connOk); ranked: the points of the 2 tickets within
// twice the window of the one that allows less (the planner's spread rule, the "any" rank = no limit) and, when both are
// groups (they could only be rivals, as formed teams), their histories (canMatch, bothGroups). A solo's histories need the
// 4 (who partners whom): not looked at here.
export function couldMeet(a, b, ctx, mode) {
    const accs = [...a.accounts, ...b.accounts];
    if (accs.length > 4 || new Set(accs).size !== accs.length) return false;
    if (mode === "quick" && !(a.nm === "any" || b.nm === "any" || a.nm === b.nm)) return false;
    if (!connOk([a, b], ctx).ok) return false;
    if (mode !== "ranked") return true;
    const winOf = (t) => (t.rankPref === "any" ? Infinity : windowAt(ctx.cfg.windows, (ctx.now - t.joinedAt) / 1000));
    const w = Math.min(winOf(a), winOf(b));
    const pts = accs.map((x) => Number((Object.hasOwn(a.points ?? {}, x) ? a.points : b.points ?? {})[x]) || 0);
    if (Number.isFinite(w) && Math.max(...pts) - Math.min(...pts) > 2 * w) return false;
    if (a.accounts.length === 2 && b.accounts.length === 2 && ctx.hist) {
        const o = { historyLength: ctx.cfg.historyLength, unresolved: ctx.unresolved ?? [], bothGroups: true };
        if (!canMatch(a.accounts, b.accounts, ctx.hist.opponents ?? {}, o)) return false;
    }
    return true;
}

// How many boxes of the four the ticket `t` shows: its own accounts (1, or 2 for a group) plus the accounts of the other
// tickets (of the same queue, still waiting) that could meet it, at most 3: a 4th only ever comes with "Match found" (the
// planner may still refuse a set whose pairs all pass). At most `scan` others are looked at (the longest waiting first).
export function fillOf(t, others, ctx, mode, scan = 64) {
    let n = t.accounts.length, seen = 0;
    for (const u of others) {
        if (n >= 3 || seen >= scan) break;
        if (u.id === t.id) continue;
        seen++;
        if (couldMeet(t, u, ctx, mode)) n += u.accounts.length;
    }
    return Math.min(3, n);
}

// QUICK: no balance by points (owner, P12): by order of arrival. The ticket that waited most takes the next ones in
// order that fit (4 accounts in all, connection choice and incompatible pairs); no histories (ONLINE_RANKED_HISTORY
// section 5: no ranked rule applies to quick). Teams: a group stays together; 4 solos = the first two against the next two.
export function planQuick(tickets, ctx) {
    const sorted = tickets.slice().sort((a, b) => a.joinedAt - b.joinedAt || (a.seq ?? 0) - (b.seq ?? 0) || (a.id < b.id ? -1 : 1));
    const used = new Set(), matches = [];
    for (let i = 0; i < sorted.length; i++) {
        if (used.has(sorted[i].id)) continue;
        const units = [sorted[i]];
        let n = sorted[i].accounts.length;
        for (let j = i + 1; j < sorted.length && n < 4; j++) {
            const t = sorted[j];
            if (used.has(t.id) || n + t.accounts.length > 4) continue;
            if (!connOk([...units, t], ctx).ok) continue;
            units.push(t);
            n += t.accounts.length;
        }
        if (n !== 4) continue;
        const groups = units.filter((u) => u.accounts.length === 2).map((u) => u.accounts.slice());
        const solos = units.filter((u) => u.accounts.length === 1).map((u) => u.accounts[0]);
        const teams = groups.length === 2 ? [groups[0], groups[1]] : groups.length === 1 ? [groups[0], solos] : [[solos[0], solos[1]], [solos[2], solos[3]]];
        const conn = connOk(units, ctx);
        units.forEach((u) => used.add(u.id));
        matches.push({ tickets: units.map((u) => u.id), teams, soloPairs: soloPairsOf(units, teams), diff: null, capMs: conn.cap, estMs: conn.est });
    }
    return matches;
}
