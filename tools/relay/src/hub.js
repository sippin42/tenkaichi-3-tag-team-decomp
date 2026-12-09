// Hub Durable Object (part W1, MATCHMAKER_RECON.md M-A): the matchmaker. ONE global instance (idFromName(HUB_NAME)).
//   - WebSocket /v1/hub: hello (token verified by the backend + the account's matchmaking profile), parties of 2
//     friends, search / cancel, "Match found" with accept within 10 s, matched (a Match DO with everything fixed by the
//     server and a one-use pass per copy), back to the queue keeping the waiting time.
//   - Queues never mixed: mode (ranked / quick on / quick off; "any" is in both quick queues and "on" wins), game
//     version + disc fingerprint, dev accounts only with dev accounts.
//   - Ranked: balanced by points with the window that widens with time; rival / partner histories, the connection
//     choice and the incompatible pairs are never opened. Quick: by order of arrival (no balance, owner P12).
//   - (W1b) invitation to a group by nick: invite / invited / inviteReply / inviteResult / inviteExpired; delivered only
//     to an account connected to the Hub (presence = its WebSocket open in the online menu); the inviter never learns
//     whether a nick exists, is offline or blocked it (the same "no_answer" after 60 s).
//   - The backend applies every penalty: the Hub only reports the accept misses (POST /tagteam/ingest/penalty).
// Cost (free plan): nothing runs on a clock; an alarm only at the next deadline (a window step, an accept deadline,
// a grace period). "ping" -> "pong" is answered by Cloudflare without waking the object.
// Protocol: PROTOCOL.md section 10. (part Q) /admin/queue: read-only snapshot for the BTLeague admin panel (section 12).

import { backendBase, cosmeticsSession, friendsOf, friendsRelation, getStatus, integrityConfig, inviteCheck, mmConfigRaw, mmProfile, postIngestFull, rankedBuildOk, verifySession } from "./backend.js";
import { CAPS, expiresOf, parseCaps, peerMessages, readSession } from "./cosmetics.js";
import { fillOf, letterFor, nextStepAt, pairKey, planQuick, planRanked, readConfig, roundGeo, windowAt } from "./mm.js";
import { applySessionOutcome, rankGap } from "./ranked_history.mjs";
import { CODE_ALPHABET, FP_RE, VERSION_RE, buildOf, cmpVersion, guestGate, guestIdentity, guestsAllowed, hex, newSessionId, randomBytes, sha256hex, streakOf } from "./util.js";

// (part menus12, B) The group partner's look and cosmetics in the online menu (PROTOCOL.md 17): each player tells the Hub
// its saved favourite ({t:"look"}: character, costume, battle-damaged; kept in memory only), and each member of a group of
// 2 gets the partner's look and what the partner wears on that character ({t:"groupCosmetics"}: the "cosmetics" manifest
// of the backend's /ingest/cosmetics/session, the same route as a session's, filtered to that character). Caps: one
// backend call per group every 5 s at most, 30 an hour; a failure waits 5 s, 10 s, 20 s ... up to 5 min.
export const GC_LIMITS = Object.freeze({ MIN_MS: 5_000, PER_HOUR: 30, BACKOFF_MS: 5_000, BACKOFF_MAX_MS: 300_000, MSG_MAX_BYTES: 12 * 1024, LOOKS_MAX: 2000 });

export const HUB_NAME = "hub:v1";
export const HUB_PROTO = 1;
export const HUB_LIMITS = Object.freeze({
    MSG_MAX_BYTES: 4096,
    MSG_RATE_N: 20,                 // like a session: 20 messages per 10 s per connection
    MSG_RATE_WINDOW_MS: 10_000,
    AUTH_TIMEOUT_MS: 30_000,        // hello within 30 s (plus the backend wait)
    BACKEND_WAIT_MS: 90_000,        // a sleeping backend (Render free) gets 90 s, as in a session
    SEARCHES_PER_MIN: 6,            // per account
    CANCEL_GAP_MS: 3000,            // 3 s between a cancel and the next search
    TICKET_GRACE_MS: 20_000,        // a searching player whose socket dropped keeps its ticket 20 s
    PARK_MS: 60_000,                // a ticket sent back to the queue while its player is away waits 60 s for it
    LIVE_TTL_MS: 4 * 3600_000,      // a match the Hub created is forgotten after 4 h even without an outcome
    INCOMPAT_MS: 10 * 60_000,       // a pair whose measured link was too slow is not put together again for 10 min
    PROFILE_TTL_MS: 60_000,         // a ranked search re-reads the profile when it is older than this
    CANDIDATES: 16,                 // tickets looked at per anchor
    HIST_KEEP_MS: 30 * 86400_000,   // the Hub's own copy of the histories (the backend has the durable one)
    PARTY_CODE_LEN: 6,
    INVITE_TTL_MS: 60_000,          // (W1b) an invitation waits 60 s for its answer
    INVITES_PER_MIN: 5,             // per inviting account
    INVITES_PENDING_MAX: 3,         // open at once per inviting account
    INVITE_DECLINE_COOL_MS: 5 * 60_000, // after a "no" the same inviter cannot reach the same account for 5 min (silent)
    FRIEND_PINGS_PER_MIN: 10,       // (part friends) friendPing per account (each one asks the backend once)
    FRIEND_LOBBY_PAIR_MS: 5_000,    // (part friends; limites13) the same friend (or the group partner) gets a lobby invitation at most every 5 s (owner 2026-12-02; was 10 s)
    LOBBY_INVITES_PER_S: 10,        // (limites13) lobby invitations (partyLobby, to a friend or to the partner) per account per second (owner 2026-12-02)
    LOBBY_INVITES_PER_HOUR: 100,    // (limites13) ... and per hour; over either one: party_lobby_wait {retryInMs}, never a disconnection
    LOBBY_INVITE_MSGS_N: 40,        // (limites13) partyLobby messages have their own 10 s window (not the 20 above): 10 a second do not cut the connection
});

// (part buscando102) how many are searching, for a game that asks for it (hello caps "qc"; PROTOCOL.md 10 "Cuántos
// buscan"): {t:"queueCounts"} in the online menu, {t:"searchFill"} on the search page. Sent only when its value changed,
// each kind at most once per MIN_MS per connection (a change inside that gap goes out when it ends: one short timer in
// memory, never an alarm); outgoing only, nothing written to storage. SCAN: other tickets looked at per ticket.
export const QC_LIMITS = Object.freeze({ MIN_MS: 1000, SCAN: 64 });

// (part Q) size cap of the admin snapshot (GET /v1/hub/admin/queue): the counts are always complete, the lists are cut
export const ADMIN_LIMITS = Object.freeze({ ENTRIES: 200, FOUND: 50, LIVE: 100 });

const flag = (v) => v === "1" || v === "true" || v === true;
const RANK_PREFS = ["similar", "higher", "any"];
const CONN_PREFS = ["best", "good", "any"];
const NM_PREFS = ["any", "on", "off"];

function partyCode() {
    let out = "";
    while (out.length < HUB_LIMITS.PARTY_CODE_LEN) for (const x of randomBytes(8)) if (x < 248 && out.length < HUB_LIMITS.PARTY_CODE_LEN) out += CODE_ALPHABET[x % 31];
    return out;
}

export class Hub {
    constructor(ctx, env) {
        this.ctx = ctx;
        this.env = env;
        this.storage = ctx.storage;
        this.s = undefined;
        this.lockTail = Promise.resolve();
        this.fetchFn = env.__testFetch ?? ((u, i) => fetch(u, i));
        this.sleep = env.__testSleep ?? ((ms) => new Promise((r) => setTimeout(r, ms)));
        this.now = env.__testNow ?? (() => Date.now());
        this.looks = new Map(); // (part menus12, B) account -> {c, cos, dmg}: its saved favourite, as its game said (memory only)
        this.gc = new Map();    // (part menus12, B) group code -> {last, calls[], fails, nextAt, timer}
        this.gcWait = Promise.resolve(); // (tests) the last deferred groupCosmetics
        this.qTimer = false;             // (part buscando102) a deferred queueCounts / searchFill is waiting
        this.qWait = Promise.resolve();  // (tests) the last deferred one
        try {
            if (typeof WebSocketRequestResponsePair === "function") ctx.setWebSocketAutoResponse(new WebSocketRequestResponsePair("ping", "pong"));
        } catch { /* tests */ }
    }

    // ---------- state ----------
    fresh() {
        return { v: 1, tickets: {}, byAcc: {}, found: {}, live: {}, parked: {}, parties: {}, partyOf: {}, gone: {}, incompat: [],
            hist: { opponents: {}, partners: {} }, obSeq: 0, obNext: null, invites: {}, invRate: {}, invCool: {},
            stats: { connects: 0, messages: 0, alarms: 0, searches: 0, found: 0, launched: 0, misses: 0, requeued: 0, outcomes: 0 } };
    }
    async load() {
        if (this.s === undefined) {
            this.s = (await this.storage.get("s")) ?? this.fresh();
            this.s.invites ??= {}; this.s.invRate ??= {}; this.s.invCool ??= {}; // state saved before W1b
            this.s.fr ??= {}; // (part friends) the friends of each connected account (ids, from the backend at its hello)
        }
        return this.s;
    }
    async save() { await this.storage.put("s", this.s); }
    withLock(fn) {
        const run = this.lockTail.then(fn, fn);
        this.lockTail = run.catch(() => {});
        return run;
    }
    async cfg() {
        const raw = await mmConfigRaw(this.env, this.fetchFn, this.now());
        this.backendMm = raw.fromBackend;
        return readConfig(raw.json);
    }

    // ---------- sockets ----------
    att(ws) { try { return ws.deserializeAttachment() ?? {}; } catch { return {}; } }
    setAtt(ws, a) { try { ws.serializeAttachment(a); } catch { /* closed */ } }
    sockets() { return this.ctx.getWebSockets(); }
    socketsOf(acc) { return this.sockets().filter((w) => this.att(w).acc === acc); }
    online(acc) { return this.socketsOf(acc).length > 0; }
    send(ws, obj) { try { ws.send(JSON.stringify(obj)); } catch { /* closed */ } }
    sendAcc(acc, obj) { for (const w of this.socketsOf(acc)) this.send(w, obj); }
    sendTicket(t, obj) { for (const m of t.members) this.sendAcc(m.acc, obj); }
    fail(ws, code, extra = {}) {
        this.send(ws, { t: "error", code, ...extra });
        try { ws.close(4000, code); } catch { /* */ }
    }
    err(ws, code, extra = {}) { this.send(ws, { t: "error", code, fatal: false, ...extra }); } // the socket stays open

    // ---------- HTTP from the Worker (WebSocket) and from Match objects (outcome) ----------
    async fetch(request) {
        const url = new URL(request.url);
        if (url.pathname === "/outcome" && request.method === "POST") {
            let body = null;
            try { body = await request.json(); } catch { /* */ }
            const r = await this.onOutcome(body);
            return new Response(JSON.stringify(r), { status: 200, headers: { "content-type": "application/json" } });
        }
        if (url.pathname === "/stats" && request.method === "GET") {
            await this.load();
            const s = this.s;
            const body = { ...s.stats, tickets: Object.keys(s.tickets).length, foundOpen: Object.keys(s.found).length, live: Object.keys(s.live).length, sockets: this.sockets().length, alarm: await this.storage.getAlarm() };
            return new Response(JSON.stringify(body), { status: 200, headers: { "content-type": "application/json", "cache-control": "no-store" } });
        }
        // (part Q) read-only snapshot for the admin panel; the Worker only forwards here after checking the ingest key
        if (url.pathname === "/admin/queue" && request.method === "GET") {
            const body = await this.adminQueue();
            return new Response(JSON.stringify(body), { status: 200, headers: { "content-type": "application/json", "cache-control": "no-store" } });
        }
        // (part Q) a matchmaker room tells how many fights it has finished (one internal request per fight)
        if (url.pathname === "/progress" && request.method === "POST") {
            let body = null;
            try { body = await request.json(); } catch { /* */ }
            await this.onProgress(body);
            return new Response("{}", { status: 200, headers: { "content-type": "application/json" } });
        }
        if (url.pathname !== "/connect" || request.headers.get("upgrade")?.toLowerCase() !== "websocket") return new Response("not found", { status: 404 });
        const ip = request.headers.get("cf-connecting-ip") ?? "";
        const [lat, lon] = String(request.headers.get("x-tt-geo") ?? "").split(",");
        const [client, server] = this.newPair();
        this.ctx.acceptWebSocket(server);
        this.setAtt(server, { at: this.now(), ip, geo: roundGeo(lat, lon), acc: null, w: this.now(), n: 0 });
        await this.load();
        this.s.stats.connects++;
        await this.armAlarm();
        return this.upgradeResponse(client);
    }
    newPair() { const p = new WebSocketPair(); return [p[0], p[1]]; }
    upgradeResponse(client) { return new Response(null, { status: 101, webSocket: client }); }

    // ---------- messages ----------
    async webSocketMessage(ws, data) {
        const a = this.att(ws);
        const now = this.now();
        // (limites13) a lobby invitation (partyLobby) counts in its own window (LOBBY_INVITE_MSGS_N per 10 s), so 10
        // invitations in a second never reach the 20-per-10-s cut of every other message; its own limits answer an error
        let m = null, badJson = false;
        if (typeof data === "string" && data.length <= HUB_LIMITS.MSG_MAX_BYTES) {
            try { m = JSON.parse(data); } catch { badJson = true; }
        }
        if (m && typeof m === "object" && m.t === "partyLobby") {
            if (now - (a.pw ?? 0) > HUB_LIMITS.MSG_RATE_WINDOW_MS) { a.pw = now; a.pn = 0; }
            a.pn = (a.pn ?? 0) + 1;
            this.setAtt(ws, a);
            if (a.pn > HUB_LIMITS.LOBBY_INVITE_MSGS_N) return this.fail(ws, "rate_limited");
        } else {
            if (now - (a.w ?? 0) > HUB_LIMITS.MSG_RATE_WINDOW_MS) { a.w = now; a.n = 0; }
            a.n = (a.n ?? 0) + 1;
            this.setAtt(ws, a);
            if (a.n > HUB_LIMITS.MSG_RATE_N) return this.fail(ws, "rate_limited");
        }
        if (typeof data !== "string") return this.fail(ws, "bad_message", { detail: "text JSON only" });
        if (data.length > HUB_LIMITS.MSG_MAX_BYTES) return this.fail(ws, "too_big", { max: HUB_LIMITS.MSG_MAX_BYTES });
        if (badJson) return this.fail(ws, "bad_message", { detail: "not JSON" });
        if (!m || typeof m !== "object" || typeof m.t !== "string") return this.fail(ws, "bad_message", { detail: "no t" });
        await this.load();
        this.s.stats.messages++; // kept with the next save (no extra write per message)
        if (m.t === "hello") { await this.onHello(ws, m); await this.qSync(); return this.gcFor(this.att(ws).acc); } // (part menus12, B: a returning member's partner look)
        if (!a.acc) return this.fail(ws, "hello_first");
        switch (m.t) {
            case "search": await this.onSearch(ws, m); return this.qSync(); // (part buscando102: the counts after each change)
            case "cancel": await this.onCancel(ws); return this.qSync();
            case "accept": await this.onAccept(ws, m); return this.qSync();
            case "decline": await this.onDecline(ws, m); return this.qSync();
            case "party": await this.onParty(ws, m); await this.qSync(); return this.gcFor(a.acc); // (part menus12, B)
            case "invite": return this.onInvite(ws, m);
            case "inviteReply": await this.onInviteReply(ws, m); return this.gcFor(a.acc); // (part menus12, B)
            case "look": return this.onLook(ws, m);             // (part menus12, B) this player's saved favourite
            case "inviteCancel": return this.onInviteCancel(ws, m);
            case "partyLobby": return this.onPartyLobby(ws, m);
            case "status": await this.onStatus(ws, m); return this.qSync(); // (part friends) presence: in the menu / in a match
            case "friends": return this.onFriends(ws);          // (part friends) the friends online now
            case "friendPing": return this.onFriendPing(ws, m); // (part friends) "look at your list" to the other one
            default: return this.err(ws, "unknown_type", { type: m.t.slice(0, 16) });
        }
    }
    // ---------- (part menus12, B) the group partner's look and cosmetics ----------
    // look {c: -1..160 (-1 none), cos: 0..3, dmg: bool}
    async onLook(ws, m) {
        const acc = this.att(ws).acc;
        const ok = (v, lo, hi) => Number.isInteger(v) && v >= lo && v <= hi;
        if (!ok(m.c, -1, 160) || !ok(m.cos, 0, 3) || typeof m.dmg !== "boolean") return this.err(ws, "bad_look");
        const prev = this.lookOf(acc), look = { c: m.c, cos: m.c >= 0 ? m.cos : 0, dmg: m.c >= 0 && m.dmg };
        if (prev && prev.c === look.c && prev.cos === look.cos && prev.dmg === look.dmg) return; // (the same: nothing to tell)
        // kept with the connection (its attachment survives the object's hibernation; the map is only a quick copy)
        this.setAtt(ws, { ...this.att(ws), look });
        if (!this.looks.has(acc) && this.looks.size >= GC_LIMITS.LOOKS_MAX) this.looks.delete(this.looks.keys().next().value);
        this.looks.set(acc, look);
        return this.gcFor(acc);
    }
    // an account's look: from its connection (survives hibernation), else the memory copy; null unknown
    lookOf(acc) {
        for (const w of this.socketsOf(acc)) { const l = this.att(w).look; if (l) return l; }
        return this.looks.get(acc) ?? null;
    }
    async gcFor(acc) {
        if (!acc) return;
        await this.load();
        const code = this.s?.partyOf[acc];
        const p = code ? this.s.parties[code] : null;
        if (p && p.members.length === 2) await this.groupCosm(code);
    }
    // to each member of the group of 2: the partner's look and what he wears on that character
    async groupCosm(code) {
        await this.load();
        const p = this.s.parties[code];
        if (!p || p.members.length !== 2) { this.gc.delete(code); return; }
        const now = this.now(), g = this.gc.get(code) ?? { last: 0, calls: [], fails: 0, nextAt: 0, timer: false };
        this.gc.set(code, g);
        const [a, b] = p.members, la = this.lookOf(a), lb = this.lookOf(b);
        const want = [[a, la], [b, lb]].filter(([x, l]) => l && l.c >= 0 && /^[0-9a-f]{24}$/.test(x)); // (a guest has no cosmetics)
        let per = null, expiresAt = null, why = null;
        if (want.length && backendBase(this.env) !== null) {
            const wait = Math.max(g.last + GC_LIMITS.MIN_MS, g.nextAt) - now;
            if (wait > 0) { // too soon: once more when it is time (one waiting at a time)
                if (!g.timer) {
                    g.timer = true;
                    this.gcWait = this.sleep(wait).then(() => { g.timer = false; return this.groupCosm(code); }).catch(() => { g.timer = false; });
                }
                return;
            }
            g.calls = g.calls.filter((t) => now - t < 3_600_000);
            if (g.calls.length >= GC_LIMITS.PER_HOUR) why = "rate";
            else {
                g.last = now;
                g.calls.push(now);
                const ids = want.map(([x]) => x);
                const r = await cosmeticsSession(this.env, { accountIds: ids, characters: want.map(([x, l]) => ({ accountId: x, character: l.c })) }, this.fetchFn, this.sleep, 1, this.env.__testCosmTimeoutMs);
                if (r.ok) { per = readSession(r.json, ids); expiresAt = expiresOf(r.json); g.fails = 0; g.nextAt = 0; }
                else { why = "unavailable"; g.fails++; g.nextAt = now + Math.min(GC_LIMITS.BACKOFF_MAX_MS, GC_LIMITS.BACKOFF_MS * 2 ** (g.fails - 1)); }
            }
        }
        await this.load();
        const p2 = this.s.parties[code];
        if (!p2 || p2.members.length !== 2 || !p2.members.includes(a) || !p2.members.includes(b)) return; // the group changed meanwhile
        for (const [me, mate, look] of [[a, b, lb], [b, a, la]]) {
            const entry = per?.get(mate) ?? { ok: false, why: why ?? (look && look.c >= 0 ? "account" : "none") };
            const lk = look ? { c: look.c, cos: look.cos, dmg: look.dmg } : null;
            for (const msg of peerMessages(0, 4, entry, expiresAt, look?.c ?? null, false, GC_LIMITS.MSG_MAX_BYTES)) this.sendAcc(me, { ...msg, t: "groupCosmetics", look: lk });
        }
    }

    async webSocketClose(ws) { await this.onDrop(ws); }
    async webSocketError(ws) { await this.onDrop(ws); }

    // ---------- hello ----------
    async onHello(ws, m) {
        const a = this.att(ws);
        if (a.acc || a.helloBusy) return this.err(ws, "already_hello");
        a.helloBusy = true;
        if (typeof m.pc === "string" && /^[0-9a-f]{32}$/.test(m.pc)) a.pcId = m.pc; // (part espect12, contract "pc": attachment only)
        this.setAtt(ws, a);
        const g = m.game ?? {};
        if (m.p !== HUB_PROTO) return this.fail(ws, "protocol_mismatch", { need: HUB_PROTO });
        if (!VERSION_RE.test(String(g.version ?? ""))) return this.fail(ws, "bad_message", { detail: "game.version" });
        if (!FP_RE.test(String(g.fp ?? ""))) return this.fail(ws, "bad_message", { detail: "game.fp" });
        const caps = parseCaps(m.caps);
        if (caps === null) return this.fail(ws, "bad_message", { detail: "caps" });
        const qc = Array.isArray(m.caps) && m.caps.includes("qc"); // (part buscando102) this game shows how many are searching (Hub only: not a room's cap)
        const guestMode = guestsAllowed(this.env, backendBase(this.env) !== null), wantsGuest = m.token === "guest"; // (part menus12: real guests)
        if (!wantsGuest && (typeof m.token !== "string" || m.token.length < 16 || m.token.length > 4096)) return this.fail(ws, "bad_message", { detail: "token" });
        const deadline = this.now() + HUB_LIMITS.BACKEND_WAIT_MS;
        const backendOn = backendBase(this.env) !== null;
        let status;
        if (backendOn) {
            for (let attempt = 1; ; attempt++) {
                const st = await getStatus(this.env, this.fetchFn, this.now());
                if (!st.unavailable) { status = st.status; break; }
                if (this.now() >= deadline) return this.fail(ws, "backend_unavailable");
                const wait = Math.min(15_000, 2000 * attempt);
                this.send(ws, { t: "wait", reason: "backend", attempt, retryInMs: wait });
                await this.sleep(wait);
            }
        } else {
            if (!guestMode) return this.fail(ws, "server_not_configured");
            status = { enabled: true, maintenance: false, minGameVersion: "0" };
        }
        if (!status.enabled) return this.fail(ws, "tagteam_off");
        if (status.maintenance) return this.fail(ws, "maintenance", { message: status.maintenanceMessage });
        if (cmpVersion(String(g.version), status.minGameVersion) < 0) return this.fail(ws, "version_too_old", { minGameVersion: status.minGameVersion });
        // (part antitrampas14) the backend's integrity block (null: an older backend, everything as before) and the game's
        // hashed PC id (A7: "pch", 64 hex; an older game sends none)
        const ic = backendOn ? await integrityConfig(this.env, this.fetchFn, this.now()) : null;
        const pch = typeof m.pch === "string" && /^[0-9a-f]{64}$/.test(m.pch) ? m.pch : null;

        let account;
        if (wantsGuest) {
            if (!guestMode) return this.fail(ws, "guests_disabled");
            // (part menus12) a real guest: the same queue as the accounts (dev false), a per-IP limit, the identity of his PC
            // (contract "pc"); the test switch without a backend keeps its dev queue as before
            if (!(await guestGate(this.env, this.att(ws).ip))) return this.fail(ws, "too_many_guests");
            const gi = await guestIdentity(typeof m.pc === "string" ? m.pc : null);
            account = { accountId: gi.hubId, nick: gi.nick, dev: !backendOn, guest: true };
        } else {
            for (let attempt = 1; ; attempt++) {
                const v = await verifySession(this.env, m.token, this.fetchFn, ic?.pcLink ? pch : null); // (antitrampas14, A7)
                if (v.ok) { account = { ...v.account, accountId: v.account.accountId.toLowerCase(), guest: false }; break; }
                if (!v.retry) return this.fail(ws, v.code);
                if (this.now() >= deadline) return this.fail(ws, "backend_unavailable");
                const wait = Math.min(15_000, 2000 * attempt);
                this.send(ws, { t: "wait", reason: "backend", attempt, retryInMs: wait });
                await this.sleep(wait);
            }
            if (account.banned) return this.fail(ws, "banned");
        }
        const cfg = await this.cfg();
        const prof = account.guest ? null : await this.readProfile(account.accountId);
        if (prof?.banned) return this.fail(ws, "banned");
        // (part friends) who the friends are (presence is shared only between friends); no backend / no route: nobody
        const frl = account.guest || !backendOn ? null : await friendsOf(this.env, account.accountId, this.fetchFn);

        await this.withLock(async () => {
            await this.load();
            const s = this.s, acc = account.accountId, now = this.now();
            for (const old of this.socketsOf(acc)) if (old !== ws) { this.setAtt(old, { ...this.att(old), acc: null, replaced: true }); try { old.close(4001, "replaced"); } catch { /* */ } }
            delete s.gone[acc];
            this.setAtt(ws, { ...this.att(ws), acc, nick: prof?.nick ?? account.nick, guest: account.guest, dev: account.dev || prof?.dev === true, version: String(g.version), fp: String(g.fp).toLowerCase(), build: buildOf(g), caps, prof, helloBusy: false, srch: [], lastCancel: 0, qc });
            this.restoreParked(acc);
            await this.save();
            const me = this.att(ws);
            // (part antitrampas14, A6) a build / disc fingerprint outside the panel's list (switch on): ranked off for this copy
            // (the game shows its "Ranked is closed right now"; quick and lobbies go on)
            const rankedWhy = !cfg.rankedEnabled ? "ranked_off" : account.guest ? "guest" : !prof ? "backend_unavailable" : !rankedBuildOk(ic, buildOf(g), String(g.fp).toLowerCase()) ? "build_not_ranked" : null;
            this.send(ws, {
                t: "welcome", nick: me.nick, serverTime: now,
                me: { points: prof?.points ?? null, rank: prof?.rank ?? null, letter: letterFor(prof?.points ?? 0, cfg.ranks, prof?.rank), rankedPlayedSeason: prof?.rankedPlayedSeason ?? 0, dev: me.dev, cooldownUntil: prof?.cooldownUntil ?? null,
                    ...(streakOf(prof) ? { winStreak: streakOf(prof).n, winStreakMult: streakOf(prof).m / 100 } : {}) }, // (part rachajuego13)
                ranked: { enabled: rankedWhy === null, ...(rankedWhy ? { why: rankedWhy } : {}) }, quick: { enabled: cfg.quickEnabled },
                cfg: { acceptS: cfg.acceptS, windows: cfg.windows, suggestQuickS: cfg.suggestQuickS, maxFights: cfg.maxFights, connMs: cfg.connMs,
                    ...(cfg.winStreak ? { winStreak: cfg.winStreak } : {}) }, // (part rachajuego13: Ranked > Rules)
                limits: { msgMaxBytes: HUB_LIMITS.MSG_MAX_BYTES, msgRate: `${HUB_LIMITS.MSG_RATE_N}/${HUB_LIMITS.MSG_RATE_WINDOW_MS / 1000}s`, searchesPerMin: HUB_LIMITS.SEARCHES_PER_MIN },
                ...(qc ? { qc: true } : {}), // (part buscando102) queueCounts / searchFill will come (only to a game that asked)
            });
            // (part friends) the friends online now, and this account is online for them
            if (frl?.ok) s.fr[acc] = frl.friends.filter((x) => x !== acc).slice(0, 50);
            else delete s.fr[acc];
            this.send(ws, this.friendsMsg(acc));
            this.pushPresence(acc);
            const code = s.partyOf[acc];
            if (code && s.parties[code]) this.send(ws, this.partyMsg(s.parties[code], acc));
            const t = s.tickets[s.byAcc[acc]];
            if (t) {
                if (t.state === "found" && s.found[t.found]) this.send(ws, this.foundMsg(s.found[t.found], cfg));
                else this.send(ws, this.queuedMsg(t, cfg));
            }
            await this.plan(cfg);
            await this.save();
        });
        await this.armAlarm();
    }

    async readProfile(acc) {
        const r = await mmProfile(this.env, [acc], this.fetchFn, this.env.__testProfileTimeoutMs);
        if (!r.ok) return null;
        const p = r.byId.get(acc);
        if (!p || !p.ok) return null;
        return { ...p, at: this.now() };
    }

    // ---------- parties of 2 (the base of M-F: an invitation by nick will hand the party code to the invitee) ----------
    partyMsg(p, acc) {
        return { t: "party", code: p.code, leader: p.leader === acc, members: p.members.map((x) => ({ nick: this.nickOf(x), leader: x === p.leader })) };
    }
    nickOf(acc) {
        for (const w of this.socketsOf(acc)) return this.att(w).nick ?? null;
        for (const t of Object.values(this.s.tickets)) for (const m of t.members) if (m.acc === acc) return m.nick;
        return null;
    }
    // (limites13) may acc send a lobby invitation to `to` now? null = yes; else the error's fields {retryInMs[, hour]}.
    // Per account: LOBBY_INVITES_PER_S a second and LOBBY_INVITES_PER_HOUR an hour; to the same account FRIEND_LOBBY_PAIR_MS.
    lobbyInviteWait(acc, to, now) {
        this.plTimes ??= {};
        this.plPair ??= {};
        const HOUR = 3600_000;
        const list = (this.plTimes[acc] ?? []).filter((t) => now - t < HOUR);
        if (list.length) this.plTimes[acc] = list; else delete this.plTimes[acc];
        if (list.length >= HUB_LIMITS.LOBBY_INVITES_PER_HOUR) return { retryInMs: list[0] + HOUR - now, hour: true };
        const sec = list.filter((t) => now - t < 1000);
        if (sec.length >= HUB_LIMITS.LOBBY_INVITES_PER_S) return { retryInMs: sec[0] + 1000 - now };
        const k = acc + ">" + to, last = this.plPair[k];
        if (last && now - last < HUB_LIMITS.FRIEND_LOBBY_PAIR_MS) return { retryInMs: HUB_LIMITS.FRIEND_LOBBY_PAIR_MS - (now - last) };
        return null;
    }
    lobbyInviteSent(acc, to, now) {
        this.plTimes[acc] = [...(this.plTimes[acc] ?? []), now];
        for (const [k, t] of Object.entries(this.plPair)) if (now - t >= HUB_LIMITS.FRIEND_LOBBY_PAIR_MS) delete this.plPair[k]; // (old waits)
        this.plPair[acc + ">" + to] = now;
    }

    // (part lobbyfull) partyLobby {code}: a group member in a code lobby brings his partner: the partner gets
    // {t:"partyLobby", code, from} (an offer; joining is the partner's own Join with that code). Only to the partner of the
    // sender's own group. (limites13) The limits of every lobby invitation (lobbyInviteWait: 10 a second, 100 an hour per
    // account; 5 s to the same one), in memory: a restart only forgets the waits.
    async onPartyLobby(ws, m) {
        const acc = this.att(ws).acc, now = this.now();
        const code = String(m.code ?? "").toUpperCase();
        if (!/^[ABCDEFGHJKMNPQRSTUVWXYZ23456789]{5}$/.test(code)) return this.err(ws, "bad_code");
        if (m.nick !== undefined) return this.onFriendLobby(ws, m, code); // (part friends) to a friend online, by nick
        await this.withLock(async () => {
            await this.load();
            const s = this.s, pc = s.partyOf[acc], p = pc ? s.parties[pc] : null;
            if (!p || p.members.length !== 2) return this.err(ws, "no_party");
            const mate = p.members.find((x) => x !== acc);
            const wait = this.lobbyInviteWait(acc, mate, now);
            if (wait) return this.err(ws, "party_lobby_wait", wait);
            this.lobbyInviteSent(acc, mate, now);
            this.sendAcc(mate, { t: "partyLobby", code, from: this.nickOf(acc) });
            this.send(ws, { t: "partyLobbySent", code });
        });
    }

    // ---------- (part friends) presence between friends, live notices of friend actions, a lobby to a friend ----------
    // presence: "off" (not connected to the Hub: not in Dragon Online), "on" (in the online menu), "match" (in a match: the
    // client says so with status, or a match the Hub made). Only friends see it (the backend's list, read at the hello).
    presenceOf(acc) {
        if (!acc || !this.online(acc) || this.s.gone[acc]) return "off";
        if (this.socketsOf(acc).some((w) => this.att(w).st === "match")) return "match";
        if (Object.values(this.s.live).some((L) => (L.accounts ?? []).includes(acc))) return "match";
        return "on";
    }
    friendsMsg(acc) {
        const list = [];
        for (const f of this.s.fr?.[acc] ?? []) {
            const st = this.presenceOf(f);
            if (st !== "off") list.push({ nick: this.nickOf(f), s: st });
        }
        return { t: "friends", known: Array.isArray(this.s.fr?.[acc]), list };
    }
    pushPresence(acc) {
        if (!acc) return;
        this.lastNick ??= {};
        const st = this.presenceOf(acc), nick = this.nickOf(acc) ?? this.lastNick[acc] ?? null;
        if (!nick) return;
        this.lastNick[acc] = nick;
        for (const f of this.s.fr?.[acc] ?? []) if (this.online(f)) this.sendAcc(f, { t: "friendStatus", nick, s: st });
    }
    async onStatus(ws, m) {
        if (m.s !== "menu" && m.s !== "match") return this.err(ws, "bad_status");
        const a = this.att(ws), st = m.s === "match" ? "match" : null;
        if ((a.st ?? null) === st) return;
        this.setAtt(ws, { ...a, st });
        await this.load();
        this.pushPresence(a.acc);
    }
    async onFriends(ws) {
        await this.load();
        this.send(ws, this.friendsMsg(this.att(ws).acc));
    }
    // friendPing {nick}: the client did a friend action with nick (request / accept / decline / cancel / remove) through the
    // backend's own routes; the Hub asks the backend what links them now, keeps its presence lists right, and tells the
    // other one "friendsDirty" (look at your list again) when connected. The sender hears nothing back (no enumeration).
    async onFriendPing(ws, m) {
        const a = this.att(ws), acc = a.acc, now = this.now();
        const nick = typeof m.nick === "string" ? m.nick : "";
        if (!/^[A-Za-z0-9_-]{1,32}$/.test(nick)) return this.err(ws, "bad_nick");
        if (a.guest) return this.err(ws, "friends_need_account");
        this.fpRate ??= {};
        const rate = (this.fpRate[acc] ?? []).filter((t) => now - t < 60_000);
        if (rate.length >= HUB_LIMITS.FRIEND_PINGS_PER_MIN) return this.err(ws, "friend_ping_rate", { retryInMs: 60_000 - (now - rate[0]) });
        this.fpRate[acc] = [...rate, now];
        let rel = backendBase(this.env) ? await friendsRelation(this.env, acc, nick, this.fetchFn) : { ok: false, code: "no_route" };
        if (!rel.ok && rel.code === "no_route") { // (a backend without the route: only the nicks connected now, no lists)
            const w = this.sockets().find((x) => { const b = this.att(x); return b.acc && !b.guest && String(b.nick ?? "").toLowerCase() === nick.toLowerCase(); });
            rel = w ? { ok: true, found: true, accountId: this.att(w).acc, friends: null } : { ok: true, found: false };
        }
        if (!rel.ok || !rel.found || rel.accountId === acc) return;
        await this.withLock(async () => {
            await this.load();
            const s = this.s, t = rel.accountId;
            if (rel.friends === true || rel.friends === false) {
                for (const [x, y] of [[acc, t], [t, acc]]) {
                    if (!Array.isArray(s.fr[x])) continue;
                    const has = s.fr[x].includes(y);
                    if (rel.friends && !has) s.fr[x] = [...s.fr[x], y].slice(0, 50);
                    if (!rel.friends && has) s.fr[x] = s.fr[x].filter((z) => z !== y);
                }
            }
            if (this.online(t)) this.sendAcc(t, { t: "friendsDirty" });
            if (rel.friends === true) { // now friends: each sees the other's presence at once
                const pt = this.presenceOf(t), pa = this.presenceOf(acc);
                if (pt !== "off") this.send(ws, { t: "friendStatus", nick: this.nickOf(t), s: pt });
                if (pa !== "off" && this.online(t)) this.sendAcc(t, { t: "friendStatus", nick: this.nickOf(acc), s: pa });
            }
            await this.save();
        });
    }
    // partyLobby {code, nick}: a lobby's code to a FRIEND who is in Dragon Online (the backend's list; never a stranger).
    // The friend gets {t:"partyLobby", code, from, friend:true} (an offer: joining is his own Join with that code).
    // (limites13) Limits as to the partner (lobbyInviteWait): 10 a second, 100 an hour per account, 5 s per friend.
    async onFriendLobby(ws, m, code) {
        const a = this.att(ws), acc = a.acc, now = this.now();
        const nick = typeof m.nick === "string" ? m.nick : "";
        if (!/^[A-Za-z0-9_-]{1,32}$/.test(nick)) return this.err(ws, "bad_nick");
        await this.withLock(async () => {
            await this.load();
            const s = this.s;
            const t = (s.fr[acc] ?? []).find((f) => this.online(f) && String(this.nickOf(f) ?? "").toLowerCase() === nick.toLowerCase());
            if (!t) return this.err(ws, "not_friend_online");
            const wait = this.lobbyInviteWait(acc, t, now);
            if (wait) return this.err(ws, "party_lobby_wait", wait);
            this.lobbyInviteSent(acc, t, now);
            this.sendAcc(t,{ t: "partyLobby", code, from: this.nickOf(acc), friend: true });
            this.send(ws, { t: "partyLobbySent", code, nick: this.nickOf(t) });
        });
    }

    async onParty(ws, m) {
        const a = this.att(ws), acc = a.acc;
        await this.withLock(async () => {
            await this.load();
            const s = this.s;
            if (m.op === "create") {
                if (s.partyOf[acc]) return this.err(ws, "party_already");
                if (s.byAcc[acc]) return this.err(ws, "already_searching");
                let code = partyCode();
                while (s.parties[code]) code = partyCode();
                s.parties[code] = { code, leader: acc, members: [acc], at: this.now() };
                s.partyOf[acc] = code;
                this.send(ws, this.partyMsg(s.parties[code], acc));
            } else if (m.op === "join") {
                const code = String(m.code ?? "").toUpperCase().replace(/[\s-]/g, "");
                const p = s.parties[code];
                if (s.partyOf[acc]) return this.err(ws, "party_already");
                if (!p || p.members.length !== 1) return this.err(ws, "no_such_party");
                if (s.byAcc[acc] || s.byAcc[p.leader]) return this.err(ws, "already_searching");
                p.members.push(acc);
                s.partyOf[acc] = code;
                for (const x of p.members) this.sendAcc(x, this.partyMsg(p, x));
            } else if (m.op === "leave") {
                if (!s.partyOf[acc]) return this.err(ws, "no_party");
                await this.leaveParty(acc, "left");
            } else {
                return this.err(ws, "bad_party");
            }
            await this.save();
        });
    }
    async leaveParty(acc, why) {
        const s = this.s, code = s.partyOf[acc], p = s.parties[code];
        delete s.partyOf[acc];
        if (!p) return;
        const t = s.tickets[s.byAcc[acc]];
        if (t && t.members.length === 2) {
            if (t.state === "found") await this.resolveFound(t.found, new Set([acc])); // leaving a found match = not accepting
            const t2 = s.tickets[t.id];
            if (t2) this.dropTicket(t2, "party_left");
        }
        p.members = p.members.filter((x) => x !== acc);
        if (p.leader === acc || !p.members.length) {
            for (const x of p.members) { delete s.partyOf[x]; this.sendAcc(x, { t: "party", code: null, why: why === "gone" ? "partner_gone" : "partner_left", members: [] }); }
            delete s.parties[code];
        } else {
            for (const x of p.members) this.sendAcc(x, { ...this.partyMsg(p, x), why: why === "gone" ? "partner_gone" : "partner_left" });
        }
        this.sendAcc(acc, { t: "party", code: null, members: [] });
    }


    // ---------- (W1b) invitation to a group by nick ----------
    // invite {nick} -> at once inviteSent {id, nick, expiresInS} (always the same, whatever the nick is); then
    // inviteResult {id, result: "accepted" | "declined" | "no_answer" | "cancelled"}. "no_answer" after 60 s covers an
    // unknown nick, an account that is not connected, one that blocked the inviter, a banned one, one already in a full
    // group or searching, and one that simply did not answer: the inviter cannot tell them apart.
    async onInvite(ws, m) {
        const a0 = this.att(ws), acc = a0.acc, now0 = this.now();
        const nick = typeof m.nick === "string" ? m.nick.trim() : "";
        if (!nick || nick.length > 32 || /[\u0000-\u001f]/.test(nick)) return this.err(ws, "bad_invite");
        if (a0.guest) return this.err(ws, "invite_needs_account");
        if (a0.nick && nick.toLowerCase() === String(a0.nick).toLowerCase()) return this.err(ws, "invite_self");
        const pre = await this.withLock(async () => {
            await this.load();
            const s = this.s, now = this.now();
            const rate = (s.invRate[acc] ?? []).filter((t) => now - t < 60_000);
            if (rate.length >= HUB_LIMITS.INVITES_PER_MIN) { this.err(ws, "invite_rate", { retryInMs: 60_000 - (now - rate[0]) }); return null; }
            if (s.byAcc[acc]) { this.err(ws, "already_searching"); return null; }
            const code = s.partyOf[acc], p = code ? s.parties[code] : null;
            if (p && p.leader !== acc) { this.err(ws, "not_leader"); return null; }
            if (p && p.members.length >= 2) { this.err(ws, "party_full"); return null; }
            const mine = Object.values(s.invites).filter((x) => x.from === acc);
            if (mine.some((x) => x.nickKey === nick.toLowerCase())) { this.err(ws, "invite_pending"); return null; }
            if (mine.length >= HUB_LIMITS.INVITES_PENDING_MAX) { this.err(ws, "invite_rate", { retryInMs: Math.max(0, Math.min(...mine.map((x) => x.until)) - now) }); return null; }
            s.invRate[acc] = [...rate, now];
            const inv = { id: hex(randomBytes(6)), from: acc, fromNick: a0.nick ?? null, nickKey: nick.toLowerCase(), to: null, at: now, until: now + HUB_LIMITS.INVITE_TTL_MS, delivered: false };
            s.invites[inv.id] = inv;
            s.stats.invites = (s.stats.invites ?? 0) + 1;
            await this.save();
            this.send(ws, { t: "inviteSent", id: inv.id, nick, expiresInS: HUB_LIMITS.INVITE_TTL_MS / 1000 });
            return inv;
        });
        if (!pre) return this.armAlarm();
        // who is that nick (the backend: exists, blocked); outside the lock (a sleeping backend must not freeze the Hub)
        let target = null;
        const r = backendBase(this.env) ? await inviteCheck(this.env, acc, nick, this.fetchFn) : { ok: false, code: "no_route" };
        if (r.ok && r.found && !r.blocked) target = r.accountId;
        else if (!r.ok && r.code === "no_route") {
            // a backend without the route (or none at all, tests): only the nicks connected right now; no block list
            for (const w of this.sockets()) { const b = this.att(w); if (b.acc && !b.guest && String(b.nick ?? "").toLowerCase() === nick.toLowerCase()) { target = b.acc; break; } }
        }
        await this.withLock(async () => {
            await this.load();
            const s = this.s, now = this.now(), inv = s.invites[pre.id];
            if (!inv) return; // cancelled meanwhile
            if (!target || target === acc) return; // silent: "no_answer" at the deadline
            inv.to = target;
            // the other one had already invited this one: both want it -> the group is formed (its first inviter leads)
            const cross = Object.values(s.invites).find((x) => x.from === target && x.to === acc && x.delivered);
            if (cross) {
                delete s.invites[inv.id];
                this.send(ws, { t: "inviteResult", id: inv.id, result: "accepted" });
                await this.acceptInvite(cross);
                await this.save();
                return;
            }
            if (Object.values(s.invites).some((x) => x !== inv && x.from === acc && x.to === target)) return; // the same pair twice
            if (!this.online(target) || s.gone[target]) return;
            if ((s.invCool[`${acc}>${target}`] ?? 0) > now) return; // said no a moment ago
            if (s.byAcc[target]) return;
            const tp = s.partyOf[target] ? s.parties[s.partyOf[target]] : null;
            if (tp && tp.members.length >= 2) return;
            inv.delivered = true;
            const prof = this.att(ws).prof;
            const cfg = await this.cfg();
            this.sendAcc(target, { t: "invited", id: inv.id, from: { nick: inv.fromNick, letter: letterFor(prof?.points ?? 0, cfg.ranks, prof?.rank) }, expiresInS: Math.max(0, Math.ceil((inv.until - now) / 1000)) });
            await this.save();
        });
        await this.armAlarm();
    }

    // inviteReply {id, accept: true|false} from the invited account
    async onInviteReply(ws, m) {
        const acc = this.att(ws).acc;
        await this.withLock(async () => {
            await this.load();
            const s = this.s, inv = s.invites[m.id];
            if (!inv || inv.to !== acc || !inv.delivered) return this.err(ws, "no_such_invite");
            if (m.accept === true) await this.acceptInvite(inv);
            else {
                s.invCool[`${inv.from}>${inv.to}`] = this.now() + HUB_LIMITS.INVITE_DECLINE_COOL_MS;
                this.endInvite(inv, "declined", null); // decided: the inviter is told (ONLINE_DECISIONS l.240)
            }
            await this.save();
        });
        await this.armAlarm();
    }

    async onInviteCancel(ws, m) {
        const acc = this.att(ws).acc;
        await this.withLock(async () => {
            await this.load();
            const inv = this.s.invites[m.id];
            if (!inv || inv.from !== acc) return this.err(ws, "no_such_invite");
            this.endInvite(inv, "cancelled", "cancelled");
            await this.save();
        });
        await this.armAlarm();
    }

    // closes one invitation: the inviter hears `result`, the invited account (if it was told) hears inviteExpired `why`
    endInvite(inv, result, why) {
        delete this.s.invites[inv.id];
        if (result) this.sendAcc(inv.from, { t: "inviteResult", id: inv.id, result });
        if (why && inv.delivered && inv.to) this.sendAcc(inv.to, { t: "inviteExpired", id: inv.id, why });
    }
    // everything pending that involves `acc` as inviter (and, with alsoTo, as invited)
    cancelInvites(acc, why, alsoTo = false, except = null) {
        for (const x of Object.values(this.s.invites ?? {})) {
            if (x === except) continue;
            if (x.from === acc) this.endInvite(x, "cancelled", why);
            else if (alsoTo && x.to === acc) this.endInvite(x, x.delivered ? "no_answer" : null, why);
        }
    }

    async acceptInvite(inv) {
        const s = this.s, A = inv.from, B = inv.to;
        const pa = s.partyOf[A] ? s.parties[s.partyOf[A]] : null, pb = s.partyOf[B] ? s.parties[s.partyOf[B]] : null;
        const ok = this.online(A) && !s.gone[A] && !s.byAcc[A] && !s.byAcc[B] && (!pa || (pa.leader === A && pa.members.length === 1)) && (!pb || pb.members.length === 1);
        if (!ok) {
            this.endInvite(inv, "no_answer", "unavailable");
            return;
        }
        delete s.invites[inv.id];
        if (pb) await this.leaveParty(B, "left"); // B's own empty group goes away
        let p = pa;
        if (!p) {
            let code = partyCode();
            while (s.parties[code]) code = partyCode();
            p = s.parties[code] = { code, leader: A, members: [A], at: this.now() };
            s.partyOf[A] = code;
        }
        p.members.push(B);
        s.partyOf[B] = p.code;
        s.stats.invitesAccepted = (s.stats.invitesAccepted ?? 0) + 1;
        this.sendAcc(A, { t: "inviteResult", id: inv.id, result: "accepted" });
        for (const x of p.members) this.sendAcc(x, this.partyMsg(p, x));
        // the group is full: the rest of the pending invitations of both are over
        this.cancelInvites(A, "cancelled", true);
        this.cancelInvites(B, "cancelled", true);
    }

    // ---------- search ----------
    async onSearch(ws, m) {
        const a0 = this.att(ws), acc = a0.acc, now0 = this.now();
        const mode = m.mode, pr = m.prefs ?? {};
        if (!["ranked", "quick"].includes(mode) || (pr !== null && typeof pr !== "object")) return this.err(ws, "bad_search");
        const rankPref = pr.rank ?? "similar", conn = pr.conn ?? "any", nm = pr.nm ?? "any";
        if (!RANK_PREFS.includes(rankPref) || !CONN_PREFS.includes(conn) || !NM_PREFS.includes(nm)) return this.err(ws, "bad_search");
        const recent = (a0.srch ?? []).filter((t) => now0 - t < 60_000);
        if (recent.length >= HUB_LIMITS.SEARCHES_PER_MIN) return this.err(ws, "search_rate", { retryInMs: 60_000 - (now0 - recent[0]) });
        if (now0 - (a0.lastCancel ?? 0) < HUB_LIMITS.CANCEL_GAP_MS) return this.err(ws, "search_rate", { retryInMs: HUB_LIMITS.CANCEL_GAP_MS - (now0 - a0.lastCancel) });
        const cfg = await this.cfg();
        const ic = mode === "ranked" && backendBase(this.env) !== null ? await integrityConfig(this.env, this.fetchFn, this.now()) : null; // (antitrampas14, A6)
        // ranked: fresh profiles (points, cooldown) of the 1 or 2 accounts, read outside the lock (one backend call)
        if (mode === "ranked" && cfg.rankedEnabled) {
            await this.load();
            const code = this.s.partyOf[acc], members = code && this.s.parties[code] ? this.s.parties[code].members : [acc];
            const stale = members.filter((x) => { const w = this.socketsOf(x)[0]; const p = w && this.att(w).prof; return w && !this.att(w).guest && (!p || now0 - p.at > HUB_LIMITS.PROFILE_TTL_MS); });
            if (stale.length) {
                const r = await mmProfile(this.env, stale, this.fetchFn, this.env.__testProfileTimeoutMs);
                for (const x of stale) {
                    const p = r.ok ? r.byId.get(x) : null;
                    for (const w of this.socketsOf(x)) this.setAtt(w, { ...this.att(w), prof: p && p.ok ? { ...p, at: this.now() } : null });
                }
            }
        }
        await this.withLock(async () => {
            await this.load();
            const s = this.s, now = this.now(), a = this.att(ws);
            if (!a.acc) return;
            const code = s.partyOf[acc], party = code ? s.parties[code] : null;
            if (party && party.leader !== acc) return this.err(ws, "not_leader");
            const members = party ? party.members : [acc];
            const atts = members.map((x) => { const w = this.socketsOf(x)[0]; return w ? this.att(w) : null; });
            if (atts.some((x) => !x) || members.some((x) => s.gone[x])) return this.err(ws, "party_incomplete");
            if (members.some((x) => s.byAcc[x])) return this.err(ws, "already_searching");
            if (atts.some((x) => x.version !== a.version || x.fp !== a.fp || (x.build ?? "") !== (a.build ?? ""))) return this.err(ws, "party_version"); // (part rachajuego13: and the same build)
            if (mode === "ranked") {
                if (!cfg.rankedEnabled) return this.err(ws, "ranked_off");
                if (atts.some((x) => x.guest)) return this.err(ws, "ranked_needs_account");
                // (part antitrampas14, A6) only the panel's official builds play ranked (switch off by default = no check).
                // The game knows no special word for it: "ranked_off" ("Ranked is closed right now"), the reason beside it
                if (atts.some((x) => !rankedBuildOk(ic, x.build, x.fp))) return this.err(ws, "ranked_off", { reason: "build_not_ranked" });
                if (atts.some((x) => !x.prof)) return this.err(ws, "ranked_unavailable");
                const cd = atts.find((x) => x.prof.cooldownUntil && x.prof.cooldownUntil > now);
                if (cd) return this.err(ws, "cooldown", { untilS: Math.ceil((cd.prof.cooldownUntil - now) / 1000), who: cd.acc === acc ? "self" : "partner" });
                if (members.length === 2) {
                    const l = atts.map((x) => letterFor(x.prof.points, cfg.ranks, x.prof.rank));
                    if (rankGap(l[0], l[1]) > cfg.maxGroupRankGap) return this.err(ws, "group_rank_gap", { letters: l });
                }
            } else if (!cfg.quickEnabled) {
                return this.err(ws, "quick_off");
            }
            const t = {
                id: hex(randomBytes(8)), mode, nm: mode === "quick" ? nm : "on", rankPref: mode === "ranked" ? rankPref : "any",
                capMs: conn === "any" ? null : cfg.connMs[conn], conn, version: a.version, fp: a.fp, build: a.build ?? "", dev: atts.some((x) => x.dev),
                members: atts.map((x) => ({ acc: x.acc, nick: x.nick, points: x.prof?.points ?? 1000, rank: x.prof?.rank ?? null, geo: x.geo ?? null, guest: x.guest === true, history: x.prof?.history ?? null, streak: streakOf(x.prof) })),
                leader: acc, joinedAt: now, seq: (s.seq = (s.seq ?? 0) + 1), state: "queued", found: null, suggested: false, step: 0, party: code ?? null,
            };
            s.tickets[t.id] = t;
            for (const x of members) s.byAcc[x] = t.id;
            this.setAtt(ws, { ...a, srch: [...recent, now] });
            s.stats.searches++;
            this.sendTicket(t, this.queuedMsg(t, cfg));
            await this.plan(cfg);
            await this.save();
        });
        await this.armAlarm();
    }

    queuedMsg(t, cfg) {
        const waitS = Math.max(0, Math.floor((this.now() - t.joinedAt) / 1000));
        const w = t.mode === "ranked" ? windowAt(cfg.windows, waitS) : null;
        return { t: "queued", mode: t.mode, nm: t.mode === "quick" ? t.nm : undefined, since: t.joinedAt, waitS, window: w === null || w === Infinity ? null : w, group: t.members.length === 2 };
    }

    dropTicket(t, reason, perAcc = null) {
        const s = this.s;
        delete s.tickets[t.id];
        for (const m of t.members) if (s.byAcc[m.acc] === t.id) delete s.byAcc[m.acc];
        for (const m of t.members) this.sendAcc(m.acc, { t: "dropped", reason: perAcc?.(m.acc) ?? reason });
    }

    async onCancel(ws) {
        const acc = this.att(ws).acc;
        await this.withLock(async () => {
            await this.load();
            const s = this.s, t = s.tickets[s.byAcc[acc]];
            this.setAtt(ws, { ...this.att(ws), lastCancel: this.now() });
            if (!t) return this.err(ws, "not_searching");
            if (t.state === "found") await this.resolveFound(t.found, new Set([acc]));
            else this.dropTicket(t, "cancelled");
            await this.save();
        });
        await this.armAlarm();
    }

    // ---------- planning ----------
    histFor(tickets) {
        // the Hub's own histories + what the backend sent with each profile (union by session, newest first)
        const s = this.s, opp = {}, par = {};
        for (const t of tickets) for (const m of t.members) {
            const mine = (rec, extra) => {
                const seen = new Set(), out = [];
                for (const e of [...(rec?.[m.acc]?.entries ?? []), ...(extra ?? [])]) if (e && e.sessionId && !seen.has(e.sessionId)) { seen.add(e.sessionId); out.push(e); }
                return out;
            };
            const o = mine(s.hist.opponents, m.history?.opponents), p = mine(s.hist.partners, m.history?.partners);
            if (o.length) opp[m.acc] = { entries: o };
            if (p.length) par[m.acc] = { entries: p };
        }
        return { opponents: opp, partners: par };
    }

    // the queues never mixed: the waiting tickets by mode, version, fingerprint, dev and build
    queuesNow() {
        const keys = new Map();
        for (const t of Object.values(this.s.tickets)) {
            if (t.state !== "queued") continue;
            const k = `${t.mode}|${t.version}|${t.fp}|${t.dev ? 1 : 0}|${t.build ?? ""}`; // (part rachajuego13: only the same build meets)
            if (!keys.has(k)) keys.set(k, []);
            keys.get(k).push(t);
        }
        return keys;
    }
    ticketView(t) {
        return {
            id: t.id, joinedAt: t.joinedAt, seq: t.seq, accounts: t.members.map((m) => m.acc), rankPref: t.rankPref, capMs: t.capMs, nm: t.nm,
            points: Object.fromEntries(t.members.map((m) => [m.acc, m.points])), geo: Object.fromEntries(t.members.map((m) => [m.acc, m.geo])),
        };
    }
    // the planner's context of one queue (plan; and the search page's boxes, qFills)
    queueCtx(k, list, cfg, now, incompat) {
        if (!k.startsWith("ranked|")) return { now, cfg, incompat };
        // a valid history needs real account ids: dev / guest queues run without histories
        const s = this.s, withHist = list.every((t) => t.members.every((m) => /^[0-9a-f]{24}$/.test(m.acc)));
        const unresolved = Object.values(s.live).filter((L) => L.mode === "ranked").map((L) => ({ sessionId: L.ref, teamA: L.teams[0], teamB: L.teams[1], soloPairs: L.soloPairs }));
        return { now, cfg, hist: withHist ? this.histFor(list) : {}, unresolved: withHist ? unresolved : [], incompat, candidates: HUB_LIMITS.CANDIDATES };
    }

    // ---------- (part buscando102) how many are searching: queueCounts (menu) and searchFill (search page) ----------
    // queueCounts {ranked, quick}: the accounts searching now (waiting or in a "Match found") in the queues this copy can
    // meet (its version, fingerprint, dev and build; quick: New mechanics on, off and any together). Nothing else.
    qCounts() {
        const out = new Map();
        for (const t of Object.values(this.s.tickets)) {
            if (t.state !== "queued" && t.state !== "found") continue;
            const k = `${t.version}|${t.fp}|${t.dev ? 1 : 0}|${t.build ?? ""}`;
            const c = out.get(k) ?? { ranked: 0, quick: 0 };
            c[t.mode === "ranked" ? "ranked" : "quick"] += t.members.length;
            out.set(k, c);
        }
        return out;
    }
    // searchFill {n, of:4}: each waiting ticket's boxes (mm.js fillOf: itself + who could play with it, at most 3)
    qFills(cfg, now) {
        const out = new Map(), incompat = new Set(this.s.incompat.filter((x) => x.until > now).map((x) => x.k));
        for (const [k, list] of this.queuesNow()) {
            const ctx = this.queueCtx(k, list, cfg, now, incompat), mode = k.startsWith("ranked|") ? "ranked" : "quick";
            const views = list.map((t) => this.ticketView(t)).sort((a, b) => a.joinedAt - b.joinedAt || (a.seq ?? 0) - (b.seq ?? 0));
            for (const v of views) out.set(v.id, fillOf(v, views, ctx, mode, QC_LIMITS.SCAN));
        }
        return out;
    }
    // After every event that can change them: to each connection that asked (welcome.qc) the value it should see now, when
    // it changed. In the menu: queueCounts; searching (waiting): searchFill; in a "Match found" or a match: nothing (and
    // told again when it is back). Outgoing messages only (no request is counted), no storage written, no alarm.
    async qSync() {
        if (!this.sockets().some((w) => this.att(w).qc)) return;
        const cfg = await this.cfg();
        await this.withLock(async () => {
            await this.load();
            this.qPush(cfg);
        });
    }
    qPush(cfg) {
        const s = this.s, now = this.now();
        let counts = null, fills = null, later = Infinity;
        for (const w of this.sockets()) {
            const a = this.att(w);
            if (!a.acc || !a.qc) continue;
            const t = s.tickets[s.byAcc[a.acc]];
            let kind = null, msg = null;
            if (t && t.state === "queued") {
                fills ??= this.qFills(cfg, now);
                kind = "qf";
                msg = { t: "searchFill", n: fills.get(t.id) ?? Math.min(3, t.members.length), of: 4 };
            } else if (!t && a.st !== "match" && !Object.values(s.live).some((L) => (L.accounts ?? []).includes(a.acc))) {
                counts ??= this.qCounts();
                const c = counts.get(`${a.version}|${a.fp}|${a.dev ? 1 : 0}|${a.build ?? ""}`) ?? { ranked: 0, quick: 0 };
                kind = "qc";
                msg = { t: "queueCounts", ranked: c.ranked, quick: c.quick };
            }
            const v = !msg ? null : kind === "qf" ? String(msg.n) : `${msg.ranked},${msg.quick}`; // (compact: an attachment holds 2 KB)
            let dirty = false;
            // what is not shown now is forgotten: it is told again (fresh) when the player is back on that page
            for (const k of ["qc", "qf"]) if (k !== kind && (a[k + "V"] ?? null) !== null) { a[k + "V"] = null; dirty = true; }
            if (kind && (a[kind + "V"] ?? null) !== v) {
                const at = a[kind + "At"] ?? 0;
                if (now - at < QC_LIMITS.MIN_MS) later = Math.min(later, at + QC_LIMITS.MIN_MS - now);
                else {
                    this.send(w, msg);
                    a[kind + "V"] = v;
                    a[kind + "At"] = now;
                    dirty = true;
                }
            }
            if (dirty) this.setAtt(w, a); // (the attachment: memory of the connection, not storage)
        }
        if (later !== Infinity) this.qLater(later);
    }
    // one deferred push at a time (in memory; at most MIN_MS: the Hub stays awake that long, never an alarm)
    qLater(ms) {
        if (this.qTimer) return;
        this.qTimer = true;
        this.qWait = (this.env.__testQSleep ?? this.sleep)(Math.max(1, ms)).then(() => { this.qTimer = false; return this.qSync(); }).catch(() => { this.qTimer = false; });
    }

    async plan(cfg) {
        const s = this.s, now = this.now();
        cfg ??= await this.cfg();
        s.incompat = s.incompat.filter((x) => x.until > now);
        const incompat = new Set(s.incompat.map((x) => x.k));
        const keys = this.queuesNow();
        const view = (t) => this.ticketView(t);
        for (const [k, list] of keys) {
            if (k.startsWith("ranked|")) {
                const ctx = this.queueCtx(k, list, cfg, now, incompat);
                for (const mt of planRanked(list.map(view), ctx)) await this.makeFound(mt, "ranked", "on", cfg);
            } else {
                const taken = new Set();
                for (const nm of ["on", "off"]) { // "any" is in both; "on" first: when they clash, "on" wins
                    const sub = list.filter((t) => !taken.has(t.id) && s.tickets[t.id]?.state === "queued" && (t.nm === nm || t.nm === "any"));
                    for (const mt of planQuick(sub.map(view), { now, cfg, incompat })) {
                        mt.tickets.forEach((id) => taken.add(id));
                        await this.makeFound(mt, "quick", nm, cfg);
                    }
                }
            }
        }
    }

    foundMsg(f, cfg) {
        const member = (acc) => {
            for (const id of f.tickets) for (const m of this.s.tickets[id]?.members ?? []) if (m.acc === acc) return m;
            return null;
        };
        return {
            t: "found", key: f.key, mode: f.mode, nm: f.mode === "quick" ? f.nm : undefined,
            acceptInS: Math.max(0, Math.ceil((f.deadline - this.now()) / 1000)), accepted: f.accepted.length, of: 4,
            teams: f.teams.map((team) => team.map((acc) => { const m = member(acc); return { nick: m?.nick ?? null, letter: letterFor(m?.points ?? 0, cfg.ranks, m?.rank) }; })),
        };
    }

    async makeFound(mt, mode, nm, cfg) {
        const s = this.s, now = this.now();
        const f = { key: hex(randomBytes(8)), mode, nm, tickets: mt.tickets, teams: mt.teams, soloPairs: mt.soloPairs, capMs: mt.capMs, estMs: mt.estMs, diff: mt.diff, deadline: now + cfg.acceptS * 1000, accepted: [], createdAt: now };
        s.found[f.key] = f;
        for (const id of f.tickets) { s.tickets[id].state = "found"; s.tickets[id].found = f.key; }
        s.stats.found++;
        const msg = this.foundMsg(f, cfg);
        for (const id of f.tickets) this.sendTicket(s.tickets[id], msg);
    }

    // ---------- accept / decline ----------
    async onAccept(ws, m) {
        const acc = this.att(ws).acc;
        await this.withLock(async () => {
            await this.load();
            const s = this.s, f = s.found[m.key];
            const accs = f ? f.teams.flat() : [];
            if (!f || !accs.includes(acc)) return this.err(ws, "no_such_found");
            if (!f.accepted.includes(acc)) f.accepted.push(acc);
            for (const x of accs) this.sendAcc(x, { t: "foundStatus", key: f.key, accepted: f.accepted.length, of: 4 });
            if (f.accepted.length === 4) await this.launch(f);
            await this.save();
        });
        await this.armAlarm();
    }

    async onDecline(ws, m) {
        const acc = this.att(ws).acc;
        await this.withLock(async () => {
            await this.load();
            const f = this.s.found[m.key];
            if (!f || !f.teams.flat().includes(acc)) return this.err(ws, "no_such_found");
            await this.resolveFound(f.key, new Set([acc]));
            await this.save();
        });
        await this.armAlarm();
    }

    // Whoever did not accept leaves the queue (no points); in ranked the miss is reported to the backend (3 in 15 min =
    // 5 min without ranked, applied there). The others go back to the queue with their original waiting time.
    async resolveFound(key, missing) {
        const s = this.s, f = s.found[key];
        if (!f) return;
        delete s.found[key];
        for (const id of f.tickets) {
            const t = s.tickets[id];
            if (!t) continue;
            const miss = t.members.filter((m) => missing.has(m.acc));
            if (miss.length) {
                this.dropTicket(t, "partner_not_accepted", (x) => (missing.has(x) ? "not_accepted" : "partner_not_accepted"));
                if (f.mode === "ranked") {
                    for (const m of miss) {
                        if (!/^[0-9a-f]{24}$/.test(m.acc)) continue;
                        s.stats.misses++;
                        await this.enqueue(`pen:${key}:${m.acc}`, "/tagteam/ingest/penalty", { accountId: m.acc, kind: "accept_miss", matchRef: `mf-${key}`, idemKey: `mf-${key}:accept_miss:${m.acc}` });
                    }
                }
            } else {
                t.state = "queued";
                t.found = null;
                s.stats.requeued++;
                this.sendTicket(t, { t: "requeued", reason: "other_not_accepted", since: t.joinedAt, waitS: Math.floor((this.now() - t.joinedAt) / 1000) });
            }
        }
        await this.plan();
    }

    // All 4 accepted: the Match object is created with everything fixed by the server, each copy gets its pass.
    async launch(f) {
        const s = this.s, now = this.now(), cfg = await this.cfg();
        const tickets = f.tickets.map((id) => s.tickets[id]);
        const memberOf = (acc) => tickets.flatMap((t) => t.members).find((m) => m.acc === acc);
        const ticketOf = (acc) => tickets.find((t) => t.members.some((m) => m.acc === acc));
        const order = (team) => team.slice().sort((x, y) => {
            const tx = ticketOf(x), ty = ticketOf(y);
            if (tx === ty && tx.members.length === 2) return tx.leader === x ? -1 : 1; // the group's leader leads its team
            return (memberOf(y).points - memberOf(x).points) || (x < y ? -1 : 1);
        });
        const teams = [order(f.teams[0]), order(f.teams[1])];
        const slotsAcc = [...teams[0], ...teams[1]];
        const passes = slotsAcc.map(() => hex(randomBytes(16)));
        const id = hex(randomBytes(16)), ref = newSessionId();
        const v = tickets[0];
        const body = {
            // (W1d) fight cap only in ranked; quick: key absent = no cap (unlimited rematches)
            id, ref, mode: f.mode, nm: f.nm, version: v.version, fp: v.fp, build: v.build ?? "", maxFights: f.mode === "ranked" ? cfg.maxFights : undefined, capMs: f.capMs, marginMs: cfg.latencyMarginMs,
            selectMaxS: cfg.selectMaxS, backendMm: this.backendMm === true,
            rules: { ...cfg.rules, newMechanics: f.mode === "ranked" ? true : f.nm === "on" },
            teamOrigin: teams.map((tm) => (ticketOf(tm[0]) === ticketOf(tm[1]) ? "group" : "solo")), soloPairs: f.soloPairs,
            slots: await Promise.all(slotsAcc.map(async (acc, k) => { const m = memberOf(acc); return { accountId: m.guest ? null : acc, hubAcc: acc, guest: m.guest, nick: m.nick, team: k < 2 ? 0 : 1, passHash: await sha256hex(passes[k]), ...(m.streak ? { streak: m.streak } : {}), ...(m.rank ? { rank: m.rank } : {}) }; })), // (part puntos15: rank)
        };
        let ok = false;
        try {
            const stub = this.env.MATCH.get(this.env.MATCH.idFromName(`mm:${id}`));
            const r = await stub.fetch(new Request("https://match/mm-create", { method: "POST", headers: { "content-type": "application/json" }, body: JSON.stringify(body) }));
            ok = r.status === 200;
        } catch { ok = false; }
        delete s.found[f.key];
        if (!ok) {
            for (const t of tickets) { t.state = "queued"; t.found = null; this.sendTicket(t, { t: "requeued", reason: "server_busy", since: t.joinedAt, waitS: Math.floor((now - t.joinedAt) / 1000) }); }
            return;
        }
        for (const t of tickets) { delete s.tickets[t.id]; for (const m of t.members) delete s.byAcc[m.acc]; }
        s.live[ref] = {
            ref, id, mode: f.mode, nm: f.nm, teams, soloPairs: f.soloPairs, at: now, accounts: slotsAcc,
            tickets: tickets.map((t) => ({ ...t, state: "queued", found: null })),
        };
        s.stats.launched++;
        slotsAcc.forEach((acc, k) => this.sendAcc(acc, {
            t: "matched", key: f.key, url: `/v1/match/${id}`, pass: passes[k], slot: k, team: k < 2 ? 0 : 1, mode: f.mode,
            nm: f.mode === "quick" ? f.nm : undefined, rules: body.rules, maxFights: f.mode === "ranked" ? cfg.maxFights : undefined,
        }));
    }

    // ---------- the Match object tells how it ended (match.js tellHub) ----------
    // {ref, reason, counted, requeue, drop:[acc], incompat:[a,b]|null}
    async onOutcome(o) {
        if (!o || typeof o.ref !== "string") return { ok: false };
        const res = await this.withLock(async () => {
            await this.load();
            const s = this.s, L = s.live[o.ref], now = this.now();
            if (!L) return { ok: false, why: "unknown" };
            delete s.live[o.ref];
            s.stats.outcomes++;
            const cfg = await this.cfg();
            if (o.counted === true && L.mode === "ranked" && L.accounts.every((a) => /^[0-9a-f]{24}$/.test(a))) {
                s.hist = applySessionOutcome(s.hist, { sessionId: L.ref, teamA: L.teams[0], teamB: L.teams[1], at: L.at, soloPairs: L.soloPairs }, "finished",
                    { historyLength: cfg.historyLength, partnerHistoryLength: cfg.partnerHistoryLength });
            }
            if (Array.isArray(o.incompat) && o.incompat.length === 2 && o.incompat.every((a) => L.accounts.includes(a))) s.incompat.push({ k: pairKey(o.incompat[0], o.incompat[1]), until: now + HUB_LIMITS.INCOMPAT_MS });
            const drop = new Set(Array.isArray(o.drop) ? o.drop : []);
            if (o.requeue === true) {
                for (const snap of L.tickets) {
                    if (snap.members.some((m) => drop.has(m.acc))) {
                        for (const m of snap.members) if (!drop.has(m.acc)) this.sendAcc(m.acc, { t: "dropped", reason: "partner_left" });
                        continue;
                    }
                    if (snap.members.some((m) => s.byAcc[m.acc])) continue; // already searching again by itself
                    const t = { ...snap, state: "queued", found: null, requeueReason: String(o.reason ?? "") };
                    if (t.members.every((m) => this.online(m.acc) && !s.gone[m.acc])) {
                        this.queueAgain(t, String(o.reason ?? ""));
                    } else {
                        for (const m of t.members) s.parked[m.acc] = { t, until: now + HUB_LIMITS.PARK_MS, reason: String(o.reason ?? "") };
                    }
                }
                await this.plan(cfg);
            }
            await this.save();
            return { ok: true };
        });
        await this.armAlarm();
        await this.qSync(); // (part buscando102) the room's 4 left the menu's count; a requeue is searching again
        return res;
    }
    // ---------- (part Q) the admin panel's live view of the queue: read only, no account ids, no keys ----------
    async onProgress(o) {
        if (!o || typeof o.ref !== "string" || !Number.isInteger(o.fightsDone) || o.fightsDone < 0 || o.fightsDone > 1000) return;
        await this.withLock(async () => {
            await this.load();
            const L = this.s.live[o.ref];
            if (!L || (L.fightsDone ?? 0) >= o.fightsDone) return;
            L.fightsDone = o.fightsDone;
            await this.save();
        });
    }

    async adminQueue() {
        await this.load();
        const cfg = await this.cfg();
        const s = this.s, now = this.now(), lim = ADMIN_LIMITS;
        const nick = (v) => (typeof v === "string" ? v.slice(0, 32) : null);
        const person = (m) => (m.guest
            ? { nick: nick(m.nick), points: null, letter: null, guest: true }
            : { nick: nick(m.nick), points: Number.isFinite(m.points) ? m.points : null, letter: letterFor(m.points ?? 0, cfg.ranks, m.rank), guest: false });
        const capName = (t) => t.conn ?? (t.capMs === null || t.capMs === undefined ? "any" : t.capMs <= cfg.connMs.best ? "best" : "good");
        const median = (xs) => {
            if (!xs.length) return null;
            const a = xs.slice().sort((x, y) => x - y), k = a.length >> 1;
            return a.length % 2 ? a[k] : Math.round((a[k - 1] + a[k]) / 2);
        };
        const fin = (w) => (w === Infinity || w === null ? null : w);
        const queues = new Map();
        for (const t of Object.values(s.tickets)) {
            if (t.state !== "queued") continue;
            const k = `${t.mode}|${t.version}|${t.fp}|${t.dev ? 1 : 0}`;
            if (!queues.has(k)) queues.set(k, { mode: t.mode, version: String(t.version), fp: String(t.fp).slice(0, 8), dev: t.dev === true, list: [] });
            queues.get(k).list.push(t);
        }
        const entries = [];
        const out = [...queues.values()].map((q) => {
            const waits = q.list.map((t) => Math.max(0, Math.floor((now - t.joinedAt) / 1000)));
            const minWait = waits.length ? Math.min(...waits) : 0;
            // the window that rules a match = the one of the entry that waited LEAST (mm.js planRanked)
            const window = q.mode === "ranked" ? fin(windowAt(cfg.windows, minWait)) : null;
            for (const t of q.list) {
                const waitS = Math.max(0, Math.floor((now - t.joinedAt) / 1000));
                entries.push({
                    queue: `${q.mode}|${q.version}|${q.fp}|${q.dev ? 1 : 0}`, waitS, since: t.joinedAt,
                    kind: t.members.length === 2 ? "group" : "solo", members: t.members.map(person),
                    rankPref: q.mode === "ranked" ? t.rankPref : null, conn: capName(t), nm: q.mode === "quick" ? t.nm : "on",
                    window: q.mode === "ranked" ? (t.rankPref === "any" ? null : fin(windowAt(cfg.windows, waitS))) : null,
                });
            }
            return {
                queue: `${q.mode}|${q.version}|${q.fp}|${q.dev ? 1 : 0}`, mode: q.mode, version: q.version, fp: q.fp, dev: q.dev,
                entries: q.list.length, accounts: q.list.reduce((n, t) => n + t.members.length, 0),
                groups: q.list.filter((t) => t.members.length === 2).length,
                nm: q.mode === "quick" ? { on: q.list.filter((t) => t.nm === "on").length, off: q.list.filter((t) => t.nm === "off").length, any: q.list.filter((t) => t.nm === "any").length } : null,
                longestWaitS: waits.length ? Math.max(...waits) : 0, medianWaitS: median(waits), window,
            };
        });
        out.sort((a, b) => (a.dev - b.dev) || (a.mode === b.mode ? 0 : a.mode === "ranked" ? -1 : 1) || cmpVersion(b.version, a.version) || (a.fp < b.fp ? -1 : 1));
        entries.sort((a, b) => b.waitS - a.waitS);
        const member = (acc) => {
            for (const t of Object.values(s.tickets)) for (const m of t.members) if (m.acc === acc) return m;
            return null;
        };
        const found = Object.values(s.found).sort((a, b) => a.deadline - b.deadline).map((f) => ({
            mode: f.mode, nm: f.mode === "quick" ? f.nm : null, acceptInS: Math.max(0, Math.ceil((f.deadline - now) / 1000)),
            accepted: f.accepted.length, of: 4, diff: Number.isFinite(f.diff) ? f.diff : null,
            teams: f.teams.map((team) => team.map((acc) => { const m = member(acc); return m ? { ...person(m), accepted: f.accepted.includes(acc) } : { nick: null, points: null, letter: null, guest: false, accepted: f.accepted.includes(acc) }; })),
        }));
        const live = Object.values(s.live).sort((a, b) => a.at - b.at).map((L) => {
            const snap = (acc) => { for (const t of L.tickets ?? []) for (const m of t.members) if (m.acc === acc) return m; return null; };
            return {
                mode: L.mode, nm: L.mode === "quick" ? L.nm : null, ageS: Math.max(0, Math.floor((now - L.at) / 1000)),
                fightsDone: Number.isInteger(L.fightsDone) ? L.fightsDone : 0, maxFights: L.mode === "ranked" ? cfg.maxFights : null,
                teams: L.teams.map((team) => team.map((acc) => { const m = snap(acc); return m ? person(m) : { nick: null, points: null, letter: null, guest: false }; })),
            };
        });
        return {
            v: 1, serverTime: now,
            config: { rankedEnabled: cfg.rankedEnabled, quickEnabled: cfg.quickEnabled, windows: cfg.windows, acceptS: cfg.acceptS, ranks: cfg.ranks, maxFights: cfg.maxFights },
            totals: {
                queues: out.length, entries: entries.length, accounts: out.reduce((n, q) => n + q.accounts, 0),
                found: found.length, live: live.length, connected: this.sockets().filter((w) => this.att(w).acc).length,
            },
            queues: out,
            entries: entries.slice(0, lim.ENTRIES), found: found.slice(0, lim.FOUND), live: live.slice(0, lim.LIVE),
            truncated: { entries: Math.max(0, entries.length - lim.ENTRIES), found: Math.max(0, found.length - lim.FOUND), live: Math.max(0, live.length - lim.LIVE) },
            limits: { entries: lim.ENTRIES, found: lim.FOUND, live: lim.LIVE },
        };
    }

    queueAgain(t, reason) {
        const s = this.s;
        s.tickets[t.id] = t;
        for (const m of t.members) { s.byAcc[m.acc] = t.id; delete s.parked[m.acc]; }
        s.stats.requeued++;
        this.sendTicket(t, { t: "requeued", reason, since: t.joinedAt, waitS: Math.floor((this.now() - t.joinedAt) / 1000) });
    }
    restoreParked(acc) {
        const s = this.s, p = s.parked[acc];
        if (!p || p.until <= this.now()) { delete s.parked[acc]; return; }
        if (p.t.members.every((m) => m.acc === acc || this.online(m.acc)) && !p.t.members.some((m) => s.byAcc[m.acc])) this.queueAgain(p.t, p.reason);
    }

    // ---------- disconnects ----------
    async onDrop(ws) {
        const a = this.att(ws);
        if (!a.acc) return;
        await this.withLock(async () => {
            await this.load();
            if (this.socketsOf(a.acc).some((w) => w !== ws)) return;
            this.setAtt(ws, { ...a, acc: null });
            this.s.gone[a.acc] = this.now();
            this.cancelInvites(a.acc, "cancelled"); // (W1b) an inviter that leaves the online menu takes its invitations along
            this.pushPresence(a.acc); // (part friends) its friends see it offline
            await this.save();
        });
        await this.armAlarm();
    }

    // ---------- persistent outbox (accept misses) ----------
    async enqueue(id, path, body) {
        const key = `ob:${id}`;
        if (await this.storage.get(key)) return;
        const now = this.now();
        this.s.obSeq = (this.s.obSeq ?? 0) + 1;
        await this.storage.put(key, { id, path, body, tries: 0, next: now, firstAt: now, seq: this.s.obSeq });
        if (!this.s.obNext || this.s.obNext > now) this.s.obNext = now;
    }
    async flushOutbox() {
        if (this.flushing) return;
        this.flushing = true;
        try {
            const now0 = this.now();
            const items = [...(await this.storage.list({ prefix: "ob:" })).entries()].sort(([, x], [, y]) => x.seq - y.seq).filter(([, it]) => it.next <= now0);
            for (const [key, it] of items) {
                const res = await postIngestFull(this.env, it.path, it.body, this.fetchFn), r = res.verdict;
                // (W1c) the backend answers the account's cooldown (3rd accept miss in 15 min): the next ranked search
                // of that account sees it at once, without waiting for its profile to be read again
                if (r === "done" && it.path === "/tagteam/ingest/penalty" && res.json && "cooldownUntil" in res.json) {
                    const until = res.json.cooldownUntil === null ? null : Date.parse(res.json.cooldownUntil);
                    for (const w of this.socketsOf(it.body.accountId)) { const a = this.att(w); if (a.prof) this.setAtt(w, { ...a, prof: { ...a.prof, cooldownUntil: Number.isFinite(until) ? until : null } }); }
                }
                const now = this.now();
                if (r === "done" || r === "drop" || now - it.firstAt > 48 * 3600_000) { await this.storage.delete(key); continue; }
                it.tries++;
                it.next = now + Math.min(10 * 60_000, 5000 * 2 ** (it.tries - 1));
                await this.storage.put(key, it);
                break;
            }
        } finally {
            await this.withLock(async () => {
                await this.load();
                const rest = [...(await this.storage.list({ prefix: "ob:" })).values()];
                this.s.obNext = rest.length ? Math.min(...rest.map((x) => x.next)) : null;
                await this.save();
            });
            this.flushing = false;
        }
    }

    // ---------- alarm: every deadline ----------
    nextDeadline(cfg) {
        const s = this.s, now = this.now(), d = [];
        if (s.obNext) d.push(s.obNext);
        for (const f of Object.values(s.found)) d.push(f.deadline);
        for (const t of Object.values(s.tickets)) {
            if (t.state !== "queued" || t.mode !== "ranked") continue;
            const n = nextStepAt(cfg.windows, t.joinedAt, now);
            if (n) d.push(n);
            if (!t.suggested) d.push(t.joinedAt + cfg.suggestQuickS * 1000);
        }
        for (const at of Object.values(s.gone)) d.push(at + HUB_LIMITS.TICKET_GRACE_MS);
        for (const p of Object.values(s.parked)) d.push(p.until);
        for (const L of Object.values(s.live)) d.push(L.at + HUB_LIMITS.LIVE_TTL_MS);
        for (const inv of Object.values(s.invites ?? {})) d.push(inv.until);
        for (const w of this.sockets()) { const a = this.att(w); if (!a.acc && !a.helloBusy && !a.replaced) d.push((a.at ?? 0) + HUB_LIMITS.AUTH_TIMEOUT_MS); }
        return d.length ? Math.min(...d) : null;
    }
    async armAlarm() {
        await this.load();
        const cfg = await this.cfg();
        const t = this.nextDeadline(cfg);
        if (t === null) { try { await this.storage.deleteAlarm(); } catch { /* */ } return; }
        const cur = await this.storage.getAlarm();
        if (cur === null || cur === undefined || cur > t || cur < this.now()) await this.storage.setAlarm(Math.max(t, this.now()));
    }
    async alarm() {
        await this.withLock(async () => {
            await this.load();
            const s = this.s, now = this.now(), cfg = await this.cfg();
            s.stats.alarms++;
            for (const w of this.sockets()) {
                const a = this.att(w);
                if (!a.acc && !a.helloBusy && !a.replaced && now - (a.at ?? 0) >= HUB_LIMITS.AUTH_TIMEOUT_MS) this.fail(w, "hello_timeout");
            }
            for (const f of Object.values(s.found)) {
                if (now >= f.deadline) await this.resolveFound(f.key, new Set(f.teams.flat().filter((x) => !f.accepted.includes(x))));
            }
            for (const [acc, at] of Object.entries(s.gone)) {
                if (now < at + HUB_LIMITS.TICKET_GRACE_MS) continue;
                delete s.gone[acc];
                if (this.online(acc)) continue;
                delete s.fr[acc]; // (part friends) read again at its next hello
                const t = s.tickets[s.byAcc[acc]];
                if (t && t.state === "queued") this.dropTicket(t, "partner_gone", (x) => (x === acc ? "gone" : "partner_gone"));
                if (s.partyOf[acc]) await this.leaveParty(acc, "gone");
            }
            for (const [acc, p] of Object.entries(s.parked)) if (p.until <= now) delete s.parked[acc];
            for (const [ref, L] of Object.entries(s.live)) if (now >= L.at + HUB_LIMITS.LIVE_TTL_MS) delete s.live[ref];
            for (const inv of Object.values(s.invites)) if (now >= inv.until) this.endInvite(inv, "no_answer", "timeout");
            for (const [k, until] of Object.entries(s.invCool)) if (until <= now) delete s.invCool[k];
            for (const [k, list] of Object.entries(s.invRate)) { const r = list.filter((t) => now - t < 60_000); if (r.length) s.invRate[k] = r; else delete s.invRate[k]; }
            for (const side of ["opponents", "partners"]) for (const [acc, rec] of Object.entries(s.hist[side])) {
                if (!(rec?.entries ?? []).some((e) => now - e.at < HUB_LIMITS.HIST_KEEP_MS)) delete s.hist[side][acc];
            }
            for (const t of Object.values(s.tickets)) {
                if (t.state !== "queued" || t.mode !== "ranked") continue;
                const waitS = (now - t.joinedAt) / 1000;
                const step = cfg.windows.filter(([sec]) => waitS >= sec).length - 1;
                if (step !== t.step) { t.step = step; this.sendTicket(t, this.queuedMsg(t, cfg)); }
                if (!t.suggested && waitS >= cfg.suggestQuickS) { t.suggested = true; this.sendTicket(t, { t: "suggest", quick: true, waitS: Math.floor(waitS) }); }
            }
            await this.plan(cfg);
            await this.save();
        });
        if (this.s?.obNext && this.s.obNext <= this.now()) await this.flushOutbox();
        await this.armAlarm();
        await this.qSync(); // (part buscando102) a window step, a search dropped after its grace, a Match found that ended
    }
}
