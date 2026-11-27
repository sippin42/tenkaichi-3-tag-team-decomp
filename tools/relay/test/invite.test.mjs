// Part W1b: invitation to a group by nick through the Hub (fake backend with POST /tagteam/ingest/friends/invite-check).
import test from "node:test";
import assert from "node:assert/strict";
import { accOf, mmSetup } from "./mmfakes.mjs";

const invite = (h, ws, nick) => h.msg(ws, { t: "invite", nick });
const reply = (h, ws, accept) => h.msg(ws, { t: "inviteReply", id: ws.last("invited").id, accept });

test("W1b invite accepted: B (connected) gets 'invited' with A's nick and letter; accepting forms the group, A leads; the group then searches", async () => {
    const h = mmSetup();
    h.points(0, 6000);
    const A = await h.player(0), B = await h.player(1);
    await invite(h, A, "m1");
    const sent = A.last("inviteSent");
    assert.deepEqual([sent.nick, sent.expiresInS], ["m1", 60]);
    const got = B.last("invited");
    assert.deepEqual([got.id, got.from.nick, got.from.letter, got.expiresInS], [sent.id, "M0", "B", 60]);
    await reply(h, B, true);
    assert.deepEqual(A.last("inviteResult"), { t: "inviteResult", id: sent.id, result: "accepted" });
    const pa = A.last("party"), pb = B.last("party");
    assert.equal(pa.code, pb.code);
    assert.deepEqual([pa.leader, pb.leader], [true, false]);
    assert.deepEqual(pb.members.map((x) => x.nick), ["M0", "M1"]);
    // the group searches like a group made by code: with 2 solos it is one team
    await h.search(A, "ranked", { rank: "any" });
    assert.equal(B.last("queued").group, true);
    const C = await h.player(2), D = await h.player(3);
    await h.search(C, "ranked", { rank: "any" });
    await h.search(D, "ranked", { rank: "any" });
    assert.deepEqual(B.last("found").teams.map((t) => t.map((x) => x.nick).sort()), [["M0", "M1"], ["M2", "M3"]]);
});

test("W1b declined: the inviter is told (decided); the same pair cannot be reached for 5 min (silent: no_answer)", async () => {
    const h = mmSetup();
    const A = await h.player(0), B = await h.player(1);
    await invite(h, A, "M1");
    await reply(h, B, false);
    assert.equal(A.last("inviteResult").result, "declined");
    assert.equal(A.last("party"), undefined);
    await h.advance(1000);
    await invite(h, A, "M1");
    const id = A.last("inviteSent").id;
    assert.equal(B.all("invited").length, 1, "not delivered during the cooldown");
    await h.advance(60_000);
    assert.deepEqual(A.last("inviteResult"), { t: "inviteResult", id, result: "no_answer" });
    await h.advance(5 * 60_000);
    await invite(h, A, "M1");
    assert.equal(B.all("invited").length, 2, "after 5 min it arrives again");
});

test("W1b no enumeration: an unknown nick, a disconnected account, a blocked one, a banned one and an unanswered one all look the same to the inviter", async () => {
    const h = mmSetup();
    h.be.blocks.add(`${accOf(2)}>${accOf(0)}`); // M2 blocked M0
    h.be.accounts.get("token-mm-3-xxxxxxxx").banned = true;
    const A = await h.player(0), B = await h.player(1), C = await h.player(2);
    // unknown, offline, blocked (3 open at most), then banned and connected-but-silent
    for (const n of ["nobody_here", "M5", "M2"]) await invite(h, A, n);
    await h.advance(60_000);
    assert.deepEqual(A.all("inviteResult").map((x) => x.result), ["no_answer", "no_answer", "no_answer"]);
    for (const n of ["M3", "M1"]) await invite(h, A, n);
    const sent = A.all("inviteSent");
    assert.equal(sent.length, 5);
    assert.ok(sent.every((x) => x.expiresInS === 60 && Object.keys(x).sort().join() === "expiresInS,id,nick,t"), "the same answer for every nick");
    assert.equal(C.last("invited"), undefined, "the account that blocked the inviter never hears of it");
    assert.ok(B.last("invited"));
    await h.advance(60_000);
    assert.deepEqual(A.all("inviteResult").map((x) => x.result), ["no_answer", "no_answer", "no_answer", "no_answer", "no_answer"]);
    assert.equal(B.last("inviteExpired").why, "timeout");
    assert.ok(!JSON.stringify(A.sent).includes(accOf(1)), "no account id to the client");
});

test("W1b abuse: not to oneself, at most 5 per minute and 3 open at once, one pending per nick, guests cannot; a non-member cannot answer", async () => {
    const h = mmSetup();
    const A = await h.player(0);
    await invite(h, A, "m0");
    assert.equal(A.last("error").code, "invite_self");
    await invite(h, A, "M1");
    await invite(h, A, "M1");
    assert.equal(A.last("error").code, "invite_pending");
    await invite(h, A, "M2");
    await invite(h, A, "M3");
    await invite(h, A, "M4");
    assert.equal(A.last("error").code, "invite_rate", "3 open at once");
    await h.advance(61_000);
    for (const n of ["M5", "M6", "M7", "M8", "M9"]) await invite(h, A, n);
    await invite(h, A, "M10");
    assert.equal(A.last("error").code, "invite_rate", "5 per minute");
    await invite(h, A, "");
    assert.equal(A.last("error").code, "bad_invite");
    assert.equal(A.closed, null, "none of these is fatal");
    const X = await h.player(6);
    await h.msg(X, { t: "inviteReply", id: A.last("inviteSent").id, accept: true });
    assert.equal(X.last("error").code, "no_such_invite");
    const g = mmSetup({ DEV_ALLOW_GUESTS: "1" });
    const G = await g.connect();
    await g.hello(G, "guest");
    await invite(g, G, "M1");
    assert.equal(G.last("error").code, "invite_needs_account");
});

test("W1b crossed invitations form the group at once (the first inviter leads); the inviter that leaves cancels; a full group or a searching one cannot be invited", async () => {
    const h = mmSetup();
    const A = await h.player(0), B = await h.player(1);
    await invite(h, A, "M1");
    await invite(h, B, "M0");
    assert.equal(A.last("party").leader, true);
    assert.equal(B.last("party").members.length, 2);
    assert.equal(A.last("inviteResult").result, "accepted");
    assert.equal(B.last("inviteResult").result, "accepted");
    // the inviter leaves the online menu before the answer
    const g = mmSetup();
    const P = await g.player(0), Q = await g.player(1);
    await invite(g, P, "M1");
    await g.drop(P);
    assert.equal(Q.last("inviteExpired").why, "cancelled");
    await g.msg(Q, { t: "inviteReply", id: Q.last("invited").id, accept: true });
    assert.equal(Q.last("error").code, "no_such_invite");
    // inviteCancel
    const R = await g.player(2);
    await invite(g, R, "M1");
    await g.msg(R, { t: "inviteCancel", id: R.last("inviteSent").id });
    assert.deepEqual([R.last("inviteResult").result, Q.last("inviteExpired").why], ["cancelled", "cancelled"]);
    // a searching account is not reached; once in a full group, the inviter cannot invite again
    const S = await g.player(3);
    await g.search(S, "quick");
    await invite(g, R, "M3");
    assert.equal(S.last("invited"), undefined);
    await g.msg(R, { t: "inviteCancel", id: R.last("inviteSent").id });
    await invite(g, R, "M1");
    await reply(g, Q, true);
    assert.equal(R.last("party").members.length, 2);
    await invite(g, R, "M4");
    assert.equal(R.last("error").code, "party_full");
});

test("W1b backend without the route: only nicks connected now (no block list); backend down: nothing is delivered (fail closed)", async () => {
    const h = mmSetup();
    h.be.noInvite = true;
    const A = await h.player(0), B = await h.player(1);
    await invite(h, A, "M1");
    assert.ok(B.last("invited"), "found among the connected nicks");
    const g = mmSetup();
    const P = await g.player(0), Q = await g.player(1);
    const realFetch = g.be.fetch;
    g.be.fetch = async (u, i) => (String(u).includes("invite-check") ? new Response("{}", { status: 503 }) : realFetch(u, i));
    await invite(g, P, "M1");
    assert.equal(Q.last("invited"), undefined);
    await g.advance(60_000);
    assert.equal(P.last("inviteResult").result, "no_answer");
});
