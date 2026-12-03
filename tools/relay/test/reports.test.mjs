// (part reportes13) A player reports another player of the same session: "report" -> "reportAck", checked by the Worker
// (only people of THIS session, accounts only, one per reported one per fight, caps per hour / session), sent to the
// backend through the session's outbox as source "player" (PROTOCOL.md section 19). No network: fakes.mjs.
import test from "node:test";
import assert from "node:assert/strict";
import { setup } from "./fakes.mjs";
import { LIMITS, REPORT_REASONS } from "../src/match.js";

const fight = (n = 1) => ({ t: "fight", n, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s })) });
const result = (n) => ({
    t: "result", n, hash: "9f".repeat(16),
    r: { winnerTeam: 0, durationSec: 312, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s, leftAtFrame: null })) },
});
const reps = (h) => h.be.ingest.filter((x) => x.path === "/tagteam/ingest/report" && x.body.source === "player");
const acc = (h, k) => h.m.s.players[k].accountId;

test("report: the reported one of this session goes to the backend as source player, with the fight's id and no IP / pc / nick", async () => {
    const h = setup();
    const ws = await h.four(["203.0.113.10", "203.0.113.11", "203.0.113.12", "203.0.113.13"]);
    await h.msg(ws[0], fight(1));
    for (const k of [0, 1, 2, 3]) await h.msg(ws[k], result(1));
    await h.msg(ws[0], { t: "report", slot: 3, why: "toxic" });
    assert.deepEqual(ws[0].last("reportAck"), { t: "reportAck", slot: 3, ok: true });
    for (const k of [1, 2, 3]) assert.equal(ws[k].last("reportAck"), undefined, "nobody else hears of it");
    await h.advance(1);
    const r = reps(h);
    assert.equal(r.length, 1);
    const b = r[0].body;
    assert.equal(b.reporterId, acc(h, 0));
    assert.equal(b.targetId, acc(h, 3));
    assert.equal(b.reason, "toxic");
    assert.equal(b.matchId, `${h.m.s.sessionId}-1`);
    assert.match(b.dedupeKey, /^[A-Za-z0-9_:.-]{1,128}$/);
    assert.match(b.matchId, /^[A-Za-z0-9_-]{8,64}$/, "the backend's MATCH_ID_RE");
    assert.ok(b.text.length <= 40 && /fight 1/.test(b.text));
    const text = JSON.stringify(b);
    for (const ip of ["203.0.113.10", "203.0.113.13"]) assert.ok(!text.includes(ip), "no IP");
    assert.ok(!text.includes("P0") && !text.includes("P3"), "no nicks");
    assert.deepEqual(Object.keys(b).sort(), ["dedupeKey", "matchId", "reason", "reporterId", "source", "targetId", "text"]);
});

test("report: bad messages, himself, an empty place, the 'leave' category", async () => {
    const h = setup();
    const ws = await h.four();
    await h.msg(ws[1], { t: "report", slot: 1, why: "toxic" });
    assert.equal(ws[1].last("reportAck").code, "self");
    await h.msg(ws[1], { t: "report", slot: 9, why: "toxic" });
    assert.deepEqual(ws[1].last("reportAck"), { t: "reportAck", slot: -1, ok: false, code: "bad_report" });
    await h.msg(ws[1], { t: "report", slot: 2, why: "leave" });
    assert.equal(ws[1].last("reportAck").code, "bad_report", "leave is the game's own");
    await h.msg(ws[1], { t: "report", slot: 2, why: "TOXIC" });
    assert.equal(ws[1].last("reportAck").code, "bad_report");
    await h.msg(ws[1], { t: "report", slot: "2", why: "toxic" });
    assert.equal(ws[1].last("reportAck").code, "bad_report");
    await h.msg(ws[1], { t: "report", slot: 5, why: "toxic" });
    assert.equal(ws[1].last("reportAck").code, "not_here", "a place nobody sits in");
    assert.ok(!ws[1].closed, "a refused report never closes the connection");
    await h.advance(60_000);
    assert.equal(reps(h).length, 0);
    assert.deepEqual([...REPORT_REASONS].sort(), ["cheat", "other", "toxic"]);
});

test("report: one per reported one per fight; a new fight allows another; the hourly cap drops the excess", async () => {
    const h = setup();
    const ws = await h.four();
    await h.msg(ws[0], fight(1));
    await h.msg(ws[0], { t: "report", slot: 1, why: "cheat" });
    assert.equal(ws[0].last("reportAck").ok, true);
    await h.msg(ws[0], { t: "report", slot: 1, why: "toxic" });
    assert.equal(ws[0].last("reportAck").code, "dup", "another category does not make it a new report");
    await h.msg(ws[0], { t: "report", slot: 2, why: "other" });
    assert.equal(ws[0].last("reportAck").ok, true);
    for (const k of [0, 1, 2, 3]) await h.msg(ws[k], result(1));
    await h.msg(ws[0], fight(2));
    await h.msg(ws[0], { t: "report", slot: 1, why: "cheat" });
    assert.equal(ws[0].last("reportAck").ok, true, "fight 2: a new one");
    assert.equal(LIMITS.REPORT_PER_HOUR, 3);
    await h.msg(ws[0], { t: "report", slot: 3, why: "cheat" });
    assert.equal(ws[0].last("reportAck").code, "limit", "a 4th in the hour is dropped");
    await h.advance(1);
    assert.equal(reps(h).length, 3);
    // another reporter is not counted with him
    await h.msg(ws[1], { t: "report", slot: 0, why: "toxic" });
    assert.equal(ws[1].last("reportAck").ok, true);
    // an hour later he may again (rolling hour), still one per reported one per fight
    await h.advance(LIMITS.REPORT_WINDOW_MS + 1);
    await h.msg(ws[0], { t: "report", slot: 3, why: "cheat" });
    assert.equal(ws[0].last("reportAck").ok, true);
    await h.msg(ws[0], { t: "report", slot: 1, why: "cheat" });
    assert.equal(ws[0].last("reportAck").code, "dup");
});

test("report: the session cap; the outbox retries with backoff when the backend fails, and is idempotent", async () => {
    const h = setup();
    const ws = await h.four();
    let sent = 0;
    for (let n = 1; n <= 6; n++) {
        await h.msg(ws[0], fight(n));
        for (const k of [1, 2, 3]) {
            await h.msg(ws[0], { t: "report", slot: k, why: "other" });
            if (ws[0].last("reportAck").ok) sent++;
        }
        for (const k of [0, 1, 2, 3]) await h.msg(ws[k], result(n));
        await h.advance(LIMITS.REPORT_WINDOW_MS + 1);
    }
    assert.equal(sent, LIMITS.REPORT_PER_SESSION, "never more than the session's cap");
    assert.equal(ws[0].last("reportAck").code, "limit");
    assert.equal(reps(h).length, LIMITS.REPORT_PER_SESSION);

    const g = setup();
    const w = await g.four();
    g.be.ingestFail = [503, 503];
    await g.msg(w[2], { t: "report", slot: 0, why: "toxic" });
    assert.equal(w[2].last("reportAck").ok, true, "accepted: the outbox carries it");
    await g.advance(1);
    assert.equal(g.be.ingest.length, 1, "first try failed");
    await g.advance(4000);
    assert.equal(g.be.ingest.length, 1, "no retry before the backoff (5 s)");
    await g.advance(60_000);
    const tries = g.be.ingest.filter((x) => x.path === "/tagteam/ingest/report");
    assert.equal(tries.length, 3);
    assert.equal(tries[2].status, 200);
    assert.ok(tries.every((x) => x.body.dedupeKey === tries[0].body.dedupeKey), "the same idempotent key every time");
    assert.equal(tries[0].body.matchId, undefined, "in the room before any fight: no fight id");
    assert.match(tries[0].body.text, /room/);
    await g.advance(3600_000);
    assert.equal(g.be.ingest.filter((x) => x.path === "/tagteam/ingest/report").length, 3, "nothing more once delivered");
});

test("report: guests can neither report nor be reported (no account); a spectator cannot report", async () => {
    const h = setup();
    const ws = await h.four();
    h.m.s.players[3].guest = true; h.m.s.players[3].accountId = null; // (as a guest's place)
    await h.msg(ws[0], { t: "report", slot: 3, why: "toxic" });
    assert.equal(ws[0].last("reportAck").code, "no_account");
    await h.msg(ws[3], { t: "report", slot: 0, why: "toxic" });
    assert.equal(ws[3].last("reportAck").code, "no_account");
    await h.advance(60_000);
    assert.equal(reps(h).length, 0);
    // a common spectator (place 4..7, not the leader): read-only, as every other message of his
    const s = setup();
    const w = [await s.connect(true)];
    await s.hello(w[0], 0);
    for (let i = 1; i < 5; i++) { w.push(await s.connect(false, `203.0.113.${30 + i}`)); await s.hello(w[i], i); }
    const spec = w.find((x) => x.last("welcome")?.slot >= LIMITS.PLAY_PLACES);
    assert.ok(spec, "the 5th person watches");
    await s.msg(spec, { t: "report", slot: 0, why: "toxic" });
    assert.equal(spec.last("error").code, "spectator_readonly");
    assert.equal(spec.last("reportAck"), undefined);
});

test("report: without a backend (a test Worker) nothing is queued", async () => {
    const h = setup({ TAGTEAM_BACKEND_URL: "" });
    h.m.s = { phase: "lobby", players: [{ accountId: "a".repeat(24) }, { accountId: "b".repeat(24) }] };
    const ws = { sent: [], send(x) { this.sent.push(JSON.parse(x)); } };
    await h.m.onReport(ws, 0, { slot: 1, why: "toxic" });
    assert.equal(ws.sent[0].code, "unavailable");
});
