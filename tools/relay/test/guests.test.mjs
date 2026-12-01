// Part menus12: players without an account (guests) in the Lobby and Quick Match, and the cosmetics of a session where
// some places have no account (ONLINE_DECISIONS 2026-11-29: "cada jugador con cuenta muestra sus skins y accesorios; las
// CPU y los invitados salen con traje base"). Fake backend and fake clock (fakes.mjs, mmfakes.mjs): nothing leaves.
import test from "node:test";
import assert from "node:assert/strict";
import { setup } from "./fakes.mjs";
import { mmSetup } from "./mmfakes.mjs";
import { guestIdentity } from "../src/util.js";

const CAPS = ["cosmetics", "zeni"];
const PC = (k) => k.toString(16).padStart(2, "0").repeat(16); // a copy's contract "pc": 32 hex
const hexId = (k) => (`b${k}`).padEnd(24, "0");
const fight = (n = 1) => ({ t: "fight", n, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s })) });
const result = (n, winnerTeam = 0) => ({
    t: "result", n, hash: "9f".repeat(16),
    r: { winnerTeam, durationSec: 312, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s, leftAtFrame: null })) },
});
const hello = (token, pc, extra = {}) => ({ t: "hello", p: 1, token, game: { version: "0.1.0", fp: "ab".repeat(16) }, caps: CAPS, ...(pc ? { pc } : {}), ...extra });

// a per-IP gate as the Worker's (worker.js Gate): `n` guest hellos, then 429
function fakeGate(n) {
    let used = 0;
    return { idFromName: (x) => x, get: () => ({ fetch: async (u) => (new URL(u).searchParams.get("kind") === "guest" && used++ >= n ? new Response("{}", { status: 429 }) : new Response("{}", { status: 200 })) }) };
}

test("guests: on by default with a backend, the same guest-<number> for the same PC, GUESTS=0 turns them off", async () => {
    const h = setup();
    const w0 = await h.connect(true);
    await h.msg(w0, hello("guest", PC(1)));
    const nick = w0.last("welcome")?.nick;
    assert.match(nick, /^guest-\d{4}$/);
    assert.equal(nick, (await guestIdentity(PC(1))).nick);
    const w1 = await h.connect();
    await h.msg(w1, hello("guest", PC(2)));
    assert.match(w1.last("welcome").nick, /^guest-\d{4}$/);
    // a malformed pc: a random guest (no error)
    const w2 = await h.connect();
    await h.msg(w2, hello("guest", "not-a-pc"));
    assert.match(w2.last("welcome").nick, /^guest-\d{4}$/);
    const off = setup({ GUESTS: "0" });
    const x = await off.connect(true);
    await off.msg(x, hello("guest", PC(1)));
    assert.equal(x.last("error").code, "guests_disabled");
});

test("guests: the per-IP limit (each hello costs a request): too_many_guests past it", async () => {
    const h = setup({ GATE: fakeGate(2) });
    const ws = [await h.connect(true)];
    await h.msg(ws[0], hello("guest", PC(1)));
    ws.push(await h.connect());
    await h.msg(ws[1], hello("guest", PC(2)));
    ws.push(await h.connect());
    await h.msg(ws[2], hello("guest", PC(3)));
    assert.ok(ws[0].last("welcome") && ws[1].last("welcome"));
    assert.equal(ws[2].last("error").code, "too_many_guests");
    // an account is not limited by the guests' gate
    const a = await h.connect();
    await h.msg(a, hello("token-player-0-xxxxxxxx"));
    assert.ok(a.last("welcome"));
});

test("cosmetics with guests: one call with the accounts only; the guests' places are none (base); the guests see the accounts' pieces; no result goes to the backend", async () => {
    const h = setup({ COSM_EARLY: "0" });
    h.be.cosm = (body) => ({
        expiresAt: "2026-11-25T21:10:00.000Z",
        accounts: body.accountIds.map((a) => ({ accountId: a, ok: true, chars: { 5: { skins: {}, acc: { head: hexId(1) } }, 7: { skins: {}, acc: {} } } })),
        items: {
            [hexId(1)]: {
                itemId: hexId(1), slug: "test-1", type: "accessory", version: 2, skin: null,
                accessory: { part: "head", allowChars: null, denyChars: [] }, available: true,
                files: [{ role: "main", sha256: "a".repeat(64), size: 1000, sha256Cipher: "c".repeat(64), sizeCipher: 1016, alg: "AES-256-GCM", iv: "I".repeat(16), key: "S".repeat(43) + "=", url: `https://acct.r2.cloudflarestorage.com/bucket/c/${"c".repeat(64)}?X-Amz-Signature=${"f".repeat(64)}` }],
            },
        },
    });
    const ws = [await h.connect(true)];
    await h.msg(ws[0], hello("token-player-0-xxxxxxxx"));                         // slot 0: an account
    ws.push(await h.connect()); await h.msg(ws[1], hello("guest", PC(1)));        // slot 1: a guest
    ws.push(await h.connect()); await h.msg(ws[2], hello("token-player-2-xxxxxxxx")); // slot 2: an account
    ws.push(await h.connect()); await h.msg(ws[3], hello("guest", PC(2)));        // slot 3: a guest
    for (let i = 0; i < 4; i++) await h.ready(ws[i], i, i === 0 ? { cfg: { rules: 7 } } : {});
    assert.ok(ws[3].last("start"));
    await h.msg(ws[0], fight(1));
    assert.equal(h.be.cosmCalls.length, 1);
    const asked = h.be.cosmCalls[0].accountIds;
    assert.equal(asked.length, 2, "only the two accounts");
    // a guest's copy (slot 1) gets slot 0's piece (as any rival would) and "none" for the other guest
    const g = ws[1].all("cosmetics").filter((m) => m.n === 1);
    assert.ok(g.some((m) => m.slot === 0 && m.state !== "none"), "the account's piece reaches the guest");
    assert.ok(g.some((m) => m.slot === 3 && m.state === "none"), "the other guest: base costume");
    // an account's copy gets "none" for both guests (no slot gets another's pieces)
    const a = ws[2].all("cosmetics").filter((m) => m.n === 1);
    for (const s of [1, 3]) assert.ok(a.filter((m) => m.slot === s).every((m) => m.state === "none"), `slot ${s}: none`);
    assert.ok(a.some((m) => m.slot === 0 && m.state !== "none"));
    for (let i = 0; i < 4; i++) await h.msg(ws[i], result(1));
    await h.advance(60_000);
    assert.equal(h.be.ingest.filter((x) => x.path === "/tagteam/ingest/match").length, 0, "a fight with guests is not reported (the backend takes accounts only)");
});

test("hub: a guest is in the same Quick Match queue as the accounts (not a dev queue); ranked, friends and invitations need an account", async () => {
    const h = mmSetup();
    const g = await h.connect();
    await h.msg(g, { t: "hello", p: 1, token: "guest", pc: PC(9), caps: ["mm"], game: { version: "0.1.0", fp: "ab".repeat(16) } });
    const wel = g.last("welcome");
    assert.ok(wel, "welcome");
    assert.match(g.att?.nick ?? wel.nick ?? "guest-0000", /^guest-\d{4}$/);
    await h.search(g, "ranked");
    assert.equal(g.last("error").code, "ranked_needs_account");
    await h.msg(g, { t: "friendPing", nick: "Someone" });
    await h.msg(g, { t: "friends" });
    await h.msg(g, { t: "invite", nick: "Someone" });
    const codes = g.all("error").map((e) => e.code);
    assert.ok(codes.includes("friends_need_account"), "friends refused: " + codes.join());
    assert.ok(codes.includes("invite_needs_account"), "invite refused: " + codes.join());
    // quick: a guest and three accounts make one match
    const ws = [g];
    for (const i of [0, 1, 2]) { const w = await h.player(i); ws.push(w); }
    for (const w of ws) await h.search(w, "quick");
    await h.advance(5_000);
    assert.ok(ws.every((w) => w.last("found")), "the guest and the accounts were matched together");
});
