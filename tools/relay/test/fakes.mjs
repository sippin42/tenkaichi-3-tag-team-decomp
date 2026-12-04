// In-memory stand-ins for the Durable Object runtime (storage, alarms, hibernatable WebSockets), a fake clock and a
// fake backend + TURN API. No network, no account, no real secret.
import { Match } from "../src/match.js";
import { _resetChatFilterCache, _resetKeyMemo, _resetMmConfigCache, _resetStatusCache, _resetTagsCache } from "../src/backend.js";

export const FAKE = {
    INGEST_KEY: "fake-ingest-key-SECRET-0001",
    TURN_ID: "fake-turn-key-id-0002",
    TURN_TOKEN: "fake-turn-token-SECRET-0003",
    BACKEND: "https://backend.example",
};

export function clock(t = Date.UTC(2026, 10, 25, 21, 0, 0)) {
    return { t };
}

export function memStorage(c) {
    const data = new Map();
    const st = {
        data, alarm: null,
        get: async (k) => (data.has(k) ? structuredClone(data.get(k)) : undefined),
        put: async (k, v) => { data.set(k, structuredClone(v)); },
        delete: async (k) => data.delete(k),
        deleteAll: async () => { data.clear(); },
        list: async ({ prefix = "" } = {}) => new Map([...data.entries()].filter(([k]) => k.startsWith(prefix)).sort(([a], [b]) => (a < b ? -1 : 1)).map(([k, v]) => [k, structuredClone(v)])),
        setAlarm: async (t) => { st.alarm = t; },
        getAlarm: async () => st.alarm,
        deleteAlarm: async () => { st.alarm = null; },
    };
    return st;
}

export class FakeWS {
    constructor() {
        this.sent = [];
        this.closed = null;
        this.att = null;
    }
    send(s) {
        if (this.closed) throw new Error("closed");
        this.sent.push(JSON.parse(s));
    }
    close(code, reason) {
        if (!this.closed) this.closed = { code, reason };
    }
    serializeAttachment(a) { this.att = structuredClone(a); }
    deserializeAttachment() { return structuredClone(this.att); }
    last(t) { return [...this.sent].reverse().find((m) => !t || m.t === t); }
    all(t) { return this.sent.filter((m) => m.t === t); }
}

export function fakeCtx(c) {
    const sockets = [];
    return {
        storage: memStorage(c),
        sockets,
        acceptWebSocket: (ws) => sockets.push(ws),
        getWebSockets: () => sockets.filter((w) => !w.closed),
        setWebSocketAutoResponse: () => {},
    };
}

// Fake backend (status, verify-session, ingest) and TURN API. `b.down` > 0: that many next calls answer 503.
export function fakeBackend() {
    const b = {
        status: { enabled: true, maintenance: false, maintenanceMessage: "", minGameVersion: "0.1.0", turnOnly: false, serverTime: "x" },
        accounts: new Map(), // token -> {accountId, nick, banned, dev}
        down: 0, statusDown: 0, ingestFail: [], // ingestFail: list of statuses answered in order by ingest routes
        ingest: [], turnCalls: 0, verifyCalls: 0, statusCalls: 0, keyHeaders: new Set(),
        cosmCalls: [], cosmFail: [], cosm: null, cosmHang: null, matchAnswer: null,
        // part C-T: b.tags = the answer of GET /tagteam/public/tags (null = a backend without the route: 404);
        // b.tagsFail = statuses answered first (0 = network error)
        tags: null, tagsFail: [], tagsCalls: 0,
    };
    b.fetch = async (url, init = {}) => {
        const u = new URL(url);
        const body = init.body ? JSON.parse(init.body) : undefined;
        const res = (j, s = 200) => new Response(JSON.stringify(j), { status: s, headers: { "content-type": "application/json" } });
        if (u.hostname === "rtc.live.cloudflare.com") {
            b.turnCalls++;
            if (init.headers.authorization !== `Bearer ${FAKE.TURN_TOKEN}`) return res({}, 401);
            return res({ iceServers: [{ urls: ["stun:stun.cloudflare.com:3478"] }, { urls: ["turn:turn.cloudflare.com:3478?transport=udp", "turn:turn.cloudflare.com:3478?transport=tcp", "turns:turn.cloudflare.com:5349?transport=tcp"], username: `u${b.turnCalls}`, credential: `c${b.turnCalls}` }] }, 201);
        }
        if (u.origin !== FAKE.BACKEND) throw new Error("unexpected host " + u.origin);
        if (u.pathname === "/tagteam/public/status") {
            b.statusCalls++;
            if (b.statusDown > 0) { b.statusDown--; return res({}, 503); }
            return res(b.status);
        }
        if (u.pathname === "/tagteam/public/tags") {
            b.tagsCalls++;
            if (init.headers?.["x-tagteam-key"] !== undefined) throw new Error("the ingest key went to a public route");
            const st = b.tagsFail.length ? b.tagsFail.shift() : 200;
            if (st === 0) throw new TypeError("network");
            if (st !== 200) return res({ statusCode: st }, st);
            return b.tags ? res(b.tags) : res({ statusCode: 404, message: "Cannot GET" }, 404);
        }
        // same bodies as the real backend (TtIngestKeyGuard / TtAuthService.verifySession, NestJS error shape)
        if (init.headers?.["x-tagteam-key"] !== FAKE.INGEST_KEY) { b.keyRejects = (b.keyRejects ?? 0) + 1; return res({ message: "Clave de ingesta inválida", error: "Unauthorized", statusCode: 401 }, 401); }
        if (b.hang && u.pathname !== "/tagteam/ingest/verify-session") { b.hung = (b.hung ?? 0) + 1; await b.hang; }
        if (u.pathname === "/tagteam/ingest/verify-session") {
            b.verifyCalls++;
            (b.verifyBodies ??= []).push(body); // (part antitrampas14: the "pc" it carries)
            if (body.pc && b.bannedPcs?.has(body.pc)) { const a = b.accounts.get(body.accessToken); if (a) return res({ ...a, banned: true, pcBanned: true }); }
            if (b.down > 0) { b.down--; return res({}, 503); }
            const a = b.accounts.get(body.accessToken);
            return a ? res(a) : res({ message: "Sesión inválida o revocada", error: "Unauthorized", statusCode: 401 }, 401);
        }
        if (u.pathname === "/tagteam/ingest/cosmetics/session") {
            // part C1: b.cosm(body) builds the answer; b.cosmFail = statuses answered first (0 = network error);
            // b.cosmHang = a promise the call waits on (a slow backend)
            b.cosmCalls.push(body);
            if (b.cosmHang) await Promise.race([b.cosmHang, new Promise((_, rej) => init.signal?.addEventListener("abort", () => rej(new Error("aborted"))))]);
            const st = b.cosmFail.length ? b.cosmFail.shift() : 200;
            if (st === 0) throw new TypeError("network");
            if (st !== 200) return res({ statusCode: st }, st);
            return b.cosm ? res(b.cosm(body)) : res({ statusCode: 404, message: "Cannot POST" }, 404);
        }
        // (part espect12) the lobby's rank letters: b.mmProfile(body) answers; none = an older backend without the route (404)
        if (u.pathname === "/tagteam/ingest/mm/profile") return b.mmProfile ? res(b.mmProfile(body)) : res({ statusCode: 404 }, 404);
        // (part antitrampas14) GET /ingest/mm/config: b.mmConfig = its answer (e.g. {integrity: {...}}); null = an older
        // backend without the route (404: the Worker then judges and reports as before)
        if (u.pathname === "/tagteam/ingest/mm/config") {
            b.mmConfigCalls = (b.mmConfigCalls ?? 0) + 1;
            return b.mmConfig ? res(b.mmConfig) : res({ statusCode: 404 }, 404);
        }
        // (part chat13) the chat's grave words: b.chatFilter = the list (null = an older backend without the route: 404); b.chatFilterFail = statuses first (0 = network)
        if (u.pathname === "/tagteam/ingest/chat-filter") {
            b.chatFilterCalls = (b.chatFilterCalls ?? 0) + 1;
            const st = b.chatFilterFail?.length ? b.chatFilterFail.shift() : 200;
            if (st === 0) throw new TypeError("network");
            if (st !== 200) return res({ statusCode: st }, st);
            return b.chatFilter ? res({ severe: b.chatFilter }) : res({ statusCode: 404 }, 404);
        }
        if (u.pathname.startsWith("/tagteam/ingest/")) {
            const st = b.ingestFail.length ? b.ingestFail.shift() : 200;
            b.ingest.push({ path: u.pathname, body, status: st });
            // part C1: b.matchAnswer(body) = the answer of /ingest/match (with zeni[]); otherwise {ok:true}
            if (st === 200 && u.pathname === "/tagteam/ingest/match" && b.matchAnswer) return res(b.matchAnswer(body));
            return res(st === 200 ? { ok: true } : { statusCode: st }, st);
        }
        return res({}, 404);
    };
    for (let i = 0; i < 10; i++) b.accounts.set(`token-player-${i}-xxxxxxxx`, { accountId: (`a${i}`).padEnd(24, "0").replace(/[^0-9a-f]/g, "a"), nick: `P${i}`, banned: false, dev: false });
    return b;
}

export class TestMatch extends Match {
    newPair() {
        this.lastServer = new FakeWS();
        return [{ client: true }, this.lastServer];
    }
    upgradeResponse() {
        return { status: 101, server: this.lastServer };
    }
}

export function setup(envExtra = {}) {
    _resetStatusCache();
    _resetTagsCache();
    _resetChatFilterCache();
    _resetMmConfigCache(); // (part antitrampas14: the integrity block is read from it)
    _resetKeyMemo();
    const c = clock();
    const be = fakeBackend();
    const ctx = fakeCtx(c);
    const env = {
        TAGTEAM_BACKEND_URL: FAKE.BACKEND, TAGTEAM_INGEST_KEY: FAKE.INGEST_KEY, TURN_KEY_ID: FAKE.TURN_ID, TURN_KEY_API_TOKEN: FAKE.TURN_TOKEN,
        __testFetch: be.fetch, __testNow: () => c.t, __testSleep: async (ms) => { c.t += ms; }, ...envExtra,
    };
    const h = { c, be, ctx, env, m: new TestMatch(ctx, env), code: "AB2CD" };
    h.rehydrate = () => { h.m = new TestMatch(ctx, env); return h.m; }; // as after hibernation: memory lost, storage kept
    h.connect = async (create = false, ip = "203.0.113.10") => {
        const req = new Request(`https://match/${create ? "create" : "join"}`, { headers: { upgrade: "websocket", "x-tt-code": h.code, "cf-connecting-ip": ip } });
        const r = await h.m.fetch(req);
        return r.server ?? r;
    };
    h.msg = (ws, obj) => h.m.webSocketMessage(ws, JSON.stringify(obj));
    h.hello = (ws, i, game = {}) => h.msg(ws, { t: "hello", p: 1, token: typeof i === "number" ? `token-player-${i}-xxxxxxxx` : i, game: { version: "0.1.0", fp: "ab".repeat(16), ...game } });
    h.cands = (i, ip = `198.51.100.${10 + i}`) => [{ k: "host", a: `192.168.1.${20 + i}:7000` }, { k: "srflx", a: `${ip}:${40000 + i}` }, { k: "relay", a: `104.30.0.${i + 1}:${50000 + i}` }];
    h.ready = (ws, i, extra = {}) => h.msg(ws, { t: "ready", cand: h.cands(i), nat: { symmetric: false }, ...extra });
    // like the runtime: an alarm that fires is cleared before the handler runs
    h.advance = async (ms) => {
        const end = h.c.t + ms;
        for (let guard = 0; ctx.storage.alarm !== null && ctx.storage.alarm <= end; guard++) {
            if (guard > 1000) throw new Error("alarm loop");
            h.c.t = Math.max(h.c.t, ctx.storage.alarm);
            ctx.storage.alarm = null;
            await h.m.alarm();
        }
        h.c.t = end;
    };
    // four players in a started session
    h.four = async (ips) => {
        const ws = [];
        ws.push(await h.connect(true, ips?.[0]));
        await h.hello(ws[0], 0);
        for (let i = 1; i < 4; i++) { ws.push(await h.connect(false, ips?.[i])); await h.hello(ws[i], i); }
        for (let i = 0; i < 4; i++) await h.ready(ws[i], i, i === 0 ? { cfg: { rules: 7, delay: 2 } } : {});
        return ws;
    };
    return h;
}
