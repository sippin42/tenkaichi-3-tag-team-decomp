// Short-lived Cloudflare Realtime TURN credentials (same documented API as tools/relay_probe/worker.js, part 263):
//   POST https://rtc.live.cloudflare.com/v1/turn/keys/$TURN_KEY_ID/credentials/generate-ice-servers
//   Authorization: Bearer $TURN_KEY_API_TOKEN, body {"ttl": seconds}  ->  201 {iceServers:[{urls, username, credential}]}
// The secrets are never logged, stored or returned.

const TURN_API = "https://rtc.live.cloudflare.com";
export const TURN_TTL_MIN = 600;
export const TURN_TTL_MAX = 48 * 3600; // the documented maximum

// For local runs only: the API base may point at a mock on this machine; anything else falls back to the real API,
// so a wrong variable can never send the token elsewhere.
export function turnApiBase(env) {
    const b = String(env.TURN_API_BASE ?? "");
    return /^http:\/\/(127\.0\.0\.1|localhost)(:\d{1,5})?$/.test(b) ? b : TURN_API;
}

export function clampTurnTtl(v) {
    const n = Math.floor(Number(v));
    if (!Number.isFinite(n)) return 4 * 3600;
    return Math.min(TURN_TTL_MAX, Math.max(TURN_TTL_MIN, n));
}

export function turnConfigured(env) {
    return Boolean(env.TURN_KEY_ID && env.TURN_KEY_API_TOKEN);
}

// Returns {username, credential, urls, ttl, expiresAt} or {error}. Only UDP TURN urls are passed on (the game speaks
// TURN over UDP only; TCP/TLS stay out of v1 by decision), plus the STUN url if the API gives one.
export async function mintTurn(env, ttl, fetchFn, now = Date.now()) {
    if (!turnConfigured(env)) return { error: "turn_not_configured" };
    const keyId = encodeURIComponent(String(env.TURN_KEY_ID).trim());
    let r;
    try {
        r = await fetchFn(`${turnApiBase(env)}/v1/turn/keys/${keyId}/credentials/generate-ice-servers`, {
            method: "POST",
            headers: { authorization: `Bearer ${String(env.TURN_KEY_API_TOKEN).trim()}`, "content-type": "application/json" },
            body: JSON.stringify({ ttl }),
        });
    } catch {
        return { error: "turn_api_unreachable" };
    }
    if (!r.ok) return { error: r.status === 401 || r.status === 403 ? "turn_key_not_accepted" : "turn_api_error", upstreamStatus: r.status };
    let j;
    try {
        j = await r.json();
    } catch {
        return { error: "turn_api_bad_answer" };
    }
    const servers = Array.isArray(j?.iceServers) ? j.iceServers : [];
    const stun = [];
    for (const s of servers) for (const u of Array.isArray(s.urls) ? s.urls : [s.urls]) if (typeof u === "string" && /^stun:/i.test(u)) stun.push(u);
    for (const s of servers) {
        const all = (Array.isArray(s.urls) ? s.urls : [s.urls]).filter((u) => typeof u === "string");
        const udp = all.filter((u) => /^turn:/i.test(u) && !/transport=tcp/i.test(u));
        if (udp.length && typeof s.username === "string" && typeof s.credential === "string") {
            return { username: s.username, credential: s.credential, urls: udp, stun, ttl, expiresAt: now + ttl * 1000 };
        }
    }
    return { error: "turn_api_no_server" };
}
