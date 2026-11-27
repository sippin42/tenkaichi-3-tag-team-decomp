// Calls from the Worker / Match DO to the BTLeague backend (bto-back, contract: bto-back/TAGTEAM_API.md).
//   TAGTEAM_BACKEND_URL  base URL (https://...; http only for 127.0.0.1/localhost in local runs)
//   TAGTEAM_INGEST_KEY   value of the X-TagTeam-Key header (secret; never logged or returned)
// Retry rule of the contract: retry on network errors, 5xx and 429; never on other 4xx.

export const STATUS_TTL_MS = 30 * 1000;       // short cache of GET /tagteam/public/status
export const STATUS_STALE_MS = 10 * 60 * 1000; // an older copy is still used while the backend is waking up
const TIMEOUT_MS = 20 * 1000;

export const STATUS_DEFAULTS = Object.freeze({ enabled: true, maintenance: false, maintenanceMessage: "", minGameVersion: "0", turnOnly: false });

export function backendBase(env) {
    const b = String(env.TAGTEAM_BACKEND_URL ?? "").trim().replace(/\/+$/, "");
    if (/^https:\/\/[A-Za-z0-9.-]+(:\d{1,5})?(\/[A-Za-z0-9._~\/-]*)?$/.test(b)) return b;
    if (/^http:\/\/(127\.0\.0\.1|localhost)(:\d{1,5})?(\/[A-Za-z0-9._~\/-]*)?$/.test(b)) return b;
    return null;
}

async function call(env, fetchFn, method, path, body, withKey, timeoutMs = TIMEOUT_MS) {
    const base = backendBase(env);
    if (!base) return { status: 0, error: "backend_not_configured" };
    const headers = { accept: "application/json" };
    if (body !== undefined) headers["content-type"] = "application/json";
    if (withKey) {
        // trimmed like the backend trims its own copy (a value pasted into `wrangler secret put` with a trailing
        // newline or space would otherwise never match)
        const key = String(env.TAGTEAM_INGEST_KEY ?? "").trim();
        if (!key) return { status: 0, error: "ingest_key_not_configured" };
        headers["x-tagteam-key"] = key;
    }
    let r;
    try {
        const ac = typeof AbortController === "function" ? new AbortController() : null;
        const timer = ac ? setTimeout(() => ac.abort(), timeoutMs) : null;
        try {
            r = await fetchFn(base + path, { method, headers, body: body === undefined ? undefined : JSON.stringify(body), signal: ac?.signal });
        } finally {
            if (timer) clearTimeout(timer);
        }
    } catch {
        return { status: 0, error: "unreachable" };
    }
    let json = null;
    try { json = await r.json(); } catch { /* not JSON */ }
    return { status: r.status, json };
}

export const retryable = (status) => status === 0 || status === 429 || status >= 500;

// The real backend answers 401 both for a bad X-TagTeam-Key (TtIngestKeyGuard: "Clave de ingesta inválida") and, on
// verify-session, for a token that does not work ("Sesión inválida o revocada"). The body's message is the only
// difference (no `code` field), so a 401 whose message names the ingest key is the Worker's own misconfiguration.
export function keyRejected(r) {
    const msg = r?.json?.message;
    return r?.status === 401 && (typeof msg === "string" ? /ingesta|ingest/i.test(msg) : false);
}

// POST /tagteam/ingest/verify-session {accessToken} -> 200 {accountId, nick, banned, dev} | 401 (TAGTEAM_API.md §2).
// A banned account's sessions are revoked, so a banned player normally gets 401 here (bad_session), not banned:true.
export async function verifySession(env, token, fetchFn) {
    const r = await call(env, fetchFn, "POST", "/tagteam/ingest/verify-session", { accessToken: token }, true);
    if (r.error === "backend_not_configured" || r.error === "ingest_key_not_configured") return { ok: false, retry: false, code: "server_not_configured" };
    if (r.status === 200 && r.json && typeof r.json.accountId === "string" && /^[0-9a-f]{24}$/i.test(r.json.accountId)) {
        const j = r.json;
        return { ok: true, account: { accountId: j.accountId, nick: typeof j.nick === "string" ? j.nick : null, banned: j.banned === true, dev: j.dev === true } };
    }
    if (keyRejected(r)) return { ok: false, retry: false, code: "server_not_configured", status: 401 };
    if (retryable(r.status)) return { ok: false, retry: true, code: "backend_unavailable", status: r.status };
    if (r.status === 404) return { ok: false, retry: false, code: "tagteam_off" };
    return { ok: false, retry: false, code: "bad_session", status: r.status };
}

// GET /tagteam/public/status with a short per-isolate cache. Returns {status, fresh, stale} or {unavailable:true}.
const cache = { at: 0, value: null };
export function _resetStatusCache() { cache.at = 0; cache.value = null; }

export async function getStatus(env, fetchFn, now = Date.now()) {
    if (cache.value && now - cache.at < STATUS_TTL_MS) return { status: cache.value };
    const r = await call(env, fetchFn, "GET", "/tagteam/public/status", undefined, false);
    if (r.status === 200 && r.json && typeof r.json === "object") {
        const j = r.json;
        cache.value = {
            enabled: j.enabled !== false,
            maintenance: j.maintenance === true,
            maintenanceMessage: typeof j.maintenanceMessage === "string" ? j.maintenanceMessage.slice(0, 300) : "",
            minGameVersion: typeof j.minGameVersion === "string" ? j.minGameVersion : "0",
            turnOnly: j.turnOnly === true,
        };
        cache.at = now;
        return { status: cache.value };
    }
    if (r.status === 404) return { status: { ...STATUS_DEFAULTS, enabled: false } }; // module off = Tag Team off (contract)
    if (cache.value && now - cache.at < STATUS_STALE_MS) return { status: cache.value, stale: true };
    return { unavailable: true, status: r.status };
}

// One ingest POST. Returns "done" | "retry" | "drop" (4xx other than 429: the contract says do not retry).
// Exception: 401 = the backend refused the Worker's key (ingest routes have no other 401). That is a configuration
// error on one side (key changed on Render and not yet on the Worker, or the reverse): the reports stay in the outbox
// with growing retries (up to 48 h) instead of being thrown away; they are idempotent, so a late delivery is harmless.
export async function postIngest(env, path, body, fetchFn) {
    return (await postIngestFull(env, path, body, fetchFn)).verdict;
}
// The same, with the answer's JSON when it was delivered (the match ingest answers the fight's Zeni, part C1).
export async function postIngestFull(env, path, body, fetchFn) {
    const r = await call(env, fetchFn, "POST", path, body, true);
    if (r.status >= 200 && r.status < 300) return { verdict: "done", json: r.json };
    if (r.error === "backend_not_configured" || r.error === "ingest_key_not_configured") return { verdict: "retry" };
    if (r.status === 401) return { verdict: "retry" };
    return { verdict: retryable(r.status) ? "retry" : "drop" };
}

// POST /tagteam/ingest/cosmetics/session (TAGTEAM_API.md section 8, part C1): what each account of the session wears
// and really owns, with each file's delivery (URL valid 10 min + the file key). The answer holds keys: the caller keeps
// it in memory only, for the time it takes to pass it on. Short timeout and one retry at most: cosmetics never block a
// fight. Returns {ok:true, json} | {ok:false, code}.
export const COSMETICS_TIMEOUT_MS = 5000;
export const COSMETICS_RETRY_GAP_MS = 1000;
export async function cosmeticsSession(env, body, fetchFn, sleep, attempts = 2, timeoutMs = COSMETICS_TIMEOUT_MS) {
    for (let i = 1; ; i++) {
        const r = await call(env, fetchFn, "POST", "/tagteam/ingest/cosmetics/session", body, true, timeoutMs);
        if (r.status === 200 && r.json && typeof r.json === "object") return { ok: true, json: r.json };
        if (r.error === "backend_not_configured" || r.error === "ingest_key_not_configured") return { ok: false, code: "not_configured" };
        // a key 401 or another 4xx (an older backend without the route: 404) will not change by asking again
        if (!retryable(r.status) || i >= attempts) return { ok: false, code: r.status === 0 ? "unreachable" : `http_${r.status}` };
        await sleep(COSMETICS_RETRY_GAP_MS);
    }
}

// ---------- part W1: matchmaker (contract proposed to B1; TAGTEAM_API.md gets it from B1, PROTOCOL.md section 10) ----------
// POST /tagteam/ingest/mm/profile {accounts:[accountId...]} -> 200 {accounts:[{accountId, ok, nick?, points, rank,
// rankedPlayedSeason, banned, dev, cooldownUntil, history?:{opponents:[...], partners:[...]}}]} (an array, or an object
// keyed by accountId: both are read). Short timeout: the search waits for it. Returns {ok:true, byId:Map} | {ok:false, code}.
export const MM_PROFILE_TIMEOUT_MS = 8000;
const ISO_OR_NULL = (v) => (v === null || v === undefined ? null : Number.isFinite(Date.parse(v)) ? Date.parse(v) : null);
export async function mmProfile(env, accountIds, fetchFn, timeoutMs = MM_PROFILE_TIMEOUT_MS) {
    const r = await call(env, fetchFn, "POST", "/tagteam/ingest/mm/profile", { accounts: accountIds }, true, timeoutMs);
    if (r.error === "backend_not_configured" || r.error === "ingest_key_not_configured") return { ok: false, code: "not_configured" };
    if (r.status !== 200 || !r.json || typeof r.json !== "object") return { ok: false, code: r.status === 0 ? "unreachable" : `http_${r.status}` };
    const list = Array.isArray(r.json.accounts) ? r.json.accounts : Array.isArray(r.json) ? r.json
        : r.json.accounts && typeof r.json.accounts === "object" ? Object.entries(r.json.accounts).map(([k, v]) => ({ accountId: k, ...v })) : [];
    const byId = new Map();
    for (const a of list) {
        if (!a || typeof a.accountId !== "string" || !/^[0-9a-f]{24}$/i.test(a.accountId)) continue;
        const hist = (x) => (Array.isArray(x) ? x.filter((e) => e && typeof e === "object").slice(0, 10) : []);
        byId.set(a.accountId.toLowerCase(), {
            ok: a.ok !== false,
            nick: typeof a.nick === "string" ? a.nick.slice(0, 32) : null,
            points: Number.isFinite(a.points) ? Math.max(0, Math.round(a.points)) : null,
            rank: typeof a.rank === "string" && /^[ZSABCD]$/.test(a.rank) ? a.rank : null,
            rankedPlayedSeason: Number.isInteger(a.rankedPlayedSeason) ? a.rankedPlayedSeason : 0,
            banned: a.banned === true,
            dev: a.dev === true,
            cooldownUntil: ISO_OR_NULL(a.cooldownUntil),
            // B8 (bto-back 51afbe6): recentOpponents / recentMates; the first proposal: history {opponents, partners}
            history: Array.isArray(a.recentOpponents) || Array.isArray(a.recentMates) ? { opponents: hist(a.recentOpponents), partners: hist(a.recentMates) }
                : a.history && typeof a.history === "object" ? { opponents: hist(a.history.opponents), partners: hist(a.history.partners) } : null,
        });
    }
    return { ok: true, byId };
}

// GET /tagteam/ingest/mm/config (X-TagTeam-Key) -> {matchmaking:{...}} or the block itself. A short per-isolate cache;
// a 404 (backend without the route) or no answer = the approved defaults (mm.js MM_DEFAULTS), with "fromBackend":false.
const mmCfgCache = { at: 0, value: null };
export function _resetMmConfigCache() { mmCfgCache.at = 0; mmCfgCache.value = null; }
export const MM_CONFIG_TTL_MS = 60 * 1000;
export async function mmConfigRaw(env, fetchFn, now = Date.now()) {
    if (mmCfgCache.value && now - mmCfgCache.at < MM_CONFIG_TTL_MS) return mmCfgCache.value;
    const r = await call(env, fetchFn, "GET", "/tagteam/ingest/mm/config", undefined, true, 8000);
    if (r.status === 200 && r.json && typeof r.json === "object") {
        mmCfgCache.value = { json: r.json, fromBackend: true };
        mmCfgCache.at = now;
        return mmCfgCache.value;
    }
    if (mmCfgCache.value?.fromBackend) { mmCfgCache.at = now; return mmCfgCache.value; } // keep the last good copy while the backend is away
    mmCfgCache.value = { json: null, fromBackend: false }; // defaults, asked again in 60 s (not on every hello)
    mmCfgCache.at = now;
    return mmCfgCache.value;
}

// ---------- part W1b: invitation to a group by nick (contract asked of B1: PROTOCOL.md section 11) ----------
// POST /tagteam/ingest/friends/invite-check {fromAccountId, nick} -> 200
//   {ok:true, accountId, nick, friends, blocked}   the nick is an account that can be invited by fromAccountId
//   {ok:false}                                     no such nick, banned, or anything else: never says which
// "blocked" = one of the two blocked the other. The answer never reaches a client: the Hub answers the inviter the same
// way whatever it says. Returns {ok:true, found:false} | {ok:true, found:true, accountId, nick, friends, blocked} |
// {ok:false, code:"no_route"|"unavailable"}.
export async function inviteCheck(env, fromAccountId, nick, fetchFn, timeoutMs = 8000) {
    const r = await call(env, fetchFn, "POST", "/tagteam/ingest/friends/invite-check", { fromAccountId, nick }, true, timeoutMs);
    if (r.status === 404) return { ok: false, code: "no_route" };
    if (r.status !== 200 || !r.json || typeof r.json !== "object") return { ok: false, code: "unavailable" };
    const j = r.json;
    if (j.ok !== true || typeof j.accountId !== "string" || !/^[0-9a-f]{24}$/i.test(j.accountId)) return { ok: true, found: false };
    return { ok: true, found: true, accountId: j.accountId.toLowerCase(), nick: typeof j.nick === "string" ? j.nick.slice(0, 32) : null, friends: j.friends === true, blocked: j.blocked === true };
}
