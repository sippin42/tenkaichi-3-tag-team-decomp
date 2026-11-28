// Wrist PAIR in the cosmetics passed on to the copies (bto-back TAGTEAM_API.md section 8 "Par de muñecas", 2026-11-27):
// a pair is delivered as two entries "<id>:L" (part wrist_left, the left .bt3acc) and "<id>:R" (wrist_right, the right
// one), both with pairOf = the real id; the loadout's wrist_left points at ":L", wrist_right at ":R". Fake backend, no network.
import test from "node:test";
import assert from "node:assert/strict";
import { setup } from "./fakes.mjs";
import { COSM_LIMITS, cleanItem, normId, peerMessages, readSession, selfMessage } from "../src/cosmetics.js";

const CAPS = ["cosmetics", "zeni"];
const hexId = (k) => (`d${k}`).padEnd(24, "0");
const sha = (c) => c.repeat(64);
const KEY = "S".repeat(43) + "=", IV = "I".repeat(16);
// the longest URL the Worker passes on (2048 characters), so the size checks are the worst case
const URL_MAX = (c) => { const u = `https://acct.r2.cloudflarestorage.com/bucket/c/${sha(c)}?X-Amz-Signature=`; return u + "f".repeat(2048 - u.length); };
const file = (c, role = "main") => ({ role, sha256: sha("a"), size: 1000, sha256Cipher: sha(c), sizeCipher: 1016, alg: "AES-256-GCM", iv: IV, key: KEY, url: URL_MAX(c) });
function acc(id, part, extra = {}) {
    return { itemId: id, slug: `acc-${part}`, type: "accessory", version: 1, skin: null, accessory: { part, allowChars: null, denyChars: null }, available: true, files: [file("c")], ...extra };
}
const pairL = (k, extra = {}) => acc(`${hexId(k)}:L`, "wrist_left", { pairOf: hexId(k), slug: `pair-${k}`, files: [file("1")], ...extra });
const pairR = (k, extra = {}) => acc(`${hexId(k)}:R`, "wrist_right", { pairOf: hexId(k), slug: `pair-${k}`, files: [file("2")], ...extra });

test("pair: normId keeps ':L' / ':R' in capitals and the hex in lower case; anything else is not an id", () => {
    const h = hexId(7);
    assert.equal(normId(h), h);
    assert.equal(normId(`${h}:L`), `${h}:L`);
    assert.equal(normId(`${h}:R`), `${h}:R`);
    assert.equal(normId(`${h.toUpperCase()}:R`), `${h}:R`, "hex to lower case, suffix untouched");
    assert.equal(normId(h.toUpperCase()), h);
    for (const bad of [`${h}:l`, `${h}:r`, `${h}:X`, `${h}:LR`, `${h}::L`, `${h}:L `, ` ${h}:L`, `${h}-L`, `${h}L`, `${h}:`, `${h.slice(1)}:L`, `${h}0:L`, `${h}0`, ":L", "", `${h}:L\n`, `${h}:R:L`]) {
        assert.equal(normId(bad), null, JSON.stringify(bad));
    }
    assert.equal(normId(42), null);
    assert.equal(normId(null), null);
});

test("pair: a valid pair entry passes with its suffix, its own part and one file; pairOf is checked but not passed on", () => {
    const L = cleanItem(pairL(1), `${hexId(1)}:L`), R = cleanItem(pairR(1), `${hexId(1)}:R`);
    assert.equal(L.itemId, `${hexId(1)}:L`);
    assert.equal(R.itemId, `${hexId(1)}:R`);
    assert.equal(L.accessory.part, "wrist_left");
    assert.equal(R.accessory.part, "wrist_right");
    assert.ok(L.available && L.files.length === 1 && R.available && R.files.length === 1);
    assert.equal(L.files[0].sha256Cipher, sha("1"));
    assert.equal(R.files[0].sha256Cipher, sha("2"));
    assert.ok(!("pairOf" in L) && !("pairOf" in R), "the game draws by the entry's key: pairOf stays out");
    // without pairOf (the field is optional for the Worker): still fine
    const { pairOf, ...noPair } = pairL(1);
    assert.ok(pairOf && cleanItem(noPair, `${hexId(1)}:L`));
    // upper-case hex from the backend: kept key must match the item's own itemId exactly, then lower-cased
    const up = `${hexId(1).toUpperCase()}:L`;
    assert.equal(cleanItem(pairL(1, { itemId: up, pairOf: hexId(1).toUpperCase() }), up).itemId, `${hexId(1)}:L`);
    // a lone old wrist (no suffix, no pairOf) as before
    assert.equal(cleanItem(acc(hexId(2), "wrist_left"), hexId(2)).itemId, hexId(2));
});

test("pair: bad suffixes, a suffix with another part / type, and a wrong pairOf are thrown away", () => {
    const h = hexId(3);
    for (const id of [`${h}:l`, `${h}:r`, `${h}:X`, `${h}:LL`, `${h}-L`]) assert.equal(cleanItem(pairL(3, { itemId: id }), id), null, id);
    assert.equal(cleanItem(pairL(3, { accessory: { part: "wrist_right", allowChars: null, denyChars: null } }), `${h}:L`), null, ":L must be wrist_left");
    assert.equal(cleanItem(pairR(3, { accessory: { part: "wrist_left", allowChars: null, denyChars: null } }), `${h}:R`), null, ":R must be wrist_right");
    assert.equal(cleanItem(pairL(3, { accessory: { part: "head", allowChars: null, denyChars: null } }), `${h}:L`), null);
    assert.equal(cleanItem(pairL(3, { accessory: { part: "wrist_pair", allowChars: null, denyChars: null } }), `${h}:L`), null);
    assert.equal(cleanItem(pairL(3, { type: "skin", accessory: null, skin: { character: 5, costume: 0 } }), `${h}:L`), null, "a skin is never a pair entry");
    assert.equal(cleanItem(pairL(3, { pairOf: hexId(4) }), `${h}:L`), null, "pairOf of another item");
    assert.equal(cleanItem(pairL(3, { pairOf: 5 }), `${h}:L`), null);
    assert.equal(cleanItem(acc(h, "head", { pairOf: h }), h), null, "pairOf without a suffix");
    assert.equal(cleanItem(pairL(3), `${h}:R`), null, "key and itemId differ");
});

// a backend answer: account a wears on character 5 everything (head, face, neck, back, waist, the pair on both wrists)
// and a skin with its torn-clothes model; returns the answer and the ids
function fullWardrobe(accountIds, opts = {}) {
    const items = {}, accounts = [];
    accountIds.forEach((a, k) => {
        const base = 10 * (k + 1), loadAcc = {};
        for (const [i, part] of ["head", "face", "neck", "back", "waist"].entries()) {
            const id = hexId(base + i);
            items[id] = acc(id, part);
            loadAcc[part] = id;
        }
        const p = base + 7;
        items[`${hexId(p)}:L`] = pairL(p);
        items[`${hexId(p)}:R`] = pairR(p);
        loadAcc.wrist_left = `${hexId(p)}:L`;
        loadAcc.wrist_right = `${hexId(p)}:R`;
        const skin = hexId(base + 8);
        items[skin] = { itemId: skin, slug: "skin", type: "skin", version: 1, skin: { character: 5, costume: 0 }, accessory: null, available: true, files: [file("e"), file("f", "damaged")] };
        accounts.push({ accountId: a, ok: true, chars: { [5 + k]: { skins: { 0: skin }, acc: opts.oneHand ? { ...loadAcc, wrist_right: undefined } : loadAcc } } });
    });
    return { expiresAt: "2026-11-27T21:10:00.000Z", accounts, items };
}

test("pair: readSession keeps both hands under their suffixed keys; a hand in the wrong slot or as a skin is dropped", () => {
    const a = "cc00010000000000000000aa";
    const ans = fullWardrobe([a]);
    const p = hexId(17);
    // also: the same pair's hands swapped onto character 9, and a pair hand used as a skin on character 10, upper-case refs on 11
    ans.accounts[0].chars[9] = { skins: {}, acc: { wrist_left: `${p}:R`, wrist_right: `${p}:L` } };
    ans.accounts[0].chars[10] = { skins: { 0: `${p}:L` }, acc: {} };
    ans.accounts[0].chars[11] = { skins: {}, acc: { wrist_left: `${p.toUpperCase()}:L`, wrist_right: `${p}:r` } };
    const got = readSession(ans, [a]).get(a);
    assert.equal(got.ok, true);
    assert.equal(got.chars[5].acc.wrist_left, `${p}:L`);
    assert.equal(got.chars[5].acc.wrist_right, `${p}:R`);
    assert.equal(got.chars[9], undefined, "a hand in the other wrist's slot is not worn");
    assert.equal(got.chars[10], undefined, "a pair entry is never a skin");
    assert.deepEqual(got.chars[11], { skins: {}, acc: { wrist_left: `${p}:L` } }, "upper-case hex found; ':r' is not an id");
    assert.ok(got.items.has(`${p}:L`) && got.items.has(`${p}:R`));
    assert.equal(got.items.size, 8, "5 accessories + 2 hands + 1 skin");
});

test("pair: 4 players, each with the pair on both wrists + head/face/neck/back/waist + a skin with 2 files: every copy gets one message per slot, all under 32 KB, nothing partial", async () => {
    const h = setup();
    h.be.cosm = (body) => fullWardrobe(body.accountIds);
    const ws = [];
    ws.push(await h.connect(true));
    await h.msg(ws[0], { t: "hello", p: 1, token: "token-player-0-xxxxxxxx", game: { version: "0.1.0", fp: "ab".repeat(16) }, caps: CAPS });
    for (let i = 1; i < 4; i++) {
        ws.push(await h.connect());
        await h.msg(ws[i], { t: "hello", p: 1, token: `token-player-${i}-xxxxxxxx`, game: { version: "0.1.0", fp: "ab".repeat(16) }, caps: CAPS });
    }
    for (let i = 0; i < 4; i++) await h.ready(ws[i], i, i === 0 ? { cfg: { rules: 7 } } : {});
    await h.msg(ws[0], { t: "fight", n: 1, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s })) });
    assert.equal(h.be.cosmCalls.length, 1);
    let biggest = 0;
    for (let c = 0; c < 4; c++) {
        const got = ws[c].all("cosmetics");
        assert.equal(got.length, 4, `copy ${c}: one message per slot`);
        for (const m of got) {
            const size = new TextEncoder().encode(JSON.stringify(m)).length;
            biggest = Math.max(biggest, size);
            assert.ok(size <= COSM_LIMITS.MSG_MAX_BYTES, `copy ${c} slot ${m.slot}: ${size} bytes`);
            assert.ok(!m.partial && m.chunks === undefined && m.state === "ok");
            const p = hexId(10 * (m.slot + 1) + 7);
            const worn = m.chars[String(5 + m.slot)];
            assert.equal(worn.acc.wrist_left, `${p}:L`);
            assert.equal(worn.acc.wrist_right, `${p}:R`);
            assert.equal(Object.keys(m.items).length, 8);
            assert.equal(m.items[`${p}:L`].itemId, `${p}:L`);
            assert.equal(m.items[`${p}:L`].accessory?.part ?? "self", m.self ? "self" : "wrist_left");
            const files = Object.values(m.items).reduce((t, it) => t + it.files.length, 0);
            assert.equal(files, 9, "5 + 2 hands + skin main + damaged");
            if (m.self) assert.ok(!JSON.stringify(m).includes(KEY) && !JSON.stringify(m).includes("X-Amz"));
            else {
                assert.equal(m.items[`${p}:L`].files[0].sha256Cipher, sha("1"));
                assert.equal(m.items[`${p}:R`].files[0].sha256Cipher, sha("2"));
                assert.ok(!JSON.stringify(m).includes("pairOf"));
            }
        }
    }
    assert.ok(biggest < 0.8 * COSM_LIMITS.MSG_MAX_BYTES, `worst case ${biggest} bytes`);
});

test("pair: one hand only = one entry and one file; the messages of a slot are self-contained", () => {
    const a = "cc00010000000000000000aa";
    const entry = readSession(fullWardrobe([a], { oneHand: true }), [a]).get(a);
    const p = hexId(17);
    assert.ok(entry.items.has(`${p}:L`) && !entry.items.has(`${p}:R`), "only the equipped hand comes");
    const [m] = peerMessages(1, 0, entry, "2026-11-27T21:10:00.000Z", 5);
    assert.deepEqual(Object.keys(m.chars[5].acc).sort(), ["back", "face", "head", "neck", "waist", "wrist_left"]);
    assert.equal(Object.keys(m.items).length, 7);
    const self = selfMessage(1, 0, entry);
    assert.equal(self.chars[5].acc.wrist_left, `${p}:L`);
    assert.deepEqual(self.items[`${p}:L`].files, [{ role: "main", sha256: sha("a"), size: 1000 }]);
});
