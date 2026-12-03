// Part fixb13: the players' saved favourites (hello "look") go in "start" as "looks" (the select's cursors start on them),
// the same list to every copy that declared caps "looks"; frozen at the start (a reconnection gets the same list).
import test from "node:test";
import assert from "node:assert/strict";
import { setup } from "./fakes.mjs";
import { parseLook } from "../src/match.js";

test("fixb13: parseLook keeps only {c 0..160, cos 0..3, dmg bool}", () => {
    assert.deepEqual(parseLook({ c: 16, cos: 1, dmg: true }), { c: 16, cos: 1, dmg: true });
    assert.deepEqual(parseLook({ c: 0, cos: 0, dmg: false, extra: "x" }), { c: 0, cos: 0, dmg: false });
    for (const bad of [null, undefined, 3, "x", [], { c: -1, cos: 0, dmg: false }, { c: 161, cos: 0, dmg: false }, { c: 1, cos: 4, dmg: false },
        { c: 1, cos: 0, dmg: 1 }, { c: 1.5, cos: 0, dmg: false }, { c: 1, dmg: false }]) {
        assert.equal(parseLook(bad), null, JSON.stringify(bad));
    }
});

test("fixb13: start.looks lists every slot's favourite from its hello, only to the copies with caps looks; frozen at the start", async () => {
    const h = setup();
    const looks = [{ c: 16, cos: 1, dmg: true }, null, { c: 120, cos: 0, dmg: false }, { c: 200, cos: 0, dmg: false }];
    const ws = [];
    for (let i = 0; i < 4; i++) {
        ws.push(await h.connect(i === 0));
        const hello = { t: "hello", p: 1, token: `token-player-${i}-xxxxxxxx`, game: { version: "0.1.0", fp: "ab".repeat(16) }, caps: i === 3 ? ["cosmetics"] : ["cosmetics", "looks"] };
        if (looks[i]) hello.look = looks[i];
        await h.msg(ws[i], hello);
    }
    for (let i = 0; i < 4; i++) await h.ready(ws[i], i, i === 0 ? { cfg: { rules: 7, delay: 2 } } : {});
    const want = [{ slot: 0, c: 16, cos: 1, dmg: true }, { slot: 2, c: 120, cos: 0, dmg: false }]; // (slot 3's look was out of range: none)
    for (let i = 0; i < 3; i++) assert.deepEqual(ws[i].last("start").looks, want, `slot ${i}`);
    assert.equal(ws[3].last("start").looks, undefined, "a copy without caps looks gets no new field");
    // a reconnection with another favourite: the session's list stays the one of its start
    const rejoin = ws[2].last("welcome").rejoin;
    await h.m.webSocketClose(ws[2], 1006, "");
    const w2 = await h.connect();
    await h.msg(w2, { t: "hello", p: 1, resume: rejoin, game: { version: "0.1.0", fp: "ab".repeat(16) }, caps: ["cosmetics", "looks"], look: { c: 5, cos: 2, dmg: false } });
    assert.deepEqual(w2.last("welcome").session.looks, want);
    // (fixb13b) the session's seed: the same number to the 4 copies (with or without caps looks) and to a reconnection
    const seed = ws[0].last("start").seed;
    assert.ok(Number.isSafeInteger(seed) && seed >= 1 && seed <= 0xFFFFFFFF);
    for (let i = 1; i < 4; i++) assert.equal(ws[i].last("start").seed, seed);
    assert.equal(w2.last("welcome").session.seed, seed);
});

test("fixb13b: each session gets its own seed (20 sessions: not all the same)", async () => {
    const seen = new Set();
    for (let n = 0; n < 20; n++) {
        const h = setup();
        const ws = await h.four();
        seen.add(ws[0].last("start").seed);
        assert.equal(ws[3].last("start").seed, ws[0].last("start").seed);
    }
    assert.ok(seen.size >= 19, `${seen.size} different seeds of 20`);
});
