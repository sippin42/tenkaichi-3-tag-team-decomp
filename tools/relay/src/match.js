// Match Durable Object: the meeting point of ONE online session of 4 copies of the game (Tag Team part 273, D2).
// One instance per 5-character lobby code. Protocol: PROTOCOL.md (same folder's parent). It never carries game
// traffic: the 4 copies talk to each other directly (or through Cloudflare TURN); this object only
//   - lets them meet (code, slots in arrival order, same game version and disc fingerprint),
//   - hands out the session key, everyone's candidates, ephemeral TURN credentials and a common punch instant (T0),
//   - decides the route of each of the 6 links from what both ends measured (direct unless TURN is clearly better),
//   - collects the 4 copies' results, checks they agree and reports to the backend with persistent retries,
//   - (part C1) passes on to the copies that ask for it (hello "caps") what the other players wear (backend's
//     /ingest/cosmetics/session, once per fight) and each player's own Zeni of the fight (answer of /ingest/match).
//   - (part W1) a MATCHMAKER room ("mm"): created by the Hub with everything fixed by the server (the 4 accounts, slots,
//     teams, mode ranked / quick, rules) and entered with a one-use pass per copy instead of a code; the fight's teams are
//     checked against the server's, a result needs copies of BOTH teams, at most maxFights fights in ranked (quick: no cap), the room closes
//     without blame on bad latency / no-show, selector penalties (-40) come from the culprit or from copies of both
//     teams and are reported to the backend, a surrender (leave why 3) is a normal defeat; the Hub hears the outcome.
//   - (part C-T) freezes the end-of-match awards rules (backend's /public/tags, cached 60 s) when the session starts:
//     the same table goes in "start" to every copy that asked for it (hello caps "tags") and its version goes with each
//     fight to /ingest/match (tagsVersion). No table (backend away, none cached) = no "tags" and no tagsVersion.
// WebSocket hibernation API: the object sleeps between messages; its state lives in storage ("s" + "ob:*" keys).

import { backendBase, chatFilterVersion, cosmeticsSession, getChatFilter, getStatus, getTags, integrityConfig, mmProfile, postIngestFull, tvConfig, verifySession } from "./backend.js";
import { CHAT_CHANNELS, CHAT_LIMITS, chatRate, cleanLine, compileSevere, maskLine } from "./chat.js";
import { CAPS, COSM_LIMITS, expiresOf, parseCaps, peerMessages, readSession, selfMessage, zeniMessage } from "./cosmetics.js";
import { HUB_NAME } from "./hub.js";
import { sendPoints, sendSurrenderPreview } from "./points.js"; // (part puntos15)
import { previewSurrender } from "./backend.js"; // (part puntos15)
import { clampTurnTtl, mintTurn, turnConfigured } from "./turn.js";
import { FP_RE, VERSION_RE, buildOf, canonical, cmpVersion, guestGate, guestIdentity, guestsAllowed, hex, isInt, isNum, newSessionId, parseAddr, randomBytes, sha256hex, streakOf } from "./util.js";

export const PROTO = 1;
export const LIMITS = Object.freeze({
    MSG_MAX_BYTES: 8192,          // one incoming message
    MSG_RATE_N: 20,               // at most 20 messages ...
    MSG_RATE_WINDOW_MS: 10_000,   // ... per 10 s per connection
    SOCKETS_MAX: 12,              // open connections per session (4 players + 4 spectators + reconnections / late arrivals)
    AUTH_TIMEOUT_MS: 30_000,      // a connection must say hello within 30 s (plus the backend wait)
    BACKEND_WAIT_MS: 90_000,      // how long a hello waits for a sleeping backend (Render free: ~1 min to wake)
    LOBBY_TTL_MS: 15 * 60_000,    // a lobby that never fills is closed after 15 min; its code is free again
    SESSION_TTL_MS: 4 * 3600_000, // a session never lives longer than 4 h
    GRACE_MS: 60_000,             // a player that drops has 60 s to come back before counting as gone
    ALL_GONE_MS: 5 * 60_000,      // everyone disconnected for 5 min: the session is closed
    RESULT_WAIT_MS: 60_000,       // after the first result of a fight, wait at most 60 s for the others
    // (part antitrampas14, A3) with the backend's integrity.resultWaitBothTeams the 60 s start only once copies of BOTH teams
    // reported (or a team has nobody left to report); a fight that never gets there closes at its start + 7200 s (the
    // longest durationSec) + 120 s
    RESULT_HARD_MS: (7200 + 120) * 1000,
    PUNCH_DELAY_MS: 1500,         // T0 = now + 1.5 s
    REPUNCH_MAX: 1,               // a link that fails both ways gets one more punch round, then the session aborts
    TURN_RENEW_MIN_MS: 10 * 60_000,
    CAND_MAX: 8,
    CFG_MAX_BYTES: 1024,
    SUMMARY_MAX_BYTES: 4096,
    OUTBOX_GIVE_UP_MS: 48 * 3600_000,
    OUTBOX_BACKOFF_MAX_MS: 10 * 60_000,
    OUTBOX_LEASE_MS: 60_000,      // a flush round in progress (its POSTs can take 20 s each) keeps the alarm away
    MM_JOIN_MS: 45_000,           // (W1) a matchmaker room waits 45 s for the 4 hellos + readies, then closes "no_show"
    ROOM_MAX_BYTES: 512,          // (part lobbyfull) the host's "room" (rules / free places shown to the others)
    // (R5, part randsel) the game's select clock is 45 s from the select's opening, which comes after the links are
    // decided (latencyChecked): a "select_timeout" before 40 s of the server's own count since then is refused
    SELECT_TIMEOUT_MIN_MS: 40_000,
    // (part randsel) a code lobby's "back to the lobby": each player has this long to come back to the room (the same code)
    RELOBBY_MS: 60_000,
    // (part randsel, spectators) a code lobby: places 0..3 play (0 = the host), 4..7 watch
    PLAY_PLACES: 4,
    ROOM_PLACES: 8,
    BANS_MAX: 32,                 // (part espect12) people banned from one code lobby (for as long as it exists)
    // (part espect12) the spectators' feed: ONE copy of the fight (the emitter) sends its confirmed inputs here, the object
    // hands them out (outgoing messages are not billed). Hard caps so that a modified client cannot inflate the bill:
    FEED_MSG_MAX_CHARS: 6000,     // one feed message's data (base64): ~4.4 KB of inputs (500 ms of 4 pads, worst case)
    FEED_RATE_N: 40,              // at most 40 feed messages per 10 s (the game sends 2 a second; more while it catches up) ...
    FEED_RATE_CUT: 120,           // ... and the emitter's socket is closed past 120 (a client that floods)
    FEED_TOTAL_MAX_CHARS: 32_000_000, // per session (in memory and storage); past it the feed stops (feedOff)
    FEED_CHUNK_MSGS: 16,          // feed messages per storage row (~8 s; <= 96 KB a row)
    FEED_BULK_MAX_CHARS: 48_000,  // a late spectator's backlog goes in messages of at most this (espect12b: the game reads 64 KB a message)
    FEED_BACKLOG_GAP_MS: 10_000,  // one backlog per spectator's socket every 10 s at most
    // (part reportes13) a player reports another one of the same session (PROTOCOL.md section 19)
    REPORT_PER_HOUR: 3,           // reports one account may send per rolling hour in one session (the excess is dropped)
    REPORT_WINDOW_MS: 3600_000,
    REPORT_PER_SESSION: 8,        // and never more than this in one session (a session lives 4 h at most)
});
// (part reportes13) the categories a player may choose ("leave" is the game's own, sent by the Worker by itself)
export const REPORT_REASONS = Object.freeze(["toxic", "cheat", "other"]);
// (part randsel) what a spectator may send: only leaving (no chat, no input, nothing the players would carry)
const WATCH_MSGS = new Set(["leave", "close", "watch", "unwatch"]); // (part espect12: watch / unwatch the fight going on)
const B64_RE = /^[A-Za-z0-9+/]*={0,2}$/;
const CHAT_RE = { v: -1, words: null, res: [] }; // (part chat13) the grave words compiled once per list (per isolate)
const PC_RE = /^[0-9a-f]{32}$/; // (part espect12, the shared contract "pc": the copy's random id, kept in the attachment only)
// leave "why" (the game's leave notice, p284): 1 Find Another Match, 2 Back to Online Menu, 3 Surrender, 4 program closed
export const LEAVE_WHY = Object.freeze({ 1: "find_another", 2: "online_menu", 3: "surrender", 4: "closed", 5: "select_time", 6: "lobby" });
export const ABORT_REASONS = Object.freeze(["select_timeout", "select_back"]);
const PENALTY_KIND = Object.freeze({ select_timeout: "selector_timeout", select_back: "selector_back" });
const MM_REQUEUE = new Set(["latency", "link_failed", "no_show", "select_abort", "select_stall"]);
const ACC_RE = /^[0-9a-f]{24}$/;
// Route rule (owner: "direct first; if direct has more latency than TURN, use TURN"), with a margin so that noise does
// not flip a link: TURN wins only when direct p50 > TURN p50 + 10 ms or direct loss > TURN loss + 2 points.
export const ROUTE_RTT_MARGIN_MS = 10;
export const ROUTE_LOSS_MARGIN_PCT = 2;

const MODE = { mode: "casual", casualKind: "lobby" }; // code lobbies are free play: no points (ONLINE_DECISIONS)
const PAIRS = [[0, 1], [0, 2], [0, 3], [1, 2], [1, 3], [2, 3]];
const linkKey = (a, b) => (a < b ? `${a}-${b}` : `${b}-${a}`);
const flag = (v) => v === "1" || v === "true" || v === true;

export class Match {
    constructor(ctx, env) {
        this.ctx = ctx;
        this.env = env;
        this.storage = ctx.storage;
        this.s = undefined; // cached state; reloaded after hibernation
        this.lockTail = Promise.resolve();
        this.fetchFn = env.__testFetch ?? ((u, i) => fetch(u, i));
        this.sleep = env.__testSleep ?? ((ms) => new Promise((r) => setTimeout(r, ms)));
        this.now = env.__testNow ?? (() => Date.now());
        try {
            // "ping" -> "pong" answered by Cloudflare without waking the object (keeps NATs/proxies from closing the socket)
            if (typeof WebSocketRequestResponsePair === "function") ctx.setWebSocketAutoResponse(new WebSocketRequestResponsePair("ping", "pong"));
        } catch { /* not available (tests) */ }
    }

    // ---------- state ----------
    async load() {
        if (this.s === undefined) this.s = (await this.storage.get("s")) ?? null;
        return this.s;
    }
    async save() {
        if (this.s) await this.storage.put("s", this.s);
    }
    withLock(fn) {
        const run = this.lockTail.then(fn, fn);
        this.lockTail = run.catch(() => {});
        return run;
    }
    // Code lobbies are casual. DEV_LOBBY_RANKED=1 (tests only) reports them as ranked, and ONLY against a local backend
    // (http://127.0.0.1 / localhost): production's backend URL is https, so there it can never give points or Zeni.
    lobbyMode() {
        const b = backendBase(this.env);
        if (flag(this.env.DEV_LOBBY_RANKED) && b && b.startsWith("http://")) return { mode: "ranked" };
        return MODE;
    }
    // (W1) the mode reported to the backend: a matchmaker room's (ranked, or casual / quick), otherwise the lobby's
    fightMode() {
        const m = this.s?.mm;
        if (!m) return this.lobbyMode();
        return m.mode === "ranked" ? { mode: "ranked" } : { mode: "casual", casualKind: "quick" };
    }
    reporting() {
        // guest sessions (DEV_ALLOW_GUESTS) have no accounts: nothing goes to the backend
        return this.s && !this.s.guests && backendBase(this.env) !== null;
    }

    // ---------- sockets ----------
    att(ws) {
        try { return ws.deserializeAttachment() ?? {}; } catch { return {}; }
    }
    setAtt(ws, a) {
        try { ws.serializeAttachment(a); } catch { /* closed */ }
    }
    sockets() {
        return this.ctx.getWebSockets();
    }
    socketOf(slot) {
        return this.sockets().filter((w) => this.att(w).slot === slot);
    }
    send(ws, obj) {
        try { ws.send(JSON.stringify(obj)); } catch { /* closed */ }
    }
    sendSlot(slot, obj) {
        for (const w of this.socketOf(slot)) this.send(w, obj);
    }
    broadcast(obj, except = -1) {
        for (const w of this.sockets()) {
            const a = this.att(w);
            if (a.slot >= 0 && a.slot !== except) this.send(w, obj);
        }
    }
    fail(ws, code, extra = {}) {
        this.send(ws, { t: "error", code, ...extra });
        try { ws.close(4000, code); } catch { /* closed */ }
    }

    // ---------- HTTP: the Worker forwards the WebSocket upgrade here ----------
    // /create (header x-tt-code) or /join. The Worker has already checked the per-IP gate.
    async fetch(request) {
        const url = new URL(request.url);
        if (url.pathname === "/mm-create" && request.method === "POST") return this.mmCreate(request); // from the Hub only
        if (request.headers.get("upgrade")?.toLowerCase() !== "websocket") return new Response("websocket only", { status: 426 });
        const code = request.headers.get("x-tt-code") ?? "";
        const ip = request.headers.get("cf-connecting-ip") ?? "";
        const create = url.pathname === "/create";
        const now = this.now();
        let server = null, client = null;
        const res = await this.withLock(async () => {
            await this.load();
            if (create && this.s) return "busy"; // code in use (or still flushing reports): the Worker tries another one
            [client, server] = this.newPair();
            this.ctx.acceptWebSocket(server);
            this.setAtt(server, { slot: -1, ip, at: now, creator: create, w: now, n: 0 });
            if (create) {
                this.s = {
                    v: 1, code, phase: "lobby", createdAt: now, sessionId: newSessionId(),
                    key: hex(randomBytes(16)), sid32: hex(randomBytes(4)), host: null, guests: false,
                    lobbyExpiresAt: now + LIMITS.LOBBY_TTL_MS, sessionExpiresAt: now + LIMITS.SESSION_TTL_MS,
                    players: new Array(LIMITS.ROOM_PLACES).fill(null), links: {}, fight: null, nextFight: 1, turnOnly: false,
                    t0: null, closedReason: null, allGoneAt: null, obNext: null,
                };
                await this.save();
                return "ok";
            }
            if (!this.s || this.s.phase === "closed") return "no_lobby";
            if (this.sockets().length > LIMITS.SOCKETS_MAX) return "busy";
            return "ok";
        });
        if (res === "busy" && create) return new Response(JSON.stringify({ error: "busy" }), { status: 409 });
        // a join that cannot go on still gets its WebSocket, with the reason as an "error" message, then it is closed
        if (res !== "ok") this.fail(server, res);
        else await this.armAlarm();
        return this.upgradeResponse(client);
    }
    // ---------- (W1) a matchmaker room, created by the Hub (never reachable from a client: the Worker only forwards
    // /create and /join here) ----------
    async mmCreate(request) {
        let b = null;
        try { b = await request.json(); } catch { /* */ }
        const okSlots = b && Array.isArray(b.slots) && b.slots.length === 4 && b.slots.every((x, k) => x && (x.accountId === null || ACC_RE.test(x.accountId)) &&
            /^[0-9a-f]{64}$/.test(x.passHash) && x.team === (k < 2 ? 0 : 1));
        if (!okSlots || !/^[0-9a-f]{32}$/.test(String(b.id)) || !/^[A-Za-z0-9_-]{8,64}$/.test(String(b.ref)) || !["ranked", "quick"].includes(b.mode) ||
            !VERSION_RE.test(String(b.version)) || !FP_RE.test(String(b.fp))) return new Response(JSON.stringify({ error: "bad_mm" }), { status: 400 });
        const res = await this.withLock(async () => {
            await this.load();
            if (this.s) return "busy";
            const now = this.now();
            this.s = {
                v: 1, code: b.id, phase: "lobby", createdAt: now, sessionId: b.ref,
                key: hex(randomBytes(16)), sid32: hex(randomBytes(4)), host: { version: String(b.version), fp: String(b.fp).toLowerCase(), build: buildOf(b), cfg: null },
                guests: b.slots.some((x) => x.guest === true),
                lobbyExpiresAt: now + LIMITS.MM_JOIN_MS, sessionExpiresAt: now + LIMITS.SESSION_TTL_MS,
                players: [null, null, null, null], links: {}, fight: null, nextFight: 1, turnOnly: false,
                t0: null, closedReason: null, allGoneAt: null, obNext: null,
                mm: {
                    ref: b.ref, mode: b.mode, nm: b.nm === "off" ? "off" : "on", rules: b.rules && typeof b.rules === "object" ? b.rules : {},
                    teams: [0, 0, 1, 1], slots: b.slots.map((x) => ({ accountId: x.accountId, nick: typeof x.nick === "string" ? x.nick.slice(0, 32) : null, guest: x.guest === true, passHash: x.passHash, used: false, hubAcc: typeof x.hubAcc === "string" ? x.hubAcc.slice(0, 32) : null,
                        streak: x.streak && Number.isInteger(x.streak.n) && Number.isInteger(x.streak.m) ? { n: Math.max(0, x.streak.n), m: Math.max(100, Math.min(x.streak.m, 1000)) } : null,
                        rank: typeof x.rank === "string" && /^[ZSABCD]$/.test(x.rank) ? x.rank : null })), // (part rachajuego13; part puntos15: rank)
                    capMs: Number.isFinite(b.capMs) ? b.capMs : null, marginMs: Number.isFinite(b.marginMs) ? b.marginMs : 20,
                    // (W1d) the fight cap is ranked only (points: the first + 2 rematches); quick has unlimited rematches (null = no cap)
                    maxFights: b.mode === "ranked" ? (isInt(b.maxFights, 1, 10) ? b.maxFights : 3) : null, selectMaxMs: (isInt(b.selectMaxS, 60, 900) ? b.selectMaxS : 240) * 1000,
                    backendMm: b.backendMm === true, teamOrigin: Array.isArray(b.teamOrigin) ? b.teamOrigin.slice(0, 2) : null,
                    soloPairs: Array.isArray(b.soloPairs) ? b.soloPairs : [], votes: {}, fightsDone: 0, anyCounted: false, selectBy: null,
                    latencyChecked: false, told: false,
                },
            };
            await this.save();
            return "ok";
        });
        if (res !== "ok") return new Response(JSON.stringify({ error: "busy" }), { status: 409 });
        await this.armAlarm();
        return new Response(JSON.stringify({ ok: true }), { status: 200, headers: { "content-type": "application/json" } });
    }

    newPair() {
        const p = new WebSocketPair();
        return [p[0], p[1]];
    }
    upgradeResponse(client) {
        return new Response(null, { status: 101, webSocket: client });
    }

    // ---------- messages ----------
    async webSocketMessage(ws, data) {
        const a = this.att(ws);
        const now = this.now();
        // (part espect12) the emitter's feed has its own caps (it sends 2 a second for the whole session)
        if (typeof data === "string" && data.startsWith('{"t":"feed",')) return this.onFeed(ws, a, data, now);
        // (part chat13) the chat has its own caps (PROTOCOL.md section 20), never the general one (which closes the socket)
        if (typeof data === "string" && data.startsWith('{"t":"chat",')) return this.onChatRaw(ws, a, data, now);
        // rate limit per connection
        if (now - (a.w ?? 0) > LIMITS.MSG_RATE_WINDOW_MS) { a.w = now; a.n = 0; }
        a.n = (a.n ?? 0) + 1;
        this.setAtt(ws, a);
        if (a.n > LIMITS.MSG_RATE_N) return this.fail(ws, "rate_limited");
        if (typeof data !== "string") return this.fail(ws, "bad_message", { detail: "text JSON only" });
        if (data.length > LIMITS.MSG_MAX_BYTES) return this.fail(ws, "too_big", { max: LIMITS.MSG_MAX_BYTES });
        let m;
        try { m = JSON.parse(data); } catch { return this.fail(ws, "bad_message", { detail: "not JSON" }); }
        if (!m || typeof m !== "object" || typeof m.t !== "string") return this.fail(ws, "bad_message", { detail: "no t" });

        if (m.t === "hello") return this.onHello(ws, m);
        if (!(a.slot >= 0)) return this.fail(ws, "hello_first");
        if (this.s === undefined) await this.load();
        if (m.t === "chat") return this.onChat(ws, m); // (part chat13: written otherwise than the game does; same checks)
        // (part espect12) the leader may sit in a spectator's place (he watches) and keeps his powers there
        if (a.slot >= LIMITS.PLAY_PLACES && a.slot !== this.lead() && !WATCH_MSGS.has(m.t)) return this.send(ws, { t: "error", code: "spectator_readonly", type: m.t.slice(0, 16) });
        if (m.t === "seat") return this.onSeat(ws, a.slot, m);
        if (m.t === "kick") return this.onKick(ws, a.slot, m);
        if (m.t === "tolobby") return this.onToLobby(ws, a.slot);
        if (m.t === "report") return this.onReport(ws, a.slot, m); // (part reportes13)
        if (m.t === "watch") return this.onWatch(ws, true);
        if (m.t === "unwatch") return this.onWatch(ws, false);
        let out;
        switch (m.t) {
            case "ready": out = await this.onReady(ws, a.slot, m); break;
            case "links": out = await this.onLinks(ws, a.slot, m); break;
            case "fight": out = await this.onFight(ws, a.slot, m); break;
            case "result": out = await this.onResult(ws, a.slot, m); break;
            case "leave": out = await this.onLeave(ws, a.slot, m); break;
            case "close": out = await this.onClose(ws, a.slot); break;
            case "turn": out = await this.onTurn(ws, a.slot); break;
            case "abort": out = await this.onAbort(ws, a.slot, m); break;
            case "room": out = await this.onRoom(ws, a.slot, m); break;
            default: return this.send(ws, { t: "error", code: "unknown_type", type: m.t.slice(0, 16) });
        }
        await this.flushEarlyCosmetics(); // (C1b) the session began / a fight closed: the next fight's manifest now
        return out;
    }

    async webSocketClose(ws, code, reason) {
        await this.onDrop(ws);
        await this.feedPaceCheck(ws); // (part rachajuego13) the last one who watched went away: the emitter goes quiet
        await this.flushEarlyCosmetics(); // (C1b: a drop may close a fight)
    }
    async webSocketError(ws) {
        await this.onDrop(ws);
        await this.feedPaceCheck(ws);
        await this.flushEarlyCosmetics();
    }

    // ---------- hello: identity, version, disc, slot ----------
    async onHello(ws, m) {
        const a = this.att(ws);
        if (a.slot >= 0 || a.helloBusy) return this.send(ws, { t: "error", code: "already_hello" });
        a.helloBusy = true;
        this.setAtt(ws, a);
        const g = m.game ?? {};
        if (m.p !== PROTO) return this.fail(ws, "protocol_mismatch", { need: PROTO });
        if (!VERSION_RE.test(String(g.version ?? ""))) return this.fail(ws, "bad_message", { detail: "game.version" });
        if (!FP_RE.test(String(g.fp ?? ""))) return this.fail(ws, "bad_message", { detail: "game.fp" });
        const caps = parseCaps(m.caps); // optional (part C1): which new messages this copy understands
        if (caps === null) return this.fail(ws, "bad_message", { detail: "caps" });
        const version = String(g.version), fp = String(g.fp).toLowerCase(), build = buildOf(g); // (part rachajuego13: build = the commit, "" for an older game)
        if (typeof m.pc === "string" && PC_RE.test(m.pc)) { a.pcId = m.pc; this.setAtt(ws, a); } // (contract "pc"; malformed: ignored)
        const look = parseLook(m.look); // (fixb13) the player's saved favourite: the select starts on it (start.looks); malformed: none
        const guestMode = guestsAllowed(this.env, backendBase(this.env) !== null); // (part menus12: real guests)
        await this.load();
        const mm = Boolean(this.s?.mm); // (W1) a matchmaker room: entered with the pass the Hub gave, not with a token
        const wantsGuest = !mm && m.token === "guest";
        const hasPass = mm && typeof m.pass === "string";
        if (mm && !hasPass && typeof m.resume !== "string") return this.fail(ws, "pass_required");
        if (!mm && !wantsGuest && (typeof m.token !== "string" || m.token.length < 16 || m.token.length > 4096) && typeof m.resume !== "string") {
            return this.fail(ws, "bad_message", { detail: "token" });
        }
        const deadline = this.now() + LIMITS.BACKEND_WAIT_MS;
        const backendOn = backendBase(this.env) !== null;

        // 1) server rules: min version, maintenance, Tag Team off (cached 30 s)
        let status = null;
        if (mm) {
            // the Hub checked them a moment ago: one look at the cache, never a wait (a quick match goes on without backend)
            const st = backendOn ? await getStatus(this.env, this.fetchFn, this.now()) : { unavailable: true };
            status = st.unavailable ? { enabled: true, maintenance: false, maintenanceMessage: "", minGameVersion: "0", turnOnly: false } : st.status;
        } else if (backendOn) {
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
            status = { enabled: true, maintenance: false, maintenanceMessage: "", minGameVersion: "0", turnOnly: false };
        }
        if (!status.enabled) return this.fail(ws, "tagteam_off");
        if (status.maintenance) return this.fail(ws, "maintenance", { message: status.maintenanceMessage });
        if (cmpVersion(version, status.minGameVersion) < 0) return this.fail(ws, "version_too_old", { minGameVersion: status.minGameVersion });

        // 2) identity
        await this.load();
        let account = null, resumeSlot = -1, mmSlot = -1;
        if (typeof m.resume === "string" && this.s) {
            resumeSlot = this.s.players.findIndex((p) => p && p.rejoin === m.resume);
            if (resumeSlot >= 0) {
                const p = this.s.players[resumeSlot];
                account = { accountId: p.accountId, nick: p.nick, dev: p.dev, guest: p.guest };
            }
        }
        if (!account && hasPass) {
            const h = /^[0-9a-f]{32}$/.test(m.pass) ? await sha256hex(m.pass) : null;
            mmSlot = h ? this.s.mm.slots.findIndex((x) => x.passHash === h) : -1;
            if (mmSlot < 0) return this.fail(ws, "bad_pass");
            if (this.s.mm.slots[mmSlot].used) return this.fail(ws, "pass_used");
            const x = this.s.mm.slots[mmSlot];
            account = { accountId: x.accountId, nick: x.nick, dev: false, guest: x.guest };
        } else if (!account && mm) {
            return this.fail(ws, "bad_resume");
        }
        if (!account) {
            if (wantsGuest) {
                if (!guestMode) return this.fail(ws, "guests_disabled");
                // (part menus12) a real guest in a code lobby: a per-IP limit, his PC's guest-<number> (contract "pc"); no
                // account: nothing of his goes to the backend
                if (!(await guestGate(this.env, this.att(ws).ip))) return this.fail(ws, "too_many_guests");
                const gi = await guestIdentity(typeof m.pc === "string" ? m.pc : null);
                account = { accountId: null, nick: gi.nick, dev: true, guest: true };
            } else {
                if (typeof m.token !== "string") return this.fail(ws, "bad_session");
                // (part antitrampas14, A7) the game's hashed PC id ("pch", 64 hex; an older game sends none) goes to a backend
                // that announced integrity: it links it to the account and refuses a PC the admin banned
                const ic = backendOn ? await integrityConfig(this.env, this.fetchFn, this.now()) : null;
                const pch = ic?.pcLink && typeof m.pch === "string" && /^[0-9a-f]{64}$/.test(m.pch) ? m.pch : null;
                for (let attempt = 1; ; attempt++) {
                    const v = await verifySession(this.env, m.token, this.fetchFn, pch);
                    if (v.ok) { account = { ...v.account, guest: false }; break; }
                    if (!v.retry) return this.fail(ws, v.code);
                    if (this.now() >= deadline) return this.fail(ws, "backend_unavailable");
                    const wait = Math.min(15_000, 2000 * attempt);
                    this.send(ws, { t: "wait", reason: "backend", attempt, retryInMs: wait });
                    await this.sleep(wait);
                }
                if (account.banned) return this.fail(ws, "banned");
            }
        }
        // (part espect12; the owner: the rank of the players with an account, left of their nick in the Lobby) the ranked rank
        // letter of the backend (the same as the profile's; null = not ranked yet), read once per account per room
        let rank = null, streak = null; // (part rachajuego13) and the ranked win streak, from the same read
        if (!mm && account.accountId && !account.guest && backendOn) {
            await this.load();
            const known = this.s?.players.find((q) => q && q.accountId === account.accountId && q.rank !== undefined);
            if (known) { rank = known.rank; streak = known.streak ?? null; }
            else {
                try { const pr = await mmProfile(this.env, [account.accountId], this.fetchFn, 4000); const one = pr.ok ? pr.byId.get(account.accountId.toLowerCase()) : null; rank = pr.ok ? (one?.rank ?? null) : undefined; streak = streakOf(one); } catch { rank = undefined; }
            }
        }

        // 3) slot, version and disc (under the lock: two hellos may interleave while the backend answers)
        const out = await this.withLock(async () => {
            await this.load();
            const s = this.s;
            if (!s || s.phase === "closed") return { err: "no_lobby" };
            const now = this.now();
            const cur = this.att(ws);
            if (!s.host && !cur.creator) return { err: "no_lobby" }; // the code was guessed before its creator said hello
            if (s.host) {
                if (version !== s.host.version) return { err: "version_mismatch", extra: { need: s.host.version } };
                if (fp !== s.host.fp) return { err: "disc_mismatch" };
                if (build !== (s.host.build ?? "")) return { err: "build_mismatch" }; // (part rachajuego13) the same version, another build
            }
            if (!s.mm && (await this.isBanned(account, cur))) return { err: "banned_room" }; // (part espect12)
            let slot = resumeSlot;
            if (mmSlot >= 0) {
                // the pass is spent here, under the lock: a second hello with it is refused
                if (!s.mm || s.mm.slots[mmSlot].used) return { err: "pass_used" };
                if (s.phase !== "lobby") return { err: "started" };
                s.mm.slots[mmSlot].used = true;
                s.players[mmSlot] = this.newPlayer(mmSlot, account, cur.ip, caps);
                s.players[mmSlot].look = look; // (fixb13)
                s.players[mmSlot].streak = s.mm.slots[mmSlot].streak ?? null; // (part rachajuego13) the Hub's profile of the search
                if (account.guest) s.guests = true;
                s.allGoneAt = null;
                this.setAtt(ws, { ...cur, slot: mmSlot, helloBusy: false });
                await this.save();
                return { slot: mmSlot, reconnect: false };
            }
            if (slot < 0 && account.accountId) {
                slot = s.players.findIndex((p) => p && p.accountId === account.accountId);
                if (slot >= 0 && s.players[slot].connected && !s.players[slot].left) return { err: "already_in" };
            }
            let reconnect = false;
            if (slot >= 0) {
                const p = s.players[slot];
                if (p.left) return { err: "left" };
                reconnect = true;
                for (const old of this.socketOf(slot)) if (old !== ws) { this.setAtt(old, { ...this.att(old), slot: -2 }); try { old.close(4001, "replaced"); } catch { /* */ } }
                p.connected = true;
                p.goneAt = null;
                p.awayUntil = null; // (part randsel) back in the room after the fight
                p.ip = cur.ip || p.ip;
                p.caps = caps;
            } else if (!s.mm && s.phase !== "lobby") {
                // (part randsel) a code lobby whose fight is going on: a newcomer can only watch (a spectator's place)
                slot = s.players.findIndex((p, k) => p === null && k >= LIMITS.PLAY_PLACES && k !== this.leaderSeat());
                if (slot < 0) return { err: "full" };
                s.players[slot] = this.newPlayer(slot, account, cur.ip, caps);
                if (account.guest) s.guests = true;
            } else {
                if (s.phase !== "lobby") return { err: "started" };
                if (!s.mm && s.players[0]?.ready && lobbyPlan(s.host?.cfg)) return { err: "started" }; // (part lobbyfull) the host is starting
                slot = s.players.findIndex((p, k) => p === null && k !== this.leaderSeat());
                if (slot < 0) return { err: "full" };
                if (slot === 0 && !cur.creator && !s.host) return { err: "no_lobby" }; // (part espect12: place 0 is free when the leader moved away)
                s.players[slot] = this.newPlayer(slot, account, cur.ip, caps);
                if (account.guest) s.guests = true;
                if (slot === 0 && !s.host) s.host = { version, fp, build, cfg: null };
            }
            if (!s.mm && s.players[slot] && rank !== undefined && (rank !== null || s.players[slot].rank === undefined)) s.players[slot].rank = rank; // (part espect12)
            if (s.players[slot]) s.players[slot].look = look; // (fixb13) the newest hello's favourite (a reconnection may bring a changed one)
            if (!s.mm && s.players[slot] && streak) s.players[slot].streak = streak; // (part rachajuego13)
            s.allGoneAt = null;
            this.setAtt(ws, { ...cur, slot, helloBusy: false });
            await this.save();
            return { slot, reconnect };
        });
        if (out.err) return this.fail(ws, out.err, out.extra ?? {});

        // 4) TURN credentials for this player (kept for the session; renewed with "turn")
        const turn = await this.turnFor(out.slot, status.turnOnly);
        if (turn === "unavailable") {
            await this.withLock(async () => { await this.load(); this.freeSlot(out.slot); await this.save(); });
            return this.fail(ws, "turn_unavailable");
        }
        await this.withLock(async () => {
            await this.load();
            const s = this.s, p = s.players[out.slot];
            const welcome = {
                t: "welcome", code: s.code, slot: out.slot, nick: p.nick, sessionId: s.sessionId, rejoin: p.rejoin,
                serverTime: this.now(), lobbyExpiresInS: Math.max(0, Math.round((s.lobbyExpiresAt - this.now()) / 1000)),
                host: s.host ? { version: s.host.version, fp: s.host.fp } : null, players: this.roster(), turn: turn ?? null,
                limits: { msgMaxBytes: LIMITS.MSG_MAX_BYTES, msgRate: `${LIMITS.MSG_RATE_N}/${LIMITS.MSG_RATE_WINDOW_MS / 1000}s` },
            };
            if (s.mm) welcome.mm = this.mmInfo();
            if (s.room && !s.mm) welcome.room = s.room; // (part lobbyfull)
            if (!s.mm) welcome.lead = this.lead(); // (part espect12) the leader's place (0..7)
            if (out.reconnect && s.phase === "started") welcome.session = this.sessionFor(out.slot, null);
            this.send(ws, welcome);
            if (out.reconnect && s.phase === "started") this.broadcast({ t: "peer", slot: out.slot, state: "back" }, out.slot);
            else this.broadcast({ t: "roster", players: this.roster() }, out.slot);
        });
        await this.armAlarm();
    }

    newPlayer(slot, account, ip, caps) {
        return {
            slot, accountId: account.accountId, nick: account.nick, dev: account.dev, guest: account.guest, ip,
            connected: true, left: false, ready: false, cand: [], nat: {}, hideIp: false, rejoin: hex(randomBytes(16)),
            goneAt: null, turn: null, turnAt: 0, caps,
        };
    }

    async turnFor(slot, turnOnly) {
        await this.load();
        const p = this.s.players[slot];
        const now = this.now();
        if (p.turn && p.turn.expiresAt - now > 30 * 60_000) return p.turn;
        if (!turnConfigured(this.env)) return turnOnly ? "unavailable" : null;
        const ttl = clampTurnTtl((this.s.sessionExpiresAt - now) / 1000 + 600);
        const t = await mintTurn(this.env, ttl, this.fetchFn, now);
        if (t.error) return turnOnly ? "unavailable" : null;
        await this.withLock(async () => {
            await this.load();
            const q = this.s.players[slot];
            if (q) { q.turn = t; q.turnAt = now; await this.save(); }
        });
        return t;
    }

    roster() {
        const s = this.s, playing = (k) => s.phase === "started" && this.slotsIn().includes(k), lead = this.lead();
        return s.players.filter(Boolean).map((p) => ({ slot: p.slot, nick: p.nick, ready: p.ready, connected: p.connected, left: p.left,
            ...(s.mm ? {} : { role: p.slot >= LIMITS.PLAY_PLACES || (p.slot === 0 && (s.host?.cfg?.free?.[0] === "W" || s.room?.f?.[0] === "W")) ? "watch" : "play", playing: playing(p.slot),
                ...(p.slot === lead ? { lead: true } : {}), ...(p.rank ? { rank: p.rank } : {}) }) }));
    }
    // (part espect12) the leader's place: 0 (the creator's) until he moves himself (seat); a matchmaker room has none (0)
    lead() {
        const k = this.s?.lead;
        return !this.s || this.s.mm || !isInt(k, 0, LIMITS.ROOM_PLACES - 1) ? 0 : k;
    }
    leadWatches() {
        return this.lead() >= LIMITS.PLAY_PLACES;
    }

    // (W1) what a matchmaker room tells its copies (in welcome, start and session): fixed by the server, not by slot 0.
    // (W1d) maxFights: an integer in ranked only; in quick the key is ABSENT (undefined is dropped by JSON), not 0 nor null.
    mmInfo() {
        const m = this.s.mm;
        const ranked = m.mode === "ranked";
        return { mode: m.mode, nm: m.mode === "quick" ? m.nm : undefined, rules: m.rules, teams: m.teams, maxFights: ranked ? m.maxFights : undefined, fightsDone: m.fightsDone, nicks: m.slots.map((x) => x.nick) };
    }

    // ---------- (part lobbyfull) a code lobby with CPU / empty places ----------
    // The slots of the meeting point that have a player in this session: all 4 (as before), or the host's humans.
    slotsIn() {
        return Array.isArray(this.s?.humans) ? this.s.humans : [0, 1, 2, 3];
    }
    pairs() {
        const k = this.slotsIn();
        return PAIRS.filter(([a, b]) => k.includes(a) && k.includes(b));
    }
    // fight / result players: the 4 slots two and two (as before), or exactly the session's humans
    teamListFits(list) {
        if (!Array.isArray(this.s?.humans)) return validTeamList(list);
        const want = this.s.humans;
        return Array.isArray(list) && list.length === want.length && list.every((p) => want.includes(p.slot));
    }
    reportsMatches() {
        return this.reporting() && !Array.isArray(this.s?.humans);
    }
    // The host started (its "ready") with free places and the places changed since (someone joined one, or a player
    // left): its start is taken back ("unready"); it can start again. true = done.
    lobbyUnready(plan) {
        const s = this.s, lead = this.lead(), h = s?.players[lead];
        plan ??= s?.mm ? null : lobbyPlan(s?.host?.cfg, this.leadWatches());
        if (!plan || !h?.ready || s.phase !== "lobby") return false;
        if (s.players.slice(0, LIMITS.PLAY_PLACES).every((q, k) => (q !== null) === (plan.humans.includes(k) || (k === 0 && plan.free[0] === "W")))) return false;
        h.ready = false;
        this.sendSlot(lead, { t: "unready", why: "places" });
        return true;
    }
    // room {room:{...}}: the host's rules and free places, for the others to see before the start (shown only; the
    // session's configuration is the host's cfg of "ready"). Host only, lobby only, at most ROOM_MAX_BYTES.
    async onRoom(ws, slot, m) {
        if (slot !== this.lead()) return this.send(ws, { t: "error", code: "room_host_only" });
        const r = m.room;
        if (!r || typeof r !== "object" || Array.isArray(r) || canonical(r).length > LIMITS.ROOM_MAX_BYTES) return this.send(ws, { t: "error", code: "bad_room" });
        await this.withLock(async () => {
            await this.load();
            const s = this.s;
            if (!s || s.mm || s.phase !== "lobby") return;
            s.room = r;
            await this.save();
            this.broadcast({ t: "room", room: r }, slot);
        });
    }

    // (part randsel) The code lobby's session is over and the room is a lobby again: same code, players, host's cfg and room
    // message; who had left it (Back to Online Menu, gone) is out; the others are kept RELOBBY_MS to come back (each
    // copy leaves the session with why 6 and says hello again with the same code). The host gone = the room closes.
    async relobby(by, why) {
        const s = this.s, now = this.now(), lead = this.lead();
        if (s.fight && !s.fight.done && Object.keys(s.fight.results).length) await this.finishFight();
        if (s.players[lead]?.left || !s.players[lead]) return this.closeSession("host_left");
        if (s.fight && !s.fight.done) {
            // (fixd13) a fight that began and never closed (nobody reported it): ended for the backend as closeSession does,
            // and its number is spent (its live "started" went out): the next session's fights get new room numbers
            if (this.reporting()) await this.enqueue(`live:${this.matchId(s.fight.n)}:ended`, "/tagteam/ingest/live", { matchId: this.matchId(s.fight.n), state: "ended" });
            s.nextFight = Math.max(s.nextFight ?? 1, s.fight.n + 1);
        }
        await this.feedEnd(); // (part espect12) the session's feed is deleted
        s.phase = "lobby";
        s.links = {};
        s.fight = null;
        s.t0 = null;
        const inS = this.slotsIn();
        s.humans = null;
        s.allGoneAt = null;
        s.lobbyExpiresAt = now + LIMITS.LOBBY_TTL_MS;
        s.relobbies = (s.relobbies ?? 0) + 1;
        for (let k = 0; k < s.players.length; k++) {
            const p = s.players[k];
            if (!p) continue;
            if (p.left) { s.players[k] = null; continue; }
            if (!inS.includes(k)) { p.ready = false; continue; } // (a spectator / the watching host: still in the room)
            p.ready = false;
            p.cand = [];
            if (!p.awayUntil) p.awayUntil = now + LIMITS.RELOBBY_MS; // (still in the session: its leave comes next)
            p.connected = false;
            p.goneAt = null;
        }
        // (part espect12) why: "kick" (the leader removed a player of the fight) / "leader" (the watching leader's Everybody
        // back to the room): the players' copies still in the session leave it (back to the room) when they hear it
        this.broadcast({ t: "relobby", by, players: this.roster(), ...(why ? { why } : {}) });
    }

    // (part randsel) seat {from, to}: the HOST moves a person between the places (0..3 play, 4..7 watch; to an empty place,
    // or swapping two people), in the lobby only. The host's own place stays 0 (he watches with free[0] = "W").
    // (part espect12) the leader moves himself too (from / to his own place): he may watch from a spectator's place with
    // the 4 play places taken (the full room, 4 + 4); s.lead follows him. A watching leader keeps his powers.
    async onSeat(ws, slot, m) {
        if (slot !== this.lead()) return this.send(ws, { t: "error", code: "seat_host_only" });
        if (!isInt(m.from, 0, LIMITS.ROOM_PLACES - 1) || !isInt(m.to, 0, LIMITS.ROOM_PLACES - 1) || m.from === m.to) return this.send(ws, { t: "error", code: "bad_seat" });
        await this.withLock(async () => {
            await this.load();
            const s = this.s;
            if (!s || s.mm || s.phase !== "lobby" || s.players.length < LIMITS.ROOM_PLACES || !s.players[m.from] || m.to === this.leaderSeat()) return this.send(ws, { t: "error", code: "bad_seat" });
            const a = s.players[m.from], b = s.players[m.to], lead = this.lead();
            s.players[m.to] = a;
            s.players[m.from] = b;
            a.slot = m.to;
            a.ready = false;
            if (b) { b.slot = m.from; b.ready = false; }
            if (m.from === lead) s.lead = m.to;
            else if (m.to === lead) s.lead = m.from;
            const moved = [];
            for (const w of this.sockets()) { // the sockets follow their people (and are told their new place)
                const at = this.att(w);
                if (at.slot === m.from) { this.setAtt(w, { ...at, slot: m.to }); moved.push([w, m.to]); }
                else if (b && at.slot === m.to) { this.setAtt(w, { ...at, slot: m.from }); moved.push([w, m.from]); }
            }
            this.lobbyUnready();
            await this.save();
            for (const [w, k] of moved) this.send(w, { t: "seated", slot: k });
            this.broadcast({ t: "roster", players: this.roster() });
        });
    }

    // (part espect12) kick {slot, ban}: the LEADER removes a person from his code lobby (the owner: Circle in the room, a
    // window Cancel / Remove / Ban). Removed: he may join again with the code. Banned: his account, his PC (contract "pc")
    // and his connection (CF-Connecting-IP), as salted hashes, are refused at hello for as long as this lobby exists.
    // In the room (lobby) or while the players fight (the leader watches, back in the room): a player of the fight going on
    // removed = the fight ends, everybody back to the room (relobby why "kick"); a spectator removed = the fight goes on.
    // The one removed is told ("kicked", then his socket closes).
    async onKick(ws, slot, m) {
        if (this.s?.mm) return this.send(ws, { t: "error", code: "not_lobby" });
        if (slot !== this.lead()) return this.send(ws, { t: "error", code: "kick_host_only" });
        if (!isInt(m.slot, 0, LIMITS.ROOM_PLACES - 1) || m.slot === slot || (m.ban !== undefined && typeof m.ban !== "boolean")) return this.send(ws, { t: "error", code: "bad_kick" });
        const ban = m.ban === true;
        await this.withLock(async () => {
            await this.load();
            const s = this.s;
            if (!s || s.mm || (s.phase !== "lobby" && s.phase !== "started")) return this.send(ws, { t: "error", code: "bad_kick" });
            const p = s.players[m.slot];
            if (!p || p.left) return this.send(ws, { t: "error", code: "bad_kick" });
            if (ban) {
                s.banSalt ??= hex(randomBytes(16));
                s.bans ??= [];
                const pcIds = new Set(), ips = new Set([p.ip].filter(Boolean));
                for (const w of this.socketOf(m.slot)) { const at = this.att(w); if (at.pcId) pcIds.add(at.pcId); if (at.ip) ips.add(at.ip); }
                const rec = { a: p.accountId ?? null, pc: [], ip: [] };
                for (const v of pcIds) rec.pc.push(await sha256hex(`${s.banSalt}|pc|${v}`));
                for (const v of ips) rec.ip.push(await sha256hex(`${s.banSalt}|ip|${v}`));
                s.bans.push(rec);
                if (s.bans.length > LIMITS.BANS_MAX) s.bans.shift();
            }
            const inFight = s.phase === "started" && this.slotsIn().includes(m.slot);
            for (const w of this.socketOf(m.slot)) {
                this.send(w, { t: "kicked", ban });
                this.setAtt(w, { ...this.att(w), slot: -2 });
                try { w.close(4002, ban ? "banned" : "kicked"); } catch { /* */ }
            }
            if (inFight) {
                p.left = true;
                p.connected = false;
                if (s.fight && !s.fight.done) s.fight.leftIn = { ...(s.fight.leftIn ?? {}), [m.slot]: 0 };
                await this.relobby(slot, "kick");
            } else {
                this.freeSlot(m.slot);
                if (s.phase === "lobby") this.lobbyUnready();
                this.broadcast({ t: "roster", players: this.roster() });
            }
            await this.save();
            this.send(ws, { t: "kickDone", slot: m.slot, ban });
        });
        await this.armAlarm();
    }

    // ---------- (part reportes13) a player reports another player of THIS session (PROTOCOL.md section 19) ----------
    // {t:"report", slot:<the reported one's place 0..7>, why:"toxic"|"cheat"|"other"}. Checked here, never trusted:
    //  - the reporter is this socket's place (the attachment), with an account (no guests);
    //  - the reported one is the person at that place of this session, with an account, and not the reporter himself
    //    (so a report can only name someone who really shared this room / fight: no ids from the client);
    //  - one report per (reporter, reported one) per fight (the room before the first fight counts as fight 0), at most
    //    REPORT_PER_HOUR per reporter in a rolling hour and REPORT_PER_SESSION in the session: the excess is dropped;
    //  - nothing free from the client goes on: the backend gets the two account ids, the fight's id, the category, a short
    //    context written HERE (the mode and the fight number) and an idempotent key. No IP, no pc id, no nick.
    // Answer (outgoing, not billed): {t:"reportAck", slot, ok, code?} with code dup | limit | no_account | self | not_here |
    // unavailable | bad_report. It goes to the backend through the session's outbox (retries with backoff, 48 h).
    async onReport(ws, slot, m) {
        const ack = (ok, code) => this.send(ws, { t: "reportAck", slot: isInt(m.slot, 0, LIMITS.ROOM_PLACES - 1) ? m.slot : -1, ok, ...(code ? { code } : {}) });
        if (!isInt(m.slot, 0, LIMITS.ROOM_PLACES - 1) || !REPORT_REASONS.includes(m.why)) return ack(false, "bad_report");
        if (m.slot === slot) return ack(false, "self");
        if (backendBase(this.env) === null) return ack(false, "unavailable");
        let queued = false;
        await this.withLock(async () => {
            await this.load();
            const s = this.s;
            if (!s || s.phase === "closed") return ack(false, "not_here");
            const me = s.players[slot], them = s.players[m.slot];
            if (!me?.accountId || me.guest) return ack(false, "no_account");
            if (!them) return ack(false, "not_here");
            if (!them.accountId || them.guest) return ack(false, "no_account");
            if (them.accountId === me.accountId) return ack(false, "self");
            const now = this.now();
            const n = s.fight?.n ?? Math.max(0, (s.nextFight ?? 1) - 1);
            s.reports ??= {};
            const r = (s.reports[me.accountId] ??= { at: [], done: [] });
            r.at = r.at.filter((t) => now - t < LIMITS.REPORT_WINDOW_MS);
            const key = `${n}:${them.accountId}`;
            if (r.done.includes(key)) return ack(false, "dup");
            if (r.at.length >= LIMITS.REPORT_PER_HOUR || r.done.length >= LIMITS.REPORT_PER_SESSION) return ack(false, "limit");
            r.at.push(now);
            r.done.push(key);
            const mid = this.matchId(n);
            const kind = s.mm ? s.mm.mode : "lobby";
            const chat = await this.chatForReport(slot, them.accountId, now); // (part chat13) what the Worker saw him write
            await this.enqueue(`rep:${mid}:p:${me.accountId}:${them.accountId}`, "/tagteam/ingest/report", {
                source: "player", reporterId: me.accountId, targetId: them.accountId, ...(n > 0 ? { matchId: mid } : {}), reason: m.why,
                text: n > 0 ? `${kind}, fight ${n}` : `${kind}, room`, dedupeKey: `${mid}:p:${me.accountId}:${them.accountId}`,
                ...(chat.length ? { chat } : {}),
            });
            await this.save();
            queued = true;
            ack(true);
        });
        if (queued) await this.armAlarm();
    }
    // ---------- (part chat13) the players' chat (PROTOCOL.md section 20) ----------
    // {t:"chat", ch:"all"|"team", text}. Its own caps, never the general one (which closes the socket): 1 line a second and
    // 5 every 10 s per place, the excess dropped with {t:"chatNo", code:"wait", retryInMs}; nobody is ever disconnected for
    // chatting. Who writes: the players of places 0..3 (a code lobby's guests too); read only: spectators, the leader while
    // he watches (in a spectator's place, or place 0 with "W") and a guest of a matchmaker room (quick). "all" goes to
    // everybody of the session (spectators too), "team" to the players of the writer's team. Every line is passed on as
    // {t:"chat", from, nick, ch, text} (the writer too gets his own back: that is his "sent"), with the grave words of the
    // backend's list as "***". Nothing is kept but the last lines of each account, for a report of it (deleted with the
    // session).
    async onChatRaw(ws, a, data, now) {
        if (now - (a.cfw ?? 0) > CHAT_LIMITS.BURST_WINDOW_MS) { a.cfw = now; a.cfn = 0; }
        a.cfn = (a.cfn ?? 0) + 1;
        this.setAtt(ws, a);
        if (a.cfn > CHAT_LIMITS.QUIET_AFTER) return; // (a flood: no answers either)
        if (!(a.slot >= 0)) return this.fail(ws, "hello_first");
        if (data.length > CHAT_LIMITS.MSG_MAX_BYTES) return this.send(ws, { t: "chatNo", code: "bad_chat" });
        let m;
        try { m = JSON.parse(data); } catch { return this.send(ws, { t: "chatNo", code: "bad_chat" }); }
        if (!m || typeof m !== "object") return this.send(ws, { t: "chatNo", code: "bad_chat" });
        if (this.s === undefined) await this.load();
        return this.onChat(ws, m);
    }
    chatWatches(slot) {
        const s = this.s;
        if (slot >= LIMITS.PLAY_PLACES) return true;
        return !s.mm && slot === 0 && (s.host?.cfg?.free?.[0] === "W" || s.room?.f?.[0] === "W");
    }
    // The team of a play place, for the "team" channel: a matchmaker room's (the server's); a code lobby's fight going on
    // (or the last one of the session); the leader's start configuration; else his room message. null = not known.
    chatTeam(slot) {
        const s = this.s;
        if (!isInt(slot, 0, LIMITS.PLAY_PLACES - 1) || this.chatWatches(slot)) return null;
        if (s.mm) return isInt(s.mm.teams?.[slot], 0, 1) ? s.mm.teams[slot] : null;
        const letter = (t) => (typeof t === "string" && (t[slot] === "A" || t[slot] === "B") ? (t[slot] === "A" ? 0 : 1) : null);
        if (s.phase === "started") {
            const f = s.fight?.players?.find((p) => p.slot === slot);
            if (f && isInt(f.team, 0, 1)) return f.team;
            const c = letter(s.host?.cfg?.teams);
            if (c !== null) return c;
        }
        return letter(s.room?.t);
    }
    async chatWords(now) {
        const words = await getChatFilter(this.env, this.fetchFn, now);
        const v = chatFilterVersion();
        if (!words) return null;
        if (CHAT_RE.v !== v || CHAT_RE.words !== words) { CHAT_RE.v = v; CHAT_RE.words = words; CHAT_RE.res = compileSevere(words); }
        return CHAT_RE.res;
    }
    async onChat(ws, m) {
        const no = (code, extra = {}) => this.send(ws, { t: "chatNo", code, ...extra });
        const a = this.att(ws), s = this.s, slot = a.slot;
        if (!s || s.phase === "closed" || !(slot >= 0)) return;
        const p = s.players[slot];
        if (!p || p.left) return;
        if (this.chatWatches(slot) || (s.mm && p.guest)) return no("readonly");
        if (!CHAT_CHANNELS.includes(m.ch)) return no("bad_chat");
        const text = cleanLine(m.text);
        if (text === null) return no("bad_chat");
        const team = m.ch === "team" ? this.chatTeam(slot) : null;
        if (m.ch === "team" && team === null) return no("no_team");
        const now = this.now();
        const st = { at: a.cat };
        const wait = chatRate(st, now);
        if (wait > 0) return no("wait", { retryInMs: wait });
        this.setAtt(ws, { ...this.att(ws), cat: st.at });
        const res = await this.chatWords(now);
        const out = { t: "chat", from: slot, nick: p.nick ?? null, ch: m.ch, text: maskLine(text, res).text };
        for (const w of this.sockets()) {
            const k = this.att(w).slot;
            if (!(k >= 0) || !s.players[k] || s.players[k].left) continue;
            if (m.ch === "team" && (k !== slot && this.chatTeam(k) !== team)) continue;
            this.send(w, out);
        }
        // for a report of this account (its own words, as written: the moderator sees what was said); guests are never reported
        if (p.accountId && !p.guest) {
            const key = `chat:${p.accountId}`;
            const log = (await this.storage.get(key)) ?? [];
            log.push({ at: now, ch: m.ch, team, text });
            await this.storage.put(key, log.slice(-CHAT_LIMITS.LOG_LINES));
        }
    }
    // The lines of `them` (an account) that the reporter at `slot` could read: "all" ones, and "team" ones of his own team
    // when he plays. The newest REPORT_LINES, none older than REPORT_MAX_AGE_MS. [] when none.
    async chatForReport(slot, them, now) {
        const log = (await this.storage.get(`chat:${them}`)) ?? [];
        const myTeam = this.chatTeam(slot);
        return log.filter((l) => now - l.at <= CHAT_LIMITS.REPORT_MAX_AGE_MS && (l.ch === "all" || (myTeam !== null && l.team === myTeam)))
            .slice(-CHAT_LIMITS.REPORT_LINES).map((l) => ({ at: new Date(l.at).toISOString(), ch: l.ch, text: l.text }));
    }
    async chatForget() {
        for (const k of (await this.storage.list({ prefix: "chat:" })).keys()) await this.storage.delete(k);
    }

    // (part espect12) Is this hello one the leader banned? The account, or this copy's pc, or its connection.
    async isBanned(account, att) {
        const s = this.s;
        if (!s?.bans?.length) return false;
        const pc = att.pcId ? await sha256hex(`${s.banSalt}|pc|${att.pcId}`) : null;
        // DEV_BAN_IP_OFF=1 (local tests only: every bot comes from 127.0.0.1) leaves the connection out
        // (only with a local backend or none: production's backend URL is https, there it is always on)
        const ipOff = flag(this.env.DEV_BAN_IP_OFF) && !(backendBase(this.env) ?? "").startsWith("https://");
        const ip = att.ip && !ipOff ? await sha256hex(`${s.banSalt}|ip|${att.ip}`) : null;
        return s.bans.some((b) => (b.a && account?.accountId && b.a === account.accountId) || (pc && b.pc.includes(pc)) || (ip && b.ip.includes(ip)));
    }
    // (part espect12) tolobby: the WATCHING leader's "Everybody back to the room" (his own menu while he watches): the fight
    // ends, the players' copies go back to the room (relobby why "leader"). Code lobbies, the leader only, a fight going on.
    async onToLobby(ws, slot) {
        if (this.s?.mm || slot !== this.lead()) return this.send(ws, { t: "error", code: "tolobby_host_only" });
        await this.withLock(async () => {
            await this.load();
            const s = this.s;
            if (!s || s.phase !== "started") return;
            await this.relobby(slot, "leader");
            await this.save();
        });
        await this.armAlarm();
    }

    // ---------- (part espect12) the spectators' feed (option A of the owner: one copy sends the fight ONCE, the server
    // hands it out; PROTOCOL.md section 16) ----------
    // Only in a code lobby, only from the copy "start" named (feed: true), only while its session runs, contiguous blanks,
    // each message and the session's total capped. Kept in memory and, every FEED_CHUNK_MSGS messages, in one storage row
    // (fd:<n>), for a spectator who comes later; all of it deleted when the session ends (back to the room or closed).
    // Never waited for: the emitter does not hear back unless the feed stops (feedOff).
    feedState() {
        if (!this.feed) this.feed = { msgs: [], chars: 0, rows: 0, pending: [], lost: false, loaded: false };
        return this.feed;
    }
    async feedLoad() {
        const f = this.feedState(), s = this.s;
        if (f.loaded || !s?.feedOn) return f;
        f.loaded = true;
        if ((s.feedRows ?? 0) > 0 && f.msgs.length === 0) { // memory lost (the object was evicted): back from the rows
            const rows = await this.storage.list({ prefix: "fd:" });
            for (const items of rows.values()) for (const x of items) { f.msgs.push(x); f.chars += x.d.length; }
            f.rows = rows.size;
            const next = f.msgs.length ? f.msgs[f.msgs.length - 1].b + f.msgs[f.msgs.length - 1].n : 0;
            if (next !== s.feedNext) f.lost = true; // (the last messages before the eviction were not in a row yet)
        }
        return f;
    }
    async onFeed(ws, a, data, now) {
        if (now - (a.fw ?? 0) > LIMITS.MSG_RATE_WINDOW_MS) { a.fw = now; a.fn = 0; }
        a.fn = (a.fn ?? 0) + 1;
        this.setAtt(ws, a);
        if (a.fn > LIMITS.FEED_RATE_CUT) return this.fail(ws, "rate_limited");
        if (data.length > LIMITS.MSG_MAX_BYTES) return this.fail(ws, "too_big", { max: LIMITS.MSG_MAX_BYTES });
        await this.load();
        const s = this.s;
        if (!s || s.mm || s.phase !== "started" || !s.feedOn || a.slot !== s.feedSlot) return; // (not the emitter: nothing)
        if (s.feedStopped) return;
        let m;
        try { m = JSON.parse(data); } catch { return; }
        if (!isInt(m.b, 0, 100_000_000) || !isInt(m.n, 1, 240) || typeof m.d !== "string" || m.d.length > LIMITS.FEED_MSG_MAX_CHARS || !B64_RE.test(m.d) ||
            (m.c !== undefined && (typeof m.c !== "string" || m.c.length > 512 || !B64_RE.test(m.c)))) return;
        const f = await this.feedLoad();
        const stop = (why) => { s.feedStopped = why; this.send(ws, { t: "feedOff", why }); for (const w of this.watchers()) this.send(w, { t: "feedOff", why }); };
        if (a.fn > LIMITS.FEED_RATE_N) return stop("rate");
        if (m.b !== (s.feedNext ?? 0)) return stop("gap"); // (the emitter dropped some: the spectators cannot follow on)
        if (f.chars + m.d.length > LIMITS.FEED_TOTAL_MAX_CHARS) { await this.save(); return stop("total"); }
        const x = { b: m.b, n: m.n, d: m.d, ...(m.c ? { c: m.c } : {}) }; // (part rachajuego13: "e", the end of a quiet batch, is not kept)
        f.msgs.push(x);
        f.chars += m.d.length;
        f.pending.push(x);
        s.feedNext = m.b + m.n;
        const out = JSON.stringify({ t: "feed", ...x });
        for (const w of this.watchers()) { try { w.send(out); } catch { /* closed */ } }
        // (part rachajuego13) a quiet batch's last message (e: 1) also closes the row: the object may sleep until the next batch
        // and its memory would be lost (a late spectator then needs every blank from storage)
        if (f.pending.length >= LIMITS.FEED_CHUNK_MSGS || (m.e === 1 && f.pending.length > 0)) {
            await this.storage.put(`fd:${String(f.rows).padStart(6, "0")}`, f.pending);
            f.rows++;
            f.pending = [];
            s.feedRows = f.rows;
            await this.save(); // (one row for the chunk, one for the state: every ~8 s)
        }
    }
    watchers() {
        return this.sockets().filter((w) => this.att(w).watch === true);
    }
    // ---------- (part rachajuego13, the owner: "si, sumalo") a room nobody watches: the emitter holds the feed and sends it
    // in batches (FEED_QUIET in gs/net.c: every 60 s), so the object can sleep between them; anyone who watches = live again
    // (the held part at once, then as before). Only with an emitter that declared caps "feedq" (an older game: always live,
    // as before). Live at the start = someone waits in the room (he follows the fight from its start).
    feedQuietCap(k) {
        return this.s?.players?.[k]?.caps?.includes(CAPS.FEEDQ) === true;
    }
    feedLiveNow(atStart = false, gone = null) {
        const inS = this.slotsIn();
        return this.sockets().some((w) => { const a = this.att(w); return w !== gone && a.watch === true || (atStart && a.slot >= 0 && !inS.includes(a.slot)); });
    }
    async feedPaceCheck(gone = null) {
        await this.withLock(async () => {
            await this.load();
            const s = this.s;
            if (!s || s.mm || s.phase !== "started" || !s.feedOn || s.feedStopped || !this.feedQuietCap(s.feedSlot)) return;
            const live = this.feedLiveNow(false, gone);
            if (live === (s.feedLive !== false)) return;
            s.feedLive = live;
            await this.save();
            this.sendSlot(s.feedSlot, { t: "feedPace", live });
        });
    }
    // (part espect12b) the last fight's cosmetics of the 4 players to a socket that watches (when it reads them)
    sendCosmTo(w) {
        const a = this.att(w), p = this.s?.players?.[a.slot];
        if (!this.cosmLast || !p?.caps?.includes(CAPS.COSMETICS)) return;
        for (const msg of this.cosmLast) this.send(w, msg);
    }
    // what a spectator needs to compute the fight from its first blank: the session's cfg (the leader's, as in "start"),
    // which places play, their nicks; then the feed. (C1 cosmetics of the players go to the spectators in part 3.)
    feedStartMsg(to) {
        const s = this.s;
        const out = { t: "feedStart", sessionId: s.sessionId, cfg: s.host?.cfg ?? null, humans: this.slotsIn(), emitter: s.feedSlot,
            nicks: this.slotsIn().map((k) => s.players[k]?.nick ?? null), next: s.feedNext ?? 0 };
        // (fixb13) the players' favourites as in their "start" (the select's cursors start on them: the spectator computes the same)
        if (s.players[to]?.caps?.includes(CAPS.LOOKS)) out.looks = this.looksList();
        if (Number.isSafeInteger(s.seed)) out.seed = s.seed; // (fixb13b) the players' seed: the spectator computes the same draws
        return out;
    }
    // (fixb13) every playing slot's favourite from its hello: [{slot, c, cos, dmg}] (none = left out); once the session
    // started, the list frozen then (s.looks)
    looksList() {
        const s = this.s;
        if (Array.isArray(s.looks)) return s.looks;
        return this.slotsIn().filter((k) => s.players[k]?.look).map((k) => ({ slot: k, ...s.players[k].look }));
    }
    // watch / unwatch: a spectator (or the watching leader) follows the fight or stops. A late one gets the backlog first.
    async onWatch(ws, on) {
        await this.load();
        const s = this.s, a = this.att(ws);
        if (!s || s.mm) return;
        if (!on) { this.setAtt(ws, { ...a, watch: false }); return this.feedPaceCheck(); } // (part rachajuego13)
        if (s.phase !== "started" || !s.feedOn || this.slotsIn().includes(a.slot)) return this.send(ws, { t: "feedNone" });
        if (this.now() - (a.bkAt ?? 0) < LIMITS.FEED_BACKLOG_GAP_MS) return this.send(ws, { t: "feedWait", retryInMs: LIMITS.FEED_BACKLOG_GAP_MS });
        await this.withLock(async () => {
            const f = await this.feedLoad();
            this.setAtt(ws, { ...this.att(ws), watch: true, bkAt: this.now() });
            this.send(ws, { ...this.feedStartMsg(a.slot), lost: f.lost || Boolean(s.feedStopped) });
            let part = [], chars = 0;
            for (const x of f.msgs) {
                if (chars + x.d.length > LIMITS.FEED_BULK_MAX_CHARS && part.length) { this.send(ws, { t: "feedBulk", items: part }); part = []; chars = 0; }
                part.push(x);
                chars += x.d.length;
            }
            if (part.length) this.send(ws, { t: "feedBulk", items: part });
            this.sendCosmTo(ws); // (part espect12b) what the players wear
        });
        await this.feedPaceCheck(); // (part rachajuego13) someone watches: the emitter sends what it held at once, then live
    }
    // at the session's start: the emitter is the lowest place that plays; the ones waiting in the room follow it at once
    feedBegin() {
        const s = this.s;
        s.feedOn = !s.mm && !flag(this.env.SPECTATE_OFF);
        s.feedSlot = s.feedOn ? Math.min(...this.slotsIn()) : null;
        s.feedNext = 0;
        s.feedRows = 0;
        s.feedStopped = null;
        s.feedLive = this.feedLiveNow(true); // (part rachajuego13)
        this.feed = undefined;
        this.feedState().loaded = true;
    }
    feedWatchersAtStart() {
        const s = this.s;
        if (!s.feedOn) return;
        const inS = this.slotsIn();
        for (const w of this.sockets()) {
            const a = this.att(w);
            if (a.slot >= 0 && !inS.includes(a.slot)) { this.setAtt(w, { ...a, watch: true, bkAt: this.now() }); this.send(w, this.feedStartMsg(a.slot)); }
        }
    }
    async feedEnd() {
        const s = this.s;
        if (s && (s.feedRows ?? 0) > 0) for (const k of (await this.storage.list({ prefix: "fd:" })).keys()) await this.storage.delete(k);
        if (s) { s.feedOn = false; s.feedSlot = null; s.feedRows = 0; s.feedNext = 0; s.feedStopped = null; }
        this.feed = undefined;
        this.cosmLast = null; // (part espect12b)
        for (const w of this.watchers()) { this.setAtt(w, { ...this.att(w), watch: false }); this.send(w, { t: "feedEnd" }); }
    }

    // (part randsel) the spectator's place the watching leader is shown in (his room message's w): nobody else takes it
    leaderSeat() {
        const s = this.s, r = s?.room;
        return !s || s.mm || !r || r.f?.[0] !== "W" || !isInt(r.w, LIMITS.PLAY_PLACES, LIMITS.ROOM_PLACES - 1) ? -1 : r.w;
    }

    freeSlot(slot) {
        const s = this.s;
        if (!s.players[slot]) return;
        if (s.mm) s.mm.slots[slot].used = false; // TURN refused at hello: the pass can be used again
        s.players[slot] = null;
        if (slot === this.lead()) s.host = null;
    }

    // ---------- ready: candidates ----------
    validCands(list) {
        if (!Array.isArray(list) || list.length > LIMITS.CAND_MAX) return null;
        const out = [];
        for (const c of list) {
            if (!c || !["host", "srflx", "relay"].includes(c.k)) return null;
            const a = parseAddr(c.a);
            if (!a) return null;
            if (c.k === "host" && !a.priv) return null;
            if (c.k !== "host" && a.priv) return null;
            out.push({ k: c.k, a: `${a.ip}:${a.port}` });
        }
        return out;
    }

    async onReady(ws, slot, m) {
        const cand = this.validCands(m.cand);
        if (!cand) return this.send(ws, { t: "error", code: "bad_candidates" });
        let cfg = null;
        if (m.cfg !== undefined) {
            if (slot !== this.lead()) return this.send(ws, { t: "error", code: "cfg_host_only" });
            if (!m.cfg || typeof m.cfg !== "object" || Array.isArray(m.cfg) || canonical(m.cfg).length > LIMITS.CFG_MAX_BYTES) return this.send(ws, { t: "error", code: "bad_cfg" });
            cfg = m.cfg;
        }
        const st = backendBase(this.env) ? await getStatus(this.env, this.fetchFn, this.now()) : { status: { turnOnly: false } };
        const turnOnly = st.status?.turnOnly === true || flag(this.env.FORCE_TURN_ONLY);
        // (C-T) the awards rules, read before the lock (cached 60 s; a failure is not repeated for 60 s): they are frozen
        // for the whole session if this "ready" starts it. Never an error: without them the session goes on as before.
        let tags = null, integ = null, tvc = null;
        if (this.s?.phase === "lobby" && backendBase(this.env)) {
            try { tags = (await getTags(this.env, this.fetchFn, this.now())).tags; } catch { tags = null; }
            // (part antitrampas14) the backend's integrity switches, frozen for the session like the tags (null = an older
            // backend: the results are judged and reported exactly as before)
            try { integ = await integrityConfig(this.env, this.fetchFn, this.now()); } catch { integ = null; }
            // (part tv15) the TV block: tvInputs only to a backend that announced it, only in ranked matchmaker rooms
            try { tvc = await tvConfig(this.env, this.fetchFn, this.now()); } catch { tvc = null; }
        }
        await this.withLock(async () => {
            await this.load();
            const s = this.s, p = s.players[slot];
            if (!p) return;
            p.cand = cand;
            p.nat = { symmetric: m.nat?.symmetric === true };
            p.hideIp = m.hideIp === true;
            p.ready = true;
            if (cfg && s.host && !s.mm) s.host.cfg = cfg; // (W1) a matchmaker room's rules are the server's (start.mm)
            if (s.phase === "lobby") {
                // (part lobbyfull) a code lobby whose host chose free places (cfg.free: CPU / empty): only its humans
                const plan = s.mm ? null : lobbyPlan(s.host?.cfg, this.leadWatches());
                // (part espect12) a leader who watches from a spectator's place starts it himself (his own ready)
                const leadOk = !this.leadWatches() || s.players[this.lead()]?.ready === true;
                const full = plan ? plan.humans.every((k) => s.players[k] && s.players[k].ready && s.players[k].connected) &&
                                    (plan.free[0] !== "W" || s.players[0]?.ready === true) && leadOk && // (part randsel) a watching host starts it himself
                                    s.players.slice(0, LIMITS.PLAY_PLACES).every((q, k) => !q || plan.humans.includes(k) || (k === 0 && plan.free[0] === "W"))
                                  : s.players.slice(0, LIMITS.PLAY_PLACES).every((q) => q && q.ready && q.connected) && leadOk;
                if (!full && plan && this.lobbyUnready(plan)) {
                    await this.save();
                    return;
                }
                if (full) {
                    s.humans = plan ? plan.humans : null; // (part lobbyfull) null = the 4 slots, as before
                    s.phase = "started";
                    s.turnOnly = turnOnly;
                    s.tags = tags; // (C-T) frozen for the session: every fight's tagsVersion and every start/session message
                    s.integ = integ ? { v: integ.v, majority: integ.majority, waitBoth: integ.waitBoth } : null; // (antitrampas14)
                    s.tv = tvc && tvc.enabled && s.mm?.mode === "ranked" ? { v: tvc.v } : null; // (part tv15)
                    s.looks = null;
                    s.looks = this.looksList(); // (fixb13) frozen too: a reconnection's or a spectator's copy gets the same list
                    s.seed = (randomBytes(4).reduce((a, x) => a * 256 + x, 0)) || 1; // (fixb13b) a new random seed (1..2^32-1) for each session: the game's "Random"
                    // (fixd13) a new session of the room (the first one, or the next one after "back to the lobby"): the game
                    // counts its fights from 1 again (roomN / gameN); the cosmetics' "40 calls a session" is this session's
                    // (the 20 s between two backend calls stays across the sessions, except the session start's own call:
                    // see askEarlyCosmetics, fixd13b)
                    s.fightBase = Math.max(0, (s.nextFight ?? 1) - 1);
                    s.cosm = { calls: 0, last: s.cosm?.last ?? 0 };
                    s.t0 = this.now() + LIMITS.PUNCH_DELAY_MS;
                    if (s.mm) s.mm.selectBy = this.now() + s.mm.selectMaxMs;
                    for (const [x, y] of this.pairs()) s.links[linkKey(x, y)] = this.planLink(x, y);
                    this.feedBegin(); // (part espect12)
                    await this.save();
                    for (const k of this.slotsIn()) this.sendSlot(k, this.sessionFor(k, s.t0, "start"));
                    if (!s.mm) { // (part randsel) the ones who wait in the room (spectators, a watching host): the fight began
                        const inS = this.slotsIn(), ro = { t: "roster", players: this.roster() };
                        for (let k = 0; k < s.players.length; k++) if (s.players[k] && !inS.includes(k)) this.sendSlot(k, ro);
                        this.feedWatchersAtStart(); // (part espect12) they follow the select and the fight at once
                    }
                    this.askEarlyCosmetics(s.nextFight, true); // (C1b) sent after this handler, outside the lock (fixd13: the session's start)
                } else {
                    await this.save();
                    this.broadcast({ t: "roster", players: this.roster() });
                }
            } else if (s.phase === "started") {
                // a player that came back: new candidates, a new punch round on its 3 links
                const t0 = this.now() + LIMITS.PUNCH_DELAY_MS;
                for (const k of this.slotsIn()) if (k !== slot) s.links[linkKey(slot, k)] = this.planLink(Math.min(slot, k), Math.max(slot, k));
                await this.save();
                this.sendPunch(slot, this.slotsIn().filter((k) => k !== slot), t0);
            }
        });
    }

    // How a link starts: try direct, or straight to TURN (solo-TURN switch, a player hiding its IP, symmetric NAT).
    planLink(a, b) {
        const s = this.s, A = s.players[a], B = s.players[b];
        const hide = s.turnOnly || A.hideIp || B.hideIp;
        const sym = A.nat.symmetric || B.nat.symmetric;
        // TURN mode "a" = both sides relayed (nobody sees the other's IP); "b" = one side's relay (half the bytes)
        const mode = hide ? "a" : "b";
        const relayOf = mode === "a" ? "both" : A.nat.symmetric ? a : B.nat.symmetric ? b : a;
        return { a, b, try: hide || sym ? "turn" : "direct", mode, relayOf, route: null, rep: {}, attempts: 0 };
    }

    // What player `me` may know about player `q`: with direct allowed, the public (STUN) and relay addresses, plus the
    // local-network address only when both come from the same public IP (same router); with mode "a", only the relay.
    candsFor(me, q) {
        const s = this.s, L = s.links[linkKey(me, q)], Q = s.players[q], M = s.players[me];
        if (!L || L.mode === "a") return Q.cand.filter((c) => c.k === "relay");
        const sameNet = M.ip && Q.ip && M.ip === Q.ip;
        return Q.cand.filter((c) => c.k !== "host" || sameNet);
    }

    linkHint(me, q) {
        const L = this.s.links[linkKey(me, q)];
        return { peer: q, try: L.try, mode: L.mode, relayOf: L.relayOf, route: L.route };
    }

    sessionFor(me, t0, t = "session") {
        const s = this.s, now = this.now();
        const peers = this.slotsIn().filter((k) => k !== me).map((k) => ({ slot: k, nick: s.players[k]?.nick ?? null, cand: s.players[k] ? this.candsFor(me, k) : [], ...this.linkHint(me, k) }));
        const out = { t, slot: me, sessionId: s.sessionId, sid32: s.sid32, key: s.key, cfg: s.mm ? s.mm.rules : (s.host?.cfg ?? null), turnOnly: s.turnOnly, peers, serverTime: now };
        if (s.mm) out.mm = this.mmInfo();
        // (C-T) the frozen awards rules, only to a copy that declared it reads them (the game of today counts JSON tokens)
        if (s.tags && s.players[me]?.caps?.includes(CAPS.TAGS)) out.tags = s.tags;
        // (fixb13, the owner: "el personaje favorito y su traje y todo debe preseleccionarse en el selector online") every playing
        // slot's saved favourite as its hello said it (character, costume, battle-damaged), the same list to every copy (the
        // select's cursors are the game's state: all 4 start them from this); only to a copy that declared it reads them
        if (s.players[me]?.caps?.includes(CAPS.LOOKS)) out.looks = this.looksList();
        // (fixb13b) the session's seed: every copy seeds the game's generators with it when the session starts (a new one per
        // session; before, every session of 4 began from the same boot state and drew the same "Random" map / character)
        if (Number.isSafeInteger(s.seed)) out.seed = s.seed;
        if (s.players[me]?.caps?.includes(CAPS.STREAK)) out.streak = this.streakList(); // (part rachajuego13) the 4 win streaks, for the select
        if (s.mm?.mode === "ranked" && s.players[me]?.caps?.includes(CAPS.STREAK)) out.ranks = s.mm.slots.map((x) => x?.rank ?? null); // (part puntos15) the 4 rank letters under the select's names (ranked only; an older game ignores it)
        if (s.feedOn && s.feedSlot === me) out.feed = { next: s.feedNext ?? 0, ...(this.feedQuietCap(me) ? { live: this.feedLiveNow(t === "start") } : {}) }; // (part espect12) this copy sends the spectators' feed (part rachajuego13: live / quiet)
        if (t0) { out.t0 = t0; out.t0In = Math.max(0, t0 - now); }
        return out;
    }

    sendPunch(me, others, t0) {
        const now = this.now();
        this.sendSlot(me, { t: "punch", t0, t0In: Math.max(0, t0 - now), serverTime: now, peers: others.map((k) => ({ slot: k, cand: this.candsFor(me, k), ...this.linkHint(me, k) })) });
        for (const k of others) this.sendSlot(k, { t: "punch", t0, t0In: Math.max(0, t0 - now), serverTime: now, peers: [{ slot: me, cand: this.candsFor(k, me), ...this.linkHint(k, me) }] });
    }

    // ---------- links: what each end measured -> route of each link ----------
    validPath(x) {
        if (x === undefined || x === null) return { ok: false };
        if (typeof x !== "object") return null;
        const ok = x.ok === true;
        if (ok && (!isNum(x.p50, 0, 10000) || !isNum(x.loss ?? 0, 0, 100))) return null;
        return ok ? { ok, p50: x.p50, loss: x.loss ?? 0 } : { ok: false };
    }

    async onLinks(ws, slot, m) {
        if (!Array.isArray(m.links) || m.links.length > 3) return this.send(ws, { t: "error", code: "bad_links" });
        const reps = [];
        for (const l of m.links) {
            if (!l || !isInt(l.peer, 0, 3) || l.peer === slot) return this.send(ws, { t: "error", code: "bad_links" });
            const d = this.validPath(l.direct), u = this.validPath(l.turn);
            if (!d || !u) return this.send(ws, { t: "error", code: "bad_links" });
            reps.push({ peer: l.peer, direct: d, turn: u });
        }
        await this.withLock(async () => {
            await this.load();
            const s = this.s;
            if (s.phase !== "started") return;
            let abort = null;
            for (const r of reps) {
                const L = s.links[linkKey(slot, r.peer)];
                if (!L) continue;
                L.rep[slot] = { direct: r.direct, turn: r.turn };
                const other = L.a === slot ? L.b : L.a;
                if (!L.rep[other]) continue;
                const route = decideRoute(L, s.turnOnly || s.players[L.a].hideIp || s.players[L.b].hideIp);
                if (route.route === "failed") {
                    if (L.attempts < LIMITS.REPUNCH_MAX) {
                        L.attempts++;
                        L.rep = {};
                        L.try = "turn";
                        const t0 = this.now() + LIMITS.PUNCH_DELAY_MS;
                        this.sendPunch(L.a, [L.b], t0);
                        continue;
                    }
                    abort = [L.a, L.b];
                    break;
                }
                L.route = route.route;
                L.rtt = route.rtt;
                L.loss = route.loss;
                this.sendSlot(L.a, { t: "route", peer: L.b, route: L.route, mode: L.mode, relayOf: L.relayOf });
                this.sendSlot(L.b, { t: "route", peer: L.a, route: L.route, mode: L.mode, relayOf: L.relayOf });
            }
            await this.save();
            if (abort) await this.closeSession("link_failed", { slots: abort });
            else if (s.mm && !s.mm.latencyChecked && Object.keys(s.links).length === 6 && Object.values(s.links).every((L) => L.route)) {
                // (W1, P3) the worst of the 6 measured links against the strictest connection choice; never opened.
                // Over it: the room closes before the selector, without blame, and the 4 go back to the queue.
                s.mm.latencyChecked = true;
                s.mm.selectFrom = this.now(); // (R5, part randsel) the select opens after this: its 45 s are counted from here
                let worst = null;
                for (const L of Object.values(s.links)) if (Number.isFinite(L.rtt) && (!worst || L.rtt > worst.rtt)) worst = L;
                s.mm.worstMs = worst ? worst.rtt : null;
                await this.save();
                if (worst && s.mm.capMs !== null && worst.rtt > s.mm.capMs + s.mm.marginMs) {
                    await this.closeSession("latency", { worstMs: Math.round(worst.rtt), capMs: s.mm.capMs }, { incompatSlots: [worst.a, worst.b] });
                }
            }
        });
        await this.armAlarm();
    }

    // ---------- fights and results ----------
    async onFight(ws, slot, m) {
        if (slot !== 0) return this.send(ws, { t: "error", code: "fight_host_only" });
        if (!isInt(m.n, 1, 100000) || !isInt(m.map, 0, 255) || !validTeamList(m.players, true)) return this.send(ws, { t: "error", code: "bad_fight" });
        let n = m.n;
        const begun = await this.withLock(async () => {
            await this.load();
            const s = this.s;
            if (s.phase !== "started") { this.send(ws, { t: "error", code: "not_started" }); return false; }
            n = this.roomN(m.n); // (fixd13) the game's number in this session -> the room's
            if (n !== s.nextFight || (s.fight && !s.fight.done)) { this.send(ws, { t: "error", code: "bad_fight_number", expect: this.gameN(s.nextFight) }); return false; }
            if (!this.teamListFits(m.players)) { this.send(ws, { t: "error", code: "bad_fight", detail: "players" }); return false; } // (part lobbyfull)
            if (s.mm) {
                // (W1) the teams are the server's, and in RANKED at most maxFights fights per match (the game's own cap is not
                // trusted). (W1d) quick has no cap: unlimited rematches, there are no points
                if (s.mm.mode === "ranked" && m.n > s.mm.maxFights) { this.send(ws, { t: "error", code: "fight_limit", max: s.mm.maxFights }); return false; }
                if (m.players.some((p) => p.team !== s.mm.teams[p.slot])) { this.send(ws, { t: "error", code: "bad_fight", detail: "teams", teams: s.mm.teams }); return false; }
            }
            s.fight = { n, map: m.map, players: m.players.map((p) => ({ slot: p.slot, team: p.team, character: p.character })), startedAt: this.now(), results: {}, firstResultAt: null, done: false };
            await this.save();
            if (this.reportsMatches()) {
                await this.enqueue(`live:${this.matchId(n)}:started`, "/tagteam/ingest/live", {
                    matchId: this.matchId(n), state: "started", ...this.fightMode(), map: m.map,
                    players: s.fight.players.map((p) => ({ accountId: s.players[p.slot].accountId, slot: p.slot, team: p.team, character: p.character })),
                    route: this.liveRoute(),
                });
            }
            this.broadcast({ t: "fight", n: m.n }, 0); // (fixd13: the game's own number)
            return true;
        });
        await this.armAlarm();
        if (begun) await this.sendCosmetics(n);
    }

    // ---------- (part C1b) the manifest BEFORE the selection closes ----------
    // The fight's own call (C1, onFight) comes with the fight already begun, so with the owner's rule 489-3 (a rival's skin
    // that is not there when the fight loads is the base costume for the WHOLE fight) the first fight of every session
    // would show the base costumes. So the same call is made earlier: when the session starts (the 4 copies then punch,
    // meet and go to the character selection) and when a fight closes (for the next one's selection), with "early":true
    // in each message. Nothing is filtered by character (C1: the forms are other ids), so the copies have everything the
    // other players wear before anyone has picked: each copy downloads it during the punching and the selection (the
    // encrypted files stay in its disk cache for the next sessions). If that manifest is still fresh when the fight starts
    // (COSM_LIMITS.EARLY_FRESH_MS, its addresses live 10 min), the fight makes no call; otherwise (a long selection) it
    // makes its own as before. Same caps (one call per 20 s, 40 a session): a call the cap refuses before the selection is
    // simply not made (no "none" message), the fight tries again. COSM_EARLY=0 turns this off (C1 as it was).
    // Backend calls a session: today fights + 1 at most (the early one after the last fight, unused when the session
    // closes right after), instead of fights; incoming messages: +0.
    // (fixd13) start = the session's own start: the game forgets the last session's manifests when a session begins, so this
    // one must not be lost. Before, when it came within 20 s of the room's last call (a fight closed, then "back to the
    // lobby" and the next session at once: the owner's 2026-12-03 sequence), it was simply not made: no skin in that
    // session's selector nor in its first fight. (fixd13b; the owner, 2026-12-03: the skins at once) the session's start call
    // is never held back by the 20 s (one call more per session at most; it counts in the 40 of the session, and the next
    // calls keep their 20 s after it). Before fixd13b it waited for the rest of those 20 s: the selector showed the base
    // costumes for a while, and a fight that loaded before it arrived stayed in base costumes.
    askEarlyCosmetics(n, start = false) {
        if (this.env.COSM_EARLY === "0" || this.env.COSM_EARLY === 0) return;
        this.earlyQ = n;
        this.earlyStart = start;
    }
    async flushEarlyCosmetics() {
        const n = this.earlyQ, start = this.earlyStart === true;
        this.earlyQ = null;
        this.earlyStart = false;
        if (n) await this.sendCosmetics(n, true, start);
    }

    // ---------- cosmetics of the fight (part C1, TAGTEAM_API.md section 8) ----------
    // Once per fight, when slot 0 tells it: one call to the backend with the 4 accounts (all their characters: the forms
    // of the chosen one too); each capable copy gets "cosmetics" message(s) per slot: the other 3 with what it takes to
    // download and check their files, its own by id and hash only. The answer holds file keys: it is never stored
    // (neither in storage nor in a log), only passed on. A backend that fails or is slow (5 s, one retry) means base
    // costumes ("state":"none","why":"unavailable"); the fight never waits for it.
    // n = the room's fight number (roomN); the messages carry the game's (gameN). (fixd13) start: the session's start (see
    // askEarlyCosmetics).
    async sendCosmetics(n, early = false, start = false) {
        const plan = await this.withLock(async () => {
            await this.load();
            const s = this.s;
            if (!s || s.phase !== "started") return null; // (part menus12: a session with guests too: the accounts' cosmetics)
            if (early) {
                // (C1b) before fight n's selection closes: no fight running, n the next one (and within a ranked room's cap)
                if (s.nextFight !== n || (s.fight && !s.fight.done) || (s.mm?.mode === "ranked" && n > s.mm.maxFights)) return null;
            } else if (!s.fight || s.fight.n !== n) return null;
            if (!s.players.some((p) => p && !p.left && p.caps?.includes(CAPS.COSMETICS))) return null; // nobody can use it: no call
            const now = this.now(), c = s.cosm ?? { calls: 0, last: 0 };
            // (C1b) the fight's call is not needed when this fight's early manifest went out a moment ago
            if (!early && c.earlyN === n && c.earlyOk && now - c.earlyAt < COSM_LIMITS.EARLY_FRESH_MS) return null;
            const accounts = s.players.slice(0, LIMITS.PLAY_PLACES).map((p) => p?.accountId ?? null); // (part randsel: the 4 play places)
            // (part menus12; the owner: "cada jugador con cuenta muestra sus skins y accesorios; las CPU y los invitados salen
            // con traje base; un lugar vacio no tiene luchador") only the accounts present are asked for (the backend takes
            // 1..4); a place without an account (a guest, a CPU, an empty place) gets "none" = its base costume
            const present = [...new Set(accounts.filter(Boolean).map((a) => String(a).toLowerCase()))];
            if (backendBase(this.env) === null || !present.length) return null; // (nobody to show: nothing sent, every copy keeps the base costumes, as a guests-only session always did)
            const spaced = (early && start) || !c.last || now - c.last >= COSM_LIMITS.MIN_INTERVAL_MS; // (fixd13b: the start's call, at once)
            if (c.calls >= COSM_LIMITS.PER_SESSION || !spaced) return early ? null : { accounts, why: "rate" };
            s.cosm = { ...c, calls: c.calls + 1, last: now, ...(early ? { earlyN: n, earlyAt: now, earlyOk: false } : {}) };
            await this.save();
            // the slot's character: this fight's, or (early) the last fight's, a first guess of what it will pick again
            const pl = early ? s.lastFightPlayers ?? null : s.fight.players;
            const chosen = [0, 1, 2, 3].map((k) => pl?.find((p) => p.slot === k)?.character ?? null);
            return { accounts, present, chosen, prevLast: c.last };
        });
        if (!plan) return;
        let answer = null;
        if (!plan.why) {
            // no "characters" filter: each form (transformation, fusion) is another character id with its own model, and
            // neither the Worker nor the contract knows a character's forms; the character of this fight goes first
            const r = await cosmeticsSession(this.env, { accountIds: plan.present, sessionId: this.matchId(n) }, this.fetchFn, this.sleep, 2, this.env.__testCosmTimeoutMs);
            if (r.ok) answer = r.json;
            else plan.why = "unavailable";
        }
        await this.withLock(async () => {
            await this.load();
            const s = this.s;
            if (!s || s.phase !== "started") return; // closed meanwhile
            if (early ? s.nextFight !== n && !(s.fight && s.fight.n === n) : !s.fight || s.fight.n !== n) return; // another fight meanwhile
            if (early && !answer) {
                // (C1b) no manifest before the selection: nothing is sent (no "none" now) and the fight's own call may go at once
                // (this failed call does not hold it back 20 s; it still counts in the 40 of the session)
                s.cosm = { ...(s.cosm ?? {}), last: plan.prevLast ?? 0 };
                await this.save();
                return;
            }
            if (early) {
                s.cosm = { ...(s.cosm ?? {}), earlyOk: true };
                await this.save();
            }
            const per = answer ? readSession(answer, plan.present) : null;
            const expiresAt = answer ? expiresOf(answer) : null;
            answer = null;
            const entries = plan.accounts.map((a, k) => {
                if (!per || !a || s.players[k]?.accountId !== a) return { ok: false, why: plan.why ?? "unavailable" };
                return per.get(a.toLowerCase()) ?? { ok: false };
            });
            const gn = this.gameN(n); // (fixd13) the game's own number of that fight in this session
            const peerMsgs = entries.map((e, k) => peerMessages(gn, k, e, expiresAt, plan.chosen?.[k], early)); // the same for the 3 others
            for (let me = 0; me < 4; me++) {
                const p = s.players[me];
                if (!p || p.left || !p.caps?.includes(CAPS.COSMETICS)) continue;
                for (let k = 0; k < 4; k++) {
                    if (k === me) this.sendSlot(me, selfMessage(gn, k, entries[k], early));
                    else for (const msg of peerMsgs[k]) this.sendSlot(me, msg);
                }
            }
            // (part espect12b; the owner: spectators see skins and accessories) the ones who watch get the 4 players' as the
            // others do (outgoing messages: no cost); kept in memory only (never in storage) for one who starts watching later
            this.cosmLast = s.mm ? null : peerMsgs.flat();
            for (const w of this.watchers()) this.sendCosmTo(w);
        });
    }

    // ---------- (part tv15) the TV: who uploads the fight's inputs ----------
    // The match ingest's answer carries tv {want, id, uploadUrl, maxBytes, expiresAt, uploaderSlot} when the fight is a TV
    // candidate waiting for its file: ONE connected copy with the "tv" capability gets "tvUpload" (the backend's
    // uploaderSlot when it is there, else the lowest connected one). Nobody connected: nothing (the game asks GET
    // /me/tv/uploads after the session; TAGTEAM_API.md section 14). The URL is never stored nor logged.
    sendTvUpload(body, json) {
        const s = this.s, n = Number(/-(\d+)$/.exec(String(body?.matchId ?? ""))?.[1]);
        const msg = tvUploadMessage(Number.isInteger(n) ? this.gameNOf(n) : null, json);
        if (!s || !msg) return;
        const ok = (k) => { const p = s.players[k]; return p && p.accountId && !p.left && p.connected && p.caps?.includes(CAPS.TV); };
        const want = json.tv.uploaderSlot;
        const k = Number.isInteger(want) && ok(want) ? want : [0, 1, 2, 3].find(ok);
        if (k === undefined) return;
        this.sendSlot(k, msg);
    }

    // ---------- Zeni of a fight (part C1, TAGTEAM_API.md section 7) ----------
    // The match ingest's answer carries zeni[] (one entry per player). Each capable copy that is still connected gets
    // ITS OWN entry only. Sent once, when the ingest is delivered (no retry of its own; a copy that left gets nothing).
    sendZeni(body, json) {
        const s = this.s, n = Number(/-(\d+)$/.exec(String(body?.matchId ?? ""))?.[1]);
        if (!s || !Number.isInteger(n)) return;
        for (let k = 0; k < 4; k++) {
            const p = s.players[k];
            if (!p?.accountId || p.left || !p.caps?.includes(CAPS.ZENI)) continue;
            const msg = zeniMessage(this.gameNOf(n), json, p.accountId); // (fixd13: the game's number)
            if (msg) this.sendSlot(k, msg);
        }
        sendPoints(this, body, json); // (part puntos15) the fight's ranked points, to the same copies
    }

    // ---------- (part rachajuego13) the 4 ranked win streaks (TAGTEAM_API.md section 12) ----------
    // What the select shows beside each name: per meeting-point slot 0..3, [winStreak, multiplier in hundredths] (100 = no
    // fire), or null (no account / not known). From the profiles the Hub read for the search (a matchmaker room) or the one
    // read per account at the hello (a code lobby): no request of its own.
    streakList() {
        const s = this.s;
        return [0, 1, 2, 3].map((k) => (s.players[k]?.streak ? [s.players[k].streak.n, s.players[k].streak.m] : null));
    }
    // A rematch: the match ingest's answer has each player's streak after that fight (winStreakAfter) and the multiplier it
    // applied (winStreakMult). The streak shown next = after; its multiplier = the applied one when the fight added a win,
    // none when it went to 0, the one known before when it did not change. A "duplicate" answer has none of this: nothing
    // changes. Sent once to the copies that declared "streak" and are still there.
    async sendStreak(body, json) {
        const s = this.s, n = Number(/-(\d+)$/.exec(String(body?.matchId ?? ""))?.[1]);
        if (!s || !Array.isArray(json?.players)) return;
        let changed = false;
        for (const r of json.players) {
            if (!r || typeof r.accountId !== "string" || !Number.isInteger(r.winStreakAfter) || r.winStreakAfter < 0) continue;
            const p = s.players.find((q) => q && q.accountId && q.accountId.toLowerCase() === r.accountId.toLowerCase());
            if (!p) continue;
            const before = Number.isInteger(r.winStreakBefore) ? r.winStreakBefore : p.streak?.n;
            const after = r.winStreakAfter;
            let m = p.streak?.m ?? 100;
            if (after === 0) m = 100;
            else if (after === before + 1 && typeof r.winStreakMult === "number" && Number.isFinite(r.winStreakMult)) m = Math.round(r.winStreakMult * 100);
            p.streak = { n: after, m: Math.max(100, Math.min(m, 1000)) };
            changed = true;
        }
        if (!changed) return;
        await this.save();
        const msg = { t: "streak", n: Number.isInteger(n) ? this.gameNOf(n) : null, streak: this.streakList() }; // (fixd13: the game's number)
        for (let k = 0; k < 4; k++) {
            const p = s.players[k];
            if (p && !p.left && p.caps?.includes(CAPS.STREAK)) this.sendSlot(k, msg);
        }
    }

    matchId(n) {
        return `${this.s.sessionId}-${n}`;
    }

    // (fixd13) Fight numbers. The game counts its fights from 1 in EVERY session (net_relay4.c sFightN, reset at each
    // hello); a code lobby's room lives on across its sessions ("back to the lobby", relobby) and keeps ONE count, so that
    // matchId (sessionId-N, the same sessionId for the whole room) never repeats for the backend. s.fightBase = the room's
    // fights before this session: the room's number = the game's + fightBase; every message to the game carries the
    // game's. Before, the room kept expecting N+1 after a session that closed N fights, and every fight of the room's
    // next sessions was refused (bad_fight_number / no_such_fight: no result, no Zeni, no streak, no fight-time manifest).
    // A matchmaker room has one session: fightBase 0, nothing changes.
    roomN(n) {
        return n + (this.s?.fightBase ?? 0);
    }
    gameN(n) {
        return n - (this.s?.fightBase ?? 0);
    }
    gameNOf(n) { // a closed fight's own number in its session (kept for the last 8), even after the next session began
        return this.s?.fightNs?.[String(n)] ?? this.gameN(n);
    }

    // "direct" if every link went direct, "turn" if every link went through TURN; mixed links send "mixed" only when the
    // backend accepts it (LIVE_ROUTE_MIXED=1, contract change asked for), otherwise "turn".
    liveRoute(routes) {
        const r = routes ?? Object.values(this.s.links).map((L) => L.route).filter(Boolean);
        if (!r.length) return undefined;
        if (r.every((x) => x === "direct")) return "direct";
        if (r.every((x) => x === "turn")) return "turn";
        return flag(this.env.LIVE_ROUTE_MIXED) ? "mixed" : "turn";
    }

    async onResult(ws, slot, m) {
        const v = validResult(m);
        if (v.err) return this.send(ws, { t: "error", code: "bad_result", detail: v.err });
        const contentHash = await sha256hex(canonical(v.r));
        await this.withLock(async () => {
            await this.load();
            const s = this.s;
            if (!s.fight || s.fight.n !== this.roomN(m.n) || s.fight.done) return this.send(ws, { t: "error", code: "no_such_fight", n: m.n }); // (fixd13: the game's number)
            if (s.fight.results[slot]) return; // repeated: ignore (idempotent)
            if (!this.teamListFits(v.r.players)) return this.send(ws, { t: "error", code: "bad_result", detail: "players" }); // (part lobbyfull)
            s.fight.results[slot] = { hash: v.hash, contentHash, r: v.r, links: v.links, at: this.now(), ...(v.tv ? { tv: v.tv } : {}) };
            s.fight.firstResultAt ??= this.now();
            this.noteBothTeams(); // (antitrampas14, A3)
            // (part turn4) a link the copies moved to TURN in a fight (direct -> TURN only, never back): its route is TURN
            // for the next fights' live.route ("mixed" when some links are direct)
            for (const l of v.links ?? []) {
                const L = s.links[linkKey(slot, l.peer)];
                if (L && l.route === "turn" && L.route === "direct") L.route = "turn";
            }
            await this.save();
            if (this.expectedReporters().every((k) => s.fight.results[k])) await this.finishFight("all");
        });
        await this.armAlarm();
    }

    // (part antitrampas14, A3) every team of the fight has a report, or nobody of it left to send one (gone / a CPU
    // place). Before, the 60 s started with the FIRST result: one copy that sent its result right after the start closed
    // the fight 60 s later with only its own report (single / single_team: annulled) and the honest copies' results,
    // sent at the real end, were refused (no_such_fight).
    bothTeamsReported() {
        const s = this.s, f = s.fight;
        if (!f) return false;
        const teams = new Map();
        for (const p of f.players ?? []) {
            const t = teams.get(p.team) ?? { reported: false, present: false };
            if (f.results[p.slot]) t.reported = true;
            const q = s.players[p.slot];
            if (q && q.connected && !q.left) t.present = true;
            teams.set(p.team, t);
        }
        return teams.size > 0 && [...teams.values()].every((t) => t.reported || !t.present);
    }
    noteBothTeams() {
        const f = this.s?.fight;
        if (f && !f.done && f.firstResultAt && !f.bothAt && this.bothTeamsReported()) f.bothAt = this.now();
    }
    // When a fight that has results closes without the missing ones (the alarm).
    resultDeadline() {
        const f = this.s?.fight;
        if (!f || f.done || !f.firstResultAt) return null;
        if (!this.s.integ?.waitBoth) return f.firstResultAt + LIMITS.RESULT_WAIT_MS; // as before
        if (f.bothAt) return f.bothAt + LIMITS.RESULT_WAIT_MS;
        return Math.max(f.firstResultAt + LIMITS.RESULT_WAIT_MS, f.startedAt + LIMITS.RESULT_HARD_MS);
    }

    expectedReporters() {
        const inS = this.slotsIn();
        return this.s.players.map((p, k) => (p && p.connected && !p.left && inS.includes(k) ? k : -1)).filter((k) => k >= 0);
    }

    // All copies agree -> the result; otherwise the fight is a "problem" match (no result, no points) and the backend
    // is told why. Needs at least 2 agreeing copies (one copy alone is not checked by anyone).
    // closedBy (part antitrampas14): "all" = every copy that could report did, "wait" = the 60 s ran out (or the session
    // ended first), "hard" = the A3 hard cap with only one team's reports.
    async finishFight(closedBy = "wait") {
        const s = this.s, f = s.fight;
        if (!f || f.done) return;
        f.done = true;
        s.nextFight = f.n + 1;
        s.lastFightPlayers = f.players;
        // (fixd13) the game's number of this fight, for a Zeni / streak answer that comes after the next session began
        s.fightNs = Object.fromEntries([...Object.entries(s.fightNs ?? {}).slice(-7), [String(f.n), this.gameN(f.n)]]);
        this.askEarlyCosmetics(s.nextFight); // (C1b) the next fight's manifest, before its selection closes
        const reps = Object.entries(f.results).map(([k, x]) => ({ slot: Number(k), ...x }));
        // (part antitrampas14, A2) the strict-majority rule when the backend's switch was on at the session's start
        const opt = { majority: s.integ?.majority === true };
        const fightTeams = Object.fromEntries((f.players ?? []).map((p) => [p.slot, p.team]));
        const verdict = s.mm ? judgeMm(reps, s.mm.teams, s.players.map((p) => Boolean(p?.left)), opt)
            : judge(reps, { ...opt, teams: fightTeams, needBothTeams: new Set(reps.map((x) => fightTeams[x.slot])).size > 1 });
        const mid = this.matchId(f.n);
        const ended = new Date(this.now()).toISOString();
        if (s.mm) {
            s.mm.fightsDone = f.n;
            if (verdict.status === "ok") s.mm.anyCounted = true;
        }
        await this.save();
        this.broadcast({ t: "fightDone", n: this.gameN(f.n), status: verdict.status, reporters: reps.length, ...(s.tv ? { mid: this.matchId(f.n) } : {}) }); // (fixd13: the game's number; part tv15: the matchId, for GET /me/tv/uploads)
        if (s.mm) await this.tellHubProgress(s.mm.ref, f.n); // (part Q) the admin panel's "fights so far"
        if (!this.reporting()) return;
        if (!this.reportsMatches()) { // (part lobbyfull) a lobby with CPU / empty places: no match to the backend (no points
            // anyway; its contract wants 4 accounts); a player who left is still reported
            for (const p of verdict.r?.players ?? []) if (p.leftAtFrame !== null && p.leftAtFrame !== undefined) await this.reportLeave(p.slot, mid);
            return;
        }
        const base = verdict.r;
        if (base) {
            const body = {
                matchId: mid, ...this.fightMode(), startedAt: new Date(f.startedAt).toISOString(), endedAt: ended,
                durationSec: base.durationSec, map: base.map, gameVersion: s.host.version,
                players: base.players.map((p) => ({
                    accountId: s.players[p.slot].accountId, slot: p.slot, team: p.team, character: p.character,
                    leftAtFrame: p.leftAtFrame ?? null, ...(s.players[p.slot].ip ? { ip: s.players[p.slot].ip } : {}),
                })),
                winnerTeam: verdict.status === "ok" ? base.winnerTeam : -1,
                flags: { desync: verdict.desync, hashMismatch: verdict.hashMismatch, resultMismatch: verdict.resultMismatch },
                hashes: [0, 1, 2, 3].map((k) => f.results[k]?.hash).filter(Boolean),
            };
            if (base.series) body.series = base.series;
            if (base.summary) body.summary = base.summary;
            // (part antitrampas14, A1) the verdict and every copy's report, only to a backend that announced integrity at the
            // session's start (an older one refuses unknown fields with 400 and the outbox would drop the whole match)
            if (s.integ?.v >= 1) {
                const minor = new Set((verdict.minority ?? []).map((x) => x.slot));
                body.verdict = verdict.majority ? "majority" : verdict.status;
                body.reports = reps.map((x) => ({
                    slot: x.slot, ch: x.contentHash.slice(0, 16), hash: x.hash, winnerTeam: x.r.winnerTeam, desync: x.r.desync === true,
                    durationSec: x.r.durationSec, atS: Math.max(0, Math.min(86400, Math.round(((x.at ?? f.startedAt) - f.startedAt) / 1000))), minority: minor.has(x.slot),
                }));
                if (verdict.minority?.length) body.minority = verdict.minority.slice(0, 3);
                body.closedBy = closedBy;
            }
            // (C-T) the rules version frozen at the start of the session (outside the summary); only when the backend gave
            // a table, i.e. it has /public/tags (and with it, the field: an older backend refuses unknown fields with 400)
            // (part menus12, L) and only when every fighter's copy declared caps "tags" (it got the table in start and
            // showed its awards with it): a copy without it shows its build's table, so the frozen version would record
            // awards nobody saw; without tagsVersion the backend takes its current rules, as before C-T
            if (Number.isSafeInteger(s.tags?.v) && base.players.every((p) => s.players[p.slot]?.caps?.includes(CAPS.TAGS))) body.tagsVersion = s.tags.v;
            // (W1) the fields of B8 (bto-back eda40be), only to a backend that has the matchmaker routes (its config
            // answered): older ones refuse unknown fields with 400 and the outbox would drop the whole match
            if (s.mm?.backendMm) {
                body.sessionId = s.mm.ref;
                body.sessionAt = new Date(s.createdAt).toISOString();
                body.fightIndex = f.n;
                // per team (0, 1): a formed group or two solos (the backend's partner history and collusion marks)
                if (Array.isArray(s.mm.teamOrigin) && s.mm.teamOrigin.length === 2 && s.mm.teamOrigin.every((x) => x === "group" || x === "solo")) body.teamOrigin = s.mm.teamOrigin;
                for (const p of body.players) {
                    if (p.leftAtFrame === null) continue;
                    const why = f.leftIn?.[p.slot];
                    p.exit = f.surrendered?.[p.slot] ? "surrender" : why === 4 ? "quit" : why === 0 || why === undefined ? "disconnect" : "abandon";
                }
            }
            // (part tv15) the inputs every copy agreed on: only when the backend announced the TV at the session's start, the
            // fight counted with every copy in agreement (no minority) and the 4 copies sent the same (hash, frames)
            const tvh = tvInputsOf(s.tv, verdict, reps);
            if (tvh) body.tvInputs = tvh;
            await this.enqueue(`match:${mid}`, "/tagteam/ingest/match", body);
        }
        await this.enqueue(`live:${mid}:ended`, "/tagteam/ingest/live", { matchId: mid, state: "ended" });
        for (const lq of linkQuality(reps)) {
            const A = s.players[lq.a], B = s.players[lq.b];
            if (!A?.accountId || !B?.accountId) continue;
            await this.enqueue(`lq:${mid}:${lq.a}-${lq.b}`, "/tagteam/ingest/link-quality", { accountA: A.accountId, accountB: B.accountId, route: lq.route, rttMs: lq.rttMs, lossPct: lq.lossPct, matchId: mid });
        }
        for (const p of base?.players ?? []) {
            if (p.leftAtFrame === null || p.leftAtFrame === undefined) continue;
            if (s.mm && f.surrendered?.[p.slot]) continue; // (W1) a surrender is a normal defeat, not an abandon
            await this.reportLeave(p.slot, mid);
        }
        // (W1) a ranked fight that ends WITHOUT a valid result: whoever left in the middle (not a surrender) would escape
        // the -100 of leftAtFrame (no result = no points); the backend gets an "abandon" penalty instead (idempotent)
        if (s.mm?.mode === "ranked" && verdict.status !== "ok") {
            for (const k of Object.keys(f.leftIn ?? {}).map(Number)) {
                const acc = s.players[k]?.accountId;
                if (!acc || f.surrendered?.[k]) continue;
                await this.enqueue(`pen:${mid}:abandon:${acc}`, "/tagteam/ingest/penalty", { accountId: acc, kind: "abandon", matchRef: mid, idemKey: `${mid}:abandon:${acc}` });
            }
        }
    }

    async reportLeave(slot, mid) {
        const acc = this.s.players[slot]?.accountId;
        if (!acc || !this.reporting()) return;
        await this.enqueue(`rep:${mid}:leave:${acc}`, "/tagteam/ingest/report", { source: "game", targetId: acc, matchId: mid, reason: "leave", dedupeKey: `${mid}:leave:${acc}` });
    }

    // ---------- leaving, dropping, closing ----------
    async onLeave(ws, slot, m) {
        const why = isInt(m.why, 1, 6) ? m.why : null; // optional (W1): the game's reason; old games send none
        await this.withLock(async () => {
            await this.load();
            const s = this.s;
            if (s && !s.mm && why === 6 && s.players[slot] && !s.players[slot].left && (s.phase === "started" || s.phase === "lobby")) {
                // (part randsel) a code lobby's session ends BACK TO THE LOBBY (the end menu's Back to the Lobby, the host
                // going back from the select, a player who left the fight): the room stays, with its players, places,
                // rules and level; this copy comes back to it with the same code (its slot kept RELOBBY_MS)
                const p = s.players[slot];
                p.connected = false;
                p.ready = false;
                p.awayUntil = this.now() + LIMITS.RELOBBY_MS;
                if (s.phase === "started") await this.relobby(slot);
                else this.broadcast({ t: "roster", players: this.roster() });
                await this.save();
                return;
            }
            if (s.mm && why === 3 && s.fight && !s.fight.done) s.fight.surrendered = { ...(s.fight.surrendered ?? {}), [slot]: true };
            await this.markLeft(slot, isInt(m.frame, 0, 10_000_000) ? m.frame : null, { why, by: "leave" });
            await this.save();
        });
        if (why === 3) await sendSurrenderPreview(this, ws, slot, previewSurrender); // (part puntos15) before the socket closes
        this.setAtt(ws, { ...this.att(ws), slot: -2 });
        try { ws.close(1000, "left"); } catch { /* */ }
        await this.armAlarm();
    }

    async markLeft(slot, frame, info = {}) {
        const s = this.s, p = s.players[slot];
        if (!p) return;
        if (s.phase === "lobby" && s.mm) return this.closeSession("no_show", { slot }, { dropSlots: [slot] }); // before start: no blame
        if (!s.mm && s.phase === "started" && !this.slotsIn().includes(slot) && slot !== this.lead()) {
            // (part randsel) a spectator who leaves during the fight: only out of the room's list; nothing for the players
            this.freeSlot(slot);
            this.broadcast({ t: "roster", players: this.roster() });
            return;
        }
        if (s.phase === "lobby") {
            if (slot === this.lead()) return this.closeSession("host_left");
            this.freeSlot(slot);
            this.lobbyUnready();
            this.broadcast({ t: "roster", players: this.roster() });
            return;
        }
        if (p.left) return;
        if (s.mm && s.phase === "started" && s.mm.fightsDone === 0 && !(s.fight && !s.fight.done)) {
            // (W1) leaving the character select / map vote of fight 1 (or dropping there for 60 s): the room dissolves.
            // A copy that had reported another slot (abort) leaves because of that one: no blame for it.
            p.left = true;
            p.connected = false;
            // still connecting (the 6 links not decided yet): nobody was in the selector, no blame
            if (!s.mm.latencyChecked) return this.closeSession("no_show", { slot }, { dropSlots: [slot] });
            // (R5, part randsel) the select's time ran out and its culprits were accepted (onAbort): every leave from here
            // on is because of that (the game makes every copy leave a few seconds later): no new blame; the culprits
            // (already penalized once there) are the ones out of the queue, the others go back to it
            const culprits = s.mm.culprits ?? [];
            if (culprits.length) {
                const first = culprits[0];
                return this.closeSession("select_abort", { slot: first, why: "select_timeout", penalty: s.mm.culpritPen?.[first] === true, ...(culprits.length > 1 ? { slots: culprits } : {}) },
                    { dropSlots: culprits });
            }
            const v = Object.entries(s.mm.votes).find(([, voters]) => voters.includes(slot));
            if (v) {
                const [accused, reason] = v[0].split(":");
                return this.closeSession("select_abort", { slot: Number(accused), why: reason, penalty: false }, { dropSlots: [slot] });
            }
            const pen = await this.mmPenalty(slot, "selector_back");
            return this.closeSession("select_abort", { slot, why: "select_back", penalty: pen }, { dropSlots: [slot] });
        }
        p.left = true;
        p.connected = false;
        this.broadcast({ t: "peer", slot, state: "left", frame }, slot);
        if (s.fight && !s.fight.done) {
            s.fight.leftIn = { ...(s.fight.leftIn ?? {}), [slot]: info.why ?? 0 };
            if (!(s.mm && s.fight.surrendered?.[slot])) await this.reportLeave(slot, this.matchId(s.fight.n));
            this.noteBothTeams(); // (antitrampas14, A3: a team with nobody left counts as reported)
            if (this.expectedReporters().every((k) => s.fight.results[k]) && Object.keys(s.fight.results).length) await this.finishFight("all");
        }
        if (s.players.every((q) => !q || q.left)) await this.closeSession("everyone_left");
    }

    async onDrop(ws) {
        const a = this.att(ws);
        if (!(a.slot >= 0)) return;
        await this.withLock(async () => {
            await this.load();
            const s = this.s;
            if (!s || s.phase === "closed") return;
            const p = s.players[a.slot];
            if (!p || !p.connected) return;
            if (this.socketOf(a.slot).some((w) => w !== ws)) return; // already replaced by a reconnection
            if (!s.mm && s.phase === "started" && a.slot !== this.lead() && !this.slotsIn().includes(a.slot)) { // (part randsel) a spectator dropped: out
                this.freeSlot(a.slot);
                this.broadcast({ t: "roster", players: this.roster() });
            } else if (p.awayUntil && !s.mm && s.phase === "lobby") { // (part randsel) away between the fight and the room: kept
                p.connected = false;
            } else if (s.phase === "lobby" && a.slot !== this.lead() && !s.mm) { // (W1) a matchmaker room keeps the slot (the pass is spent)
                this.freeSlot(a.slot);
                this.lobbyUnready();
                this.broadcast({ t: "roster", players: this.roster() });
            } else {
                p.connected = false;
                p.goneAt = this.now();
                if (s.phase === "started") this.broadcast({ t: "peer", slot: a.slot, state: "gone", backWithinS: LIMITS.GRACE_MS / 1000 }, a.slot);
                if (s.players.every((q) => !q || !q.connected)) s.allGoneAt = this.now();
            }
            await this.save();
        });
        await this.armAlarm();
    }

    async onClose(ws, slot) {
        await this.load();
        if (this.s?.mm) return this.onLeave(ws, slot, {}); // (W1) nobody owns a matchmaker room: "close" = this copy leaves
        if (slot !== this.lead()) return this.send(ws, { t: "error", code: "close_host_only" });
        await this.withLock(async () => {
            await this.load();
            await this.closeSession("host_closed");
        });
        await this.armAlarm();
    }

    // ---------- (W1) selector reports and penalties of a matchmaker room ----------
    // abort {n, slot, reason: "select_timeout"|"select_back"}: a copy says that `slot` let the 45 s run out or went back.
    // Accepted when it comes from the culprit itself, or from copies of BOTH teams (the culprit's partner + an
    // opponent). Then the room dissolves; in ranked, before fight 1, the backend gets the -40 (penalty).
    async onAbort(ws, slot, m) {
        await this.load();
        if (!this.s?.mm) return this.send(ws, { t: "error", code: "not_mm" });
        if (!isInt(m.slot, 0, 3) || !ABORT_REASONS.includes(m.reason) || !(m.n === undefined || isInt(m.n, 1, 100))) return this.send(ws, { t: "error", code: "bad_abort" });
        await this.withLock(async () => {
            await this.load();
            const s = this.s;
            if (!s || s.phase !== "started") return this.send(ws, { t: "error", code: "not_started" });
            if (s.fight && !s.fight.done) return this.send(ws, { t: "error", code: "in_fight" });
            if (s.players[m.slot]?.left) return;
            // (R5, part randsel) the server's own count: the select's 45 s cannot have run out yet
            const timeout1 = m.reason === "select_timeout" && s.mm.fightsDone === 0;
            if (timeout1 && Number.isFinite(s.mm.selectFrom) && this.now() - s.mm.selectFrom < LIMITS.SELECT_TIMEOUT_MIN_MS) return this.send(ws, { t: "error", code: "abort_too_early" });
            if (timeout1 && (s.mm.culprits ?? []).includes(m.slot)) return; // (already accepted: once)
            const key = `${m.slot}:${m.reason}`;
            const voters = s.mm.votes[key] ?? [];
            if (!voters.includes(slot)) voters.push(slot);
            s.mm.votes[key] = voters;
            const others = voters.filter((k) => k !== m.slot);
            const accepted = voters.includes(m.slot) || new Set(others.map((k) => s.mm.teams[k])).size === 2;
            if (!accepted) {
                await this.save();
                return this.send(ws, { t: "abortSeen", slot: m.slot, reason: m.reason, votes: others.length });
            }
            if (timeout1) {
                // (R5, part randsel) the time ran out before fight 1: the culprit is penalized NOW (ranked: -40, once:
                // the idempotency key), but the room is NOT closed here: there may be more than one culprit (each
                // reported by every copy), and the game makes every copy leave a few seconds later; that first leave
                // closes the room (markLeft) with all the culprits out of the queue and nobody else blamed
                s.mm.culprits = [...(s.mm.culprits ?? []), m.slot];
                s.mm.culpritPen = { ...(s.mm.culpritPen ?? {}), [m.slot]: await this.mmPenalty(m.slot, PENALTY_KIND[m.reason]) };
                await this.save();
                return this.send(ws, { t: "abortSeen", slot: m.slot, reason: m.reason, votes: others.length, accepted: true });
            }
            const pen = s.mm.fightsDone === 0 ? await this.mmPenalty(m.slot, PENALTY_KIND[m.reason]) : false;
            if (s.players[m.slot]) { s.players[m.slot].left = true; s.players[m.slot].connected = false; }
            await this.closeSession("select_abort", { slot: m.slot, why: m.reason, penalty: pen }, { dropSlots: [m.slot] });
        });
        await this.armAlarm();
    }

    async mmPenalty(slot, kind) {
        const s = this.s, acc = s.mm.slots[slot]?.accountId;
        if (!acc || s.mm.mode !== "ranked" || !this.reporting()) return false;
        await this.enqueue(`pen:${s.mm.ref}:${kind}:${acc}`, "/tagteam/ingest/penalty", { accountId: acc, kind, matchRef: s.mm.ref, idemKey: `${s.mm.ref}:${kind}:${acc}` });
        return true;
    }

    // What the Hub needs to know when a matchmaker room closes: whether a fight counted (histories), whether the 4 go
    // back to the queue (closed before fight 1 without blame for them) and who does not (the culprit, a no-show).
    mmOutcome(reason, info) {
        const s = this.s, m = s.mm;
        const drop = new Set(info.dropSlots ?? []);
        if (reason === "no_show") for (let k = 0; k < 4; k++) { const p = s.players[k]; if (!p || !p.connected || !p.ready || p.left) drop.add(k); }
        const hubAcc = (k) => m.slots[k]?.hubAcc ?? m.slots[k]?.accountId ?? null;
        return {
            ref: m.ref, reason, counted: m.anyCounted, fightsDone: m.fightsDone, requeue: m.fightsDone === 0 && MM_REQUEUE.has(reason),
            drop: [...drop].map(hubAcc).filter(Boolean), incompat: info.incompatSlots ? info.incompatSlots.map(hubAcc) : null,
        };
    }
    async tellHub(outcome) {
        if (!this.env.HUB) return;
        try {
            const stub = this.env.HUB.get(this.env.HUB.idFromName(HUB_NAME));
            await stub.fetch(new Request("https://hub/outcome", { method: "POST", headers: { "content-type": "application/json" }, body: JSON.stringify(outcome) }));
        } catch { /* the players can search again by themselves */ }
    }

    // (part Q) one internal request per finished fight, only in matchmaker rooms; a failure changes nothing for the game
    async tellHubProgress(ref, fightsDone) {
        if (!this.env.HUB) return;
        try {
            const stub = this.env.HUB.get(this.env.HUB.idFromName(HUB_NAME));
            await stub.fetch(new Request("https://hub/progress", { method: "POST", headers: { "content-type": "application/json" }, body: JSON.stringify({ ref, fightsDone }) }));
        } catch { /* only the panel's counter */ }
    }

    async closeSession(reason, extra = {}, info = {}) {
        const s = this.s;
        if (!s || s.phase === "closed") return;
        const outcome = s.mm && !s.mm.told ? this.mmOutcome(reason, info) : null;
        if (s.fight && !s.fight.done && Object.keys(s.fight.results).length) await this.finishFight();
        else if (s.fight && !s.fight.done && this.reporting()) await this.enqueue(`live:${this.matchId(s.fight.n)}:ended`, "/tagteam/ingest/live", { matchId: this.matchId(s.fight.n), state: "ended" });
        await this.feedEnd(); // (part espect12) the session's feed is deleted
        await this.chatForget(); // (part chat13) and the lines kept for reports
        s.phase = "closed";
        s.closedReason = reason;
        for (const w of this.sockets()) {
            this.send(w, { t: "closed", reason, ...extra });
            this.setAtt(w, { ...this.att(w), slot: -2 });
            try { w.close(1000, reason); } catch { /* */ }
        }
        // keep only what still has to reach the backend; the code is free once the outbox is empty
        s.players = s.players.map((p) => (p ? { slot: p.slot, accountId: p.accountId, nick: p.nick, left: true, connected: false } : null));
        s.key = null;
        if (outcome) s.mm.told = true;
        await this.save();
        if (outcome) await this.tellHub(outcome);
    }

    async onTurn(ws, slot) {
        await this.load();
        const p = this.s.players[slot];
        if (!p) return;
        if (this.now() - (p.turnAt ?? 0) < LIMITS.TURN_RENEW_MIN_MS) return this.send(ws, { t: "turn", turn: p.turn ?? null, renewed: false });
        await this.withLock(async () => { await this.load(); if (this.s.players[slot]) { this.s.players[slot].turn = null; await this.save(); } });
        const t = await this.turnFor(slot, this.s.turnOnly);
        this.send(ws, { t: "turn", turn: t === "unavailable" ? null : t, renewed: Boolean(t && t !== "unavailable") });
    }

    // ---------- persistent outbox to the backend ----------
    async enqueue(id, path, body) {
        const key = `ob:${id}`;
        if (await this.storage.get(key)) return; // same id = same report (idempotent)
        // live "ended" of a fight whose "started" was never delivered: drop the "started", otherwise it could reach the
        // backend AFTER the "ended" (retry backoff, or key order) and leave a ghost in the admin's live list for 30 min
        const m = /^live:(.+):ended$/.exec(id);
        if (m) await this.storage.delete(`ob:live:${m[1]}:started`);
        const now = this.now();
        this.s.obSeq = (this.s.obSeq ?? 0) + 1;
        await this.storage.put(key, { id, path, body, tries: 0, next: now, firstAt: now, seq: this.s.obSeq });
        // during a flush the round's own end picks the new item up (lowering obNext now would spin the alarm)
        if (!this.flushing && (!this.s.obNext || this.s.obNext > now)) this.s.obNext = now;
        await this.save();
    }

    // Sends the due reports. The POSTs run OUTSIDE the session lock: a sleeping backend (Render free: the request
    // hangs until it wakes, up to the 20 s timeout per call) must not freeze the players' messages (ready, result,
    // leave, close...). The first report that has to be retried ends the round: the others wait for the same instant
    // instead of each one hanging on the same sleeping backend.
    async flushOutbox() {
        if (this.flushing) return;
        this.flushing = true;
        let postpone = 0;
        try {
            const now0 = this.now();
            const due = await this.withLock(async () => {
                await this.load();
                if (!this.s) return [];
                this.s.obNext = now0 + LIMITS.OUTBOX_LEASE_MS; // if this instance dies mid-round, the alarm comes back
                await this.save();
                // in the order they were queued (storage lists by key: "live:<id>:ended" would come before "...:started")
                const items = [...(await this.storage.list({ prefix: "ob:" })).entries()].sort(([, x], [, y]) => (x.seq ?? 0) - (y.seq ?? 0));
                return items.filter(([, it]) => it.next <= now0);
            });
            for (const [key, it] of due) {
                const res = await postIngestFull(this.env, it.path, it.body, this.fetchFn), r = res.verdict;
                const stop = await this.withLock(async () => {
                    const cur = await this.storage.get(key);
                    if (!cur) return false; // removed meanwhile (a "started" superseded by its "ended")
                    const now = this.now();
                    if (r === "done" || r === "drop" || now - cur.firstAt > LIMITS.OUTBOX_GIVE_UP_MS) {
                        await this.storage.delete(key);
                        if (r === "done" && it.path === "/tagteam/ingest/match" && res.json) { await this.load(); this.sendZeni(it.body, res.json); await this.sendStreak(it.body, res.json); this.sendTvUpload(it.body, res.json); }
                        if (r !== "done") { await this.load(); if (this.s) this.s.obDropped = (this.s.obDropped ?? 0) + 1; }
                        return false;
                    }
                    cur.tries++;
                    cur.next = now + Math.min(LIMITS.OUTBOX_BACKOFF_MAX_MS, 5000 * 2 ** (cur.tries - 1));
                    await this.storage.put(key, cur);
                    postpone = cur.next;
                    return true;
                });
                if (stop) break;
            }
        } finally {
            await this.withLock(async () => {
                await this.load();
                if (this.s) {
                    const rest = [...(await this.storage.list({ prefix: "ob:" })).values()];
                    this.s.obNext = rest.length ? Math.min(...rest.map((x) => Math.max(x.next, postpone))) : null;
                    await this.save();
                }
            });
            this.flushing = false;
        }
    }

    // ---------- alarm: every deadline of the session ----------
    nextDeadline() {
        const s = this.s;
        if (!s) return null;
        const d = [];
        if (s.obNext) d.push(s.obNext);
        if (s.phase !== "closed") {
            d.push(s.sessionExpiresAt);
            if (s.phase === "lobby") d.push(s.lobbyExpiresAt);
            for (const p of s.players) if (p && p.goneAt && !p.left) d.push(p.goneAt + LIMITS.GRACE_MS);
            for (const p of s.players) if (p && p.awayUntil && s.phase === "lobby") d.push(p.awayUntil); // (part randsel)
            if (s.allGoneAt) d.push(s.allGoneAt + LIMITS.ALL_GONE_MS);
            if (s.fight && !s.fight.done && s.fight.firstResultAt) d.push(this.resultDeadline()); // (antitrampas14, A3)
            for (const w of this.sockets()) { const a = this.att(w); if (!(a.slot >= 0) && a.slot !== -2 && !a.helloBusy) d.push((a.at ?? 0) + LIMITS.AUTH_TIMEOUT_MS); }
            if (!s.players[this.lead()] && !s.mm) d.push(s.createdAt + LIMITS.AUTH_TIMEOUT_MS + LIMITS.BACKEND_WAIT_MS);
            if (s.mm && s.phase === "started" && s.mm.fightsDone === 0 && !s.fight && s.mm.selectBy) d.push(s.mm.selectBy);
        }
        return d.length ? Math.min(...d) : null;
    }

    async armAlarm() {
        await this.load();
        const t = this.nextDeadline();
        if (t === null) {
            if (this.s && this.s.phase === "closed") { await this.storage.deleteAll(); this.s = null; }
            try { await this.storage.deleteAlarm(); } catch { /* */ }
            return;
        }
        const cur = await this.storage.getAlarm();
        if (cur === null || cur === undefined || cur > t || cur < this.now()) await this.storage.setAlarm(Math.max(t, this.now()));
    }

    async alarm() {
        await this.withLock(async () => {
            await this.load();
            const s = this.s;
            if (!s) return;
            const now = this.now();
            if (s.phase !== "closed") {
                for (const w of this.sockets()) {
                    const a = this.att(w);
                    if (!(a.slot >= 0) && a.slot !== -2 && !a.helloBusy && now - (a.at ?? 0) >= LIMITS.AUTH_TIMEOUT_MS) this.fail(w, "hello_timeout");
                }
                if (now >= s.sessionExpiresAt) await this.closeSession("session_expired");
                else if (s.phase === "lobby" && now >= s.lobbyExpiresAt) await this.closeSession(s.mm ? "no_show" : "lobby_expired");
                else if (!s.mm && !s.players[this.lead()] && /* (part espect12: the leader may sit elsewhere) */  now >= s.createdAt + LIMITS.AUTH_TIMEOUT_MS + LIMITS.BACKEND_WAIT_MS) await this.closeSession("host_missing");
                else if (s.mm && s.phase === "started" && s.mm.fightsDone === 0 && !s.fight && s.mm.selectBy && now >= s.mm.selectBy) await this.closeSession("select_stall");
                else if (s.allGoneAt && now >= s.allGoneAt + LIMITS.ALL_GONE_MS) await this.closeSession("abandoned");
                else if (!s.mm && s.phase === "lobby" && s.players.some((p) => p && p.awayUntil && now >= p.awayUntil)) {
                    // (part randsel) who did not come back to the room after the fight is out (the host: the room closes)
                    if (s.players[this.lead()]?.awayUntil && now >= s.players[this.lead()].awayUntil) await this.closeSession("host_left");
                    else {
                        for (const p of s.players) if (p && p.awayUntil && now >= p.awayUntil) this.freeSlot(p.slot);
                        this.broadcast({ t: "roster", players: this.roster() });
                    }
                } else {
                    for (const p of s.players) if (p && p.goneAt && !p.left && now >= p.goneAt + LIMITS.GRACE_MS) {
                        if (s.phase === "lobby" && !s.mm) await this.closeSession("host_left");
                        else await this.markLeft(p.slot, null, { by: "drop" });
                    }
                    if (s.phase !== "closed") this.noteBothTeams(); // (antitrampas14, A3: a player gone just now)
                    if (s.phase !== "closed" && s.fight && !s.fight.done && s.fight.firstResultAt && now >= this.resultDeadline()) {
                        await this.finishFight(!s.integ?.waitBoth || s.fight.bothAt ? "wait" : "hard");
                    }
                }
            }
            await this.save();
        });
        if (this.s?.obNext && this.s.obNext <= this.now()) await this.flushOutbox(); // outside the lock (see there)
        await this.flushEarlyCosmetics(); // (C1b: the 60 s wait may close a fight)
        await this.armAlarm();
    }
}

// ---------- pure helpers (exported for the tests) ----------

// Both ends' measurements of one link -> {route: "direct"|"turn"|"failed", rtt, loss}. Worst view of each path counts.
// (fixb13) a hello's "look" {c: 0..160, cos: 0..3, dmg: bool}: the player's saved favourite (character, costume, its
// battle-damaged version); anything else (or c -1 = no favourite) = null
// (mapafav14) + an optional "map" 0..34: the favourite map the player wants preselected in the map vote (the select's map
// cursor of his slot starts on it); with a map, c -1 is allowed (no favourite character: {c: -1, cos: 0, dmg: false, map}).
// A look without a valid map is exactly the fixb13 one (no "map" key: older games get what they got before).
export function parseLook(x) {
    if (!x || typeof x !== "object" || Array.isArray(x)) return null;
    const map = Number.isInteger(x.map) && x.map >= 0 && x.map <= 34 ? x.map : null;
    if (!Number.isInteger(x.c) || x.c < 0 || x.c > 160 || !Number.isInteger(x.cos) || x.cos < 0 || x.cos > 3 || typeof x.dmg !== "boolean") {
        return map === null ? null : { c: -1, cos: 0, dmg: false, map };
    }
    return map === null ? { c: x.c, cos: x.cos, dmg: x.dmg } : { c: x.c, cos: x.cos, dmg: x.dmg, map };
}

export function decideRoute(L, forceTurn) {
    const reps = Object.values(L.rep);
    const both = (k) => reps.length === 2 && reps.every((r) => r[k]?.ok);
    const worst = (k, f) => Math.max(...reps.map((r) => r[k][f] ?? 0));
    const turnOk = both("turn"), directOk = !forceTurn && both("direct");
    if (directOk && turnOk) {
        const d = worst("direct", "p50"), t = worst("turn", "p50"), dl = worst("direct", "loss"), tl = worst("turn", "loss");
        if (d > t + ROUTE_RTT_MARGIN_MS || dl > tl + ROUTE_LOSS_MARGIN_PCT) return { route: "turn", rtt: t, loss: tl };
        return { route: "direct", rtt: d, loss: dl };
    }
    if (directOk) return { route: "direct", rtt: worst("direct", "p50"), loss: worst("direct", "loss") };
    if (turnOk) return { route: "turn", rtt: worst("turn", "p50"), loss: worst("turn", "loss") };
    return { route: "failed" };
}

// any = (part lobbyfull) 2..4 players with distinct slots (a code lobby with CPU / empty places; the session checks which)
function validTeamList(list, any = false) {
    if (!Array.isArray(list) || (any ? list.length < 2 || list.length > 4 : list.length !== 4)) return false;
    const slots = new Set();
    for (const p of list) {
        if (!p || !isInt(p.slot, 0, 3) || !isInt(p.team, 0, 1) || !isInt(p.character, 0, 160)) return false;
        slots.add(p.slot);
    }
    return slots.size === list.length && (list.length !== 4 || list.filter((p) => p.team === 0).length === 2);
}

// (part lobbyfull) The host's free places in its cfg: "free" = 4 letters, one per slot of the meeting point (H a player, C a
// CPU, E empty), "teams" its 4 letters A / B. Valid only with slot 0 a player, at least 2 players, each team 1 or 2 fighters
// (C and H count, E not) and at least one place that is not a player; else null = the 4 players, as before.
// (part espect12) leadWatches: the leader sits in a spectator's place, so place 0 is a place like the others (H, C or E).
export function lobbyPlan(cfg, leadWatches = false) {
    const f = cfg?.free, t = cfg?.teams;
    // (part randsel) f[0] "W": the host watches (no fighter there, not a player)
    if (typeof f !== "string" || !(leadWatches ? /^[HCE]{4}$/ : /^[HW][HCE]{3}$/).test(f) || !/[CEW]/.test(f)) return null;
    if (typeof t !== "string" || !/^[AB]{4}$/.test(t)) return null;
    const humans = [0, 1, 2, 3].filter((k) => f[k] === "H");
    if (humans.length < 2) return null;
    for (const side of ["A", "B"]) {
        const n = [0, 1, 2, 3].filter((k) => t[k] === side && f[k] !== "E" && f[k] !== "W").length;
        if (n < 1 || n > 2) return null;
    }
    return { humans, free: f, teams: t };
}

// Same rules as the backend's checkSummary (bto-back src/tagteam/tt-validators.ts, TAGTEAM_API.md §2): a summary the
// backend would refuse makes it answer 400 to the WHOLE match, which the outbox then drops; so it is refused here,
// at "result" time, where the copy still hears about it.
const SUMMARY_KEY_RE = /^[A-Za-z0-9_]{1,32}$/;
export const SUMMARY_RULES = Object.freeze({ maxDepth: 4, maxKeys: 200, maxArray: 64, maxString: 200 });
export function validSummary(x) {
    if (x === undefined || x === null) return true;
    const plain = (v) => v !== null && typeof v === "object" && !Array.isArray(v) && (Object.getPrototypeOf(v) === Object.prototype || Object.getPrototypeOf(v) === null);
    if (!plain(x)) return false;
    let keys = 0;
    const walk = (v, depth) => {
        if (v === null || typeof v === "boolean") return true;
        if (typeof v === "number") return Number.isFinite(v);
        if (typeof v === "string") return v.length <= SUMMARY_RULES.maxString;
        if (depth >= SUMMARY_RULES.maxDepth) return false;
        if (Array.isArray(v)) return v.length <= SUMMARY_RULES.maxArray && v.every((e) => walk(e, depth + 1));
        if (plain(v)) {
            for (const [k, e] of Object.entries(v)) {
                if (!SUMMARY_KEY_RE.test(k) || ++keys > SUMMARY_RULES.maxKeys || !walk(e, depth + 1)) return false;
            }
            return true;
        }
        return false;
    };
    return walk(x, 0) && new TextEncoder().encode(JSON.stringify(x)).length <= LIMITS.SUMMARY_MAX_BYTES;
}

// Same rules as the backend's IngestSeriesDto + checkShape: bestOf 1 or 3, game 1..3 (1 when bestOf is 1).
export function validSeries(s) {
    if (!s || typeof s !== "object" || Array.isArray(s)) return false;
    if (![1, 3].includes(s.bestOf) || !isInt(s.game, 1, s.bestOf) || typeof s.final !== "boolean") return false;
    return s.winnerTeam === undefined || [0, 1, -1].includes(s.winnerTeam);
}

// (part tv15) the "tvUpload" message out of the match ingest's answer, checked; null = nothing to say.
export function tvUploadMessage(n, json) {
    const t = json?.tv;
    if (!Number.isInteger(n) || !t || typeof t !== "object" || t.want !== true) return null;
    if (typeof t.id !== "string" || !/^[0-9a-f]{24}$/.test(t.id)) return null;
    if (typeof t.uploadUrl !== "string" || t.uploadUrl.length > 2000 || !/^(https?:\/\/|\/tagteam\/)[\x21-\x7e]+$/.test(t.uploadUrl)) return null;
    if (!isInt(t.maxBytes, 1, 64 * 1024 * 1024)) return null;
    const exp = typeof t.expiresAt === "string" && t.expiresAt.length <= 40 && !Number.isNaN(Date.parse(t.expiresAt)) ? t.expiresAt : null;
    return { t: "tvUpload", n, id: t.id, url: t.uploadUrl, maxBytes: t.maxBytes, expiresAt: exp };
}

// (part tv15) {hash, frames} for /ingest/match, or null: TV on for the session, a plain "ok" (not a majority, nobody in a
// minority), 4 reports, all with the same tv.
export function tvInputsOf(tv, verdict, reps) {
    if (!tv || verdict?.status !== "ok" || verdict.majority || verdict.minority?.length || reps.length !== 4) return null;
    const t0 = reps[0].tv;
    if (!t0 || !reps.every((x) => x.tv && x.tv.h === t0.h && x.tv.e === t0.e)) return null;
    return { hash: t0.h, frames: t0.e };
}

// The game's "result" message (see PROTOCOL.md). Returns {r, hash, links} or {err}.
export function validResult(m) {
    if (!isInt(m.n, 1, 100000)) return { err: "n" };
    if (typeof m.hash !== "string" || !/^[0-9a-fA-F]{16,128}$/.test(m.hash)) return { err: "hash" };
    const r = m.r;
    if (!r || typeof r !== "object") return { err: "r" };
    if (![0, 1, -1].includes(r.winnerTeam)) return { err: "winnerTeam" };
    if (!isInt(r.durationSec, 0, 7200)) return { err: "durationSec" };
    if (!isInt(r.map, 0, 255)) return { err: "map" };
    if (!validTeamList(r.players, true)) return { err: "players" };
    for (const p of r.players) if (!(p.leftAtFrame === undefined || p.leftAtFrame === null || isInt(p.leftAtFrame, 0, 10_000_000))) return { err: "leftAtFrame" };
    if (r.desync !== undefined && typeof r.desync !== "boolean") return { err: "desync" };
    if (r.series !== undefined && !validSeries(r.series)) return { err: "series" };
    if (!validSummary(r.summary)) return { err: "summary" };
    const clean = {
        winnerTeam: r.winnerTeam, durationSec: r.durationSec, map: r.map, desync: r.desync === true,
        players: r.players.map((p) => ({ slot: p.slot, team: p.team, character: p.character, leftAtFrame: p.leftAtFrame ?? null })).sort((x, y) => x.slot - y.slot),
    };
    if (r.series) {
        clean.series = { bestOf: r.series.bestOf, game: r.series.game, final: r.series.final };
        if (r.series.winnerTeam !== undefined) clean.series.winnerTeam = r.series.winnerTeam;
    }
    if (r.summary) clean.summary = r.summary;
    const links = [];
    if (m.links !== undefined) {
        if (!Array.isArray(m.links) || m.links.length > 3) return { err: "links" };
        for (const l of m.links) {
            if (!l || !isInt(l.peer, 0, 3) || !["direct", "turn"].includes(l.route) || !isNum(l.p50, 0, 10000) || !isNum(l.loss, 0, 100) ||
                !isNum(l.secDirect ?? 0, 0, 1e6) || !isNum(l.secTurn ?? 0, 0, 1e6) || !isInt(l.switches ?? 0, 0, 1000) || !(l.p90 === undefined || isNum(l.p90, 0, 10000))) return { err: "links" };
            links.push({ peer: l.peer, route: l.route, p50: l.p50, p90: l.p90 ?? null, loss: l.loss, secDirect: l.secDirect ?? 0, secTurn: l.secTurn ?? 0, switches: l.switches ?? 0 });
        }
    }
    // (part tv15) the TV's inputs hash, OUTSIDE r (never in contentHash: it cannot change the result): sha256 of the 4 pads
    // of blanks 0..e-1. Optional; a malformed one is dropped (the result itself still counts).
    let tv = null;
    if (m.tv && typeof m.tv === "object" && !Array.isArray(m.tv) && typeof m.tv.h === "string" && /^[0-9a-f]{64}$/.test(m.tv.h) && isInt(m.tv.e, 1, 10_000_000)) tv = { h: m.tv.h, e: m.tv.e };
    return { r: clean, hash: m.hash.toLowerCase(), links, tv };
}

// (part antitrampas14, A1) what a copy's result has that the majority's has not: the fields of the result (canonical
// form) and the summary's hash
const DIFF_FIELDS = ["winnerTeam", "durationSec", "map", "players", "series", "summary", "desync"];
export function diffFields(base, x) {
    const out = DIFF_FIELDS.filter((k) => canonical(base.r[k] ?? null) !== canonical(x.r[k] ?? null));
    if (base.hash !== x.hash) out.push("hash");
    return out;
}

// Compare the copies' results. status: "ok" (>= 2 copies, all identical), "single" (only 1 copy reported: unchecked),
// "mismatch" (copies differ). The base result is the majority's (or the only one).
// (part antitrampas14, A2) opt.majority (the backend's integrity.majority, 2026-12-04: "se acepta el resultado de las 3 y
// se marca la otra"): copies that differ are grouped by (result, summary hash); a group with the STRICT majority of the
// reports (3 of 4, 2 of 3), at least 2 copies, none of them declaring a desync and, when opt.needBothTeams, copies of both
// teams (opt.teams: slot -> team), makes the fight "ok" with its result (majority: true, no problem flags) and `minority`
// lists the other copies with what differed. 2 against 2, 1-1-1-1 or a one-team majority stay a mismatch, as before.
// Without the switch nothing changes, except that `minority` still names the copies outside a valid majority (marks).
export function judge(reps, opt = {}) {
    if (!reps.length) return { status: "none", r: null, desync: false, hashMismatch: false, resultMismatch: false, majority: false, minority: [] };
    const key = (x) => `${x.contentHash}|${x.hash}`;
    const byKey = new Map();
    for (const x of reps) byKey.set(key(x), [...(byKey.get(key(x)) ?? []), x]);
    const groups = [...byKey.values()].sort((p, q) => q.length - p.length);
    const resultMismatch = new Set(reps.map((x) => x.contentHash)).size > 1;
    const hashMismatch = new Set(reps.map((x) => x.hash)).size > 1;
    const desync = reps.some((x) => x.r.desync);
    const status = resultMismatch || hashMismatch || desync ? "mismatch" : reps.length < 2 ? "single" : "ok";
    const top = groups[0];
    const base = { status, r: top[0].r, desync, hashMismatch, resultMismatch, majority: false, minority: [] };
    if (groups.length < 2) return base;
    const strict = top.length >= 2 && top.length * 2 > reps.length;
    const sides = new Set(top.map((x) => opt.teams?.[x.slot]));
    const teamsOk = !opt.needBothTeams || sides.size > 1;
    if (!strict || top[0].r.desync || !teamsOk) return base;
    const minority = reps.filter((x) => key(x) !== key(top[0])).map((x) => ({ slot: x.slot, fields: diffFields(top[0], x) }));
    if (!opt.majority) return { ...base, minority };
    return { status: "ok", r: top[0].r, desync: false, hashMismatch: false, resultMismatch: false, majority: true, minority };
}

// (W1) a matchmaker room: the copies' result counts only when the agreeing copies include BOTH teams. Two copies of the
// same team are not enough, except when the server saw the WHOLE other team leave and the result says the team that
// stayed won (the decided "both of a team leave = that team loses"). A result whose teams are not the server's is a
// mismatch. status: "ok" | "mismatch" | "single" | "single_team" | "none".
// (part antitrampas14) opt.majority as in judge, with copies of both teams in the majority always required here (ranked
// and quick): a team cannot certify its own win against the only copy of the other team that reported.
export function judgeMm(reps, teams, leftBySlot, opt = {}) {
    const v = judge(reps, { ...opt, teams, needBothTeams: true });
    if (!v.r) return v;
    if (v.r.players.some((p) => p.team !== teams[p.slot])) return { ...v, status: "mismatch", resultMismatch: true, majority: false, minority: [] };
    if (v.status !== "ok") return v;
    if (v.majority) return v; // its group has copies of both teams (judge)
    const sides = new Set(reps.map((x) => teams[x.slot]));
    if (sides.size === 2) return v;
    const only = [...sides][0], other = 1 - only;
    const otherGone = [0, 1, 2, 3].filter((k) => teams[k] === other).every((k) => leftBySlot[k]);
    if (otherGone && v.r.winnerTeam === only) return { ...v, singleTeamReport: true };
    return { ...v, status: "single_team" };
}

// Both ends' stats of each link -> one link-quality report: dominant route (by time), worst p50, worst loss.
export function linkQuality(reps) {
    const out = [];
    for (const [a, b] of PAIRS) {
        const views = [];
        for (const x of reps) for (const l of x.links ?? []) if ((x.slot === a && l.peer === b) || (x.slot === b && l.peer === a)) views.push(l);
        if (!views.length) continue;
        const sd = views.reduce((t, l) => t + l.secDirect, 0), st = views.reduce((t, l) => t + l.secTurn, 0);
        const route = sd === 0 && st === 0 ? views[0].route : sd >= st ? "direct" : "turn";
        out.push({ a, b, route, rttMs: Math.round(Math.max(...views.map((l) => l.p50))), lossPct: Math.round(Math.max(...views.map((l) => l.loss)) * 100) / 100 });
    }
    return out;
}
