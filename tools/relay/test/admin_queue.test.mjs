// Part Q: GET /v1/hub/admin/queue, the read-only snapshot of the matchmaker for the BTLeague admin panel.
// No network; synthetic secrets (fakes.mjs).
import test from "node:test";
import assert from "node:assert/strict";
import worker, { sameSecret } from "../src/worker.js";
import { ADMIN_LIMITS } from "../src/hub.js";
import { FAKE } from "./fakes.mjs";
import { accOf, fourSearching, mmSetup, tokOf } from "./mmfakes.mjs";

const URL_Q = "https://relay.example/v1/hub/admin/queue";
const get = (h, headers = {}, env = {}) => worker.fetch(new Request(URL_Q, { headers }), { ...h.env, ...env });
const snap = async (h) => {
    const r = await get(h, { "x-tagteam-key": FAKE.INGEST_KEY });
    assert.equal(r.status, 200);
    return { j: await r.json(), r };
};
// nothing that identifies a session, an account or a connection may appear in the snapshot
function assertNoSecrets(h, text, extra = []) {
    for (let i = 0; i < 16; i++) {
        assert.ok(!text.includes(accOf(i)), `account id ${i}`);
        assert.ok(!text.includes(tokOf(i)), `token ${i}`);
    }
    assert.ok(!text.includes(FAKE.INGEST_KEY), "ingest key");
    assert.ok(!/203\.0\.113|198\.51\.100/.test(text), "IP");
    assert.ok(!/"(acc|accountId|ip|geo|pass|passHash|key|ref|id|token|lat|lon|email)"\s*:/.test(text), "no sensitive field names");
    const s = h.hub.s;
    for (const t of Object.values(s.tickets)) assert.ok(!text.includes(t.id), "ticket id");
    for (const f of Object.values(s.found)) assert.ok(!text.includes(f.key), "found key");
    for (const L of Object.values(s.live)) { assert.ok(!text.includes(L.id), "room id"); assert.ok(!text.includes(L.ref), "session ref"); }
    for (const x of extra) assert.ok(!text.includes(x), x);
}

test("Q constant-time secret comparison", async () => {
    assert.equal(await sameSecret("abc", "abc"), true);
    assert.equal(await sameSecret("abc", "abd"), false);
    assert.equal(await sameSecret("abc", "abcd"), false);
    assert.equal(await sameSecret("", "x"), false);
});

test("Q auth: 401 without the key or with a wrong one, 403 when the Worker has no key, DEV_* never opens it, only GET; the Hub is not woken up on a refusal", async () => {
    const h = mmSetup();
    let hubCalls = 0;
    const inner = h.env.HUB;
    const HUB = { idFromName: inner.idFromName, get: (id) => ({ fetch: (req) => { hubCalls++; return inner.get(id).fetch(req); } }) };
    assert.equal((await get(h, {}, { HUB })).status, 401);
    assert.equal((await get(h, { "x-tagteam-key": "wrong-key-0000000000" }, { HUB })).status, 401);
    assert.equal((await get(h, { "x-tagteam-key": FAKE.INGEST_KEY + "x" }, { HUB })).status, 401);
    assert.deepEqual(await (await get(h, { "x-tagteam-key": "nope" }, { HUB })).json(), { error: "unauthorized" });
    assert.equal((await get(h, {}, { HUB, DEV_HUB_STATS: "1", DEV_ALLOW_GUESTS: "1", DEV_NO_GATE: "1" })).status, 401, "DEV_* do not open it");
    assert.equal((await get(h, { "x-tagteam-key": "" }, { HUB, TAGTEAM_INGEST_KEY: "" })).status, 403, "a Worker without the key: closed");
    assert.equal((await get(h, { "x-tagteam-key": "anything" }, { HUB, TAGTEAM_INGEST_KEY: "  " })).status, 403);
    const post = await worker.fetch(new Request(URL_Q, { method: "POST", headers: { "x-tagteam-key": FAKE.INGEST_KEY } }), { ...h.env, HUB });
    assert.equal(post.status, 404, "read only: no other method");
    assert.equal(hubCalls, 0, "a refused request costs no Durable Object request");
    // the right key (also with spaces around it, like the backend trims its copy): 1 request to the Hub
    const ok = await get(h, { "x-tagteam-key": ` ${FAKE.INGEST_KEY} ` }, { HUB });
    assert.equal(ok.status, 200);
    assert.equal(ok.headers.get("cache-control"), "no-store");
    assert.equal(hubCalls, 1);
});

test("Q empty matchmaker: complete shape with zero counts", async () => {
    const h = mmSetup();
    const { j } = await snap(h);
    assert.equal(j.v, 1);
    assert.equal(typeof j.serverTime, "number");
    assert.deepEqual(j.totals, { queues: 0, entries: 0, accounts: 0, found: 0, live: 0, connected: 0 });
    assert.deepEqual([j.queues, j.entries, j.found, j.live], [[], [], [], []]);
    assert.deepEqual(j.truncated, { entries: 0, found: 0, live: 0 });
    assert.deepEqual(j.limits, { entries: ADMIN_LIMITS.ENTRIES, found: ADMIN_LIMITS.FOUND, live: ADMIN_LIMITS.LIVE });
    assert.equal(j.config.windows[0][1], 500);
    assert.equal(j.config.acceptS, 10);
});

test("Q ranked + quick entries, a group, a dev queue apart: counts, longest and median wait, window in force, preferences", async () => {
    const h = mmSetup();
    // ranked: 3 solos too far apart to be matched (and only 3)
    [1000, 4000, 8000].forEach((p, i) => h.points(i, p));
    const r = [];
    for (let i = 0; i < 3; i++) { r.push(await h.player(i)); await h.search(r[i], "ranked", i === 2 ? { rank: "any", conn: "best" } : {}); await h.advance(5000); }
    // quick: a group of 2 (by code) + 1 solo with new mechanics off = 3 accounts, never 4
    const q = [await h.player(4), await h.player(5), await h.player(6)];
    await h.msg(q[0], { t: "party", op: "create" });
    await h.msg(q[1], { t: "party", op: "join", code: q[0].last("party").code });
    await h.search(q[0], "quick", { nm: "on", conn: "good" });
    await h.search(q[2], "quick", { nm: "off" });
    // a dev account searching quick: its own queue
    h.be.accounts.get(tokOf(7)).dev = true;
    const d = await h.player(7);
    await h.search(d, "quick");
    await h.advance(2000);
    const { j } = await snap(h);
    assert.equal(j.totals.queues, 3);
    assert.equal(j.totals.entries, 6);
    assert.equal(j.totals.accounts, 7);
    assert.equal(j.totals.connected, 7);
    assert.deepEqual(j.queues.map((x) => [x.mode, x.dev]), [["ranked", false], ["quick", false], ["quick", true]], "ranked first, dev last");
    const rk = j.queues[0];
    assert.deepEqual([rk.entries, rk.accounts, rk.groups, rk.version, rk.fp], [3, 3, 0, "0.1.0", "abababab"]);
    assert.equal(rk.longestWaitS, 17);
    assert.equal(rk.medianWaitS, 12);
    assert.equal(rk.window, 500, "the window of the entry that waited least (7 s: first step)");
    const qk = j.queues[1];
    assert.deepEqual([qk.entries, qk.accounts, qk.groups, qk.window], [2, 3, 1, null]);
    assert.deepEqual(qk.nm, { on: 1, off: 1, any: 0 });
    // entries: longest wait first
    assert.deepEqual(j.entries.map((e) => e.waitS), [17, 12, 7, 2, 2, 2]);
    const e0 = j.entries[0];
    assert.deepEqual(e0.members, [{ nick: "M0", points: 1000, letter: "D", guest: false }]);
    assert.deepEqual([e0.kind, e0.rankPref, e0.conn, e0.nm, e0.window], ["solo", "similar", "any", "on", 1000]);
    const e2 = j.entries.find((e) => e.members[0].nick === "M2");
    assert.deepEqual([e2.rankPref, e2.conn, e2.window, e2.members[0].letter], ["any", "best", null, "A"]);
    const g = j.entries.find((e) => e.kind === "group");
    assert.deepEqual(g.members.map((m) => m.nick), ["M4", "M5"]);
    assert.deepEqual([g.conn, g.nm, g.rankPref, g.window], ["good", "on", null, null]);
    assertNoSecrets(h, JSON.stringify(j));
});

test("Q a match waiting for accept (teams, time left, who accepted) and a room in progress (mode, fights so far)", async () => {
    const h = mmSetup();
    const ws = await fourSearching(h, "ranked");
    await h.advance(3000);
    await h.msg(ws[0], { t: "accept", key: ws[0].last("found").key });
    let { j } = await snap(h);
    assert.equal(j.totals.entries, 0, "found tickets are not counted as searching");
    assert.equal(j.found.length, 1);
    const f = j.found[0];
    assert.deepEqual([f.mode, f.acceptInS, f.accepted, f.of, f.diff], ["ranked", 7, 1, 4, 0]);
    assert.equal(f.teams.flat().length, 4);
    assert.equal(f.teams.flat().filter((m) => m.accepted).length, 1);
    assert.ok(f.teams.flat().every((m) => /^M\d$/.test(m.nick) && m.letter === "D" && m.points === 1000));
    assertNoSecrets(h, JSON.stringify(j));
    await h.acceptAll(ws);
    ({ j } = await snap(h));
    assert.deepEqual([j.found.length, j.live.length], [0, 1]);
    assert.deepEqual([j.live[0].mode, j.live[0].fightsDone, j.live[0].maxFights, j.live[0].nm], ["ranked", 0, 3, null]);
    assert.equal(j.live[0].teams.flat().length, 4);
    const passes = ws.map((w) => w.last("matched").pass);
    assertNoSecrets(h, JSON.stringify(j), passes);
    // one fight: the room tells the Hub (one internal request), the panel shows 1
    const mws = await h.enterAll(ws);
    await h.links(mws);
    await h.rmsg(mws[0], h.fight(1));
    for (const w of mws) await h.rmsg(w, h.result(1, 0));
    ({ j } = await snap(h));
    assert.equal(j.live[0].fightsDone, 1);
    assert.equal(j.live[0].ageS >= 0, true);
    // an older or bogus progress never goes back
    await h.hub.fetch(new Request("https://hub/progress", { method: "POST", body: JSON.stringify({ ref: Object.keys(h.hub.s.live)[0], fightsDone: 0 }) }));
    await h.hub.fetch(new Request("https://hub/progress", { method: "POST", body: "not json" }));
    ({ j } = await snap(h));
    assert.equal(j.live[0].fightsDone, 1);
});

test("Q quick room: fights counted without a cap (maxFights null); a guest has no points nor letter", async () => {
    const h = mmSetup({ DEV_ALLOW_GUESTS: "1" });
    const ws = await fourSearching(h, "quick", { nm: "off" });
    await h.acceptAll(ws);
    const mws = await h.enterAll(ws);
    await h.links(mws);
    for (let n = 1; n <= 4; n++) { await h.rmsg(mws[0], h.fight(n)); for (const w of mws) await h.rmsg(w, h.result(n, 0)); }
    const { j } = await snap(h);
    assert.deepEqual([j.live[0].mode, j.live[0].nm, j.live[0].fightsDone, j.live[0].maxFights], ["quick", "off", 4, null]);
    const g = await h.player("guest");
    await h.search(g, "quick");
    const { j: j2 } = await snap(h);
    const ge = j2.entries.find((e) => e.members[0].guest);
    assert.deepEqual([ge.members[0].points, ge.members[0].letter, ge.queue.startsWith("quick|")], [null, null, true]);
});

test("Q size cap: at most 200 entries (longest wait first), counts complete, the rest counted as truncated", async () => {
    const h = mmSetup();
    await h.hub.load();
    const s = h.hub.s, now = h.c.t;
    for (let i = 0; i < 250; i++) {
        const acc = "cc" + i.toString(16).padStart(22, "0");
        const id = "t" + i.toString(16).padStart(15, "0");
        s.tickets[id] = { id, mode: i % 2 ? "quick" : "ranked", nm: "any", rankPref: "similar", capMs: null, conn: "any", version: "0.1.0", fp: "ab".repeat(16), dev: false,
            members: [{ acc, nick: `N${i}`, points: 1000 + i, rank: null, geo: { lat: 1, lon: 2 }, guest: false, history: null }],
            leader: acc, joinedAt: now - i * 1000, seq: i, state: "queued", found: null, suggested: false, step: 0, party: null };
        s.byAcc[acc] = id;
    }
    const { j, r } = await snap(h);
    assert.equal(j.totals.entries, 250);
    assert.equal(j.entries.length, 200);
    assert.equal(j.truncated.entries, 50);
    assert.equal(j.entries[0].waitS, 249, "the longest waits are the ones kept");
    assert.equal(j.queues.reduce((n, q) => n + q.entries, 0), 250);
    const text = JSON.stringify(j);
    assert.ok(!text.includes("cc0000"), "no account id");
    assert.ok(text.length < 120_000, `bounded size (${text.length} bytes)`);
    assert.equal(r.headers.get("content-type"), "application/json");
});
