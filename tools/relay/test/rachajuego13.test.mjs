// Part rachajuego13: the ranked win streak in the Worker (TAGTEAM_API.md section 12) and "only the same build plays
// together" (game.build = the commit). No network; synthetic secrets; the fakes of fakes.mjs / mmfakes.mjs.
import test from "node:test";
import assert from "node:assert/strict";
import { setup } from "./fakes.mjs";
import { accOf, fourSearching, mmSetup } from "./mmfakes.mjs";
import { readWinStreak } from "../src/mm.js";
import { buildOf, streakOf } from "../src/util.js";

const B1 = "05e5e3b8aa".padEnd(40, "1"), B2 = "05e5e3b8aa".padEnd(40, "2");
const TABLE = { enabled: true, steps: [{ from: 3, mult: 1.05 }, { from: 4, mult: 1.1 }, { from: 5, mult: 1.15 }, { from: 6, mult: 1.2 }, { from: 7, mult: 1.25 }, { from: 8, mult: 1.3 }, { from: 9, mult: 1.4 }, { from: 10, mult: 1.5 }] };

test("rachajuego13 helpers: build = 7..40 hex (else none); streak in hundredths; the table checked like the backend", () => {
    assert.equal(buildOf({ build: B1.toUpperCase() }), B1);
    assert.equal(buildOf({ build: "dev" }), "");
    assert.equal(buildOf({}), "");
    assert.deepEqual(streakOf({ winStreak: 4, winStreakMult: 1.1 }), { n: 4, m: 110 });
    assert.deepEqual(streakOf({ winStreak: 2, winStreakMult: 1 }), { n: 2, m: 100 });
    assert.equal(streakOf({ winStreak: null }), null, "an older backend: nothing");
    assert.deepEqual(readWinStreak(TABLE).steps[1], [4, 110]);
    assert.equal(readWinStreak({ enabled: true, steps: [{ from: 4, mult: 1.1 }, { from: 3, mult: 1.2 }] }), null, "from must rise");
    assert.equal(readWinStreak({ enabled: true, steps: [{ from: 3, mult: 1.2 }, { from: 4, mult: 1.1 }] }), null, "mult never falls");
    assert.equal(readWinStreak(undefined), null);
});

test("rachajuego13 lobby: the same version with another build is refused (build_mismatch); two games without a build still meet; version_too_old from the panel's minimum", async () => {
    const h = setup();
    const w0 = await h.connect(true);
    await h.hello(w0, 0, { build: B1 });
    assert.equal(w0.last("welcome").slot, 0);
    const w1 = await h.connect();
    await h.hello(w1, 1, { build: B2 });
    assert.equal(w1.last("error").code, "build_mismatch");
    const w2 = await h.connect();
    await h.hello(w2, 2); // an older game (no build) against a creator with one
    assert.equal(w2.last("error").code, "build_mismatch");
    const w3 = await h.connect();
    await h.hello(w3, 3, { build: B1 });
    assert.equal(w3.last("welcome").slot, 1, "the same build enters");
    // two older games (no build): as before
    const g = setup();
    const a = await g.connect(true);
    await g.hello(a, 0);
    const b = await g.connect();
    await g.hello(b, 1);
    assert.equal(b.last("welcome").slot, 1);
    // the panel's minimum: an older version is refused before anything else
    const m = setup();
    m.be.status.minGameVersion = "0.1.40";
    const old = await m.connect(true);
    await m.hello(old, 0, { version: "0.1.39", build: B1 });
    assert.deepEqual(old.last("error"), { t: "error", code: "version_too_old", minGameVersion: "0.1.40" });
});

test("rachajuego13 matchmaker: different builds never share a queue; a group needs the same build (party_version); the Hub refuses an old version", async () => {
    const h = mmSetup();
    const ws = [];
    for (const [i, b] of [[0, B1], [1, B1], [2, B1], [3, B2]]) { const w = await h.player(i, { game: { build: b } }); ws.push(w); await h.search(w, "quick"); }
    assert.ok(ws.every((w) => !w.last("found")), "3 + 1: no match");
    const w4 = await h.player(4, { game: { build: B1 } });
    await h.search(w4, "quick");
    assert.ok([ws[0], ws[1], ws[2], w4].every((w) => w.last("found")), "4 of the same build: found");
    assert.equal(ws[3].last("found"), undefined);
    await h.acceptAll([ws[0], ws[1], ws[2], w4]);
    const noBuild = await h.enter(ws[0]); // the room keeps the queue's build: a copy without it is refused, its pass kept
    assert.equal(noBuild.last("error").code, "build_mismatch");
    const mws = [];
    for (const w of [ws[0], ws[1], ws[2], w4]) mws.push(await h.enter(w, { game: { build: B1 } }));
    mws.sort((x, y) => x.slot - y.slot);
    for (const w of mws) await h.rmsg(w, { t: "ready", cand: h.cands(w.slot), nat: { symmetric: false } });
    assert.ok(mws.every((w) => w.last("start")), "the room takes the queue's build");
    // the Hub with the panel's minimum
    const g = mmSetup();
    g.be.status.minGameVersion = "0.1.40";
    const o = await g.player(0, { game: { version: "0.1.39" } });
    assert.equal(o.last("error").code, "version_too_old");
});

test("rachajuego13 group: the partner with another build cannot search with the leader", async () => {
    const h = mmSetup();
    const a = await h.player(0, { game: { build: B1 } });
    const b = await h.player(1, { game: { build: B2 } });
    await h.msg(a, { t: "party", op: "create" });
    const code = a.last("party")?.code;
    if (!code) return assert.fail("no party code: " + JSON.stringify(a.sent.slice(-3)));
    await h.msg(b, { t: "party", op: "join", code });
    assert.equal(a.last("party").members.length, 2);
    await h.search(a, "quick");
    assert.equal(a.last("error").code, "party_version");
});

test("rachajuego13 streak: welcome me + Ranked > Rules table, no extra backend call; start.streak with the 4 (only to copies with caps streak); a rematch updates it from the match ingest's answer", async () => {
    const h = mmSetup();
    h.be.mmConfig = { winStreak: TABLE };
    [[0, 4, 1.1], [1, 0, 1], [2, 9, 1.4], [3, 2, 1]].forEach(([i, n, m]) => h.points(i, 1000 + i * 10, { winStreak: n, winStreakMult: m }));
    const ws = await fourSearching(h, "ranked");
    const wel = ws[0].last("welcome");
    assert.equal(wel.me.winStreak, 4);
    assert.equal(wel.me.winStreakMult, 1.1);
    assert.deepEqual(wel.cfg.winStreak.steps[0], [3, 105]);
    assert.equal(wel.cfg.winStreak.on, true);
    const calls = h.be.profileCalls;
    await h.acceptAll(ws);
    // the copies enter declaring "streak" (slot 3 does not: an older game)
    const mws = [];
    for (const w of ws) {
        const mt = w.last("matched");
        const id = mt.url.split("/").pop();
        const r = h.room(`mm:${id}`);
        const sock = (await r.m.fetch(new Request("https://match/join", { headers: { upgrade: "websocket", "x-tt-code": `mm:${id}`, "cf-connecting-ip": `198.51.100.${20 + mt.slot}` } }))).server;
        sock.slot = mt.slot; sock.room = r; sock.i = w.i;
        await r.m.webSocketMessage(sock, JSON.stringify({ t: "hello", p: 1, pass: mt.pass, caps: mt.slot === 3 ? ["mm"] : ["mm", "streak"], game: { version: "0.1.0", fp: "ab".repeat(16) } }));
        mws.push(sock);
    }
    mws.sort((x, y) => x.slot - y.slot);
    for (const w of mws) await h.rmsg(w, { t: "ready", cand: h.cands(w.slot), nat: { symmetric: false } });
    assert.equal(h.be.profileCalls, calls, "the room asks the backend nothing for the streaks");
    const st = mws[0].last("start");
    const byAcc = Object.fromEntries(mws.map((w) => [w.slot, w.i]));
    const want = (i) => ({ 0: [4, 110], 1: [0, 100], 2: [9, 140], 3: [2, 100] })[i];
    assert.deepEqual(st.streak, [0, 1, 2, 3].map((k) => want(byAcc[k])));
    assert.equal(mws[3].last("start").streak, undefined, "a copy without caps streak gets none");
    // fight 1: team 0 wins; the backend answers the streaks after it
    h.be.matchAnswer = (body) => ({ players: body.players.map((p) => {
        const i = byAcc[p.slot], before = want(i)[0], won = p.team === 0;
        return { accountId: p.accountId, pointsDelta: won ? 30 : -30, winStreakBefore: before, winStreakAfter: won ? before + 1 : 0, winStreakMult: won && before + 1 >= 3 ? [1, 1, 1, 1.05, 1.1, 1.15, 1.2, 1.25, 1.3, 1.4, 1.5][Math.min(before + 1, 10)] : 1 };
    }) });
    await h.links(mws);
    await h.rmsg(mws[0], h.fight(1));
    for (const w of mws) await h.rmsg(w, h.result(1, 0));
    await h.advance(2000);
    const up = mws[1].last("streak");
    assert.ok(up, "the streak message came");
    assert.equal(up.n, 1);
    const after = [0, 1, 2, 3].map((k) => {
        const [n0] = want(byAcc[k]);
        const won = k < 2;
        return won ? [n0 + 1, n0 + 1 >= 3 ? Math.round([1, 1, 1, 1.05, 1.1, 1.15, 1.2, 1.25, 1.3, 1.4, 1.5][Math.min(n0 + 1, 10)] * 100) : 100] : [0, 100];
    });
    assert.deepEqual(up.streak, after);
    assert.equal(mws[3].last("streak"), undefined, "not to the copy without the cap");
    // fight 2 comes with the new streaks in nothing else: the next start-of-fight is the select of the same session
    // a duplicate answer (no streak fields): nothing is sent
    h.be.matchAnswer = () => ({ duplicate: true });
    const before2 = mws[1].all("streak").length;
    await h.rmsg(mws[0], h.fight(2));
    for (const w of mws) await h.rmsg(w, h.result(2, 1));
    await h.advance(2000);
    assert.equal(mws[1].all("streak").length, before2);
});

test("rachajuego13 streak in a code lobby: from the one profile read per account at the hello (the rank's)", async () => {
    const h = setup();
    h.be.mmProfile = (body) => ({ accounts: body.accounts.map((a) => ({ accountId: a, ok: true, points: 1000, rank: "C", winStreak: 5, winStreakMult: 1.15 })) });
    const ws = [];
    ws.push(await h.connect(true));
    await h.msg(ws[0], { t: "hello", p: 1, token: "token-player-0-xxxxxxxx", caps: ["streak"], game: { version: "0.1.0", fp: "ab".repeat(16) } });
    for (let i = 1; i < 4; i++) { ws.push(await h.connect()); await h.msg(ws[i], { t: "hello", p: 1, token: `token-player-${i}-xxxxxxxx`, caps: ["streak"], game: { version: "0.1.0", fp: "ab".repeat(16) } }); }
    for (let i = 0; i < 4; i++) await h.ready(ws[i], i, i === 0 ? { cfg: { rules: 7, delay: 2 } } : {});
    assert.deepEqual(ws[2].last("start").streak, [[5, 115], [5, 115], [5, 115], [5, 115]]);
});

test("rachajuego13 the connection error on a player's side reaches the backend: a ranked fight with a result = leftAtFrame + exit disconnect; without a result = an abandon penalty", async () => {
    const h = mmSetup();
    h.be.mmConfig = {};
    const ws = await fourSearching(h, "ranked");
    await h.acceptAll(ws);
    const mws = await h.enterAll(ws);
    await h.links(mws);
    await h.rmsg(mws[0], h.fight(1));
    // slot 2's connection dies (no leave message); the other copies give its fighter to the CPU from frame 700
    mws[2].closed = { code: 1006 };
    await mws[2].room.m.webSocketClose(mws[2], 1006, "");
    for (const w of [mws[0], mws[1], mws[3]]) await h.rmsg(w, h.result(1, 0, { 2: 700 }));
    await h.advance(2000);
    const mi = h.ingest("/tagteam/ingest/match")[0].body;
    assert.equal(mi.players[2].leftAtFrame, 700);
    assert.equal(mi.players[2].exit, "disconnect");
    assert.equal(mi.winnerTeam, 0);
    // another room: the fight ends without a result (only one team's copies report) after slot 3 dropped and never came back
    const g = mmSetup();
    g.be.mmConfig = {};
    const ws2 = await fourSearching(g, "ranked");
    await g.acceptAll(ws2);
    const m2 = await g.enterAll(ws2);
    await g.links(m2);
    await g.rmsg(m2[0], g.fight(1));
    for (const k of [2, 3]) { m2[k].closed = { code: 1006 }; await m2[k].room.m.webSocketClose(m2[k], 1006, ""); }
    await g.advance(61_000); // the 60 s to come back: gone
    await g.rmsg(m2[0], g.result(1, 0, { 2: 800, 3: 800 }));
    await g.rmsg(m2[1], g.result(1, 1, { 2: 800, 3: 800 }));
    await g.advance(61_000);
    const pen = g.be.penalties.filter((x) => x.kind === "abandon");
    const mi2 = g.ingest("/tagteam/ingest/match").at(-1)?.body;
    assert.equal(mi2.winnerTeam, -1, "no result");
    assert.deepEqual(pen.map((x) => x.accountId).sort(), [2, 3].map((k) => m2[k]).map((w) => accOf(ws2.find((x) => x.last("matched").slot === w.slot).i)).sort());
});

// ---------- (part rachajuego13, C) a room nobody watches: the emitter holds the feed (caps "feedq") ----------
async function quietRoom(h, caps = ["feedq"], watchersAtStart = 0) {
    const ws = [];
    for (let i = 0; i < 4 + watchersAtStart; i++) {
        ws.push(await h.connect(i === 0));
        await h.msg(ws[i], { t: "hello", p: 1, token: `token-player-${i}-xxxxxxxx`, caps, game: { version: "0.1.0", fp: "ab".repeat(16) } });
    }
    if (watchersAtStart) await h.msg(ws[0], { t: "seat", from: 3, to: 5 }); // place 3 watches (to a free place), the room plays H H H E
    for (let i = 0; i < 3; i++) await h.ready(ws[i], i, i === 0 ? (watchersAtStart ? { cfg: { free: "HHHE", teams: "AABB", rules: "c7" } } : { cfg: { rules: 7, delay: 2 } }) : {});
    if (!watchersAtStart) await h.ready(ws[3], 3);
    return ws;
}
const feedQ = (b, n, e) => JSON.stringify({ t: "feed", b, n, d: "QUJD", ...(e ? { e: 1 } : {}) });

test("rachajuego13 quiet feed: nobody watching = start.feed.live false; a late spectator turns it live (feedPace), unwatch quiet again; a batch's last message (e) closes a storage row; an older emitter: as before", async () => {
    const h = setup();
    const w = await quietRoom(h);
    assert.equal(h.m.s.phase, "started");
    assert.deepEqual(w[0].last("start").feed, { next: 0, live: false }, "nobody waits in the room: quiet");
    // a batch of 3 messages (the held minute), its last one marked: one row, so a sleep loses nothing
    for (let i = 0; i < 3; i++) await h.m.webSocketMessage(w[0], feedQ(i * 240, 240, i === 2));
    assert.equal((await h.ctx.storage.list({ prefix: "fd:" })).size, 1, "the batch's end wrote its row");
    assert.equal(h.m.s.feedNext, 720);
    // a spectator comes and watches: the backlog, and the emitter is told to go live
    const sp = await h.connect();
    await h.msg(sp, { t: "hello", p: 1, token: "token-player-5-xxxxxxxx", caps: ["feedq"], game: { version: "0.1.0", fp: "ab".repeat(16) } });
    h.c.t += 11_000;
    await h.msg(sp, { t: "watch" });
    assert.equal(sp.all("feedBulk").flatMap((m) => m.items).length, 3);
    assert.deepEqual(w[0].last("feedPace"), { t: "feedPace", live: true });
    // what the emitter held comes at once, contiguous: the spectator gets it as live feed
    await h.m.webSocketMessage(w[0], feedQ(720, 100, true));
    assert.equal(sp.last("feed").b, 720);
    await h.msg(sp, { t: "unwatch" });
    assert.deepEqual(w[0].last("feedPace"), { t: "feedPace", live: false });
    assert.equal(w[0].all("feedPace").length, 2, "told only on a change");
    // watching again, then the spectator's socket closes: quiet
    h.c.t += 11_000;
    await h.msg(sp, { t: "watch" });
    assert.equal(w[0].last("feedPace").live, true);
    sp.closed = { code: 1006 };
    await h.m.webSocketClose(sp, 1006, "");
    assert.equal(w[0].last("feedPace").live, false);
    // an older emitter (no caps feedq): start.feed as before, never a feedPace
    const g = setup();
    const o = await quietRoom(g, []);
    assert.deepEqual(o[0].last("start").feed, { next: 0 });
    const sp2 = await g.connect();
    await g.msg(sp2, { t: "hello", p: 1, token: "token-player-5-xxxxxxxx", game: { version: "0.1.0", fp: "ab".repeat(16) } });
    await g.msg(sp2, { t: "watch" });
    assert.equal(o[0].all("feedPace").length, 0);
});

test("rachajuego13 quiet feed: someone waiting in the room at the start = live from the start", async () => {
    const h = setup();
    const w = await quietRoom(h, ["feedq"], 1);
    assert.equal(h.m.s.phase, "started");
    assert.deepEqual(w[0].last("start").feed, { next: 0, live: true });
    assert.ok(w[3].last("feedStart"), "the one in the room follows it");
});