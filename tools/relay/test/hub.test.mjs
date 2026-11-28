// Part W1: the matchmaker Hub and its rooms (Match "mm"), message by message. No network; synthetic secrets.
import test from "node:test";
import assert from "node:assert/strict";
import { accOf, fourSearching, mmSetup } from "./mmfakes.mjs";
import { judgeMm } from "../src/match.js";
import worker from "../src/worker.js";

test("W1 ranked, 4 solos: found to the 4, accept within 10 s, matched with a one-use pass, slot and team; best with worst vs the two middle", async () => {
    const h = mmSetup();
    [1000, 1200, 1300, 1400].forEach((p, i) => h.points(i, p));
    const ws = await fourSearching(h, "ranked");
    assert.equal(ws[0].last("welcome").ranked.enabled, true);
    assert.equal(ws[0].all("queued").length, 1);
    const f = ws.map((w) => w.last("found"));
    assert.ok(f.every((x) => x && x.key === f[0].key && x.acceptInS === 10 && x.mode === "ranked"));
    // teams of the "found": (1400 + 1000) vs (1300 + 1200)
    assert.deepEqual(f[0].teams.map((t) => t.map((p) => p.nick).sort()), [["M0", "M3"], ["M1", "M2"]]);
    await h.acceptAll(ws);
    const mt = ws.map((w) => w.last("matched"));
    assert.ok(mt.every((m) => m && /^\/v1\/match\/[0-9a-f]{32}$/.test(m.url) && /^[0-9a-f]{32}$/.test(m.pass)));
    assert.equal(new Set(mt.map((m) => m.url)).size, 1);
    assert.deepEqual(mt.map((m) => m.slot).sort(), [0, 1, 2, 3]);
    const bySlot = Object.fromEntries(mt.map((m, i) => [m.slot, i]));
    assert.deepEqual([bySlot[0], bySlot[1]].sort(), [0, 3], "team 0 = the best (3) with the worst (0)");
    assert.equal(mt[3].team, 0);
    assert.equal(mt[3].slot, 0, "the higher points lead the team");
    assert.equal(mt[0].rules.newMechanics, true);
    // nobody's account id goes to a client
    assert.ok(!JSON.stringify(ws.map((w) => w.sent)).includes(accOf(1)));
});

test("W1 room: pass enters once (reuse refused), start carries the server's rules and teams (slot 0's cfg ignored), fight teams checked, mode ranked reported", async () => {
    const h = mmSetup();
    h.be.mmConfig = {}; // a backend with the matchmaker routes: the match ingest carries the mm block
    const ws = await fourSearching(h, "ranked");
    await h.acceptAll(ws);
    const mws = await h.enterAll(ws);
    const st = mws.map((w) => w.last("start"));
    assert.ok(st.every(Boolean), "the 4 started");
    assert.deepEqual(st[1].mm.teams, [0, 0, 1, 1]);
    assert.equal(st[1].mm.mode, "ranked");
    assert.equal(st[1].cfg.newMechanics, true, "cfg = the server's rules");
    assert.equal(st[1].cfg.rules, undefined, "slot 0's cfg is not passed on");
    // the same pass again: refused
    const again = await h.enter(ws.find((w) => w.last("matched").slot === 2));
    assert.equal(again.last("error").code, "pass_used");
    const bad = await h.enter(ws[0], { pass: "00".repeat(16) });
    assert.equal(bad.last("error").code, "bad_pass");
    await h.links(mws);
    // slot 0 says other teams: refused
    await h.rmsg(mws[0], h.fight(1, [0, 1, 0, 1]));
    assert.deepEqual([mws[0].last("error").code, mws[0].last("error").detail], ["bad_fight", "teams"]);
    await h.rmsg(mws[0], h.fight(1));
    await h.advance(100); // the "started" report goes out
    for (const w of mws) await h.rmsg(w, h.result(1, 0));
    assert.equal(mws[0].last("fightDone").status, "ok");
    await h.advance(1000);
    const live = h.ingest("/tagteam/ingest/live")[0].body;
    assert.equal(live.mode, "ranked");
    const mi = h.ingest("/tagteam/ingest/match")[0].body;
    assert.equal(mi.mode, "ranked");
    assert.equal(mi.winnerTeam, 0);
    assert.equal(mi.sessionId, [...h.rooms.values()][0].m.s.sessionId);
    assert.match(mi.sessionId, /^cf-/);
    assert.equal(mi.fightIndex, 1);
    assert.deepEqual(mi.teamOrigin, ["solo", "solo"]);
    assert.ok(Number.isFinite(Date.parse(mi.sessionAt)));
    assert.ok(mi.players.every((p) => p.exit === undefined), "nobody left");
});

test("W1d ranked room: at most 3 fights (the Worker's cap, not the game's); maxFights 3 in matched, start and session", async () => {
    const h = mmSetup();
    const ws = await fourSearching(h, "ranked");
    await h.acceptAll(ws);
    assert.ok(ws.every((w) => w.last("matched").maxFights === 3), "matched carries the ranked cap");
    const mws = await h.enterAll(ws);
    assert.ok(mws.every((w) => w.last("start").mm.maxFights === 3), "start carries the ranked cap");
    await h.links(mws);
    for (let n = 1; n <= 3; n++) {
        await h.rmsg(mws[0], h.fight(n));
        for (const w of mws) await h.rmsg(w, h.result(n, n % 2));
        assert.equal(mws[0].last("fightDone").n, n);
    }
    await h.rmsg(mws[0], h.fight(4));
    assert.deepEqual([mws[0].last("error").code, mws[0].last("error").max], ["fight_limit", 3]);
    await h.advance(1000);
    const mi = h.ingest("/tagteam/ingest/match").map((x) => x.body);
    assert.equal(mi.length, 3, "the 4th ranked fight never reaches the backend");
    assert.ok(mi.every((b) => b.mode === "ranked"));
});

test("W1d quick room: no fight cap (unlimited rematches), the maxFights field is ABSENT (not 0, not null) in matched, start and session; reported as casual / quick without points", async () => {
    const h = mmSetup();
    const ws = await fourSearching(h, "quick");
    await h.acceptAll(ws);
    for (const w of ws) {
        const m = w.last("matched");
        assert.equal(m.mode, "quick");
        assert.equal(Object.prototype.hasOwnProperty.call(m, "maxFights"), false, "matched: no maxFights key in quick");
    }
    const mws = await h.enterAll(ws);
    await h.links(mws);
    const N = 6;
    for (let n = 1; n <= N; n++) {
        await h.rmsg(mws[0], h.fight(n));
        for (const w of mws) await h.rmsg(w, h.result(n, n % 2));
        assert.equal(mws[0].last("fightDone").n, n, `quick fight ${n} accepted`);
    }
    assert.ok(mws.every((w) => w.all("error").every((e) => e.code !== "fight_limit")), "no fight_limit in quick");
    // every mm block a copy got (welcome / start / session): no maxFights key at all
    const blocks = mws.flatMap((w) => w.sent.filter((x) => x && x.mm).map((x) => x.mm));
    assert.ok(blocks.length >= 4, "the copies got mm blocks");
    assert.ok(blocks.every((b) => b.mode === "quick" && !Object.prototype.hasOwnProperty.call(b, "maxFights")), "mm block: no maxFights key in quick");
    assert.ok(!mws.some((w) => JSON.stringify(w.sent).includes("maxFights")), "the word maxFights never reaches a quick copy from the room");
    await h.advance(1000);
    const mi = h.ingest("/tagteam/ingest/match").map((x) => x.body);
    assert.equal(mi.length, N);
    assert.ok(mi.every((b) => b.mode === "casual" && b.casualKind === "quick"));
    assert.ok(mi.every((b) => b.sessionId === undefined && b.fightIndex === undefined), "a backend without the matchmaker routes never gets the B8 fields");
});

test("W1 judge: a result needs copies of BOTH teams; 2 copies of one team only count when the whole other team left and lost", async () => {
    const h = mmSetup();
    const ws = await fourSearching(h, "ranked");
    await h.acceptAll(ws);
    const mws = await h.enterAll(ws);
    await h.links(mws);
    await h.rmsg(mws[0], h.fight(1));
    // team 1's copies drop (no leave) and never report; team 0's 2 copies agree: not enough
    await h.rmsg(mws[0], h.result(1, 0));
    await h.rmsg(mws[1], h.result(1, 0));
    await h.advance(61_000);
    assert.equal(mws[0].last("fightDone").status, "single_team");
    assert.equal(h.ingest("/tagteam/ingest/match").at(-1).body.winnerTeam, -1);
    // fight 2: the 2 of team 1 leave (both): team 0's 2 copies are enough, the result says team 0 won
    await h.rmsg(mws[0], h.fight(2));
    await h.rmsg(mws[2], { t: "leave", frame: 100, why: 4 });
    await h.rmsg(mws[3], { t: "leave", frame: 120, why: 2 });
    await h.rmsg(mws[0], h.result(2, 0, { 2: 100, 3: 120 }));
    await h.rmsg(mws[1], h.result(2, 0, { 2: 100, 3: 120 }));
    assert.equal(mws[0].last("fightDone").status, "ok");
    await h.advance(1000);
    assert.equal(h.ingest("/tagteam/ingest/match").at(-1).body.winnerTeam, 0);
    assert.equal(h.ingest("/tagteam/ingest/report").length, 2, "the 2 abandons are reported");
});

test("W1 surrender (leave why 3) is a normal defeat: no leave report, exit surrender for the backend; closing the game (why 4) is an abandon", async () => {
    const h = mmSetup();
    h.be.mmConfig = {};
    const ws = await fourSearching(h, "ranked");
    await h.acceptAll(ws);
    const mws = await h.enterAll(ws);
    await h.links(mws);
    await h.rmsg(mws[0], h.fight(1));
    await h.rmsg(mws[2], { t: "leave", frame: 500, why: 3 });
    for (const w of [mws[0], mws[1], mws[3]]) await h.rmsg(w, h.result(1, 0, { 2: 500 }));
    await h.advance(1000);
    assert.equal(h.ingest("/tagteam/ingest/report").length, 0);
    const mi = h.ingest("/tagteam/ingest/match")[0].body;
    assert.equal(mi.players[2].exit, "surrender");
    assert.equal(mi.players[2].leftAtFrame, 500);
    // another room: closing the game in the middle of the fight (why 4) is an abandon
    const h2 = mmSetup();
    h2.be.mmConfig = {};
    const ws2 = await fourSearching(h2, "ranked");
    await h2.acceptAll(ws2);
    const m2 = await h2.enterAll(ws2);
    await h2.links(m2);
    await h2.rmsg(m2[0], h2.fight(1));
    await h2.rmsg(m2[3], { t: "leave", frame: 600, why: 4 });
    for (const w of m2.slice(0, 3)) await h2.rmsg(w, h2.result(1, 0, { 3: 600 }));
    await h2.advance(1000);
    const rep = h2.ingest("/tagteam/ingest/report");
    assert.equal(rep.length, 1);
    assert.equal(rep[0].body.targetId, accOf(ws2.find((w) => w.last("matched").slot === 3).i));
    assert.equal(h2.ingest("/tagteam/ingest/match")[0].body.players[3].exit, "quit");
});

test("W1 queues never mix: ranked / quick, game version, disc fingerprint, dev accounts only with dev; quick 'any' joins on or off and 'on' wins", async () => {
    const h = mmSetup();
    h.be.accounts.get("token-mm-7-xxxxxxxx").dev = true;
    const a = [];
    a.push(await h.player(0)); await h.search(a[0], "ranked");
    a.push(await h.player(1)); await h.search(a[1], "quick");
    a.push(await h.player(2, { game: { version: "0.1.1" } })); await h.search(a[2], "ranked");
    a.push(await h.player(3, { game: { fp: "cd".repeat(16) } })); await h.search(a[3], "ranked");
    a.push(await h.player(7)); await h.search(a[4], "ranked");
    assert.ok(a.every((w) => !w.last("found")), "5 tickets in 5 different queues: no match");
    // quick: off, off, any, any -> one match in "off"; on, any, any, any -> "on"
    const h2 = mmSetup();
    const q = [];
    for (const [i, nm] of [[0, "off"], [1, "on"], [2, "any"], [3, "off"], [4, "any"]]) { const w = await h2.player(i); q.push(w); await h2.search(w, "quick", { nm }); }
    const f = q.map((w) => w.last("found"));
    assert.ok(!f[1], "the 'on' ticket waits: 'on' has only 3 (on, any, any) while 'off' + 'any' make 4");
    assert.deepEqual(f.map((x) => x?.nm ?? null), ["off", null, "off", "off", "off"]);
    const h3 = mmSetup();
    const r = [];
    for (const [i, nm] of [[0, "any"], [1, "on"], [2, "any"], [3, "any"]]) { const w = await h3.player(i); r.push(w); await h3.search(w, "quick", { nm }); }
    assert.ok(r.every((w) => w.last("found")?.nm === "on"), "on + any = on");
    await h3.acceptAll(r);
    assert.equal(r[0].last("matched").rules.newMechanics, true);
});

test("W1 ranked window by waiting time: 500 at once, wider every step (here 1500 at 20 s); 'any' opens it from the start", async () => {
    const h = mmSetup();
    [1000, 1000, 2200, 2200].forEach((p, i) => h.points(i, p));
    // a group-free split can do (2200+1000) vs (2200+1000) = 0 difference, but the 4's spread (1200) must be <= 2 x window
    const ws = await fourSearching(h, "ranked");
    assert.ok(!ws[0].last("found"), "spread 1200 > 2 x 500");
    await h.advance(10_000);
    assert.ok(ws[0].last("found"), "at 10 s: window 1000, spread 1200 <= 2000");
    // two groups 1000+1000 vs 2200+2200: difference 1200 -> needs the 1500 window (20 s)
    const g = mmSetup();
    [1000, 1000, 2200, 2200].forEach((p, i) => g.points(i, p));
    const p = [];
    for (let i = 0; i < 4; i++) p.push(await g.player(i));
    await g.msg(p[0], { t: "party", op: "create" });
    await g.msg(p[1], { t: "party", op: "join", code: p[0].last("party").code });
    await g.msg(p[2], { t: "party", op: "create" });
    await g.msg(p[3], { t: "party", op: "join", code: p[2].last("party").code });
    assert.equal(p[1].last("party").members.length, 2);
    await g.search(p[0], "ranked");
    await g.search(p[2], "ranked");
    assert.equal(p[1].last("queued").group, true, "the partner hears the group's search too");
    await g.advance(10_000);
    assert.ok(!p[0].last("found"));
    assert.equal(p[0].last("queued").window, 1000, "a status on each step");
    await g.advance(10_000);
    assert.ok(p[0].last("found") && p[3].last("found"));
    assert.deepEqual(p[0].last("found").teams.map((t) => t.map((x) => x.nick).sort()), [["M0", "M1"], ["M2", "M3"]], "group vs group: one split");
    // "any" from the start
    const z = mmSetup();
    [1000, 1000, 9000, 9000].forEach((pt, i) => z.points(i, pt));
    const zs = await fourSearching(z, "ranked", { rank: "any" });
    assert.ok(zs[0].last("found"));
});

test("W1 group + 2 solos: the group is one team; the group's 2-rank rule (letter by points, also with < 5 ranked)", async () => {
    const h = mmSetup();
    [1000, 6000, 1200, 1300].forEach((p, i) => h.points(i, p)); // D and B: gap 2, allowed
    const p = [];
    for (let i = 0; i < 4; i++) p.push(await h.player(i));
    await h.msg(p[0], { t: "party", op: "create" });
    await h.msg(p[1], { t: "party", op: "join", code: p[0].last("party").code });
    await h.msg(p[1], { t: "search", mode: "ranked" });
    assert.equal(p[1].last("error").code, "not_leader");
    await h.search(p[0], "ranked", { rank: "any" });
    await h.search(p[2], "ranked", { rank: "any" });
    await h.search(p[3], "ranked", { rank: "any" });
    const f = p[2].last("found");
    assert.deepEqual(f.teams.map((t) => t.map((x) => x.nick).sort()), [["M0", "M1"], ["M2", "M3"]]);
    await h.acceptAll(p);
    assert.equal(p[0].last("matched").slot, 0, "the group's leader leads its team");
    // D with A (gap 3): refused
    const g = mmSetup();
    [1000, 8000].forEach((pt, i) => g.points(i, pt));
    const q = [await g.player(0), await g.player(1)];
    await g.msg(q[0], { t: "party", op: "create" });
    await g.msg(q[1], { t: "party", op: "join", code: q[0].last("party").code });
    await g.search(q[0], "ranked");
    assert.deepEqual([q[0].last("error").code, q[0].last("error").letters], ["group_rank_gap", ["D", "A"]]);
    await g.search(q[0], "quick");
    assert.equal(q[1].last("queued").mode, "quick", "quick match has no rank rule");
});

test("W1 quick match: no balance, by order of arrival (the first 4 whatever their points); 'cancel' leaves the queue", async () => {
    const h = mmSetup();
    [1000, 9000, 1100, 9500, 1050].forEach((p, i) => h.points(i, p));
    const ws = [];
    for (let i = 0; i < 5; i++) {
        const w = await h.player(i);
        ws.push(w);
        if (i === 1) { await h.search(w, "quick"); await h.msg(w, { t: "cancel" }); assert.equal(w.last("dropped").reason, "cancelled"); continue; }
        await h.search(w, "quick");
    }
    assert.ok(!ws[1].last("found"));
    const f = ws[0].last("found");
    assert.ok(f && ws[4].last("found"));
    assert.deepEqual(f.teams.map((t) => t.map((x) => x.nick)), [["M0", "M2"], ["M3", "M4"]], "first two vs next two, no balance");
    // a cancel and a new search at once: 3 s gap
    await h.search(ws[1], "quick");
    assert.equal(ws[1].last("error").code, "search_rate");
});

// one full ranked room with fight 1 counted, then everyone leaves (the Hub hears the outcome)
async function playOne(h, ws) {
    await h.acceptAll(ws);
    const mws = await h.enterAll(ws);
    await h.links(mws);
    await h.rmsg(mws[0], h.fight(1));
    for (const w of mws) await h.rmsg(w, h.result(1, 0));
    for (const w of mws) await h.rmsg(w, { t: "leave", why: 1 });
    return mws;
}

test("W1 histories (ranked only): the same rivals / the same solo partner are not matched again (Hub's copy and the backend's); quick ignores them", async () => {
    const h = mmSetup();
    let ws = await fourSearching(h, "ranked");
    await playOne(h, ws);
    assert.equal(Object.keys(h.hub.s.live).length, 0, "the room told the Hub it ended");
    const before = ws[0].last("found").teams.map((t) => t.map((x) => x.nick).sort().join("+")).sort();
    for (const w of ws) await h.search(w, "ranked");
    // the same 4 again (solos): only a split with other rivals AND other partners is possible (exact-team rule)
    const again = ws[0].all("found")[1];
    assert.ok(again);
    const now = again.teams.map((t) => t.map((x) => x.nick).sort().join("+")).sort();
    assert.ok(before.every((t) => !now.includes(t)), `${before} vs ${now}`);
    // the same 4 in quick match: matched at once
    for (const w of ws) await h.msg(w, { t: "cancel" });
    await h.advance(4000);
    for (const w of ws) await h.search(w, "quick");
    assert.ok(ws.every((w) => w.last("found")?.mode === "quick"));
    // the backend's history in the profile blocks too (a Hub that restarted and lost its own copy)
    const g = mmSetup();
    const sess = { sessionId: "cf-oldsession01", at: 1, four: [accOf(0), accOf(1), accOf(2), accOf(3)].sort() };
    g.points(0, 1000, { history: { opponents: [{ ...sess, team: [accOf(2), accOf(3)].sort() }], partners: [{ partner: accOf(1), sessionId: sess.sessionId, at: 1 }] } });
    g.points(2, 1000, { history: { opponents: [{ ...sess, team: [accOf(0), accOf(1)].sort() }], partners: [] } });
    g.points(1, 1000, { history: { opponents: [{ ...sess, team: [accOf(2), accOf(3)].sort() }], partners: [{ partner: accOf(0), sessionId: sess.sessionId, at: 1 }] } });
    const gs = await fourSearching(g, "ranked");
    const f = gs[0].last("found");
    assert.ok(f, "another split is still possible");
    const teams = f.teams.map((t) => t.map((x) => x.nick).sort().join("+")).sort();
    assert.ok(!teams.includes("M0+M1") && !teams.includes("M2+M3"), "neither the remembered rivals nor the remembered partners");
});

test("W1 accept: who does not accept in 10 s leaves the queue (no points), the miss goes to the backend; the others go back with their waiting time; 3 misses = cooldown from the backend", async () => {
    const h = mmSetup();
    const ws = await fourSearching(h, "ranked");
    const since = ws[0].last("queued").since;
    for (const w of ws.slice(0, 3)) await h.msg(w, { t: "accept", key: w.last("found").key });
    assert.equal(ws[3].last("foundStatus").accepted, 3);
    await h.advance(10_000);
    assert.equal(ws[3].last("dropped").reason, "not_accepted");
    for (const w of ws.slice(0, 3)) assert.deepEqual([w.last("requeued").reason, w.last("requeued").since], ["other_not_accepted", since]);
    const pen = h.ingest("/tagteam/ingest/penalty");
    assert.equal(pen.length, 1);
    assert.deepEqual([pen[0].body.accountId, pen[0].body.kind], [accOf(3), "accept_miss"]);
    assert.match(pen[0].body.idemKey, /accept_miss/);
    // a declined "found" is a miss too; the third one in 15 min: the backend answers a cooldown, the search is refused
    for (let k = 0; k < 2; k++) {
        await h.advance(61_000); // fresh profile
        await h.search(ws[3], "ranked");
        await h.msg(ws[3], { t: "decline", key: ws[3].last("found").key });
        assert.equal(ws[3].last("dropped").reason, "not_accepted");
        for (const w of ws.slice(0, 3)) if (w.last("found")) { await h.msg(w, { t: "cancel" }); }
        await h.advance(4000);
        for (const w of ws.slice(0, 3)) { if (!h.hub.s.byAcc[accOf(w.i)]) await h.search(w, "ranked"); }
    }
    assert.equal(h.be.penalties.filter((x) => x.accountId === accOf(3)).length, 3);
    await h.advance(61_000);
    await h.search(ws[3], "ranked");
    const e = ws[3].last("error");
    assert.equal(e.code, "cooldown");
    assert.ok(e.untilS > 0 && e.untilS <= 300);
    // W1c: the 3rd miss answers the cooldown and the Hub uses it at once (no wait for the profile to be read again)
    const k = mmSetup();
    const ks = await fourSearching(k, "ranked", {}, [0, 1, 2, 3]);
    const extra = [];
    for (let i = 4; i < 7; i++) { const w = await k.player(i); extra.push(w); }
    for (let round = 0; round < 3; round++) {
        await k.msg(ks[3], { t: "decline", key: ks[3].last("found").key });
        await k.advance(100); // the outbox delivers the miss
        if (round < 2) { await k.search(ks[3], "ranked"); }
    }
    await k.search(ks[3], "ranked");
    assert.equal(ks[3].last("error").code, "cooldown", "seen right after the third miss");
    // quick match: not accepting is not a miss
    const q = mmSetup();
    const qs = await fourSearching(q, "quick");
    await q.advance(10_000);
    assert.equal(q.ingest("/tagteam/ingest/penalty").length, 0);
    assert.equal(qs[0].last("dropped").reason, "not_accepted");
});

test("W1 latency: estimate from the location before connecting (connection choice never opened); measured worst of the 6 links over cap + 20 ms closes the room without blame and the 4 go back with their time", async () => {
    const h = mmSetup();
    const ws = [];
    for (const [i, geo] of [[0, "ba"], [1, "ba"], [2, "scl"], [3, "mad"]]) { const w = await h.player(i, { geo }); ws.push(w); await h.search(w, "ranked", { conn: "best" }); }
    assert.ok(!ws[0].last("found"), "Madrid ~ 230 ms from Buenos Aires: over 150");
    await h.advance(200_000);
    assert.ok(!ws[0].last("found"), "never opened");
    const w4 = await h.player(4, { geo: "scl" });
    await h.search(w4, "ranked", { conn: "good" });
    const f = ws[0].last("found");
    assert.ok(f && w4.last("found") && !ws[3].last("found"));
    const four = [ws[0], ws[1], ws[2], w4];
    const since = four.map((w) => w.last("queued").since);
    assert.equal(since[0] + 200_000, since[3]);
    await h.acceptAll(four);
    const mws = await h.enterAll(four);
    // measured: link 0-3 at 190 ms (> 150 + 20)
    await h.links(mws, (a, b) => (Math.min(a, b) === 0 && Math.max(a, b) === 3 ? 190 : 40));
    for (const w of mws) assert.deepEqual([w.last("closed").reason, w.last("closed").worstMs, w.last("closed").capMs], ["latency", 190, 150]);
    four.forEach((w, k) => assert.deepEqual([w.last("requeued").reason, w.last("requeued").since], ["latency", since[k]]));
    assert.equal(h.ingest("/tagteam/ingest/penalty").length, 0, "no blame");
    assert.equal(h.hub.s.incompat.length, 1, "that pair is kept apart for 10 min");
    assert.ok(!four.some((w) => w.all("found").length > 1), "the same 4 are not put together again (the slow pair)");
});

test("W1 suggest: a ranked search that waited 5 min gets a suggestion (the search goes on); a status on each window step only", async () => {
    const h = mmSetup();
    const ws = [];
    for (let i = 0; i < 3; i++) { const w = await h.player(i); ws.push(w); await h.search(w, "ranked"); }
    await h.advance(299_000);
    assert.equal(ws[0].last("suggest"), undefined);
    assert.deepEqual(ws[0].all("queued").map((q) => q.window), [500, 1000, 1500, 2240, 4480, null]);
    await h.advance(2000);
    assert.deepEqual([ws[0].last("suggest").quick, ws[0].last("suggest").waitS], [true, 300]);
    assert.ok(h.hub.s.tickets[h.hub.s.byAcc[accOf(0)]], "still searching");
    assert.ok(h.hub.s.stats.alarms <= 8, `alarms only at the steps and the suggestion: ${h.hub.s.stats.alarms}`);
});

// four players in a started room (links measured), before fight 1 = the character select
async function inSelect(h, mode = "ranked") {
    const ws = await fourSearching(h, mode);
    await h.acceptAll(ws);
    const mws = await h.enterAll(ws);
    await h.links(mws);
    const hubOf = (slot) => ws.find((w) => w.last("matched").slot === slot);
    return { ws, mws, hubOf };
}

test("W1 selector penalties (ranked, before fight 1): from the culprit itself, or copies of BOTH teams; two rivals alone do not count; the others go back to the queue", async () => {
    const h = mmSetup();
    const { mws, hubOf } = await inSelect(h);
    // (R5) the server's own count: a time-out before 40 s of select is refused (and is no vote)
    await h.rmsg(mws[2], { t: "abort", n: 1, slot: 0, reason: "select_timeout" });
    assert.equal(mws[2].last("error").code, "abort_too_early");
    await h.advance(45_000);
    // slots 2 and 3 (team 1) say slot 0 timed out: not enough (no copy of slot 0's team)
    await h.rmsg(mws[2], { t: "abort", n: 1, slot: 0, reason: "select_timeout" });
    await h.rmsg(mws[3], { t: "abort", n: 1, slot: 0, reason: "select_timeout" });
    assert.equal(mws[3].last("abortSeen").votes, 2);
    assert.equal(mws[0].last("closed"), undefined);
    // slot 1 (slot 0's partner) agrees: both teams -> accepted: penalized now, the room closes with the first leave
    await h.rmsg(mws[1], { t: "abort", n: 1, slot: 0, reason: "select_timeout" });
    assert.equal(mws[1].last("abortSeen").accepted, true);
    assert.equal(mws[0].last("closed"), undefined);
    await h.rmsg(mws[0], { t: "abort", n: 1, slot: 0, reason: "select_timeout" }); // (its own report too: still once)
    // the first copy to leave (a non-culprit) is not blamed
    await h.rmsg(mws[3], { t: "leave", why: 2 });
    for (const w of [mws[0], mws[1], mws[2]]) assert.deepEqual(w.last("closed"), { t: "closed", reason: "select_abort", slot: 0, why: "select_timeout", penalty: true });
    await h.advance(1000);
    const pen = h.ingest("/tagteam/ingest/penalty");
    assert.equal(pen.length, 1);
    assert.deepEqual([pen[0].body.accountId, pen[0].body.kind], [accOf(hubOf(0).i), "selector_timeout"]);
    assert.ok(!hubOf(0).last("requeued"), "the culprit does not go back to the queue");
    for (const k of [1, 2, 3]) assert.equal(hubOf(k).last("requeued").reason, "select_abort");
});

// (R5, part randsel) what the game does when the select's 45 s run out: every copy reports every culprit, then every copy leaves
async function timeUp(h, mws, culprits) {
    await h.advance(45_000);
    for (const c of culprits) for (const w of mws) await h.rmsg(w, { t: "abort", n: 1, slot: c, reason: "select_timeout" });
    for (const w of mws) await h.rmsg(w, { t: "leave", frame: 0 });
}

test("R5 select time-up: each of the 4 slots as the culprit: -40 only to it (once), the other 3 back in the queue; whoever leaves first", async () => {
    for (let c = 0; c < 4; c++) {
        const h = mmSetup();
        const { mws, hubOf } = await inSelect(h);
        await timeUp(h, mws, [c]);
        await h.advance(1000);
        const pen = h.ingest("/tagteam/ingest/penalty");
        assert.deepEqual(pen.map((x) => [x.body.accountId, x.body.kind]), [[accOf(hubOf(c).i), "selector_timeout"]], `culprit ${c}`);
        assert.ok(!hubOf(c).last("requeued"), `culprit ${c} not back in the queue`);
        for (let k = 0; k < 4; k++) if (k !== c) assert.equal(hubOf(k).last("requeued").reason, "select_abort", `slot ${k} requeued`);
    }
});

test("R5 select time-up: two culprits of one team: both -40, the other team back in the queue; quick: nobody penalized, the culprit out", async () => {
    const h = mmSetup();
    const { mws, hubOf } = await inSelect(h);
    await timeUp(h, mws, [2, 3]);
    assert.deepEqual(mws[0].last("closed"), { t: "closed", reason: "select_abort", slot: 2, why: "select_timeout", penalty: true, slots: [2, 3] });
    await h.advance(1000);
    assert.deepEqual(h.ingest("/tagteam/ingest/penalty").map((x) => x.body.accountId).sort(), [accOf(hubOf(2).i), accOf(hubOf(3).i)].sort());
    for (const k of [0, 1]) assert.equal(hubOf(k).last("requeued").reason, "select_abort");
    for (const k of [2, 3]) assert.ok(!hubOf(k).last("requeued"));
    // quick
    const q = mmSetup();
    const u = await inSelect(q, "quick");
    await timeUp(q, u.mws, [1]);
    await q.advance(1000);
    assert.equal(q.ingest("/tagteam/ingest/penalty").length, 0);
    assert.ok(!u.hubOf(1).last("requeued"));
    for (const k of [0, 2, 3]) assert.equal(u.hubOf(k).last("requeued").reason, "select_abort");
});

test("R5 select time-up: a false report is no penalty: one copy alone, or two rivals alone, accuse slot 0 (who chose): nothing; then going back is still -40 for the one who goes", async () => {
    const h = mmSetup();
    const { mws, hubOf } = await inSelect(h);
    await h.advance(45_000);
    await h.rmsg(mws[2], { t: "abort", n: 1, slot: 0, reason: "select_timeout" });
    await h.rmsg(mws[3], { t: "abort", n: 1, slot: 0, reason: "select_timeout" });
    assert.equal(mws[0].last("closed"), undefined);
    await h.rmsg(mws[1], { t: "leave", frame: 0 }); // slot 1 (no report of its own) goes back on purpose
    assert.deepEqual(mws[0].last("closed"), { t: "closed", reason: "select_abort", slot: 1, why: "select_back", penalty: true });
    await h.advance(1000);
    assert.deepEqual(h.ingest("/tagteam/ingest/penalty").map((x) => [x.body.accountId, x.body.kind]), [[accOf(hubOf(1).i), "selector_back"]]);
});

test("W1 selector: going back (leave in the selector) = selector_back for the leaver; a copy that reported another slot leaves without blame; quick never penalizes; a 60 s drop counts as going back", async () => {
    const h = mmSetup();
    const { mws, hubOf } = await inSelect(h);
    await h.rmsg(mws[2], { t: "leave", why: 2 });
    for (const w of [mws[0], mws[1], mws[3]]) assert.deepEqual(w.last("closed"), { t: "closed", reason: "select_abort", slot: 2, why: "select_back", penalty: true });
    await h.advance(1000);
    assert.deepEqual(h.ingest("/tagteam/ingest/penalty").map((x) => [x.body.accountId, x.body.kind]), [[accOf(hubOf(2).i), "selector_back"]]);
    // the culprit reports itself (its own timer ran out)
    const g = mmSetup();
    const r = await inSelect(g);
    await g.advance(45_000);
    await g.rmsg(r.mws[3], { t: "abort", n: 1, slot: 3, reason: "select_timeout" });
    await g.rmsg(r.mws[3], { t: "leave", why: 2 });
    assert.equal(r.mws[0].last("closed").slot, 3);
    await g.advance(1000);
    assert.deepEqual(g.ingest("/tagteam/ingest/penalty").map((x) => x.body.kind), ["selector_timeout"]);
    // a copy reported slot 1 and then leaves itself: no blame for anybody
    const k = mmSetup();
    const q = await inSelect(k);
    await k.rmsg(q.mws[0], { t: "abort", n: 1, slot: 1, reason: "select_back" });
    await k.rmsg(q.mws[0], { t: "leave", why: 1 });
    assert.deepEqual(q.mws[2].last("closed"), { t: "closed", reason: "select_abort", slot: 1, why: "select_back", penalty: false });
    await k.advance(1000);
    assert.equal(k.ingest("/tagteam/ingest/penalty").length, 0);
    // quick: the room dissolves, nobody is penalized, the others search again
    const z = mmSetup();
    const u = await inSelect(z, "quick");
    await z.rmsg(u.mws[1], { t: "leave", why: 2 });
    assert.equal(u.mws[0].last("closed").penalty, false);
    await z.advance(1000);
    assert.equal(z.ingest("/tagteam/ingest/penalty").length, 0);
    assert.equal(u.hubOf(0).last("requeued").reason, "select_abort");
    // dropping in the selector for 60 s counts as going back (ranked)
    const d = mmSetup();
    const e = await inSelect(d);
    e.mws[3].closed = { code: 1006 };
    await e.mws[3].room.m.webSocketClose(e.mws[3]);
    await d.advance(61_000);
    assert.deepEqual([e.mws[0].last("closed").slot, e.mws[0].last("closed").why], [3, "select_back"]);
    assert.equal(d.ingest("/tagteam/ingest/penalty")[0].body.kind, "selector_back");
});

test("W1 no-show: a copy that never enters within 45 s closes the room without blame; the ones that came go back, the no-show does not; a stuck selector closes too", async () => {
    const h = mmSetup();
    const ws = await fourSearching(h, "ranked");
    await h.acceptAll(ws);
    const mws = [];
    for (const w of ws.slice(0, 3)) { const m = await h.enter(w); mws.push(m); await h.rmsg(m, { t: "ready", cand: h.cands(m.slot), nat: { symmetric: false } }); }
    await h.advance(46_000);
    for (const m of mws) assert.equal(m.last("closed").reason, "no_show");
    for (const w of ws.slice(0, 3)) assert.equal(w.last("requeued").reason, "no_show");
    assert.ok(!ws[3].last("requeued"));
    assert.equal(h.ingest("/tagteam/ingest/penalty").length, 0);
    // leaving while the links are still being measured (before the selector): no blame either
    const e = mmSetup();
    const es = await fourSearching(e, "ranked");
    await e.acceptAll(es);
    const em = await e.enterAll(es);
    await e.rmsg(em[1], { t: "leave", why: 4 });
    assert.equal(em[0].last("closed").reason, "no_show");
    await e.advance(1000);
    assert.equal(e.ingest("/tagteam/ingest/penalty").length, 0);
    // a stuck selector (no fight 1 in 4 min): closed without blame, the 4 go back
    const g = mmSetup();
    const r = await inSelect(g);
    await g.advance(241_000);
    assert.equal(r.mws[0].last("closed").reason, "select_stall");
    for (const k of [0, 1, 2, 3]) assert.equal(r.hubOf(k).last("requeued").reason, "select_stall");
});

test("W1 backend: profile route missing = ranked refused with a reason, quick goes on; the room never waits for the backend; ranked switched off by config", async () => {
    const h = mmSetup();
    h.be.noMm = true;
    const w = await h.player(0);
    assert.deepEqual(w.last("welcome").ranked, { enabled: false, why: "backend_unavailable" });
    await h.search(w, "ranked");
    assert.equal(w.last("error").code, "ranked_unavailable");
    assert.equal(w.closed, null, "not fatal");
    const ws = [w];
    await h.search(w, "quick");
    for (let i = 1; i < 4; i++) { const x = await h.player(i); ws.push(x); await h.search(x, "quick"); }
    await h.acceptAll(ws);
    h.be.statusDown = 99;
    h.be.down = 99;
    const mws = await h.enterAll(ws);
    assert.ok(mws.every((m) => m.last("start")), "entered with the pass, no verify-session, no wait");
    const g = mmSetup();
    g.be.mmConfig = { rankedEnabled: false };
    const x = await g.player(0);
    assert.equal(x.last("welcome").ranked.why, "ranked_off");
    await g.search(x, "ranked");
    assert.equal(x.last("error").code, "ranked_off");
});

test("W1 abuse: search spam (6 per minute), the same account twice (replaced socket keeps its ticket), already searching, bad messages, a dropped searcher", async () => {
    const h = mmSetup();
    const w = await h.player(0);
    for (let k = 0; k < 6; k++) {
        await h.search(w, "quick");
        assert.equal(w.last("queued").mode, "quick");
        await h.msg(w, { t: "cancel" });
        await h.advance(3100);
    }
    await h.search(w, "quick");
    assert.equal(w.last("error").code, "search_rate");
    await h.advance(60_000);
    await h.search(w, "quick");
    await h.search(w, "quick");
    assert.equal(w.last("error").code, "already_searching");
    // the same account connects again (another PC / a restart): the old socket is closed, the ticket stays
    const w2 = await h.player(0);
    assert.equal(w.closed.code, 4001);
    assert.equal(w2.last("queued").mode, "quick", "the new socket hears its ticket");
    await h.advance(30_000);
    assert.ok(h.hub.s.tickets[h.hub.s.byAcc[accOf(0)]], "a replaced socket is not a drop");
    await h.msg(w2, { t: "search", mode: "chess" });
    assert.equal(w2.last("error").code, "bad_search");
    await h.msg(w2, { t: "accept", key: "nope" });
    assert.equal(w2.last("error").code, "no_such_found");
    const w3 = await h.connect();
    await h.msg(w3, { t: "search", mode: "quick" });
    assert.equal(w3.last("error").code, "hello_first");
    // a dropped searcher keeps the ticket 20 s, then it is gone
    const v = await h.player(5);
    await h.search(v, "quick");
    await h.drop(v);
    await h.advance(21_000);
    assert.equal(h.hub.s.byAcc[accOf(5)], undefined);
});

test("W1 compatibility: a code lobby is unchanged (no pass, no mm block, abort refused); a room refuses a token without pass; the Hub survives hibernation", async () => {
    const { setup } = await import("./fakes.mjs");
    const l = setup();
    const lw = await l.four();
    assert.equal(lw[0].last("start").mm, undefined);
    assert.deepEqual(lw[0].last("start").cfg, { rules: 7, delay: 2 });
    await l.msg(lw[1], { t: "abort", slot: 0, reason: "select_back" });
    assert.equal(lw[1].last("error").code, "not_mm");
    await l.msg(lw[0], { t: "close" });
    assert.equal(lw[2].last("closed").reason, "host_closed");
    const h = mmSetup();
    const ws = await fourSearching(h, "ranked");
    await h.acceptAll(ws);
    const id = ws[0].last("matched").url.split("/").pop();
    const r = h.room(`mm:${id}`);
    const x = (await r.m.fetch(new Request("https://match/join", { headers: { upgrade: "websocket", "x-tt-code": `mm:${id}` } }))).server;
    await r.m.webSocketMessage(x, JSON.stringify({ t: "hello", p: 1, token: "token-mm-0-xxxxxxxx", game: { version: "0.1.0", fp: "ab".repeat(16) } }));
    assert.equal(x.last("error").code, "pass_required");
    // the Hub loses its memory (hibernation): the queue comes back from storage
    const g = mmSetup();
    const a = [];
    for (let i = 0; i < 3; i++) { const w = await g.player(i); a.push(w); await g.search(w, "ranked"); }
    g.rehydrateHub();
    const d = await g.player(3);
    await g.search(d, "ranked");
    assert.ok(a.every((w) => w.last("found")) && d.last("found"));
});

test("W1 judgeMm: both teams' copies; a lone team counts only when the server saw the other team leave and the result says it won; teams must be the server's", () => {
    const r = (winner, teams = [0, 0, 1, 1]) => ({ winnerTeam: winner, durationSec: 1, map: 1, desync: false, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: teams[s], character: 1, leftAtFrame: null })) });
    const rep = (slot, x) => ({ slot, hash: "aa", contentHash: JSON.stringify(x), r: x });
    const T = [0, 0, 1, 1];
    assert.equal(judgeMm([rep(0, r(0)), rep(2, r(0))], T, [false, false, false, false]).status, "ok");
    assert.equal(judgeMm([rep(0, r(0)), rep(1, r(0))], T, [false, false, false, false]).status, "single_team");
    assert.equal(judgeMm([rep(0, r(0)), rep(1, r(0))], T, [false, false, true, true]).singleTeamReport, true);
    assert.equal(judgeMm([rep(0, r(1)), rep(1, r(1))], T, [false, false, true, true]).status, "single_team", "the team that stayed says the absent team won: nobody of the other team checks it");
    assert.equal(judgeMm([rep(0, r(0, [0, 1, 0, 1])), rep(1, r(0, [0, 1, 0, 1])), rep(2, r(0, [0, 1, 0, 1]))], T, [false, false, false, false]).status, "mismatch");
});

test("W1 Worker routes: /v1/hub (gate per IP, Cloudflare location passed rounded), /v1/match/<32 hex>, /v1/hub/stats only with DEV_HUB_STATS", async () => {
    const calls = [];
    const ns = (kind) => ({ idFromName: (n) => n, get: (id) => ({ fetch: async (req) => { const r = typeof req === "string" ? new Request(req) : req; calls.push({ kind, id, path: new URL(r.url).pathname, geo: r.headers.get("x-tt-geo"), code: r.headers.get("x-tt-code") }); return { status: 101 }; } }) });
    const env = { HUB: ns("hub"), MATCH: ns("match") };
    const req = (path, cf) => { const r = new Request(`https://relay.example${path}`, { headers: { upgrade: "websocket", "cf-connecting-ip": "203.0.113.5", "x-tt-geo": "1,1" } }); if (cf) Object.defineProperty(r, "cf", { value: cf }); return r; };
    assert.equal((await worker.fetch(req("/v1/hub", { latitude: "-34.61", longitude: "-58.38" }), env)).status, 101);
    assert.deepEqual(calls[0], { kind: "hub", id: "hub:v1", path: "/connect", geo: "-35,-58", code: null });
    await worker.fetch(req("/v1/hub"), env);
    assert.equal(calls[1].geo, null, "a client cannot send its own location header");
    const id = "ab".repeat(16);
    assert.equal((await worker.fetch(req(`/v1/match/${id.toUpperCase()}`), env)).status, 101);
    assert.deepEqual([calls[2].kind, calls[2].id, calls[2].path], ["match", `mm:${id}`, "/join"]);
    assert.equal((await worker.fetch(req("/v1/match/zz"), env)).status, 400);
    assert.equal((await worker.fetch(new Request("https://relay.example/v1/hub"), env)).status, 426);
    assert.equal((await worker.fetch(new Request("https://relay.example/v1/hub/stats"), env)).status, 404);
    assert.equal((await worker.fetch(new Request("https://relay.example/v1/hub/stats"), { ...env, DEV_HUB_STATS: "1" })).status, 101);
    // W1c: DEV_NO_GATE only with a local http backend
    const { GATE_LIMITS } = await import("../src/worker.js");
    let hits = 0;
    const gateNs = { idFromName: (n) => n, get: () => ({ fetch: async () => { hits++; return new Response("{}", { status: 429 }); } }) };
    const g1 = await worker.fetch(req("/v1/hub"), { ...env, GATE: gateNs, DEV_NO_GATE: "1", TAGTEAM_BACKEND_URL: "https://backend.example" });
    assert.equal(g1.status, 429, "ignored with an https backend");
    const g2 = await worker.fetch(req("/v1/hub"), { ...env, GATE: gateNs, DEV_NO_GATE: "1", TAGTEAM_BACKEND_URL: "http://127.0.0.1:3251" });
    assert.equal(g2.status, 101);
    assert.equal(hits, 1);
    assert.ok(GATE_LIMITS.hub.n === 30);
});
