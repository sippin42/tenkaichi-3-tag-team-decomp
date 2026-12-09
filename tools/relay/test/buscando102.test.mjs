// Part buscando102: how many are searching. queueCounts (the online menu) and searchFill (the search page's four boxes),
// only to a game that says caps "qc"; a game without it (1.0.1) gets nothing new. No network; synthetic secrets.
import test from "node:test";
import assert from "node:assert/strict";
import { accOf, mmSetup, tokOf } from "./mmfakes.mjs";
import { couldMeet, fillOf, MM_DEFAULTS } from "../src/mm.js";
import { QC_LIMITS } from "../src/hub.js";

const GAME = { version: "0.1.0", fp: "ab".repeat(16) };
// a copy that asks for the counts (the new game: caps ["mm","qc"])
async function qp(h, i, o = {}) {
    const ws = await h.connect(o.geo ?? "ba");
    await h.msg(ws, { t: "hello", p: 1, token: tokOf(i), caps: o.caps ?? ["mm", "qc"], game: { ...GAME, ...(o.game ?? {}) } });
    ws.i = i;
    return ws;
}
const later = (h, ms = QC_LIMITS.MIN_MS + 100) => { h.c.t += ms; };
const fills = (ws) => ws.all("searchFill").map((m) => m.n);
const counts = (ws) => ws.all("queueCounts").map((m) => `${m.ranked}/${m.quick}`);

test("buscando102: a game without caps qc (1.0.1) gets nothing new; welcome.qc only to the one that asked", async () => {
    const h = mmSetup();
    const old = await h.player(0); // caps ["mm"], as 1.0.1
    const neu = await qp(h, 1);
    assert.equal(old.last("welcome").qc, undefined);
    assert.equal(neu.last("welcome").qc, true);
    for (const i of [2, 3]) { const w = await h.player(i); await h.search(w, "quick"); }
    await h.search(old, "quick");
    await h.hub.qWait;
    assert.equal(old.all("queueCounts").length + old.all("searchFill").length, 0, "1.0.1: nothing new");
    assert.ok(neu.all("queueCounts").length >= 1);
});

test("buscando102: queueCounts in the menu = the accounts searching in the queues of this copy (version, fp, build), only when it changes, at most 1 per second", async () => {
    // the deferred push waits for the test (as a real timer would), then the clock has moved by its time
    let release = null;
    const h = mmSetup({ __testQSleep: (ms) => new Promise((r) => { release = () => { h.c.t += ms; release = null; r(); }; }) });
    const me = await qp(h, 0);
    assert.deepEqual(counts(me), ["0/0"], "the first value right after the welcome");    const a = await h.player(1); await h.search(a, "quick", { nm: "on" });
    const b = await h.player(2); await h.search(b, "quick", { nm: "off" });
    const c = await h.player(3); await h.search(c, "ranked");
    // another version: a queue this copy never meets
    const d = await h.player(4, { game: { version: "0.0.9" } }); await h.search(d, "quick");
    assert.deepEqual(counts(me), ["0/0"], "inside the second: held back");
    assert.ok(release, "one deferred push waiting (in memory)");
    // the deferred push: no alarm set, nothing written to storage
    const st = h.hubCtx.storage, calls = [];
    for (const k of ["setAlarm", "put", "delete"]) { const f = st[k].bind(st); st[k] = (...x) => { calls.push(k); return f(...x); }; }
    release();
    await h.hub.qWait;
    assert.deepEqual(calls, [], "no alarm, no storage write");    assert.deepEqual(counts(me), ["0/0", "1/2"], "one message with the value now (the other version not counted)");
    later(h);
    await h.msg(b, { t: "cancel" });
    assert.deepEqual(counts(me), ["0/0", "1/2", "1/1"]);
    later(h);
    await h.msg(a, { t: "friends" }); // nothing changed: nothing sent
    await h.msg(c, { t: "friends" });
    await h.hub.alarm();
    assert.equal(me.all("queueCounts").length, 3);
    assert.ok(!JSON.stringify(me.sent).includes(accOf(1)), "no account ids");
});

test("buscando102: searchFill, quick: own box from the start, +1 per player who could play with him, empties on cancel, never 4 without a Match found", async () => {
    const h = mmSetup();
    const me = await qp(h, 0);
    later(h);
    await h.search(me, "quick");
    assert.deepEqual(fills(me), [1]);
    const others = [];
    for (const i of [1, 2]) {
        later(h);
        const w = await qp(h, i); later(h);
        await h.search(w, "quick");
        others.push(w);
    }
    await h.hub.qWait;
    assert.deepEqual(fills(me), [1, 2, 3]);
    assert.deepEqual(fills(others[1]), [3]);
    later(h);
    await h.msg(others[0], { t: "cancel" });
    assert.deepEqual(fills(me), [1, 2, 3, 2], "the one who left empties a box");
    later(h);
    const w3 = await qp(h, 3); later(h);
    await h.search(w3, "quick");
    later(h);
    const w4 = await qp(h, 4); later(h);
    await h.search(w4, "quick");
    await h.hub.qWait;
    assert.ok(me.last("found"), "the 4th = Match found");
    assert.ok(fills(me).every((n) => n <= 3), "never 4 boxes in a searchFill");
    // in the Match found: nothing; back in the menu after it: queueCounts again
    const n = me.sent.length;
    await h.msg(me, { t: "decline", key: me.last("found").key });
    assert.ok(me.sent.slice(n).some((m) => m.t === "queueCounts"), "back in the menu: the count told again");
    // the others went back to the queue with their time: their boxes again (1 + 2 = 3 of them still searching)
    await h.hub.qWait;
    assert.equal(w4.last("requeued")?.reason ?? w4.last("dropped")?.reason, "other_not_accepted");
    assert.equal(w4.last("searchFill").n, 3);
});

test("buscando102: searchFill, quick: New mechanics On never counts Off (Any counts both); a group fills 2 of its own", async () => {
    const h = mmSetup();
    const me = await qp(h, 0);
    later(h); await h.search(me, "quick", { nm: "on" });
    const off = await qp(h, 1); later(h); await h.search(off, "quick", { nm: "off" });
    await h.hub.qWait;
    assert.deepEqual(fills(me), [1], "On and Off never play together");
    const any = await qp(h, 2); later(h); await h.search(any, "quick", { nm: "any" });
    await h.hub.qWait;
    assert.deepEqual(fills(me), [1, 2]);
    assert.equal(any.last("searchFill").n, 3, "Any could play with both");
    // a group of 2 friends: its 2 boxes from the start
    const g = mmSetup();
    const lead = await qp(g, 5), mate = await qp(g, 6);
    await g.msg(lead, { t: "party", op: "create" });
    await g.msg(mate, { t: "party", op: "join", code: lead.last("party").code });
    later(g); await g.search(lead, "quick");
    await g.hub.qWait;
    assert.equal(lead.last("searchFill").n, 2);
    assert.equal(mate.last("searchFill").n, 2, "both members see it");
});

test("buscando102: searchFill, ranked: the points window decides who counts, and widens with time (the existing window alarms, no new one)", async () => {
    const h = mmSetup();
    h.points(0, 1000); h.points(1, 2600); h.points(2, 1100);
    const me = await qp(h, 0);
    later(h); await h.search(me, "ranked");
    const far = await qp(h, 1); later(h); await h.search(far, "ranked");
    await h.hub.qWait;
    assert.deepEqual(fills(me), [1], "1600 points apart: more than 2 x 500");
    await h.advance(21_000); // window 1500 at 20 s: 2 x 1500 >= 1600
    assert.deepEqual(fills(me), [1, 2]);
    const near = await qp(h, 2); later(h); await h.search(near, "ranked");
    await h.hub.qWait;
    assert.deepEqual(fills(me), [1, 2, 3]);
});

test("buscando102: couldMeet / fillOf (pure): connection, incompatible pairs, groups' history, the cap of 3, the scan cap", () => {
    const cfg = structuredClone(MM_DEFAULTS), now = 100_000;
    const T = (id, accs, o = {}) => ({ id, joinedAt: now, seq: 1, accounts: accs, rankPref: "similar", capMs: null, nm: "any",
        points: Object.fromEntries(accs.map((a) => [a, o.points ?? 1000])), geo: Object.fromEntries(accs.map((a) => [a, o.geo ?? null])), ...o.t });
    const ctx = { now, cfg, incompat: new Set(), hist: {}, unresolved: [] };
    const a = T("a", ["x1"]), b = T("b", ["x2"]);
    assert.equal(couldMeet(a, b, ctx, "quick"), true);
    assert.equal(couldMeet(a, b, { ...ctx, incompat: new Set(["x1|x2"]) }, "quick"), false, "an incompatible pair");
    const far = T("c", ["x3"], { geo: { lat: 40, lon: -4 }, t: { capMs: 150 } });
    const near = T("d", ["x4"], { geo: { lat: -35, lon: -58 } });
    assert.equal(couldMeet(far, near, ctx, "quick"), false, "Very good connection: Madrid - Buenos Aires is too far");
    assert.equal(couldMeet(a, T("e", ["x1"]), ctx, "quick"), false, "the same account");
    // two groups that just played each other: not again (history, bothGroups)
    const id = (n) => n.toString(16).padStart(24, "0");
    const g1 = T("g1", [id(1), id(2)]), g2 = T("g2", [id(3), id(4)]);
    const hist = { opponents: { [id(1)]: { entries: [{ sessionId: "cf-1", team: [id(3), id(4)], at: now - 1000, four: [id(1), id(2), id(3), id(4)].sort().join("|") }] } } };
    assert.equal(couldMeet(g1, g2, ctx, "ranked"), true);
    assert.equal(couldMeet(g1, g2, { ...ctx, hist }, "ranked"), false, "the same teams again: blocked");
    // the cap of 3 and the scan cap
    const many = Array.from({ length: 10 }, (_, k) => T("s" + k, ["y" + k]));
    assert.equal(fillOf(many[0], many, ctx, "quick"), 3);
    assert.equal(fillOf(many[0], many, ctx, "quick", 1), 2, "only 1 other looked at");
    assert.equal(fillOf(g1, [g1, g2], ctx, "ranked"), 3, "a group and a group: 4 -> shown 3 until Match found");
});
