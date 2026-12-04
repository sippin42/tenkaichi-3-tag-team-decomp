// (part fixd13) The owner's sequence of 2026-12-03 in a code lobby: a session with 2 fights closed (a whole fight, the
// rematch, "everybody to the character select"), then the host's Triangle in the select (everybody back to the room) and
// the next session at once. Before: no manifest in the new session (its start's call came within 20 s of the last one and
// was dropped) and every fight of the next sessions refused (the room expected fight 3, the game counts from 1 again).
// Fake backend, fake clock, no network.
import test from "node:test";
import assert from "node:assert/strict";
import { setup } from "./fakes.mjs";

const CAPS = ["cosmetics", "zeni"];
const hexId = (k) => (`e${k}`).padEnd(24, "0");
const sha = (c) => c.repeat(64);
const KEY = "S".repeat(43) + "=", IV = "I".repeat(16);
const fight = (n) => ({ t: "fight", n, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s })) });
const result = (n) => ({
    t: "result", n, hash: "9f".repeat(16),
    r: { winnerTeam: 0, durationSec: 100, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s, leftAtFrame: null })) },
});
const file = (c) => ({ role: "main", sha256: sha("a"), size: 1000, sha256Cipher: sha(c), sizeCipher: 1016, alg: "AES-256-GCM", iv: IV, key: KEY, url: `/tagteam/files/c/${sha(c)}?exp=1&sig=x` });
const hat = (k) => ({ itemId: hexId(k), slug: `hat-${k}`, type: "accessory", version: 1, skin: null, accessory: { part: "head", allowChars: null, denyChars: null }, available: true, files: [file("c")] });
function wardrobe(h) {
    h.be.cosm = (body) => ({
        expiresAt: "2026-11-25T21:10:00.000Z",
        accounts: body.accountIds.map((a, k) => ({ accountId: a, ok: true, chars: { [5 + k]: { skins: {}, acc: { head: hexId(k % 3) } } } })),
        items: { [hexId(0)]: hat(0), [hexId(1)]: hat(1), [hexId(2)]: hat(2) },
    });
}
const hello = (h, w, i) => h.msg(w, { t: "hello", p: 1, token: `token-player-${i}-xxxxxxxx`, game: { version: "0.1.0", fp: "ab".repeat(16) }, caps: CAPS });
async function session(h, ws) { // the 4 ready (the host last, with the room's cfg): a session starts
    for (let i = 1; i < 4; i++) await h.ready(ws[i], i);
    await h.ready(ws[0], 0, { cfg: { rules: 7, free: "HHHH", teams: "ABAB" } });
}
async function playFight(h, ws, n) { // the game's own number n
    await h.msg(ws[0], fight(n));
    h.c.t += 5_000;
    for (let i = 0; i < 4; i++) await h.msg(ws[i], result(n));
}
async function backToRoom(h, ws) { // the host's Triangle in the select: every copy leaves with why 6 and says hello again
    for (let i = 0; i < 4; i++) await h.msg(ws[i], { t: "leave", why: 6 });
    assert.equal(h.m.s.phase, "lobby");
    const v = [];
    for (let i = 0; i < 4; i++) { v.push(await h.connect()); await hello(h, v[i], i); }
    return v;
}
const early = (w) => w.all("cosmetics").filter((m) => m.early);
const errors = (w) => w.all("error").map((e) => e.code);

test("fixd13: 2 fights closed, Triangle in the select, the next session at once: its start's manifest arrives AT ONCE (fixd13b), its fights count from 1 and are accepted, matchIds never repeat", async () => {
    const h = setup();
    wardrobe(h);
    h.be.matchAnswer = (body) => ({ ok: true, zeniApplied: true, zeni: body.players.map((p) => ({ accountId: p.accountId, delta: 100, capLost: 0, balanceAfter: 1000, breakdown: { base: 100 } })) });
    let ws = [await h.connect(true)];
    await hello(h, ws[0], 0);
    for (let i = 1; i < 4; i++) { ws.push(await h.connect()); await hello(h, ws[i], i); }
    await session(h, ws);
    assert.equal(early(ws[1]).filter((m) => m.n === 1).length, 4, "session 1: the start's manifest (fight 1)");
    h.c.t += 60_000;
    await playFight(h, ws, 1);
    assert.deepEqual(ws[1].last("fightDone"), { t: "fightDone", n: 1, status: "ok", reporters: 4 });
    h.c.t += 15_000;
    await playFight(h, ws, 2); // the rematch, ended by "everybody to the character select"
    assert.equal(ws[1].last("fightDone").n, 2);
    const callsBefore = h.be.cosmCalls.length;
    h.c.t += 4_000; // the select, Triangle: back to the room, and the host starts again, all within 20 s of the last call
    ws = await backToRoom(h, ws);
    const t0 = h.c.t;
    await session(h, ws); // (fixd13b: no wait for the 20 s; the fake sleep would move the clock)
    assert.equal(h.c.t, t0, "the start's manifest went out at once, within the 20 s of the last call");
    assert.equal(h.be.cosmCalls.length, callsBefore + 1, "the new session's start makes its call");
    for (let i = 0; i < 4; i++) {
        const e = early(ws[i]);
        assert.equal(e.length, 4, `copy ${i}: the 4 slots' manifests of the new session`);
        assert.ok(e.every((m) => m.n === 1), "for the game's fight 1 of this session");
    }
    // the game's fight 1 of session 2: accepted, closed, reported as the room's fight 3
    await playFight(h, ws, 1);
    assert.deepEqual(errors(ws[0]), [], "no bad_fight_number / no_such_fight");
    assert.deepEqual(ws[2].last("fightDone"), { t: "fightDone", n: 1, status: "ok", reporters: 4 });
    await h.advance(1);
    const ids = h.be.ingest.filter((x) => x.path === "/tagteam/ingest/match").map((x) => x.body.matchId);
    assert.equal(ids.length, 3, "3 matches to the backend");
    assert.equal(new Set(ids).size, 3, "no matchId repeated");
    assert.ok(ids[2].endsWith("-3"));
    const zeni = ws[0].all("zeni").map((z) => z.n);
    assert.deepEqual(zeni, [1, 2, 1], "Zeni with the game's own numbers");
    // and once more (the owner: every session): a session 3 started 30 s later goes at once
    h.c.t += 30_000;
    ws = await backToRoom(h, ws);
    await session(h, ws);
    assert.ok(early(ws[3]).length === 4 && early(ws[3]).every((m) => m.n === 1));
    await playFight(h, ws, 1);
    await h.msg(ws[0], fight(2));
    assert.deepEqual(errors(ws[0]), []);
    assert.equal(h.m.s.fight.n, 5, "the room's fight 5 = the game's fight 2 of session 3");
});

test("fixd13: a fight that began and never closed before 'back to the lobby' spends its number (live ended) and the next session's fight 1 is accepted", async () => {
    const h = setup();
    wardrobe(h);
    let ws = [await h.connect(true)];
    await hello(h, ws[0], 0);
    for (let i = 1; i < 4; i++) { ws.push(await h.connect()); await hello(h, ws[i], i); }
    await session(h, ws);
    h.c.t += 60_000;
    await h.msg(ws[0], fight(1)); // "everybody back to the lobby" in the middle: no result
    ws = await backToRoom(h, ws);
    await session(h, ws);
    await h.msg(ws[0], fight(1));
    assert.deepEqual(errors(ws[0]), []);
    assert.equal(h.m.s.fight.n, 2);
    await h.advance(1);
    const live = h.be.ingest.filter((x) => x.path === "/tagteam/ingest/live").map((x) => `${x.body.matchId.split("-").pop()}:${x.body.state}`);
    assert.deepEqual(live, ["1:ended", "2:started"], "(an undelivered started is dropped by its ended: outbox rule) fight 2 has its own matchId");
});

test("fixd13: the 40 calls are a session's (a long evening in one room keeps its skins); the start's call never waits; the 20 s still hold after it", async () => {
    const h = setup();
    wardrobe(h);
    let ws = [await h.connect(true)];
    await hello(h, ws[0], 0);
    for (let i = 1; i < 4; i++) { ws.push(await h.connect()); await hello(h, ws[i], i); }
    await session(h, ws);
    h.m.s.cosm.calls = 40; // as after 40 fights
    await h.m.save();
    h.c.t += 60_000;
    ws = await backToRoom(h, ws);
    const before = h.be.cosmCalls.length;
    await session(h, ws);
    assert.equal(h.be.cosmCalls.length, before + 1, "the new session calls again");
    assert.equal(h.m.s.cosm.calls, 1);
    // a fight that closes 5 s after the start's call: no early call for the next one (the 20 s after the start's call hold)
    h.c.t += 5_000;
    await h.msg(ws[0], fight(1));
    h.c.t += 5_000;
    for (let i = 0; i < 4; i++) await h.msg(ws[i], result(1));
    assert.equal(h.be.cosmCalls.length, before + 1, "no call within 20 s of the start's");
});
