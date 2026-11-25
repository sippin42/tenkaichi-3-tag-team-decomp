// Relay probe Worker (Tag Team part 263, R0). Tiny on purpose: it only exists to MEASURE.
//
//   GET  /              -> short text
//   GET  /info          -> {colo, country, clientTcpRtt, httpProtocol}: the Cloudflare location (PoP) that served the
//                          caller and the caller's country, from request.cf
//   GET  /echo          -> {t, colo}: tiny, never cached; the probe times many of these (HTTP RTT to the PoP)
//   POST /turn          -> {username, credential, ttl, urls}: SHORT-LIVED credentials for Cloudflare Realtime TURN
//                          (header x-probe-key required). Made with the documented API
//                          POST https://rtc.live.cloudflare.com/v1/turn/keys/$TURN_KEY_ID/credentials/generate-ice-servers
//                          (Authorization: Bearer $TURN_KEY_API_TOKEN, body {"ttl": seconds}).
//   GET/PUT/DELETE /room/<CODE>/<A|B>  (x-probe-key required) -> pairing of two PCs by a 5-character room code: each
//                          side leaves its relayed address (and, only with --direct, its direct candidates) and reads
//                          the other's. Held by a Durable Object (a Worker alone keeps no state between requests and
//                          the two players reach different PoPs); wiped 20 minutes after creation or when A leaves.
//
// Secrets (set by the account owner with `npx wrangler secret put ...`, never in this file):
//   TURN_KEY_ID, TURN_KEY_API_TOKEN  - the TURN key (names as in the Cloudflare docs)
//   PROBE_KEY                        - a password of the owner's choice shared only with the friend running the probe,
//                                      so strangers cannot mint TURN credentials on the account
// This code never logs, stores or returns TURN_KEY_ID, TURN_KEY_API_TOKEN or PROBE_KEY.

const TURN_API = "https://rtc.live.cloudflare.com";
const TTL_DEFAULT = 600; // seconds
const TTL_MIN = 60;
const TTL_MAX = 900;
const ROOM_LIFE_MS = 20 * 60 * 1000;
const ROOM_BODY_MAX = 4096;

function reply(body, status = 200) {
    return new Response(JSON.stringify(body), {
        status,
        headers: { "content-type": "application/json", "cache-control": "no-store" },
    });
}

// For local tests only: the TURN API base may point at a mock on the same machine. Anything else is ignored and the
// official API is used, so a wrong variable can never send the token elsewhere.
export function turnApiBase(env) {
    const b = String(env.TURN_API_BASE ?? "");
    return /^http:\/\/(127\.0\.0\.1|localhost)(:\d{1,5})?$/.test(b) ? b : TURN_API;
}

async function sha256(s) {
    return new Uint8Array(await crypto.subtle.digest("SHA-256", new TextEncoder().encode(String(s))));
}

// Constant-time comparison of the given probe key with the secret (both hashed first: equal lengths).
export async function keyOk(env, given) {
    if (!env.PROBE_KEY || typeof given !== "string" || given.length === 0) return false;
    const a = await sha256(env.PROBE_KEY), b = await sha256(given);
    let d = 0;
    for (let i = 0; i < a.length; i++) d |= a[i] ^ b[i];
    return d === 0;
}

export function clampTtl(v) {
    const n = Math.floor(Number(v));
    if (!Number.isFinite(n)) return TTL_DEFAULT;
    return Math.min(TTL_MAX, Math.max(TTL_MIN, n));
}

// Short-lived TURN credentials. Returns [body, status]. Upstream error bodies are not passed on.
export async function mintTurn(env, ttl, fetchFn = fetch) {
    if (!env.TURN_KEY_ID || !env.TURN_KEY_API_TOKEN) {
        return [{ error: "TURN key not configured", missing: !env.TURN_KEY_ID ? "TURN_KEY_ID" : "TURN_KEY_API_TOKEN" }, 503];
    }
    const keyId = encodeURIComponent(String(env.TURN_KEY_ID).trim());
    let r;
    try {
        r = await fetchFn(`${turnApiBase(env)}/v1/turn/keys/${keyId}/credentials/generate-ice-servers`, {
            method: "POST",
            headers: { authorization: `Bearer ${String(env.TURN_KEY_API_TOKEN).trim()}`, "content-type": "application/json" },
            body: JSON.stringify({ ttl }),
        });
    } catch {
        return [{ error: "TURN API unreachable" }, 502];
    }
    if (!r.ok) {
        const hint = r.status === 401 || r.status === 403 ? "key ID or API token not accepted" : r.status === 404 ? "key ID not found" : "TURN API error";
        return [{ error: hint, upstreamStatus: r.status }, 502];
    }
    let j;
    try {
        j = await r.json();
    } catch {
        return [{ error: "TURN API answer not JSON", upstreamStatus: r.status }, 502];
    }
    const servers = Array.isArray(j?.iceServers) ? j.iceServers : [];
    for (const s of servers) {
        const urls = (Array.isArray(s.urls) ? s.urls : [s.urls]).filter((u) => typeof u === "string" && /^turns?:/i.test(u));
        if (urls.length && typeof s.username === "string" && typeof s.credential === "string") {
            return [{ username: s.username, credential: s.credential, ttl, urls, upstreamStatus: r.status }, 200];
        }
    }
    return [{ error: "TURN API answer had no TURN server", upstreamStatus: r.status }, 502];
}

export function cfInfo(request) {
    const cf = request.cf ?? {};
    return {
        colo: cf.colo ?? null,
        country: cf.country ?? null,
        clientTcpRtt: cf.clientTcpRtt ?? null,
        httpProtocol: cf.httpProtocol ?? null,
    };
}

export const ROOM_RE = /^[A-Z0-9]{5}$/;

export default {
    async fetch(request, env) {
        const url = new URL(request.url);
        const path = url.pathname.replace(/\/+$/, "") || "/";
        const m = request.method;

        if (path === "/" && m === "GET") {
            return new Response("relay probe (Tag Team R0): /info /echo /turn /room\n", { headers: { "cache-control": "no-store" } });
        }
        if (path === "/info" && m === "GET") {
            return reply({ ...cfInfo(request), time: Date.now() });
        }
        if (path === "/echo" && m === "GET") {
            return reply({ t: Date.now(), colo: request.cf?.colo ?? null });
        }

        const needsKey = path === "/turn" || path.startsWith("/room/");
        if (!needsKey) return reply({ error: "not found" }, 404);
        if (!env.PROBE_KEY) return reply({ error: "PROBE_KEY not configured" }, 503);
        if (!(await keyOk(env, request.headers.get("x-probe-key") ?? ""))) return reply({ error: "wrong probe key" }, 403);

        if (path === "/turn" && m === "POST") {
            let body = {};
            try { body = await request.json(); } catch { /* empty body: defaults */ }
            const [out, status] = await mintTurn(env, clampTtl(body?.ttl ?? TTL_DEFAULT));
            return reply(out, status);
        }

        const rm = /^\/room\/([A-Za-z0-9]{5})(?:\/([AB]))?$/.exec(path);
        if (rm) {
            if (!env.ROOM) return reply({ error: "ROOM binding missing" }, 500);
            const code = rm[1].toUpperCase();
            const stub = env.ROOM.get(env.ROOM.idFromName(code));
            const inner = new URL(`https://room/${rm[2] ?? ""}`);
            const init = { method: m, headers: { "content-type": "application/json" } };
            if (m === "PUT") {
                const text = await request.text();
                if (text.length > ROOM_BODY_MAX) return reply({ error: "too big" }, 413);
                init.body = text;
            }
            return stub.fetch(inner.toString(), init);
        }
        return reply({ error: "not found" }, 404);
    },
};

// The pairing room. Stores at most two small JSON records ("A" and "B") for 20 minutes.
export class Room {
    constructor(ctx, env) {
        this.ctx = ctx;
        this.storage = ctx.storage;
    }

    async fresh() {
        const created = await this.storage.get("created");
        const now = Date.now();
        if (!created || now - created > ROOM_LIFE_MS) {
            await this.storage.deleteAll();
            await this.storage.put("created", now);
            return now;
        }
        return created;
    }

    async fetch(request) {
        const url = new URL(request.url);
        const role = url.pathname.replace(/^\//, "");
        const created = await this.fresh();
        if (request.method === "PUT" && (role === "A" || role === "B")) {
            let rec;
            try { rec = JSON.parse(await request.text()); } catch { return reply({ error: "bad json" }, 400); }
            if (!rec || typeof rec !== "object" || Array.isArray(rec)) return reply({ error: "bad record" }, 400);
            await this.storage.put(role, { ...rec, at: Date.now() });
            return reply({ ok: true });
        }
        if (request.method === "GET") {
            const [a, b] = [await this.storage.get("A"), await this.storage.get("B")];
            return reply({ A: a ?? null, B: b ?? null, expiresInS: Math.max(0, Math.round((created + ROOM_LIFE_MS - Date.now()) / 1000)) });
        }
        if (request.method === "DELETE") {
            await this.storage.deleteAll();
            return reply({ ok: true });
        }
        return reply({ error: "bad request" }, 400);
    }
}
