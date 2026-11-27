// Tests for ranked_history.mjs. Copied from tagteam_pc_port/ranked_history (part W1); run with npm test
// (Node 18+; uses only node:test and node:assert, nothing to install.)

import { test } from "node:test";
import assert from "node:assert/strict";
import {
    canMatch, checkMatch, normalizeTeam, teamKey, recordFinishedFight, applyFightOutcome, fightCounts, OUTCOMES,
    canContinueSession, possibleSplits, planMatches,
    canPartner, checkPartners, recordSoloPartners, applySessionOutcome, canFormGroup, rankGap, RANKS,
    fourKey, moderationFlags, shouldSuggestQuickMatch, DEFAULTS,
} from "../src/ranked_history.mjs";

// Teams of the user's example (two accounts each).
const A = ["a1", "a2"], B = ["b1", "b2"], C = ["c1", "c2"], D = ["d1", "d2"], E = ["e1", "e2"], F = ["f1", "f2"];

let clock = 1000;
const fight = (h, s, t1, t2, outcome = OUTCOMES.FINISHED, opts) =>
    applyFightOutcome(h, { sessionId: s, teamA: t1, teamB: t2, at: clock++ }, outcome, opts);

function deepFreeze(o) {
    if (o && typeof o === "object") {
        Object.values(o).forEach(deepFreeze);
        Object.freeze(o);
    }
    return o;
}

const lastOpponent = (h, id) => h[id].entries[0].team;

test("teams: order does not matter, invalid teams are refused", () => {
    assert.equal(teamKey(["b2", "b1"]), teamKey(["b1", "b2"]));
    assert.deepEqual(normalizeTeam(["z", "a"]), ["a", "z"]);
    assert.throws(() => normalizeTeam(["a1"]));
    assert.throws(() => normalizeTeam(["a1", "a2", "a3"]));
    assert.throws(() => normalizeTeam(["a1", "a1"]));
    assert.throws(() => normalizeTeam(["a1", "bad id"]));
    assert.throws(() => normalizeTeam(["a1", 7]));
});

test("empty or missing history: anyone can meet anyone", () => {
    assert.equal(canMatch(A, B, {}), true);
    assert.equal(canMatch(A, B, undefined), true);
    assert.equal(canMatch(A, B, { a1: { entries: [] } }), true);
});

test("the same account on both sides is never a match", () => {
    const r = checkMatch(["a1", "a2"], ["a1", "b2"], {});
    assert.equal(r.ok, false);
    assert.equal(r.reasons[0].type, "same-account-both-sides");
});

test("USER EXAMPLE, step by step (exact teams, history of 2)", () => {
    let h = {};
    // 1. A and B find each other and play the first fight to the end.
    h = fight(h, "s1", A, B);
    assert.deepEqual(lastOpponent(h, "a1"), B);
    assert.deepEqual(lastOpponent(h, "b2"), A);
    assert.equal(canMatch(A, B, h), false, "A cannot search against B any more");
    assert.equal(canMatch(B, A, h), false, "symmetric: B cannot meet A either");

    // 2. A finds a different team C and, in character select, they leave back to the online menu.
    const before = h;
    h = fight(h, "s2", A, C, OUTCOMES.LEFT_BEFORE_FIGHT);
    assert.equal(h, before, "nothing is written: same object");
    assert.deepEqual(lastOpponent(h, "a1"), B, "the last team A played is still B");
    assert.equal(h.c1, undefined, "C remembers nothing either");
    assert.equal(canMatch(A, B, h), false, "A still cannot meet B");
    assert.equal(canMatch(A, C, h), true, "A may meet C again (that was not a fight)");

    // 3. A now finishes a fight against C. History of 2: A remembers C and B -> B is STILL blocked.
    h = fight(h, "s3", A, C);
    assert.deepEqual(h.a1.entries.map((e) => teamKey(e.team)), [teamKey(C), teamKey(B)]);
    assert.equal(canMatch(A, B, h), false, "with 2 remembered teams one other fight is not enough");
    assert.equal(canMatch(A, C, h), false);

    // 4. A finishes a fight against D: A remembers D and C, B fell out of A's history.
    h = fight(h, "s4", A, D);
    assert.deepEqual(h.a1.entries.map((e) => teamKey(e.team)), [teamKey(D), teamKey(C)]);
    // lift "oneSide": A moved on -> the block on B is lifted.
    assert.equal(canMatch(A, B, h, { lift: "oneSide" }), true);
    // lift "bothSides" (default): B has not played anyone since, and still remembers A -> still blocked.
    assert.equal(canMatch(A, B, h), false);
    const why = checkMatch(A, B, h);
    assert.ok(why.reasons.every((r) => r.account === "b1" || r.account === "b2"));

    // 5. B also finishes two fights against others (E, F): now nobody remembers anybody -> A vs B allowed again.
    h = fight(h, "s5", B, E);
    assert.equal(canMatch(A, B, h), false);
    h = fight(h, "s6", B, F);
    assert.equal(canMatch(A, B, h), true);
});

test("history length 1 (for comparison): one fight against someone else is enough", () => {
    const o = { historyLength: 1 };
    let h = fight({}, "s1", A, B, OUTCOMES.FINISHED, o);
    assert.equal(canMatch(A, B, h, o), false);
    h = fight(h, "s2", A, C, OUTCOMES.LEFT_BEFORE_FIGHT, o);
    assert.equal(canMatch(A, B, h, o), false);
    h = fight(h, "s3", A, C, OUTCOMES.FINISHED, o);
    h = fight(h, "s4", B, D, OUTCOMES.FINISHED, o);
    assert.equal(canMatch(A, B, h, o), true);
    assert.equal(h.a1.entries.length, 1);
});

test("history length 0 turns the rule off", () => {
    const o = { historyLength: 0 };
    const h = fight({}, "s1", A, B, OUTCOMES.FINISHED, o);
    assert.equal(canMatch(A, B, h, o), true);
});

test("history shorter than 2 (new account, one session)", () => {
    const h = fight({}, "s1", A, B);
    assert.equal(h.a1.entries.length, 1);
    assert.equal(canMatch(A, C, h), true);
    assert.equal(canMatch(A, B, h), false);
    // an account with one entry and a stored list longer than the limit (old data): only the newest 2 count
    const old = { a1: { entries: [
        { team: ["x1", "x2"], sessionId: "o1", at: 3 }, { team: ["y1", "y2"], sessionId: "o2", at: 2 },
        { team: ["b1", "b2"], sessionId: "o3", at: 1 }] } };
    assert.equal(canMatch(A, B, old), true);
});

test("outcomes: what counts and what does not", () => {
    assert.equal(fightCounts(OUTCOMES.FINISHED), true);
    assert.equal(fightCounts(OUTCOMES.ABANDON_IN_FIGHT), true);   // PROPOSAL
    assert.equal(fightCounts(OUTCOMES.LEFT_BEFORE_FIGHT), false); // user's example
    assert.equal(fightCounts(OUTCOMES.SELECTION_TIMEOUT), false);
    assert.equal(fightCounts(OUTCOMES.DESYNC), false);            // PROPOSAL
    assert.equal(fightCounts(OUTCOMES.HASH_MISMATCH), false);     // PROPOSAL
    assert.equal(fightCounts(OUTCOMES.NO_RESULT), false);         // PROPOSAL
    assert.throws(() => fightCounts("whatever"));
    for (const o of ["selection-timeout", "desync", "hash-mismatch", "no-result"]) {
        const h0 = {};
        assert.equal(fight(h0, "s", A, B, o), h0);
    }
    assert.equal(canMatch(A, B, fight({}, "s", A, B, OUTCOMES.ABANDON_IN_FIGHT)), false);
});

test("rematches inside one ranked session: allowed up to 3 fights, history written once", () => {
    const session = { sessionId: "s1", teamA: A, teamB: B, fightsStarted: 0, closed: false };
    let h = {};
    for (let n = 0; n < 3; n++) {
        assert.equal(canContinueSession({ ...session, fightsStarted: n }, { sessionId: "s1", teamA: B, teamB: ["a2", "a1"] }), true);
        h = fight(h, "s1", A, B); // every fight of the series reports
    }
    assert.equal(h.a1.entries.length, 1, "once per session");
    assert.equal(canContinueSession({ ...session, fightsStarted: 3 }, { sessionId: "s1", teamA: A, teamB: B }), false, "cap of 3");
    assert.equal(canContinueSession({ ...session, fightsStarted: 1, closed: true }, { sessionId: "s1", teamA: A, teamB: B }), false);
    assert.equal(canContinueSession(session, { sessionId: "s1", teamA: ["a1", "x9"], teamB: B }), false, "other accounts");
    assert.equal(canContinueSession(session, { sessionId: "s9", teamA: A, teamB: B }), false, "other session");
    // the session is over: "search another match" goes through the history -> the same team is blocked
    assert.equal(canMatch(A, B, h), false);
});

test("session where fight 1 finished and the rematch was abandoned in character select", () => {
    let h = fight({}, "s1", A, B);
    const after1 = h;
    h = fight(h, "s1", A, B, OUTCOMES.LEFT_BEFORE_FIGHT);
    assert.equal(h, after1);
    assert.equal(canMatch(A, B, h), false);
});

test("session where only the SECOND fight counted (first left in selection, then back and fought)", () => {
    let h = fight({}, "s1", A, B, OUTCOMES.LEFT_BEFORE_FIGHT);
    assert.equal(canMatch(A, B, h), true);
    h = fight(h, "s1", A, B);
    assert.equal(canMatch(A, B, h), false);
});

test("recording is pure, idempotent and keeps newest first by session time", () => {
    const h0 = deepFreeze(fight({}, "s1", A, B));
    const h1 = recordFinishedFight(h0, { sessionId: "s2", teamA: A, teamB: C, at: 5000 });
    assert.notEqual(h1, h0);
    assert.equal(h0.a1.entries.length, 1, "input untouched");
    assert.deepEqual(recordFinishedFight(h1, { sessionId: "s2", teamA: A, teamB: C, at: 5000 }), h1);
    // a late result of an OLDER session (reported with retries) lands in its place and falls out
    const late = recordFinishedFight(
        recordFinishedFight(h1, { sessionId: "s3", teamA: A, teamB: D, at: 6000 }),
        { sessionId: "s0", teamA: A, teamB: E, at: 10 });
    assert.deepEqual(late.a1.entries.map((e) => e.sessionId), ["s3", "s2"]);
    // other fields of an account record are kept
    const withMeta = recordFinishedFight({ a1: { entries: [], v: 7 } }, { sessionId: "s1", teamA: A, teamB: B, at: 1 });
    assert.equal(withMeta.a1.v, 7);
    assert.throws(() => recordFinishedFight({}, { sessionId: "s1", teamA: A, teamB: ["a1", "b1"], at: 1 }));
    assert.throws(() => recordFinishedFight({}, { sessionId: "s1", teamA: A, teamB: B }));
    assert.throws(() => recordFinishedFight({}, { sessionId: "", teamA: A, teamB: B, at: 1 }));
});

test("same team stored once: the newer entry replaces the older one", () => {
    // can only happen if a block was relaxed (e.g. unresolved session resolved late); the list never duplicates
    let h = recordFinishedFight({}, { sessionId: "s1", teamA: A, teamB: B, at: 1 });
    h = recordFinishedFight(h, { sessionId: "s2", teamA: A, teamB: B, at: 2 });
    assert.deepEqual(h.a1.entries.map((e) => e.sessionId), ["s2"]);
});

test("ids such as __proto__ are stored as plain keys", () => {
    const h = recordFinishedFight({}, { sessionId: "s1", teamA: ["__proto__", "a2"], teamB: B, at: 1 });
    assert.ok(Object.hasOwn(h, "__proto__"));
    assert.equal(Object.getPrototypeOf(h), Object.prototype);
    assert.equal(canMatch(["__proto__", "a2"], B, h), false);
});

test("per ACCOUNT: one side changing its partner does not get around the block", () => {
    const h = fight({}, "s1", A, B);
    // A swaps a2 for a third account x: a1 still remembers B
    assert.equal(canMatch(["a1", "x"], B, h), false);
    // B swaps b2 for y: b1 remembers exactly A
    assert.equal(canMatch(A, ["b1", "y"], h), false);
    // with lift oneSide the single swap goes through (only one side remembers the other)
    assert.equal(canMatch(["a1", "x"], B, h, { lift: "oneSide" }), true);
});

test("BYPASS (documented): both sides swap one member -> exact teams differ, allowed; sharedPlayer blocks it", () => {
    const h = fight({}, "s1", A, B);
    assert.equal(canMatch(["a1", "x"], ["b1", "y"], h), true);
    assert.equal(canMatch(["a1", "x"], ["b1", "y"], h, { rule: "sharedPlayer" }), false);
    // innocent accounts that never met are not affected by sharedPlayer
    assert.equal(canMatch(["x", "z"], ["y", "w"], h, { rule: "sharedPlayer" }), true);
});

test("BYPASS (documented): 4 friends rotating the 3 splits", () => {
    const p = ["p1", "p2", "p3", "p4"];
    const splits = [[["p1", "p2"], ["p3", "p4"]], [["p1", "p3"], ["p2", "p4"]], [["p1", "p4"], ["p2", "p3"]]];
    let h = {}, played = 0;
    for (let round = 0; round < 6; round++) {
        const [t1, t2] = splits[round % 3];
        if (canMatch(t1, t2, h)) {
            h = fight(h, "r" + round, t1, t2);
            played++;
        }
    }
    assert.equal(played, 6, "exactTeam: the rotation never hits a block");
    let g = {}, playedStrict = 0;
    for (let round = 0; round < 6; round++) {
        const [t1, t2] = splits[round % 3];
        if (canMatch(t1, t2, g, { rule: "sharedPlayer" })) {
            g = fight(g, "r" + round, t1, t2);
            playedStrict++;
        }
    }
    assert.equal(playedStrict, 1, "sharedPlayer: after one fight every split shares a remembered player");
    assert.equal(p.length, 4);
});

test("unresolved session (result not known yet) blocks, conservatively, and resolves either way", () => {
    let h = fight({}, "s1", A, D);
    h = fight(h, "s2", A, E);
    const unresolved = [{ sessionId: "s3", teamA: A, teamB: B }];
    assert.equal(canMatch(A, B, h, { unresolved }), false);
    assert.equal(canMatch(["a1", "x"], B, h, { unresolved }), false, "the partner swap is blocked too");
    assert.equal(canMatch(A, C, h, { unresolved }), true, "others are not affected");
    // resolved as "left before the fight": no write, block gone
    const gone = fight(h, "s3", A, B, OUTCOMES.LEFT_BEFORE_FIGHT);
    assert.equal(canMatch(A, B, gone), true);
    // resolved as finished: real entry
    const real = fight(h, "s3", A, B);
    assert.equal(canMatch(A, B, real), false);
    // the unresolved one does not push a real entry out
    assert.equal(canMatch(A, D, h, { unresolved: [{ sessionId: "s9", teamA: A, teamB: C }] }), false);
});

test("splits: groups stay together", () => {
    assert.equal(possibleSplits([["a"], ["b"], ["c"], ["d"]]).length, 3);
    assert.deepEqual(possibleSplits([["a", "b"], ["c"], ["d"]]), [[["a", "b"], ["c", "d"]]]);
    assert.deepEqual(possibleSplits([["a", "b"], ["c", "d"]]), [[["a", "b"], ["c", "d"]]]);
    assert.deepEqual(possibleSplits([["a"], ["c", "d"], ["b"]]), [[["a", "b"], ["c", "d"]]]);
    assert.deepEqual(possibleSplits([["a", "b"], ["a", "c"]]), [], "repeated account");
    assert.deepEqual(possibleSplits([["a", "b"], ["c"]]), [], "only 3 accounts");
});

test("matchmaking: two groups that are blocked wait; each gets someone else", () => {
    const h = fight({}, "s1", A, B);
    const r = planMatches([
        { id: "tA", accounts: A }, { id: "tB", accounts: B }, { id: "tC", accounts: C }, { id: "tD", accounts: D },
    ], h);
    assert.deepEqual(r.matches.map((m) => m.tickets), [["tA", "tC"], ["tB", "tD"]]);
    assert.deepEqual(r.waiting, []);
});

test("matchmaking: only the blocked pair in the queue -> both keep waiting, flagged", () => {
    const h = fight({}, "s1", A, B);
    const r = planMatches([{ id: "tA", accounts: A }, { id: "tB", accounts: B }], h, { eloOk: () => true });
    assert.deepEqual(r.matches, []);
    assert.deepEqual(r.waiting, ["tA", "tB"]);
    assert.deepEqual(r.blockedByHistory, ["tA", "tB"]);
});

test("matchmaking: 4 solos -> a split that the history allows is chosen", () => {
    // a1 and a2 (as solos) just beat b1+b2 together: the split {a1,a2} vs {b1,b2} is blocked, another is used
    const h = fight({}, "s1", A, B);
    const r = planMatches([
        { id: "1", accounts: ["a1"] }, { id: "2", accounts: ["a2"] }, { id: "3", accounts: ["b1"] }, { id: "4", accounts: ["b2"] },
    ], h);
    assert.equal(r.matches.length, 1);
    const m = r.matches[0];
    assert.notEqual([teamKey(m.teamA), teamKey(m.teamB)].sort().join("/"), [teamKey(A), teamKey(B)].sort().join("/"));
    assert.equal(canMatch(m.teamA, m.teamB, h), true);
    // with sharedPlayer every split repeats a remembered player: nobody is matched
    const s = planMatches([
        { id: "1", accounts: ["a1"] }, { id: "2", accounts: ["a2"] }, { id: "3", accounts: ["b1"] }, { id: "4", accounts: ["b2"] },
    ], h, { rule: "sharedPlayer" });
    assert.equal(s.matches.length, 0);
});

test("matchmaking: a group + 2 random solos (the solos become one team)", () => {
    const h = fight({}, "s1", A, ["b1", "x"]);
    // the group A meets the solos b1 + y: exact team {b1,y} is new, b1 remembers {b1,x}'s opponent A exactly -> blocked
    let r = planMatches([{ id: "g", accounts: A }, { id: "s1", accounts: ["b1"] }, { id: "s2", accounts: ["y"] }], h);
    assert.equal(r.matches.length, 0);
    // other solos: fine
    r = planMatches([{ id: "g", accounts: A }, { id: "s1", accounts: ["c1"] }, { id: "s2", accounts: ["y"] }], h);
    assert.deepEqual(r.matches[0].teamA, ["a1", "a2"]);
    assert.deepEqual(r.matches[0].teamB, ["c1", "y"]);
});

test("simultaneous requests: an account searching twice is refused, nobody is booked twice", () => {
    const r = planMatches([
        { id: "t1", accounts: ["a1", "a2"] }, { id: "t2", accounts: ["a1"] }, // a1 again (second window / second request)
        { id: "t3", accounts: C }, { id: "t4", accounts: D },
    ], {});
    assert.deepEqual(r.rejected, [{ id: "t2", why: "account-already-searching" }]);
    const all = r.matches.flatMap((m) => m.teamA.concat(m.teamB));
    assert.equal(new Set(all).size, all.length);
    assert.deepEqual(r.matches.map((m) => m.tickets), [["t1", "t3"]]);
    assert.deepEqual(r.waiting, ["t4"]);
});

test("simultaneous requests: the blocked pair entering in the same pass still cannot meet", () => {
    const h = fight({}, "s1", A, B);
    // A and B both enter at the same moment, then C; the pass is one serialized step
    const r = planMatches([{ id: "tA", accounts: A }, { id: "tB", accounts: B }, { id: "tC", accounts: C }], h);
    assert.deepEqual(r.matches.map((m) => m.tickets), [["tA", "tC"]]);
    assert.deepEqual(r.waiting, ["tB"]);
});

test("multi-queue search (New mechanics on / off / all): one history for every ranked queue", () => {
    const h = fight({}, "s1", A, B);
    let r = planMatches([{ id: "tA", accounts: A, queues: ["nm-on"] }, { id: "tB", accounts: B, queues: ["nm-off", "nm-on"] }], h);
    assert.equal(r.matches.length, 0, "changing queue does not get around the block");
    r = planMatches([
        { id: "tA", accounts: A, queues: ["nm-off"] },
        { id: "tC", accounts: C, queues: ["nm-on", "nm-off"] }, // "all"
        { id: "tD", accounts: D, queues: ["nm-on"] },
    ], h);
    assert.deepEqual(r.matches, [{ tickets: ["tA", "tC"], teamA: A, teamB: C, queue: "nm-off", soloPairs: [] }]);
    assert.deepEqual(r.waiting, ["tD"], "tC was booked once even though it was in two queues");
});

test("ELO window: widening never overrides the history block", () => {
    const h = fight({}, "s1", A, B);
    const wide = () => true; // the window opened to everything
    assert.equal(planMatches([{ id: "tA", accounts: A }, { id: "tB", accounts: B }], h, { eloOk: wide }).matches.length, 0);
    const narrow = (t1, t2) => !(t1.includes("c1") || t2.includes("c1")); // C is out of the ELO window
    const r = planMatches([{ id: "tA", accounts: A }, { id: "tC", accounts: C }, { id: "tD", accounts: D }], {}, { eloOk: narrow });
    assert.deepEqual(r.matches.map((m) => m.tickets), [["tA", "tD"]]);
});

test("options are validated", () => {
    assert.throws(() => canMatch(A, B, {}, { historyLength: -1 }));
    assert.throws(() => canMatch(A, B, {}, { rule: "loose" }));
    assert.throws(() => canMatch(A, B, {}, { lift: "never" }));
    assert.throws(() => canContinueSession({ sessionId: "s", teamA: A, teamB: B, fightsStarted: 0 }, { sessionId: "s", teamA: A, teamB: B }, { maxFightsPerSession: 0 }));
});

// ---------------------------------------------------------------------------------------------------------------
// PARTNER history (solo queue) and GROUP rank rule (user, 2026-11-25)

let pclock = 50000;
const session = (s, teamA, teamB, soloPairs) => ({ sessionId: s, teamA, teamB, soloPairs, at: pclock++ });
const soloTickets = (...ids) => ids.map((id) => ({ id: "t-" + id, accounts: [id] }));

test("PARTNERS: two solos paired together cannot be paired again while their last 2 partners include each other", () => {
    let st = { opponents: {}, partners: {} };
    // p and q search alone and get paired against the solos r + s
    st = applySessionOutcome(st, session("s1", ["p", "q"], ["r", "s"], [["p", "q"], ["r", "s"]]), OUTCOMES.FINISHED);
    assert.equal(canPartner("p", "q", st.partners), false);
    assert.equal(canPartner("q", "p", st.partners), false);
    assert.equal(canPartner("r", "s", st.partners), false);
    assert.equal(canPartner("p", "r", st.partners), true, "a former OPPONENT may be a partner (separate path)");
    // p has another solo session with x, then with y: q falls out of p's 2 last partners, but q still remembers p
    st = applySessionOutcome(st, session("s2", ["p", "x"], C, [["p", "x"]]), OUTCOMES.FINISHED);
    assert.equal(canPartner("p", "q", st.partners), false, "q is still one of p's 2 last partners");
    st = applySessionOutcome(st, session("s3", ["p", "y"], D, [["p", "y"]]), OUTCOMES.FINISHED);
    assert.deepEqual(st.partners.p.entries.map((e) => e.partner), ["y", "x"]);
    assert.equal(canPartner("p", "q", st.partners), false, "bothSides: q has not had other partners");
    assert.equal(canPartner("p", "q", st.partners, { lift: "oneSide" }), true);
    st = applySessionOutcome(st, session("s4", ["q", "u"], E, [["q", "u"]]), OUTCOMES.FINISHED);
    st = applySessionOutcome(st, session("s5", ["q", "w"], F, [["q", "w"]]), OUTCOMES.FINISHED);
    assert.equal(canPartner("p", "q", st.partners), true);
});

test("PARTNERS: leaving before the fight does not count as having played with a partner", () => {
    const st0 = { opponents: {}, partners: {} };
    const st = applySessionOutcome(st0, session("s1", ["p", "q"], B, [["p", "q"]]), OUTCOMES.LEFT_BEFORE_FIGHT);
    assert.equal(st, st0);
    assert.equal(canPartner("p", "q", st.partners), true);
    // and the previous partner stays the last one
    let h = applySessionOutcome(st0, session("s2", ["p", "q"], B, [["p", "q"]]), OUTCOMES.FINISHED);
    h = applySessionOutcome(h, session("s3", ["p", "z"], C, [["p", "z"]]), OUTCOMES.SELECTION_TIMEOUT);
    assert.deepEqual(h.partners.p.entries.map((e) => e.partner), ["q"]);
});

test("PARTNERS: groups are never recorded nor blocked", () => {
    // p and q as a GROUP (invited friend), many times
    let st = { opponents: {}, partners: {} };
    for (let i = 0; i < 5; i++) {
        st = applySessionOutcome(st, session("g" + i, ["p", "q"], ["o" + i, "k" + i], []), OUTCOMES.FINISHED);
    }
    assert.equal(st.partners.p, undefined);
    assert.equal(canPartner("p", "q", st.partners), true, "a group does not fill the solo partner history");
    // the group ticket itself is never checked against the partner history
    const partners = recordSoloPartners({}, session("s1", ["p", "q"], C, [["p", "q"]]));
    const r = planMatches([{ id: "g", accounts: ["p", "q"] }, { id: "o", accounts: ["o1", "o2"] }], {}, { partners });
    assert.equal(r.matches.length, 1, "grouped, p and q may search together as often as they want");
    assert.deepEqual(r.matches[0].soloPairs, []);
});

test("PARTNERS: once per session (rematches) and pure", () => {
    const s = session("s1", ["p", "q"], B, [["p", "q"]]);
    const h1 = deepFreeze(recordSoloPartners({}, s));
    assert.deepEqual(recordSoloPartners(h1, s), h1);
    assert.equal(h1.p.entries.length, 1);
    assert.throws(() => recordSoloPartners({}, session("s2", ["p", "q"], B, [["p", "x"]])), /solo pair/);
});

test("PARTNERS in matchmaking: 4 solos avoid the split that repeats a recent solo partner", () => {
    // p+q were solo partners last time (and beat r+s): the splits {p,q}/{r,s} is blocked twice over; {p,r}/{q,s} is fine
    let st = applySessionOutcome({}, session("s1", ["p", "q"], ["r", "s"], [["p", "q"], ["r", "s"]]), OUTCOMES.FINISHED);
    const r = planMatches(soloTickets("p", "q", "r", "s"), st.opponents, { partners: st.partners });
    assert.equal(r.matches.length, 1);
    const m = r.matches[0];
    for (const t of [m.teamA, m.teamB]) {
        assert.equal(canPartner(t[0], t[1], st.partners), true);
    }
    assert.equal(m.soloPairs.length, 2);
    // only partner history (no opponent history): the solos q, p and one group -> p+q is the only split, blocked
    const partners = recordSoloPartners({}, session("s2", ["p", "q"], C, [["p", "q"]]));
    const r2 = planMatches([{ id: "g", accounts: D }, ...soloTickets("p", "q")], {}, { partners });
    assert.deepEqual(r2.matches, []);
    assert.deepEqual(r2.blockedByHistory, ["g", "t-p", "t-q"]);
});

test("PARTNERS: an unresolved session also blocks the solo pair until the server decides", () => {
    const unresolved = [{ sessionId: "s9", teamA: ["p", "q"], teamB: B, soloPairs: [["p", "q"]] }];
    assert.equal(canPartner("p", "q", {}, { unresolved }), false);
    assert.equal(checkPartners("p", "q", {}, { unresolved }).reasons[0].type, "unresolved-session");
    assert.equal(canPartner("p", "q", {}, { unresolved, partnerHistoryLength: 0 }), true, "length 0 = rule off");
});

test("GROUP rank rule: at most 2 ranks apart to form a group; solo partners of any rank", () => {
    assert.deepEqual(RANKS, ["D", "C", "B", "A", "S", "Z"]);
    assert.equal(rankGap("D", "Z"), 5);
    assert.equal(canFormGroup("D", "D"), true);
    assert.equal(canFormGroup("D", "B"), true, "2 ranks apart: allowed (reading 'at most 2')");
    assert.equal(canFormGroup("D", "A"), false);
    assert.equal(canFormGroup("S", "Z"), true);
    assert.equal(canFormGroup("B", "Z"), false);
    assert.equal(canFormGroup("D", "B", { maxGroupRankGap: 1 }), false, "the other reading of the rule, one switch");
    assert.throws(() => canFormGroup("D", "X"));
    // searching alone, planMatches never looks at ranks: a D and a Z solo can be paired
    const r = planMatches(soloTickets("dplayer", "zplayer", "c3", "c4"), {});
    assert.equal(r.matches.length, 1);
});

// ---------------------------------------------------------------------------------------------------------------
// User's answers 2026-11-25: same 4 accounts (groups), defaults, moderation flags, 5-minute notice

const G = (id, accounts) => ({ id, accounts });

test("SAME 4 ACCOUNTS: A+B vs C+D (groups), then A+C vs B+D and A+D vs B+C as groups are blocked", () => {
    // the user's example: A, B, C, D are 4 people (accounts)
    const h = fight({}, "s1", ["A", "B"], ["C", "D"]);
    assert.deepEqual(h.A.entries[0].four, ["A", "B", "C", "D"]);
    // exact team alone does not see it (all teams are new) ...
    assert.equal(canMatch(["A", "C"], ["B", "D"], h), true);
    // ... the same-4 rule does, when both teams are groups
    assert.equal(canMatch(["A", "C"], ["B", "D"], h, { bothGroups: true }), false);
    assert.equal(canMatch(["A", "D"], ["B", "C"], h, { bothGroups: true }), false);
    assert.equal(checkMatch(["A", "D"], ["B", "C"], h, { bothGroups: true }).reasons[0].type, "same-four-accounts");
    // the same split is still blocked by the exact-team rule, groups or not
    assert.equal(canMatch(["A", "B"], ["C", "D"], h), false);
    // a different 4th account: not the same 4
    assert.equal(canMatch(["A", "C"], ["B", "E9"], h, { bothGroups: true }), true);
});

test("SAME 4 ACCOUNTS in matchmaking: groups blocked, a solo-formed team is NOT blocked by this rule", () => {
    const h = fight({}, "s1", ["A", "B"], ["C", "D"]);
    // both groups
    let r = planMatches([G("g1", ["A", "C"]), G("g2", ["B", "D"])], h);
    assert.deepEqual(r.matches, []);
    assert.deepEqual(r.blockedByHistory, ["g1", "g2"]);
    r = planMatches([G("g1", ["A", "D"]), G("g2", ["B", "C"])], h);
    assert.deepEqual(r.matches, []);
    // A and C searching ALONE, B+D a group: the same-4 rule does not block (manual review instead)
    r = planMatches([G("g2", ["B", "D"]), G("sA", ["A"]), G("sC", ["C"])], h);
    assert.equal(r.matches.length, 1);
    assert.deepEqual(r.matches[0].soloPairs, [["A", "C"]]);
    // 4 solos: the split A+B / C+D is blocked by exact team, another split is used
    r = planMatches([G("1", ["A"]), G("2", ["B"]), G("3", ["C"]), G("4", ["D"])], h);
    assert.equal(r.matches.length, 1);
    assert.notEqual(teamKey(r.matches[0].teamA), teamKey(["A", "B"]));
});

test("SAME 4 ACCOUNTS: lifted once every one of the 4 has 2 newer sessions (history of 2, both sides)", () => {
    let h = fight({}, "s1", ["A", "B"], ["C", "D"]);
    h = fight(h, "s2", ["A", "B"], ["x1", "x2"]);
    h = fight(h, "s3", ["A", "B"], ["y1", "y2"]);
    assert.equal(canMatch(["A", "C"], ["B", "D"], h, { bothGroups: true }), false, "C and D still remember the 4");
    h = fight(h, "s4", ["C", "D"], ["z1", "z2"]);
    h = fight(h, "s5", ["C", "D"], ["w1", "w2"]);
    assert.equal(canMatch(["A", "C"], ["B", "D"], h, { bothGroups: true }), true);
});

test("SAME 4 ACCOUNTS: an unresolved session blocks it too; leaving before the fight does not record it", () => {
    const unresolved = [{ sessionId: "s1", teamA: ["A", "B"], teamB: ["C", "D"] }];
    assert.equal(canMatch(["A", "C"], ["B", "D"], {}, { bothGroups: true, unresolved }), false);
    const h = fight({}, "s1", ["A", "B"], ["C", "D"], OUTCOMES.LEFT_BEFORE_FIGHT);
    assert.equal(canMatch(["A", "C"], ["B", "D"], h, { bothGroups: true }), true);
});

test("4 friends rotating as GROUPS are now blocked after the first fight; as solos only manual review sees it", () => {
    const splits = [[["p1", "p2"], ["p3", "p4"]], [["p1", "p3"], ["p2", "p4"]], [["p1", "p4"], ["p2", "p3"]]];
    let h = {}, played = 0;
    for (let round = 0; round < 6; round++) {
        const [t1, t2] = splits[round % 3];
        if (canMatch(t1, t2, h, { bothGroups: true })) {
            h = fight(h, "r" + round, t1, t2);
            played++;
        }
    }
    assert.equal(played, 1);
    // the same rotation with solo-formed teams is not blocked by the same-4 rule, but every repeat is flagged
    const h1 = fight({}, "r0", ["p1", "p2"], ["p3", "p4"]);
    const s = { sessionId: "r1", teamA: ["p1", "p3"], teamB: ["p2", "p4"], soloPairs: [["p1", "p3"]] };
    assert.equal(canMatch(s.teamA, s.teamB, h1), true);
    assert.deepEqual(moderationFlags(h1, s).map((f) => f.type), ["same-four-accounts-repeat"]);
});

test("defaults are the user's answers", () => {
    assert.equal(DEFAULTS.historyLength, 2);
    assert.equal(DEFAULTS.rule, "exactTeam", "shared player is a server switch, OFF by default");
    assert.equal(DEFAULTS.lift, "bothSides");
    assert.equal(canFormGroup("D", "B"), true);
    assert.equal(canFormGroup("D", "A"), false);
});

test("MODERATION flags: same 4 accounts repeated and same IP, never stored and never a block", () => {
    const h = fight({}, "s1", ["A", "B"], ["C", "D"]);
    const s2 = { sessionId: "s2", teamA: ["A", "D"], teamB: ["B", "C"], soloPairs: [["B", "C"]] };
    const flags = moderationFlags(h, s2);
    assert.deepEqual(flags, [{ type: "same-four-accounts-repeat", accounts: ["A", "B", "C", "D"], sessionId: "s2", previous: "s1" }]);
    assert.deepEqual(moderationFlags({}, s2), [], "no history: no flag");
    const ips = { A: "1.1.1.1", B: "1.1.1.1", C: "2.2.2.2", D: "3.3.3.3" };
    const types = moderationFlags({}, s2, undefined, (id) => ips[id]).map((f) => f.type + ":" + f.accounts.join(","));
    assert.deepEqual(types, ["same-ip-opposite-sides:A,B"]);
    const ips2 = { A: "9", B: "8", C: "8", D: "7" };
    assert.deepEqual(moderationFlags({}, s2, undefined, (id) => ips2[id]).map((f) => f.type), ["same-ip-solo-team"]);
    assert.ok(!JSON.stringify(moderationFlags(h, s2, undefined, (id) => ips[id])).includes("1.1.1.1"), "IPs never returned");
    // missing IPs never match each other
    assert.deepEqual(moderationFlags({}, s2, undefined, () => undefined), []);
    // flags do not block anything
    assert.equal(canMatch(s2.teamA, s2.teamB, h), true);
});

test("not enough people: quick match is SUGGESTED after 5 minutes, the block never relaxes", () => {
    assert.equal(shouldSuggestQuickMatch(299), false);
    assert.equal(shouldSuggestQuickMatch(300), true);
    assert.throws(() => shouldSuggestQuickMatch(-1));
    const h = fight({}, "s1", A, B);
    // however long they wait, A and B are not matched
    assert.equal(planMatches([{ id: "tA", accounts: A }, { id: "tB", accounts: B }], h, { eloOk: () => true }).matches.length, 0);
});
