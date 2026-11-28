// Part C1: cosmetics of each slot (backend /ingest/cosmetics/session) and each player's Zeni (answer of /ingest/match)
// passed on to the copies that declare the capability in hello. Fake backend, no network.
import test from "node:test";
import assert from "node:assert/strict";
import { setup, FAKE } from "./fakes.mjs";
import { COSM_LIMITS, cleanItem, parseCaps, peerMessages, readSession, zeniMessage } from "../src/cosmetics.js";

const CAPS = ["cosmetics", "zeni"];
// (part C1b) these tests are about the fight's own call (C1): the early manifest (before the selection) is off here;
// test/c1b.test.mjs tests it
const C1 = { COSM_EARLY: "0" };
const accOf = (h, i) => h.be.accounts.get(`token-player-${i}-xxxxxxxx`).accountId;
const fight = (n = 1) => ({ t: "fight", n, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s })) });
const result = (n, winnerTeam = 0) => ({
    t: "result", n, hash: "9f".repeat(16),
    r: { winnerTeam, durationSec: 312, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s, leftAtFrame: null })) },
});
const hexId = (k) => (`b${k}`).padEnd(24, "0");
const sha = (c) => c.repeat(64);
const KEY = "S".repeat(43) + "=", IV = "I".repeat(16);
function item(k, type = "accessory", extra = {}) {
    const id = hexId(k);
    return {
        itemId: id, slug: `test-${k}`, type, version: 2,
        skin: type === "skin" ? { character: 5, costume: 0 } : null,
        accessory: type === "accessory" ? { part: "head", allowChars: null, denyChars: [40] } : null,
        available: true,
        files: [{ role: "main", sha256: sha("a"), size: 1000, sha256Cipher: sha("c"), sizeCipher: 1016, alg: "AES-256-GCM", iv: IV, key: KEY, url: `https://acct.r2.cloudflarestorage.com/bucket/c/${sha("c")}?X-Amz-Signature=${"f".repeat(64)}` }],
        ...extra,
    };
}

// four players; `caps[i]` = what copy i declares in hello
async function fourWith(h, caps = [CAPS, CAPS, CAPS, CAPS]) {
    const ws = [];
    ws.push(await h.connect(true));
    await h.msg(ws[0], { t: "hello", p: 1, token: "token-player-0-xxxxxxxx", game: { version: "0.1.0", fp: "ab".repeat(16) }, ...(caps[0] ? { caps: caps[0] } : {}) });
    for (let i = 1; i < 4; i++) {
        ws.push(await h.connect());
        await h.msg(ws[i], { t: "hello", p: 1, token: `token-player-${i}-xxxxxxxx`, game: { version: "0.1.0", fp: "ab".repeat(16) }, ...(caps[i] ? { caps: caps[i] } : {}) });
    }
    for (let i = 0; i < 4; i++) await h.ready(ws[i], i, i === 0 ? { cfg: { rules: 7 } } : {});
    return ws;
}

// backend: slot 0 wears a hat (item 1) on character 5; slot 1 a skin (item 2) on character 6; slot 2 nothing; slot 3 banned
function wardrobe(h) {
    h.be.cosm = (body) => ({
        expiresAt: "2026-11-25T21:10:00.000Z",
        accounts: body.accountIds.map((a, k) =>
            k === 3 ? { accountId: a, ok: false, reason: "banned" }
                : { accountId: a, ok: true, chars: k === 0 ? { 5: { skins: {}, acc: { head: hexId(1) } } } : k === 1 ? { 6: { skins: { 0: hexId(2) }, acc: {} } } : {} }),
        items: { [hexId(1)]: item(1), [hexId(2)]: item(2, "skin", { skin: { character: 6, costume: 0 } }) },
    });
}

test("C1 cosmetics: one backend call per fight with the 4 accounts (all their characters); each copy gets the other 3 with files, itself by hash only", async () => {
    const h = setup(C1);
    wardrobe(h);
    const ws = await fourWith(h);
    assert.equal(h.be.cosmCalls.length, 0, "nothing at start: the characters are not known yet");
    await h.msg(ws[0], fight(1));
    assert.equal(h.be.cosmCalls.length, 1);
    const call = h.be.cosmCalls[0];
    assert.deepEqual(call.accountIds, [0, 1, 2, 3].map((i) => accOf(h, i)));
    assert.equal(call.characters, undefined, "no character filter: the forms (other character ids) must come too");
    assert.match(call.sessionId, /^cf-[a-z2-7]{12}-1$/);
    // copy 2: slot 0's hat with everything to fetch it, slot 1's skin, slot 3 none, itself (nothing equipped) ok + empty
    const got = ws[2].all("cosmetics");
    assert.equal(got.length, 4);
    const s0 = got.find((m) => m.slot === 0), s1 = got.find((m) => m.slot === 1), s2 = got.find((m) => m.slot === 2), s3 = got.find((m) => m.slot === 3);
    assert.equal(s0.state, "ok");
    assert.deepEqual(s0.chars, { 5: { skins: {}, acc: { head: hexId(1) } } });
    assert.deepEqual(Object.keys(s0.items), [hexId(1)]);
    const f = s0.items[hexId(1)].files[0];
    assert.equal(f.key, KEY);
    assert.equal(f.iv, IV);
    assert.match(f.url, /^https:\/\//);
    assert.equal(s0.expiresAt, "2026-11-25T21:10:00.000Z");
    assert.deepEqual(Object.keys(s1.items), [hexId(2)]);
    assert.equal(s1.items[hexId(2)].type, "skin");
    assert.deepEqual(s3, { t: "cosmetics", n: 1, slot: 3, state: "none", why: "account" }, "banned: base costume, the reason is not told");
    assert.equal(s2.self, true);
    assert.deepEqual(s2.chars, {});
    // copy 0 about itself: ids and hashes, never its key or URL
    const self0 = ws[0].all("cosmetics").find((m) => m.slot === 0);
    assert.equal(self0.self, true);
    assert.deepEqual(self0.items[hexId(1)].files, [{ role: "main", sha256: sha("a"), size: 1000 }]);
    assert.ok(!JSON.stringify(self0).includes(KEY) && !JSON.stringify(self0).includes("X-Amz"));
    // nobody receives an account id, a nick of the backend's answer, or the ingest key
    const all = JSON.stringify(ws.map((w) => w.all("cosmetics")));
    for (let i = 0; i < 4; i++) assert.ok(!all.includes(accOf(h, i)));
    assert.ok(!all.includes(FAKE.INGEST_KEY) && !all.includes("banned"));
    // the answer (it has keys) is not kept in the object's storage
    assert.ok(![...h.ctx.storage.data.values()].some((v) => JSON.stringify(v).includes(KEY)));
});

test("C1 cosmetics: four accounts without cosmetics -> 'ok' with nothing; a copy without the capability gets nothing new", async () => {
    const h = setup(C1);
    h.be.cosm = (body) => ({ expiresAt: "2026-11-25T21:10:00.000Z", accounts: body.accountIds.map((a) => ({ accountId: a, ok: true, chars: {} })), items: {} });
    const ws = await fourWith(h, [CAPS, null, CAPS, ["zeni"]]);
    const before = ws[1].sent.length;
    await h.msg(ws[0], fight(1));
    assert.equal(h.be.cosmCalls.length, 1);
    for (const k of [0, 2]) {
        const got = ws[k].all("cosmetics");
        assert.equal(got.length, 4);
        assert.ok(got.every((m) => m.state === "ok" && Object.keys(m.items).length === 0));
    }
    assert.equal(ws[1].all("cosmetics").length, 0, "old game: nothing new");
    assert.deepEqual(ws[1].sent.slice(before).map((m) => m.t), ["fight"], "old game: exactly what it got before");
    assert.equal(ws[3].all("cosmetics").length, 0, "only zeni declared");
});

test("C1 cosmetics: no copy with the capability (today's game) -> the backend is never called", async () => {
    const h = setup(C1);
    wardrobe(h);
    const ws = await fourWith(h, [null, null, null, null]);
    await h.msg(ws[0], fight(1));
    assert.equal(h.be.cosmCalls.length, 0);
    assert.ok(ws.every((w) => w.all("cosmetics").length === 0));
});

test("C1 cosmetics: backend down / 500 / slow -> one retry at most, then 'none' (base costumes) and the fight goes on", async () => {
    for (const [name, prep, calls] of [
        ["500 twice", (b) => { b.cosmFail = [500, 500]; }, 2],
        ["network error twice", (b) => { b.cosmFail = [0, 0]; }, 2],
        ["404 (backend without the route)", (b) => { b.cosmFail = [404]; }, 1],
        ["401 (key)", (b) => { b.cosmFail = [401]; }, 1],
    ]) {
        const h = setup(C1);
        wardrobe(h);
        prep(h.be);
        const ws = await fourWith(h);
        await h.msg(ws[0], fight(1));
        assert.equal(h.be.cosmCalls.length, calls, name);
        const got = ws[1].all("cosmetics");
        assert.equal(got.length, 4, name);
        assert.ok(got.every((m) => m.state === "none" && m.why === "unavailable"), name);
        assert.equal(ws[1].last("fight").n, 1, "the fight was told before");
        for (let i = 0; i < 4; i++) await h.msg(ws[i], result(1));
        assert.equal(ws[0].last("fightDone").status, "ok", name);
    }
    // 500 then fine: the retry gets it
    const h = setup(C1);
    wardrobe(h);
    h.be.cosmFail = [503];
    const ws = await fourWith(h);
    await h.msg(ws[0], fight(1));
    assert.equal(h.be.cosmCalls.length, 2);
    assert.equal(ws[1].all("cosmetics").find((m) => m.slot === 0).state, "ok");
    // slow: the call is cut by the timeout (here 30 ms) and tried once more
    const h2 = setup({ ...C1, __testCosmTimeoutMs: 30 });
    wardrobe(h2);
    h2.be.cosmHang = new Promise(() => {});
    const ws2 = await fourWith(h2);
    const t0 = Date.now();
    await h2.msg(ws2[0], fight(1));
    assert.ok(Date.now() - t0 < 2000);
    assert.equal(h2.be.cosmCalls.length, 2);
    assert.ok(ws2[2].all("cosmetics").every((m) => m.state === "none" && m.why === "unavailable"));
});

test("C1 cosmetics: a slow answer that arrives after the session closed or the fight changed is thrown away", async () => {
    const h = setup(C1);
    wardrobe(h);
    let release;
    h.be.cosmHang = new Promise((r) => { release = r; });
    const ws = await fourWith(h);
    const pending = h.msg(ws[0], fight(1));
    await new Promise((r) => setTimeout(r, 5));
    await h.msg(ws[0], { t: "close" });
    release();
    await pending;
    assert.ok(ws.every((w) => w.all("cosmetics").length === 0));
});

test("C1 cosmetics: rate limit per session (one call per 20 s, 40 per session) and guests never call", async () => {
    const h = setup(C1);
    wardrobe(h);
    const ws = await fourWith(h);
    await h.msg(ws[0], fight(1));
    for (let i = 0; i < 4; i++) await h.msg(ws[i], result(1));
    await h.msg(ws[0], fight(2)); // right after: within 20 s
    assert.equal(h.be.cosmCalls.length, 1);
    assert.ok(ws[1].all("cosmetics").filter((m) => m.n === 2).every((m) => m.state === "none" && m.why === "rate"));
    for (let i = 0; i < 4; i++) await h.msg(ws[i], result(2));
    h.c.t += COSM_LIMITS.MIN_INTERVAL_MS;
    await h.msg(ws[0], fight(3));
    assert.equal(h.be.cosmCalls.length, 2);
    const g = setup({ ...C1, DEV_ALLOW_GUESTS: "1", TAGTEAM_BACKEND_URL: "" });
    g.be.cosm = () => { throw new Error("must not be called"); };
    const gw = [await g.connect(true)];
    await g.msg(gw[0], { t: "hello", p: 1, token: "guest", game: { version: "0.1.0", fp: "ab".repeat(16) }, caps: CAPS });
    for (let i = 1; i < 4; i++) { gw.push(await g.connect()); await g.msg(gw[i], { t: "hello", p: 1, token: "guest", game: { version: "0.1.0", fp: "ab".repeat(16) }, caps: CAPS }); }
    for (let i = 0; i < 4; i++) await g.ready(gw[i], i);
    await g.msg(gw[0], fight(1));
    assert.equal(g.be.cosmCalls.length, 0);
    assert.ok(gw.every((w) => w.all("cosmetics").length === 0), "guest sessions: nothing (no accounts)");
});

test("C1 hello caps: optional; malformed -> bad_message; unknown names ignored", async () => {
    assert.deepEqual(parseCaps(undefined), []);
    assert.deepEqual(parseCaps(["zeni", "future-thing", "zeni"]), ["zeni"]);
    assert.equal(parseCaps("zeni"), null);
    assert.equal(parseCaps(new Array(9).fill("zeni")), null);
    assert.equal(parseCaps([1]), null);
    const h = setup(C1);
    const w0 = await h.connect(true);
    await h.msg(w0, { t: "hello", p: 1, token: "token-player-0-xxxxxxxx", game: { version: "0.1.0", fp: "ab".repeat(16) }, caps: "cosmetics" });
    assert.deepEqual(w0.last("error"), { t: "error", code: "bad_message", detail: "caps" });
});

test("C1 backend answer checked: foreign accounts, bad files, http URLs, extra fields and oversize are not passed on", () => {
    const ids = [hexId(7), hexId(8)];
    const good = item(1);
    const json = {
        expiresAt: "2026-11-25T21:10:00.000Z",
        accounts: [
            { accountId: ids[0], ok: true, chars: { 5: { skins: {}, acc: { head: hexId(1), face: hexId(3), back: hexId(4) } }, 999: { skins: {}, acc: { head: hexId(1) } } } },
            { accountId: hexId(9), ok: true, chars: { 5: { skins: {}, acc: { head: hexId(1) } } } }, // not of this session
        ],
        items: {
            [hexId(1)]: { ...good, secret: "x" },
            [hexId(3)]: item(3, "accessory", { files: [{ ...good.files[0], url: "http://evil.example/x" }] }),
            [hexId(4)]: item(4, "accessory", { files: [{ ...good.files[0], key: "short" }] }),
        },
    };
    const per = readSession(json, ids);
    const a = per.get(ids[0]);
    assert.equal(a.ok, true);
    assert.deepEqual(Object.keys(a.chars), ["5"], "character 999 dropped");
    assert.equal(a.items.get(hexId(1)).secret, undefined, "only the contract's fields");
    assert.equal(a.items.get(hexId(3)).available, false, "http URL: not deliverable");
    assert.equal(a.items.get(hexId(4)).available, false, "bad key: not deliverable");
    assert.deepEqual(per.get(ids[1]), { ok: false }, "an account the answer does not name");
    assert.equal(cleanItem({ ...good }, hexId(2)), null, "itemId must match its key");
    // local store mode: a backend path, passed as it is (the game puts the API origin in front)
    const local = cleanItem(item(5, "accessory", { files: [{ ...good.files[0], url: `/tagteam/files/c/${sha("c")}?exp=1&sig=abc` }] }), hexId(5));
    assert.equal(local.available, true);
    // oversize: 24 items of ~2.5 KB (one per character) do not fit in 32 KB: 2 self-contained messages, the fight's character first
    const big = (k) => cleanItem(item(k, "accessory", { accessory: { part: "head", allowChars: Array.from({ length: 161 }, (_, i) => i), denyChars: null }, files: [{ ...good.files[0], url: `https://acct.r2.cloudflarestorage.com/c/${"x".repeat(1500)}` }] }), hexId(k));
    const entryOf = (count) => {
        const items = new Map(), chars = {};
        for (let k = 10; k < 10 + count; k++) { items.set(hexId(k), big(k)); chars[String(k)] = { skins: {}, acc: { head: hexId(k) } }; }
        return { ok: true, chars, items };
    };
    const size = (m) => new TextEncoder().encode(JSON.stringify(m)).length;
    const two = peerMessages(1, 0, entryOf(24), "x", 30);
    assert.equal(two.length, 2);
    assert.deepEqual(two.map((m) => [m.chunk, m.chunks]), [[1, 2], [2, 2]]);
    assert.ok(two.every((m) => size(m) <= COSM_LIMITS.MSG_MAX_BYTES && !m.partial && m.character === 30));
    assert.equal(two.reduce((t, m) => t + Object.keys(m.items).length, 0), 24, "nothing lost");
    assert.deepEqual(Object.keys(two[0].items)[0], hexId(30), "the character of this fight first");
    for (const m of two) for (const v of Object.values(m.chars)) for (const id of Object.values(v.acc)) assert.ok(m.items[id], "each message only points at its own items");
    // more than 64 items: partial, at most 4 messages
    const many = peerMessages(1, 0, entryOf(80), "x", 10);
    assert.ok(many.length <= COSM_LIMITS.CHUNKS_PER_SLOT && many.every((m) => m.partial && size(m) <= COSM_LIMITS.MSG_MAX_BYTES));
});

test("C1 zeni: after the match ingest, each capable copy gets ITS OWN Zeni only; old copies and copies that left get nothing", async () => {
    const h = setup(C1);
    const ws = await fourWith(h, [CAPS, CAPS, null, CAPS]);
    h.be.matchAnswer = (body) => ({
        status: "applied", matchId: body.matchId, pointsApplied: false, skippedReason: "casual",
        zeniApplied: true,
        zeni: body.players.map((p) => ({ accountId: p.accountId, delta: 100 + p.slot, capLost: 0, balanceAfter: 1000 + p.slot, breakdown: { base: 100, mech: p.slot } })),
    });
    await h.msg(ws[0], fight(1));
    await h.msg(ws[3], { t: "leave", frame: 100 });
    for (let i = 0; i < 3; i++) await h.msg(ws[i], result(1));
    await h.advance(1000); // the outbox sends the match
    assert.ok(h.be.ingest.some((x) => x.path === "/tagteam/ingest/match"));
    assert.deepEqual(ws[0].last("zeni"), { t: "zeni", n: 1, applied: true, delta: 100, capLost: 0, balanceAfter: 1000, breakdown: { base: 100, mech: 0 } });
    assert.equal(ws[1].last("zeni").delta, 101);
    assert.equal(ws[0].all("zeni").length, 1, "once");
    assert.equal(ws[2].all("zeni").length, 0, "old game");
    assert.equal(ws[3].all("zeni").length, 0, "left");
    assert.ok(!JSON.stringify(ws[0].all("zeni")).includes("1001"), "nobody else's balance");
});

test("C1 zeni: casual (no Zeni) passes on what the backend says; no zeni[] (duplicate / older backend) -> nothing; a retried ingest still sends it once", async () => {
    const h = setup(C1);
    const ws = await fourWith(h);
    h.be.matchAnswer = (body) => ({ status: "applied", matchId: body.matchId, zeniApplied: false, zeni: body.players.map((p) => ({ accountId: p.accountId, delta: 0, capLost: 0, balanceAfter: null, breakdown: null })) });
    h.be.ingestFail = [503]; // the match ingest fails once: the outbox retries it
    await h.msg(ws[0], fight(1));
    for (let i = 0; i < 4; i++) await h.msg(ws[i], result(1));
    await h.advance(1000);
    assert.equal(ws[0].all("zeni").length, 0, "not delivered yet");
    await h.advance(10_000);
    assert.deepEqual(ws[2].last("zeni"), { t: "zeni", n: 1, applied: false, delta: 0, capLost: 0, balanceAfter: null, breakdown: null });
    assert.equal(ws[2].all("zeni").length, 1);
    const h2 = setup(C1);
    const w2 = await fourWith(h2);
    h2.be.matchAnswer = (body) => ({ status: "duplicate", matchId: body.matchId });
    await h2.msg(w2[0], fight(1));
    for (let i = 0; i < 4; i++) await h2.msg(w2[i], result(1));
    await h2.advance(1000);
    assert.ok(w2.every((w) => w.all("zeni").length === 0));
});

test("C1 zeni: the session closed before the ingest was delivered -> nothing sent, nothing breaks", async () => {
    const h = setup(C1);
    const ws = await fourWith(h);
    h.be.matchAnswer = (body) => ({ status: "applied", zeniApplied: true, zeni: body.players.map((p) => ({ accountId: p.accountId, delta: 100, capLost: 0, balanceAfter: 100, breakdown: { base: 100 } })) });
    h.be.ingestFail = [503];
    await h.msg(ws[0], fight(1));
    for (let i = 0; i < 4; i++) await h.msg(ws[i], result(1));
    await h.msg(ws[0], { t: "close" });
    await h.advance(60_000);
    assert.ok(h.be.ingest.some((x) => x.path === "/tagteam/ingest/match" && x.status === 200));
    assert.ok(ws.every((w) => w.all("zeni").length === 0));
});

test("C1 zeni message: own entry only, checked shape", () => {
    const a = hexId(1), b = hexId(2);
    const json = { zeniApplied: true, zeni: [{ accountId: a, delta: 180, capLost: 20, balanceAfter: 50000, breakdown: { base: 100, perfect: 50 } }, { accountId: b, delta: 40, capLost: 0, balanceAfter: 77, breakdown: { base: 40 } }] };
    assert.deepEqual(zeniMessage(2, json, a), { t: "zeni", n: 2, applied: true, delta: 180, capLost: 20, balanceAfter: 50000, breakdown: { base: 100, perfect: 50 } });
    assert.equal(zeniMessage(2, json, hexId(3)), null);
    assert.equal(zeniMessage(2, { zeni: [{ accountId: a, delta: "1" }] }, a), null);
    assert.equal(zeniMessage(2, { zeni: [{ accountId: a, delta: 1, breakdown: { "bad-key": 1 } }] }, a), null);
    assert.equal(zeniMessage(2, { status: "duplicate" }, a), null);
});

test("C1 DEV_LOBBY_RANKED: ranked only against a local http backend; ignored with an https backend", async () => {
    const h = setup({ ...C1, DEV_LOBBY_RANKED: "1" }); // https backend (as production)
    const ws = await fourWith(h);
    await h.msg(ws[0], fight(1));
    for (let i = 0; i < 4; i++) await h.msg(ws[i], result(1));
    await h.advance(1000);
    assert.equal(h.be.ingest.find((x) => x.path === "/tagteam/ingest/match").body.mode, "casual");
    const local = "http://127.0.0.1:3999";
    const h2 = setup({ ...C1, DEV_LOBBY_RANKED: "1", TAGTEAM_BACKEND_URL: local });
    const f = h2.be.fetch;
    h2.env.__testFetch = (u, i) => f(String(u).replace(local, FAKE.BACKEND), i);
    h2.m = h2.rehydrate();
    const w2 = await fourWith(h2);
    await h2.msg(w2[0], fight(1));
    for (let i = 0; i < 4; i++) await h2.msg(w2[i], result(1));
    await h2.advance(1000);
    const body = h2.be.ingest.find((x) => x.path === "/tagteam/ingest/match").body;
    assert.equal(body.mode, "ranked");
    assert.equal(body.casualKind, undefined);
});

test("C1 cosmetics: the forms of the chosen character (other character ids) come too, the fight's character first", async () => {
    const h = setup(C1);
    // slot 0 plays character 5 (Goku End SSJ2) and wears a hat there, glasses on character 6 (SSJ3, a form), a skin on 3
    h.be.cosm = (body) => ({
        expiresAt: "2026-11-25T21:10:00.000Z",
        accounts: body.accountIds.map((a, k) => ({ accountId: a, ok: true, chars: k === 0 ? { 3: { skins: { 0: hexId(3) }, acc: {} }, 5: { skins: {}, acc: { head: hexId(1) } }, 6: { skins: {}, acc: { face: hexId(2) } } } : {} })),
        items: { [hexId(1)]: item(1), [hexId(2)]: item(2, "accessory", { accessory: { part: "face", allowChars: null, denyChars: null } }), [hexId(3)]: item(3, "skin", { skin: { character: 3, costume: 0 } }) },
    });
    const ws = await fourWith(h);
    await h.msg(ws[0], fight(1));
    const m = ws[1].all("cosmetics").find((x) => x.slot === 0);
    assert.equal(m.character, 5);
    assert.deepEqual(Object.keys(m.chars).sort(), ["3", "5", "6"]);
    assert.equal(Object.keys(m.items)[0], hexId(1), "character 5's hat first");
    const self = ws[0].all("cosmetics").find((x) => x.slot === 0);
    assert.deepEqual(Object.values(self.items).map((it) => [it.itemId, it.version, it.files[0].sha256]).length, 3, "self: id, version and hash of each");
});
