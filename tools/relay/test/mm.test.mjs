// Part W1: the matchmaker's pure rules (mm.js). No network, no clock.
import test from "node:test";
import assert from "node:assert/strict";
import { MM_DEFAULTS, estRttMs, letterFor, nextStepAt, planQuick, planRanked, rankedSplits, readConfig, roundGeo, windowAt } from "../src/mm.js";

const T0 = 1_000_000;
const tk = (id, accs, pts, o = {}) => ({ id, joinedAt: o.at ?? T0, seq: o.seq ?? 0, accounts: accs, points: Object.fromEntries(accs.map((a, k) => [a, Array.isArray(pts) ? pts[k] : pts])), geo: o.geo ?? {}, rankPref: o.rank ?? "similar", capMs: o.cap ?? null });
const ctx = (o = {}) => ({ now: o.now ?? T0, cfg: readConfig(o.cfg ?? null), hist: o.hist ?? {}, unresolved: [], incompat: o.incompat ?? new Set() });

test("W1 config: the approved defaults (window 500/1000/1500/2240/4480/none at 0/10/20/30/60/120 s), overridable and checked", () => {
    const c = readConfig(null);
    assert.deepEqual(c.windows, [[0, 500], [10, 1000], [20, 1500], [30, 2240], [60, 4480], [120, null]]);
    assert.deepEqual([c.acceptS, c.maxFights, c.connMs.best, c.connMs.good], [10, 3, 150, 250]);
    assert.equal(c.missLimit, undefined, "no accept-miss rule (owner, 2026-11-27)");
    assert.deepEqual([windowAt(c.windows, 0), windowAt(c.windows, 9.9), windowAt(c.windows, 10), windowAt(c.windows, 45), windowAt(c.windows, 120)], [500, 500, 1000, 2240, Infinity]);
    assert.equal(nextStepAt(c.windows, T0, T0), T0 + 10_000);
    assert.equal(nextStepAt(c.windows, T0, T0 + 65_000), T0 + 120_000);
    assert.equal(nextStepAt(c.windows, T0, T0 + 130_000), null, "unlimited: no more alarms");
    const o = readConfig({ matchmaking: { windows: [[0, 300], [5, null]], acceptS: 15, rankedEnabled: false, maxFights: 99, ranks: { C: 10, B: 5, A: 1, S: 0 } } });
    assert.deepEqual(o.windows, [[0, 300], [5, null]]);
    assert.equal(o.acceptS, 15);
    assert.equal(o.rankedEnabled, false);
    assert.equal(o.maxFights, 3, "out of range: default kept");
    assert.deepEqual(o.ranks, MM_DEFAULTS.ranks, "thresholds not in order: default kept");
    assert.deepEqual(readConfig({ windows: [[5, 100]] }).windows, MM_DEFAULTS.windows, "a window must start at 0 s");
    // the real backend's shape (B8, bto-back eda40be): window objects, its own names, ranks beside the block
    const b8 = readConfig({ matchmaking: { windows: [{ afterS: 0, maxDiff: 400 }, { afterS: 15, maxDiff: null }], acceptMissLimit: 4, acceptMissCooldownS: 600, maxFightsPerMatch: 2 }, ranks: { C: 3000, B: 5000, A: 7000, S: 9000, zMinPoints: 1, zTopN: 20 } });
    assert.deepEqual([b8.windows, b8.missLimit, b8.maxFights, b8.ranks.C], [[[0, 400], [15, null]], undefined, 2, 3000], "the backend's accept-miss fields are ignored");
});

test("W1 letter by points (P6: also under 5 ranked games, starting at D); Z only from the backend", () => {
    const r = MM_DEFAULTS.ranks;
    assert.deepEqual([1000, 3240, 5480, 7720, 9960, 20000].map((p) => letterFor(p, r, null)), ["D", "C", "B", "A", "S", "S"]);
    assert.equal(letterFor(15000, r, "Z"), "Z");
});

test("W1 latency estimate: Cloudflare's location rounded to 1 degree, 20 ms + 0.02 ms/km (own model)", () => {
    const ba = roundGeo("-34.6", "-58.4"), scl = roundGeo(-33.4, -70.6), mia = roundGeo(25.8, -80.2);
    assert.deepEqual(ba, { lat: -35, lon: -58 });
    assert.equal(roundGeo("x", 1), null);
    assert.ok(estRttMs(ba, scl) > 35 && estRttMs(ba, scl) < 50);
    assert.ok(estRttMs(ba, mia) > 140 && estRttMs(ba, mia) < 170);
    assert.equal(estRttMs(ba, null), null);
});

test("W1 ranked splits: 4 solos = (1st + 4th) vs (2nd + 3rd), then the others by smaller difference; a history that blocks the first tries the next", () => {
    const pts = { a: 4000, b: 3000, c: 2000, d: 1000 };
    const units = Object.keys(pts).map((k) => ({ accounts: [k] }));
    const sp = rankedSplits(units, (x) => pts[x]);
    assert.deepEqual(sp[0], [["a", "d"], ["b", "c"]]);
    assert.deepEqual(sp[1], [["a", "c"], ["b", "d"]]);
    // planner: accounts are ids of the history module ([A-Za-z0-9_-])
    const ids = ["p4", "p3", "p2", "p1"], P = [4000, 3000, 2000, 1000];
    const tickets = ids.map((id, k) => tk("t" + k, [id], P[k], { rank: "any" }));
    assert.deepEqual(planRanked(tickets, ctx())[0].teams, [["p4", "p1"], ["p3", "p2"]]);
    // p4 remembers the team p3+p2 as its last rivals: the next split
    const hist = { opponents: { p4: { entries: [{ team: ["p2", "p3"], sessionId: "s1", at: 1 }] } } };
    assert.deepEqual(planRanked(tickets, ctx({ hist }))[0].teams, [["p4", "p2"], ["p3", "p1"]]);
});

test("W1 ranked window: the ticket that waited LEAST decides; spread of the 4 at most 2 x window; 'higher' prefers stronger rivals", () => {
    // groups 1000+1000 vs 1600+1600: difference 600
    const g1 = tk("g1", ["a1", "a2"], 1000, { at: T0 - 60_000 }), g2 = tk("g2", ["b1", "b2"], 1600, { at: T0 });
    assert.equal(planRanked([g1, g2], ctx()).length, 0, "the newcomer's window (500) decides, not the oldest's");
    assert.equal(planRanked([g1, g2], ctx({ now: T0 + 10_000 })).length, 1);
    // solos 1000, 1000, 1000, 2100: the spread of the 4 (1100) is over 2 x 500 at 0 s
    const s = ["s1", "s2", "s3", "s4"].map((id, k) => tk(id, [id], [1000, 1000, 1000, 2100][k], { seq: k }));
    assert.equal(planRanked(s, ctx()).length, 0, "spread 1100 > 1000");
    // "higher": among equal differences, rivals that average at least its own team come first
    const h = [tk("x", ["x"], 2000, { rank: "higher", seq: 0 }), tk("y", ["y"], 2000, { seq: 1 }), tk("z", ["z"], 2000, { seq: 2 }), tk("w", ["w"], 2000, { seq: 3 })];
    assert.equal(planRanked(h, ctx()).length, 1);
});

test("W1 quick planner: order of arrival, a group stays together, connection choice and incompatible pairs respected", () => {
    const t = [tk("q1", ["a"], 9000, { seq: 1 }), tk("q2", ["b", "c"], 1000, { seq: 2 }), tk("q3", ["d"], 100, { seq: 3 }), tk("q4", ["e"], 5000, { seq: 4 })];
    const m = planQuick(t, ctx());
    assert.equal(m.length, 1);
    assert.deepEqual(m[0].tickets, ["q1", "q2", "q3"]);
    assert.deepEqual(m[0].teams, [["b", "c"], ["a", "d"]]);
    const inc = planQuick(t, ctx({ incompat: new Set(["a|d"]) }));
    assert.deepEqual(inc[0].tickets, ["q1", "q2", "q4"], "a and d are kept apart: the next one in order");
    const far = [tk("f1", ["a"], 1, { geo: { a: { lat: -35, lon: -58 } }, cap: 150, seq: 1 }), tk("f2", ["b"], 1, { geo: { b: { lat: 40, lon: -4 } }, seq: 2 }), tk("f3", ["c"], 1, { seq: 3 }), tk("f4", ["d"], 1, { seq: 4 })];
    assert.equal(planQuick(far, ctx()).length, 0, "Madrid is too far for the one who chose 'very good'");
});
