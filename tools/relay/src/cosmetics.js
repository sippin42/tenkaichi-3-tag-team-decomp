// Part C1: cosmetics and Zeni passed on to the copies of the game (PROTOCOL.md sections 3 "hello" caps, 4 "cosmetics" /
// "zeni"). Pure functions: the Match object does the calls and the sending.
//
// Compatibility: only copies whose hello declared the capability get the new messages ("caps":["cosmetics","zeni"]).
// The game of today (net_relay4.c) ignores an unknown "t" silently, but its WebSocket buffers are 64 KB (Linux: a bigger
// frame closes the connection) and it would throw away file keys it cannot use; with the capability, an old copy gets
// exactly what it got before, and a session without any capable copy never calls the backend for cosmetics.

import { isInt } from "./util.js";

export const CAPS = Object.freeze({ COSMETICS: "cosmetics", ZENI: "zeni", MM: "mm", TAGS: "tags", LOOKS: "looks", STREAK: "streak", FEEDQ: "feedq", TV: "tv" }); // tv: part tv15 (result.tv, fightDone.mid, "tvUpload") // mm: part W1 (matchmaker); tags: part C-T (start.tags); looks: fixb13 (start.looks); streak / feedq: part rachajuego13 (start.streak, "streak"; start.feed.live, "feedPace")
export const COSM_LIMITS = Object.freeze({
    MSG_MAX_BYTES: 32 * 1024,     // one "cosmetics" message; the game of today has 64 KB WebSocket buffers
    ITEMS_PER_SLOT: 64,           // everything one account wears on all its characters (forms included), at most
    CHUNKS_PER_SLOT: 4,           // a slot's manifest in at most 4 messages
    FILES_PER_ITEM: 2,            // main + damaged
    MIN_INTERVAL_MS: 20_000,      // at most one backend call per 20 s per session ...
    PER_SESSION: 40,              // ... and 40 per session (a session lives 4 h at most)
    EARLY_FRESH_MS: 6 * 60_000,   // (C1b) a manifest sent before the selection closed is still fresh at the fight's start for
                                  // this long (its addresses live 10 min): the fight then makes no call of its own
});

// An item id: 24 hex digits, or (a wrist PAIR, TAGTEAM_API.md section 8 "Par de muñecas") the pair's id with ":L" (its left
// wrist entry) or ":R" (its right one), the suffix in capitals exactly as the backend writes it.
const ID_RE = /^([0-9a-fA-F]{24})(:[LR])?$/; // (no "i" flag: the suffix is ":L" / ":R" only)
const PAIR_PART = Object.freeze({ ":L": "wrist_left", ":R": "wrist_right" });
// The id as it is kept and passed on: hex digits in lower case, the ":L" / ":R" suffix untouched. null = not an item id
// (":l", ":X", anything more or less).
export function normId(v) {
    const m = typeof v === "string" ? ID_RE.exec(v) : null;
    return m ? m[1].toLowerCase() + (m[2] ?? "") : null;
}
const SHA_RE = /^[0-9a-f]{64}$/i;
const B64_RE = /^[A-Za-z0-9+/]+={0,2}$/;
const SLUG_RE = /^[A-Za-z0-9._-]{1,64}$/;
const PART_RE = /^[a-z_]{1,16}$/;
const KEY_RE = /^[A-Za-z0-9_]{1,32}$/;
const CHAR_KEY_RE = /^(?:[0-9]|[1-9][0-9]|1[0-5][0-9]|160)$/; // character 0..160 as the backend writes it
const plain = (v) => v !== null && typeof v === "object" && !Array.isArray(v);
const bytes = (s) => new TextEncoder().encode(s).length;

// hello.caps: optional; an array of at most 8 short strings. Unknown names are kept out (no error: a newer game may
// know more than this Worker). Returns the known ones, or null when the field is malformed.
export function parseCaps(caps) {
    if (caps === undefined) return [];
    if (!Array.isArray(caps) || caps.length > 8 || !caps.every((c) => typeof c === "string" && c.length >= 1 && c.length <= 32)) return null;
    return [...new Set(caps.filter((c) => c === CAPS.COSMETICS || c === CAPS.ZENI || c === CAPS.MM || c === CAPS.TAGS || c === CAPS.LOOKS || c === CAPS.STREAK || c === CAPS.FEEDQ || c === CAPS.TV))];
}

// A download URL as the backend makes it: an R2 presigned https URL, or (local store mode) a path of the backend that
// starts with /tagteam/files/ (the game puts its own API origin in front). Anything else is dropped.
function okUrl(u) {
    if (typeof u !== "string" || u.length > 2048 || /[\s"\\<>]/.test(u)) return false;
    return /^https:\/\/[A-Za-z0-9.-]+(:\d{1,5})?\//.test(u) || u.startsWith("/tagteam/files/");
}

function cleanFile(f) {
    if (!plain(f) || !["main", "damaged"].includes(f.role)) return null;
    if (!SHA_RE.test(String(f.sha256)) || !SHA_RE.test(String(f.sha256Cipher))) return null;
    if (!isInt(f.size, 1, 64 * 1024 * 1024) || !isInt(f.sizeCipher, 1, 64 * 1024 * 1024 + 64)) return null;
    if (f.alg !== "AES-256-GCM") return null;
    if (typeof f.iv !== "string" || f.iv.length !== 16 || !B64_RE.test(f.iv)) return null;   // 12 bytes
    if (typeof f.key !== "string" || f.key.length !== 44 || !B64_RE.test(f.key)) return null; // 32 bytes
    if (!okUrl(f.url)) return null;
    return { role: f.role, sha256: f.sha256.toLowerCase(), size: f.size, sha256Cipher: f.sha256Cipher.toLowerCase(), sizeCipher: f.sizeCipher, alg: f.alg, iv: f.iv, key: f.key, url: f.url };
}

const charList = (v) => (v === null || v === undefined ? null : Array.isArray(v) && v.length <= 161 && v.every((c) => isInt(c, 0, 160)) ? v : undefined);

// One DeliveredItem (TAGTEAM_API.md section 8) with only the fields of the contract, checked. null = unusable.
// A wrist pair's entry ("<id>:L" / "<id>:R") must be an accessory of that wrist (wrist_left / wrist_right) and its
// "pairOf", when present, the pair's own id; "pairOf" on anything else = unusable. "pairOf" is NOT passed on: the game
// draws by the entry's key, and the real id is only needed to equip (PUT /me/loadout), which no copy does with this.
export function cleanItem(it, id) {
    const nid = normId(id);
    if (!plain(it) || String(it.itemId) !== id || !nid) return null;
    const suffix = nid.length > 24 ? nid.slice(24) : null;
    if (it.pairOf !== undefined && it.pairOf !== null && (!suffix || typeof it.pairOf !== "string" || it.pairOf.toLowerCase() !== nid.slice(0, 24))) return null;
    if (suffix && (it.type !== "accessory" || !plain(it.accessory) || it.accessory.part !== PAIR_PART[suffix])) return null;
    if (!SLUG_RE.test(String(it.slug)) || !["accessory", "skin"].includes(it.type) || !isInt(it.version, 1, 1_000_000)) return null;
    let skin = null, accessory = null;
    if (it.type === "skin") {
        if (!plain(it.skin) || !isInt(it.skin.character, 0, 160) || !isInt(it.skin.costume, 0, 3)) return null;
        skin = { character: it.skin.character, costume: it.skin.costume };
    } else {
        if (!plain(it.accessory) || !PART_RE.test(String(it.accessory.part))) return null;
        const allow = charList(it.accessory.allowChars), deny = charList(it.accessory.denyChars);
        if (allow === undefined || deny === undefined) return null;
        accessory = { part: it.accessory.part, allowChars: allow, denyChars: deny };
    }
    const out = { itemId: nid, slug: it.slug, type: it.type, version: it.version, skin, accessory, available: false, files: [] };
    if (it.available === true && Array.isArray(it.files) && it.files.length >= 1 && it.files.length <= COSM_LIMITS.FILES_PER_ITEM) {
        const files = it.files.map(cleanFile);
        if (files.every(Boolean)) { out.available = true; out.files = files; }
    }
    return out;
}

// chars of one account: {"<character>": {skins: {"<costume>": itemId}, acc: {"<part>": itemId}}}; only references to
// items that passed cleanItem. Returns {chars, ids}.
function cleanChars(chars, items) {
    const out = {}, ids = [];
    if (!plain(chars)) return { chars: out, ids };
    for (const [ch, v] of Object.entries(chars).slice(0, 161)) {
        if (!CHAR_KEY_RE.test(ch) || !plain(v)) continue;
        const e = { skins: {}, acc: {} };
        for (const [k, id] of Object.entries(plain(v.skins) ? v.skins : {})) {
            const lid = normId(id);
            if (/^[0-3]$/.test(k) && lid && lid.length === 24 && items.has(lid)) { e.skins[k] = lid; ids.push(lid); }
        }
        for (const [k, id] of Object.entries(plain(v.acc) ? v.acc : {})) {
            const lid = normId(id);
            // a pair's hand only in its own wrist's slot (wrist_left -> "<id>:L", wrist_right -> "<id>:R")
            if (PART_RE.test(k) && lid && items.has(lid) && (lid.length === 24 || items.get(lid).accessory?.part === k)) { e.acc[k] = lid; ids.push(lid); }
        }
        if (Object.keys(e.skins).length || Object.keys(e.acc).length) out[ch] = e;
    }
    return { chars: out, ids: [...new Set(ids)] };
}

// The backend's answer -> per account id: {ok:false} | {ok:true, chars, items: Map(id -> item)}. An account the answer
// does not name (or names twice) counts as ok:false. The answer's reason (unknown_account / banned) is NOT passed on:
// it is another player's business.
export function readSession(json, accountIds) {
    const out = new Map(accountIds.map((a) => [a.toLowerCase(), { ok: false }]));
    if (!plain(json) || !Array.isArray(json.accounts) || json.accounts.length > 8) return out;
    const items = new Map();
    if (plain(json.items)) {
        for (const [id, it] of Object.entries(json.items).slice(0, 4 * COSM_LIMITS.ITEMS_PER_SLOT)) {
            const c = cleanItem(it, id);
            if (c) items.set(c.itemId, c);
        }
    }
    const seen = new Set();
    for (const a of json.accounts) {
        const id = plain(a) && typeof a.accountId === "string" ? a.accountId.toLowerCase() : null;
        if (!id || !out.has(id)) continue;
        if (seen.has(id)) { out.set(id, { ok: false }); continue; }
        seen.add(id);
        if (a.ok !== true) continue;
        const { chars, ids } = cleanChars(a.chars, items);
        out.set(id, { ok: true, chars, items: new Map(ids.map((i) => [i, items.get(i)])) });
    }
    return out;
}

export const expiresOf = (json) => (plain(json) && typeof json.expiresAt === "string" && json.expiresAt.length <= 40 && !Number.isNaN(Date.parse(json.expiresAt)) ? json.expiresAt : null);

// Items of one slot in sending order: the ones of the character it plays in this fight first, then the rest (its other
// characters: the forms it can turn into, a fusion... each form is another character id with its own model file).
function orderedIds(entry, character) {
    const first = [], rest = [];
    const mine = entry.chars[String(character)];
    const pick = mine ? new Set([...Object.values(mine.skins), ...Object.values(mine.acc)]) : new Set();
    for (const id of entry.items.keys()) (pick.has(id) ? first : rest).push(id);
    return [...first, ...rest];
}

// The "cosmetics" message(s) about slot `slot` for a copy that is NOT that slot: everything needed to fetch and check the
// files (URL, key, iv, hashes). Each message is at most COSM_LIMITS.MSG_MAX_BYTES and self-contained (its "chars" only
// point at its own "items"); a slot that does not fit in one goes in several ("chunk" 1..k of "chunks"), the character of
// this fight first. Beyond COSM_LIMITS.ITEMS_PER_SLOT items or COSM_LIMITS.CHUNKS_PER_SLOT messages: "partial":true.
// (part menus12, B) maxBytes: a message's cap (the Hub's groupCosmetics: the game's Hub reader takes 16 KB)
export function peerMessages(n, slot, entry, expiresAt, character, early = false, maxBytes = COSM_LIMITS.MSG_MAX_BYTES) {
    const e = early ? { early: true } : {}; // (C1b) sent before the selection closes (session start / after a fight)
    if (!entry || !entry.ok) return [{ t: "cosmetics", n, slot, ...e, state: "none", why: entry?.why ?? "account" }];
    const base = { t: "cosmetics", n, slot, ...e, state: "ok", character: isInt(character, 0, 160) ? character : null, expiresAt, chars: {}, items: {} };
    const all = orderedIds(entry, character);
    const ids = all.slice(0, COSM_LIMITS.ITEMS_PER_SLOT);
    let partial = ids.length < all.length;
    const groups = [];
    let cur = [];
    for (const id of ids) {
        cur.push(id);
        if (cur.length > 1 && bytes(JSON.stringify(build(base, entry, new Set(cur)))) > maxBytes) {
            cur.pop();
            groups.push(cur);
            cur = [id];
        }
        if (cur.length === 1 && bytes(JSON.stringify(build(base, entry, new Set(cur)))) > maxBytes) { cur = []; partial = true; } // one item alone too big
    }
    if (cur.length || !groups.length) groups.push(cur);
    if (groups.length > COSM_LIMITS.CHUNKS_PER_SLOT) { groups.length = COSM_LIMITS.CHUNKS_PER_SLOT; partial = true; }
    return groups.map((g, i) => {
        const m = build(base, entry, new Set(g));
        if (groups.length > 1) { m.chunk = i + 1; m.chunks = groups.length; }
        if (partial) m.partial = true;
        return m;
    });
}

function build(base, entry, keep) {
    const chars = {};
    for (const [ch, v] of Object.entries(entry.chars)) {
        const e = { skins: {}, acc: {} };
        for (const [k, id] of Object.entries(v.skins)) if (keep.has(id)) e.skins[k] = id;
        for (const [k, id] of Object.entries(v.acc)) if (keep.has(id)) e.acc[k] = id;
        if (Object.keys(e.skins).length || Object.keys(e.acc).length) chars[ch] = e;
    }
    const items = {};
    for (const id of keep) items[id] = entry.items.get(id);
    return { ...base, chars, items };
}

// The "cosmetics" message a copy gets about ITSELF: what the server lets the others see of it, by id, version and hash
// (no URL and no key: its own files come from GET /tagteam/me/cosmetics, contract section 8 point 2).
export function selfMessage(n, slot, entry, early = false) {
    const e = early ? { early: true } : {};
    if (!entry || !entry.ok) return { t: "cosmetics", n, slot, self: true, ...e, state: "none", why: entry?.why ?? "account" };
    const items = {};
    for (const [id, it] of [...entry.items.entries()].slice(0, COSM_LIMITS.ITEMS_PER_SLOT)) { // ~250 bytes each: one message
        items[id] = { itemId: it.itemId, slug: it.slug, type: it.type, version: it.version, available: it.available, files: it.files.map((f) => ({ role: f.role, sha256: f.sha256, size: f.size })) };
    }
    const chars = build({}, { chars: entry.chars, items: entry.items }, new Set(Object.keys(items))).chars;
    return { t: "cosmetics", n, slot, self: true, ...e, state: "ok", chars, items };
}

// The "zeni" message for ONE account out of the match ingest's answer (TAGTEAM_API.md section 7): only that account's
// entry, checked. null = nothing to say (no zeni[] in the answer, as with "duplicate"; account not in it; bad shape).
export function zeniMessage(n, json, accountId) {
    if (!plain(json) || !Array.isArray(json.zeni) || json.zeni.length > 8 || !accountId) return null;
    const mine = json.zeni.filter((z) => plain(z) && typeof z.accountId === "string" && z.accountId.toLowerCase() === accountId.toLowerCase());
    if (mine.length !== 1) return null;
    const z = mine[0];
    if (!isInt(z.delta, -1_000_000, 1_000_000) || !isInt(z.capLost ?? 0, 0, 1_000_000)) return null;
    if (!(z.balanceAfter === null || z.balanceAfter === undefined || isInt(z.balanceAfter, 0, 100_000_000))) return null;
    let breakdown = null;
    if (plain(z.breakdown)) {
        const e = Object.entries(z.breakdown);
        if (e.length > 16 || !e.every(([k, v]) => KEY_RE.test(k) && isInt(v, -1_000_000, 1_000_000))) return null;
        breakdown = Object.fromEntries(e);
    } else if (z.breakdown !== null && z.breakdown !== undefined) return null;
    return { t: "zeni", n, applied: json.zeniApplied === true, delta: z.delta, capLost: z.capLost ?? 0, balanceAfter: z.balanceAfter ?? null, breakdown };
}
