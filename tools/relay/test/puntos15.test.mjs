// Part puntos15: the ranked points of each fight to the game ("points" after the match ingest) and the surrender's
// preview (POST /tagteam/ingest/surrender-preview, sent to the copy that surrenders before its socket closes).
// No network; synthetic secrets; the fakes of fakes.mjs / mmfakes.mjs.
import test from "node:test";
import assert from "node:assert/strict";
import { accOf, fourSearching, mmSetup } from "./mmfakes.mjs";
import { pointsMessage, previewMessage } from "../src/points.js";

// the 4 copies enter with caps (the game of today declares "zeni"; an older one none of these)
async function enterAll(h, hubWss, caps = ["mm", "zeni"]) {
    const mws = [];
    for (const w of hubWss) {
        const mt = w.last("matched");
        const id = mt.url.split("/").pop();
        const r = h.room(`mm:${id}`);
        const req = new Request("https://match/join", { headers: { upgrade: "websocket", "x-tt-code": `mm:${id}`, "cf-connecting-ip": `198.51.100.${20 + mt.slot}` } });
        const ws = (await r.m.fetch(req)).server;
        ws.slot = mt.slot;
        ws.room = r;
        ws.acc = accOf(w.i);
        await r.m.webSocketMessage(ws, JSON.stringify({ t: "hello", p: 1, pass: mt.pass, caps, game: { version: "0.1.0", fp: "ab".repeat(16) } }));
        mws.push(ws);
    }
    mws.sort((a, b) => a.slot - b.slot);
    for (const w of mws) await h.rmsg(w, { t: "ready", cand: h.cands(w.slot), nat: { symmetric: false } });
    return mws;
}

// a backend that answers the match ingest with points (+280 / -280) and the preview (-280 from 5000)
function withPoints(h, o = {}) {
    h.be.matchAnswer = (body) => o.answer ? o.answer(body) : ({
        status: "applied", matchId: body.matchId, pointsApplied: true, skippedReason: null,
        players: body.players.map((p) => ({ accountId: p.accountId, pointsDelta: p.team === body.winnerTeam && p.exit !== "surrender" ? 280 : -280, pointsAfter: p.team === body.winnerTeam && p.exit !== "surrender" ? 5280 : 4720 })),
        zeniApplied: true, zeni: body.players.map((p) => ({ accountId: p.accountId, delta: 40, capLost: 0, balanceAfter: 140, breakdown: { loss: 40 } })),
    });
    const inner = h.be.fetch;
    h.be.previews = [];
    h.be.fetch = async (url, init = {}) => {
        const u = new URL(url);
        if (u.pathname === "/tagteam/ingest/surrender-preview") {
            const body = JSON.parse(init.body);
            h.be.previews.push({ body, key: init.headers?.["x-tagteam-key"] });
            if (o.preview === 404) return new Response(JSON.stringify({ statusCode: 404 }), { status: 404 });
            if (o.preview === 0) throw new TypeError("network");
            return new Response(JSON.stringify({ applied: true, accountId: body.accountId, pointsBefore: 5000, pointsDelta: -280, pointsAfter: 4720 }), { status: 200 });
        }
        return inner(url, init);
    };
}

async function rankedRoom(h, caps) {
    h.be.mmConfig = {};
    const ws = await fourSearching(h, "ranked");
    await h.acceptAll(ws);
    const mws = await enterAll(h, ws, caps);
    await h.links(mws);
    await h.rmsg(mws[0], h.fight(1));
    return mws;
}

test("puntos15 pointsMessage / previewMessage: own entry only, ranked only, applied:false says why, numbers checked", () => {
    const A = "aa".repeat(12), B = "bb".repeat(12);
    const json = { status: "applied", pointsApplied: true, players: [{ accountId: A, pointsDelta: 280, pointsAfter: 5280 }, { accountId: B, pointsDelta: -280, pointsAfter: 4720 }] };
    assert.deepEqual(pointsMessage(2, { mode: "ranked" }, json, A.toUpperCase()), { t: "points", n: 2, applied: true, delta: 280, after: 5280 });
    assert.deepEqual(pointsMessage(1, { mode: "ranked" }, json, B), { t: "points", n: 1, applied: true, delta: -280, after: 4720 });
    assert.equal(pointsMessage(1, { mode: "casual" }, json, A), null, "quick / lobby: no points");
    assert.equal(pointsMessage(1, { mode: "ranked" }, { status: "duplicate" }, A), null);
    assert.equal(pointsMessage(1, { mode: "ranked" }, json, "cc".repeat(12)), null);
    assert.equal(pointsMessage(1, { mode: "ranked" }, { ...json, players: [{ accountId: A, pointsDelta: 1.5, pointsAfter: 2 }] }, A), null);
    assert.deepEqual(pointsMessage(3, { mode: "ranked" }, { pointsApplied: false, skippedReason: "no_result" }, A), { t: "points", n: 3, applied: false, reason: "no_result" });
    assert.deepEqual(pointsMessage(3, { mode: "ranked" }, { pointsApplied: false, skippedReason: "<b>" }, A).reason, "skipped");
    assert.deepEqual(previewMessage(1, { applied: true, accountId: A, pointsBefore: 5000, pointsDelta: -280, pointsAfter: 4720 }, A),
        { t: "points", n: 1, preview: true, applied: true, delta: -280, after: 4720, before: 5000 });
    assert.equal(previewMessage(1, { applied: true, accountId: A, pointsBefore: 5000, pointsDelta: -280, pointsAfter: 4700 }, A), null, "before + delta = after");
    assert.equal(previewMessage(1, { applied: true, accountId: B, pointsBefore: 5000, pointsDelta: -280, pointsAfter: 4720 }, A), null, "another account");
    assert.equal(previewMessage(1, { applied: false, accountId: A, reason: "dev_account" }, A), null);
});

test("puntos15 ranked: each copy gets ITS points of the fight after the ingest (with the Zeni); a copy without zeni gets nothing", async () => {
    const h = mmSetup();
    withPoints(h);
    const mws = await rankedRoom(h);
    for (const w of mws) await h.rmsg(w, h.result(1, 0));
    await h.advance(1000);
    for (const w of mws) {
        const p = w.last("points");
        assert.ok(p, `slot ${w.slot} got its points`);
        assert.deepEqual(p, { t: "points", n: 1, applied: true, delta: w.slot < 2 ? 280 : -280, after: w.slot < 2 ? 5280 : 4720 });
        assert.equal(w.all("points").length, 1);
    }
    const h2 = mmSetup();
    withPoints(h2);
    const m2 = await rankedRoom(h2, ["mm"]);
    for (const w of m2) await h2.rmsg(w, h2.result(1, 0));
    await h2.advance(1000);
    assert.ok(m2.every((w) => !w.last("points")), "an older game: no message");
});

test("puntos15 quick: no points message", async () => {
    const h = mmSetup();
    withPoints(h, { answer: (body) => ({ status: "applied", matchId: body.matchId, pointsApplied: false, skippedReason: "casual", players: [] }) });
    h.be.mmConfig = {};
    const ws = await fourSearching(h, "quick");
    await h.acceptAll(ws);
    const mws = await enterAll(h, ws);
    await h.links(mws);
    await h.rmsg(mws[0], h.fight(1));
    for (const w of mws) await h.rmsg(w, h.result(1, 0));
    await h.advance(1000);
    assert.ok(mws.every((w) => !w.last("points")));
});

test("puntos15 surrender: the copy that surrenders gets the backend's preview BEFORE its socket closes; the others get the real one later", async () => {
    const h = mmSetup();
    withPoints(h);
    const mws = await rankedRoom(h);
    await h.rmsg(mws[2], { t: "leave", frame: 500, why: 3 });
    const pv = mws[2].last("points");
    assert.deepEqual(pv, { t: "points", n: 1, preview: true, applied: true, delta: -280, after: 4720, before: 5000 });
    const order = mws[2].sent.map((x) => (typeof x === "string" ? JSON.parse(x).t : x.t));
    assert.ok(mws[2].closed, "closed after it");
    assert.equal(h.be.previews.length, 1);
    const pb = h.be.previews[0].body;
    assert.equal(pb.mode, "ranked");
    assert.equal(pb.accountId, mws[2].acc);
    assert.deepEqual(pb.players.map((p) => p.team), [0, 0, 1, 1]);
    assert.equal(pb.fightIndex, 1);
    assert.ok(typeof pb.sessionId === "string");
    assert.ok(!JSON.stringify(mws.map((w) => w.sent)).includes("x-tagteam-key"));
    assert.ok(order.includes("points"));
    for (const w of mws.filter((x) => x.slot !== 2)) assert.equal(w.last("points"), undefined, "nobody else gets the preview");
    for (const w of [mws[0], mws[1], mws[3]]) await h.rmsg(w, h.result(1, 0, { 2: 500 }));
    await h.advance(1000);
    assert.equal(h.ingest("/tagteam/ingest/match")[0].body.players[2].exit, "surrender");
    assert.equal(mws[2].all("points").length, 1, "the one who left: only the preview (it is gone)");
    assert.deepEqual(mws[0].last("points"), { t: "points", n: 1, applied: true, delta: 280, after: 5280 });
});

test("puntos15 surrender: an older backend (404), no answer, a plain leave (why 2 / 4), a quick room: no preview, the leave works as before", async () => {
    for (const preview of [404, 0]) {
        const h = mmSetup();
        withPoints(h, { preview });
        const mws = await rankedRoom(h);
        await h.rmsg(mws[2], { t: "leave", frame: 500, why: 3 });
        assert.equal(mws[2].last("points"), undefined);
        assert.ok(mws[2].closed);
        assert.equal(h.be.previews.length, 1);
    }
    for (const why of [2, 4]) {
        const h = mmSetup();
        withPoints(h);
        const mws = await rankedRoom(h);
        await h.rmsg(mws[1], { t: "leave", frame: 500, why });
        assert.equal(h.be.previews.length, 0, `why ${why}: no preview`);
        assert.ok(mws[1].closed);
    }
    const h = mmSetup();
    withPoints(h);
    h.be.mmConfig = {};
    const ws = await fourSearching(h, "quick");
    await h.acceptAll(ws);
    const mws = await enterAll(h, ws);
    await h.links(mws);
    await h.rmsg(mws[0], h.fight(1));
    await h.rmsg(mws[3], { t: "leave", frame: 500, why: 3 });
    assert.equal(h.be.previews.length, 0, "quick: no points, no preview");
});

test("puntos15 start.ranks: the 4 rank letters of the Hub's profiles, by the room's slot, ranked only, to copies with caps streak", async () => {
    const h = mmSetup();
    const letters = ["B", null, "Z", "C"];
    letters.forEach((r, i) => h.points(i, 1000 + i, { rank: r }));
    h.be.mmConfig = {};
    const ws = await fourSearching(h, "ranked");
    await h.acceptAll(ws);
    const mws = await enterAll(h, ws, ["mm", "zeni", "streak"]);
    const st = mws[0].last("start");
    const want = [0, 1, 2, 3].map((k) => letters[ws.find((w) => w.last("matched").slot === k).i]);
    assert.deepEqual(st.ranks, want);
    assert.ok(mws.every((w) => JSON.stringify(w.last("start").ranks) === JSON.stringify(want)), "the same list to every copy");
    const old = mmSetup();
    letters.forEach((r, i) => old.points(i, 1000 + i, { rank: r }));
    old.be.mmConfig = {};
    const ow = await fourSearching(old, "ranked");
    await old.acceptAll(ow);
    const om = await enterAll(old, ow, ["mm", "zeni"]);
    assert.equal(om[0].last("start").ranks, undefined, "an older game (no caps streak): none");
    const q = mmSetup();
    letters.forEach((r, i) => q.points(i, 1000 + i, { rank: r }));
    q.be.mmConfig = {};
    const qw = await fourSearching(q, "quick");
    await q.acceptAll(qw);
    const qm = await enterAll(q, qw, ["mm", "zeni", "streak"]);
    assert.equal(qm[0].last("start").ranks, undefined, "quick: no ranks");
});
