// Worker routing, the per-IP gate, lobby codes, version compare and the TURN call. No network.
import test from "node:test";
import assert from "node:assert/strict";
import worker, { Gate, GATE_LIMITS } from "../src/worker.js";
import { CODE_ALPHABET, cmpVersion, newLobbyCode, normCode, parseAddr } from "../src/util.js";
import { mintTurn } from "../src/turn.js";
import { getStatus, _resetStatusCache, verifySession, postIngest } from "../src/backend.js";
import { memStorage, fakeBackend, FAKE } from "./fakes.mjs";

const wsReq = (path, ip = "203.0.113.5") => new Request(`https://relay.example${path}`, { headers: { upgrade: "websocket", "cf-connecting-ip": ip } });

function gateNs(clock) {
    const objs = new Map();
    return {
        idFromName: (n) => n,
        get(id) {
            if (!objs.has(id)) objs.set(id, new Gate({ storage: memStorage() }, { __testNow: () => clock.t }));
            const g = objs.get(id);
            return { fetch: (u, init) => g.fetch(new Request(u, init)) };
        },
    };
}

test("lobby codes: 5 characters, no look-alikes, typed codes normalised", () => {
    for (const ch of "0O1IL") assert.ok(!CODE_ALPHABET.includes(ch));
    const seen = new Set();
    for (let i = 0; i < 2000; i++) {
        const c = newLobbyCode();
        assert.match(c, /^[ABCDEFGHJKMNPQRSTUVWXYZ23456789]{5}$/);
        seen.add(c);
    }
    assert.ok(seen.size > 1990, "random");
    assert.equal(normCode(" ab2-cd "), "AB2CD");
    assert.equal(normCode("AB0CD"), null);
    assert.equal(normCode("ABCD"), null);
});

test("version compare and address checks", () => {
    assert.equal(cmpVersion("0.1.10", "0.1.9"), 1);
    assert.equal(cmpVersion("0.1.0", "0.1"), 0);
    assert.equal(cmpVersion("0.0.9", "0.1.0"), -1);
    assert.equal(parseAddr("192.168.0.4:7000").priv, true);
    assert.equal(parseAddr("100.70.1.1:7000").priv, true, "CGNAT range is not public");
    assert.equal(parseAddr("203.0.113.9:7000").priv, false);
    assert.equal(parseAddr("127.0.0.1:7000"), null);
    assert.equal(parseAddr("1.2.3.4:70000"), null);
    assert.equal(parseAddr("[::1]:7000"), null);
});

test("routes: /new tries another code on 409; /<CODE> normalised; plain HTTP refused; bad code 400", async () => {
    const clock = { t: 0 };
    const calls = [];
    let busy = 2;
    const env = {
        GATE: gateNs(clock),
        MATCH: {
            idFromName: (n) => n,
            get: (id) => ({
                fetch: async (req) => {
                    calls.push({ id, path: new URL(req.url).pathname, code: req.headers.get("x-tt-code"), up: req.headers.get("upgrade"), ip: req.headers.get("cf-connecting-ip") });
                    if (new URL(req.url).pathname === "/create" && busy-- > 0) return new Response("{}", { status: 409 });
                    return { status: 101 };
                },
            }),
        },
    };
    assert.equal((await worker.fetch(wsReq("/v1/session/new"), env)).status, 101);
    assert.equal(calls.length, 3);
    assert.ok(calls.every((c) => c.path === "/create" && c.up === "websocket" && c.ip === "203.0.113.5" && c.code === c.id));
    assert.equal(new Set(calls.map((c) => c.code)).size, 3);
    calls.length = 0;
    assert.equal((await worker.fetch(wsReq("/v1/session/ab2cd"), env)).status, 101);
    assert.deepEqual([calls[0].path, calls[0].code], ["/join", "AB2CD"]);
    assert.equal((await worker.fetch(new Request("https://relay.example/v1/session/AB2CD"), env)).status, 426);
    assert.equal((await worker.fetch(wsReq("/v1/session/AB0CD"), env)).status, 400);
    assert.equal((await worker.fetch(wsReq("/v1/nothing"), env)).status, 404);
    assert.equal((await worker.fetch(new Request("https://relay.example/v1/time"), env)).status, 200);
});

test("per-IP gate: at most 30 lobbies per hour per IP (limites13, owner 2026-12-02; was 6), window slides", async () => {
    assert.equal(GATE_LIMITS.create.n, 30);
    assert.equal(GATE_LIMITS.create.windowMs, 3600_000);
    const clock = { t: 1_000_000 };
    const env = { GATE: gateNs(clock), MATCH: { idFromName: (n) => n, get: () => ({ fetch: async () => ({ status: 101 }) }) } };
    for (let i = 0; i < GATE_LIMITS.create.n; i++) assert.equal((await worker.fetch(wsReq("/v1/session/new"), env)).status, 101);
    const r = await worker.fetch(wsReq("/v1/session/new"), env);
    assert.equal(r.status, 429);
    assert.equal((await r.json()).error, "too_many_lobbies");
    assert.equal((await worker.fetch(wsReq("/v1/session/new", "198.51.100.1"), env)).status, 101, "another IP is not affected");
    clock.t += GATE_LIMITS.create.windowMs + 1;
    assert.equal((await worker.fetch(wsReq("/v1/session/new"), env)).status, 101);
});

test("TURN: documented call, UDP urls only, secrets not in the answer; errors mapped", async () => {
    const be = fakeBackend();
    const env = { TURN_KEY_ID: FAKE.TURN_ID, TURN_KEY_API_TOKEN: FAKE.TURN_TOKEN };
    const t = await mintTurn(env, 14400, be.fetch, 0);
    assert.deepEqual(t.urls, ["turn:turn.cloudflare.com:3478?transport=udp"]);
    assert.equal(t.expiresAt, 14400 * 1000);
    assert.ok(!JSON.stringify(t).includes(FAKE.TURN_TOKEN));
    assert.equal((await mintTurn({ ...env, TURN_KEY_API_TOKEN: "wrong" }, 600, be.fetch)).error, "turn_key_not_accepted");
    assert.equal((await mintTurn({}, 600, be.fetch)).error, "turn_not_configured");
    assert.equal((await mintTurn(env, 600, async () => { throw new Error(FAKE.TURN_TOKEN); })).error, "turn_api_unreachable");
});

test("backend client: verify-session shapes, status cache 30 s, stale copy while the backend wakes up", async () => {
    _resetStatusCache();
    const be = fakeBackend();
    const env = { TAGTEAM_BACKEND_URL: FAKE.BACKEND + "/", TAGTEAM_INGEST_KEY: FAKE.INGEST_KEY };
    const ok = await verifySession(env, "token-player-0-xxxxxxxx", be.fetch);
    assert.equal(ok.ok, true);
    assert.equal(ok.account.nick, "P0");
    assert.deepEqual(await verifySession(env, "nope-nope-nope-nope", be.fetch), { ok: false, retry: false, code: "bad_session", status: 401 });
    be.down = 1;
    assert.equal((await verifySession(env, "token-player-0-xxxxxxxx", be.fetch)).retry, true);
    // the backend's 401 for a wrong X-TagTeam-Key is the Worker's own misconfiguration, not the player's session
    assert.deepEqual(await verifySession({ ...env, TAGTEAM_INGEST_KEY: "bad" }, "token-player-0-xxxxxxxx", be.fetch), { ok: false, retry: false, code: "server_not_configured", status: 401 });
    assert.equal((await verifySession({ TAGTEAM_BACKEND_URL: "http://evil.example" }, "x".repeat(20), be.fetch)).code, "server_not_configured");
    await getStatus(env, be.fetch, 0);
    await getStatus(env, be.fetch, 10_000);
    assert.equal(be.statusCalls, 1);
    be.statusDown = 1;
    const s = await getStatus(env, be.fetch, 40_000);
    assert.equal(s.stale, true);
    assert.equal(be.statusCalls, 2);
});

// ---- part 273b: against the real backend (bto-back 568c0bf) ----

test("273b backend client: the ingest key is sent trimmed (a pasted secret with a newline or space still matches)", async () => {
    const be = fakeBackend();
    for (const k of [FAKE.INGEST_KEY + "\n", " " + FAKE.INGEST_KEY + " \r\n"]) {
        const env = { TAGTEAM_BACKEND_URL: FAKE.BACKEND, TAGTEAM_INGEST_KEY: k };
        assert.equal((await verifySession(env, "token-player-1-xxxxxxxx", be.fetch)).ok, true);
        assert.equal(await postIngest(env, "/tagteam/ingest/live", { matchId: "cf-abcdefgh-1", state: "ended" }, be.fetch), "done");
    }
    assert.equal(be.keyRejects ?? 0, 0);
    assert.equal((await verifySession({ TAGTEAM_BACKEND_URL: FAKE.BACKEND, TAGTEAM_INGEST_KEY: "  \n" }, "token-player-1-xxxxxxxx", be.fetch)).code, "server_not_configured");
});

test("273b backend client: 401 from the key guard keeps reports (retry); other 4xx are still dropped; 5xx/429 retried", async () => {
    const be = fakeBackend();
    const env = { TAGTEAM_BACKEND_URL: FAKE.BACKEND, TAGTEAM_INGEST_KEY: FAKE.INGEST_KEY };
    const body = { matchId: "cf-abcdefgh-1", state: "ended" };
    assert.equal(await postIngest({ ...env, TAGTEAM_INGEST_KEY: "rotated-on-render-only" }, "/tagteam/ingest/live", body, be.fetch), "retry");
    for (const [st, want] of [[400, "drop"], [409, "drop"], [422, "drop"], [429, "retry"], [503, "retry"], [500, "retry"]]) {
        be.ingestFail.push(st);
        assert.equal(await postIngest(env, "/tagteam/ingest/live", body, be.fetch), want, `status ${st}`);
    }
    // verify-session: the two 401 bodies of the real backend lead to different codes
    assert.equal((await verifySession(env, "revoked-or-banned-token-xx", be.fetch)).code, "bad_session");
    assert.equal((await verifySession({ ...env, TAGTEAM_INGEST_KEY: "other" }, "token-player-0-xxxxxxxx", be.fetch)).code, "server_not_configured");
});
