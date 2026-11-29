// (part randsel) A code lobby with spectators: 4 places that play (0 = the host) and 4 that watch (4..7).
import test from "node:test";
import assert from "node:assert/strict";
import { setup } from "./fakes.mjs";
import { lobbyPlan } from "../src/match.js";

const linksTo = (me, peers) => ({ t: "links", links: peers.filter((k) => k !== me).map((k) => ({ peer: k, direct: { ok: true, p50: 30, loss: 0 }, turn: { ok: true, p50: 90, loss: 0 } })) });

test("lobbyPlan: the host may watch (free[0] W): not a player, not a fighter", () => {
    assert.deepEqual(lobbyPlan({ free: "WHHC", teams: "ABAB" }).humans, [1, 2]);
    assert.deepEqual(lobbyPlan({ free: "WHHH", teams: "ABAB" }).humans, [1, 2, 3]);
    assert.equal(lobbyPlan({ free: "WHEE", teams: "ABAB" }), null, "one player only");
    assert.equal(lobbyPlan({ free: "HWHH", teams: "ABAB" }), null, "only the host's place may watch");
});

test("spectators: places 4..7, they may only leave, the host seats people, the session has only the players", async () => {
    const h = setup();
    const w = [await h.connect(true)];
    await h.hello(w[0], 0);
    for (let i = 1; i < 6; i++) { w.push(await h.connect()); await h.hello(w[i], i); }
    assert.equal(w[4].last("welcome").slot, 4);
    assert.equal(w[5].last("welcome").slot, 5);
    // a spectator sends nothing but leaving
    await h.msg(w[4], { t: "ready", cand: h.cands(4), nat: { symmetric: false } });
    assert.equal(w[4].last("error").code, "spectator_readonly");
    await h.msg(w[4], { t: "chat", text: "hi" });
    assert.equal(w[4].last("error").code, "spectator_readonly");
    // only the host seats people: player 3 to watch (place 6), spectator 4 to play (place 3)
    await h.msg(w[1], { t: "seat", from: 3, to: 6 });
    assert.equal(w[1].last("error").code, "seat_host_only");
    await h.msg(w[0], { t: "seat", from: 3, to: 6 });
    await h.msg(w[0], { t: "seat", from: 4, to: 3 });
    assert.equal(w[3].last("seated").slot, 6, "the one moved is told his new place");
    assert.equal(w[4].last("seated").slot, 3);
    const r = w[0].last("roster").players;
    assert.equal(r.find((p) => p.slot === 6).nick, "P3");
    assert.equal(r.find((p) => p.slot === 3).nick, "P4");
    assert.equal(r.find((p) => p.slot === 6).role, "watch");
    // the session: the 4 play places only (the people now there)
    await h.ready(w[1], 1);
    await h.ready(w[2], 2);
    await h.ready(w[4], 4); // (w[4] is now place 3: its socket followed it)
    await h.ready(w[0], 0);
    assert.ok(w[0].last("start"), "started");
    assert.equal(w[3].last("start"), undefined, "the one moved to watch gets no start");
    assert.equal(w[5].last("start"), undefined, "a spectator gets no start");
    assert.deepEqual(w[5].last("roster").players.filter((p) => p.playing).map((p) => p.slot).sort(), [0, 1, 2, 3], "the spectators hear the fight began");
    assert.deepEqual(w[0].last("start").peers.map((p) => p.slot).sort(), [1, 2, 3]);
    // a newcomer while the fight goes on: a spectator's place
    const w7 = await h.connect();
    await h.hello(w7, 7);
    assert.equal(w7.last("welcome").slot, 4);
    // a spectator leaves in the fight: only the room's list changes, no "peer" for the players
    const peersBefore = w[1].all("peer").length;
    await h.msg(w[5], { t: "leave", frame: 0 });
    assert.equal(w[1].all("peer").length, peersBefore, "the players hear nothing of it");
    assert.equal(h.m.s.players[5], null);
    assert.equal(h.m.s.phase, "started");
    // back to the lobby: the players come back, the spectators stay
    for (const k of [0, 1, 2]) await h.msg(w[k], { t: "leave", frame: 0, why: 6 });
    await h.msg(w[4], { t: "leave", frame: 0, why: 6 });
    assert.equal(h.m.s.phase, "lobby");
    assert.ok(h.m.s.players[6] && h.m.s.players[6].connected, "the spectator (place 6) is still in the room");
    assert.ok(h.m.s.players[4], "the newcomer spectator too");
});

test("the host watches (WHHC): the session starts without him, he stays in the room; his start still needs the others ready", async () => {
    const h = setup();
    const w0 = await h.connect(true);
    await h.hello(w0, 0);
    const w1 = await h.connect();
    await h.hello(w1, 1);
    const w2 = await h.connect();
    await h.hello(w2, 2);
    await h.ready(w1, 1);
    await h.ready(w2, 2);
    await h.ready(w0, 0, { cfg: { free: "WHHC", teams: "ABAB", rules: "c7" } });
    assert.ok(w1.last("start") && w2.last("start"), "the two players start");
    assert.equal(w0.last("start"), undefined, "the watching host does not");
    await h.msg(w1, linksTo(1, [1, 2]));
    await h.msg(w2, linksTo(2, [1, 2]));
    // the players end back to the lobby: the host was never away
    await h.msg(w1, { t: "leave", frame: 0, why: 6 });
    await h.msg(w2, { t: "leave", frame: 0, why: 6 });
    assert.equal(h.m.s.phase, "lobby");
    assert.ok(h.m.s.players[0].connected, "the host is still connected");
    assert.equal(h.m.s.players[0].awayUntil ?? null, null);
    // the players ready again in the room: no fight until the watching host starts it
    const r1 = await h.connect(); await h.hello(r1, 1); // (they come back to the room: a new connection each)
    const r2 = await h.connect(); await h.hello(r2, 2);
    assert.equal(r1.last("welcome").slot, 1);
    await h.ready(r1, 1);
    await h.ready(r2, 2);
    assert.equal(h.m.s.phase, "lobby", "no fight without the host");
    assert.equal(r1.last("start"), undefined);
    await h.ready(w0, 0, { cfg: { free: "WHHC", teams: "ABAB", rules: "c7" } });
    assert.equal(h.m.s.phase, "started", "the host starts the next one");
});

test("the watching leader's spectator's place (room w) stays his: no newcomer, no seat there", async () => {
    const h = setup();
    const w0 = await h.connect(true);
    await h.hello(w0, 0);
    const w = [];
    for (let i = 1; i < 4; i++) { w.push(await h.connect()); await h.hello(w[i - 1], i); }
    await h.msg(w0, { t: "room", room: { r: "0002cf", f: "W---", t: "ABAB", lv: 2, w: 4 } });
    const n = await h.connect();
    await h.hello(n, 4);
    assert.equal(n.last("welcome").slot, 5, "place 4 is the leader's");
    await h.msg(w0, { t: "seat", from: 1, to: 4 });
    assert.equal(w0.last("error").code, "bad_seat");
    await h.msg(w0, { t: "room", room: { r: "0002cf", f: "----", t: "ABAB", lv: 2, w: -1 } });
    await h.msg(w0, { t: "seat", from: 1, to: 4 });
    assert.equal(w[0].last("seated").slot, 4, "free again once the leader plays");
});
