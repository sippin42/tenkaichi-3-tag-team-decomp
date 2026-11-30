// The Match Durable Object driven message by message with fake sockets, clock, backend and TURN API.
import test from "node:test";
import assert from "node:assert/strict";
import { setup, FAKE } from "./fakes.mjs";
import { LIMITS, decideRoute, judge, linkQuality, validResult, validSummary } from "../src/match.js";

const result = (n, winnerTeam = 0, extra = {}) => ({
    t: "result", n, hash: "9f".repeat(16),
    r: { winnerTeam, durationSec: 312, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s, leftAtFrame: null })), summary: { kills: 3 }, ...extra },
});
const fight = (n = 1) => ({ t: "fight", n, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s })) });
const linksOk = (me, d = 30, t = 90) => ({ t: "links", links: [0, 1, 2, 3].filter((k) => k !== me).map((k) => ({ peer: k, direct: { ok: true, p50: d, loss: 0 }, turn: { ok: true, p50: t, loss: 0 } })) });
const statsOf = (me, route = "direct") => [0, 1, 2, 3].filter((k) => k !== me).map((k) => ({ peer: k, route, p50: 30 + me + k, p90: 40, loss: 0.5, secDirect: route === "direct" ? 300 : 0, secTurn: route === "turn" ? 300 : 0, switches: 0 }));

test("lobby by code: creator = slot 0, then slots in arrival order; welcome carries code, rejoin secret, TURN credentials", async () => {
    const h = setup();
    const w0 = await h.connect(true);
    await h.hello(w0, 0);
    const wel = w0.last("welcome");
    assert.equal(wel.slot, 0);
    assert.equal(wel.code, "AB2CD");
    assert.match(wel.rejoin, /^[0-9a-f]{32}$/);
    assert.equal(wel.turn.username, "u1");
    assert.deepEqual(wel.turn.urls, ["turn:turn.cloudflare.com:3478?transport=udp"]); // UDP only (TCP/TLS out of v1)
    const ws = [w0];
    for (let i = 1; i < 4; i++) { ws.push(await h.connect()); await h.hello(ws[i], i); }
    assert.deepEqual(ws.map((w) => w.last("welcome").slot), [0, 1, 2, 3]);
    assert.equal(new Set(ws.map((w) => w.last("welcome").turn.username)).size, 4, "one TURN credential per player");
    assert.equal(h.be.turnCalls, 4);
    assert.equal(w0.last("roster").players.length, 4);
});

test("sala llena (part randsel): 4 play + 4 watch; a ninth person is refused with 'full'", async () => {
    const h = setup();
    const ws = [await h.connect(true)];
    await h.hello(ws[0], 0);
    for (let i = 1; i < 8; i++) { ws.push(await h.connect()); await h.hello(ws[i], i); }
    assert.equal(ws[4].last("welcome").slot, 4, "the fifth watches");
    assert.equal(ws[7].last("welcome").players.find((p) => p.slot === 7).role, "watch");
    const w9 = await h.connect();
    await h.hello(w9, 8);
    assert.equal(w9.last("error").code, "full");
    assert.ok(w9.closed);
});

test("same game version and same disc fingerprint for the 4: otherwise a clear refusal", async () => {
    const h = setup();
    const w0 = await h.connect(true);
    await h.hello(w0, 0);
    const w1 = await h.connect();
    await h.hello(w1, 1, { version: "0.1.1" });
    assert.deepEqual(w1.last("error"), { t: "error", code: "version_mismatch", need: "0.1.0" });
    const w2 = await h.connect();
    await h.hello(w2, 2, { fp: "cd".repeat(16) });
    assert.equal(w2.last("error").code, "disc_mismatch");
    const w3 = await h.connect();
    await h.hello(w3, 3, { version: "0.0.9" });
    assert.deepEqual(w3.last("error"), { t: "error", code: "version_too_old", minGameVersion: "0.1.0" });
});

test("a joiner cannot take a code whose creator has not said hello; a bad token is refused; same account twice refused", async () => {
    const h = setup();
    await h.connect(true);
    const early = await h.connect();
    await h.hello(early, 1);
    assert.equal(early.last("error").code, "no_lobby");
    const h2 = setup();
    const w0 = await h2.connect(true);
    await h2.hello(w0, "not-a-real-token-xxxxxxxx");
    assert.equal(w0.last("error").code, "bad_session");
    const h3 = setup();
    const a = await h3.connect(true);
    await h3.hello(a, 0);
    const b = await h3.connect();
    await h3.hello(b, 0);
    assert.equal(b.last("error").code, "already_in");
});

test("start: same T0 for all, 'in X ms' plus server time, session key, candidates (LAN address only behind the same router)", async () => {
    const h = setup();
    const ws = await h.four(["203.0.113.10", "203.0.113.10", "203.0.113.11", "203.0.113.12"]);
    const starts = ws.map((w) => w.last("start"));
    assert.ok(starts.every(Boolean));
    assert.equal(new Set(starts.map((s) => s.t0)).size, 1);
    assert.equal(starts[0].t0In, LIMITS.PUNCH_DELAY_MS);
    assert.equal(starts[0].t0 - starts[0].serverTime, starts[0].t0In);
    assert.equal(new Set(starts.map((s) => s.key)).size, 1);
    assert.match(starts[0].key, /^[0-9a-f]{32}$/);
    assert.match(starts[0].sid32, /^[0-9a-f]{8}$/);
    assert.deepEqual(starts[1].cfg, { rules: 7, delay: 2 }, "slot 0 imposes the configuration");
    const p0to1 = starts[0].peers.find((p) => p.slot === 1);
    assert.deepEqual(p0to1.cand.map((c) => c.k), ["host", "srflx", "relay"], "same public IP: LAN address shared");
    const p0to2 = starts[0].peers.find((p) => p.slot === 2);
    assert.deepEqual(p0to2.cand.map((c) => c.k), ["srflx", "relay"], "different routers: no LAN address");
    assert.equal(p0to2.try, "direct");
    assert.equal(p0to2.mode, "b");
    // nobody sees another player's account id
    assert.ok(!JSON.stringify(ws.map((w) => w.sent)).includes(h.be.accounts.get("token-player-1-xxxxxxxx").accountId));
});

test("route per link: direct unless TURN is better by more than 10 ms or 2 points of loss; both ends' worst view", () => {
    const L = (a, b) => ({ rep: { 0: a, 1: b } });
    const ok = (p50, loss = 0) => ({ ok: true, p50, loss });
    const no = { ok: false };
    assert.equal(decideRoute(L({ direct: ok(30), turn: ok(90) }, { direct: ok(35), turn: ok(88) })).route, "direct");
    assert.equal(decideRoute(L({ direct: ok(95), turn: ok(80) }, { direct: ok(90), turn: ok(82) })).route, "turn");
    assert.equal(decideRoute(L({ direct: ok(88), turn: ok(80) }, { direct: ok(85), turn: ok(82) })).route, "direct", "within the 10 ms margin");
    assert.equal(decideRoute(L({ direct: ok(30, 5), turn: ok(80, 0) }, { direct: ok(30, 1), turn: ok(80, 1) })).route, "turn", "loss");
    assert.equal(decideRoute(L({ direct: no, turn: ok(80) }, { direct: ok(30), turn: ok(82) })).route, "turn");
    assert.equal(decideRoute(L({ direct: ok(30), turn: no }, { direct: ok(30), turn: no })).route, "direct");
    assert.equal(decideRoute(L({ direct: no, turn: no }, { direct: ok(30), turn: no })).route, "failed");
    assert.equal(decideRoute(L({ direct: ok(30), turn: ok(90) }, { direct: ok(30), turn: ok(90) }), true).route, "turn", "solo-TURN");
});

test("links: each link decided when both ends report; one failed link gets one more punch round, then the session aborts", async () => {
    const h = setup();
    const ws = await h.four();
    await h.msg(ws[0], linksOk(0));
    assert.equal(ws[0].all("route").length, 0);
    await h.msg(ws[1], linksOk(1));
    assert.deepEqual(ws[0].last("route"), { t: "route", peer: 1, route: "direct", mode: "b", relayOf: 0 });
    assert.equal(ws[1].last("route").peer, 0);
    await h.msg(ws[2], linksOk(2, 120, 90)); // 2 sees direct at 120 ms: TURN wins on 0-2, 1-2
    await h.msg(ws[3], { t: "links", links: [{ peer: 0, direct: { ok: true, p50: 20 }, turn: { ok: true, p50: 90 } }, { peer: 1, direct: { ok: true, p50: 20 }, turn: { ok: true, p50: 90 } }, { peer: 2, direct: { ok: false }, turn: { ok: false } }] });
    assert.equal(ws[0].all("route").find((r) => r.peer === 2).route, "turn");
    // link 2-3 failed both ways: a new punch round for both ends, straight to TURN
    const p2 = ws[2].last("punch"), p3 = ws[3].last("punch");
    assert.ok(p2 && p3);
    assert.equal(p2.t0, p3.t0);
    assert.equal(p2.peers[0].slot, 3);
    assert.equal(p2.peers[0].try, "turn");
    await h.msg(ws[2], { t: "links", links: [{ peer: 3, direct: { ok: false }, turn: { ok: false } }] });
    await h.msg(ws[3], { t: "links", links: [{ peer: 2, direct: { ok: false }, turn: { ok: false } }] });
    for (const w of ws) assert.deepEqual(w.last("closed"), { t: "closed", reason: "link_failed", slots: [2, 3] });
});

test("solo-TURN switch from the backend: only relay candidates, both sides relayed (mode a), route forced to TURN", async () => {
    const h = setup();
    h.be.status.turnOnly = true;
    const ws = await h.four();
    const st = ws[0].last("start");
    assert.equal(st.turnOnly, true);
    for (const p of st.peers) {
        assert.deepEqual(p.cand.map((c) => c.k), ["relay"]);
        assert.equal(p.mode, "a");
        assert.equal(p.try, "turn");
    }
    await h.msg(ws[0], linksOk(0));
    await h.msg(ws[1], linksOk(1));
    assert.equal(ws[0].last("route").route, "turn");
});

test("'hide my IP' of one player: only that player's links are relayed both ways", async () => {
    const h = setup();
    const ws = [await h.connect(true, "203.0.113.20")];
    await h.hello(ws[0], 0);
    for (let i = 1; i < 4; i++) { ws.push(await h.connect(false, `203.0.113.${20 + i}`)); await h.hello(ws[i], i); }
    for (let i = 0; i < 4; i++) await h.ready(ws[i], i, i === 3 ? { hideIp: true } : {});
    const st = ws[0].last("start");
    assert.deepEqual(st.peers.find((p) => p.slot === 3).cand.map((c) => c.k), ["relay"]);
    assert.deepEqual(st.peers.find((p) => p.slot === 1).cand.map((c) => c.k), ["srflx", "relay"]);
    assert.ok(!JSON.stringify(ws.slice(0, 3).map((w) => w.sent)).includes("198.51.100.13"), "player 3's public address never sent");
});

test("maintenance and Tag Team off refuse new players with the backend's message", async () => {
    const h = setup();
    h.be.status.maintenance = true;
    h.be.status.maintenanceMessage = "Volvemos en 10 minutos";
    const w = await h.connect(true);
    await h.hello(w, 0);
    assert.deepEqual(w.last("error"), { t: "error", code: "maintenance", message: "Volvemos en 10 minutos" });
    const h2 = setup();
    h2.be.status.enabled = false;
    const w2 = await h2.connect(true);
    await h2.hello(w2, 0);
    assert.equal(w2.last("error").code, "tagteam_off");
});

test("sleeping backend: 'wait' messages with growing delay, then in; after 90 s: backend_unavailable", async () => {
    const h = setup();
    h.be.statusDown = 2;
    h.be.down = 3;
    const w = await h.connect(true);
    await h.hello(w, 0);
    const waits = w.all("wait");
    assert.equal(waits.length, 5);
    assert.deepEqual(waits.map((x) => x.retryInMs), [2000, 4000, 2000, 4000, 6000]);
    assert.equal(w.last("welcome").slot, 0);
    const h2 = setup();
    h2.be.down = 1000;
    const w2 = await h2.connect(true);
    await h2.hello(w2, 0);
    assert.equal(w2.last("error").code, "backend_unavailable");
    assert.ok(h2.c.t - Date.UTC(2026, 10, 25, 21) >= LIMITS.BACKEND_WAIT_MS);
});

test("results that agree -> /ingest/match with the result, live started/ended, 6 link-quality; idempotent keys", async () => {
    const h = setup();
    const ws = await h.four();
    for (let i = 0; i < 4; i++) await h.msg(ws[i], linksOk(i));
    await h.msg(ws[0], fight(1));
    assert.equal(ws[2].last("fight").n, 1);
    await h.advance(1); // the "started" goes out while the fight runs
    for (let i = 0; i < 4; i++) await h.msg(ws[i], { ...result(1), links: statsOf(i) });
    assert.deepEqual(ws[1].last("fightDone"), { t: "fightDone", n: 1, status: "ok", reporters: 4 });
    await h.advance(1);
    const paths = h.be.ingest.map((x) => x.path);
    assert.equal(paths.filter((p) => p === "/tagteam/ingest/live").length, 2);
    assert.equal(paths.filter((p) => p === "/tagteam/ingest/link-quality").length, 6);
    const match = h.be.ingest.find((x) => x.path === "/tagteam/ingest/match").body;
    const sid = ws[0].last("welcome").sessionId;
    assert.equal(match.matchId, `${sid}-1`);
    assert.match(match.matchId, /^[A-Za-z0-9_-]{8,64}$/);
    assert.equal(match.mode, "casual");
    assert.equal(match.casualKind, "lobby");
    assert.equal(match.winnerTeam, 0);
    assert.deepEqual(match.flags, { desync: false, hashMismatch: false, resultMismatch: false });
    assert.equal(match.players.length, 4);
    assert.equal(new Set(match.players.map((p) => p.accountId)).size, 4);
    assert.equal(match.players[0].ip, "203.0.113.10");
    assert.equal(match.gameVersion, "0.1.0");
    assert.deepEqual(match.summary, { kills: 3 });
    const live = h.be.ingest.find((x) => x.body.state === "started").body;
    assert.equal(live.route, "direct");
    assert.equal(live.players.length, 4);
    const lq = h.be.ingest.filter((x) => x.path === "/tagteam/ingest/link-quality").map((x) => x.body);
    assert.ok(lq.every((x) => x.route === "direct" && x.lossPct === 0.5 && x.matchId === match.matchId));
    assert.equal(lq.find((x) => x.accountA.startsWith("a0") && x.accountB.startsWith("a3")).rttMs, 33);
    // a repeated result is ignored; no second report
    await h.msg(ws[0], result(1));
    await h.advance(60_000);
    assert.equal(h.be.ingest.filter((x) => x.path === "/tagteam/ingest/match").length, 1);
});

test("results that do not agree -> problem match: no winner, resultMismatch / hashMismatch flags, all hashes sent", async () => {
    const h = setup();
    const ws = await h.four();
    await h.msg(ws[0], fight(1));
    await h.msg(ws[0], result(1, 0));
    await h.msg(ws[1], result(1, 0));
    await h.msg(ws[2], result(1, 1)); // this copy saw team 1 win
    await h.msg(ws[3], { ...result(1, 0), hash: "aa".repeat(16) });
    assert.equal(ws[0].last("fightDone").status, "mismatch");
    await h.advance(1);
    const match = h.be.ingest.find((x) => x.path === "/tagteam/ingest/match").body;
    assert.equal(match.winnerTeam, -1);
    assert.equal(match.flags.resultMismatch, true);
    assert.equal(match.flags.hashMismatch, true);
    assert.equal(match.hashes.length, 4);
    // judge(): same content, different game hash only -> hashMismatch alone
    const r = { winnerTeam: 0, desync: false };
    const j = judge([{ slot: 0, hash: "a", contentHash: "x", r }, { slot: 1, hash: "b", contentHash: "x", r }]);
    assert.deepEqual([j.status, j.hashMismatch, j.resultMismatch], ["mismatch", true, false]);
    assert.equal(judge([{ slot: 0, hash: "a", contentHash: "x", r }]).status, "single");
});

test("a fight whose last copies never report is closed 60 s after the first result", async () => {
    const h = setup();
    const ws = await h.four();
    await h.msg(ws[0], fight(1));
    await h.msg(ws[0], result(1));
    await h.msg(ws[1], result(1));
    await h.advance(LIMITS.RESULT_WAIT_MS + 1);
    assert.equal(ws[0].last("fightDone").reporters, 2);
    assert.equal(h.be.ingest.find((x) => x.path === "/tagteam/ingest/match").body.winnerTeam, 0);
});

test("backend down for the reports: kept in storage, retried with growing waits until it answers; 4xx dropped", async () => {
    const h = setup();
    const ws = await h.four();
    await h.msg(ws[0], fight(1));
    h.be.ingestFail = [503, 502, 503]; // live started fails 3 times
    await h.advance(1);
    assert.equal(h.be.ingest.length, 1);
    assert.equal([...h.ctx.storage.data.keys()].filter((k) => k.startsWith("ob:")).length, 1, "pending report stored");
    const ob = [...h.ctx.storage.data.values()].find((v) => v.path === "/tagteam/ingest/live");
    assert.equal(ob.tries, 1);
    await h.advance(5000);
    await h.advance(10_000);
    await h.advance(20_000);
    assert.deepEqual(h.be.ingest.map((x) => x.status), [503, 502, 503, 200]);
    assert.equal([...h.ctx.storage.data.keys()].filter((k) => k.startsWith("ob:")).length, 0);
    // survives "hibernation": a new instance on the same storage keeps retrying
    h.be.ingestFail = [500];
    for (let i = 0; i < 4; i++) await h.msg(ws[i], result(1));
    h.rehydrate();
    await h.advance(60_000);
    assert.equal(h.be.ingest.filter((x) => x.path === "/tagteam/ingest/match" && x.status === 200).length, 1);
    // a 400 is not retried
    const h2 = setup();
    const w2 = await h2.four();
    h2.be.ingestFail = [400];
    await h2.msg(w2[0], fight(1));
    await h2.advance(30 * 60_000);
    assert.equal(h2.be.ingest.filter((x) => x.body.state === "started").length, 1);
});

test("a player leaves mid-fight: the others are told, a leave report goes out; the result's leftAtFrame is kept", async () => {
    const h = setup();
    const ws = await h.four();
    await h.msg(ws[0], fight(1));
    await h.msg(ws[2], { t: "leave", frame: 4321 });
    assert.ok(ws[2].closed);
    for (const k of [0, 1, 3]) assert.deepEqual(ws[k].last("peer"), { t: "peer", slot: 2, state: "left", frame: 4321 });
    const r = result(1);
    r.r.players[2].leftAtFrame = 4321;
    for (const k of [0, 1, 3]) await h.msg(ws[k], r);
    assert.equal(ws[0].last("fightDone").reporters, 3);
    await h.advance(1);
    const reps = h.be.ingest.filter((x) => x.path === "/tagteam/ingest/report");
    assert.equal(reps.length, 1, "one leave report (deduplicated)");
    assert.equal(reps[0].body.reason, "leave");
    assert.equal(reps[0].body.source, "game");
    assert.match(reps[0].body.dedupeKey, /:leave:/);
    assert.equal(h.be.ingest.find((x) => x.path === "/tagteam/ingest/match").body.players[2].leftAtFrame, 4321);
});

test("connection lost: others told 'gone'; back within 60 s with the rejoin secret = same slot, new punch round; else 'left'", async () => {
    const h = setup();
    const ws = await h.four();
    const rejoin = ws[1].last("welcome").rejoin;
    ws[1].close(1006, "net");
    await h.m.webSocketClose(ws[1], 1006, "net", false);
    assert.equal(ws[0].last("peer").state, "gone");
    await h.advance(20_000);
    const back = await h.connect(false, "203.0.113.99");
    await h.msg(back, { t: "hello", p: 1, resume: rejoin, game: { version: "0.1.0", fp: "ab".repeat(16) } });
    const wel = back.last("welcome");
    assert.equal(wel.slot, 1);
    assert.equal(wel.session.key, ws[0].last("start").key);
    assert.equal(h.be.verifyCalls, 4, "no backend call for a rejoin with the secret");
    assert.deepEqual(ws[0].last("peer"), { t: "peer", slot: 1, state: "back" });
    await h.msg(back, { t: "ready", cand: h.cands(1, "203.0.113.99") });
    const p = ws[0].last("punch");
    assert.equal(p.peers[0].slot, 1);
    assert.ok(p.peers[0].cand.some((c) => c.a.startsWith("203.0.113.99")));
    assert.equal(back.last("punch").peers.length, 3);
    // another one does not come back
    await h.m.webSocketClose(ws[3], 1006, "net", false);
    ws[3].close(1006);
    await h.advance(LIMITS.GRACE_MS + 1);
    assert.deepEqual(ws[0].last("peer"), { t: "peer", slot: 3, state: "left", frame: null });
});

test("lobby expiry frees the code; the host closing ends the session cleanly for everyone", async () => {
    const h = setup();
    const w0 = await h.connect(true);
    await h.hello(w0, 0);
    await h.advance(LIMITS.LOBBY_TTL_MS + 1);
    assert.equal(w0.last("closed").reason, "lobby_expired");
    assert.equal(h.ctx.storage.data.size, 0, "storage wiped: the code can be used again");
    const again = await h.connect(true);
    await h.hello(again, 1);
    assert.equal(again.last("welcome").slot, 0);

    const h2 = setup();
    const ws = await h2.four();
    await h2.msg(ws[2], { t: "close" });
    assert.equal(ws[2].last("error").code, "close_host_only");
    await h2.msg(ws[0], { t: "close" });
    for (const w of ws) { assert.equal(w.last("closed").reason, "host_closed"); assert.ok(w.closed); }
    const late = await h2.connect();
    await h2.hello(late, 4);
    assert.equal(late.last("error").code, "no_lobby");
    // the creator who never says hello: the empty lobby goes away
    const h3 = setup();
    await h3.connect(true);
    await h3.advance(LIMITS.AUTH_TIMEOUT_MS + LIMITS.BACKEND_WAIT_MS + 1);
    assert.equal(h3.ctx.storage.data.size, 0);
});

test("creating on a code in use answers 409 (the Worker tries another code)", async () => {
    const h = setup();
    const w0 = await h.connect(true);
    await h.hello(w0, 0);
    const r = await h.connect(true);
    assert.equal(r.status, 409);
});

test("dev guests: off with GUESTS=0 (part menus12: on by default with a backend, guests.test.mjs); with DEV_ALLOW_GUESTS=1 and no backend a session runs and reports nothing", async () => {
    const h = setup({ GUESTS: "0" });
    const w = await h.connect(true);
    await h.hello(w, "guest");
    assert.equal(w.last("error").code, "guests_disabled");
    const g = setup({ DEV_ALLOW_GUESTS: "1", TAGTEAM_BACKEND_URL: undefined, TAGTEAM_INGEST_KEY: undefined });
    const ws = [await g.connect(true)];
    await g.hello(ws[0], "guest");
    for (let i = 1; i < 4; i++) { ws.push(await g.connect()); await g.hello(ws[i], "guest"); }
    assert.ok(ws.every((x) => /^guest-\d{4}$/.test(x.last("welcome").nick)));
    for (let i = 0; i < 4; i++) await g.ready(ws[i], i);
    assert.ok(ws[3].last("start"));
    await g.msg(ws[0], fight(1));
    for (let i = 0; i < 4; i++) await g.msg(ws[i], result(1));
    await g.advance(60_000);
    assert.equal(g.be.ingest.length, 0);
    // without backend and without guests: refused
    const n = setup({ TAGTEAM_BACKEND_URL: undefined });
    const w3 = await n.connect(true);
    await n.hello(w3, 0);
    assert.equal(w3.last("error").code, "server_not_configured");
});

test("abuse limits: message size, message rate, bad candidates, unknown types, hello first", async () => {
    const h = setup();
    const w = await h.connect(true);
    await h.m.webSocketMessage(w, "x".repeat(LIMITS.MSG_MAX_BYTES + 1));
    assert.equal(w.last("error").code, "too_big");
    const h2 = setup();
    const w2 = await h2.connect(true);
    await h2.msg(w2, { t: "ready", cand: [] });
    assert.equal(w2.last("error").code, "hello_first");
    const h3 = setup();
    const w3 = await h3.connect(true);
    await h3.hello(w3, 0);
    await h3.msg(w3, { t: "ready", cand: [{ k: "host", a: "8.8.8.8:1" }] });
    assert.equal(w3.last("error").code, "bad_candidates", "a public address cannot be a LAN candidate");
    await h3.msg(w3, { t: "ready", cand: [{ k: "srflx", a: "127.0.0.1:1" }] });
    assert.equal(w3.last("error").code, "bad_candidates");
    await h3.msg(w3, { t: "nope" });
    assert.equal(w3.last("error").code, "unknown_type");
    for (let i = 0; i < LIMITS.MSG_RATE_N; i++) await h3.msg(w3, { t: "nope" });
    assert.equal(w3.last("error").code, "rate_limited");
    assert.ok(w3.closed);
});

test("TURN: credentials renewed at most every 10 min; TURN not configured = no credentials, but solo-TURN then refuses", async () => {
    const h = setup();
    const w = await h.connect(true);
    await h.hello(w, 0);
    await h.msg(w, { t: "turn" });
    assert.equal(w.last("turn").renewed, false);
    h.c.t += LIMITS.TURN_RENEW_MIN_MS + 1;
    await h.msg(w, { t: "turn" });
    assert.equal(w.last("turn").renewed, true);
    assert.equal(w.last("turn").turn.username, "u2");
    const n = setup({ TURN_KEY_ID: undefined });
    const w2 = await n.connect(true);
    await n.hello(w2, 0);
    assert.equal(w2.last("welcome").turn, null);
    const t = setup({ TURN_KEY_ID: undefined });
    t.be.status.turnOnly = true;
    const w3 = await t.connect(true);
    await t.hello(w3, 0);
    assert.equal(w3.last("error").code, "turn_unavailable");
});

test("no secret ever reaches a client", async () => {
    const h = setup();
    const ws = await h.four();
    await h.msg(ws[0], fight(1));
    for (let i = 0; i < 4; i++) await h.msg(ws[i], result(1));
    const all = JSON.stringify(ws.map((w) => w.sent));
    for (const s of [FAKE.INGEST_KEY, FAKE.TURN_ID, FAKE.TURN_TOKEN, "token-player-"]) assert.ok(!all.includes(s), s);
});

test("linkQuality(): worst p50 and loss of both views, route by time spent", () => {
    const reps = [
        { slot: 0, links: [{ peer: 1, route: "direct", p50: 30, loss: 0.2, secDirect: 200, secTurn: 100 }] },
        { slot: 1, links: [{ peer: 0, route: "turn", p50: 41.6, loss: 1, secDirect: 150, secTurn: 150 }] },
    ];
    assert.deepEqual(linkQuality(reps), [{ a: 0, b: 1, route: "direct", rttMs: 42, lossPct: 1 }]);
});

// ---- part 273b: against the real backend (bto-back 568c0bf) ----

test("273b series: only what the backend accepts (bestOf 1 or 3, game 1..3, game 1 with bestOf 1; winnerTeam optional)", () => {
    const r = (series) => validResult(result(1, 0, { series }));
    for (const s of [{ bestOf: 5, game: 1, final: true, winnerTeam: 0 }, { bestOf: 3, game: 4, final: true, winnerTeam: 0 }, { bestOf: 1, game: 2, final: true, winnerTeam: 0 },
        { bestOf: 3, game: 0, final: false }, { bestOf: 3, game: 1, final: "yes" }, { bestOf: 3, game: 1, final: true, winnerTeam: 2 }, null, [1]]) {
        assert.equal(r(s).err, "series", JSON.stringify(s));
    }
    assert.equal(r({ bestOf: 3, game: 2, final: false }).err, undefined);
    assert.deepEqual(r({ bestOf: 3, game: 2, final: false }).r.series, { bestOf: 3, game: 2, final: false });
    assert.deepEqual(r({ bestOf: 1, game: 1, final: true, winnerTeam: 1 }).r.series, { bestOf: 1, game: 1, final: true, winnerTeam: 1 });
});

test("273b summary: the backend's checkSummary rules (keys, depth 4, 200 keys, arrays 64, texts 200, 4096 UTF-8 bytes)", () => {
    const ok = (x) => validSummary(x);
    assert.ok(ok({ kills: 3, per_player: [{ dmg: 1200 }], note: "ñ".repeat(200), x: null, y: true }));
    assert.ok(ok({ a: { b: { c: { d: 1 } } } }));                // containers at depth 0..3: fine
    assert.ok(!ok({ a: { b: { c: { d: { e: 1 } } } } }));        // a container at depth 4: the backend says "demasiado profundo"
    assert.ok(!ok({ a: [[[[1]]]] }));
    assert.ok(!ok({ "bad-key": 1 }));
    assert.ok(!ok({ ["k".repeat(33)]: 1 }));
    assert.ok(!ok({ s: "x".repeat(201) }));
    assert.ok(!ok({ a: Array.from({ length: 65 }, () => 1) }));
    assert.ok(!ok(Object.fromEntries(Array.from({ length: 201 }, (_, i) => [`k${i}`, 1]))));
    assert.ok(!ok({ n: Infinity }));
    assert.ok(!ok([1, 2]));
    // 2100 characters but more than 4096 bytes in UTF-8: the old check (characters) let it through, the backend refuses it
    const big = { s: "ñ".repeat(150), t: "ñ".repeat(150), u: Array.from({ length: 60 }, () => "ñ".repeat(30)) };
    assert.ok(JSON.stringify(big).length < 4096);
    assert.ok(!ok(big));
    assert.equal(validResult(result(1, 0, { summary: { "bad-key": 1 } })).err, "summary");
});

test("273b live: a fight that ends before its 'started' was delivered sends only 'ended' (no ghost in the admin's live list)", async () => {
    const h = setup();
    const ws = await h.four();
    await h.msg(ws[0], fight(1));
    for (let i = 0; i < 4; i++) await h.msg(ws[i], result(1)); // no alarm in between: "started" still queued
    await h.advance(1);
    const live = h.be.ingest.filter((x) => x.path === "/tagteam/ingest/live").map((x) => x.body.state);
    assert.deepEqual(live, ["ended"]);
    // and in a normal fight "started" goes first, "ended" after, in queue order (not storage key order)
    const h2 = setup();
    const w2 = await h2.four();
    await h2.msg(w2[0], fight(1));
    h2.be.down = 0; h2.be.ingestFail.push(503); // the "started" fails once ...
    await h2.advance(1);
    for (let i = 0; i < 4; i++) await h2.msg(w2[i], result(1)); // ... and the fight ends while it waits for its retry
    await h2.advance(120_000);
    const order = h2.be.ingest.filter((x) => x.path === "/tagteam/ingest/live" && x.status === 200).map((x) => x.body.state);
    assert.deepEqual(order, ["ended"], "the superseded 'started' is not sent after the 'ended'");
    const ids = h2.be.ingest.filter((x) => x.status === 200).map((x) => x.path);
    assert.equal(ids[0], "/tagteam/ingest/match", "queue order: the match first");
});

test("273b outbox: a hanging backend (Render waking up) does not freeze the players; the round stops at the first retry", async () => {
    const h = setup();
    const ws = await h.four();
    await h.msg(ws[0], fight(1));
    await h.advance(1);
    for (let i = 0; i < 4; i++) await h.msg(ws[i], { ...result(1), links: statsOf(i) });
    const n0 = h.be.ingest.length; // the "started" of the fight
    let release;
    h.be.hang = new Promise((r) => { release = r; });
    h.ctx.storage.alarm = null;
    const flushing = h.m.alarm(); // POST /ingest/match now hangs
    await new Promise((r) => setImmediate(r));
    assert.equal(h.be.hung, 1);
    await h.msg(ws[0], { t: "close" }); // must not wait for the backend
    assert.equal(ws[1].last("closed").reason, "host_closed");
    h.be.ingestFail.push(503);
    release();
    h.be.hang = null;
    await flushing;
    assert.equal(h.be.ingest.length - n0, 1, "one call while the backend does not answer, not one per report");
    await h.advance(5 * 60_000);
    const paths = h.be.ingest.filter((x) => x.status === 200).map((x) => x.path);
    assert.equal(paths.filter((p) => p === "/tagteam/ingest/match").length, 1);
    assert.equal(paths.filter((p) => p === "/tagteam/ingest/link-quality").length, 6);
    assert.equal((await h.ctx.storage.list({ prefix: "ob:" })).size, 0);
});

test("273b outbox: the backend refusing the Worker's key (401) keeps the reports until the keys match again", async () => {
    const h = setup();
    const ws = await h.four();
    await h.msg(ws[0], fight(1));
    await h.advance(1);
    h.env.TAGTEAM_INGEST_KEY = "rotated-on-render-not-yet-here";
    for (let i = 0; i < 4; i++) await h.msg(ws[i], result(1));
    await h.advance(60_000);
    assert.ok(h.be.keyRejects >= 2);
    assert.ok((await h.ctx.storage.list({ prefix: "ob:" })).size >= 1);
    h.env.TAGTEAM_INGEST_KEY = FAKE.INGEST_KEY;
    await h.advance(15 * 60_000);
    assert.equal(h.be.ingest.filter((x) => x.path === "/tagteam/ingest/match").length, 1);
    assert.equal((await h.ctx.storage.list({ prefix: "ob:" })).size, 0);
});
