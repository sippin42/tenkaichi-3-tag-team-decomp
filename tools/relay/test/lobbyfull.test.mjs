// (part lobbyfull) A code lobby with CPU / empty places: the host's cfg.free, only its humans in the session.
import test from "node:test";
import assert from "node:assert/strict";
import { setup } from "./fakes.mjs";
import { lobbyPlan } from "../src/match.js";

const linksTo = (me, peers) => ({ t: "links", links: peers.filter((k) => k !== me).map((k) => ({ peer: k, direct: { ok: true, p50: 30, loss: 0 }, turn: { ok: true, p50: 90, loss: 0 } })) });

test("lobbyPlan: H/C/E per slot, slot 0 a player, at least 2 players, each team 1..2 fighters", () => {
    assert.deepEqual(lobbyPlan({ free: "HHEE", teams: "ABAB" }).humans, [0, 1]);
    assert.deepEqual(lobbyPlan({ free: "HHCE", teams: "ABBA" }).humans, [0, 1]);
    assert.equal(lobbyPlan({ free: "HHHH", teams: "ABAB" }), null, "4 players: the old way");
    assert.equal(lobbyPlan({ free: "HCCE", teams: "ABAB" }), null, "one player only");
    assert.equal(lobbyPlan({ free: "CHHE", teams: "ABAB" }), null, "slot 0 is the host");
    assert.equal(lobbyPlan({ free: "HHEE", teams: "AAEE".replace(/E/g, "A") }), null, "team B without fighters");
    assert.equal(lobbyPlan({ free: "HHCC", teams: "AAAB" }), null, "3 fighters in team A");
    assert.equal(lobbyPlan({ teams: "ABAB" }), null);
});

test("1 vs 1 (2 players, 2 empty places): starts with the 2, one link, fight / result with 2 players, no match ingest", async () => {
    const h = setup();
    const w0 = await h.connect(true);
    await h.hello(w0, 0);
    const w1 = await h.connect();
    await h.hello(w1, 1);
    await h.ready(w1, 1);
    assert.equal(w1.last("start"), undefined);
    await h.ready(w0, 0, { cfg: { free: "HHEE", teams: "ABAB", rules: "c7" } });
    const s0 = w0.last("start"), s1 = w1.last("start");
    assert.ok(s0 && s1, "both got start");
    assert.deepEqual(s0.peers.map((p) => p.slot), [1]);
    assert.deepEqual(s1.peers.map((p) => p.slot), [0]);
    assert.equal(s1.cfg.free, "HHEE", "the host's cfg reaches the others as it is");
    await h.msg(w0, linksTo(0, [0, 1]));
    await h.msg(w1, linksTo(1, [0, 1]));
    assert.equal(w0.last("route").peer, 1);
    const players = [{ slot: 0, team: 0, character: 5 }, { slot: 1, team: 1, character: 9 }];
    await h.msg(w0, { t: "fight", n: 1, map: 3, players });
    assert.equal(w1.last("fight").n, 1);
    const res = { t: "result", n: 1, hash: "ab".repeat(16), r: { winnerTeam: 1, durationSec: 100, map: 3, players: players.map((p) => ({ ...p, leftAtFrame: null })) } };
    await h.msg(w0, res);
    await h.msg(w1, res);
    assert.deepEqual(w0.last("fightDone"), { t: "fightDone", n: 1, status: "ok", reporters: 2 });
    await h.advance(1);
    assert.equal(h.be.ingest.filter((x) => x.path === "/tagteam/ingest/match").length, 0, "no match to the backend");
    assert.equal(h.be.ingest.filter((x) => x.path === "/tagteam/ingest/live").length, 0);
});

test("a fight with the wrong players for the session is refused", async () => {
    const h = setup();
    const w0 = await h.connect(true);
    await h.hello(w0, 0);
    const w1 = await h.connect();
    await h.hello(w1, 1);
    const w2 = await h.connect();
    await h.hello(w2, 2);
    await h.ready(w1, 1);
    await h.ready(w2, 2);
    await h.ready(w0, 0, { cfg: { free: "HHHC", teams: "ABAB" } });
    assert.ok(w2.last("start"));
    await h.msg(w0, { t: "fight", n: 1, map: 3, players: [0, 1].map((s) => ({ slot: s, team: s & 1, character: 5 })) });
    assert.equal(w0.last("error").detail, "players");
    await h.msg(w0, { t: "fight", n: 1, map: 3, players: [0, 1, 2].map((s) => ({ slot: s, team: s & 1, character: 5 })) });
    assert.equal(w2.last("fight").n, 1);
});

test("the host starts with free places, then someone joins one: the start is taken back (unready); joins refused while starting", async () => {
    const h = setup();
    const w0 = await h.connect(true);
    await h.hello(w0, 0);
    const w1 = await h.connect();
    await h.hello(w1, 1);
    await h.ready(w0, 0, { cfg: { free: "HHEE", teams: "ABAB" } }); // w1 not ready yet: no start
    assert.equal(w0.last("start"), undefined);
    const w2 = await h.connect();
    await h.hello(w2, 2);
    assert.equal(w2.last("error").code, "started", "a join while the host is starting is refused");
    // w1 leaves: the plan no longer fits -> unready
    await h.msg(w1, { t: "leave" });
    assert.equal(w0.last("unready").why, "places");
});

test("room: host only, shown to the others, in the welcome of a late joiner", async () => {
    const h = setup();
    const w0 = await h.connect(true);
    await h.hello(w0, 0);
    const w1 = await h.connect();
    await h.hello(w1, 1);
    await h.msg(w0, { t: "room", room: { rules: "c7", free: "-CE-" } });
    assert.deepEqual(w1.last("room").room, { rules: "c7", free: "-CE-" });
    await h.msg(w1, { t: "room", room: { x: 1 } });
    assert.equal(w1.last("error").code, "room_host_only");
    const w2 = await h.connect();
    await h.hello(w2, 2);
    assert.deepEqual(w2.last("welcome").room, { rules: "c7", free: "-CE-" });
    await h.msg(w0, { t: "room", room: { big: "x".repeat(600) } });
    assert.equal(w0.last("error").code, "bad_room");
});

import { mmSetup } from "./mmfakes.mjs";
test("partyLobby: a group member brings his partner to his lobby's code; only the partner, once every 5 s (limites13; was 10 s); no group = refused", async () => {
    const h = mmSetup();
    const p = [];
    for (let i = 0; i < 3; i++) p.push(await h.player(i));
    await h.msg(p[0], { t: "partyLobby", code: "AB2CD" });
    assert.equal(p[0].last("error").code, "no_party");
    await h.msg(p[0], { t: "party", op: "create" });
    await h.msg(p[1], { t: "party", op: "join", code: p[0].last("party").code });
    await h.msg(p[1], { t: "partyLobby", code: "ab2cd" });
    assert.equal(p[0].last("partyLobby").code, "AB2CD");
    assert.ok(p[0].last("partyLobby").from);
    assert.equal(p[1].last("partyLobbySent").code, "AB2CD");
    assert.equal(p[2].last("partyLobby"), undefined, "nobody else");
    await h.msg(p[1], { t: "partyLobby", code: "AB2CD" });
    assert.equal(p[1].last("error").code, "party_lobby_wait");
    await h.msg(p[0], { t: "partyLobby", code: "I0O1L" });
    assert.equal(p[0].last("error").code, "bad_code");
});

// (part randsel) Back to the Lobby: the room survives the session, with its players, host cfg and room message
test("back to the lobby: the room stays (same code, places, cfg); who chose the online menu is out; the others come back; away too long = out", async () => {
    const h = setup();
    const w0 = await h.connect(true);
    await h.hello(w0, 0);
    await h.msg(w0, { t: "room", room: { rules: "c7", free: "HHHC", teams: "ABAB", lv: 3 } });
    const w1 = await h.connect();
    await h.hello(w1, 1);
    const w2 = await h.connect();
    await h.hello(w2, 2);
    await h.ready(w1, 1);
    await h.ready(w2, 2);
    await h.ready(w0, 0, { cfg: { free: "HHHC", teams: "ABAB", rules: "c7" } });
    assert.ok(w0.last("start"));
    // slot 2 goes to the online menu; then the others' sessions end back to the lobby
    await h.msg(w2, { t: "leave", why: 2 });
    await h.msg(w1, { t: "leave", why: 6 });
    assert.equal(h.m.s.phase, "lobby", "the room is a lobby again");
    assert.equal(w0.last("relobby").by, 1);
    await h.msg(w0, { t: "leave", why: 6 }); // (the host's own leave of the session: not a close)
    assert.equal(h.m.s.phase, "lobby");
    assert.equal(h.m.s.players[2], null, "the one who went to the online menu is out");
    assert.ok(h.m.s.players[0] && h.m.s.players[1], "the others keep their places");
    assert.equal(h.m.s.host.cfg.free, "HHHC", "the host's cfg kept");
    // they come back with the same code: the same slots, the room message in the welcome
    const v1 = await h.connect();
    await h.hello(v1, 1);
    assert.equal(v1.last("welcome").slot, 1);
    assert.equal(v1.last("welcome").room.lv, 3, "the room message kept");
    assert.equal(v1.last("welcome").session, undefined, "a lobby again, not the session");
    const v0 = await h.connect();
    await h.hello(v0, 0);
    assert.equal(v0.last("welcome").slot, 0);
    // a new player can take the free place; a new session starts with the 3
    const v3 = await h.connect();
    await h.hello(v3, 3);
    assert.equal(v3.last("welcome").slot, 2);
    await h.ready(v1, 1);
    await h.ready(v3, 3);
    await h.ready(v0, 0, { cfg: { free: "HHHC", teams: "ABAB", rules: "c7" } });
    assert.ok(v0.last("start"), "a second session in the same room");
    // away too long after the next back-to-lobby: out (the host away = the room closes)
    await h.msg(v1, { t: "leave", why: 6 });
    await h.msg(v0, { t: "leave", why: 6 });
    await h.msg(v3, { t: "leave", why: 6 });
    const v0b = await h.connect();
    await h.hello(v0b, 0);
    await h.advance(61_000);
    assert.equal(h.m.s.players[1], null, "slot 1 did not come back in 60 s: out");
    assert.equal(h.m.s.phase, "lobby");
});
