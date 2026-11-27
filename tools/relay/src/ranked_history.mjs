// ranked_history.mjs - short history of ranked opponents (anti-boosting), pure and dependency-free.
//
// Design: tagteam_pc_port\ONLINE_RANKED_HISTORY.md. Plain JavaScript (ES module, like port/matchmaking/worker.js), so
// it drops into a Cloudflare Worker or into NestJS (BTLeague) unchanged. No I/O, no clock, no randomness: every
// function takes what it needs and returns new values; inputs are never modified.
//
// Data model ("histories"): a plain object, one record per ACCOUNT id:
//     { "<accountId>": { entries: [ { team: ["<id>", "<id>"], four: [4 ids], sessionId: "<id>", at: <number> }, ... ] } }
// `entries` = the exact opposing teams (2 accounts, sorted) of the account's last ranked SESSIONS that had a fight
// that counts (see fightCounts), plus the SET OF THE 4 ACCOUNTS of that session (`four`, sorted), newest first (by
// `at` = the session's creation time given by the server), at most `historyLength` (2). Missing account = empty.
//
// Rules on opponents (user, 2026-11-25):
//   - exact team: X and Y are not matched while any of the 4 accounts remembers the other side exactly;
//   - same 4 accounts: when BOTH teams are groups (each searched as a formed group of 2), the match is also blocked
//     while any of the 4 accounts remembers the same set of 4 accounts in ANY split. If one team was formed from
//     solo tickets this rule does not block (the user reviews that case by hand: see moderationFlags).
//
// Options (all optional):
//     historyLength  2              how many sessions each account remembers (0 = rule off)
//     rule           "exactTeam"    "exactTeam" (decided); "sharedPlayer": it is enough that one account of the
//                                   other side was in a remembered team (server switch, OFF by default)
//     lift           "bothSides"    "bothSides" (decided): blocked while ANY account of either side still remembers
//                                   (both sides must have moved on); "oneSide": kept only for comparison in tests
//     bothGroups     false          checkMatch / canMatch: both candidate teams are formed groups (enables the
//                                   same-4-accounts rule); planMatches works it out from the tickets
//     unresolved     []             sessions the server created whose result is not known yet:
//                                   [{ sessionId, teamA, teamB, soloPairs }]; treated as remembered (conservative), on
//                                   top of the real entries (they never push a real entry out)

export const RULES = Object.freeze(["exactTeam", "sharedPlayer"]);
export const LIFTS = Object.freeze(["bothSides", "oneSide"]);
export const DEFAULTS = Object.freeze({ historyLength: 2, rule: "exactTeam", lift: "bothSides", maxFightsPerSession: 3 });

// How one fight of a ranked session ended, as the server (never a client) decided it.
export const OUTCOMES = Object.freeze({
    FINISHED: "finished",                   // fight reached its end (KO / time-out), result accepted (hashes agree)
    ABANDON_IN_FIGHT: "abandon-in-fight",   // the fight had started; someone left / dropped; closed by abandon rules
    LEFT_BEFORE_FIGHT: "left-before-fight", // left in character select / map vote / loading (the user's example)
    SELECTION_TIMEOUT: "selection-timeout", // the 45 s ran out in character select (lobby dissolved, 20 min penalty)
    DESYNC: "desync",                       // checksums of the remaining clients disagree: points untouched
    HASH_MISMATCH: "hash-mismatch",         // result hashes differ: match marked, no points
    NO_RESULT: "no-result",                 // the session closed and no result arrived within the grace time
});

// Which outcomes write the opposing team into the history. FINISHED is the user's rule; LEFT_BEFORE_FIGHT and
// SELECTION_TIMEOUT are the user's example ("no cuenta como un equipo nuevo"). The other four are PROPOSALS
// (ONLINE_RANKED_HISTORY.md section 6): an abandon after the fight started counts (it is a real fight against a real
// team and is already punished); anything without a valid result does not count (counting fewer fights is the
// conservative side: it never lifts a block sooner).
const COUNTS = Object.freeze({
    "finished": true,
    "abandon-in-fight": true,
    "left-before-fight": false,
    "selection-timeout": false,
    "desync": false,
    "hash-mismatch": false,
    "no-result": false,
});

const ID_RE = /^[A-Za-z0-9_-]{1,64}$/;

function checkId(id, what) {
    if (typeof id !== "string" || !ID_RE.test(id)) {
        throw new TypeError(`${what}: not a valid id: ${JSON.stringify(id)}`);
    }
    return id;
}

// A ranked team: exactly 2 distinct accounts. Returned sorted, so the leader / partner order never matters.
export function normalizeTeam(team) {
    if (!Array.isArray(team) || team.length !== 2) {
        throw new TypeError("a ranked team is exactly 2 accounts");
    }
    const a = checkId(team[0], "team"), b = checkId(team[1], "team");
    if (a === b) {
        throw new TypeError("a ranked team cannot hold the same account twice");
    }
    return a < b ? [a, b] : [b, a];
}

export function teamKey(team) {
    const [a, b] = normalizeTeam(team);
    return a + "|" + b;
}

function options(o) {
    const r = { ...DEFAULTS, unresolved: [], ...(o || {}) };
    if (!Number.isInteger(r.historyLength) || r.historyLength < 0) {
        throw new TypeError("historyLength must be an integer >= 0");
    }
    if (!RULES.includes(r.rule)) {
        throw new TypeError("unknown rule: " + r.rule);
    }
    if (!LIFTS.includes(r.lift)) {
        throw new TypeError("unknown lift: " + r.lift);
    }
    if (!Number.isInteger(r.maxFightsPerSession) || r.maxFightsPerSession < 1) {
        throw new TypeError("maxFightsPerSession must be an integer >= 1");
    }
    if (!Array.isArray(r.unresolved)) {
        throw new TypeError("unresolved must be an array");
    }
    return r;
}

function setOwn(obj, key, value) { // never triggers the __proto__ setter
    Object.defineProperty(obj, key, { value, enumerable: true, writable: true, configurable: true });
}

function storedEntries(histories, id) {
    if (!histories || !Object.hasOwn(histories, id)) {
        return [];
    }
    const rec = histories[id];
    return rec && Array.isArray(rec.entries) ? rec.entries : [];
}

function byNewest(a, b) {
    return b.at - a.at; // Array.prototype.sort is stable: equal times keep their order
}

// What one account remembers right now: its newest `historyLength` real entries, plus every unresolved session it
// is in (never pushing a real entry out).
function remembered(histories, id, o) {
    const real = storedEntries(histories, id).slice().sort(byNewest).slice(0, o.historyLength)
        .map((e) => ({ team: normalizeTeam(e.team), four: Array.isArray(e.four) ? fourKey(e.four) : null,
            sessionId: e.sessionId, unresolved: false }));
    if (o.historyLength === 0) {
        return real;
    }
    const pending = [];
    for (const s of o.unresolved) {
        const A = normalizeTeam(s.teamA), B = normalizeTeam(s.teamB), four = fourKey(A.concat(B));
        if (A.includes(id)) {
            pending.push({ team: B, four, sessionId: s.sessionId, unresolved: true });
        } else if (B.includes(id)) {
            pending.push({ team: A, four, sessionId: s.sessionId, unresolved: true });
        }
    }
    return pending.concat(real);
}

// The set of the 4 accounts of a 2 vs 2, as one key (any split gives the same key).
export function fourKey(accounts) {
    if (!Array.isArray(accounts) || accounts.length !== 4) {
        throw new TypeError("a 2 vs 2 has exactly 4 accounts");
    }
    accounts.forEach((a) => checkId(a, "account"));
    if (new Set(accounts).size !== 4) {
        throw new TypeError("the 4 accounts must be distinct");
    }
    return accounts.slice().sort().join("|");
}

function hits(rememberedTeam, otherSide, rule) {
    if (rule === "exactTeam") {
        return rememberedTeam[0] === otherSide[0] && rememberedTeam[1] === otherSide[1];
    }
    return rememberedTeam.some((x) => otherSide.includes(x)); // sharedPlayer
}

function sideReasons(mine, theirs, histories, o, four) {
    const out = [];
    for (const p of mine) {
        for (const e of remembered(histories, p, o)) {
            if (hits(e.team, theirs, o.rule)) {
                out.push({ type: e.unresolved ? "unresolved-session" : "recent-opponent", account: p,
                    remembered: e.team, sessionId: e.sessionId });
            } else if (four !== null && e.four === four) {
                out.push({ type: "same-four-accounts", account: p, remembered: e.four.split("|"), sessionId: e.sessionId });
            }
        }
    }
    return out;
}

// The matchmaking check, with the reasons (for logs / the "only recent opponents" notice).
// Returns { ok, reasons: [{ type, account, remembered, sessionId }] }.
export function checkMatch(teamA, teamB, histories, opts) {
    const o = options(opts);
    const A = normalizeTeam(teamA), B = normalizeTeam(teamB);
    const shared = A.find((x) => B.includes(x));
    if (shared !== undefined) {
        return { ok: false, reasons: [{ type: "same-account-both-sides", account: shared }] };
    }
    // the same-4-accounts rule only when both candidate teams are formed groups
    const four = o.bothGroups === true ? fourKey(A.concat(B)) : null;
    const fromA = sideReasons(A, B, histories, o, four), fromB = sideReasons(B, A, histories, o, four);
    const blocked = o.lift === "bothSides" ? (fromA.length > 0 || fromB.length > 0)
        : (fromA.length > 0 && fromB.length > 0);
    return { ok: !blocked, reasons: blocked ? fromA.concat(fromB) : [] };
}

// The predicate the matchmaker calls for every candidate pair of teams.
export function canMatch(teamA, teamB, histories, opts) {
    return checkMatch(teamA, teamB, histories, opts).ok;
}

export function fightCounts(outcome) {
    if (!Object.hasOwn(COUNTS, outcome)) {
        throw new TypeError("unknown outcome: " + outcome);
    }
    return COUNTS[outcome];
}

// A fight of `session` that counts: each of the 4 accounts remembers the other side. Once per session: a second
// call with the same sessionId (rematch, back to character select) changes nothing. Entries are kept newest first by
// `at` (so a late result of an older session lands in its place, and may fall out at once). The same opposing team is
// never stored twice (the newer entry wins).
// session: { sessionId, teamA, teamB, at }   at = the session's creation time (server clock, any unit, finite)
export function recordFinishedFight(histories, session, opts) {
    const o = options(opts);
    const sessionId = checkId(session && session.sessionId, "sessionId");
    const at = session.at;
    if (typeof at !== "number" || !Number.isFinite(at)) {
        throw new TypeError("at must be a finite number");
    }
    const A = normalizeTeam(session.teamA), B = normalizeTeam(session.teamB);
    if (A.some((x) => B.includes(x))) {
        throw new TypeError("the same account cannot be on both sides");
    }
    const out = {};
    if (histories) {
        for (const k of Object.keys(histories)) {
            setOwn(out, k, histories[k]);
        }
    }
    if (o.historyLength === 0) {
        return out;
    }
    for (const [mine, theirs] of [[A, B], [B, A]]) {
        const key = teamKey(theirs);
        for (const p of mine) {
            const old = storedEntries(histories, p);
            if (old.some((e) => e.sessionId === sessionId)) {
                continue; // already recorded for this session
            }
            const next = [{ team: theirs.slice(), four: fourKey(A.concat(B)).split("|"), sessionId, at }]
                .concat(old.filter((e) => teamKey(e.team) !== key).map((e) => ({ ...e, team: e.team.slice() })))
                .sort(byNewest)
                .slice(0, o.historyLength);
            const prev = histories && Object.hasOwn(histories, p) ? histories[p] : {};
            setOwn(out, p, { ...prev, entries: next });
        }
    }
    return out;
}

// The server closed one fight of `session` with `outcome`. A fight that does not count returns the SAME histories
// object (nothing to write): that is the user's example (leaving in character select keeps B as the last opponent).
export function applyFightOutcome(histories, session, outcome, opts) {
    if (!fightCounts(outcome)) {
        return histories;
    }
    return recordFinishedFight(histories, session, opts);
}

// Inside one ranked session: may the same 4 accounts start another fight (rematch / back to character select)?
// It does NOT consult the history (the session is already the one allowed match); the server checks the cap.
// session: { sessionId, teamA, teamB, fightsStarted, closed }   request: { sessionId, teamA, teamB }
export function canContinueSession(session, request, opts) {
    const o = options(opts);
    if (!session || session.closed) {
        return false;
    }
    if (!request || request.sessionId !== session.sessionId) {
        return false;
    }
    const s = [teamKey(session.teamA), teamKey(session.teamB)].sort();
    const r = [teamKey(request.teamA), teamKey(request.teamB)].sort();
    if (s[0] !== r[0] || s[1] !== r[1]) {
        return false;
    }
    return Number.isInteger(session.fightsStarted) && session.fightsStarted < o.maxFightsPerSession;
}

// All the ways to make two teams of 2 from "units" (a unit = 1 solo account or a group of 2 friends, who always
// stay together). 4 solos -> 3 splits; a group + 2 solos -> 1; 2 groups -> 1. Deterministic order.
export function possibleSplits(units) {
    if (!Array.isArray(units) || units.length < 2) {
        return [];
    }
    for (const u of units) {
        if (!Array.isArray(u) || u.length < 1 || u.length > 2) {
            return [];
        }
    }
    const flat = units.flat();
    if (flat.length !== 4 || new Set(flat).size !== 4) {
        return [];
    }
    flat.forEach((id) => checkId(id, "account"));
    const groups = units.filter((u) => u.length === 2).map((u) => teamKey(u));
    const first = flat[0];
    const seen = new Set(), out = [];
    for (let j = 1; j < 4; j++) {
        const t1 = normalizeTeam([first, flat[j]]);
        const t2 = normalizeTeam(flat.filter((x) => x !== first && x !== flat[j]));
        const k1 = teamKey(t1), k2 = teamKey(t2);
        // a group must be exactly one of the two teams
        if (!groups.every((g) => g === k1 || g === k2)) {
            continue;
        }
        const key = [k1, k2].sort().join("/");
        if (!seen.has(key)) {
            seen.add(key);
            out.push([t1, t2]);
        }
    }
    return out;
}

function combos(list, need, start, picked, out, limit) {
    if (out.length >= limit) {
        return;
    }
    if (need === 0) {
        out.push(picked.slice());
        return;
    }
    for (let i = start; i < list.length; i++) {
        if (list[i].accounts.length <= need) {
            picked.push(list[i]);
            combos(list, need - list[i].accounts.length, i + 1, picked, out, limit);
            picked.pop();
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------
// PARTNER history (user, 2026-11-25): a separate path from the opponent history. Each account remembers its last
// `partnerHistoryLength` (2) partners of sessions where it searched ALONE (solo ticket) and the server paired it with
// another solo. Searching alone, it cannot be paired again with them. Groups (invited friend) are never recorded and
// never blocked by it. Same counting rule as the opponents (fightCounts: leaving before the fight does not count),
// once per session.
//     partnerHistories: { "<accountId>": { entries: [ { partner: "<id>", sessionId, at } ] } }
//     session.soloPairs: the teams of the session made of TWO SOLO tickets (0, 1 or 2 of teamA / teamB)

function partnerOptions(o) {
    const r = options(o);
    const len = o && Object.hasOwn(o, "partnerHistoryLength") ? o.partnerHistoryLength : 2;
    if (!Number.isInteger(len) || len < 0) {
        throw new TypeError("partnerHistoryLength must be an integer >= 0");
    }
    r.partnerHistoryLength = len;
    return r;
}

function rememberedPartners(partnerHistories, id, o) {
    const real = storedEntries(partnerHistories, id).slice().sort(byNewest).slice(0, o.partnerHistoryLength)
        .map((e) => ({ partner: checkId(e.partner, "partner"), sessionId: e.sessionId, unresolved: false }));
    if (o.partnerHistoryLength === 0) {
        return real;
    }
    const pending = [];
    for (const s of o.unresolved) {
        for (const pair of Array.isArray(s.soloPairs) ? s.soloPairs : []) {
            const t = normalizeTeam(pair);
            if (t.includes(id)) {
                pending.push({ partner: t[0] === id ? t[1] : t[0], sessionId: s.sessionId, unresolved: true });
            }
        }
    }
    return pending.concat(real);
}

// May two accounts that both searched ALONE be put in the same team? (Only for solo + solo; a group never asks.)
export function checkPartners(idA, idB, partnerHistories, opts) {
    const o = partnerOptions(opts);
    const [a, b] = normalizeTeam([idA, idB]);
    const fromA = rememberedPartners(partnerHistories, a, o).filter((e) => e.partner === b)
        .map((e) => ({ type: e.unresolved ? "unresolved-session" : "recent-partner", account: a, remembered: b, sessionId: e.sessionId }));
    const fromB = rememberedPartners(partnerHistories, b, o).filter((e) => e.partner === a)
        .map((e) => ({ type: e.unresolved ? "unresolved-session" : "recent-partner", account: b, remembered: a, sessionId: e.sessionId }));
    const blocked = o.lift === "bothSides" ? (fromA.length > 0 || fromB.length > 0) : (fromA.length > 0 && fromB.length > 0);
    return { ok: !blocked, reasons: blocked ? fromA.concat(fromB) : [] };
}

export function canPartner(idA, idB, partnerHistories, opts) {
    return checkPartners(idA, idB, partnerHistories, opts).ok;
}

// Writes the solo partners of a session (once per session). Teams of a group are ignored by construction: the
// caller lists in soloPairs only the teams made of two solo tickets.
export function recordSoloPartners(partnerHistories, session, opts) {
    const o = partnerOptions(opts);
    const sessionId = checkId(session && session.sessionId, "sessionId");
    const at = session.at;
    if (typeof at !== "number" || !Number.isFinite(at)) {
        throw new TypeError("at must be a finite number");
    }
    const pairs = (Array.isArray(session.soloPairs) ? session.soloPairs : []).map(normalizeTeam);
    const teams = [session.teamA, session.teamB].filter(Boolean).map(teamKey);
    for (const p of pairs) {
        if (teams.length && !teams.includes(teamKey(p))) {
            throw new TypeError("a solo pair must be one of the session's teams");
        }
    }
    const out = {};
    if (partnerHistories) {
        for (const k of Object.keys(partnerHistories)) {
            setOwn(out, k, partnerHistories[k]);
        }
    }
    if (o.partnerHistoryLength === 0) {
        return out;
    }
    for (const [x, y] of pairs) {
        for (const [me, partner] of [[x, y], [y, x]]) {
            const old = storedEntries(partnerHistories, me);
            if (old.some((e) => e.sessionId === sessionId)) {
                continue;
            }
            const next = [{ partner, sessionId, at }].concat(old.filter((e) => e.partner !== partner).map((e) => ({ ...e })))
                .sort(byNewest).slice(0, o.partnerHistoryLength);
            const prev = partnerHistories && Object.hasOwn(partnerHistories, me) ? partnerHistories[me] : {};
            setOwn(out, me, { ...prev, entries: next });
        }
    }
    return out;
}

// Both histories at once: state = { opponents, partners }. A fight that does not count returns the SAME state.
export function applySessionOutcome(state, session, outcome, opts) {
    const s = state || {};
    if (!fightCounts(outcome)) {
        return state;
    }
    return {
        ...s,
        opponents: recordFinishedFight(s.opponents, session, opts),
        partners: recordSoloPartners(s.partners, session, opts),
    };
}

// ---------------------------------------------------------------------------------------------------------------
// GROUP rank rule (user, 2026-11-25): two friends can form a group only if their ranks are at most
// `maxGroupRankGap` (2) apart. Searching alone, the matchmaker may give a partner of ANY rank (no check).
// Ranks come from the server (ELO thresholds are not decided here).
export const RANKS = Object.freeze(["D", "C", "B", "A", "S", "Z"]);

export function rankGap(rankA, rankB) {
    const a = RANKS.indexOf(rankA), b = RANKS.indexOf(rankB);
    if (a < 0 || b < 0) {
        throw new TypeError("unknown rank: " + (a < 0 ? rankA : rankB));
    }
    return Math.abs(a - b);
}

export function canFormGroup(rankA, rankB, opts) {
    const max = opts && Object.hasOwn(opts, "maxGroupRankGap") ? opts.maxGroupRankGap : 2;
    if (!Number.isInteger(max) || max < 0) {
        throw new TypeError("maxGroupRankGap must be an integer >= 0");
    }
    return rankGap(rankA, rankB) <= max;
}

// One matchmaking pass over the ranked tickets, as the Worker would run it inside ONE serialized step (a Durable
// Object or a transaction): it shows that simultaneous requests cannot double-book an account and cannot get around
// the block. ELO / latency are a hook (`eloOk(teamA, teamB)`, default: always fine): the history block is applied
// FIRST and nothing (not even a widened ELO window) overrides it.
// The partner history (opts.partners) is checked for every team made of two solo tickets. Ranked has a single queue
// (decided 2026-11-25); `queues` stays as a generic hook (quick match uses New mechanics any / on / off).
//   tickets: [{ id, accounts: [1 or 2 ids], queues?: ["nm-on", ...] }], longest waiting first
//   returns { matches: [{ tickets: [ids], teamA, teamB, queue, soloPairs }], waiting: [ids], rejected: [{ id, why }],
//             blockedByHistory: [ids that stayed waiting and had at least one candidate refused by the history] }
export function planMatches(tickets, histories, opts) {
    const o = options(opts);
    const po = partnerOptions(opts);
    const partners = opts && opts.partners ? opts.partners : {};
    const eloOk = typeof (opts && opts.eloOk) === "function" ? opts.eloOk : () => true;
    const candidates = Number.isInteger(opts && opts.candidates) ? opts.candidates : 50;
    const rejected = [], valid = [], owner = new Map();
    for (const t of tickets || []) {
        const accounts = t && Array.isArray(t.accounts) ? t.accounts : null;
        let why = null;
        if (!t || typeof t.id !== "string" || !accounts || accounts.length < 1 || accounts.length > 2) {
            why = "bad-ticket";
        } else if (!accounts.every((a) => typeof a === "string" && ID_RE.test(a)) || new Set(accounts).size !== accounts.length) {
            why = "bad-ticket";
        } else if (accounts.some((a) => owner.has(a))) {
            why = "account-already-searching"; // the same account in two tickets: the first one wins
        }
        if (why) {
            rejected.push({ id: t && t.id, why });
            continue;
        }
        accounts.forEach((a) => owner.set(a, t.id));
        valid.push({ id: t.id, accounts: accounts.slice(), queues: Array.isArray(t.queues) && t.queues.length ? t.queues : ["ranked"] });
    }
    const used = new Set(), matches = [], blocked = new Set();
    for (let i = 0; i < valid.length; i++) {
        const anchor = valid[i];
        if (used.has(anchor.id)) {
            continue;
        }
        const rest = [];
        for (let j = i + 1; j < valid.length && rest.length < candidates; j++) {
            if (!used.has(valid[j].id)) {
                rest.push(valid[j]);
            }
        }
        const options_ = [];
        combos(rest, 4 - anchor.accounts.length, 0, [], options_, 100000);
        let made = null;
        for (const others of options_) {
            const units = [anchor, ...others];
            const queue = anchor.queues.find((q) => others.every((u) => u.queues.includes(q)));
            if (queue === undefined) {
                continue;
            }
            const solo = new Set(units.filter((u) => u.accounts.length === 1).map((u) => u.accounts[0]));
            for (const [t1, t2] of possibleSplits(units.map((u) => u.accounts))) {
                if (!eloOk(t1, t2)) {
                    continue;
                }
                const groupKeys = units.filter((u) => u.accounts.length === 2).map((u) => teamKey(u.accounts));
                const bothGroups = groupKeys.includes(teamKey(t1)) && groupKeys.includes(teamKey(t2));
                if (!canMatch(t1, t2, histories, { ...o, bothGroups })) {
                    units.forEach((u) => blocked.add(u.id));
                    continue;
                }
                // a team made of two solo tickets: the partner history (separate path) must allow it
                const soloPairs = [t1, t2].filter((t) => solo.has(t[0]) && solo.has(t[1]));
                if (!soloPairs.every((t) => canPartner(t[0], t[1], partners, po))) {
                    units.forEach((u) => blocked.add(u.id));
                    continue;
                }
                made = { tickets: units.map((u) => u.id), teamA: t1, teamB: t2, queue, soloPairs };
                break;
            }
            if (made) {
                break;
            }
        }
        if (made) {
            made.tickets.forEach((id) => used.add(id));
            matches.push(made);
        }
    }
    const waiting = valid.filter((t) => !used.has(t.id)).map((t) => t.id);
    return { matches, waiting, rejected, blockedByHistory: waiting.filter((id) => blocked.has(id)) };
}

// ---------------------------------------------------------------------------------------------------------------
// MODERATION flags (user, 2026-11-25): never a punishment, never a block; a list for the BTLeague panel, reviewed by
// hand. Call it for a session that COUNTS, with the histories as they were BEFORE recording it.
//   - "same-four-accounts-repeat": the same 4 accounts met again (any split), whether or not both teams were groups
//     (the case the same-4 rule does not block when a team came from solo tickets);
//   - "same-ip-opposite-sides" / "same-ip-solo-team": only if the moderation side passes `ipOf(accountId)` (its own
//     IP records); IPs are only compared here, never returned nor stored by this module.
// Returns [{ type, accounts: [ids], sessionId }].
export function moderationFlags(histories, session, opts, ipOf) {
    const o = options(opts);
    const sessionId = checkId(session && session.sessionId, "sessionId");
    const A = normalizeTeam(session.teamA), B = normalizeTeam(session.teamB);
    const four = fourKey(A.concat(B));
    const flags = [];
    const seen = new Set();
    for (const p of A.concat(B)) {
        for (const e of storedEntries(histories, p).slice().sort(byNewest).slice(0, o.historyLength)) {
            if (e.sessionId !== sessionId && Array.isArray(e.four) && fourKey(e.four) === four && !seen.has(e.sessionId)) {
                seen.add(e.sessionId);
                flags.push({ type: "same-four-accounts-repeat", accounts: four.split("|"), sessionId, previous: e.sessionId });
            }
        }
    }
    if (typeof ipOf === "function") {
        const ip = (id) => {
            const v = ipOf(id);
            return typeof v === "string" && v !== "" ? v : null;
        };
        for (const a of A) {
            for (const b of B) {
                if (ip(a) !== null && ip(a) === ip(b)) {
                    flags.push({ type: "same-ip-opposite-sides", accounts: [a, b], sessionId });
                }
            }
        }
        for (const pair of Array.isArray(session.soloPairs) ? session.soloPairs : []) {
            const [x, y] = normalizeTeam(pair);
            if (ip(x) !== null && ip(x) === ip(y)) {
                flags.push({ type: "same-ip-solo-team", accounts: [x, y], sessionId });
            }
        }
    }
    return flags;
}

// Not enough people (user, 2026-11-25): blocks are NEVER relaxed in ranked; after 5 minutes of searching the game
// only SUGGESTS quick match (the search goes on).
export function shouldSuggestQuickMatch(waitedSeconds, opts) {
    const after = opts && Object.hasOwn(opts, "suggestQuickMatchAfterSeconds") ? opts.suggestQuickMatchAfterSeconds : 300;
    if (typeof waitedSeconds !== "number" || !Number.isFinite(waitedSeconds) || waitedSeconds < 0) {
        throw new TypeError("waitedSeconds must be a finite number >= 0");
    }
    return waitedSeconds >= after;
}
