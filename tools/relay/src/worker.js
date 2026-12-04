// Tag Team session meeting point (part 273, D2): Worker + Durable Objects. Protocol: ../PROTOCOL.md.
//
//   GET /                         -> short text
//   GET /v1/time                  -> {serverTime}: clock check (optional; "welcome"/"start" also carry serverTime)
//   GET /v1/session/new           (WebSocket) -> creates a lobby with a fresh 5-character code, then speaks the protocol
//   GET /v1/session/<CODE>        (WebSocket) -> joins (or rejoins) the lobby / session with that code
//   GET /v1/hub                   (WebSocket) -> (part W1) the matchmaker: search ranked / quick match, accept, matched
//   GET /v1/match/<ID>            (WebSocket) -> (part W1) a room the matchmaker made (32 hex; entered with a pass)
//   GET /v1/hub/stats             -> (part W1, only with DEV_HUB_STATS=1) the Hub's counters, for the cost simulator
//   GET /v1/hub/admin/queue       -> (part Q) read-only snapshot of the queues for the admin panel; X-TagTeam-Key required
//
// Durable Objects (SQLite storage, the only kind on the free plan):
//   Match  one per lobby code (idFromName(code)): the session itself (match.js)
//   Gate   one per caller IP (idFromName("ip:" + ip)): anti-abuse counters (lobbies created, connections opened)
//   Hub    ONE global instance (idFromName("hub:v1")): the matchmaker's queues (hub.js); its rooms are Match objects
//          named "mm:<ID>" that only the Hub creates
//
// Secrets (the owner loads them with `npx wrangler secret put NAME`; never in this repository):
//   TURN_KEY_ID, TURN_KEY_API_TOKEN   Cloudflare Realtime TURN key
//   TAGTEAM_INGEST_KEY                X-TagTeam-Key of the backend's ingest routes
//   TAGTEAM_INGEST_KEY_PREV           (optional, part antitrampas14 A10) the previous key, only during a rotation
//   TAGTEAM_BACKEND_URL               BTLeague backend base URL (a secret too, so it is not in the repository)
// Variables (wrangler.toml [vars]):
//   DEV_ALLOW_GUESTS                  "1" = accept token "guest" (test without backend); default "0"
//   GUESTS                            (part menus12) "1" = players without an account in the Lobby and Quick Match (token
//                                     "guest", with a real backend; GATE_LIMITS.guest per IP); "0" = off ("guests_disabled")
//   FORCE_TURN_ONLY                   "1" = every link relayed whatever the backend says; default "0"
//   LIVE_ROUTE_MIXED                  "1" = send route "mixed" to /ingest/live (the real backend accepts it: "1")
//   DEV_LOBBY_RANKED                  "1" = (tests, part C1) lobby fights reported as ranked; only with a local http backend
//   DEV_HUB_STATS                     "1" = (tests, part W1) GET /v1/hub/stats answers the Hub's counters; default "0"
//   DEV_NO_GATE                       "1" = (tests, part W1c) no per-IP limit; only with a local http backend

import { Hub, HUB_NAME } from "./hub.js";
import { Match } from "./match.js";
import { newLobbyCode, normCode } from "./util.js";

export { Hub, Match };

export const GATE_LIMITS = Object.freeze({
    create: { n: 30, windowMs: 60 * 60_000 }, // lobbies created per IP per hour (limites13: 30, owner 2026-12-02; was 6)
    join: { n: 40, windowMs: 10 * 60_000 },   // connections per IP per 10 min (joins, rejoins)
    hub: { n: 30, windowMs: 10 * 60_000 },    // (W1) matchmaker connections per IP per 10 min
    guest: { n: 20, windowMs: 60 * 60_000 },  // (part menus12) guest hellos (Hub + lobbies) per IP per hour
});
export const MM_ID_RE = /^[0-9a-f]{32}$/;

function json(body, status = 200) {
    return new Response(JSON.stringify(body), { status, headers: { "content-type": "application/json", "cache-control": "no-store" } });
}

// DEV_NO_GATE=1 (tests only, part W1c): no per-IP limit, honoured ONLY with a local http backend (a local run comes from
// 127.0.0.1 for every simulated player); production's backend URL is https, so there it is always ignored.
function gateOff(env) {
    return (env.DEV_NO_GATE === "1") && /^http:\/\/(127\.0\.0\.1|localhost)(:|\/|$)/.test(String(env.TAGTEAM_BACKEND_URL ?? "").trim());
}

async function gate(env, ip, kind) {
    if (!env.GATE || gateOff(env)) return { ok: true };
    const stub = env.GATE.get(env.GATE.idFromName(`ip:${ip || "unknown"}`));
    const r = await stub.fetch(`https://gate/hit?kind=${kind}`, { method: "POST" });
    if (r.status === 200) return { ok: true };
    let j = {};
    try { j = await r.json(); } catch { /* */ }
    return { ok: false, retryAfterS: j.retryAfterS ?? 60 };
}

// (part Q) constant-time comparison of two secrets: both hashed (same length whatever the input), then every byte looked at
export async function sameSecret(a, b) {
    const enc = new TextEncoder();
    const [x, y] = await Promise.all([a, b].map(async (v) => new Uint8Array(await crypto.subtle.digest("SHA-256", enc.encode(String(v))))));
    let d = 0;
    for (let i = 0; i < x.length; i++) d |= x[i] ^ y[i];
    return d === 0;
}

function forward(request, path, code) {
    const req = new Request(`https://match${path}`, request);
    const h = new Headers(req.headers);
    h.set("x-tt-code", code);
    return new Request(req, { headers: h });
}

export default {
    async fetch(request, env) {
        const url = new URL(request.url);
        const path = url.pathname.replace(/\/+$/, "") || "/";
        if (path === "/" && request.method === "GET") {
            return new Response("Tag Team session meeting point (part 273): see PROTOCOL.md\n", { headers: { "cache-control": "no-store" } });
        }
        if (path === "/v1/time" && request.method === "GET") return json({ serverTime: Date.now() });
        if (path === "/v1/hub/stats" && request.method === "GET") {
            if (!(env.DEV_HUB_STATS === "1") || !env.HUB) return json({ error: "not_found" }, 404);
            return env.HUB.get(env.HUB.idFromName(HUB_NAME)).fetch("https://hub/stats");
        }
        if (path === "/v1/hub/admin/queue") {
            // (part Q) read-only snapshot of the matchmaker for the BTLeague admin panel. Only the backend calls it, with
            // the same X-TagTeam-Key it already shares with the Worker; no DEV_* variable opens it. 1 request to the Hub.
            if (request.method !== "GET") return json({ error: "not_found" }, 404);
            const want = String(env.TAGTEAM_INGEST_KEY ?? "").trim();
            if (!want || !env.HUB) return json({ error: "admin_not_configured" }, 403);
            const got = request.headers.get("x-tagteam-key");
            // (part antitrampas14, A10) during a key rotation the previous key (TAGTEAM_INGEST_KEY_PREV) is accepted too;
            // both are compared, never cut short on the first
            const prev = String(env.TAGTEAM_INGEST_KEY_PREV ?? "").trim();
            const okNow = got ? await sameSecret(got.trim(), want) : false;
            const okPrev = got && prev ? await sameSecret(got.trim(), prev) : false;
            if (!okNow && !okPrev) return json({ error: "unauthorized" }, 401);
            return env.HUB.get(env.HUB.idFromName(HUB_NAME)).fetch(new Request("https://hub/admin/queue"));
        }
        if (path === "/v1/hub" || /^\/v1\/match\/[^/]+$/.test(path)) {
            if (request.method !== "GET") return json({ error: "not_found" }, 404);
            if (request.headers.get("upgrade")?.toLowerCase() !== "websocket") return json({ error: "websocket_required" }, 426);
            if (!env.HUB || !env.MATCH) return json({ error: "server_not_configured" }, 500);
            const ip = request.headers.get("cf-connecting-ip") ?? "";
            if (path === "/v1/hub") {
                const g = await gate(env, ip, "hub");
                if (!g.ok) return json({ error: "too_many_connections", retryAfterS: g.retryAfterS }, 429);
                // Cloudflare's location of the caller, rounded to 1 degree: the latency estimate before connecting
                const cf = request.cf ?? {};
                const lat = Number(cf.latitude), lon = Number(cf.longitude);
                const req = new Request("https://hub/connect", request);
                const h = new Headers(req.headers);
                if (Number.isFinite(lat) && Number.isFinite(lon)) h.set("x-tt-geo", `${Math.round(lat)},${Math.round(lon)}`);
                else h.delete("x-tt-geo");
                return env.HUB.get(env.HUB.idFromName(HUB_NAME)).fetch(new Request(req, { headers: h }));
            }
            const id = path.slice("/v1/match/".length).toLowerCase();
            if (!MM_ID_RE.test(id)) return json({ error: "bad_code" }, 400);
            const g = await gate(env, ip, "join");
            if (!g.ok) return json({ error: "too_many_connections", retryAfterS: g.retryAfterS }, 429);
            return env.MATCH.get(env.MATCH.idFromName(`mm:${id}`)).fetch(forward(request, "/join", `mm:${id}`));
        }

        const m = /^\/v1\/session\/([^/]+)$/.exec(path);
        if (!m || request.method !== "GET") return json({ error: "not_found" }, 404);
        if (request.headers.get("upgrade")?.toLowerCase() !== "websocket") return json({ error: "websocket_required" }, 426);
        if (!env.MATCH) return json({ error: "server_not_configured" }, 500);
        const ip = request.headers.get("cf-connecting-ip") ?? "";

        if (m[1] === "new") {
            const g = await gate(env, ip, "create");
            if (!g.ok) return json({ error: "too_many_lobbies", retryAfterS: g.retryAfterS }, 429);
            for (let i = 0; i < 5; i++) {
                const code = newLobbyCode();
                const stub = env.MATCH.get(env.MATCH.idFromName(code));
                const r = await stub.fetch(forward(request, "/create", code));
                if (r.status !== 409) return r;
            }
            return json({ error: "busy" }, 503);
        }
        const code = normCode(m[1]);
        if (!code) return json({ error: "bad_code" }, 400);
        const g = await gate(env, ip, "join");
        if (!g.ok) return json({ error: "too_many_connections", retryAfterS: g.retryAfterS }, 429);
        const stub = env.MATCH.get(env.MATCH.idFromName(code));
        return stub.fetch(forward(request, "/join", code));
    },
};

// Per-IP counters: a sliding window of timestamps per kind. Wiped one window after the last hit.
export class Gate {
    constructor(ctx, env) {
        this.ctx = ctx;
        this.storage = ctx.storage;
        this.now = env?.__testNow ?? (() => Date.now());
    }

    async fetch(request) {
        const kind = new URL(request.url).searchParams.get("kind");
        const lim = GATE_LIMITS[kind];
        if (!lim) return json({ error: "bad_kind" }, 400);
        const now = this.now();
        const h = (await this.storage.get("h")) ?? {};
        const list = (h[kind] ?? []).filter((t) => now - t < lim.windowMs);
        if (list.length >= lim.n) {
            return json({ error: "limited", retryAfterS: Math.ceil((list[0] + lim.windowMs - now) / 1000) }, 429);
        }
        list.push(now);
        h[kind] = list;
        await this.storage.put("h", h);
        await this.storage.setAlarm(now + Math.max(...Object.values(GATE_LIMITS).map((l) => l.windowMs)));
        return json({ ok: true });
    }

    async alarm() {
        await this.storage.deleteAll();
    }
}
