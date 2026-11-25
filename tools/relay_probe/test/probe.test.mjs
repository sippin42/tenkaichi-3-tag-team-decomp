// Probe helpers: statistics, packets, transport list, and an in-process UDP echo for the rate scheduler.
// The echo here is NOT TURN: it only checks the sender/receiver bookkeeping (loss, order, RTT) at the game's rates.
import test from "node:test";
import assert from "node:assert/strict";
import dgram from "node:dgram";
import { stats, makePacket, readPacket, transportList, echoRun, newRoomCode, parseArgs } from "../probe.mjs";

test("stats: percentiles and jitter", () => {
    const s = stats([10, 20, 30, 40, 50, 60, 70, 80, 90, 100]);
    assert.equal(s.min, 10);
    assert.equal(s.p50, 50);
    assert.equal(s.p90, 90);
    assert.equal(s.max, 100);
    assert.equal(s.jitter_p90_p50, 40);
    assert.equal(s.jitter_consecutive, 10);
    assert.equal(stats([]), null);
});

test("packet: 324 bytes, header round trip", () => {
    const b = makePacket(1, 12, 4242, 324);
    assert.equal(b.length, 324);
    const p = readPacket(b);
    assert.equal(p.kind, 1);
    assert.equal(p.run, 12);
    assert.equal(p.seq, 4242);
    assert.equal(readPacket(Buffer.alloc(324)), null);
});

test("transport list: documented URLs once each, plus udp:53 only for Cloudflare", () => {
    const urls = ["turn:turn.cloudflare.com:3478?transport=udp", "turn:turn.cloudflare.com:443?transport=udp", "turn:turn.cloudflare.com:3478?transport=tcp",
        "turn:turn.cloudflare.com:80?transport=tcp", "turns:turn.cloudflare.com:5349?transport=tcp", "turns:turn.cloudflare.com:443?transport=tcp"];
    const l = transportList(urls);
    assert.deepEqual(l.map((t) => `${t.kind}:${t.port}`), ["udp:3478", "udp:443", "tcp:3478", "tcp:80", "tls:5349", "tls:443", "udp:53"]);
    assert.equal(l.at(-1).documented, false);
    assert.equal(transportList(urls, false).length, 6);
    assert.equal(transportList(["turn:10.0.0.2:3478?transport=udp"]).length, 1);
});

test("room code: 5 characters from the unambiguous set; args", () => {
    for (let i = 0; i < 50; i++) assert.match(newRoomCode(), /^[A-HJ-NP-Z2-9]{5}$/);
    const o = parseArgs(["--worker", "http://x", "--key", "k", "--role", "b", "--room", "ab3de"]);
    assert.equal(o.mode, "pair");
    assert.equal(o.role, "B");
    assert.equal(o.room, "AB3DE");
    assert.equal(parseArgs(["--worker", "http://x"]).mode, "loop");
});

async function udpEchoRun(rate, seconds, dropEvery = 0) {
    const echo = dgram.createSocket("udp4"), cli = dgram.createSocket("udp4");
    await new Promise((r) => echo.bind(0, "127.0.0.1", r));
    await new Promise((r) => cli.bind(0, "127.0.0.1", r));
    let n = 0;
    echo.on("message", (m, ri) => {
        n++;
        if (dropEvery && n % dropEvery === 0) return;
        m[4] = 2;
        echo.send(m, ri.port, ri.address);
    });
    const e = echoRun({ send: (b) => cli.send(b, echo.address().port, "127.0.0.1"), run: 10, rate, seconds, size: 324 });
    cli.on("message", (m) => { const p = readPacket(m); if (p && p.kind === 2) e.onReply(p); });
    const t0 = Date.now();
    await e.done;
    const took = (Date.now() - t0) / 1000 - 2;
    echo.close(); cli.close();
    return { r: e.result(), took };
}

test("echoRun at 205/s (3 per game blank) over local UDP: count, timing, zero loss", async () => {
    const { r, took } = await udpEchoRun(205, 3);
    assert.equal(r.sent, 615);
    assert.equal(r.received, 615);
    assert.equal(r.loss_pct, 0);
    assert.ok(took > 2.7 && took < 3.6, `took ${took}`);
    assert.ok(r.rtt_ms.p50 < 50);
});

test("echoRun counts loss (every 10th dropped -> 10%)", async () => {
    const { r } = await udpEchoRun(68, 2, 10);
    assert.equal(r.sent, 136);
    assert.equal(r.received, 136 - Math.floor(136 / 10));
});
