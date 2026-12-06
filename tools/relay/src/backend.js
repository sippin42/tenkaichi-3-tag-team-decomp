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

// (part antitrampas14, A10) key rotation: TAGTEAM_INGEST_KEY (the new one) and, only during a rotation,
// TAGTEAM_INGEST_KEY_PREV (the old one). A request the backend refuses for its key (401 naming the ingest key) is sent
// once more with the other key; the key that worked is remembered by this isolate for 10 minutes, so the Worker and the
// backend can be changed in either order without losing a report (TAGTEAM_API.md section 13.7).
const keyMemo = { prev: false, at: 0 };
export function _resetKeyMemo() { keyMemo.prev = false; keyMemo.at = 0; }
const KEY_MEMO_MS = 10 * 60_000;

async function call(env, fetchFn, method, path, body, withKey, timeoutMs = TIMEOUT_MS) {
    if (!withKey) return callOnce(env, fetchFn, method, path, body, null, timeoutMs);
    // trimmed like the backend trims its own copy (a value pasted into `wrangler secret put` with a trailing newline or
    // space would otherwise never match)
    const now = String(env.TAGTEAM_INGEST_KEY ?? "").trim(), prev = String(env.TAGTEAM_INGEST_KEY_PREV ?? "").trim();
    if (!now) return backendBase(env) ? { status: 0, error: "ingest_key_not_configured" } : { status: 0, error: "backend_not_configured" };
    const usePrevFirst = prev && keyMemo.prev && Date.now() - keyMemo.at < KEY_MEMO_MS;
    const first = usePrevFirst ? prev : now, second = prev ? (usePrevFirst ? now : prev) : null;
    const r = await callOnce(env, fetchFn, method, path, body, first, timeoutMs);
    if (!second || !keyRejected(r)) return r;
    const r2 = await callOnce(env, fetchFn, method, path, body, second, timeoutMs);
    if (!keyRejected(r2) && r2.status !== 0) { keyMemo.prev = second === prev; keyMemo.at = Date.now(); }
    return r2;
}

async function callOnce(env, fetchFn, method, path, body, key, timeoutMs) {
    const base = backendBase(env);
    if (!base) return { status: 0, error: "backend_not_configured" };
    const headers = { accept: "application/json" };
    if (body !== undefined) headers["content-type"] = "application/json";
    if (key) headers["x-tagteam-key"] = key;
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
// (part antitrampas14, A7) pc = the game's hashed PC id (64 hex), only to a backend that announced integrity (v >= 1):
// it links it to the account and answers banned:true for a PC banned by the admin.
export async function verifySession(env, token, fetchFn, pc = null) {
    const body = { accessToken: token, ...(typeof pc === "string" && /^[0-9a-f]{64}$/.test(pc) ? { pc } : {}) };
    const r = await call(env, fetchFn, "POST", "/tagteam/ingest/verify-session", body, true);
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

// ---------- part C-T: rules of the end-of-match awards (TAGTEAM_API.md section 11, PROTOCOL.md section 13) ----------
// GET /tagteam/public/tags -> {version, baseSec, minSec, scaleFloorSec, maxPerPlayer, tags:[{id, rarity, need, scale,
// all:[[key, op, n]], show, family}]}. Read with a 60 s per-isolate cache; the answer is checked and turned into the
// compact form that goes in "start" (tagsWire). When the backend does not answer (or answers something unusable), the
// last good table is used however old it is; with none, there are no rules (start goes without "tags", the ingest without
// tagsVersion): the awards never stop a session. A failed read is not repeated for 60 s (one request per minute per
// isolate at most, whatever the number of sessions starting). Short timeout: the start of a session waits for it.
export const TAGS_TTL_MS = 60 * 1000;
export const TAGS_TIMEOUT_MS = 5000;
// The game reads each relay message with a fixed table of JSON tokens (net_relay4.c JTOKS: 768 for the WHOLE message
// until part T4, 4096 since); a "start" without rules uses ~200-330 of them. The rules travel compact (one array per
// award) and never above this. (part menus12, L) Raised so the largest table the panel allows fits (40 awards of 4
// conditions, every name 24 letters: 773 tokens / 10 655 bytes, test/tags.test.mjs); the game keeps up to 16 383 bytes
// of it (net_relay4.c R.tags) and reads it with Bt3Tags_ParseWire. Only copies that declare caps "tags" get it, and the
// games that declare it have JTOKS 4096.
export const TAGS_WIRE_MAX_TOKENS = 800;
export const TAGS_WIRE_MAX_BYTES = 12288;
const TAG_ID_RE = /^[a-z][a-z0-9_]{1,23}$/;
const TAG_KEY_RE = /^[a-z][a-z0-9_]{0,23}$/;
const TAG_OPS = new Set([">=", "<=", "<"]);
const intIn = (x, lo, hi) => Number.isSafeInteger(x) && x >= lo && x <= hi;

// JSON tokens as the game's reader counts them: every value and every object key is one.
export function jsonTokens(v) {
    if (v === null || typeof v !== "object") return 1;
    if (Array.isArray(v)) return 1 + v.reduce((a, x) => a + jsonTokens(x), 0);
    return 1 + Object.values(v).reduce((a, x) => a + 1 + jsonTokens(x), 0);
}

// The backend's table -> the compact form of "start" (PROTOCOL.md 13), or null when the table is not usable. Nothing is
// lost: {v: version, b: baseSec, m: minSec, f: scaleFloorSec, x: maxPerPlayer, t: [[id, rarity, need, scale 1|0, show,
// family ("" = none), key, op, n, key, op, n, ...] ...]} in the backend's order.
export function tagsWire(j) {
    if (!j || typeof j !== "object" || Array.isArray(j)) return null;
    if (!intIn(j.version, 1, 1e9) || !intIn(j.baseSec, 30, 3600) || !intIn(j.minSec, 0, j.baseSec)
        || !intIn(j.scaleFloorSec, j.minSec, j.baseSec) || !intIn(j.maxPerPlayer, 1, 5)) return null;
    if (!Array.isArray(j.tags) || j.tags.length < 1 || j.tags.length > 40) return null;
    const t = [];
    for (const x of j.tags) {
        if (!x || typeof x !== "object" || Array.isArray(x)) return null;
        if (typeof x.id !== "string" || !TAG_ID_RE.test(x.id) || !intIn(x.rarity, 1, 10000) || !intIn(x.need, 1, 9)
            || typeof x.scale !== "boolean" || typeof x.show !== "string" || !TAG_KEY_RE.test(x.show)) return null;
        const fam = x.family ?? null;
        if (fam !== null && (typeof fam !== "string" || !TAG_KEY_RE.test(fam))) return null;
        if (!Array.isArray(x.all) || x.all.length < 1 || x.all.length > 4) return null;
        const row = [x.id, x.rarity, x.need, x.scale ? 1 : 0, x.show, fam ?? ""];
        for (const c of x.all) {
            if (!Array.isArray(c) || c.length !== 3 || typeof c[0] !== "string" || !TAG_KEY_RE.test(c[0]) || !TAG_OPS.has(c[1]) || !intIn(c[2], 0, 1e9)) return null;
            row.push(c[0], c[1], c[2]);
        }
        t.push(row);
    }
    const w = { v: j.version, b: j.baseSec, m: j.minSec, f: j.scaleFloorSec, x: j.maxPerPlayer, t };
    if (jsonTokens(w) > TAGS_WIRE_MAX_TOKENS || JSON.stringify(w).length > TAGS_WIRE_MAX_BYTES) return null;
    return w;
}

const tagsCache = { at: 0, value: null, failedAt: 0 };
export function _resetTagsCache() { tagsCache.at = 0; tagsCache.value = null; tagsCache.failedAt = 0; }

// -> the compact table ({v, ...}) or null. `stale` when it is an old copy kept while the backend is away.
export async function getTags(env, fetchFn, now = Date.now()) {
    if (tagsCache.value && now - tagsCache.at < TAGS_TTL_MS) return { tags: tagsCache.value };
    if (tagsCache.failedAt && now - tagsCache.failedAt < TAGS_TTL_MS) return { tags: tagsCache.value, stale: tagsCache.value !== null };
    const r = await call(env, fetchFn, "GET", "/tagteam/public/tags", undefined, false, TAGS_TIMEOUT_MS);
    const w = r.status === 200 ? tagsWire(r.json) : null;
    if (w) {
        tagsCache.value = w;
        tagsCache.at = now;
        tagsCache.failedAt = 0;
        return { tags: w };
    }
    tagsCache.failedAt = now;
    return { tags: tagsCache.value, stale: tagsCache.value !== null };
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
            // (part rachajuego13) the ranked win streak (racha13, TAGTEAM_API.md section 12); absent on an older backend
            winStreak: Number.isInteger(a.winStreak) && a.winStreak >= 0 ? a.winStreak : null,
            winStreakMult: typeof a.winStreakMult === "number" && Number.isFinite(a.winStreakMult) && a.winStreakMult >= 1 ? a.winStreakMult : null,
            // B8 (bto-back 51afbe6): recentOpponents / recentMates; the first proposal: history {opponents, partners}
            history: Array.isArray(a.recentOpponents) || Array.isArray(a.recentMates) ? { opponents: hist(a.recentOpponents), partners: hist(a.recentMates) }
                : a.history && typeof a.history === "object" ? { opponents: hist(a.history.opponents), partners: hist(a.history.partners) } : null,
        });
    }
    return { ok: true, byId };
}

// (part antitrampas14) the backend's integrity block of GET /ingest/mm/config (TAGTEAM_API.md section 13.1), or null when the
// backend has none (an older one: then the Worker does exactly what it did before, and never sends the new fields).
const BUILD_RE = /^[0-9a-f]{7,40}$/, FPX_RE = /^[0-9a-f]{8,64}$/;
export function readIntegrity(x) {
    if (!x || typeof x !== "object" || Array.isArray(x) || !Number.isInteger(x.v) || x.v < 1) return null;
    const rb = x.rankedBuilds && typeof x.rankedBuilds === "object" ? x.rankedBuilds : {};
    const list = (a, re) => (Array.isArray(a) ? a.filter((s) => typeof s === "string" && re.test(s.toLowerCase())).map((s) => s.toLowerCase()).slice(0, 50) : []);
    return {
        v: x.v,
        majority: x.majority === true,
        waitBoth: x.resultWaitBothTeams === true,
        pcLink: x.pcLink === true,
        rankedBuilds: { enabled: rb.enabled === true, builds: list(rb.builds, BUILD_RE), fps: list(rb.fps, FPX_RE) },
    };
}
// The integrity block as this isolate last read it (cached with the rest of GET /ingest/mm/config, 60 s). null = an older
// backend / no answer.
export async function integrityConfig(env, fetchFn, now = Date.now()) {
    if (backendBase(env) === null) return null;
    const raw = await mmConfigRaw(env, fetchFn, now);
    return raw.fromBackend ? readIntegrity(raw.json?.integrity) : null;
}
// (part tv15) the backend's TV block of GET /ingest/mm/config ({v, enabled}, TAGTEAM_API.md section 14), or null when the
// backend has none (an older one refuses tvInputs with 400: then the Worker never sends it).
export function readTv(x) {
    if (!x || typeof x !== "object" || Array.isArray(x) || !Number.isInteger(x.v) || x.v < 1) return null;
    return { v: x.v, enabled: x.enabled === true };
}
export async function tvConfig(env, fetchFn, now = Date.now()) {
    if (backendBase(env) === null) return null;
    const raw = await mmConfigRaw(env, fetchFn, now);
    return raw.fromBackend ? readTv(raw.json?.tv) : null;
}
// (A6) may a copy with this build / disc fingerprint play ranked? Switch off or empty lists = yes (as before). A build is
// accepted when one of the listed commits is a prefix of it (or it of one, both 7+ hex); a copy with no build (an older
// game) is refused when the commit list is in use.
export function rankedBuildOk(ic, build, fp) {
    const rb = ic?.rankedBuilds;
    if (!rb || !rb.enabled) return true;
    const b = String(build ?? "").toLowerCase(), f = String(fp ?? "").toLowerCase();
    if (rb.builds.length && !(b.length >= 7 && rb.builds.some((x) => b.startsWith(x) || x.startsWith(b)))) return false;
    if (rb.fps.length && !rb.fps.includes(f)) return false;
    return true;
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

// ---------- (part chat13) the chat's grave words: GET /tagteam/ingest/chat-filter (X-TagTeam-Key) ----------
// -> {severe:["word", ...]} = the nick filter's effective "severe" words of every language (the defaults plus the owner's
// changes in the panel; TAGTEAM_API.md section 10b). Per-isolate cache of 10 min; the last good copy is kept (up to 24 h)
// while the backend is away; a failure is asked again 60 s later at the soonest (never once per line); the calls that
// arrive while one is under way share it. Returns the word list (possibly empty) or null (never got one).
export const CHAT_FILTER_TTL_MS = 10 * 60_000;
export const CHAT_FILTER_STALE_MS = 24 * 3600_000;
export const CHAT_FILTER_RETRY_MS = 60_000;
export const CHAT_FILTER_TIMEOUT_MS = 5000;
const chatFilterCache = { at: 0, value: null, failedAt: 0, pending: null };
export function _resetChatFilterCache() { chatFilterCache.at = 0; chatFilterCache.value = null; chatFilterCache.failedAt = 0; chatFilterCache.pending = null; }
export async function getChatFilter(env, fetchFn, now = Date.now()) {
    const c = chatFilterCache;
    const usable = c.value && now - c.at < CHAT_FILTER_STALE_MS ? c.value : null;
    if (c.value && now - c.at < CHAT_FILTER_TTL_MS) return c.value;
    if (c.failedAt && now - c.failedAt < CHAT_FILTER_RETRY_MS) return usable;
    if (backendBase(env) === null) return null;
    if (!c.pending) {
        c.pending = (async () => {
            const r = await call(env, fetchFn, "GET", "/tagteam/ingest/chat-filter", undefined, true, CHAT_FILTER_TIMEOUT_MS);
            const w = r.status === 200 && Array.isArray(r.json?.severe) ? r.json.severe.filter((x) => typeof x === "string" && /^[a-z]{3,32}$/.test(x)).slice(0, 5000) : null;
            if (w) { c.value = w; c.at = now; c.failedAt = 0; } else c.failedAt = now;
        })().finally(() => { c.pending = null; });
    }
    await c.pending;
    return c.value && now - c.at < CHAT_FILTER_STALE_MS ? c.value : null;
}
export function chatFilterVersion() { return chatFilterCache.at; } // (changes when a new list came: the compiled copy is redone)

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

// (part friends) the friends of an account (their ids), for the Hub's presence: {ok, friends:[id]} / {ok:false, code}
export async function friendsOf(env, accountId, fetchFn, timeoutMs = 8000) {
    const r = await call(env, fetchFn, "POST", "/tagteam/ingest/friends/of", { accountId }, true, timeoutMs);
    if (r.status === 404) return { ok: false, code: "no_route" };
    if (r.status !== 200 || !r.json || r.json.ok !== true || !Array.isArray(r.json.friends)) return { ok: false, code: "unavailable" };
    return { ok: true, friends: r.json.friends.filter((x) => typeof x === "string" && /^[0-9a-f]{24}$/i.test(x)).slice(0, 200).map((x) => x.toLowerCase()) };
}

// (part friends) what links `accountId` and `nick` now (after a friend action of accountId): the Hub tells the other one
export async function friendsRelation(env, accountId, nick, fetchFn, timeoutMs = 8000) {
    const r = await call(env, fetchFn, "POST", "/tagteam/ingest/friends/relation", { accountId, nick }, true, timeoutMs);
    if (r.status === 404) return { ok: false, code: "no_route" };
    if (r.status !== 200 || !r.json || typeof r.json !== "object") return { ok: false, code: "unavailable" };
    const j = r.json;
    if (j.ok !== true || typeof j.accountId !== "string" || !/^[0-9a-f]{24}$/i.test(j.accountId)) return { ok: true, found: false };
    return { ok: true, found: true, accountId: j.accountId.toLowerCase(), friends: j.friends === true, pendingToThem: j.pendingToThem === true, pendingToMe: j.pendingToMe === true };
}

// (part puntos15) POST /tagteam/ingest/surrender-preview {mode, accountId, players:[{accountId, team}], sessionId?,
// fightIndex?} -> 200 {applied, accountId, pointsBefore, pointsDelta, pointsAfter} | {applied:false, reason}: what the
// surrendering player will lose (TAGTEAM_API.md section 2). One call, short timeout, no retry. {ok:true, json} | {ok:false, code}
export async function previewSurrender(env, body, fetchFn, timeoutMs = 2500) {
    const r = await call(env, fetchFn, "POST", "/tagteam/ingest/surrender-preview", body, true, timeoutMs);
    if (r.status === 404) return { ok: false, code: "no_route" };
    if (r.status !== 200 || !r.json || typeof r.json !== "object") return { ok: false, code: r.status === 0 ? "unreachable" : `http_${r.status}` };
    return { ok: true, json: r.json };
}
