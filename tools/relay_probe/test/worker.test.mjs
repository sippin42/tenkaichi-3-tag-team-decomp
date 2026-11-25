// Worker logic with a mocked fetch to the TURN API and an in-memory Durable Object. No network, no account.
import test from "node:test";
import assert from "node:assert/strict";
import worker, { Room, mintTurn, clampTtl, turnApiBase, keyOk } from "../worker.js";

const FAKE_ID = "fake-key-id-0001";
const FAKE_TOKEN = "fake-api-token-SECRET-0002";
const FAKE_PROBE = "fake-probe-key-0003";

// The documented 201 answer (https://developers.cloudflare.com/realtime/turn/generate-credentials/).
const DOC_ANSWER = {
    iceServers: [
        { urls: ["stun:stun.cloudflare.com:3478"] },
        {
            urls: ["turn:turn.cloudflare.com:3478?transport=udp", "turn:turn.cloudflare.com:443?transport=udp", "turn:turn.cloudflare.com:3478?transport=tcp",
                "turn:turn.cloudflare.com:80?transport=tcp", "turns:turn.cloudflare.com:5349?transport=tcp", "turns:turn.cloudflare.com:443?transport=tcp"],
            username: "user-abc", credential: "cred-xyz",
        },
    ],
};

function mockFetch(answer = DOC_ANSWER, status = 201) {
    const calls = [];
    const f = async (url, init) => {
        calls.push({ url, init });
        return new Response(JSON.stringify(answer), { status, headers: { "content-type": "application/json" } });
    };
    f.calls = calls;
    return f;
}

// In-memory stand-in for the Durable Object namespace and storage.
function memNamespace() {
    const objs = new Map();
    return {
        idFromName: (n) => n,
        get(id) {
            if (!objs.has(id)) {
                const data = new Map();
                const storage = {
                    get: async (k) => data.get(k), put: async (k, v) => { data.set(k, structuredClone(v)); },
                    deleteAll: async () => data.clear(),
                };
                objs.set(id, new Room({ storage }, {}));
            }
            const room = objs.get(id);
            return { fetch: (u, init) => room.fetch(new Request(u, init)) };
        },
    };
}

const ENV = () => ({ TURN_KEY_ID: FAKE_ID, TURN_KEY_API_TOKEN: FAKE_TOKEN, PROBE_KEY: FAKE_PROBE, ROOM: memNamespace() });

function req(path, { method = "GET", key, body, cf } = {}) {
    const r = new Request(`https://probe.example${path}`, { method, headers: key ? { "x-probe-key": key, "content-type": "application/json" } : {}, body });
    if (cf) Object.defineProperty(r, "cf", { value: cf });
    return r;
}

test("mintTurn calls the documented endpoint, method, headers and body", async () => {
    const f = mockFetch();
    const [out, status] = await mintTurn(ENV(), 600, f);
    assert.equal(status, 200);
    assert.equal(f.calls.length, 1);
    assert.equal(f.calls[0].url, `https://rtc.live.cloudflare.com/v1/turn/keys/${FAKE_ID}/credentials/generate-ice-servers`);
    assert.equal(f.calls[0].init.method, "POST");
    assert.equal(f.calls[0].init.headers.authorization, `Bearer ${FAKE_TOKEN}`);
    assert.equal(f.calls[0].init.headers["content-type"], "application/json");
    assert.deepEqual(JSON.parse(f.calls[0].init.body), { ttl: 600 });
    assert.equal(out.username, "user-abc");
    assert.equal(out.credential, "cred-xyz");
    assert.equal(out.urls.length, 6);
    assert.ok(out.urls.every((u) => u.startsWith("turn")));
});

test("the secrets never appear in any answer (success and every error)", async () => {
    const env = ENV();
    const bodies = [];
    for (const [ans, st] of [[DOC_ANSWER, 201], [{ errors: [FAKE_TOKEN] }, 401], [{ x: 1 }, 500], [{ iceServers: [] }, 201]]) {
        const [out] = await mintTurn(env, 600, mockFetch(ans, st));
        bodies.push(JSON.stringify(out));
    }
    const [noKey] = await mintTurn({ TURN_KEY_ID: FAKE_ID }, 600, mockFetch());
    bodies.push(JSON.stringify(noKey));
    const [thrown] = await mintTurn(env, 600, async () => { throw new Error(FAKE_TOKEN); });
    bodies.push(JSON.stringify(thrown));
    for (const b of bodies) {
        assert.ok(!b.includes(FAKE_TOKEN), b);
        assert.ok(!b.includes(FAKE_ID), b);
        assert.ok(!b.includes(FAKE_PROBE), b);
    }
});

test("error mapping: 401 -> key not accepted, missing secret named (not its value)", async () => {
    const [o1, s1] = await mintTurn(ENV(), 600, mockFetch({}, 401));
    assert.equal(s1, 502);
    assert.match(o1.error, /not accepted/);
    assert.equal(o1.upstreamStatus, 401);
    const [o2, s2] = await mintTurn({ TURN_KEY_ID: FAKE_ID }, 600, mockFetch());
    assert.equal(s2, 503);
    assert.equal(o2.missing, "TURN_KEY_API_TOKEN");
});

test("TTL is clamped to 60..900 s (default 600)", () => {
    assert.equal(clampTtl(undefined), 600);
    assert.equal(clampTtl("abc"), 600);
    assert.equal(clampTtl(5), 60);
    assert.equal(clampTtl(86400), 900);
    assert.equal(clampTtl(300.7), 300);
});

test("TURN_API_BASE only accepts a local mock; anything else falls back to the official API", () => {
    assert.equal(turnApiBase({}), "https://rtc.live.cloudflare.com");
    assert.equal(turnApiBase({ TURN_API_BASE: "https://evil.example" }), "https://rtc.live.cloudflare.com");
    assert.equal(turnApiBase({ TURN_API_BASE: "http://127.0.0.1:9999" }), "http://127.0.0.1:9999");
    assert.equal(turnApiBase({ TURN_API_BASE: "http://127.0.0.1.evil.example" }), "https://rtc.live.cloudflare.com");
});

test("probe key: required, compared exactly", async () => {
    assert.equal(await keyOk({ PROBE_KEY: "abc" }, "abc"), true);
    assert.equal(await keyOk({ PROBE_KEY: "abc" }, "abd"), false);
    assert.equal(await keyOk({ PROBE_KEY: "abc" }, ""), false);
    assert.equal(await keyOk({}, "abc"), false);
});

test("routes: /info and /echo open; /turn and /room need the key", async () => {
    const env = ENV();
    const orig = globalThis.fetch;
    globalThis.fetch = mockFetch();
    try {
        const info = await worker.fetch(req("/info", { cf: { colo: "EZE", country: "AR", clientTcpRtt: 12, httpProtocol: "HTTP/2" } }), env);
        assert.equal(info.status, 200);
        const ij = await info.json();
        assert.equal(ij.colo, "EZE");
        assert.equal(ij.country, "AR");
        assert.equal((await worker.fetch(req("/echo"), env)).status, 200);
        assert.equal((await worker.fetch(req("/turn", { method: "POST" }), env)).status, 403);
        assert.equal((await worker.fetch(req("/turn", { method: "POST", key: "nope" }), env)).status, 403);
        const ok = await worker.fetch(req("/turn", { method: "POST", key: FAKE_PROBE, body: JSON.stringify({ ttl: 99999 }) }), env);
        assert.equal(ok.status, 200);
        const t = await ok.json();
        assert.equal(t.ttl, 900);
        assert.equal(t.username, "user-abc");
        assert.equal((await worker.fetch(req("/turn", { method: "POST", key: FAKE_PROBE }), { ...env, PROBE_KEY: undefined })).status, 503);
        assert.equal((await worker.fetch(req("/room/ABCDE"), env)).status, 403);
        assert.equal((await worker.fetch(req("/nothing"), env)).status, 404);
    } finally {
        globalThis.fetch = orig;
    }
});

test("room: A and B meet by a 5-character code, case-insensitive; DELETE wipes; bad codes refused", async () => {
    const env = ENV();
    const put = (code, role, rec) => worker.fetch(req(`/room/${code}/${role}`, { method: "PUT", key: FAKE_PROBE, body: JSON.stringify(rec) }), env);
    assert.equal((await put("AB3DE", "A", { v: "x", relay: "1.2.3.4:5" })).status, 200);
    assert.equal((await put("ab3de", "B", { v: "x", relay: "5.6.7.8:9" })).status, 200);
    const g = await (await worker.fetch(req("/room/AB3DE", { key: FAKE_PROBE }), env)).json();
    assert.equal(g.A.relay, "1.2.3.4:5");
    assert.equal(g.B.relay, "5.6.7.8:9");
    assert.ok(g.expiresInS > 1100);
    const other = await (await worker.fetch(req("/room/ZZZZZ", { key: FAKE_PROBE }), env)).json();
    assert.equal(other.A, null);
    assert.equal((await worker.fetch(req("/room/AB3DE", { method: "DELETE", key: FAKE_PROBE }), env)).status, 200);
    const g2 = await (await worker.fetch(req("/room/AB3DE", { key: FAKE_PROBE }), env)).json();
    assert.equal(g2.A, null);
    assert.equal((await worker.fetch(req("/room/ABCD", { key: FAKE_PROBE }), env)).status, 404);
    assert.equal((await worker.fetch(req("/room/ABCDEF", { key: FAKE_PROBE }), env)).status, 404);
    assert.equal((await put("AB3DE", "C", {})).status, 404);
    assert.equal((await put("AB3DE", "A", "x".repeat(5000))).status, 413);
});
