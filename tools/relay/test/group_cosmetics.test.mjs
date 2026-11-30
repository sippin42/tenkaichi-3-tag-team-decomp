// (part menus12, B) The group partner's look and cosmetics in the online menu: {t:"look"} from each game, and
// {t:"groupCosmetics"} to each member of a group of 2 (the backend's /ingest/cosmetics/session filtered to the partner's
// favourite character). Fake backend, no network.
import test from "node:test";
import assert from "node:assert/strict";
import { accOf, mmSetup } from "./mmfakes.mjs";
import { GC_LIMITS } from "../src/hub.js";

const hexId = (k) => (`c${k}`).padEnd(24, "0");
const sha = (c) => c.repeat(64);
function item(k, type = "accessory", extra = {}) {
    return {
        itemId: hexId(k), slug: `g-${k}`, type, version: 1,
        skin: type === "skin" ? { character: 7, costume: 1 } : null,
        accessory: type === "accessory" ? { part: "neck", allowChars: null, denyChars: [] } : null,
        available: true,
        files: [{ role: "main", sha256: sha("a"), size: 1000, sha256Cipher: sha("c"), sizeCipher: 1016, alg: "AES-256-GCM", iv: "I".repeat(16), key: "S".repeat(43) + "=", url: `https://acct.r2.cloudflarestorage.com/bucket/c/${sha("c")}?X-Amz-Signature=${"f".repeat(64)}` }],
        ...extra,
    };
}
// the backend: account i wears item i on its neck and skin 10+i on costume 1, on the character it is asked for
function backend(h) {
    h.be.cosm = (body) => {
        const items = {}, accounts = [];
        for (const a of body.accountIds) {
            const i = Number.parseInt(a.slice(2, 4), 16);
            const ch = body.characters.find((x) => x.accountId === a)?.character;
            items[hexId(i)] = item(i);
            items[hexId(10 + i)] = item(10 + i, "skin");
            accounts.push({ accountId: a, ok: true, chars: { [ch]: { skins: { 1: hexId(10 + i) }, acc: { neck: hexId(i) } } } });
        }
        return { expiresAt: "2026-11-30T21:10:00.000Z", accounts, items };
    };
}
async function group(h) {
    const A = await h.player(0), B = await h.player(1);
    await h.msg(A, { t: "party", op: "create" });
    await h.msg(B, { t: "party", op: "join", code: A.last("party").code });
    return [A, B];
}
const look = (h, ws, c, cos = 0, dmg = false) => h.msg(ws, { t: "look", c, cos, dmg });

test("B group cosmetics: each member gets the partner's look and what he wears on that character (one backend call, filtered)", async () => {
    const h = mmSetup();
    backend(h);
    const [A, B] = await group(h);
    await look(h, A, 3, 1, true);
    await h.advance(GC_LIMITS.MIN_MS);
    await look(h, B, 7, 1, false);
    await h.hub.gcWait;
    const ga = A.all("groupCosmetics").at(-1), gb = B.all("groupCosmetics").at(-1);
    assert.deepEqual(ga.look, { c: 7, cos: 1, dmg: false }, "A sees B's look");
    assert.deepEqual(gb.look, { c: 3, cos: 1, dmg: true }, "B sees A's look");
    assert.equal(ga.state, "ok");
    assert.equal(ga.character, 7);
    assert.deepEqual(ga.chars, { 7: { skins: { 1: hexId(11) }, acc: { neck: hexId(1) } } });
    assert.ok(ga.items[hexId(1)].files[0].key, "the partner's file keys (to fetch and decrypt them)");
    assert.equal(gb.items[hexId(0)].itemId, hexId(0));
    const call = h.be.cosmCalls.at(-1);
    assert.deepEqual(call.characters.map((x) => x.character).sort(), [3, 7]);
    assert.ok(JSON.stringify(ga).length <= GC_LIMITS.MSG_MAX_BYTES);
});

test("B group cosmetics: without a look (or a group of 1) nothing is asked of the backend; the partner's look is null", async () => {
    const h = mmSetup();
    backend(h);
    const A = await h.player(0);
    await look(h, A, 3);
    assert.equal(h.be.cosmCalls.length, 0, "alone: nothing");
    const B = await h.player(1);
    await h.msg(B, { t: "party", op: "join", code: (await (async () => { await h.msg(A, { t: "party", op: "create" }); return A.last("party").code; })()) });
    // A has a look, B none: B gets A's (one call for A only), A gets B's look null and state none
    await h.hub.gcWait;
    const ga = A.all("groupCosmetics").at(-1), gb = B.all("groupCosmetics").at(-1);
    assert.equal(ga.look, null);
    assert.equal(ga.state, "none");
    assert.deepEqual(gb.look, { c: 3, cos: 0, dmg: false });
    assert.deepEqual(h.be.cosmCalls.at(-1).accountIds, [accOf(0)]);
    await look(h, A, -1);
    await h.advance(GC_LIMITS.MIN_MS);
    await h.hub.gcWait;
    assert.equal(B.all("groupCosmetics").at(-1).state, "none", "no favourite: base, nothing asked");
});

test("B group cosmetics: caps: changes within 5 s wait (one call each 5 s), a failing backend backs off", async () => {
    const h = mmSetup();
    backend(h);
    const [A, B] = await group(h);
    const at = [], inner = h.be.cosm;
    h.be.cosm = (body) => { at.push(h.c.t); return inner(body); };
    await look(h, B, 7);
    for (let c = 1; c <= 5; c++) await look(h, A, c); // five changes at once (the test clock jumps on each wait)
    await h.hub.gcWait;
    for (let k = 1; k < at.length; k++) assert.ok(at[k] - at[k - 1] >= GC_LIMITS.MIN_MS, "at most one call per 5 s");
    assert.deepEqual(B.all("groupCosmetics").at(-1).look, { c: 5, cos: 0, dmg: false }, "the last look");
    // the backend fails: 5 s, then 10 s between tries
    h.be.cosmFail = [503, 503, 503];
    await h.advance(GC_LIMITS.MIN_MS);
    await look(h, A, 6);
    assert.equal(A.all("groupCosmetics").at(-1).why ?? B.all("groupCosmetics").at(-1).why, "unavailable");
    const t0 = h.c.t;
    await look(h, A, 8);
    await h.hub.gcWait;
    assert.ok(h.c.t - t0 >= GC_LIMITS.BACKOFF_MS, "waited the backoff");
    const t1 = h.c.t;
    await look(h, A, 9);
    await h.hub.gcWait;
    assert.ok(h.c.t - t1 >= 2 * GC_LIMITS.BACKOFF_MS - 1, "twice as long after a second failure");
});

test("B group cosmetics: bad looks are refused; a partner who leaves gets nothing more", async () => {
    const h = mmSetup();
    backend(h);
    const [A, B] = await group(h);
    await h.msg(A, { t: "look", c: 161, cos: 0, dmg: false });
    assert.equal(A.last("error").code, "bad_look");
    await h.msg(A, { t: "look", c: 3, cos: 4, dmg: false });
    assert.equal(A.last("error").code, "bad_look");
    await h.msg(A, { t: "look", c: 3, cos: 0, dmg: 1 });
    assert.equal(A.last("error").code, "bad_look");
    await h.msg(B, { t: "party", op: "leave" });
    const n = A.all("groupCosmetics").length;
    await look(h, A, 4);
    await h.hub.gcWait;
    assert.equal(A.all("groupCosmetics").length, n);
    assert.equal(B.all("groupCosmetics").length, B.all("groupCosmetics").length);
});

test("B group cosmetics: a look survives the Hub's hibernation (kept with the connection)", async () => {
    const h = mmSetup();
    backend(h);
    const A = await h.player(0), B = await h.player(1);
    await look(h, A, 3, 2, true);
    h.rehydrateHub(); // (the object woke up again: its memory is new, the connections and their attachments are kept)
    await h.msg(A, { t: "party", op: "create" });
    await h.msg(B, { t: "party", op: "join", code: A.last("party").code });
    await h.hub.gcWait;
    assert.deepEqual(B.all("groupCosmetics").at(-1).look, { c: 3, cos: 2, dmg: true });
});

test("taunt: passed on to the group partner only, at most one every 500 ms and 300 an hour; the excess dropped silently", async () => {
    const h = mmSetup();
    const { TAUNT_LIMITS } = await import("../src/hub.js");
    const A = await h.player(0), B = await h.player(1), C = await h.player(2);
    await h.msg(A, { t: "taunt" });
    assert.equal(B.all("taunt").length, 0, "no group: nobody");
    await h.msg(A, { t: "party", op: "create" });
    await h.msg(B, { t: "party", op: "join", code: A.last("party").code });
    await h.advance(TAUNT_LIMITS.MIN_MS);
    await h.msg(A, { t: "taunt" });
    assert.equal(B.all("taunt").length, 1);
    assert.equal(C.all("taunt").length, 0, "nobody else");
    for (let k = 0; k < 10; k++) await h.msg(A, { t: "taunt" }); // spam in the same instant
    assert.equal(B.all("taunt").length, 1, "within 500 ms: dropped");
    assert.equal(A.all("error").length, 0, "no error back");
    let sent = 1;
    for (let k = 0; k < 400; k++) { await h.advance(TAUNT_LIMITS.MIN_MS); await h.msg(A, { t: "taunt" }); sent++; }
    assert.equal(B.all("taunt").length, TAUNT_LIMITS.PER_HOUR - 1, "the hour's cap (the first one, alone, counted too)");
    assert.ok(sent > TAUNT_LIMITS.PER_HOUR);
});
