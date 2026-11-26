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
