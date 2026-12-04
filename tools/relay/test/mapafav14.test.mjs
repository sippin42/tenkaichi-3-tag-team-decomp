// Part mapafav14: a hello's "look" may carry "map" 0..34, the favourite map its player wants preselected in the map vote
// (his slot's map cursor starts there). It goes in start.looks with the rest, the same list to every copy; without a
// valid map the entry is exactly fixb13's (no "map" key), and a look with a map but no favourite character keeps the map.
import test from "node:test";
import assert from "node:assert/strict";
import { setup } from "./fakes.mjs";
import { parseLook } from "../src/match.js";

test("mapafav14: parseLook keeps a map 0..34; c -1 only with a map; no map = fixb13's shape", () => {
    assert.deepEqual(parseLook({ c: 16, cos: 1, dmg: true, map: 7 }), { c: 16, cos: 1, dmg: true, map: 7 });
    assert.deepEqual(parseLook({ c: 16, cos: 1, dmg: true, map: 0 }), { c: 16, cos: 1, dmg: true, map: 0 });
    assert.deepEqual(parseLook({ c: 16, cos: 1, dmg: true, map: 34 }), { c: 16, cos: 1, dmg: true, map: 34 });
    assert.deepEqual(parseLook({ c: -1, cos: 0, dmg: false, map: 12 }), { c: -1, cos: 0, dmg: false, map: 12 });
    assert.deepEqual(parseLook({ map: 12 }), { c: -1, cos: 0, dmg: false, map: 12 });
    for (const bad of [35, -1, 1.5, "3", null, true]) {
        assert.deepEqual(parseLook({ c: 16, cos: 1, dmg: true, map: bad }), { c: 16, cos: 1, dmg: true }, `map ${JSON.stringify(bad)}`);
        assert.equal(parseLook({ c: -1, cos: 0, dmg: false, map: bad }), null, `no character, map ${JSON.stringify(bad)}`);
    }
    assert.equal(Object.hasOwn(parseLook({ c: 3, cos: 0, dmg: false }), "map"), false);
});

test("mapafav14: start.looks carries each slot's map to preselect, the same to every copy with caps looks", async () => {
    const h = setup();
    const looks = [{ c: 16, cos: 1, dmg: true, map: 9 }, { c: -1, cos: 0, dmg: false, map: 20 }, { c: 120, cos: 0, dmg: false }, null];
    const ws = [];
    for (let i = 0; i < 4; i++) {
        ws.push(await h.connect(i === 0));
        const hello = { t: "hello", p: 1, token: `token-player-${i}-xxxxxxxx`, game: { version: "0.1.0", fp: "ab".repeat(16) }, caps: ["cosmetics", "looks"] };
        if (looks[i]) hello.look = looks[i];
        await h.msg(ws[i], hello);
    }
    for (let i = 0; i < 4; i++) await h.ready(ws[i], i, i === 0 ? { cfg: { rules: 7, delay: 2 } } : {});
    const want = [{ slot: 0, c: 16, cos: 1, dmg: true, map: 9 }, { slot: 1, c: -1, cos: 0, dmg: false, map: 20 }, { slot: 2, c: 120, cos: 0, dmg: false }];
    for (let i = 0; i < 4; i++) assert.deepEqual(ws[i].last("start").looks, want, `slot ${i}`);
    // a reconnection gets the list of the session's start
    const rejoin = ws[1].last("welcome").rejoin;
    await h.m.webSocketClose(ws[1], 1006, "");
    const w1 = await h.connect();
    await h.msg(w1, { t: "hello", p: 1, resume: rejoin, game: { version: "0.1.0", fp: "ab".repeat(16) }, caps: ["cosmetics", "looks"], look: { c: 5, cos: 2, dmg: false } });
    assert.deepEqual(w1.last("welcome").session.looks, want);
});
