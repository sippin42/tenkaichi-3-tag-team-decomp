#!/usr/bin/env node
// Part W1c: end-to-end run of the matchmaker against the REAL backend (bto-back B8) compiled LOCALLY, with a disposable
// Mongo and synthetic values only. Never against production (it refuses an https backend).
//
//   needs: the backend on http://127.0.0.1:<port> (TAGTEAM_INGEST_KEY / JWT_SECRET / admin = the synthetic values given
//          here), its Mongo in a local Docker container (sessions and points are seeded with `docker exec ... mongosh`),
//          and the Worker: npx wrangler dev --local --port 8787 --var TAGTEAM_BACKEND_URL:http://127.0.0.1:<port>
//          --var TAGTEAM_INGEST_KEY:<key> --var DEV_NO_GATE:1 --var DEV_HUB_STATS:1
//   node client/e2e_real.mjs --url ws://127.0.0.1:8787 --api http://127.0.0.1:3251 --key <ingest key>
//        --jwt-secret <JWT_SECRET of that backend> --admin <user>:<pass> --mongo-container <name> --db <tagteam db>
//        [--only s1,s2,...] [--tag <prefix for the nicks, default random>]
// Accounts: created through the backend's admin API (POST /tagteam/admin/accounts); 4 of them get their game token
// through the real device flow (device/start -> device/approve with a seeded web session -> device/poll); the others
// get a game session seeded in tt_sessions and an access token signed like TtAuthService.signAccess. Points and ranked
// games of the season are seeded in tt_stats. Prints one line per check and a table at the end; exit 0 = all passed.

import { createHmac } from "node:crypto";
import { execFileSync } from "node:child_process";

const args = process.argv.slice(2);
const opt = (k, d) => { const i = args.indexOf(k); return i >= 0 ? args[i + 1] : d; };
const WS = opt("--url", "ws://127.0.0.1:8787").replace(/\/+$/, "");
const HTTP = WS.replace(/^ws/, "http");
const API = opt("--api", "http://127.0.0.1:3251").replace(/\/+$/, "");
const KEY = opt("--key");
const SECRET = opt("--jwt-secret");
const [ADMIN_U, ADMIN_P] = String(opt("--admin", ":")).split(":");
const MONGO = opt("--mongo-container");
const DB = opt("--db", "tagteam");
const ONLY = opt("--only") ? new Set(opt("--only").split(",")) : null;
const TAG = opt("--tag", "w" + Math.random().toString(36).slice(2, 6));
// (W1d) both origins must be local before the first request: backend http://127.0.0.1:<port>, Worker ws://127.0.0.1:<port>
if (!/^http:\/\/127\.0\.0\.1:\d+$/.test(API) || !/^ws:\/\/127\.0\.0\.1:\d+$/.test(WS) || !KEY || !SECRET || !MONGO) {
    console.log("usage: see the header (local only: --api http://127.0.0.1:<port>, --url ws://127.0.0.1:<port>)");
    process.exit(2);
}
const game = { version: "0.1.0", fp: "ab".repeat(16) };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const rows = [];
let failed = 0;
function check(sc, what, ok, detail = "") {
    rows.push({ sc, what, ok, detail });
    if (!ok) failed++;
    console.log(`${ok ? "  ok  " : "  FAIL"} [${sc}] ${what}${detail ? "  (" + detail + ")" : ""}`);
}

// ---------- backend ----------
async function http(method, path, body, headers = {}) {
    for (let i = 0; i < 12; i++) { // the backend's general throttle (admin and player routes): wait and retry
        const r = await http1(method, path, body, headers);
        if (r.s !== 429 || path.startsWith("/tagteam/ingest")) return r;
        await sleep(6000);
    }
    return http1(method, path, body, headers);
}
async function http1(method, path, body, headers = {}, retry = 2) {
    let r;
    try {
        r = await fetch(API + path, { method, headers: { "content-type": "application/json", ...headers }, body: body === undefined ? undefined : JSON.stringify(body) });
    } catch (e) {
        // (W1d) a kept-alive socket the backend closed while the script waited on docker exec: "fetch failed"; new socket
        if (retry > 0) { await sleep(300); return http1(method, path, body, headers, retry - 1); }
        throw e;
    }
    let j = await r.text();
    try { j = JSON.parse(j); } catch { /* text */ }
    return { s: r.status, j };
}
const ingest = (path, body) => http("POST", "/tagteam/ingest" + path, body, { "x-tagteam-key": KEY });
let adminTok = null;
const admin = (method, path, body) => http(method, "/tagteam/admin" + path, body, { authorization: `Bearer ${adminTok}` });
const me = (acc, method, path, body) => http(method, "/tagteam/me" + path, body, { authorization: `Bearer ${acc.token}` });
const b64 = (o) => Buffer.from(JSON.stringify(o)).toString("base64url");
function sign(p) {
    const h = b64({ alg: "HS256", typ: "JWT" }), b = b64(p);
    return `${h}.${b}.${createHmac("sha256", SECRET).update(`${h}.${b}`).digest("base64url")}`;
}
function mongo(js) {
    return execFileSync("docker", ["exec", MONGO, "mongosh", "--quiet", DB, "--eval", js], { encoding: "utf8" }).trim();
}
async function profiles(list) {
    const out = new Map();
    for (let i = 0; i < list.length; i += 8) {
        const r = await ingest("/mm/profile", { accounts: list.slice(i, i + 8).map((a) => a.id) });
        for (const p of r.j.accounts ?? []) if (p.accountId) out.set(p.accountId, p);
    }
    return out;
}
const ledger = async (matchId) => (await admin("GET", `/matches/${matchId}`)).j?.ledger ?? null;
// (W1d) everything a fight could touch for these accounts: ranked / total counters, season, wins, points, Zeni, recent list
function statSnap(ids) {
    return JSON.parse(mongo(`const out = {}; for (const id of ${JSON.stringify(ids)}) {
        const s = db.tt_stats.findOne({accountId: ObjectId(id)}) || {}; const w = db.tt_wallets.findOne({accountId: ObjectId(id)}) || {};
        const r = db.tt_match_recent.findOne({accountId: ObjectId(id)}) || {};
        out[id] = {totalPlayed: s.totalPlayed ?? 0, rankedPlayed: s.rankedPlayed ?? 0, seasonRankedPlayed: s.seasonRankedPlayed ?? 0, rankedWins: s.rankedWins ?? 0,
            rankedLosses: s.rankedLosses ?? 0, points: s.points ?? null, zeni: w.balance ?? 0, recent: (r.matches || []).length,
            lastRecent: (r.matches || []).length ? r.matches[r.matches.length - 1].matchId : null}; } print(JSON.stringify(out))`));
}

// ---------- accounts ----------
const A = {};
async function setup() {
    const L = await http("POST", "/auth/login", { username: ADMIN_U, password: ADMIN_P });
    adminTok = L.j?.accessToken;
    if (!adminTok) throw new Error("admin login failed: " + L.s);
    const specs = [];
    for (let i = 0; i < 32; i++) specs.push({ k: `n${i}`, dev: false });
    for (let i = 0; i < 4; i++) specs.push({ k: `d${i}`, dev: true });
    specs.push({ k: "x0", dev: false });
    for (const sp of specs) {
        const r = await admin("POST", "/accounts", { nick: `${TAG}${sp.k}`, email: `${TAG}${sp.k}@example.invalid`, devAccount: sp.dev });
        if (r.s !== 201) throw new Error(`create ${sp.k}: ${r.s} ${JSON.stringify(r.j)}`);
        A[sp.k] = { k: sp.k, id: r.j.id, nick: r.j.nick, dev: sp.dev };
    }
    // sessions: web for the 4 that go through the device flow, game for the others (seeded, like TtAuthService.openSession)
    const list = Object.values(A);
    const ids = JSON.parse(mongo(`const out = {}; for (const [k, a, c] of ${JSON.stringify(list.map((a) => [a.k, a.id, ["n0", "n1", "n2", "n3"].includes(a.k) ? "web" : "game"]))}) {
        const r = db.tt_sessions.insertOne({accountId: ObjectId(a), client: c, currentHash: "w1c-synthetic-" + k, prevHash: null, usedHashes: [], rotatedAt: null,
            refreshExpiresAt: new Date(Date.now() + 86400000), expiresAt: new Date(Date.now() + 86400000), lastUsedAt: new Date(), ip: null, revokedAt: null});
        out[k] = r.insertedId.toString(); } print(JSON.stringify(out))`));
    const now = Math.floor(Date.now() / 1000);
    for (const a of list) a.token = sign({ sub: a.id, typ: "tt_access", sid: ids[a.k], tv: 0, aud: "tagteam", iat: now, exp: now + 3 * 3600 });
    // the real device flow for n0..n3: their game tokens are issued by the backend
    let viaDevice = 0;
    for (const k of ["n0", "n1", "n2", "n3"]) {
        const st = await http("POST", "/tagteam/auth/device/start", {});
        const ap = await http("POST", "/tagteam/auth/device/approve", { userCode: st.j.userCode }, { authorization: `Bearer ${A[k].token}` });
        const pl = await http("POST", "/tagteam/auth/device/poll", { deviceCode: st.j.deviceCode });
        if (ap.s === 200 && pl.j?.status === "approved") { A[k].token = pl.j.accessToken; A[k].refresh = pl.j.refreshToken; viaDevice++; }
    }
    check("setup", "4 game tokens issued by the backend's device flow", viaDevice === 4, `${viaDevice}/4`);
    check("setup", `${list.length} accounts created through POST /tagteam/admin/accounts (32 normal, 4 dev, 1 to ban)`, true);
    return list;
}
async function refreshDeviceTokens() { // device-flow tokens live 10 min
    for (const k of ["n0", "n1", "n2", "n3"]) {
        if (!A[k].refresh) continue;
        const r = await http("POST", "/tagteam/auth/refresh", { refreshToken: A[k].refresh });
        if (r.j?.accessToken) { A[k].token = r.j.accessToken; A[k].refresh = r.j.refreshToken ?? A[k].refresh; }
    }
}
function seedPoints(map) { // {k: [points, seasonRankedPlayed]}
    mongo(`for (const [id, p, n] of ${JSON.stringify(Object.entries(map).map(([k, [p, n]]) => [A[k].id, p, n ?? 0]))})
        db.tt_stats.updateOne({accountId: ObjectId(id)}, {$set: {points: p, seasonRankedPlayed: n, rankedPlayed: n}})`);
}

// ---------- the game's copies ----------
function sock(url, label) {
    return new Promise((resolve, reject) => {
        const ws = new WebSocket(url);
        const s = { ws, got: [], sent: 0, waiters: [], label };
        s.send = (o) => { s.sent++; ws.send(JSON.stringify(o)); };
        s.wait = (t, ms = 30000) => new Promise((res, rej) => {
            const types = Array.isArray(t) ? t : [t];
            const f = s.got.find((m) => types.includes(m.t) && !m._used);
            if (f) { f._used = true; return res(f); }
            const timer = setTimeout(() => rej(new Error(`${label}: no ${types} in ${ms} ms; got ${s.got.map((m) => m.t + (m.code ? ":" + m.code : "")).join(",")}`)), ms);
            s.waiters.push({ types, res: (m) => { clearTimeout(timer); res(m); } });
        });
        s.last = (t) => [...s.got].reverse().find((m) => m.t === t);
        s.drain = () => { for (const m of s.got) m._used = true; };
        ws.addEventListener("message", (ev) => {
            if (ev.data === "pong") return;
            const m = JSON.parse(ev.data);
            s.got.push(m);
            const w = s.waiters.findIndex((x) => x.types.includes(m.t));
            if (w >= 0) { m._used = true; s.waiters.splice(w, 1)[0].res(m); }
        });
        ws.addEventListener("open", () => resolve(s));
        ws.addEventListener("error", () => reject(new Error(`${label}: WebSocket error`)));
    });
}
const stats = { hubSent: 0, roomSent: 0, copies: 0, rooms: 0 };
const open = [];
async function hubOf(acc) {
    const h = await sock(`${WS}/v1/hub`, `${acc.k} hub`);
    h.acc = acc;
    open.push(h);
    h.send({ t: "hello", p: 1, token: acc.token, caps: ["mm"], game });
    h.welcome = await h.wait(["welcome", "error"], 120000);
    return h;
}
// end of a scenario: each copy leaves the queue and its group first (otherwise its ticket stays the 20 s of grace of a
// dropped player and the next scenario's copies would be matched with it)
async function closeAll() {
    const hs = open.splice(0);
    for (const h of hs) { try { if (h.ws.readyState === 1) { h.send({ t: "cancel" }); h.send({ t: "party", op: "leave" }); } } catch { /* */ } }
    await sleep(400);
    for (const h of hs) { stats.hubSent += h.sent; try { h.ws.close(); } catch { /* */ } }
    await sleep(300);
}
const cands = (k) => [{ k: "host", a: `192.168.1.${20 + k}:7000` }, { k: "srflx", a: `198.51.100.${10 + k}:${40000 + k}` }];
// the 4 copies of one "found": accept, enter with the pass, ready, start, links (p50 by pair), routes
async function enterRoom(hs, { p50 = () => 30, accept = true } = {}) {
    if (accept) for (const h of hs) { const f = h.last("found"); h.send({ t: "accept", key: f.key }); }
    const ms = await Promise.all(hs.map((h) => h.wait("matched", 30000)));
    const room = [];
    for (let i = 0; i < 4; i++) {
        const r = await sock(`${WS}${ms[i].url}`, `${hs[i].acc.k} room`);
        r.hub = hs[i];
        r.slot = ms[i].slot;
        r.acc = hs[i].acc;
        r.send({ t: "hello", p: 1, pass: ms[i].pass, caps: ["mm"], game });
        r.welcome = await r.wait("welcome", 30000);
        room.push(r);
    }
    room.sort((a, b) => a.slot - b.slot);
    for (const r of room) r.send({ t: "ready", cand: cands(r.slot), nat: { symmetric: false } });
    for (const r of room) r.start = await r.wait("start", 30000);
    for (const r of room) r.send({ t: "links", links: [0, 1, 2, 3].filter((k) => k !== r.slot).map((k) => ({ peer: k, direct: { ok: true, p50: p50(r.slot, k), loss: 0 }, turn: { ok: true, p50: 500, loss: 0 } })) });
    await sleep(600);
    room.ref = room[0].welcome.sessionId;
    room.closed = room[0].got.find((m) => m.t === "closed") ?? null;
    stats.rooms++;
    return room;
}
async function fight(room, n, { winner = 0, left = {} } = {}) {
    const mark = room[0].got.length;
    room[0].send({ t: "fight", n, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: room[0].start.mm.teams[s], character: 5 + s })) });
    await room[1].wait("fight", 1500).catch(() => null);
    const err = room[0].got.slice(mark).find((m) => m.t === "error");
    if (err) return { error: err.code };
    await sleep(300); // the live "started" goes out
    for (const [slot, l] of Object.entries(left)) room[slot].send({ t: "leave", frame: l.frame, why: l.why });
    await sleep(200);
    for (const r of room) {
        if (left[r.slot]) continue;
        r.send({ t: "result", n, hash: "9f".repeat(16), r: { winnerTeam: winner, durationSec: 300, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: room[0].start.mm.teams[s], character: 5 + s, leftAtFrame: left[s]?.frame ?? null })) } });
    }
    const alive = room.find((r) => !left[r.slot]);
    const done = await alive.wait("fightDone", 70000);
    return { status: done.status, matchId: `${room.ref}-${n}` };
}
function leaveRoom(room) {
    for (const r of room) { try { if (r.ws.readyState === 1) r.send({ t: "leave", why: 1 }); } catch { /* */ } stats.roomSent += r.sent; try { r.ws.close(); } catch { /* */ } }
}
async function searchAll(hs, mode, prefs = {}) {
    for (const h of hs) { h.send({ t: "search", mode, prefs }); await h.wait(["queued", "error"], 30000); }
}
const accOfSlot = (room, slot) => room.find((r) => r.slot === slot).acc;
const waitIngest = async (matchId, ms = 15000) => { for (let t = 0; t < ms; t += 500) { const l = await ledger(matchId); if (l) return l; await sleep(500); } return null; };

// ---------- scenarios ----------
const SC = {};

SC.s1 = async () => { // ranked 4: balance, 3 fights with points each, the Worker's cap, the backend's fight_limit, histories
    seedPoints({ n0: [1000], n1: [1300], n2: [1500], n3: [1900] });
    const hs = await Promise.all(["n0", "n1", "n2", "n3"].map((k) => hubOf(A[k])));
    check("s1", "hello with device-flow tokens: welcome with the backend's points", hs.every((h) => h.welcome.t === "welcome") && hs[3].welcome.me.points === 1900, `points ${hs.map((h) => h.welcome.me?.points)}`);
    await searchAll(hs, "ranked");
    await hs[0].wait("found", 20000);
    const teams = hs[0].last("found").teams.map((t) => t.map((x) => x.nick).sort().join("+")).sort();
    check("s1", "4 solos: best + worst vs the two middle", teams.join(" vs ") === [[A.n0.nick, A.n3.nick].sort().join("+"), [A.n1.nick, A.n2.nick].sort().join("+")].sort().join(" vs "), teams.join(" vs "));
    const before = await profiles([A.n0, A.n1, A.n2, A.n3]);
    const room = await enterRoom(hs);
    check("s1", "start.mm carries the server's teams and rules", room.every((r) => r.start.mm?.mode === "ranked" && r.start.cfg?.newMechanics === true));
    check("s1", "W1d: ranked: maxFights 3 in matched and in start.mm", hs.every((h) => h.last("matched")?.maxFights === 3) && room.every((r) => r.start.mm?.maxFights === 3),
        `${hs.map((h) => h.last("matched")?.maxFights)} / ${room.map((r) => r.start.mm?.maxFights)}`);
    const deltas = [];
    for (let n = 1; n <= 3; n++) {
        const f = await fight(room, n, { winner: n === 2 ? 1 : 0 });
        const l = await waitIngest(f.matchId);
        deltas.push(l?.players?.map((p) => p.pointsDelta));
        check("s1", `fight ${n}: ok, ranked, points applied (fight ${n} of the match)`, f.status === "ok" && l?.mode === "ranked" && l?.pointsApplied === true, `deltas ${JSON.stringify(l?.players?.map((p) => p.pointsDelta))} skipped ${l?.skippedReason}`);
    }
    const mid = (await profiles([A.n0])).get(A.n0.id);
    check("s1", "rankedPlayedSeason +3 after the 3 fights (each fight counts)", mid.rankedPlayedSeason - before.get(A.n0.id).rankedPlayedSeason === 3, `${before.get(A.n0.id).rankedPlayedSeason} -> ${mid.rankedPlayedSeason}`);
    const f4 = await fight(room, 4);
    check("s1", "4th fight refused by the Worker (fight_limit)", f4.error === "fight_limit");
    // the backend's own cap: a 4th fight of the same session sent straight to the ingest
    const l1 = await ledger(`${room.ref}-1`);
    const extra = await ingest("/match", { matchId: `${room.ref}-x4`, mode: "ranked", endedAt: new Date().toISOString(), durationSec: 60, map: 3, gameVersion: "0.1.0",
        players: l1.players.map((p) => ({ accountId: p.accountId, slot: p.slot, team: p.team, character: p.character, leftAtFrame: null })), winnerTeam: 0, sessionId: room.ref, fightIndex: 3 });
    check("s1", "backend: the same (sessionId, fightIndex) with another matchId = 409 fight_already_reported", extra.s === 409, `${extra.s} ${extra.j?.code ?? ""}`);
    const ids4 = l1.players.map((p) => p.accountId);
    const snapBefore = statSnap(ids4);
    const extra2 = await ingest("/match", { matchId: `${room.ref}-x5`, mode: "ranked", endedAt: new Date().toISOString(), durationSec: 60, map: 3, gameVersion: "0.1.0",
        players: l1.players.map((p) => ({ accountId: p.accountId, slot: p.slot, team: p.team, character: p.character, leftAtFrame: null })), winnerTeam: 0, sessionId: room.ref, fightIndex: 4 });
    check("s1", "backend: a 4th fight of the session = no points, skippedReason fight_limit", extra2.s === 200 && extra2.j?.pointsApplied === false && extra2.j?.skippedReason === "fight_limit", `${extra2.s} ${extra2.j?.skippedReason}`);
    // (W1d) the 4th ranked fight does not exist: nothing a fight touches changed for the 4 (counters, season, wins, points, Zeni, recent list)
    const snapAfter = statSnap(ids4);
    const changed = ids4.filter((id) => JSON.stringify(snapBefore[id]) !== JSON.stringify(snapAfter[id]));
    check("s1", "W1d backend: the 4th ranked fight touches NO stat (ranked, season, totals, wins, points, Zeni, recent matches)", changed.length === 0,
        changed.length ? `changed ${JSON.stringify(changed.map((id) => [snapBefore[id], snapAfter[id]]))}` : `season ${snapAfter[ids4[0]].seasonRankedPlayed}, ranked ${snapAfter[ids4[0]].rankedPlayed}, wins ${snapAfter[ids4[0]].rankedWins}`);
    const trace = await ledger(`${room.ref}-x5`);
    check("s1", "W1d backend: only a ledger trace is left (no deltas), it cannot be voided (409 over_fight_limit)",
        trace?.skippedReason === "fight_limit" && trace.players.every((p) => p.pointsDelta === 0 && p.zeniDelta === 0) && (await admin("POST", `/matches/${room.ref}-x5/void`, { reason: "w1d" })).s === 409);
    leaveRoom(room);
    await sleep(1500);
    const after = await profiles([A.n0, A.n1, A.n2, A.n3]);
    const p0 = after.get(A.n0.id);
    check("s1", "histories written by the backend (recentOpponents with the room's sessionId, recentMates of the solo team)",
        p0?.recentOpponents?.[0]?.sessionId === room.ref && p0?.recentMates?.[0]?.sessionId === room.ref, `opp ${JSON.stringify(p0?.recentOpponents?.[0]?.team)} mate ${p0?.recentMates?.[0]?.partner === A.n3.id}`);
    check("s1", "backend: the fight_limit fight does not count as a ranked game of the season", after.get(A.n0.id).rankedPlayedSeason === mid.rankedPlayedSeason, `${mid.rankedPlayedSeason} -> ${after.get(A.n0.id).rankedPlayedSeason} (expected no change)`);
    // the same 4 again: the exact rivals and the solo partners are not repeated
    for (const h of hs) h.drain();
    await searchAll(hs, "ranked");
    const f2 = await hs[0].wait("found", 20000).catch(() => null);
    const t2 = f2 ? f2.teams.map((t) => t.map((x) => x.nick).sort().join("+")).sort() : [];
    check("s1", "the same 4 again: another split (history of rivals and partners from the backend)", f2 && !t2.some((t) => teams.includes(t)), t2.join(" vs "));
    hs[0].send({ t: "decline", key: f2?.key }); // leave the queue (closeAll cancels the others)
    await closeAll();
    return { deltas };
};

SC.s2 = async () => { // ranked 8: two rooms at once; then the same 8 again (repeat of the same four -> collusion marks)
    const ks = ["n4", "n5", "n6", "n7", "n12", "n13", "n14", "n15"];
    seedPoints(Object.fromEntries(ks.map((k, i) => [k, [1000 + 50 * i]])));
    const hs = await Promise.all(ks.map((k) => hubOf(A[k])));
    await searchAll(hs, "ranked", { rank: "any" });
    await Promise.all(hs.map((h) => h.wait("found", 20000)));
    const keys = new Set(hs.map((h) => h.last("found").key));
    check("s2", "8 copies: 2 found at once", keys.size === 2);
    const groups = [...keys].map((key) => hs.filter((h) => h.last("found").key === key));
    const rooms = await Promise.all(groups.map((g) => enterRoom(g)));
    const fs = await Promise.all(rooms.map((r) => fight(r, 1)));
    check("s2", "2 rooms played fight 1 ok", fs.every((f) => f.status === "ok"));
    for (const r of rooms) leaveRoom(r);
    const ls = await Promise.all(fs.map((f) => waitIngest(f.matchId)));
    check("s2", "both ingested as ranked with sessionId / fightIndex 1", ls.every((l) => l?.mode === "ranked" && l?.pointsApplied));
    await closeAll();
    return {};
};

SC.s3 = async () => { // quick 8: order of arrival, casual / quick, no points
    const ks = ["n16", "n17", "n18", "n19", "n20", "n21", "n22", "n23"];
    const hs = [];
    for (const k of ks) { const h = await hubOf(A[k]); hs.push(h); h.send({ t: "search", mode: "quick", prefs: { nm: "any" } }); await h.wait("queued"); }
    await Promise.all(hs.map((h) => h.wait("found", 20000)));
    const keys = [...new Set(hs.map((h) => h.last("found").key))];
    check("s3", "quick 8: 2 found, the first 4 arrivals together", keys.length === 2 && hs.slice(0, 4).every((h) => h.last("found").key === hs[0].last("found").key));
    const rooms = await Promise.all(keys.map((key) => enterRoom(hs.filter((h) => h.last("found").key === key))));
    const has = (o) => Boolean(o) && Object.prototype.hasOwnProperty.call(o, "maxFights");
    check("s3", "W1d quick: the maxFights key is ABSENT in matched and in start.mm (no cap)", hs.every((h) => h.last("matched") && !has(h.last("matched"))) &&
        rooms.flat().every((r) => r.start.mm?.mode === "quick" && !has(r.start.mm) && !has(r.welcome.mm)));
    const fs = await Promise.all(rooms.map((r) => fight(r, 1)));
    // (W1d) quick has unlimited rematches: room 0 plays 4 more (5 in all, more than the ranked cap of 3)
    const more = [];
    for (let n = 2; n <= 5; n++) more.push(await fight(rooms[0], n, { winner: n % 2 }));
    check("s3", "W1d quick: 5 fights in the same room, all accepted (no fight_limit)", more.every((f) => f.status === "ok"), more.map((f) => f.error ?? f.status).join(","));
    for (const r of rooms) leaveRoom(r);
    const ls = await Promise.all(fs.map((f) => waitIngest(f.matchId)));
    check("s3", "ingested casual / quick, no points", ls.every((l) => l?.mode === "casual" && l?.casualKind === "quick" && l?.pointsApplied === false), ls.map((l) => l?.skippedReason).join(","));
    const lm = await Promise.all(more.map((f) => waitIngest(f.matchId)));
    check("s3", "W1d backend: quick fights 2..5 of the same room ingested (casual / quick, no cap)", lm.every((l) => l?.mode === "casual" && l?.casualKind === "quick"), lm.map((l) => l?.skippedReason ?? "missing").join(","));
    await closeAll();
    return {};
};

SC.s4 = async () => { // group by code (quick) and by INVITATION by nick (ranked) with the real invite-check; blocks, banned
    // block: n29 blocks n28; friendship n28 - n30 (request + accept)
    const bl = await me(A.n29, "POST", "/blocks", { nick: A.n28.nick });
    const fr = await me(A.n28, "POST", "/friends/request", { nick: A.n30.nick });
    const inc = await me(A.n30, "GET", "/friends");
    const acc = inc.j?.incoming?.[0] ? await me(A.n30, "POST", `/friends/${inc.j.incoming[0].id}/accept`) : { s: 0 };
    check("s4", "block and friendship made through the player routes", bl.s < 300 && fr.s < 300 && acc.s < 300, `${bl.s} ${fr.s} ${acc.s}`);
    const ban = await admin("POST", "/bans", { accountId: A.x0.id, reason: "w1c synthetic" });
    check("s4", "x0 banned by the admin", ban.s < 300, `${ban.s}`);
    // by code, quick
    const [a, b, c, d] = await Promise.all(["n24", "n25", "n26", "n27"].map((k) => hubOf(A[k])));
    a.send({ t: "party", op: "create" });
    const code = (await a.wait("party")).code;
    b.send({ t: "party", op: "join", code });
    await b.wait("party");
    a.send({ t: "search", mode: "quick" });
    c.send({ t: "search", mode: "quick" });
    d.send({ t: "search", mode: "quick" });
    await Promise.all([a, b, c, d].map((h) => h.wait("found", 20000)));
    const tq = a.last("found").teams.map((t) => t.map((x) => x.nick).sort().join("+"));
    check("s4", "group by code + 2 solos (quick): the group is one team", tq.includes([A.n24.nick, A.n25.nick].sort().join("+")), tq.join(" vs "));
    const rq = await enterRoom([a, b, c, d]);
    const fq = await fight(rq, 1);
    leaveRoom(rq);
    check("s4", "the code group played", fq.status === "ok");
    a.send({ t: "party", op: "leave" });
    await closeAll();
    // by invitation, ranked: n8 invites n9 (by nick, typed in lower case), n10 + n11 solos
    seedPoints({ n8: [2000], n9: [6000], n10: [3000], n11: [5000] });
    const [i8, i9, i10, i11, i28, i29, i31] = await Promise.all(["n8", "n9", "n10", "n11", "n28", "n29", "n31"].map((k) => hubOf(A[k])));
    i8.send({ t: "invite", nick: A.n9.nick.toLowerCase() });
    await i8.wait("inviteSent");
    const inv = await i9.wait("invited", 10000).catch(() => null);
    check("s4", "invitation delivered through the real invite-check (exact nick, any case), with the inviter's nick and letter", inv && inv.from.nick === A.n8.nick && inv.from.letter === "D", JSON.stringify(inv?.from));
    i9.send({ t: "inviteReply", id: inv.id, accept: true });
    const ir = await i8.wait("inviteResult");
    const pa = await i8.wait("party");
    check("s4", "accepted: group of 2, the inviter leads", ir.result === "accepted" && pa.members.length === 2 && pa.leader === true);
    i8.send({ t: "search", mode: "ranked", prefs: { rank: "any" } });
    i10.send({ t: "search", mode: "ranked", prefs: { rank: "any" } });
    i11.send({ t: "search", mode: "ranked", prefs: { rank: "any" } });
    await Promise.all([i8, i9, i10, i11].map((h) => h.wait("found", 20000)));
    const rr = await enterRoom([i8, i9, i10, i11]);
    const fr2 = await fight(rr, 1);
    leaveRoom(rr);
    const l = await waitIngest(fr2.matchId);
    check("s4", "the invitation group played ranked (D with B: gap 2 allowed); teamOrigin group / solo reached the backend", fr2.status === "ok" && l?.pointsApplied, `skipped ${l?.skippedReason}`);
    const pp = await profiles([A.n8, A.n10]);
    check("s4", "backend: partner history only for the solo team (teamOrigin)", (pp.get(A.n8.id)?.recentMates ?? []).length === 0 && (pp.get(A.n10.id)?.recentMates ?? [])[0]?.partner === A.n11.id);
    // blocked: n29 blocked n28 -> n28's invitation to n29 never arrives; banned x0 and an unknown nick look the same
    i28.send({ t: "invite", nick: A.n29.nick });
    i28.send({ t: "invite", nick: A.x0.nick });
    i28.send({ t: "invite", nick: `${TAG}nobody` });
    await sleep(1500);
    check("s4", "blocked: nothing delivered", !i29.last("invited"));
    const sent = i28.got.filter((m) => m.t === "inviteSent");
    check("s4", "blocked / banned / unknown: the same inviteSent for the 3", sent.length === 3 && sent.every((m) => Object.keys(m).sort().join() === "_used,expiresInS,id,nick,t" || Object.keys(m).sort().join() === "expiresInS,id,nick,t"));
    const res3 = [];
    for (let k = 0; k < 3; k++) res3.push((await i28.wait("inviteResult", 70000)).result);
    check("s4", "... and the same no_answer after 60 s", res3.every((x) => x === "no_answer"), res3.join(","));
    // a friend (n30) is reachable; a non-friend (n31) too: friends are not required
    i28.send({ t: "invite", nick: A.n31.nick });
    const got31 = await i31.wait("invited", 10000).catch(() => null);
    check("s4", "a non-friend connected account gets the invitation (friends not required)", Boolean(got31));
    i31.send({ t: "inviteReply", id: got31?.id, accept: false });
    check("s4", "declined: the inviter is told", (await i28.wait("inviteResult")).result === "declined");
    await closeAll();
    // a banned account cannot even say hello
    const hx = await hubOf(A.x0);
    check("s4", "banned account refused at hello (its sessions are revoked: bad_session)", hx.welcome.t === "error" && ["bad_session", "banned"].includes(hx.welcome.code), hx.welcome.code);
    await closeAll();
    return {};
};

SC.s5 = async () => { // accept misses: 3 in 15 min in ranked = backend cooldown 5 min, seen by the Hub; quick has none
    const ks = ["n16", "n17", "n18", "n19"]; // played quick in s3: no ranked history among them
    seedPoints(Object.fromEntries(ks.map((k) => [k, [2000]])));
    const hs = await Promise.all(ks.map((k) => hubOf(A[k])));
    const victim = hs[3];
    await searchAll(hs, "ranked");
    for (let round = 1; round <= 3; round++) {
        const f = await victim.wait("found", 20000);
        victim.send({ t: "decline", key: f.key });
        const d = await victim.wait("dropped");
        await sleep(800);
        if (round < 3) { victim.send({ t: "search", mode: "ranked" }); await victim.wait(["queued", "error"]); }
        check("s5", `miss ${round}: dropped not_accepted, the 3 others back in the queue`, d.reason === "not_accepted");
    }
    const pen = await admin("GET", `/penalties?accountId=${A.n19.id}&kind=accept_miss`);
    const items = pen.j?.items ?? [];
    check("s5", "backend: 3 accept_miss penalties, 0 points, the last one with cooldownUntil", items.length === 3 && items.every((x) => x.delta === 0) && Boolean(items[0]?.cooldownUntil), `${items.length} ${items[0]?.cooldownUntil}`);
    victim.send({ t: "search", mode: "ranked" });
    const e = await victim.wait(["error", "queued"]);
    check("s5", "the 4th ranked search at once: error cooldown (~300 s)", e.t === "error" && e.code === "cooldown" && e.untilS > 250 && e.untilS <= 300, `${e.code} ${e.untilS}`);
    const pr = (await profiles([A.n19])).get(A.n19.id);
    check("s5", "mm/profile shows the cooldown", Boolean(pr?.cooldownUntil));
    victim.send({ t: "search", mode: "quick" });
    const q = await victim.wait(["queued", "error"]);
    check("s5", "quick match still allowed during the ranked cooldown", q.t === "queued");
    // quick: no misses
    for (const h of hs.slice(0, 3)) { h.send({ t: "cancel" }); }
    await sleep(3200);
    for (const h of hs.slice(0, 3)) { h.drain(); h.send({ t: "search", mode: "quick" }); }
    const fq = await victim.wait("found", 20000);
    victim.send({ t: "decline", key: fq.key });
    await sleep(1500);
    const pen2 = await admin("GET", `/penalties?accountId=${A.n19.id}&kind=accept_miss`);
    check("s5", "a declined quick match is not a miss", (pen2.j?.items ?? []).length === 3);
    await closeAll();
    return {};
};

SC.s6 = async () => { // selector penalties (ranked, -40), quick without; latency close without blame
    const ks = ["n20", "n21", "n22", "n23"];
    seedPoints(Object.fromEntries(ks.map((k) => [k, [3000]])));
    let hs = await Promise.all(ks.map((k) => hubOf(A[k])));
    await searchAll(hs, "ranked");
    await Promise.all(hs.map((h) => h.wait("found", 20000)));
    let room = await enterRoom(hs);
    const culprit = accOfSlot(room, 1);
    const before = (await profiles([culprit])).get(culprit.id).points;
    room[1].send({ t: "abort", n: 1, slot: 1, reason: "select_timeout" });
    const cl = await room[0].wait("closed", 10000);
    check("s6", "abort from the culprit itself: closed select_abort, penalty", cl.reason === "select_abort" && cl.penalty === true && cl.slot === 1);
    await sleep(2000);
    const after = (await profiles([culprit])).get(culprit.id).points;
    check("s6", "backend: selector_timeout = -40", before - after === 40, `${before} -> ${after}`);
    const others = hs.filter((h) => h.acc !== culprit);
    const rq = await Promise.all(others.map((h) => h.wait("requeued", 10000).catch(() => null)));
    check("s6", "the other 3 back in the queue with their time", rq.every((x) => x?.reason === "select_abort"));
    leaveRoom(room);
    // selector_back: the 3 + a new one
    const h24 = await hubOf(A.n31);
    seedPoints({ n31: [3000] });
    h24.send({ t: "search", mode: "ranked" });
    await h24.wait("queued");
    const four = [...others, h24];
    await Promise.all(four.map((h) => h.wait("found", 20000)));
    room = await enterRoom(four);
    const c2 = accOfSlot(room, 2);
    const b2 = (await profiles([c2])).get(c2.id).points;
    room[2].send({ t: "leave", why: 2 });
    const cl2 = await room[0].wait("closed", 10000);
    await sleep(2000);
    const a2 = (await profiles([c2])).get(c2.id).points;
    check("s6", "going back from the selector: selector_back -40", cl2.why === "select_back" && b2 - a2 === 40, `${b2} -> ${a2}`);
    const pens = await admin("GET", `/penalties?accountId=${c2.id}`);
    check("s6", "backend penalty list shows selector_back", (pens.j?.items ?? []).some((x) => x.kind === "selector_back" && x.delta === -40));
    leaveRoom(room);
    await closeAll();
    // quick: leaving the selector costs nothing
    const qs = await Promise.all(["n24", "n25", "n26", "n27"].map((k) => hubOf(A[k])));
    for (const h of qs) { h.send({ t: "search", mode: "quick" }); await h.wait("queued"); }
    await Promise.all(qs.map((h) => h.wait("found", 20000)));
    const rq2 = await enterRoom(qs);
    const qc = accOfSlot(rq2, 1);
    const qb = (await profiles([qc])).get(qc.id).points;
    rq2[1].send({ t: "leave", why: 2 });
    const qcl = await rq2[0].wait("closed", 10000);
    await sleep(1500);
    const qa = (await profiles([qc])).get(qc.id).points;
    check("s6", "quick: leaving the selector = no penalty", qcl.penalty === false && qb === qa);
    leaveRoom(rq2);
    await closeAll();
    // latency: 4 with "good" (250 ms); a link measures 400 ms -> closed latency, no blame
    const ls = await Promise.all(["n0", "n5", "n13", "n26"].map((k) => hubOf(A[k])));
    await refreshDeviceTokens();
    seedPoints({ n0: [4000], n5: [4000], n13: [4000], n26: [4000] });
    for (const h of ls) { h.send({ t: "search", mode: "ranked", prefs: { conn: "good" } }); await h.wait(["queued", "error"]); }
    await Promise.all(ls.map((h) => h.wait("found", 20000)));
    const pb = await profiles(ls.map((h) => h.acc));
    const lr = await enterRoom(ls, { p50: (a, b) => (Math.min(a, b) === 0 && Math.max(a, b) === 3 ? 400 : 30) });
    const lcl = lr.closed ?? (await lr[1].wait("closed", 5000).catch(() => null));
    const rqs = await Promise.all(ls.map((h) => h.wait("requeued", 10000).catch(() => null)));
    await sleep(1000);
    const pa2 = await profiles(ls.map((h) => h.acc));
    check("s6", "latency: worst 400 > 250 + 20: closed latency, the 4 back in the queue, no points lost", lcl?.reason === "latency" && rqs.every((x) => x?.reason === "latency") && ls.every((h) => pb.get(h.acc.id).points === pa2.get(h.acc.id).points), `${lcl?.reason} ${lcl?.worstMs}/${lcl?.capMs}`);
    leaveRoom(lr);
    await closeAll();
    return {};
};

SC.s7 = async () => { // surrender = normal defeat; closing the game = abandon (-100 more)
    const ks = ["n4", "n5", "n6", "n7"];
    seedPoints(Object.fromEntries(ks.map((k) => [k, [5000]])));
    // n4..n7 met in s2 (maybe): rank "any" and a fresh pairing if needed
    const run = async (why) => {
        const hs = await Promise.all(ks.map((k) => hubOf(A[k])));
        await searchAll(hs, "ranked", { rank: "any" });
        const f = await Promise.all(hs.map((h) => h.wait("found", 20000))).catch(() => null); // every socket has its own
        if (!f) { await closeAll(); return null; }
        const room = await enterRoom(hs);
        const r = await fight(room, 1, { winner: 0, left: { 2: { frame: 900, why } } });
        leaveRoom(room);
        const l = await waitIngest(r.matchId);
        await closeAll();
        return { l, room };
    };
    const sr = await run(3);
    const d = sr?.l?.players;
    const sp = d?.find((p) => p.slot === 2), mate = d?.find((p) => p.slot === 3);
    check("s7", "surrender (why 3): exit surrender, same loss as the partner (no -100)", sp && mate && sp.pointsDelta === mate.pointsDelta, `surrender ${sp?.pointsDelta} partner ${mate?.pointsDelta} exit ${sp?.exit}`);
    // abandon with other accounts (the same 4 cannot meet twice in a row with the same teams)
    ks.splice(0, 4, "n12", "n13", "n14", "n15");
    seedPoints(Object.fromEntries(ks.map((k) => [k, [5000]])));
    const ar = await run(4);
    const d2 = ar?.l?.players;
    const ap = d2?.find((p) => p.slot === 2), am = d2?.find((p) => p.slot === 3);
    check("s7", "closing the game (why 4): exit quit, the leaver loses 100 more than the partner", ap && am && am.pointsDelta - ap.pointsDelta === 100, `leaver ${ap?.pointsDelta} partner ${am?.pointsDelta} exit ${ap?.exit}`);
    return {};
};

SC.s8 = async () => { // dev accounts only with dev; a dev ranked fight gives no points; invite dev <-> normal refused
    const [d0, d1, d2, n30] = await Promise.all(["d0", "d1", "d2", "n30"].map((k) => hubOf(A[k])));
    for (const h of [d0, d1, d2, n30]) { h.send({ t: "search", mode: "ranked" }); await h.wait(["queued", "error"]); }
    await sleep(1500);
    check("s8", "3 dev + 1 normal: no match", ![d0, d1, d2, n30].some((h) => h.last("found")));
    const d3 = await hubOf(A.d3);
    d3.send({ t: "search", mode: "ranked" });
    await Promise.all([d0, d1, d2, d3].map((h) => h.wait("found", 20000)));
    const room = await enterRoom([d0, d1, d2, d3]);
    const f = await fight(room, 1);
    leaveRoom(room);
    const l = await waitIngest(f.matchId);
    check("s8", "4 dev: matched; ranked fight with skippedReason dev_account", l?.mode === "ranked" && l?.pointsApplied === false && l?.skippedReason === "dev_account", `${l?.skippedReason}`);
    n30.send({ t: "cancel" });
    n30.send({ t: "invite", nick: A.d0.nick });
    await sleep(1500);
    check("s8", "a normal account inviting a dev one: not delivered (invite-check ok:false)", !d0.last("invited"));
    await closeAll();
    return {};
};

SC.s9 = async () => { // "tu top" and the minimum of 5 ranked games of the season
    seedPoints({ n0: [9000, 6], n1: [8000, 5], n2: [7000, 4], n3: [6000, 7] });
    await refreshDeviceTokens();
    const r0 = await me(A.n0, "GET", "/ranking/around?span=2");
    const r2 = await me(A.n2, "GET", "/ranking/around?span=2");
    check("s9", "me/ranking/around: an account with >= 5 ranked of the season is in it, with rows around it", r0.j?.eligible === true && Array.isArray(r0.j?.items) && r0.j.items.some((x) => x.nick === A.n0.nick), `pos ${r0.j?.position} items ${r0.j?.items?.length}`);
    check("s9", "an account with 4 ranked of the season is not (minimum 5 per season)", r2.j?.eligible === false && r2.j?.position === null);
    const pr = (await profiles([A.n2])).get(A.n2.id);
    check("s9", "mm/profile: rank = letter by points for < 5 ranked (P6)", pr?.rank === "B" && pr?.rankOfficial === null, `${pr?.rank} ${pr?.rankOfficial}`);
    return {};
};

// ---------- run ----------
const list = await setup();
const order = ["s1", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9"];
for (const k of order) {
    if (ONLY && !ONLY.has(k)) continue;
    console.log(`== ${k}`);
    try { await SC[k](); } catch (e) { check(k, "scenario finished", false, String(e.message).slice(0, 300)); await closeAll(); }
}
try {
    const st = await (await fetch(`${HTTP}/v1/hub/stats`)).json();
    console.log(`hub stats: ${JSON.stringify(st)}`);
} catch { /* */ }
const pm = await admin("GET", "/problem-matches?pageSize=50");
const coll = (pm.j?.items ?? []).filter((x) => x.kind === "collusion");
console.log(`collusion marks in the backend: ${coll.length} ${JSON.stringify(coll.map((x) => x.details?.flags?.map((f) => f.type)))}`);
// (W1d) collusion marks: filtered by the server, with nicks, 30 days of life, really removed by Mongo's TTL when due
if (!ONLY || ONLY.has("s1") || ONLY.has("s2")) {
    console.log("== collusion");
    const ck = await admin("GET", "/problem-matches?kind=collusion&pageSize=100");
    const items = ck.j?.items ?? [];
    check("collusion", "W1d: GET /problem-matches?kind=collusion filters on the server (only collusion, total = the real count)",
        ck.s === 200 && items.length > 0 && items.every((x) => x.kind === "collusion") && ck.j.total === Number(mongo(`print(db.tt_problem_matches.countDocuments({kind: "collusion"}))`)), `${ck.s} ${items.length}/${ck.j?.total}`);
    // the nicks straight from the base (marks of an earlier run in the same base have accounts of another --tag)
    const allIds = [...new Set(items.flatMap((x) => (x.accounts ?? []).map((a) => a.accountId)))];
    const nickOf = new Map(Object.entries(JSON.parse(mongo(`const o = {}; db.tt_accounts.find({_id: {$in: ${JSON.stringify(allIds)}.map((x) => ObjectId(x))}}).forEach((a) => { o[a._id.toString()] = a.nick; }); print(JSON.stringify(o))`))));
    check("collusion", "W1d: each mark brings the nick of every account in it", items.every((x) => x.accounts?.length > 0 && x.accounts.every((a) => a.nick === nickOf.get(a.accountId))),
        JSON.stringify(items[0]?.accounts?.slice(0, 2)));
    const life = items.map((x) => Date.parse(x.expireAt) - Date.parse(x.createdAt));
    check("collusion", "W1d: each mark expires 30 days after it was made (expireAt)", life.every((ms) => Math.abs(ms - 30 * 86400_000) < 120_000), `${(life[0] / 86400_000).toFixed(3)} days`);
    const someAcc = items[0]?.accounts?.[0]?.accountId;
    const ex = someAcc ? await admin("GET", `/accounts/${someAcc}/export`) : null;
    check("collusion", "W1d: the account export carries its collusion marks", (ex?.j?.matchmaking?.collusionFlags ?? []).some((x) => x.matchId === items[0].matchId));
    // the real TTL: a "clock moved forward" for one mark (expireAt in the past) and Mongo's TTL monitor every second (disposable Mongo only)
    const victim = items[items.length - 1].matchId;
    mongo(`db.adminCommand({setParameter: 1, ttlMonitorSleepSecs: 1}); db.tt_problem_matches.updateOne({matchId: ${JSON.stringify(victim)}, kind: "collusion"}, {$set: {expireAt: new Date(Date.now() - 1000)}})`);
    let gone = false;
    for (let t = 0; t < 90 && !gone; t += 2) { await sleep(2000); gone = mongo(`print(db.tt_problem_matches.countDocuments({matchId: ${JSON.stringify(victim)}, kind: "collusion"}))`) === "0"; }
    const others = Number(mongo(`print(db.tt_problem_matches.countDocuments({kind: "collusion"}))`));
    mongo(`db.adminCommand({setParameter: 1, ttlMonitorSleepSecs: 60})`);
    check("collusion", "W1d: a due mark is removed by Mongo's TTL; the others (30 days ahead) stay", gone && others === items.length - 1, `gone ${gone}, left ${others}/${items.length - 1}`);
    const nonColl = Number(mongo(`print(db.tt_problem_matches.countDocuments({kind: {$ne: "collusion"}, expireAt: {$exists: true}}))`));
    check("collusion", "W1d: other problem kinds have no expireAt (they do not expire)", nonColl === 0, `${nonColl}`);
}
console.log(`messages sent by the simulated copies: hub ${stats.hubSent}, rooms ${stats.roomSent}; rooms entered ${stats.rooms}`);
console.log(`\n${rows.filter((r) => r.ok).length}/${rows.length} checks passed`);
for (const r of rows.filter((x) => !x.ok)) console.log(`FAILED [${r.sc}] ${r.what} ${r.detail}`);
process.exit(failed ? 1 : 0);
