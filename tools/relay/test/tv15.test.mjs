// (part tv15) The TV of replays: the copies' inputs hash outside r (result.tv), tvInputs to the backend only when it
// announced the TV and the 4 copies agree, the matchId in fightDone, and "tvUpload" to ONE capable copy from the match
// ingest's answer (TAGTEAM_API.md section 14, PROTOCOL.md section 23).
import test from "node:test";
import assert from "node:assert/strict";
import { fourSearching, mmSetup } from "./mmfakes.mjs";
import { tvInputsOf, tvUploadMessage, validResult } from "../src/match.js";
import { readTv } from "../src/backend.js";

const H = "ab".repeat(32), H2 = "cd".repeat(32);
const ID = "0123456789abcdef01234567";
const TV = { v: 1, enabled: true };
const answer = (body, extra = {}) => ({
    status: "applied", matchId: body.matchId,
    tv: { want: true, id: ID, uploadUrl: "/tagteam/files/tv/" + ID + ".bt3tv?exp=1&sig=x", maxBytes: 4194304, expiresAt: "2026-11-25T21:20:00.000Z", uploaderSlot: 0, ...extra },
});

async function room(h, caps = ["mm", "tv"]) {
    h.roomCaps = caps;
    const ws = await fourSearching(h, "ranked");
    await h.acceptAll(ws);
    const mws = await h.enterAll(ws);
    await h.links(mws);
    return mws;
}
const withTv = (h, n, w, tv) => ({ ...h.result(n, w), ...(tv ? { tv } : {}) });
const matchBodies = (h) => h.ingest("/tagteam/ingest/match").map((x) => x.body);

test("validResult: result.tv is read outside r (not in the content that is compared); a malformed one is dropped, the result stays", () => {
    const base = { t: "result", n: 1, hash: "9f".repeat(16), r: { winnerTeam: 0, durationSec: 10, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 })) } };
    const v = validResult({ ...base, tv: { h: H, e: 1234 } });
    assert.deepEqual(v.tv, { h: H, e: 1234 });
    assert.equal("tv" in v.r, false);
    for (const bad of [{ h: H.toUpperCase(), e: 1 }, { h: H, e: 0 }, { h: "ab", e: 5 }, { h: H, e: 1.5 }, "x", [1]]) {
        const w = validResult({ ...base, tv: bad });
        assert.equal(w.err, undefined);
        assert.equal(w.tv, null);
    }
    assert.equal(validResult(base).tv, null);
});

test("tvInputsOf: only an ok with 4 agreeing copies and the TV on", () => {
    const reps = (tvs) => tvs.map((tv, k) => ({ slot: k, tv }));
    const ok = { status: "ok", majority: false, minority: [] };
    const t = { h: H, e: 50 };
    assert.deepEqual(tvInputsOf({ v: 1 }, ok, reps([t, t, t, t])), { hash: H, frames: 50 });
    assert.equal(tvInputsOf(null, ok, reps([t, t, t, t])), null, "TV off / older backend");
    assert.equal(tvInputsOf({ v: 1 }, ok, reps([t, t, t])), null, "3 copies");
    assert.equal(tvInputsOf({ v: 1 }, ok, reps([t, t, t, { h: H2, e: 50 }])), null, "one differs");
    assert.equal(tvInputsOf({ v: 1 }, ok, reps([t, t, t, { h: H, e: 51 }])), null, "other frames");
    assert.equal(tvInputsOf({ v: 1 }, ok, reps([t, t, t, null])), null, "an older game");
    assert.equal(tvInputsOf({ v: 1 }, { ...ok, majority: true, minority: [{ slot: 3 }] }, reps([t, t, t, t])), null, "a majority");
    assert.equal(tvInputsOf({ v: 1 }, { ...ok, status: "mismatch" }, reps([t, t, t, t])), null);
});

test("tvUploadMessage / readTv: shapes checked", () => {
    const j = answer({ matchId: "m-1" });
    assert.deepEqual(tvUploadMessage(2, j), { t: "tvUpload", n: 2, id: ID, url: j.tv.uploadUrl, maxBytes: 4194304, expiresAt: "2026-11-25T21:20:00.000Z" });
    assert.equal(tvUploadMessage(2, { tv: { ...j.tv, want: false } }), null);
    assert.equal(tvUploadMessage(2, { tv: { ...j.tv, id: "zz" } }), null);
    assert.equal(tvUploadMessage(2, { tv: { ...j.tv, uploadUrl: "ftp://x" } }), null);
    assert.equal(tvUploadMessage(2, { tv: { ...j.tv, uploadUrl: "https://a b" } }), null);
    assert.equal(tvUploadMessage(2, { status: "duplicate" }), null);
    assert.equal(tvUploadMessage(null, j), null);
    assert.deepEqual(readTv({ v: 1, enabled: true }), { v: 1, enabled: true });
    assert.equal(readTv(null), null);
    assert.equal(readTv({ enabled: true }), null);
});

test("ranked room: the 4 copies' tv -> tvInputs, fightDone.mid, tvUpload to the designated copy only", async () => {
    const h = mmSetup();
    h.be.tv = TV;
    h.be.matchAnswer = (body) => answer(body, { uploaderSlot: 2 });
    const mws = await room(h);
    await h.rmsg(mws[0], h.fight(1));
    for (const w of mws) await h.rmsg(w, withTv(h, 1, 0, { h: H, e: 4321 }));
    const fd = mws[1].last("fightDone");
    assert.equal(fd.status, "ok");
    assert.match(fd.mid, /-1$/);
    await h.advance(1000);
    const b = matchBodies(h)[0];
    assert.deepEqual(b.tvInputs, { hash: H, frames: 4321 });
    assert.equal(b.matchId, fd.mid);
    assert.deepEqual(mws.map((w) => w.all("tvUpload").length), [0, 0, 1, 0]);
    assert.deepEqual(mws[2].last("tvUpload"), { t: "tvUpload", n: 1, id: ID, url: answer(b).tv.uploadUrl, maxBytes: 4194304, expiresAt: "2026-11-25T21:20:00.000Z" });
});

test("ranked room: the designated copy gone -> the lowest connected capable one; nobody capable -> nothing", async () => {
    const h = mmSetup();
    h.be.tv = TV;
    h.be.matchAnswer = (body) => answer(body, { uploaderSlot: 0 });
    h.roomCaps = ["mm", "tv"];
    const ws = await fourSearching(h, "ranked");
    await h.acceptAll(ws);
    const mws = [];
    for (const w of ws) mws.push(await h.enter(w, { caps: w.last("matched").slot === 0 ? ["mm"] : ["mm", "tv"] }));
    mws.sort((a, b) => a.slot - b.slot);
    for (const w of mws) await h.rmsg(w, { t: "ready", cand: h.cands(w.slot), nat: { symmetric: false } });
    await h.links(mws);
    await h.rmsg(mws[0], h.fight(1));
    for (const w of mws) await h.rmsg(w, withTv(h, 1, 0, { h: H, e: 99 }));
    await h.advance(1000);
    assert.deepEqual(mws.map((w) => w.all("tvUpload").length), [0, 1, 0, 0], "slot 0 is an older game: slot 1 uploads");

    const g = mmSetup();
    g.be.tv = TV;
    g.be.matchAnswer = (body) => answer(body);
    const m2 = await room(g, ["mm"]);
    await g.rmsg(m2[0], g.fight(1));
    for (const w of m2) await g.rmsg(w, withTv(g, 1, 0, { h: H, e: 99 }));
    await g.advance(1000);
    assert.ok(m2.every((w) => w.all("tvUpload").length === 0));
    assert.equal(m2[0].last("fightDone").mid !== undefined, true, "the mid goes in fightDone anyway (an extra key)");
});

test("no TV: an older backend (no tv block) or the switch off never gets tvInputs; one copy that differs = no tvInputs, the result still ok", async () => {
    for (const cfg of [null, { v: 1, enabled: false }]) {
        const h = mmSetup();
        h.be.mmConfig = {}; h.be.tv = cfg;
        const mws = await room(h);
        await h.rmsg(mws[0], h.fight(1));
        for (const w of mws) await h.rmsg(w, withTv(h, 1, 0, { h: H, e: 10 }));
        await h.advance(1000);
        const b = matchBodies(h)[0];
        assert.equal("tvInputs" in b, false);
        assert.equal(mws[0].last("fightDone").mid, undefined);
    }
    const h = mmSetup();
    h.be.tv = TV;
    const mws = await room(h);
    await h.rmsg(mws[0], h.fight(1));
    for (const w of mws) await h.rmsg(w, withTv(h, 1, 0, { h: w.slot === 3 ? H2 : H, e: 10 }));
    await h.advance(1000);
    const b = matchBodies(h)[0];
    assert.equal(b.winnerTeam, 0, "the tv hash never changes the result");
    assert.equal("tvInputs" in b, false);
});

test("quick (not ranked) rooms never send tvInputs", async () => {
    const h = mmSetup();
    h.be.tv = TV;
    h.roomCaps = ["mm", "tv"];
    const ws = await fourSearching(h, "quick");
    await h.acceptAll(ws);
    const mws = await h.enterAll(ws);
    await h.links(mws);
    await h.rmsg(mws[0], h.fight(1));
    for (const w of mws) await h.rmsg(w, withTv(h, 1, 0, { h: H, e: 10 }));
    await h.advance(1000);
    assert.equal("tvInputs" in matchBodies(h)[0], false);
});
