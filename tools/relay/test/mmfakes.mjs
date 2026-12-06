// Part W1: the Hub and its Match rooms driven message by message, with the fakes of fakes.mjs (no network, synthetic
// secrets) plus a fake backend that speaks the matchmaker contract proposed to B1 (mm/profile, mm/config, penalty).
import { Hub } from "../src/hub.js";
import { _resetMmConfigCache, _resetStatusCache, _resetTagsCache } from "../src/backend.js";
import { FAKE, FakeWS, TestMatch, clock, fakeBackend, fakeCtx } from "./fakes.mjs";

export class TestHub extends Hub {
    newPair() {
        this.lastServer = new FakeWS();
        return [{ client: true }, this.lastServer];
    }
    upgradeResponse() {
        return { status: 101, server: this.lastServer };
    }
}

export const accOf = (i) => "bb" + i.toString(16).padStart(2, "0") + "0".repeat(20);
export const tokOf = (i) => `token-mm-${i}-xxxxxxxx`;
const GEO = { ba: "-35,-58", scl: "-33,-71", mia: "26,-80", mad: "40,-4" };

// The fake backend's side of the contract: profiles, config, and the accept-miss rule (3 in 15 min = 5 min without
// ranked) applied by the BACKEND from the penalties the Hub reports, as B1 is asked to do.
export function mmBackend(be, c) {
    be.profiles = new Map();
    be.profileCalls = 0;
    be.profileDown = 0;
    be.noMm = false;
    be.mmConfig = null;
    be.penalties = [];
    be.blocks = new Set(); // "<who blocks>><whom>"
    be.noInvite = false;
    for (let i = 0; i < 16; i++) {
        be.accounts.set(tokOf(i), { accountId: accOf(i), nick: `M${i}`, banned: false, dev: false });
        be.profiles.set(accOf(i), { points: 1000, rank: null, rankedPlayedSeason: 0, banned: false, dev: false, history: null });
    }
    const inner = be.fetch;
    be.fetch = async (url, init = {}) => {
        const u = new URL(url);
        const res = (j, s = 200) => new Response(JSON.stringify(j), { status: s, headers: { "content-type": "application/json" } });
        if (u.origin === FAKE.BACKEND && u.pathname.startsWith("/tagteam/ingest/mm/") && init.headers?.["x-tagteam-key"] === FAKE.INGEST_KEY) {
            if (be.noMm) return res({ statusCode: 404, message: "Cannot " + (init.method ?? "GET") }, 404);
            // (part antitrampas14) be.integrity = the backend's integrity block beside matchmaking (none = an older backend)
            if (u.pathname === "/tagteam/ingest/mm/config") return be.mmConfig || be.integrity || be.tv ? res({ matchmaking: be.mmConfig ?? {}, ...(be.integrity ? { integrity: be.integrity } : {}), ...(be.tv ? { tv: be.tv } : {}) }) : res({ statusCode: 404 }, 404);
            if (u.pathname === "/tagteam/ingest/mm/profile") {
                be.profileCalls++;
                if (be.profileDown > 0) { be.profileDown--; return res({}, 503); }
                const body = JSON.parse(init.body);
                const now = c.t;
                return res({ accounts: body.accounts.map((a) => {
                    const p = be.profiles.get(a);
                    if (!p) return { accountId: a, ok: false };
                    const misses = be.penalties.filter((x) => x.accountId === a && x.kind === "accept_miss" && now - x.at < 15 * 60_000);
                    const cd = misses.length >= 3 ? new Date(misses[misses.length - 1].at + 5 * 60_000).toISOString() : null;
                    return { accountId: a, ok: true, nick: be.accounts.get(tokOf(Number.parseInt(a.slice(2, 4), 16)))?.nick, ...p, cooldownUntil: p.cooldownUntil ?? cd };
                }) });
            }
        }
        // W1b: invite-check (exact nick, case-insensitive; blocked either way; banned / unknown = ok:false)
        if (u.origin === FAKE.BACKEND && u.pathname === "/tagteam/ingest/friends/invite-check" && init.headers?.["x-tagteam-key"] === FAKE.INGEST_KEY) {
            be.inviteChecks = (be.inviteChecks ?? 0) + 1;
            if (be.noInvite) return res({ statusCode: 404, message: "Cannot POST" }, 404);
            const body = JSON.parse(init.body);
            const hit = [...be.accounts.values()].find((x) => x.nick.toLowerCase() === String(body.nick).toLowerCase());
            if (!hit || hit.banned) return res({ ok: false });
            const blocked = be.blocks.has(`${hit.accountId}>${body.fromAccountId}`) || be.blocks.has(`${body.fromAccountId}>${hit.accountId}`);
            return res({ ok: true, accountId: hit.accountId, nick: hit.nick, friends: false, blocked });
        }
        if (u.origin === FAKE.BACKEND && u.pathname === "/tagteam/ingest/penalty" && init.headers?.["x-tagteam-key"] === FAKE.INGEST_KEY) {
            const body = JSON.parse(init.body);
            if (!be.penalties.some((x) => x.idemKey === body.idemKey)) be.penalties.push({ ...body, at: c.t });
            // like B8: the answer carries the account's cooldown (3 accept misses in 15 min = 5 min)
            const misses = be.penalties.filter((x) => x.accountId === body.accountId && x.kind === "accept_miss" && c.t - x.at < 15 * 60_000);
            const cooldownUntil = misses.length >= 3 ? new Date(misses[misses.length - 1].at + 5 * 60_000).toISOString() : null;
            be.ingest.push({ path: u.pathname, body, status: 200 });
            return res({ applied: body.kind !== "accept_miss", delta: body.kind === "accept_miss" ? 0 : -40, pointsAfter: 0, cooldownUntil, skipped: body.kind === "accept_miss" ? "zero" : null, duplicate: false });
        }
        return inner(url, init);
    };
    return be;
}

export function mmSetup(envExtra = {}) {
    _resetStatusCache();
    _resetMmConfigCache();
    _resetTagsCache();
    const c = clock();
    const be = mmBackend(fakeBackend(), c);
    const rooms = new Map();
    const h = { c, be, rooms };
    const env = {
        TAGTEAM_BACKEND_URL: FAKE.BACKEND, TAGTEAM_INGEST_KEY: FAKE.INGEST_KEY, TURN_KEY_ID: FAKE.TURN_ID, TURN_KEY_API_TOKEN: FAKE.TURN_TOKEN,
        __testFetch: (u, i) => be.fetch(u, i), __testNow: () => c.t, __testSleep: async (ms) => { c.t += ms; }, ...envExtra,
    };
    h.env = env;
    h.room = (name) => {
        if (!rooms.has(name)) { const ctx = fakeCtx(c); rooms.set(name, { ctx, m: new TestMatch(ctx, env) }); }
        return rooms.get(name);
    };
    env.MATCH = { idFromName: (n) => n, get: (id) => ({ fetch: (req) => h.room(id).m.fetch(req) }) };
    env.HUB = { idFromName: (n) => n, get: () => ({ fetch: (req) => h.hub.fetch(req) }) };
    h.hubCtx = fakeCtx(c);
    h.hub = new TestHub(h.hubCtx, env);
    h.rehydrateHub = () => { h.hub = new TestHub(h.hubCtx, env); return h.hub; };

    h.connect = async (geo = "ba", ip = "203.0.113.10") => {
        const headers = { upgrade: "websocket", "cf-connecting-ip": ip };
        if (geo) headers["x-tt-geo"] = GEO[geo] ?? geo;
        const r = await h.hub.fetch(new Request("https://hub/connect", { headers }));
        return r.server;
    };
    h.msg = (ws, obj) => h.hub.webSocketMessage(ws, JSON.stringify(obj));
    h.hello = (ws, i, game = {}) => h.msg(ws, { t: "hello", p: 1, token: typeof i === "number" ? tokOf(i) : i, caps: ["mm"], game: { version: "0.1.0", fp: "ab".repeat(16), ...game } });
    h.player = async (i, o = {}) => {
        const ws = await h.connect(o.geo ?? "ba", o.ip);
        await h.hello(ws, i, o.game);
        ws.i = i;
        return ws;
    };
    h.points = (i, points, extra = {}) => Object.assign(be.profiles.get(accOf(i)), { points, ...extra });
    h.search = (ws, mode = "ranked", prefs = {}) => h.msg(ws, { t: "search", mode, prefs });
    h.acceptAll = async (wss) => { for (const w of wss) { const f = w.last("found"); if (f) await h.msg(w, { t: "accept", key: f.key }); } };
    h.drop = async (ws) => { ws.closed = { code: 1006 }; await h.hub.webSocketClose(ws); };

    // every alarm (Hub and rooms) in time order, like the runtime
    h.advance = async (ms) => {
        const end = c.t + ms;
        for (let guard = 0; ; guard++) {
            if (guard > 5000) throw new Error("alarm loop");
            const objs = [{ st: h.hubCtx.storage, run: () => h.hub.alarm() }, ...[...rooms.values()].map((r) => ({ st: r.ctx.storage, run: () => r.m.alarm() }))];
            const due = objs.filter((o) => o.st.alarm !== null && o.st.alarm <= end).sort((a, b) => a.st.alarm - b.st.alarm)[0];
            if (!due) break;
            c.t = Math.max(c.t, due.st.alarm);
            due.st.alarm = null;
            await due.run();
        }
        c.t = end;
    };

    // a copy enters the room of its "matched" message with its pass
    h.enter = async (hubWs, o = {}) => {
        const mt = hubWs.last("matched");
        const id = mt.url.split("/").pop();
        const r = h.room(`mm:${id}`);
        const req = new Request("https://match/join", { headers: { upgrade: "websocket", "x-tt-code": `mm:${id}`, "cf-connecting-ip": o.ip ?? `198.51.100.${20 + mt.slot}` } });
        const ws = (await r.m.fetch(req)).server;
        ws.slot = mt.slot;
        ws.room = r;
        await r.m.webSocketMessage(ws, JSON.stringify({ t: "hello", p: 1, pass: o.pass ?? mt.pass, caps: o.caps ?? h.roomCaps ?? ["mm"], game: { version: "0.1.0", fp: "ab".repeat(16), ...(o.game ?? {}) } }));
        return ws;
    };
    h.rmsg = (ws, obj) => ws.room.m.webSocketMessage(ws, JSON.stringify(obj));
    h.cands = (i) => [{ k: "host", a: `192.168.1.${20 + i}:7000` }, { k: "srflx", a: `198.51.100.${10 + i}:${40000 + i}` }, { k: "relay", a: `104.30.0.${i + 1}:${50000 + i}` }];
    // 4 hub players matched and entered: room sockets in slot order (ready sent, start received)
    h.enterAll = async (hubWss, o = {}) => {
        const mws = [];
        for (const w of hubWss) mws.push(await h.enter(w));
        mws.sort((a, b) => a.slot - b.slot);
        for (const w of mws) await h.rmsg(w, { t: "ready", cand: h.cands(w.slot), nat: { symmetric: false }, ...(w.slot === 0 ? { cfg: { rules: 99 } } : {}) });
        return mws;
    };
    h.links = async (mws, p50 = 30) => {
        for (const w of mws) await h.rmsg(w, { t: "links", links: [0, 1, 2, 3].filter((k) => k !== w.slot).map((k) => ({ peer: k, direct: { ok: true, p50: typeof p50 === "function" ? p50(w.slot, k) : p50, loss: 0 }, turn: { ok: true, p50: 200, loss: 0 } })) });
    };
    h.fight = (n = 1, teams = [0, 0, 1, 1]) => ({ t: "fight", n, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: teams[s], character: 5 + s })) });
    h.result = (n = 1, winnerTeam = 0, left = {}, teams = [0, 0, 1, 1]) => ({
        t: "result", n, hash: "9f".repeat(16),
        r: { winnerTeam, durationSec: 312, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: teams[s], character: 5 + s, leftAtFrame: left[s] ?? null })) },
    });
    h.ingest = (path) => be.ingest.filter((x) => x.path === path);
    return h;
}

// four solo players searching the same mode; returns their hub sockets
export async function fourSearching(h, mode = "ranked", prefs = {}, ids = [0, 1, 2, 3]) {
    const ws = [];
    for (const i of ids) { const w = await h.player(i); ws.push(w); await h.search(w, mode, prefs); }
    return ws;
}
