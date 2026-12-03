// Small helpers shared by the Worker and the Match Durable Object (Tag Team part 273, D2).

// Lobby codes: 5 characters from an alphabet without look-alikes (no 0/O, 1/I/L). 31^5 = 28.6 million codes.
export const CODE_ALPHABET = "ABCDEFGHJKMNPQRSTUVWXYZ23456789";
export const CODE_RE = /^[ABCDEFGHJKMNPQRSTUVWXYZ23456789]{5}$/;

export function randomBytes(n) {
    const b = new Uint8Array(n);
    crypto.getRandomValues(b);
    return b;
}

export function hex(bytes) {
    return Array.from(bytes, (x) => x.toString(16).padStart(2, "0")).join("");
}

// Uniform code (rejection sampling: 31 does not divide 256).
export function newLobbyCode() {
    let out = "";
    while (out.length < 5) {
        for (const x of randomBytes(8)) {
            if (x < 248 && out.length < 5) out += CODE_ALPHABET[x % 31];
        }
    }
    return out;
}

// Normalises what a player typed: upper case, spaces and dashes removed. Returns null when it is not a valid code.
export function normCode(s) {
    const c = String(s ?? "").toUpperCase().replace(/[\s-]/g, "");
    return CODE_RE.test(c) ? c : null;
}

// Short random id for the session ("cf-" + 12 base32 characters): matchId of fight n = `${sessionId}-${n}`.
export function newSessionId() {
    let s = "cf-";
    const a = "abcdefghijklmnopqrstuvwxyz234567";
    for (const x of randomBytes(12)) s += a[x & 31];
    return s;
}

export const VERSION_RE = /^[0-9A-Za-z._-]{1,32}$/;
export const FP_RE = /^[0-9a-fA-F]{16,128}$/;
// (part rachajuego13) game.build of a hello: the git commit the program was built from (7..40 hex, lower case), the
// same on every platform. Optional: an older game sends none ("" here), and every "" is the same build (as before).
export const BUILD_RE = /^[0-9a-f]{7,40}$/;
export function buildOf(g) {
    const b = String(g?.build ?? "").toLowerCase();
    return BUILD_RE.test(b) ? b : "";
}

// (part rachajuego13) a win streak as the backend gives it (TAGTEAM_API.md section 12): {n: winStreak, m: winStreakMult
// in hundredths (105 = x1.05; 100 = nothing shown)}, or null when the profile does not have it (an older backend).
export function streakOf(p) {
    if (!p || !Number.isInteger(p.winStreak) || p.winStreak < 0) return null;
    const m = typeof p.winStreakMult === "number" && Number.isFinite(p.winStreakMult) ? Math.round(p.winStreakMult * 100) : 100;
    return { n: Math.min(p.winStreak, 100000), m: Math.max(100, Math.min(m, 1000)) };
}

// "0.1.10" > "0.1.9"; non-numeric parts compare as text. Returns -1, 0, 1.
export function cmpVersion(a, b) {
    const pa = String(a).split(/[.\-_]/), pb = String(b).split(/[.\-_]/);
    for (let i = 0; i < Math.max(pa.length, pb.length); i++) {
        const x = pa[i] ?? "0", y = pb[i] ?? "0";
        const nx = /^\d+$/.test(x) ? Number(x) : NaN, ny = /^\d+$/.test(y) ? Number(y) : NaN;
        if (!Number.isNaN(nx) && !Number.isNaN(ny)) {
            if (nx !== ny) return nx < ny ? -1 : 1;
        } else if (x !== y) {
            return x < y ? -1 : 1;
        }
    }
    return 0;
}

// "a.b.c.d:port", IPv4 only (the game is IPv4 only). Returns {ip, port, priv} or null.
export function parseAddr(s) {
    const m = /^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3}):(\d{1,5})$/.exec(String(s ?? ""));
    if (!m) return null;
    const o = m.slice(1, 5).map(Number);
    const port = Number(m[5]);
    if (o.some((x) => x > 255) || port < 1 || port > 65535) return null;
    if (o[0] === 0 || o[0] >= 224 || o[0] === 127) return null; // unspecified, multicast/reserved, loopback
    const priv = o[0] === 10 || (o[0] === 172 && o[1] >= 16 && o[1] <= 31) || (o[0] === 192 && o[1] === 168) ||
        (o[0] === 169 && o[1] === 254) || (o[0] === 100 && o[1] >= 64 && o[1] <= 127);
    return { ip: o.join("."), port, priv };
}

// JSON with sorted keys: two copies that send the same result in a different key order compare equal.
export function canonical(v) {
    if (v === null || typeof v !== "object") return JSON.stringify(v);
    if (Array.isArray(v)) return "[" + v.map(canonical).join(",") + "]";
    return "{" + Object.keys(v).sort().map((k) => JSON.stringify(k) + ":" + canonical(v[k])).join(",") + "}";
}

export async function sha256hex(s) {
    return hex(new Uint8Array(await crypto.subtle.digest("SHA-256", new TextEncoder().encode(String(s)))));
}

// Constant-time comparison of two strings (hashed first: equal lengths).
export async function sameSecret(a, b) {
    if (typeof a !== "string" || typeof b !== "string" || !a || !b) return false;
    const x = await sha256hex(a), y = await sha256hex(b);
    let d = 0;
    for (let i = 0; i < x.length; i++) d |= x.charCodeAt(i) ^ y.charCodeAt(i);
    return d === 0;
}

export const isInt = (v, lo, hi) => Number.isInteger(v) && v >= lo && v <= hi;
export const isNum = (v, lo, hi) => typeof v === "number" && Number.isFinite(v) && v >= lo && v <= hi;

export function percentile(arr, p) {
    const a = arr.filter((x) => Number.isFinite(x)).sort((x, y) => x - y);
    if (!a.length) return null;
    return a[Math.min(a.length - 1, Math.floor(p * a.length))];
}

// ---------- (part menus12) players without an account (guests) in the Lobby and Quick Match ----------
// The owner (2026-11-29): "lobby y quickmatch, los que no tengan cuenta lo unico que pueden hacer es eso". GUESTS
// ("1" by default in wrangler.toml; "0" turns guests off at once: "guests_disabled") with a real backend; without one only
// the old test switch DEV_ALLOW_GUESTS takes them (as before: no backend at all).
export const guestsAllowed = (env, backendOn) =>
    String(env.DEV_ALLOW_GUESTS ?? "") === "1" || (backendOn && String(env.GUESTS ?? "1") !== "0");
// A guest's identity from the PC id of the contract "pc" (32 hex, the copy's own random id): the same PC is the same
// guest (the same guest-<number>, the same id the Hub uses for its queue), without the pc itself leaving this object.
// Without a valid pc: a random one (as the test guests always were). Nothing of the person: no IP, no hardware.
export async function guestIdentity(pc) {
    const h = typeof pc === "string" && /^[0-9a-f]{32}$/.test(pc) ? await sha256hex(`tt-guest|${pc}`) : hex(randomBytes(16));
    const num = 1000 + (parseInt(h.slice(22, 30), 16) % 9000);
    return { hubId: `g${h.slice(0, 22)}0`, nick: `guest-${num}` };
}
// One guest hello more for this IP: the Worker's per-IP gate (kind "guest": GATE_LIMITS.guest, worker.js), each costs a
// request, so a guest is limited before anything else is done for him. A local test (DEV_NO_GATE=1 with a local http
// backend) has no gate, as the other kinds. true = allowed.
export async function guestGate(env, ip) {
    if (!env.GATE) return true;
    if (env.DEV_NO_GATE === "1" && /^http:\/\/(127\.0\.0\.1|localhost)(:|\/|$)/.test(String(env.TAGTEAM_BACKEND_URL ?? "").trim())) return true;
    try {
        const stub = env.GATE.get(env.GATE.idFromName(`ip:${ip || "unknown"}`));
        const r = await stub.fetch("https://gate/hit?kind=guest", { method: "POST" });
        return r.status === 200;
    } catch {
        return false;
    }
}
