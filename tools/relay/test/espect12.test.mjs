// (part espect12) Kick / ban from a code lobby, the leader in a spectator's place (also with the room full), the watching
// leader's "everybody back to the room".
import test from "node:test";
import assert from "node:assert/strict";
import { setup } from "./fakes.mjs";
import { lobbyPlan } from "../src/match.js";

const PC = (i) => (i.toString(16).padStart(2, "0")).repeat(16);
const helloPc = (h, ws, i, pc) => h.msg(ws, { t: "hello", p: 1, token: `token-player-${i}-xxxxxxxx`, pc, game: { version: "0.1.0", fp: "ab".repeat(16) } });

async function room(h, n, ips) {
    const w = [await h.connect(true, ips?.[0])];
    await helloPc(h, w[0], 0, PC(0));
    for (let i = 1; i < n; i++) { w.push(await h.connect(false, ips?.[i] ?? `203.0.113.${20 + i}`)); await helloPc(h, w[i], i, PC(i)); }
    return w;
}

test("lobbyPlan: with the leader watching from a spectator's place, place 0 is like any other", () => {
    assert.deepEqual(lobbyPlan({ free: "EHHC", teams: "ABAB" }, true).humans, [1, 2]);
    assert.deepEqual(lobbyPlan({ free: "CHHE", teams: "ABAB" }, true).humans, [1, 2]);
    assert.equal(lobbyPlan({ free: "EHHC", teams: "ABAB" }), null, "the leader at place 0: place 0 is his");
    assert.equal(lobbyPlan({ free: "HHHH", teams: "ABAB" }, true), null, "4 players: the room of 4, as before");
});

test("kick: only the leader; the one removed is told and may come back with the code", async () => {
    const h = setup();
    const w = await room(h, 3);
    await h.msg(w[1], { t: "kick", slot: 2 });
    assert.equal(w[1].last("error").code, "kick_host_only");
    await h.msg(w[0], { t: "kick", slot: 0 });
    assert.equal(w[0].last("error").code, "bad_kick", "not himself");
    await h.msg(w[0], { t: "kick", slot: 2 });
    assert.deepEqual(w[2].last("kicked"), { t: "kicked", ban: false });
    assert.ok(w[2].closed, "his socket is closed");
    assert.equal(h.m.s.players[2], null);
    assert.equal(w[0].last("kickDone").slot, 2);
    assert.ok(!w[1].last("roster").players.some((p) => p.slot === 2));
    const back = await h.connect(false, "203.0.113.22");
    await helloPc(h, back, 2, PC(2));
    assert.equal(back.last("welcome").slot, 2, "removed only: he joins again");
});

test("ban: account, PC and connection refused while the lobby exists; nobody else hears his PC or IP", async () => {
    const h = setup();
    const w = await room(h, 3);
    await h.msg(w[0], { t: "kick", slot: 2, ban: true });
    assert.deepEqual(w[2].last("kicked"), { t: "kicked", ban: true });
    // the same account again
    const a = await h.connect(false, "198.51.100.77");
    await helloPc(h, a, 2, PC(77));
    assert.equal(a.last("error").code, "banned_room");
    // another account from the same PC (sign out, sign in with another)
    const b = await h.connect(false, "198.51.100.78");
    await helloPc(h, b, 5, PC(2));
    assert.equal(b.last("error").code, "banned_room");
    // another account, another PC, same connection
    const c = await h.connect(false, "203.0.113.22");
    await helloPc(h, c, 6, PC(66));
    assert.equal(c.last("error").code, "banned_room");
    // somebody else entirely
    const d = await h.connect(false, "198.51.100.90");
    await helloPc(h, d, 7, PC(90));
    assert.ok(d.last("welcome"));
    const text = JSON.stringify(w[0].sent) + JSON.stringify(w[1].sent) + JSON.stringify(d.sent);
    assert.ok(!text.includes(PC(2)) && !text.includes("203.0.113.22"), "no pc / IP to the others");
    assert.ok(!JSON.stringify(h.m.s.bans).includes(PC(2)) && !JSON.stringify(h.m.s.bans).includes("203.0.113.22"), "stored as hashes");
});

test("ban by connection off only with DEV_BAN_IP_OFF and a local backend (bots share 127.0.0.1)", async () => {
    const h = setup({ DEV_BAN_IP_OFF: "1", TAGTEAM_BACKEND_URL: "http://127.0.0.1:9" });
    // (that backend is not the fake: the hello would fail; check the rule directly)
    h.m.s = { bans: [{ a: null, pc: [], ip: ["x"] }], banSalt: "s" };
    assert.equal(await h.m.isBanned({}, { ip: "127.0.0.1" }), false);
    const p = setup({ DEV_BAN_IP_OFF: "1" }); // https backend (production-like): ignored
    const { sha256hex } = await import("../src/util.js");
    p.m.s = { bans: [{ a: null, pc: [], ip: [await sha256hex("s|ip|127.0.0.1")] }], banSalt: "s" };
    assert.equal(await p.m.isBanned({}, { ip: "127.0.0.1" }), true);
});

test("the leader watches with the room FULL (4 play + leader and 3 watch); the session has the 4; kicking a fighter ends it", async () => {
    const h = setup();
    const w = await room(h, 8);
    // the leader (place 0) swaps with spectator 4: he watches from place 4, P4 plays at place 0
    await h.msg(w[0], { t: "seat", from: 0, to: 4 });
    assert.equal(w[0].last("seated").slot, 4);
    assert.equal(w[4].last("seated").slot, 0);
    assert.equal(h.m.s.lead, 4);
    const r = w[1].last("roster").players;
    assert.equal(r.find((p) => p.lead).slot, 4);
    assert.equal(r.find((p) => p.slot === 4).role, "watch");
    // still the leader there: room / seat allowed, a spectator's other messages refused
    await h.msg(w[0], { t: "room", room: { r: "0002cf", f: "----", t: "ABAB", lv: 2, w: -1 } });
    assert.equal(w[1].last("room").room.f, "----");
    await h.msg(w[5], { t: "room", room: { r: "0" } });
    assert.equal(w[5].last("error").code, "spectator_readonly");
    // the 4 players ready: no fight until the watching leader starts it
    for (const k of [1, 2, 3]) await h.ready(w[k], k);
    await h.ready(w[4], 0);
    assert.equal(h.m.s.phase, "lobby");
    await h.ready(w[0], 4, { cfg: { free: "HHHH", teams: "ABAB", rules: "c7" } });
    assert.equal(h.m.s.phase, "started");
    assert.ok(w[4].last("start") && w[1].last("start"));
    assert.equal(w[0].last("start"), undefined, "the leader watches");
    // a spectator removed: the fight goes on
    await h.msg(w[0], { t: "kick", slot: 5 });
    assert.equal(h.m.s.phase, "started");
    assert.equal(w[1].last("relobby"), undefined);
    // a fighter removed: everybody back to the room
    await h.msg(w[0], { t: "kick", slot: 2 });
    assert.equal(h.m.s.phase, "lobby");
    assert.equal(w[1].last("relobby").why, "kick");
    assert.equal(h.m.s.players[2], null);
    assert.ok(h.m.s.players[4] && h.m.s.lead === 4, "the leader still watches from place 4");
});

test("the watching leader's tolobby: the fight ends, back to the room; the others may not", async () => {
    const h = setup();
    const w = await room(h, 4);
    await h.msg(w[0], { t: "seat", from: 0, to: 5 });
    for (const k of [1, 2, 3]) await h.ready(w[k], k);
    await h.ready(w[0], 5, { cfg: { free: "EHHH", teams: "ABAB", rules: "c7" } });
    assert.equal(h.m.s.phase, "started");
    assert.deepEqual(h.m.s.humans, [1, 2, 3]);
    await h.msg(w[1], { t: "tolobby" });
    assert.equal(w[1].last("error").code, "tolobby_host_only");
    await h.msg(w[0], { t: "tolobby" });
    assert.equal(h.m.s.phase, "lobby");
    assert.equal(w[2].last("relobby").why, "leader");
    // the leader back to play: place 0 again
    await h.msg(w[0], { t: "seat", from: 5, to: 0 });
    assert.equal(h.m.s.lead, 0);
});

test("a newcomer may take place 0 once the leader moved away", async () => {
    const h = setup();
    const w = await room(h, 2);
    await h.msg(w[0], { t: "seat", from: 0, to: 6 });
    const n = await h.connect(false, "198.51.100.5");
    await helloPc(h, n, 3, PC(3));
    assert.equal(n.last("welcome").slot, 0);
    assert.equal(n.last("welcome").lead, 6);
    assert.equal(h.m.s.host.version, "0.1.0", "the lobby's version stays the creator's");
    // the leader leaving the room closes it, wherever he sits
    await h.msg(w[0], { t: "leave", frame: 0 });
    assert.equal(n.last("closed").reason, "host_left");
});

// ---------- the spectators' feed (option A) ----------
const feedMsg = (b, n, d = "QUJD") => JSON.stringify({ t: "feed", b, n, d });
async function watchedSession(h, spectators = 2) {
    const w = await room(h, 3 + spectators);
    // places 0..2 play (0 the leader), 3 empty, the rest watch
    await h.msg(w[0], { t: "seat", from: 3, to: 3 + spectators }); // (w[3] to a spectator's place: place 3 empty)
    await h.ready(w[1], 1);
    await h.ready(w[2], 2);
    await h.ready(w[0], 0, { cfg: { free: "HHHE", teams: "AABB", rules: "c7" } });
    return w;
}

test("feed: only the emitter named in start; the spectators get it (outgoing), late ones the backlog; deleted at the end", async () => {
    const h = setup();
    const w = await watchedSession(h, 2);
    assert.equal(h.m.s.phase, "started");
    assert.deepEqual(w[0].last("start").feed, { next: 0 }, "the lowest place that plays sends it");
    assert.equal(w[1].last("start").feed, undefined);
    assert.ok(w[3].last("feedStart") && w[4].last("feedStart"), "the spectators in the room follow at once");
    // somebody else's feed: nothing
    await h.m.webSocketMessage(w[1], feedMsg(0, 30));
    assert.equal(w[3].all("feed").length, 0);
    for (let i = 0; i < 20; i++) { h.c.t += 500; await h.m.webSocketMessage(w[0], feedMsg(i * 30, 30)); }
    assert.equal(w[3].all("feed").length, 20);
    assert.equal(w[4].last("feed").b, 19 * 30);
    assert.equal((await h.ctx.storage.list({ prefix: "fd:" })).size, 1, "one row every 16 messages");
    assert.equal(w[0].last("error"), undefined, "the emitter hears nothing");
    // a spectator leaves the watching and comes back: the backlog first
    await h.msg(w[3], { t: "unwatch" });
    await h.m.webSocketMessage(w[0], feedMsg(600, 30));
    assert.equal(w[3].all("feed").length, 20);
    h.c.t += 11_000;
    await h.msg(w[3], { t: "watch" });
    const bulk = w[3].all("feedBulk").flatMap((m) => m.items);
    assert.equal(bulk.length, 21);
    assert.equal(bulk[20].b, 600);
    // a player cannot "watch"
    await h.msg(w[1], { t: "watch" });
    assert.equal(w[1].last("feedNone").t, "feedNone");
    // back to the room: the feed is gone
    await h.msg(w[1], { t: "leave", frame: 0, why: 6 });
    assert.equal(h.m.s.phase, "lobby");
    assert.equal((await h.ctx.storage.list({ prefix: "fd:" })).size, 0);
    assert.ok(w[4].last("feedEnd"));
});

test("feed caps: a gap or a flood stops it, a big flood closes the socket; too big a message is ignored", async () => {
    const h = setup();
    const w = await watchedSession(h, 1);
    await h.m.webSocketMessage(w[0], JSON.stringify({ t: "feed", b: 0, n: 30, d: "A".repeat(7000) }));
    assert.equal(w[3].all("feed").length, 0, "over the size of one message");
    await h.m.webSocketMessage(w[0], JSON.stringify({ t: "feed", b: 0, n: 30, d: "not base64!" }));
    assert.equal(w[3].all("feed").length, 0);
    await h.m.webSocketMessage(w[0], feedMsg(0, 30));
    await h.m.webSocketMessage(w[0], feedMsg(90, 30));
    assert.equal(w[0].last("feedOff").why, "gap");
    assert.equal(w[3].last("feedOff").why, "gap");
    // a flood: the feed already stopped; past FEED_RATE_CUT in 10 s the socket is closed
    for (let i = 0; i < 125; i++) await h.m.webSocketMessage(w[0], feedMsg(30, 30));
    assert.equal(w[0].closed?.reason, "rate_limited");
});

test("feed rate: more than 40 in 10 s stops it (feedOff rate)", async () => {
    const h = setup();
    const w = await watchedSession(h, 1);
    for (let i = 0; i < 41; i++) await h.m.webSocketMessage(w[0], feedMsg(i * 30, 30));
    assert.equal(w[0].last("feedOff").why, "rate");
    assert.ok(!w[0].closed);
});

test("feed: none with SPECTATE_OFF (the Worker's switch; a matchmaker room never has one: feedBegin checks s.mm)", async () => {
    const h = setup({ SPECTATE_OFF: "1" });
    const w = await watchedSession(h, 1);
    assert.equal(w[0].last("start").feed, undefined);
    assert.equal(w[3].last("feedStart"), undefined);
});

test("the leader away from place 0 with place 0 empty: the room is not closed as host_missing", async () => {
    const h = setup();
    const w = await room(h, 3);
    await h.msg(w[0], { t: "seat", from: 0, to: 4 });
    await h.advance(200_000);
    assert.equal(h.m.s.phase, "lobby");
    assert.equal(w[1].last("closed"), undefined);
});

test("the lobby shows each account's ranked rank letter (backend mm/profile, once per account); none without one", async () => {
    const h = setup();
    let calls = 0;
    h.be.mmProfile = (body) => { calls++; return { accounts: body.accounts.map((id) => ({ accountId: id, ok: true, rank: id.startsWith("a1") ? "B" : null })) }; };
    const w = await room(h, 3);
    const r = w[2].last("roster")?.players ?? w[2].last("welcome").players;
    assert.equal(r.find((p) => p.slot === 1).rank, "B");
    assert.equal(r.find((p) => p.slot === 0).rank, undefined, "not ranked yet: no letter");
    assert.equal(calls, 3);
    const again = await h.connect(false, "203.0.113.21");
    await h.msg(w[1], { t: "leave", frame: 0, why: 6 });
    await helloPc(h, again, 1, PC(1));
    assert.equal(calls, 3, "known: not read again");
});

// (part espect12b) the spectators see the players' skins and accessories; a late one's backlog fits the game's 64 KB a message
test("espect12b: the spectators get the 4 players' cosmetics (a late one after its backlog); feedBulk messages <= 48 000 characters", async () => {
    const h = setup({ COSM_EARLY: "0" });
    const hexId = (k) => (`b${k}`).padEnd(24, "0");
    h.be.cosm = (body) => ({
        expiresAt: "2026-11-25T21:10:00.000Z",
        accounts: body.accountIds.map((a, k) => ({ accountId: a, ok: true, chars: k === 0 ? { 5: { skins: {}, acc: { head: hexId(1) } } } : {} })),
        items: { [hexId(1)]: { itemId: hexId(1), slug: "hat", type: "accessory", version: 2, skin: null, accessory: { part: "head", allowChars: null, denyChars: [] }, available: true,
            files: [{ role: "main", sha256: "a".repeat(64), size: 1000, sha256Cipher: "c".repeat(64), sizeCipher: 1016, alg: "AES-256-GCM", iv: "I".repeat(16), key: "S".repeat(43) + "=", url: "https://x.r2.cloudflarestorage.com/b/c?X-Amz-Signature=f" }] } },
    });
    const w = [];
    for (let i = 0; i < 5; i++) {
        w.push(await h.connect(i === 0, `203.0.113.${30 + i}`));
        await h.msg(w[i], { t: "hello", p: 1, token: `token-player-${i}-xxxxxxxx`, pc: PC(i), game: { version: "0.1.0", fp: "ab".repeat(16) }, caps: ["cosmetics", "zeni"] });
    }
    for (let i = 1; i < 4; i++) await h.ready(w[i], i);
    await h.ready(w[0], 0, { cfg: { teams: "ABAB" } });
    assert.equal(h.m.s.phase, "started");
    assert.ok(w[4].last("feedStart"), "the spectator follows at once");
    await h.msg(w[0], { t: "fight", n: 1, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s & 1, character: 5 + s })) });
    const seen = w[4].all("cosmetics");
    assert.deepEqual(seen.map((m) => m.slot).sort(), [0, 1, 2, 3], "the 4 players' (none is \"self\")");
    assert.ok(seen.every((m) => !m.self));
    assert.ok(seen.find((m) => m.slot === 0).items[hexId(1)], "slot 0's hat, with what it takes to fetch it");
    // a long session: the backlog in messages the game can read
    const big = "A".repeat(5800);
    for (let i = 0; i < 30; i++) { h.c.t += 500; await h.m.webSocketMessage(w[0], JSON.stringify({ t: "feed", b: i * 240, n: 240, d: big, ...(i === 0 ? { c: "AQM=" } : {}) })); }
    await h.msg(w[4], { t: "unwatch" });
    h.c.t += 11_000;
    const before = w[4].all("cosmetics").length;
    await h.msg(w[4], { t: "watch" });
    const bulks = w[4].all("feedBulk");
    assert.ok(bulks.length >= 4);
    assert.ok(bulks.every((m) => JSON.stringify(m).length < 60_000), "each feedBulk < 60 KB");
    assert.equal(bulks.flatMap((m) => m.items).length, 30);
    assert.equal(bulks[0].items[0].c, "AQM=", "the emitter's configuration rides in the first item");
    assert.equal(w[4].all("cosmetics").length - before, 4, "the late spectator: the players' cosmetics again");
    // the session ends: nothing kept
    await h.msg(w[1], { t: "leave", frame: 0, why: 6 });
    assert.equal(h.m.cosmLast, null);
});
