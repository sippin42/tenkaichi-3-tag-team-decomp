// Part friends: presence between friends (friends / friendStatus / status), the live "look at your list" notice
// (friendPing -> friendsDirty) and a lobby's code to a friend (partyLobby {code, nick}). Fake backend with the two new
// ingest routes of bto-back (friends/of, friends/relation) over an in-memory friendship list.
import test from "node:test";
import assert from "node:assert/strict";
import { FAKE } from "./fakes.mjs";
import { accOf, mmSetup } from "./mmfakes.mjs";

function friendsSetup() {
    const h = mmSetup();
    const be = h.be;
    be.friendships = new Set(); // "a|b" sorted
    be.pending = new Set();     // "from>to"
    be.ofCalls = 0;
    be.relCalls = 0;
    const key = (a, b) => (a < b ? `${a}|${b}` : `${b}|${a}`);
    h.befriend = (i, j) => be.friendships.add(key(accOf(i), accOf(j)));
    h.unfriend = (i, j) => be.friendships.delete(key(accOf(i), accOf(j)));
    const inner = be.fetch;
    be.fetch = async (url, init = {}) => {
        const u = new URL(url);
        const res = (j, s = 200) => new Response(JSON.stringify(j), { status: s, headers: { "content-type": "application/json" } });
        if (u.origin === FAKE.BACKEND && init.headers?.["x-tagteam-key"] === FAKE.INGEST_KEY) {
            if (u.pathname === "/tagteam/ingest/friends/of") {
                be.ofCalls++;
                const a = JSON.parse(init.body).accountId;
                const list = [...be.friendships].map((k) => k.split("|")).filter((p) => p.includes(a)).map((p) => (p[0] === a ? p[1] : p[0]));
                return res({ ok: true, friends: list });
            }
            if (u.pathname === "/tagteam/ingest/friends/relation") {
                be.relCalls++;
                const b = JSON.parse(init.body);
                const hit = [...be.accounts.values()].find((x) => x.nick.toLowerCase() === String(b.nick).toLowerCase());
                if (!hit || hit.accountId === b.accountId) return res({ ok: false });
                return res({ ok: true, accountId: hit.accountId, nick: hit.nick, friends: be.friendships.has(key(b.accountId, hit.accountId)),
                    pendingToThem: be.pending.has(`${b.accountId}>${hit.accountId}`), pendingToMe: be.pending.has(`${hit.accountId}>${b.accountId}`) });
            }
        }
        return inner(url, init);
    };
    return h;
}

test("friends: the hello brings the friends online (only friends) and tells them; status match / menu; offline at the drop", async () => {
    const h = friendsSetup();
    h.befriend(0, 1);
    h.befriend(0, 2);
    const A = await h.player(0);
    assert.deepEqual(A.last("friends"), { t: "friends", known: true, list: [] });
    const B = await h.player(1);
    assert.deepEqual(B.last("friends").list, [{ nick: "M0", s: "on" }]);
    assert.deepEqual(A.last("friendStatus"), { t: "friendStatus", nick: "M1", s: "on" });
    const C = await h.player(3); // not a friend of anybody: sees nobody, nobody hears of it
    assert.deepEqual(C.last("friends").list, []);
    assert.equal(A.all("friendStatus").filter((x) => x.nick === "M3").length, 0);
    await h.msg(B, { t: "status", s: "match" });
    assert.deepEqual(A.last("friendStatus"), { t: "friendStatus", nick: "M1", s: "match" });
    await h.msg(B, { t: "status", s: "match" }); // the same again: nothing sent
    assert.equal(A.all("friendStatus").filter((x) => x.s === "match").length, 1);
    await h.msg(B, { t: "status", s: "menu" });
    assert.equal(A.last("friendStatus").s, "on");
    await h.msg(A, { t: "friends" });
    assert.deepEqual(A.last("friends").list, [{ nick: "M1", s: "on" }]);
    await h.msg(B, { t: "status", s: "fighting" });
    assert.equal(B.last("error").code, "bad_status");
    await h.hub.webSocketClose(B);
    assert.deepEqual(A.last("friendStatus"), { t: "friendStatus", nick: "M1", s: "off" });
    assert.equal(h.be.ofCalls, 3); // once per hello, no clock
});

test("friends: friendPing asks the backend what links them, tells the other one friendsDirty, keeps presence right; no answer to the sender; rate", async () => {
    const h = friendsSetup();
    const A = await h.player(0), B = await h.player(1);
    // A asked B for friendship (backend), then pings: B looks at his list; A hears nothing
    h.be.pending.add(`${accOf(0)}>${accOf(1)}`);
    const before = A.sent.length;
    await h.msg(A, { t: "friendPing", nick: "m1" });
    assert.deepEqual(B.last("friendsDirty"), { t: "friendsDirty" });
    assert.equal(A.sent.length, before, "the sender gets nothing back");
    // B accepts (backend) and pings: both see each other at once
    h.be.pending.clear();
    h.befriend(0, 1);
    await h.msg(B, { t: "friendPing", nick: "M0" });
    assert.equal(A.all("friendsDirty").length, 1);
    assert.deepEqual(B.last("friendStatus"), { t: "friendStatus", nick: "M0", s: "on" });
    assert.deepEqual(A.last("friendStatus"), { t: "friendStatus", nick: "M1", s: "on" });
    await h.msg(B, { t: "status", s: "match" });
    assert.equal(A.last("friendStatus").s, "match");
    // A removes B and pings: B refreshes; presence no longer flows
    h.unfriend(0, 1);
    await h.msg(A, { t: "friendPing", nick: "M1" });
    assert.equal(B.all("friendsDirty").length, 2);
    const n = A.all("friendStatus").length;
    await h.msg(B, { t: "status", s: "menu" });
    assert.equal(A.all("friendStatus").length, n, "not friends any more: no presence");
    // unknown nick / bad nick: nothing to anybody
    await h.msg(A, { t: "friendPing", nick: "nobody_here" });
    await h.msg(A, { t: "friendPing", nick: "bad nick!" });
    assert.equal(A.last("error").code, "bad_nick");
    // 10 per minute
    for (let i = 0; i < 10; i++) await h.msg(A, { t: "friendPing", nick: "M1" });
    assert.equal(A.last("error").code, "friend_ping_rate");
});

test("friends: partyLobby {code, nick} reaches only a friend who is online (not a stranger); 5 s per friend (owner 2026-12-02, limites13); the partner path unchanged", async () => {
    const h = friendsSetup();
    h.befriend(0, 1);
    const A = await h.player(0), B = await h.player(1), C = await h.player(2);
    await h.msg(A, { t: "partyLobby", code: "ABCDE", nick: "M1" });
    assert.deepEqual(B.last("partyLobby"), { t: "partyLobby", code: "ABCDE", from: "M0", friend: true });
    assert.deepEqual(A.last("partyLobbySent"), { t: "partyLobbySent", code: "ABCDE", nick: "M1" });
    await h.c.advance?.(0);
    h.c.t += 6_000;
    await h.msg(A, { t: "partyLobby", code: "ABCDE", nick: "M2" }); // M2 is online but not a friend
    assert.equal(A.last("error").code, "not_friend_online");
    assert.equal(C.last("partyLobby"), undefined);
    await h.msg(A, { t: "partyLobby", code: "ABCDE", nick: "M1" }); // 6 s after the first: the same friend may get it again (5 s)
    assert.equal(B.all("partyLobby").length, 2);
    h.c.t += 3_000;
    await h.msg(A, { t: "partyLobby", code: "ABCDE", nick: "M1" }); // 3 s later: wait
    assert.equal(A.last("error").code, "party_lobby_wait");
    assert.ok(A.last("error").retryInMs <= 2_000 && A.last("error").retryInMs > 0);
    assert.equal(B.all("partyLobby").length, 2);
    h.c.t += 2_000;
    await h.msg(A, { t: "partyLobby", code: "ABCDE", nick: "M1" });
    assert.equal(B.all("partyLobby").length, 3);
    await h.hub.webSocketClose(B);
    h.c.t += 31_000;
    await h.msg(A, { t: "partyLobby", code: "ABCDE", nick: "M1" });
    assert.equal(A.last("error").code, "not_friend_online");
    // the group partner's path (no nick) as before: no group = no_party
    await h.msg(C, { t: "partyLobby", code: "ABCDE" });
    assert.equal(C.last("error").code, "no_party");
});

test("limites13: lobby invitations 10 a second and 100 an hour per account (owner 2026-12-02); over it = party_lobby_wait, never a disconnection", async () => {
    const h = friendsSetup();
    for (let i = 1; i <= 12; i++) h.befriend(0, i);
    const A = await h.player(0);
    const F = [];
    for (let i = 1; i <= 12; i++) F.push(await h.player(i));
    const got = () => F.reduce((n, w) => n + w.all("partyLobby").length, 0);
    // 10 in the same second, each to another friend: all arrive
    const start = h.c.t;
    for (let i = 1; i <= 10; i++) await h.msg(A, { t: "partyLobby", code: "ABCDE", nick: `M${i}` });
    assert.equal(got(), 10);
    // the 11th in that second: refused with its wait, no disconnection
    await h.msg(A, { t: "partyLobby", code: "ABCDE", nick: "M11" });
    assert.equal(A.last("error").code, "party_lobby_wait");
    assert.ok(A.last("error").retryInMs > 0 && A.last("error").retryInMs <= 1000);
    assert.equal(A.last("error").hour, undefined);
    assert.equal(got(), 10);
    // 25 more in the same 10 s (refused): still connected (36 invitation messages; the generic cut is 20 per 10 s)
    for (let i = 0; i < 25; i++) await h.msg(A, { t: "partyLobby", code: "ABCDE", nick: "M12" });
    assert.equal(A.closed, null, "invitations over the limit never cut the connection");
    assert.equal(A.all("error").filter((e) => e.code === "rate_limited").length, 0);
    await h.msg(A, { t: "friends" }); // the other messages keep their own window
    assert.equal(A.last("friends").t, "friends");
    // a second later the 11th friend gets it
    h.c.t += 1001;
    await h.msg(A, { t: "partyLobby", code: "ABCDE", nick: "M11" });
    assert.equal(got(), 11);
    // up to 100 in the hour (rounds of 10, 5 s apart so the same friend may get it again)
    h.c.t += 10_001; // (a new 10 s message window after the 37 above)
    while (got() < 100) {
        h.c.t += 5_001;
        for (let i = 1; i <= 10 && got() < 100; i++) await h.msg(A, { t: "partyLobby", code: "ABCDE", nick: `M${i}` });
    }
    assert.equal(got(), 100);
    h.c.t += 5_001;
    await h.msg(A, { t: "partyLobby", code: "ABCDE", nick: "M1" });
    assert.equal(A.last("error").code, "party_lobby_wait");
    assert.equal(A.last("error").hour, true);
    assert.ok(A.last("error").retryInMs > 60_000);
    assert.equal(got(), 100);
    assert.equal(A.closed, null);
    // an hour after the first ones: allowed again
    h.c.t = start + 3600_000 + 1;
    await h.msg(A, { t: "partyLobby", code: "ABCDE", nick: "M1" });
    assert.equal(got(), 101);
    // a flood far over any human pace (more than 40 in 10 s) is still cut, as before
    for (let i = 0; i < 45; i++) await h.msg(A, { t: "partyLobby", code: "ABCDE", nick: "M2" });
    assert.notEqual(A.closed, null);
});

test("limites13: the group partner's lobby code shares the limits (5 s to the partner, 10 a second per account)", async () => {
    const h = mmSetup();
    const p0 = await h.player(0), p1 = await h.player(1);
    await h.msg(p0, { t: "party", op: "create" });
    await h.msg(p1, { t: "party", op: "join", code: p0.last("party").code });
    await h.msg(p1, { t: "partyLobby", code: "AB2CD" });
    assert.equal(p0.all("partyLobby").length, 1);
    h.c.t += 4_000;
    await h.msg(p1, { t: "partyLobby", code: "AB2CD" });
    assert.equal(p1.last("error").code, "party_lobby_wait");
    assert.ok(p1.last("error").retryInMs <= 1000);
    h.c.t += 1_001;
    await h.msg(p1, { t: "partyLobby", code: "AB2CD" });
    assert.equal(p0.all("partyLobby").length, 2);
});

test("friends: a backend without the routes = no presence lists (known:false), friendPing still reaches a connected nick", async () => {
    const h = mmSetup();
    const inner = h.be.fetch; // an older backend: friends/of and relation answer 404 (Nest's "Cannot POST")
    h.be.fetch = async (url, init) => (/\/ingest\/friends\/(of|relation)$/.test(new URL(url).pathname)
        ? new Response(JSON.stringify({ statusCode: 404, message: "Cannot POST" }), { status: 404, headers: { "content-type": "application/json" } })
        : inner(url, init));
    const A = await h.player(0), B = await h.player(1);
    assert.deepEqual(A.last("friends"), { t: "friends", known: false, list: [] });
    await h.msg(A, { t: "friendPing", nick: "M1" });
    assert.deepEqual(B.last("friendsDirty"), { t: "friendsDirty" });
});
