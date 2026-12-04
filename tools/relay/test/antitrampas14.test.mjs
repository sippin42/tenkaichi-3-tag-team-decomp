// (part antitrampas14) Integrity: strict majority / minority (A1, A2), the 60 s clock from both teams' reports (A3),
// official builds in ranked (A6, off by default), the game's hashed PC id (A7) and two ingest keys at once (A10).
// The backend's switches come from GET /ingest/mm/config ("integrity", TAGTEAM_API.md section 13). No network.
import test from "node:test";
import assert from "node:assert/strict";
import { setup, FAKE } from "./fakes.mjs";
import { fourSearching, mmSetup } from "./mmfakes.mjs";
import { LIMITS, diffFields, judge, judgeMm } from "../src/match.js";
import { _resetKeyMemo, postIngest, rankedBuildOk, readIntegrity, verifySession } from "../src/backend.js";
import worker from "../src/worker.js";

const INTEG = { v: 1, majority: true, resultWaitBothTeams: true, pcLink: true, rankedBuilds: { enabled: false, builds: [], fps: [] } };
const result = (n, winnerTeam = 0, extra = {}, hash = "9f".repeat(16)) => ({
    t: "result", n, hash,
    r: { winnerTeam, durationSec: 312, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s, leftAtFrame: null })), summary: { kills: 3 }, ...extra },
});
const fight = (n = 1) => ({ t: "fight", n, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s })) });
const matchBody = (h) => h.be.ingest.find((x) => x.path === "/tagteam/ingest/match")?.body;
const rep = (slot, ch, winnerTeam = 0, extra = {}) => ({ slot, contentHash: ch, hash: "h1", r: { winnerTeam, desync: false, durationSec: 300, map: 3, players: [], ...extra } });
const T = { 0: 0, 1: 0, 2: 1, 3: 1 };

// ---------- pure: judge / judgeMm ----------

test("judge: 4/0 ok; 3/1 with the switch = ok by majority + the minority and what differed; without it = mismatch, still marked", () => {
    const all = [0, 1, 2, 3].map((s) => rep(s, "A"));
    assert.equal(judge(all, { majority: true }).status, "ok");
    assert.deepEqual(judge(all, { majority: true }).minority, []);
    const three = [rep(0, "A"), rep(1, "A"), rep(2, "A"), rep(3, "B", 1)];
    const on = judge(three, { majority: true, teams: T, needBothTeams: true });
    assert.deepEqual([on.status, on.majority, on.resultMismatch, on.hashMismatch, on.desync, on.r.winnerTeam], ["ok", true, false, false, false, 0]);
    assert.deepEqual(on.minority, [{ slot: 3, fields: ["winnerTeam"] }]);
    const off = judge(three, { majority: false, teams: T, needBothTeams: true });
    assert.deepEqual([off.status, off.majority, off.resultMismatch], ["mismatch", false, true]);
    assert.deepEqual(off.minority, [{ slot: 3, fields: ["winnerTeam"] }], "the copy is marked even when the fight is annulled");
});

test("judge: 2 against 2, 1-1-1-1, a one-team majority and a majority that declares a desync stay a mismatch with no minority", () => {
    const o = { majority: true, teams: T, needBothTeams: true };
    for (const reps of [
        [rep(0, "A"), rep(1, "A"), rep(2, "B", 1), rep(3, "B", 1)],
        [rep(0, "A"), rep(1, "B"), rep(2, "C"), rep(3, "D")],
        [rep(0, "A"), rep(1, "A"), rep(2, "B", 1)], // 2 of 3 but both of team 0 (the decided edge case)
        [rep(0, "A", 0, { desync: true }), rep(1, "A", 0, { desync: true }), rep(2, "A", 0, { desync: true }), rep(3, "B", 1)],
    ]) {
        const v = judge(reps, o);
        assert.equal(v.status, "mismatch");
        assert.equal(v.majority, false);
        assert.deepEqual(v.minority, []);
    }
    // 2 of 3 from both teams: ok
    const v = judge([rep(0, "A"), rep(2, "A"), rep(1, "B", 1)], o);
    assert.deepEqual([v.status, v.minority], ["ok", [{ slot: 1, fields: ["winnerTeam"] }]]);
    // the same content and another summary hash: only "hash" differs
    const hx = [rep(0, "A"), rep(1, "A"), rep(2, "A"), { ...rep(3, "A"), hash: "h2" }];
    assert.deepEqual(judge(hx, o).minority, [{ slot: 3, fields: ["hash"] }]);
    assert.deepEqual(diffFields(rep(0, "A", 0, { summary: { a: 1 } }), rep(1, "B", 1, { summary: { a: 2 }, durationSec: 5 })), ["winnerTeam", "durationSec", "summary"]);
});

test("judgeMm: a majority must hold copies of both teams; the server's teams still rule; the whole-other-team-gone rule unchanged", () => {
    const teams = [0, 0, 1, 1];
    const players = [0, 1, 2, 3].map((s) => ({ slot: s, team: teams[s] }));
    const r = (s, ch, w = 0, pl = players) => ({ slot: s, contentHash: ch, hash: "h", r: { winnerTeam: w, desync: false, players: pl } });
    const ok = judgeMm([r(0, "A"), r(1, "A"), r(2, "A"), r(3, "B", 1)], teams, [false, false, false, false], { majority: true });
    assert.deepEqual([ok.status, ok.majority, ok.minority.map((x) => x.slot)], ["ok", true, [3]]);
    const one = judgeMm([r(0, "A"), r(1, "A"), r(2, "B", 1)], teams, [false, false, false, true], { majority: true });
    assert.deepEqual([one.status, one.majority], ["mismatch", false]);
    const swapped = players.map((p) => ({ ...p, team: 1 - p.team }));
    const bad = judgeMm([r(0, "A", 0, swapped), r(1, "A", 0, swapped), r(2, "A", 0, swapped), r(3, "B", 1)], teams, [false, false, false, false], { majority: true });
    assert.equal(bad.status, "mismatch");
    // all agree, the other team gone: as before
    const gone = judgeMm([r(0, "A"), r(1, "A")], teams, [false, false, true, true], { majority: true });
    assert.equal(gone.status, "ok");
    assert.equal(judgeMm([r(0, "A"), r(1, "A")], teams, [false, false, false, false], { majority: true }).status, "single_team");
});

// ---------- the Match room with the backend's switches ----------

test("A2 3 contra 1 in a session: the ingest gets the majority's result, verdict, every copy's report and the minority", async () => {
    const h = setup();
    h.be.mmConfig = { integrity: INTEG };
    const ws = await h.four();
    await h.msg(ws[0], fight(1));
    await h.advance(30_000);
    for (const k of [0, 1, 3]) await h.msg(ws[k], result(1, 0));
    await h.msg(ws[2], result(1, 1)); // a modified copy: "team 1 won"
    assert.equal(ws[0].last("fightDone").status, "ok");
    await h.advance(1);
    const b = matchBody(h);
    assert.equal(b.winnerTeam, 0);
    assert.deepEqual(b.flags, { desync: false, hashMismatch: false, resultMismatch: false });
    assert.equal(b.verdict, "majority");
    assert.deepEqual(b.minority, [{ slot: 2, fields: ["winnerTeam"] }]);
    assert.equal(b.closedBy, "all");
    assert.equal(b.reports.length, 4);
    const r2 = b.reports.find((x) => x.slot === 2);
    assert.deepEqual(r2, { slot: 2, ch: r2.ch, hash: "9f".repeat(16), winnerTeam: 1, desync: false, durationSec: 312, atS: 30, minority: true });
    assert.match(r2.ch, /^[0-9a-f]{16}$/);
    assert.ok(b.reports.filter((x) => x.slot !== 2).every((x) => !x.minority));
});

test("A2 switch off: annulled as before, the minority still goes for the marks; an older backend gets none of the new fields", async () => {
    const h = setup();
    h.be.mmConfig = { integrity: { ...INTEG, majority: false } };
    const ws = await h.four();
    await h.msg(ws[0], fight(1));
    for (const k of [0, 1, 3]) await h.msg(ws[k], result(1, 0));
    await h.msg(ws[2], result(1, 1));
    await h.advance(1);
    const b = matchBody(h);
    assert.equal(b.winnerTeam, -1);
    assert.equal(b.flags.resultMismatch, true);
    assert.equal(b.verdict, "mismatch");
    assert.deepEqual(b.minority, [{ slot: 2, fields: ["winnerTeam"] }]);
    const old = setup(); // GET /ingest/mm/config answers 404
    const w2 = await old.four();
    await old.msg(w2[0], fight(1));
    for (const k of [0, 1, 3]) await old.msg(w2[k], result(1, 0));
    await old.msg(w2[2], result(1, 1));
    await old.advance(1);
    const o = matchBody(old);
    assert.equal(o.winnerTeam, -1);
    for (const k of ["verdict", "reports", "minority", "closedBy"]) assert.equal(k in o, false, k);
});

test("A2: 2 contra 2 stays annulled (no minority)", async () => {
    const h = setup();
    h.be.mmConfig = { integrity: INTEG };
    const ws = await h.four();
    await h.msg(ws[0], fight(1));
    for (const k of [0, 1]) await h.msg(ws[k], result(1, 0));
    for (const k of [2, 3]) await h.msg(ws[k], result(1, 1));
    await h.advance(1);
    const b = matchBody(h);
    assert.equal(b.winnerTeam, -1);
    assert.equal(b.verdict, "mismatch");
    assert.equal("minority" in b, false);
});

test("A3: an early result alone no longer closes the fight 60 s later; the honest results at the real end count", async () => {
    const h = setup();
    h.be.mmConfig = { integrity: INTEG };
    const ws = await h.four();
    await h.msg(ws[0], fight(1));
    await h.advance(5_000);
    await h.msg(ws[0], result(1, 1)); // slot 0 claims a result 5 s into the fight
    await h.advance(LIMITS.RESULT_WAIT_MS + 10_000);
    assert.equal(matchBody(h), undefined, "still open after 60 s");
    await h.advance(200_000);
    for (const k of [1, 2, 3]) await h.msg(ws[k], result(1, 0)); // the real end
    assert.equal(ws[1].last("fightDone").status, "ok");
    await h.advance(1);
    const b = matchBody(h);
    assert.equal(b.winnerTeam, 0);
    assert.deepEqual(b.minority, [{ slot: 0, fields: ["winnerTeam"] }]);
    assert.equal(b.reports.find((x) => x.slot === 0).atS, 5);
    assert.equal(b.closedBy, "all");
});

test("A3: the 60 s start when both teams reported (or a team has nobody left); one silent team = the hard cap", async () => {
    const h = setup();
    h.be.mmConfig = { integrity: INTEG };
    const ws = await h.four();
    await h.msg(ws[0], fight(1));
    await h.msg(ws[0], result(1, 0));
    await h.advance(120_000);
    await h.msg(ws[2], result(1, 0)); // team 1 reports: the 60 s start now
    await h.advance(LIMITS.RESULT_WAIT_MS - 1_000);
    assert.equal(matchBody(h), undefined);
    await h.advance(2_000);
    assert.equal(matchBody(h).closedBy, "wait");
    // team 1 leaves entirely: the 60 s start then
    const g = setup();
    g.be.mmConfig = { integrity: INTEG };
    const w = await g.four();
    await g.msg(w[0], fight(1));
    await g.msg(w[0], result(1, 0));
    await g.msg(w[2], { t: "leave", why: 2, frame: 100 });
    await g.msg(w[3], { t: "leave", why: 2, frame: 120 });
    await g.advance(LIMITS.RESULT_WAIT_MS + 1_000);
    assert.equal(matchBody(g).closedBy, "wait");
    // one team never reports and stays connected: closed at the fight's start + 7320 s ("hard")
    const s = setup();
    s.be.mmConfig = { integrity: INTEG };
    const x = await s.four();
    await s.msg(x[0], fight(1));
    await s.msg(x[0], result(1, 0));
    await s.msg(x[1], result(1, 0));
    await s.advance(3600_000);
    assert.equal(matchBody(s), undefined);
    for (const k of [0, 1, 2, 3]) await s.msg(x[k], { t: "ready", cand: s.cands(k), nat: { symmetric: false } }); // (keep-alive messages: nothing)
    await s.advance(LIMITS.RESULT_HARD_MS);
    assert.equal(matchBody(s).closedBy, "hard");
});

test("A3 switch off: closed 60 s after the first result, as before", async () => {
    const h = setup();
    h.be.mmConfig = { integrity: { ...INTEG, resultWaitBothTeams: false } };
    const ws = await h.four();
    await h.msg(ws[0], fight(1));
    await h.msg(ws[0], result(1));
    await h.msg(ws[1], result(1));
    await h.advance(LIMITS.RESULT_WAIT_MS + 1);
    assert.equal(ws[0].last("fightDone").reporters, 2);
    assert.equal(matchBody(h).closedBy, "wait");
});

// ---------- A7: the game's hashed PC id ----------

test("A7: the hello's pch goes to verify-session only to a backend with integrity; a banned PC = banned; an older game: nothing", async () => {
    const pch = "c3".repeat(32);
    const h = setup();
    h.be.mmConfig = { integrity: INTEG };
    const w0 = await h.connect(true);
    await h.msg(w0, { t: "hello", p: 1, token: "token-player-0-xxxxxxxx", pch, pc: "ab".repeat(16), game: { version: "0.1.0", fp: "ab".repeat(16) } });
    assert.equal(w0.last("welcome").slot, 0);
    assert.equal(h.be.verifyBodies.at(-1).pc, pch);
    const w1 = await h.connect();
    await h.msg(w1, { t: "hello", p: 1, token: "token-player-1-xxxxxxxx", game: { version: "0.1.0", fp: "ab".repeat(16) } }); // an older game
    assert.equal("pc" in h.be.verifyBodies.at(-1), false);
    const w2 = await h.connect();
    await h.msg(w2, { t: "hello", p: 1, token: "token-player-2-xxxxxxxx", pch: "NOT-HEX", game: { version: "0.1.0", fp: "ab".repeat(16) } });
    assert.equal("pc" in h.be.verifyBodies.at(-1), false, "malformed: ignored");
    h.be.bannedPcs = new Set([pch]);
    const w3 = await h.connect();
    await h.msg(w3, { t: "hello", p: 1, token: "token-player-3-xxxxxxxx", pch, game: { version: "0.1.0", fp: "ab".repeat(16) } });
    assert.equal(w3.last("error").code, "banned");
    // a backend without integrity never gets the field
    const o = setup();
    const v0 = await o.connect(true);
    await o.msg(v0, { t: "hello", p: 1, token: "token-player-0-xxxxxxxx", pch, game: { version: "0.1.0", fp: "ab".repeat(16) } });
    assert.equal("pc" in o.be.verifyBodies.at(-1), false);
});

test("A7: the Hub passes pch too", async () => {
    const h = mmSetup();
    h.be.integrity = INTEG;
    const ws = await h.connect();
    await h.msg(ws, { t: "hello", p: 1, token: "token-mm-0-xxxxxxxx", pch: "d4".repeat(32), caps: ["mm"], game: { version: "0.1.0", fp: "ab".repeat(16) } });
    assert.ok(ws.last("welcome"));
    assert.equal(h.be.verifyBodies.at(-1).pc, "d4".repeat(32));
});

// ---------- A6: official builds in ranked ----------

test("A6 rankedBuildOk: off / empty lists = everything; a prefix of a listed commit; fingerprints; an older game without build", () => {
    assert.equal(rankedBuildOk(null, "", "x"), true);
    assert.equal(rankedBuildOk({ rankedBuilds: { enabled: false, builds: ["9bea8a67"], fps: [] } }, "1234567", "ab"), true);
    const on = { rankedBuilds: { enabled: true, builds: ["9bea8a67"], fps: [] } };
    assert.equal(rankedBuildOk(on, "9bea8a6735f2a2301b57a8e49826e6477d966697", "ab"), true);
    assert.equal(rankedBuildOk(on, "9bea8a6", "ab"), true);
    assert.equal(rankedBuildOk(on, "ac64ee9d", "ab"), false);
    assert.equal(rankedBuildOk(on, "", "ab"), false);
    assert.equal(rankedBuildOk({ rankedBuilds: { enabled: true, builds: [], fps: [] } }, "", "ab"), true);
    const fp = { rankedBuilds: { enabled: true, builds: [], fps: ["ab".repeat(16)] } };
    assert.equal(rankedBuildOk(fp, "", "ab".repeat(16)), true);
    assert.equal(rankedBuildOk(fp, "", "cd".repeat(16)), false);
    assert.equal(readIntegrity({ v: 1, rankedBuilds: { enabled: true, builds: ["9BEA8A67", "zz"] } }).rankedBuilds.builds.join(), "9bea8a67");
    assert.equal(readIntegrity({ majority: true }), null, "no v: an older backend");
});

test("A6 in the Hub: off by default (anyone searches ranked); on: another build gets ranked off (the game's 'closed' note), quick still works", async () => {
    const h = mmSetup();
    h.be.integrity = INTEG; // switch off
    const a = await fourSearching(h, "ranked", {}, [0, 1, 2, 3]);
    assert.ok(a.every((w) => w.last("queued")), "everyone queued");
    const g = mmSetup();
    g.be.integrity = { ...INTEG, rankedBuilds: { enabled: true, builds: ["9bea8a67"], fps: [] } };
    const ok = await g.player(0, { game: { build: "9bea8a6735f2a2301b57a8e49826e6477d966697" } });
    assert.equal(ok.last("welcome").ranked.enabled, true);
    await g.search(ok, "ranked");
    assert.ok(ok.last("queued"));
    const other = await g.player(1, { game: { build: "ac64ee9d1234567" } });
    assert.deepEqual(other.last("welcome").ranked, { enabled: false, why: "build_not_ranked" });
    await g.search(other, "ranked");
    assert.deepEqual(other.last("error"), { t: "error", code: "ranked_off", fatal: false, reason: "build_not_ranked" });
    await g.search(other, "quick");
    assert.equal(other.last("queued").mode, "quick");
});

// ---------- A10: two ingest keys ----------

test("A10: the Worker retries a refused key with TAGTEAM_INGEST_KEY_PREV and remembers the one that works; the admin route takes both", async () => {
    _resetKeyMemo();
    const h = setup();
    const env = { TAGTEAM_BACKEND_URL: FAKE.BACKEND, TAGTEAM_INGEST_KEY: "brand-new-key-not-on-render-yet", TAGTEAM_INGEST_KEY_PREV: FAKE.INGEST_KEY };
    assert.equal(await postIngest(env, "/tagteam/ingest/live", { matchId: "x", state: "ended" }, h.be.fetch), "done");
    const rejects = h.be.keyRejects;
    assert.equal(await postIngest(env, "/tagteam/ingest/live", { matchId: "y", state: "ended" }, h.be.fetch), "done");
    assert.equal(h.be.keyRejects, rejects, "the second one goes with the key that worked");
    const v = await verifySession(env, "token-player-0-xxxxxxxx", h.be.fetch);
    assert.equal(v.ok, true);
    // neither works: as before (kept for retries, never dropped)
    _resetKeyMemo();
    assert.equal(await postIngest({ ...env, TAGTEAM_INGEST_KEY_PREV: "also-wrong" }, "/tagteam/ingest/live", { matchId: "z", state: "ended" }, h.be.fetch), "retry");
    // the admin queue route (the backend calls the Worker with its key) during a rotation
    const HUB = { idFromName: () => "hub", get: () => ({ fetch: async () => new Response("{}", { status: 200 }) }) };
    const get = (key, extra = {}) => worker.fetch(new Request("https://relay.example/v1/hub/admin/queue", { headers: { "x-tagteam-key": key } }), { TAGTEAM_INGEST_KEY: "new-key-000000000000", HUB, ...extra });
    assert.equal((await get("new-key-000000000000")).status, 200);
    assert.equal((await get("old-key-000000000000")).status, 401);
    assert.equal((await get("old-key-000000000000", { TAGTEAM_INGEST_KEY_PREV: "old-key-000000000000" })).status, 200);
    assert.equal((await get("other-key-0000000000", { TAGTEAM_INGEST_KEY_PREV: "old-key-000000000000" })).status, 401);
});
