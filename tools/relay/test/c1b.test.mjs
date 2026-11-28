// Part C1b: the cosmetics manifest BEFORE the character selection closes (when the session starts and when a fight
// closes), so the first fight of a session already shows the other players' skins and accessories (PROTOCOL.md 9).
// Fake backend, fake clock, no network.
import test from "node:test";
import assert from "node:assert/strict";
import { setup } from "./fakes.mjs";
import { COSM_LIMITS, peerMessages, readSession } from "../src/cosmetics.js";

const CAPS = ["cosmetics", "zeni"];
const GAME_JTOKS = 4096; // port/src/gs/net_relay4.c (part T4): tokens of ONE relay message
const hexId = (k) => (`e${k}`).padEnd(24, "0");
const sha = (c) => c.repeat(64);
const KEY = "S".repeat(43) + "=", IV = "I".repeat(16);
const fight = (n = 1, chars = [5, 6, 7, 8]) => ({ t: "fight", n, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: chars[s] })) });
const result = (n, chars = [5, 6, 7, 8]) => ({
    t: "result", n, hash: "9f".repeat(16),
    r: { winnerTeam: 0, durationSec: 312, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: chars[s], leftAtFrame: null })) },
});
const file = (c, url) => ({ role: "main", sha256: sha("a"), size: 1000, sha256Cipher: sha(c), sizeCipher: 1016, alg: "AES-256-GCM", iv: IV, key: KEY, url: url ?? `/tagteam/files/c/${sha(c)}?exp=1&sig=x` });
const hat = (k) => ({ itemId: hexId(k), slug: `hat-${k}`, type: "accessory", version: 1, skin: null, accessory: { part: "head", allowChars: null, denyChars: null }, available: true, files: [file("c")] });

// slot k wears hat k on character 5 + k (and slot 3 nothing)
function wardrobe(h) {
    h.be.cosm = (body) => ({
        expiresAt: "2026-11-25T21:10:00.000Z",
        accounts: body.accountIds.map((a, k) => ({ accountId: a, ok: true, chars: k < 3 ? { [5 + k]: { skins: {}, acc: { head: hexId(k) } } } : {} })),
        items: { [hexId(0)]: hat(0), [hexId(1)]: hat(1), [hexId(2)]: hat(2) },
    });
}
async function fourWith(h, caps = [CAPS, CAPS, CAPS, CAPS]) {
    const ws = [await h.connect(true)];
    const hello = (w, i) => h.msg(w, { t: "hello", p: 1, token: `token-player-${i}-xxxxxxxx`, game: { version: "0.1.0", fp: "ab".repeat(16) }, ...(caps[i] ? { caps: caps[i] } : {}) });
    await hello(ws[0], 0);
    for (let i = 1; i < 4; i++) { ws.push(await h.connect()); await hello(ws[i], i); }
    for (let i = 0; i < 4; i++) await h.ready(ws[i], i, i === 0 ? { cfg: { rules: 7 } } : {});
    return ws;
}
// JSON tokens as the game's reader counts them (net_relay4.c j_val): every value, and every object key
function tokens(v) {
    if (Array.isArray(v)) return 1 + v.reduce((t, x) => t + tokens(x), 0);
    if (v && typeof v === "object") return 1 + Object.entries(v).reduce((t, [, x]) => t + 1 + tokens(x), 0);
    return 1;
}

test("C1b: the session starts -> ONE backend call and every copy gets the 4 slots with early:true BEFORE any fight; the first fight then makes no call", async () => {
    const h = setup();
    wardrobe(h);
    const ws = await fourWith(h);
    assert.equal(h.be.cosmCalls.length, 1, "one call when the session starts (before the selection)");
    assert.equal(h.be.cosmCalls[0].characters, undefined, "no character filter (the selection is not known; the forms are other ids)");
    for (let c = 0; c < 4; c++) {
        const got = ws[c].all("cosmetics");
        assert.equal(got.length, 4, `copy ${c}`);
        assert.ok(got.every((m) => m.n === 1 && m.early === true), "for fight 1, marked early");
        assert.equal(ws[c].all("fight").length, 0, "no fight yet");
        const s0 = got.find((m) => m.slot === 0);
        if (c !== 0) {
            assert.deepEqual(s0.chars, { 5: { skins: {}, acc: { head: hexId(0) } } });
            assert.equal(s0.items[hexId(0)].files[0].key, KEY);
            assert.equal(s0.character, null, "nobody has picked yet");
        } else assert.equal(s0.self, true);
    }
    h.c.t += 90_000; // a minute and a half of punching + selection
    await h.msg(ws[0], fight(1));
    assert.equal(h.be.cosmCalls.length, 1, "the early manifest is fresh: no call at the fight");
    assert.equal(ws[1].all("cosmetics").length, 4, "nothing more sent");
});

test("C1b: a fight closes -> the next fight's manifest (early, with the last fight's characters) before its selection closes; the next fight makes no call", async () => {
    const h = setup();
    wardrobe(h);
    const ws = await fourWith(h);
    h.c.t += 60_000;
    await h.msg(ws[0], fight(1));
    h.c.t += 180_000;
    for (let i = 0; i < 4; i++) await h.msg(ws[i], result(1));
    assert.equal(ws[0].last("fightDone").n, 1);
    assert.equal(h.be.cosmCalls.length, 2, "start + after fight 1");
    const second = ws[2].all("cosmetics").filter((m) => m.n === 2);
    assert.equal(second.length, 4);
    assert.ok(second.every((m) => m.early === true));
    assert.equal(second.find((m) => m.slot === 1).character, 6, "the last fight's character, a first guess");
    h.c.t += 40_000;
    await h.msg(ws[0], fight(2));
    assert.equal(h.be.cosmCalls.length, 2, "fresh: no call at fight 2");
});

test("C1b: a long selection (past the freshness) -> the fight makes its own call as in C1 (new 10-minute addresses)", async () => {
    const h = setup();
    wardrobe(h);
    const ws = await fourWith(h);
    h.c.t += COSM_LIMITS.EARLY_FRESH_MS + 1000;
    await h.msg(ws[0], fight(1));
    assert.equal(h.be.cosmCalls.length, 2);
    const atFight = ws[3].all("cosmetics").filter((m) => !m.early);
    assert.equal(atFight.length, 4);
    assert.equal(atFight.find((m) => m.slot === 0).character, 5, "now with the fight's character");
});

test("C1b: a fight that closes within 20 s of the last call -> no early call (and no 'none'); the next fight calls as in C1", async () => {
    const h = setup();
    wardrobe(h);
    const ws = await fourWith(h);
    h.c.t += 5_000;
    await h.msg(ws[0], fight(1));
    h.c.t += 5_000; // a 5-second fight: within 20 s of the start's call
    for (let i = 0; i < 4; i++) await h.msg(ws[i], result(1));
    assert.equal(h.be.cosmCalls.length, 1);
    assert.equal(ws[1].all("cosmetics").filter((m) => m.n === 2).length, 0, "nothing sent (no 'none rate' either)");
    h.c.t += 30_000;
    await h.msg(ws[0], fight(2));
    assert.equal(h.be.cosmCalls.length, 2, "fight 2 calls");
    assert.ok(ws[1].all("cosmetics").filter((m) => m.n === 2).every((m) => !m.early && m.state === "ok"));
});

test("C1b: the backend fails before the selection -> nothing sent, and the fight's call is NOT held back by the 20 s", async () => {
    const h = setup();
    wardrobe(h);
    h.be.cosmFail = [500, 500]; // the early call and its retry
    const ws = await fourWith(h);
    assert.equal(h.be.cosmCalls.length, 2);
    assert.ok(ws.every((w) => w.all("cosmetics").length === 0), "no 'none' before the selection");
    h.c.t += 3_000; // within 20 s
    await h.msg(ws[0], fight(1));
    assert.equal(h.be.cosmCalls.length, 3, "the fight tries");
    assert.ok(ws[1].all("cosmetics").every((m) => m.state === "ok" && !m.early));
});

test("C1b: nobody declared cosmetics (today's game) -> no call at the start either; guests never; COSM_EARLY=0 -> C1 as before", async () => {
    const h = setup();
    wardrobe(h);
    const ws = await fourWith(h, [null, null, null, null]);
    await h.msg(ws[0], fight(1));
    assert.equal(h.be.cosmCalls.length, 0);
    assert.ok(ws.every((w) => w.all("cosmetics").length === 0));
    const g = setup({ DEV_ALLOW_GUESTS: "1", TAGTEAM_BACKEND_URL: "" });
    g.be.cosm = () => { throw new Error("must not be called"); };
    const gw = [await g.connect(true)];
    await g.msg(gw[0], { t: "hello", p: 1, token: "guest", game: { version: "0.1.0", fp: "ab".repeat(16) }, caps: CAPS });
    for (let i = 1; i < 4; i++) { gw.push(await g.connect()); await g.msg(gw[i], { t: "hello", p: 1, token: "guest", game: { version: "0.1.0", fp: "ab".repeat(16) }, caps: CAPS }); }
    for (let i = 0; i < 4; i++) await g.ready(gw[i], i);
    assert.equal(g.be.cosmCalls.length, 0);
    const o = setup({ COSM_EARLY: "0" });
    wardrobe(o);
    const ow = await fourWith(o);
    assert.equal(o.be.cosmCalls.length, 0, "off: nothing at the start");
    await o.msg(ow[0], fight(1));
    assert.equal(o.be.cosmCalls.length, 1);
    assert.ok(ow[1].all("cosmetics").every((m) => m.early === undefined));
});

test("C1b: one copy without the capability gets nothing new; the 3 others get the early manifest", async () => {
    const h = setup();
    wardrobe(h);
    const ws = await fourWith(h, [CAPS, null, CAPS, CAPS]);
    assert.equal(h.be.cosmCalls.length, 1);
    assert.equal(ws[1].all("cosmetics").length, 0);
    assert.equal(ws[2].all("cosmetics").length, 4);
});

test("C1b sizes: the largest cosmetics message the Worker makes fits the game's reader (4096 tokens) and 32 KB", () => {
    // 64 items in one slot (the cap), short local addresses (the most items per message), each accessory with allow and
    // deny lists of 20 characters, a skin with 2 files: the densest manifest
    const a = "cc00010000000000000000ab";
    const items = {}, accChars = {};
    for (let i = 0; i < 64; i++) {
        const id = hexId(100 + i);
        const isSkin = i % 8 === 7;
        items[id] = isSkin
            ? { itemId: id, slug: `skin-${i}`, type: "skin", version: 3, skin: { character: i, costume: 0 }, accessory: null, available: true, files: [file("e"), { ...file("f"), role: "damaged" }] }
            : { ...hat(100 + i), accessory: { part: "head", allowChars: Array.from({ length: 20 }, (_, k) => k), denyChars: Array.from({ length: 20 }, (_, k) => 140 + k) } };
        accChars[i] = isSkin ? { skins: { 0: id }, acc: {} } : { skins: {}, acc: { head: id } };
    }
    const entry = readSession({ expiresAt: "2026-11-25T21:10:00.000Z", accounts: [{ accountId: a, ok: true, chars: accChars }], items }, [a]).get(a);
    const msgs = peerMessages(1, 0, entry, "2026-11-25T21:10:00.000Z", 5, true);
    let worst = 0, worstBytes = 0;
    for (const m of msgs) {
        const b = new TextEncoder().encode(JSON.stringify(m)).length;
        worst = Math.max(worst, tokens(m));
        worstBytes = Math.max(worstBytes, b);
        assert.ok(b <= COSM_LIMITS.MSG_MAX_BYTES);
    }
    console.log(`# C1b sizes: densest manifest (64 items, allow/deny lists of 20): ${msgs.length} message(s), worst ${worst} tokens / ${worstBytes} bytes (game reader ${GAME_JTOKS} tokens)`);
    assert.ok(worst < GAME_JTOKS, `${worst} tokens`);
    // and the typical case: a whole wardrobe (7 parts + a skin with 2 files) with R2's long presigned addresses
    const r2 = (c) => `https://acct.r2.cloudflarestorage.com/bucket/c/${sha(c)}?X-Amz-Algorithm=AWS4-HMAC-SHA256&X-Amz-Credential=${"k".repeat(60)}&X-Amz-Date=20261125T210000Z&X-Amz-Expires=600&X-Amz-SignedHeaders=host&X-Amz-Signature=${"f".repeat(64)}`;
    const w = {}, wc = { skins: {}, acc: {} };
    ["head", "face", "neck", "back", "wrist_left", "wrist_right", "waist"].forEach((part, i) => {
        const id = hexId(200 + i);
        w[id] = { ...hat(200 + i), accessory: { part, allowChars: null, denyChars: null }, files: [file("c", r2("c"))] };
        wc.acc[part] = id;
    });
    w[hexId(299)] = { itemId: hexId(299), slug: "skin", type: "skin", version: 1, skin: { character: 5, costume: 0 }, accessory: null, available: true, files: [file("e", r2("e")), { ...file("f", r2("f")), role: "damaged" }] };
    wc.skins[0] = hexId(299);
    const e2 = readSession({ expiresAt: "x", accounts: [{ accountId: a, ok: true, chars: { 5: wc } }], items: w }, [a]).get(a);
    const [m2] = peerMessages(1, 0, e2, null, 5, true);
    console.log(`# C1b sizes: a whole wardrobe with R2 addresses: ${tokens(m2)} tokens / ${JSON.stringify(m2).length} bytes`);
    assert.ok(tokens(m2) < 768, "even the old reader's 768 would take it");
});
