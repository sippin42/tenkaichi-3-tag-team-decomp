// Part C-T: the end-of-match awards rules (backend GET /tagteam/public/tags, 60 s cache) frozen at the start of the
// session, passed in "start" to the copies that declare the capability "tags", and their version sent with each fight
// to /ingest/match (tagsVersion). Fake backend, no network.
import test from "node:test";
import assert from "node:assert/strict";
import { TestMatch, fakeCtx, setup } from "./fakes.mjs";
import { fourSearching, mmSetup } from "./mmfakes.mjs";
import { TAGS_TTL_MS, TAGS_WIRE_MAX_BYTES, TAGS_WIRE_MAX_TOKENS, getTags, jsonTokens, tagsWire, _resetTagsCache } from "../src/backend.js";

// The backend's table v2 as GET /tagteam/public/tags answers it (bto-back src/tagteam/data/tt_tags.json, normalized).
const T = (id, rarity, need, scale, all, show, family = null) => ({ id, rarity, need, scale, all, show, family });
const V2 = {
    version: 2, baseSec: 180, minSec: 30, scaleFloorSec: 60, maxPerPlayer: 2,
    tags: [
        T("contra", 190, 2, true, [["zc", ">=", 10]], "zc"),
        T("intocable", 180, 2, true, [["hi", "<=", 5], ["di_pm", "<", 100], ["do", ">=", 3000]], "hi"),
        T("bateria", 170, 3, true, [["k0", ">=", 6]], "k0"),
        T("fenix", 160, 1, false, [["rv", ">=", 1], ["won", ">=", 1]], "rv"),
        T("rematador", 150, 2, false, [["kd", ">=", 2]], "kd"),
        T("companero", 140, 1, true, [["as", ">=", 2]], "as"),
        T("samaritano", 130, 2, false, [["rm", ">=", 1]], "rm"),
        T("metamorfo", 120, 1, true, [["trfu", ">=", 2]], "trfu"),
        T("fantasma", 110, 1, true, [["vn", ">=", 8]], "vn"),
        T("pegajoso", 100, 1, false, [["near", ">=", 600]], "near"),
        T("showman", 90, 1, false, [["ul", ">=", 1]], "ul"),
        T("mono", 80, 1, true, [["th", ">=", 7]], "th"),
        T("aplanadora", 70, 2, true, [["do", ">=", 12000], ["do_top", ">=", 1]], "do"),
        T("cargador", 60, 1, true, [["sp", ">=", 2]], "sp"),
        T("escudo", 50, 1, true, [["gd", ">=", 10]], "gd"),
        T("francotirador", 40, 1, true, [["kb", ">=", 20], ["near", "<", 350]], "kb", "kb"),
        T("ametralladora", 30, 1, true, [["kb", ">=", 25]], "kb", "kb"),
        T("supers", 20, 1, true, [["sup", ">=", 3]], "sup"),
        T("iman", 10, 1, true, [["hi", ">=", 120], ["hi_top", ">=", 1]], "hi"),
    ],
};
const clone = (x) => structuredClone(x);
const GAME_JTOKS = 4096; // port/src/gs/net_relay4.c: tokens of ONE relay message, the whole of it (768 before part T4)
const GAME_TAGS_BYTES = 16384; // (part menus12, L) net_relay4.c R.tags: the rules kept as text (one byte for the NUL)
// (part menus12, L) the largest table the panel allows: 40 awards of 4 conditions, every name 24 letters, the largest numbers
const MAXTAB = () => ({ ...clone(V2), version: 1e9, baseSec: 3600, minSec: 3600, scaleFloorSec: 3600, maxPerPlayer: 5,
    tags: Array.from({ length: 40 }, (_, i) => T(`r${String(i).padStart(23, "0")}`, 10000, 9, true, [0, 1, 2, 3].map((a) => [`k${String(i * 4 + a).padStart(23, "0")}`, "<=", 1e9]), `s${String(i).padStart(23, "0")}`, `f${String(i).padStart(23, "0")}`)) });

const fight = (n = 1) => ({ t: "fight", n, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s })) });
const result = (n, winnerTeam = 0) => ({
    t: "result", n, hash: "9f".repeat(16),
    r: { winnerTeam, durationSec: 312, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s, leftAtFrame: null })), summary: { v: 2, sec: 120, p: [] } },
});

// four copies; caps[i] = what copy i declares in hello (null = nothing, like today's game)
async function fourWith(h, caps = [["tags"], ["tags"], ["tags"], ["tags"]], cands = null) {
    const ws = [await h.connect(true)];
    const hello = (w, i) => h.msg(w, { t: "hello", p: 1, token: `token-player-${i}-xxxxxxxx`, game: { version: "0.1.0", fp: "ab".repeat(16) }, ...(caps[i] ? { caps: caps[i] } : {}) });
    await hello(ws[0], 0);
    for (let i = 1; i < 4; i++) { ws.push(await h.connect()); await hello(ws[i], i); }
    for (let i = 0; i < 4; i++) await h.msg(ws[i], { t: "ready", cand: cands ? cands(i) : h.cands(i), nat: { symmetric: false }, ...(i === 0 ? { cfg: { mesh: 4, release: 1, delay: 2, rollback: 8, rules: "0000c7" } } : {}) });
    return ws;
}
async function playFight(h, ws, n = 1) {
    await h.msg(ws[0], fight(n));
    for (let i = 0; i < 4; i++) await h.msg(ws[i], result(n));
    await h.advance(1000); // the outbox sends the match
    return h.be.ingest.filter((x) => x.path === "/tagteam/ingest/match").at(-1)?.body;
}

test("C-T wire: the v2 table (19 awards) -> compact form, lossless, inside the budget; sizes measured", () => {
    const w = tagsWire(V2);
    assert.deepEqual(Object.keys(w), ["v", "b", "m", "f", "x", "t"]);
    assert.deepEqual([w.v, w.b, w.m, w.f, w.x], [2, 180, 30, 60, 2]);
    assert.equal(w.t.length, 19);
    assert.deepEqual(w.t[1], ["intocable", 180, 2, 1, "hi", "", "hi", "<=", 5, "di_pm", "<", 100, "do", ">=", 3000]);
    assert.deepEqual(w.t[15], ["francotirador", 40, 1, 1, "kb", "kb", "kb", ">=", 20, "near", "<", 350]);
    // lossless: the backend's table comes back from the compact form
    const back = { version: w.v, baseSec: w.b, minSec: w.m, scaleFloorSec: w.f, maxPerPlayer: w.x,
        tags: w.t.map(([id, rarity, need, scale, show, fam, ...c]) => ({ id, rarity, need, scale: scale === 1, all: Array.from({ length: c.length / 3 }, (_, i) => c.slice(3 * i, 3 * i + 3)), show, family: fam || null })) };
    assert.deepEqual(back, V2);
    const full = jsonTokens({ tags: V2 }) - 1, compact = jsonTokens({ tags: w }) - 1; // the "tags" key + its value
    const fullBytes = JSON.stringify({ tags: V2 }).length - 2, compactBytes = JSON.stringify({ tags: w }).length - 2;
    console.log(`# C-T sizes: "tags" in start, table v2 (19 awards): backend form ${full} tokens / ${fullBytes} bytes; compact ${compact} tokens / ${compactBytes} bytes (budget ${TAGS_WIRE_MAX_TOKENS} / ${TAGS_WIRE_MAX_BYTES})`);
    assert.equal(full, 399);
    assert.equal(compact, 222);
    assert.ok(jsonTokens(w) <= TAGS_WIRE_MAX_TOKENS && JSON.stringify(w).length <= TAGS_WIRE_MAX_BYTES);
});

test("C-T wire: an unusable table is no table (bad fields, unknown operator, too big for the game's reader)", () => {
    const bad = [
        null, [], "x", {}, { ...clone(V2), version: 0 }, { ...clone(V2), version: 1.5 }, { ...clone(V2), maxPerPlayer: 9 },
        { ...clone(V2), minSec: 200 }, { ...clone(V2), tags: [] },
    ];
    for (const b of bad) assert.equal(tagsWire(b), null, JSON.stringify(b)?.slice(0, 60));
    const mut = (f) => { const x = clone(V2); f(x.tags[0]); return tagsWire(x); };
    assert.equal(mut((t) => { t.all[0][1] = "=="; }), null);
    assert.equal(mut((t) => { t.all[0][2] = -1; }), null);
    assert.equal(mut((t) => { t.all = []; }), null);
    assert.equal(mut((t) => { t.id = "Contra"; }), null);
    assert.equal(mut((t) => { t.scale = 1; }), null);
    assert.equal(mut((t) => { t.family = 5; }), null);
    assert.equal(mut((t) => { t.show = "a\"b"; }), null);
    assert.notEqual(mut((t) => { t.extra = 1; delete t.family; }), null, "unknown fields are left out, family missing = none");
    // (part menus12, L) 41 awards: more than the panel allows -> not sent
    const big = { ...clone(V2), tags: Array.from({ length: 41 }, (_, i) => T(`t${i}x`, i + 1, 2, true, [["hi", ">=", 1]], "hi")) };
    assert.equal(tagsWire(big), null);
});

test("C-T wire (part menus12, L): the largest table the panel allows goes (40 awards of 4 conditions, longest names): within the budget and the game's buffer", () => {
    const w = tagsWire(MAXTAB());
    assert.notEqual(w, null);
    const tok = jsonTokens(w), bytes = JSON.stringify(w).length;
    console.log(`# C-T sizes (part menus12): the largest table, compact: ${tok} tokens / ${bytes} bytes (budget ${TAGS_WIRE_MAX_TOKENS} / ${TAGS_WIRE_MAX_BYTES}; the game keeps ${GAME_TAGS_BYTES - 1} bytes)`);
    assert.equal(tok, 773);
    assert.equal(bytes, 10655, "the same bytes as port/tests/tags (the largest compact table)");
    assert.ok(tok <= TAGS_WIRE_MAX_TOKENS && bytes <= TAGS_WIRE_MAX_BYTES && TAGS_WIRE_MAX_BYTES < GAME_TAGS_BYTES);
});

test("C-T start: every copy with the capability gets the SAME rules; today's game (no caps) gets the start it always got", async () => {
    const h = setup();
    h.be.tags = clone(V2);
    const ws = await fourWith(h, [["tags"], ["tags", "zeni"], null, ["tags"]]);
    const st = ws.map((w) => w.last("start"));
    assert.ok(st.every(Boolean), "the session started");
    assert.deepEqual(st[0].tags, tagsWire(V2));
    assert.equal(JSON.stringify(st[1].tags), JSON.stringify(st[0].tags), "same bytes");
    assert.equal(JSON.stringify(st[3].tags), JSON.stringify(st[0].tags), "same bytes");
    assert.equal(st[2].tags, undefined, "a copy without the capability: no tags");
    assert.equal(h.be.tagsCalls, 1, "one read for the whole session (cache)");
});

test("C-T start: measured size of a whole start message with the rules, against the game's reader", async () => {
    const h = setup();
    h.be.tags = clone(V2);
    // the worst candidates a copy may send: 8 each (LIMITS.CAND_MAX), same public IP so the local ones are passed on too
    const cands = (i) => [
        { k: "host", a: `192.168.1.${20 + i}:7000` }, { k: "host", a: `10.0.0.${20 + i}:7000` }, { k: "host", a: `172.16.0.${20 + i}:7000` },
        { k: "srflx", a: `198.51.100.${10 + i}:${40000 + i}` }, { k: "srflx", a: `198.51.100.${10 + i}:${41000 + i}` },
        { k: "relay", a: `104.30.0.${i + 1}:${50000 + i}` }, { k: "relay", a: `104.30.1.${i + 1}:${50000 + i}` }, { k: "relay", a: `104.30.2.${i + 1}:${50000 + i}` },
    ];
    const ws = [await h.connect(true, "203.0.113.10")];
    const hello = (w, i) => h.msg(w, { t: "hello", p: 1, token: `token-player-${i}-xxxxxxxx`, caps: ["tags"], game: { version: "0.1.0", fp: "ab".repeat(16) } });
    await hello(ws[0], 0);
    for (let i = 1; i < 4; i++) { ws.push(await h.connect(false, "203.0.113.10")); await hello(ws[i], i); }
    for (let i = 0; i < 4; i++) await h.msg(ws[i], { t: "ready", cand: cands(i), nat: { symmetric: false }, ...(i === 0 ? { cfg: { mesh: 4, release: 1, delay: 2, rollback: 8, rules: "0000c7", teams: [0, 0, 1, 1] } } : {}) });
    const st = ws[0].last("start");
    const withTags = jsonTokens(st), without = withTags - (1 + jsonTokens(st.tags));
    console.log(`# C-T sizes: whole start (8 candidates per peer, host cfg): ${without} tokens / ${JSON.stringify({ ...st, tags: undefined }).length} bytes without rules, ${withTags} tokens / ${JSON.stringify(st).length} bytes with them (game: ${GAME_JTOKS})`);
    assert.ok(withTags < GAME_JTOKS, `${withTags} tokens`);
    // the backend's own form would take more than 3/4 of the game's table with only 19 awards
    const fullForm = without + 1 + jsonTokens(V2);
    console.log(`# C-T sizes: the same start with the backend's form of the rules: ${fullForm} tokens`);
    assert.ok(fullForm > 0.75 * 768, `${fullForm}`); // (against the reader of before part T4, 768)
});

test("C-T ingest: tagsVersion (frozen at start) goes with each fight, outside the summary", async () => {
    const h = setup();
    h.be.tags = clone(V2);
    const ws = await fourWith(h);
    h.be.tags = { ...clone(V2), version: 3 }; // the owner saves new rules in the middle of the session
    await h.advance(2 * TAGS_TTL_MS);
    const b1 = await playFight(h, ws, 1);
    assert.equal(b1.tagsVersion, 2);
    assert.equal(b1.summary.tagsVersion, undefined);
    assert.deepEqual(b1.summary, { v: 2, sec: 120, p: [] });
    const b2 = await playFight(h, ws, 2);
    assert.equal(b2.tagsVersion, 2, "the whole session keeps its rules");
    // a new session after the cache expired takes the new version
    const h2 = setup();
    h2.be.tags = { ...clone(V2), version: 3 };
    const ws2 = await fourWith(h2);
    assert.equal(ws2[0].last("start").tags.v, 3);
    assert.equal((await playFight(h2, ws2, 1)).tagsVersion, 3);
});

test("C-T backend without the route (404), down, or answering nonsense: start without tags, no tagsVersion, the session goes on", async () => {
    for (const prep of [(be) => { be.tags = null; }, (be) => { be.tags = clone(V2); be.tagsFail = [503]; }, (be) => { be.tags = clone(V2); be.tagsFail = [0]; },
        (be) => { be.tags = { version: 2, tags: "x" }; }]) {
        const h = setup();
        prep(h.be);
        const ws = await fourWith(h);
        const st = ws.map((w) => w.last("start"));
        assert.ok(st.every(Boolean), "started");
        assert.ok(st.every((s) => s.tags === undefined));
        const body = await playFight(h, ws, 1);
        assert.ok(body, "the match was reported");
        assert.equal("tagsVersion" in body, false);
        assert.equal(h.be.tagsCalls, 1, "a failed read is not repeated by the other readies of the same minute");
    }
});

test("C-T cache: 60 s; a failure keeps the last good table (however old) and is asked again only after 60 s", async () => {
    _resetTagsCache();
    let t = 1_000_000, calls = 0, answer = () => ({ status: 200, body: clone(V2) });
    const env = { TAGTEAM_BACKEND_URL: "https://backend.example" };
    const fetchFn = async (url, init) => {
        calls++;
        assert.equal(url, "https://backend.example/tagteam/public/tags");
        assert.equal(init.method, "GET");
        assert.equal(init.headers["x-tagteam-key"], undefined, "public route: never the ingest key");
        const a = answer();
        if (a.status === 0) throw new TypeError("network");
        return new Response(JSON.stringify(a.body), { status: a.status });
    };
    assert.equal((await getTags(env, fetchFn, t)).tags.v, 2);
    assert.equal((await getTags(env, fetchFn, t + TAGS_TTL_MS - 1)).tags.v, 2);
    assert.equal(calls, 1);
    answer = () => ({ status: 503, body: {} });
    let r = await getTags(env, fetchFn, t + TAGS_TTL_MS);
    assert.equal(calls, 2);
    assert.deepEqual([r.tags.v, r.stale], [2, true], "last good table");
    r = await getTags(env, fetchFn, t + TAGS_TTL_MS + 30_000);
    assert.deepEqual([calls, r.tags.v, r.stale], [2, 2, true], "not asked again for 60 s");
    r = await getTags(env, fetchFn, t + 10 * 3600_000);
    assert.deepEqual([calls, r.tags.v, r.stale], [3, 2, true], "hours later, still the last good one");
    answer = () => ({ status: 200, body: { ...clone(V2), version: 4 } });
    r = await getTags(env, fetchFn, t + 11 * 3600_000);
    assert.deepEqual([calls, r.tags.v, r.stale], [4, 4, undefined]);
    // never any table: null, asked at most once a minute
    _resetTagsCache();
    answer = () => ({ status: 0 });
    calls = 0;
    for (let k = 0; k < 10; k++) assert.equal((await getTags(env, fetchFn, t + k * 1000)).tags, null);
    assert.equal(calls, 1);
    // backend URL not configured / not https: no request at all
    _resetTagsCache();
    calls = 0;
    assert.equal((await getTags({ TAGTEAM_BACKEND_URL: "http://evil.example" }, fetchFn, t)).tags, null);
    assert.equal(calls, 0);
});

test("C-T backend down at start but a table cached: the session uses it (start and tagsVersion)", async () => {
    const h = setup();
    h.be.tags = clone(V2);
    await fourWith(h); // first session of this isolate: fills the cache
    h.be.tagsFail = [503];
    h.c.t += 2 * TAGS_TTL_MS; // the cache is old: the next session asks, the backend fails
    // a second lobby in the same isolate (same module cache, same fake backend and clock)
    const ctx = fakeCtx(h.c);
    const h2 = { ...h, ctx, m: new TestMatch(ctx, h.env), code: "ZZ9ZZ" };
    h2.connect = async (create = false) => (await h2.m.fetch(new Request(`https://match/${create ? "create" : "join"}`, { headers: { upgrade: "websocket", "x-tt-code": h2.code, "cf-connecting-ip": "203.0.113.10" } }))).server;
    h2.msg = (w, o) => h2.m.webSocketMessage(w, JSON.stringify(o));
    h2.advance = async (ms) => {
        const end = h.c.t + ms;
        for (let g = 0; ctx.storage.alarm !== null && ctx.storage.alarm <= end && g < 1000; g++) { h.c.t = Math.max(h.c.t, ctx.storage.alarm); ctx.storage.alarm = null; await h2.m.alarm(); }
        h.c.t = end;
    };
    const ws = await fourWith(h2);
    assert.equal(h.be.tagsCalls, 2, "asked once more, failed");
    assert.equal(ws[0].last("start").tags.v, 2, "the last good table");
    assert.equal((await playFight(h2, ws, 1)).tagsVersion, 2);
});

test("C-T reconnect: a copy that comes back gets the same frozen rules in welcome.session", async () => {
    const h = setup();
    h.be.tags = clone(V2);
    const ws = await fourWith(h);
    const rejoin = ws[1].last("welcome").rejoin;
    ws[1].closed = { code: 1006 };
    await h.m.webSocketClose(ws[1], 1006, "", false);
    h.be.tags = { ...clone(V2), version: 7 };
    h.c.t += 2 * TAGS_TTL_MS;
    const back = await h.connect();
    await h.msg(back, { t: "hello", p: 1, resume: rejoin, caps: ["tags"], game: { version: "0.1.0", fp: "ab".repeat(16) } });
    const wel = back.last("welcome");
    assert.equal(wel.slot, 1);
    assert.deepEqual(wel.session.tags, ws[0].last("start").tags);
    assert.equal(wel.session.tags.v, 2);
});

test("C-T guests / no backend configured: no request for the rules, nothing in start", async () => {
    const h = setup({ TAGTEAM_BACKEND_URL: "", DEV_ALLOW_GUESTS: "1" });
    h.be.tags = clone(V2);
    const ws = [await h.connect(true)];
    await h.msg(ws[0], { t: "hello", p: 1, token: "guest", caps: ["tags"], game: { version: "0.1.0", fp: "ab".repeat(16) } });
    for (let i = 1; i < 4; i++) { ws.push(await h.connect()); await h.msg(ws[i], { t: "hello", p: 1, token: "guest", caps: ["tags"], game: { version: "0.1.0", fp: "ab".repeat(16) } }); }
    for (let i = 0; i < 4; i++) await h.ready(ws[i], i);
    assert.ok(ws[0].last("start"));
    assert.equal(ws[0].last("start").tags, undefined);
    assert.equal(h.be.tagsCalls, 0);
});

test("C-T matchmaker room: the rules frozen at start, tagsVersion next to the B8 fields; a room of today's copies (caps mm) gets no tags", async () => {
    const h = mmSetup();
    h.be.mmConfig = {};
    h.be.tags = clone(V2);
    const ws = await fourSearching(h, "ranked");
    await h.acceptAll(ws);
    const mws = await h.enterAll(ws);
    const st = mws.map((w) => w.last("start"));
    assert.ok(st.every((s) => s && s.tags === undefined), "no capability 'tags': nothing new in start");
    console.log(`# C-T sizes: matchmaker room start (3 candidates per peer, mm block): ${jsonTokens(st[0])} tokens / ${JSON.stringify(st[0]).length} bytes without rules`);
    await h.links(mws);
    await h.rmsg(mws[0], h.fight(1));
    await h.advance(100);
    for (const w of mws) await h.rmsg(w, h.result(1, 0));
    await h.advance(1000);
    const mi = h.ingest("/tagteam/ingest/match")[0].body;
    // (part menus12, L) copies without the capability showed their build's awards: the frozen version is not reported
    assert.equal(mi.tagsVersion, undefined);
    assert.equal(mi.fightIndex, 1);
    assert.equal(h.be.tagsCalls, 1);
});

test("C-T start (part menus12, L): the largest table in a whole start with 8 candidates per peer fits the game's reader", async () => {
    const h = setup();
    h.be.tags = MAXTAB();
    const cands = (i) => [0, 1, 2].map((j) => ({ k: "host", a: `192.168.${j}.${20 + i}:7000` })).concat([0, 1].map((j) => ({ k: "srflx", a: `198.51.100.${10 + i}:${40000 + 1000 * j + i}` })), [0, 1, 2].map((j) => ({ k: "relay", a: `104.30.${j}.${i + 1}:${50000 + i}` })));
    const ws = await fourWith(h, [["tags"], ["tags"], ["tags"], ["tags"]], cands);
    const st = ws[0].last("start");
    assert.ok(st && st.tags && st.tags.t.length === 40);
    const tok = jsonTokens(st), bytes = JSON.stringify(st).length, tagBytes = JSON.stringify(st.tags).length;
    console.log(`# C-T sizes (part menus12): whole start with the largest table: ${tok} tokens / ${bytes} bytes (the game: ${GAME_JTOKS} tokens, 65536 bytes; its rules ${tagBytes} < ${GAME_TAGS_BYTES})`);
    assert.ok(tok < GAME_JTOKS && bytes < 65536 && tagBytes < GAME_TAGS_BYTES);
});

test("C-T ingest (part menus12, L): a fight with a copy that did not declare tags reports no tagsVersion", async () => {
    const h = setup();
    h.be.tags = clone(V2);
    const ws = await fourWith(h, [["tags"], ["tags"], null, ["tags"]]);
    const b = await playFight(h, ws, 1);
    assert.ok(b);
    assert.equal("tagsVersion" in b, false);
});
