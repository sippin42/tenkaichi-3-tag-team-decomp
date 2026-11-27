// Tag Team session meeting point (part 273, D2): Worker + Durable Objects. Protocol: ../PROTOCOL.md.
//
//   GET /                         -> short text
//   GET /v1/time                  -> {serverTime}: clock check (optional; "welcome"/"start" also carry serverTime)
//   GET /v1/session/new           (WebSocket) -> creates a lobby with a fresh 5-character code, then speaks the protocol
//   GET /v1/session/<CODE>        (WebSocket) -> joins (or rejoins) the lobby / session with that code
//
// Durable Objects (SQLite storage, the only kind on the free plan):
//   Match  one per lobby code (idFromName(code)): the session itself (match.js)
//   Gate   one per caller IP (idFromName("ip:" + ip)): anti-abuse counters (lobbies created, connections opened)
//
// Secrets (the owner loads them with `npx wrangler secret put NAME`; never in this repository):
//   TURN_KEY_ID, TURN_KEY_API_TOKEN   Cloudflare Realtime TURN key
//   TAGTEAM_INGEST_KEY                X-TagTeam-Key of the backend's ingest routes
//   TAGTEAM_BACKEND_URL               BTLeague backend base URL (a secret too, so it is not in the repository)
// Variables (wrangler.toml [vars]):
//   DEV_ALLOW_GUESTS                  "1" = accept token "guest" (test without backend); default "0"
//   FORCE_TURN_ONLY                   "1" = every link relayed whatever the backend says; default "0"
//   LIVE_ROUTE_MIXED                  "1" = send route "mixed" to /ingest/live (the real backend accepts it: "1")
//   DEV_LOBBY_RANKED                  "1" = (tests, part C1) lobby fights reported as ranked; only with a local http backend

import { Match } from "./match.js";
import { newLobbyCode, normCode } from "./util.js";

export { Match };

export const GATE_LIMITS = Object.freeze({
    create: { n: 6, windowMs: 60 * 60_000 },  // lobbies created per IP per hour
    join: { n: 40, windowMs: 10 * 60_000 },   // connections per IP per 10 min (joins, rejoins)
});

function json(body, status = 200) {
    return new Response(JSON.stringify(body), { status, headers: { "content-type": "application/json", "cache-control": "no-store" } });
}

async function gate(env, ip, kind) {
    if (!env.GATE) return { ok: true };
    const stub = env.GATE.get(env.GATE.idFromName(`ip:${ip || "unknown"}`));
    const r = await stub.fetch(`https://gate/hit?kind=${kind}`, { method: "POST" });
    if (r.status === 200) return { ok: true };
    let j = {};
    try { j = await r.json(); } catch { /* */ }
    return { ok: false, retryAfterS: j.retryAfterS ?? 60 };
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
