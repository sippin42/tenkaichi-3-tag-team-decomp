#!/usr/bin/env node
// Relay probe client (Tag Team part 263, R0). Node.js >= 18, standard library only. See README.md.
//
//   node probe.mjs --worker https://relay-probe.<sub>.workers.dev --key <PROBE_KEY>                 (one PC: "loop")
//   node probe.mjs --worker ... --key ... --role A [--room ABC12] [--direct]                          (PC 1)
//   node probe.mjs --worker ... --key ... --role B --room ABC12 [--direct]                            (PC 2)
//
// Measures: HTTP RTT to the Worker and its PoP; STUN binding + TURN allocation on every transport/port the
// credentials list; the TURN-to-TURN ("hairpin") echo A -> TURN -> B -> TURN -> A at the game's packet size and
// rates; optionally a direct UDP echo between the two PCs. Prints a report and writes the same as JSON.
// The JSON holds no IP address, no credential, no worker URL and no probe key.

import os from "node:os";
import dgram from "node:dgram";
import fs from "node:fs";
import { randomInt } from "node:crypto";
import { pathToFileURL } from "node:url";
import { TurnClient, parseTurnUrl, resolve4 } from "./turn.mjs";

export const VERSION = "r0-1";
const MAGIC = 0x52305042; // "R0PB"
const K_PROBE = 1, K_REPLY = 2, K_PUNCH = 3, K_PUNCH_ACK = 4;
const FRAME_MS = 1000 / (59.94 * 1.14); // the online game's blank: 68.33 per second (RELAY_RECON 1.1)

// ---------- small helpers ----------

export function parseArgs(argv) {
    const o = { mode: null, role: null, room: null, seconds: 60, rates: [68, 205], size: 324, out: null, direct: false,
        directPort: 0, httpSamples: 20, stun: "stun.cloudflare.com:3478", insecureTls: false, noExtraPorts: false,
        waitPeerS: 300, transports: null, quiet: false };
    for (let i = 0; i < argv.length; i++) {
        const a = argv[i], v = () => argv[++i];
        switch (a) {
            case "--worker": o.worker = v(); break;
            case "--key": o.key = v(); break;
            case "--mode": o.mode = v(); break;
            case "--role": o.role = String(v()).toUpperCase(); break;
            case "--room": o.room = String(v()).toUpperCase(); break;
            case "--seconds": o.seconds = Number(v()); break;
            case "--rates": o.rates = String(v()).split(",").map(Number).filter((x) => x > 0); break;
            case "--size": o.size = Number(v()); break;
            case "--out": o.out = v(); break;
            case "--direct": o.direct = true; break;
            case "--direct-port": o.directPort = Number(v()); break;
            case "--http-samples": o.httpSamples = Number(v()); break;
            case "--stun": o.stun = v(); break;
            case "--transports": o.transports = String(v()).split(","); break;
            case "--insecure-tls": o.insecureTls = true; break; // local tests with a self-signed TURN server only
            case "--no-extra-ports": o.noExtraPorts = true; break;
            case "--wait-peer": o.waitPeerS = Number(v()); break;
            case "--quiet": o.quiet = true; break;
            case "-h": case "--help": o.help = true; break;
            default: throw new Error(`unknown argument ${a}`);
        }
    }
    o.key = o.key ?? process.env.PROBE_KEY;
    if (!o.mode) o.mode = o.role ? "pair" : "loop";
    return o;
}

export function stats(samples) {
    if (!samples.length) return null;
    const s = [...samples].sort((a, b) => a - b);
    const q = (p) => s[Math.min(s.length - 1, Math.max(0, Math.ceil(p * s.length) - 1))];
    const mean = s.reduce((a, b) => a + b, 0) / s.length;
    let jit = 0; // RFC 3550-style: mean absolute difference between consecutive samples (in arrival order)
    for (let i = 1; i < samples.length; i++) jit += Math.abs(samples[i] - samples[i - 1]);
    jit = samples.length > 1 ? jit / (samples.length - 1) : 0;
    const r = (x) => Math.round(x * 100) / 100;
    return { n: s.length, min: r(s[0]), p50: r(q(0.5)), p90: r(q(0.9)), p99: r(q(0.99)), max: r(s[s.length - 1]), mean: r(mean),
        jitter_p90_p50: r(q(0.9) - q(0.5)), jitter_consecutive: r(jit) };
}

export function newRoomCode() {
    const abc = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"; // no 0/O/1/I
    let s = "";
    for (let i = 0; i < 5; i++) s += abc[randomInt(abc.length)];
    return s;
}

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const nowNs = () => process.hrtime.bigint();

export function makePacket(kind, run, seq, size) {
    const b = Buffer.alloc(Math.max(24, size));
    b.writeUInt32BE(MAGIC, 0);
    b[4] = kind;
    b[5] = run;
    b.writeUInt32BE(seq >>> 0, 8);
    b.writeBigUInt64BE(nowNs(), 12);
    return b;
}

export function readPacket(b) {
    if (!b || b.length < 24 || b.readUInt32BE(0) !== MAGIC) return null;
    return { kind: b[4], run: b[5], seq: b.readUInt32BE(8), t: b.readBigUInt64BE(12) };
}

// ---------- Worker calls ----------

class Api {
    constructor(base, key) {
        this.base = String(base).replace(/\/+$/, "");
        this.key = key;
    }
    async get(path, auth = false) {
        const r = await fetch(this.base + path, { headers: auth ? { "x-probe-key": this.key } : {}, cache: "no-store" });
        const j = await r.json().catch(() => ({}));
        return { status: r.status, body: j };
    }
    async send(method, path, body) {
        const r = await fetch(this.base + path, { method, headers: { "x-probe-key": this.key, "content-type": "application/json" },
            body: body === undefined ? undefined : JSON.stringify(body) });
        const j = await r.json().catch(() => ({}));
        return { status: r.status, body: j };
    }
}

async function measureWorker(api, n, log) {
    const out = { ok: false };
    try {
        const info = await api.get("/info");
        if (info.status !== 200) { out.error = `HTTP ${info.status}`; return out; }
        Object.assign(out, { colo: info.body.colo, country: info.body.country, cf_clientTcpRtt_ms: info.body.clientTcpRtt, httpProtocol: info.body.httpProtocol });
        await api.get("/echo"); // warm-up (connection already open after this)
        const rtt = [], colos = new Set();
        for (let i = 0; i < n; i++) {
            const t0 = nowNs();
            const r = await api.get("/echo");
            rtt.push(Number(nowNs() - t0) / 1e6);
            if (r.body?.colo) colos.add(r.body.colo);
            await sleep(50);
        }
        out.http_rtt_ms = stats(rtt);
        out.colos_seen = [...colos];
        out.ok = true;
    } catch (e) {
        out.error = String(e?.cause?.code ?? e?.message ?? e);
    }
    log(`Worker: ${out.ok ? `PoP ${out.colo}, pais ${out.country}, RTT HTTP p50 ${out.http_rtt_ms.p50} ms p90 ${out.http_rtt_ms.p90} ms` : `ERROR ${out.error}`}`);
    return out;
}

async function getCreds(api) {
    let r;
    try { r = await api.send("POST", "/turn", { ttl: 900 }); } catch (e) { return { error: `Worker unreachable (${e?.cause?.code ?? e?.message ?? e})` }; }
    if (r.status !== 200) return { error: r.body?.error ?? `HTTP ${r.status}`, upstreamStatus: r.body?.upstreamStatus ?? null, status: r.status };
    return r.body;
}

// ---------- TURN transports ----------

export function transportList(urls, extraPorts = true) {
    const list = [];
    const seen = new Set();
    for (const u of urls) {
        const t = parseTurnUrl(u);
        if (!t) continue;
        const k = `${t.kind}:${t.port}`;
        if (seen.has(k)) continue;
        seen.add(k);
        list.push({ ...t, documented: true });
    }
    const udp = list.find((t) => t.kind === "udp");
    // Port 53/udp: mentioned by the docs' note on the credential list and used by the game's net_relay.c.
    if (extraPorts && udp && udp.host === "turn.cloudflare.com" && !seen.has("udp:53")) list.push({ kind: "udp", host: udp.host, port: 53, documented: false });
    return list;
}

async function testTransport(t, creds, o) {
    const r = { transport: t.kind, port: t.port, documented: t.documented, binding_ok: false, allocate_ok: false };
    const c = new TurnClient({ kind: t.kind, host: t.host, port: t.port, username: creds.username, credential: creds.credential, insecureTls: o.insecureTls });
    try {
        const t0 = nowNs();
        await c.open(4000);
        r.connect_ms = Math.round(Number(nowNs() - t0) / 1e4) / 100;
        const b = [];
        for (let i = 0; i < 5; i++) {
            const x = await c.binding(1500);
            if (!x.error) b.push(x.ms);
        }
        r.binding_ok = b.length > 0;
        r.binding_rtt_ms = stats(b);
        const a = await c.allocate(4000);
        if (a.error) {
            r.allocate_error = a.error;
        } else {
            r.allocate_ok = true;
            r.allocate_ms = Math.round(a.ms * 100) / 100;
            r.allocate_rounds = a.rounds;
            r.lifetime_s = a.lifetime;
            r.relayed_is_ipv4 = !!a.relayed;
        }
        if (c.integrityBad) r.integrity_failures = c.integrityBad;
        await c.release();
    } catch (e) {
        r.error = String(e?.code ?? e?.message ?? e);
    } finally {
        c.close();
    }
    return r;
}

function pickTransport(results, list) {
    const pref = ["udp:3478", "udp:443", "udp:53", "tcp:3478", "tcp:80", "tls:5349", "tls:443"];
    for (const p of pref) {
        const ok = results.find((r) => `${r.transport}:${r.port}` === p && r.allocate_ok);
        if (ok) return list.find((t) => `${t.kind}:${t.port}` === p);
    }
    return null;
}

// An allocation kept alive (refresh, permissions, channel) for the duration of a test.
class Leg {
    constructor(t, creds, o) {
        this.c = new TurnClient({ kind: t.kind, host: t.host, port: t.port, username: creds.username, credential: creds.credential, insecureTls: o.insecureTls });
        this.peers = [];
    }
    async open() {
        await this.c.open(4000);
        const a = await this.c.allocate(4000);
        if (a.error) throw new Error(`allocate: ${a.error}`);
        this.relayed = `${a.relayed.ip}:${a.relayed.port}`;
        this.timer = setInterval(() => this.keep(), 50000);
        return a;
    }
    async connectPeer(peer, ch) {
        const [ip, port] = peer.split(":");
        const p = await this.c.permit(ip);
        if (p.error) return { error: `permission: ${p.error}` };
        const b = await this.c.bind(ch, ip, Number(port));
        this.peers.push({ peer, ch, ip, port: Number(port) });
        return b.error ? { permission: true, channel: false, error: `channel: ${b.error}` } : { permission: true, channel: true };
    }
    async keep() { // permissions last 5 min, channels 10 min, allocation 10 min: renewed well before
        this.tick = (this.tick ?? 0) + 1;
        for (const p of this.peers) {
            await this.c.permit(p.ip).catch(() => {});
            if (this.tick % 4 === 0) await this.c.bind(p.ch, p.ip, p.port).catch(() => {});
        }
        if (this.tick % 2 === 0) await this.c.refresh(600).catch(() => {});
    }
    async close() {
        clearInterval(this.timer);
        await this.c.release().catch(() => {});
        this.c.close();
    }
}

// ---------- echo runs ----------

// Sends probes at `rate` per second for `seconds` through `send(buf)`; replies arrive via the returned onReply.
// The 205/s run sends 3 packets per game blank (one per other player), like the game.
export function echoRun({ send, run, rate, seconds, size }) {
    const per = rate > 100 ? 3 : 1;
    const interval = FRAME_MS * (per === 3 ? 1 : 68.33 / rate);
    const total = Math.round(rate * seconds);
    const sent = new Map(); // seq -> send time (ns)
    const rtt = [];
    let maxSeq = -1, reordered = 0, dups = 0, late = 0, seq = 0;
    const got = new Set();
    const onReply = (p) => {
        if (p.run !== run) { late++; return; }
        if (got.has(p.seq)) { dups++; return; }
        got.add(p.seq);
        if (p.seq < maxSeq) reordered++;
        else maxSeq = p.seq;
        rtt.push(Number(nowNs() - p.t) / 1e6);
    };
    const done = new Promise((resolve) => {
        const t0 = Number(nowNs()) / 1e6;
        let frames = 0;
        const step = () => {
            const now = Number(nowNs()) / 1e6;
            const due = Math.floor((now - t0) / interval) + 1;
            while (frames < due && seq < total) {
                for (let k = 0; k < per && seq < total; k++) {
                    const b = makePacket(K_PROBE, run, seq, size);
                    sent.set(seq, b.readBigUInt64BE(12));
                    send(b);
                    seq++;
                }
                frames++;
            }
            if (seq < total) setTimeout(step, 1);
            else setTimeout(() => resolve(), 2000); // 2 s grace for the last replies
        };
        step();
    });
    const result = () => {
        const s = stats(rtt);
        return { rate_pps: rate, seconds, payload_bytes: Math.max(24, size), sent: seq, received: got.size,
            loss_pct: seq ? Math.round((1 - got.size / seq) * 10000) / 100 : null, duplicates: dups, reordered, late_from_other_run: late, rtt_ms: s };
    };
    return { onReply, done, result };
}

// ---------- room (pairing) ----------

async function roomPut(api, room, role, rec) {
    const r = await api.send("PUT", `/room/${room}/${role}`, rec);
    if (r.status !== 200) throw new Error(`room: ${r.body?.error ?? r.status}`);
}
async function roomGet(api, room) {
    const r = await api.get(`/room/${room}`, true);
    if (r.status !== 200) throw new Error(`room: ${r.body?.error ?? r.status}`);
    return r.body;
}
async function waitFor(api, room, pred, timeoutS, what, log) {
    const t0 = Date.now();
    let told = 0;
    for (;;) {
        const r = await roomGet(api, room);
        const v = pred(r);
        if (v) return v;
        if (Date.now() - t0 > timeoutS * 1000) throw new Error(`timeout waiting for ${what}`);
        if (Date.now() - told > 15000) { log(`  esperando ${what}...`); told = Date.now(); }
        await sleep(1000);
    }
}

// ---------- direct path (optional) ----------

function lanIps() {
    const out = [];
    for (const list of Object.values(os.networkInterfaces())) {
        for (const a of list ?? []) {
            if (a.family === "IPv4" && !a.internal && !a.address.startsWith("169.254.")) out.push(a.address);
        }
    }
    return out;
}

async function stunMapped(sock, stunHost, stunPort) {
    const { encode, newTxn, decode, attr, parseXorAddr, A, T } = await import("./turn.mjs");
    const ip = await resolve4(stunHost);
    for (let i = 0; i < 3; i++) {
        const txn = newTxn();
        const r = await new Promise((res) => {
            const on = (m) => { const d = decode(m); if (d && d.type === T.BINDING_OK && Buffer.from(d.txn).equals(txn)) { sock.off("message", on); res(parseXorAddr(attr(d, A.XOR_MAPPED_ADDRESS))); } };
            sock.on("message", on);
            sock.send(encode(T.BINDING, txn), stunPort, ip);
            setTimeout(() => { sock.off("message", on); res(null); }, 1000);
        });
        if (r) return r;
    }
    return null;
}

async function openDirect(o, log) {
    const sock = dgram.createSocket("udp4");
    await new Promise((res, rej) => { sock.once("error", rej); sock.bind(o.directPort || 0, () => res()); });
    const port = sock.address().port;
    const cands = lanIps().map((ip) => ({ ip, port, kind: "lan" }));
    const [sh, sp] = o.stun.split(":");
    const mapped = await stunMapped(sock, sh, Number(sp || 3478)).catch(() => null);
    if (mapped) cands.push({ ip: mapped.ip, port: mapped.port, kind: "public" });
    log(`  directo: ${cands.length} candidatos (${cands.map((c) => c.kind).join(", ")})`);
    return { sock, cands, behindNatPortSame: mapped ? mapped.port === port : null };
}

// Both sides send "punch" packets to every candidate of the other for up to `ms`; resolves the first address that
// answers (or sends to us), with its kind.
async function punch(sock, peerCands, ms) {
    return new Promise((resolve) => {
        let found = null;
        const on = (m, rinfo) => {
            const p = readPacket(m);
            if (!p) return;
            if (p.kind === K_PUNCH) sock.send(makePacket(K_PUNCH_ACK, 0, p.seq, 32), rinfo.port, rinfo.address);
            if ((p.kind === K_PUNCH_ACK || p.kind === K_PUNCH) && !found) {
                const c = peerCands.find((c) => c.ip === rinfo.address && c.port === rinfo.port);
                found = { ip: rinfo.address, port: rinfo.port, kind: c?.kind ?? "other" };
            }
        };
        sock.on("message", on);
        let n = 0;
        const t = setInterval(() => {
            for (const c of peerCands) sock.send(makePacket(K_PUNCH, 0, n, 32), c.port, c.ip);
            n++;
        }, 100);
        const t0 = Date.now();
        const check = setInterval(() => {
            // keep punching 1 s after finding, so the other side also sees us
            if ((found && Date.now() - t0 > 1000 && n > 10) || Date.now() - t0 > ms) {
                clearInterval(t); clearInterval(check); sock.off("message", on);
                resolve(found);
            }
        }, 100);
    });
}

// ---------- main flows ----------

function humanRun(prefix, r) {
    if (!r?.rtt_ms) return `${prefix}: sin respuestas (${r?.sent ?? 0} enviados)`;
    const s = r.rtt_ms;
    return `${prefix}: ${r.rate_pps}/s x ${r.seconds}s, ${r.payload_bytes} B | RTT p50 ${s.p50} p90 ${s.p90} p99 ${s.p99} max ${s.max} ms | jitter (p90-p50) ${s.jitter_p90_p50} ms | perdida ${r.loss_pct}%`;
}

async function hairpinRuns(o, send, setReply, log, label) {
    const runs = [];
    let run = 10;
    for (const rate of o.rates) {
        const e = echoRun({ send, run: run++, rate, seconds: o.seconds, size: o.size });
        setReply(e.onReply);
        log(`  ${label}: ${rate} paquetes/s durante ${o.seconds} s...`);
        await e.done;
        const r = e.result();
        runs.push(r);
        log(`  ${humanRun(label, r)}`);
    }
    setReply(null);
    return runs;
}

// Checks that a probe comes back within `ms` (a few tries). Returns RTT or null.
async function quickCheck(send, setReply, ms = 4000) {
    return new Promise((resolve) => {
        let done = false;
        setReply((p) => { if (p.run === 1 && !done) { done = true; setReply(null); resolve(Number(nowNs() - p.t) / 1e6); } });
        let i = 0;
        const t = setInterval(() => { if (done) return clearInterval(t); send(makePacket(K_PROBE, 1, i++, 324)); }, 200);
        setTimeout(() => { clearInterval(t); if (!done) { done = true; setReply(null); resolve(null); } }, ms);
    });
}

function wireEcho(leg) { // the echo side: every probe goes back to whoever sent it
    leg.c.on("data", (data, peer) => {
        const p = readPacket(data);
        if (p && p.kind === K_PROBE && peer) {
            const b = Buffer.from(data);
            b[4] = K_REPLY;
            leg.c.sendTo(peer, b);
        }
    });
}

function wireSender(leg) {
    let cb = null;
    leg.c.on("data", (data) => { const p = readPacket(data); if (p && p.kind === K_REPLY && cb) cb(p); });
    return (f) => { cb = f; };
}

async function loopHairpin(o, creds, t, log) {
    const out = { mode: "loop", transport: `${t.kind}:${t.port}`, works: false };
    const x = new Leg(t, creds, o), y = new Leg(t, creds, o);
    try {
        await x.open();
        await y.open();
        out.same_relay_ip = x.relayed.split(":")[0] === y.relayed.split(":")[0];
        const cx = await x.connectPeer(y.relayed, 0x4001), cy = await y.connectPeer(x.relayed, 0x4002);
        out.permission_and_channel = { a: cx, b: cy };
        if (cx.error && !cx.permission) { out.error = cx.error; return out; }
        if (cy.error && !cy.permission) { out.error = cy.error; return out; }
        wireEcho(y);
        const setReply = wireSender(x);
        const send = (b) => x.c.sendTo(y.relayed, b);
        const first = await quickCheck(send, setReply);
        if (first === null) {
            // try once more with Send indications (no channel), to tell "channels refused" from "hairpin blocked"
            const sendInd = (b) => x.c.sendTo(y.relayed, b, false);
            const viaInd = await quickCheck(sendInd, setReply);
            out.works = false;
            out.indications_work = viaInd !== null;
            out.error = "no echo came back through TURN -> TURN";
            log("  hairpin: NO funciona (no volvio ningun eco)");
            return out;
        }
        out.works = true;
        out.first_echo_ms = Math.round(first * 100) / 100;
        log(`  hairpin funciona (primer eco ${out.first_echo_ms} ms)`);
        out.runs = await hairpinRuns(o, send, setReply, log, "hairpin (una PC)");
        return out;
    } catch (e) {
        out.error = String(e?.message ?? e);
        return out;
    } finally {
        await x.close();
        await y.close();
    }
}

async function pairFlow(o, api, creds, t, worker, log) {
    const me = o.role, other = me === "A" ? "B" : "A";
    const out = { mode: "pair", role: me, room: o.room, transport: t ? `${t.kind}:${t.port}` : null };
    let leg = null, direct = null;
    try {
        if (t) {
            leg = new Leg(t, creds, o);
            await leg.open();
        }
        if (o.direct) direct = await openDirect(o, log);
        await roomPut(api, o.room, me, { v: VERSION, relay: leg?.relayed ?? null, transport: out.transport, colo: worker.colo ?? null,
            country: worker.country ?? null, direct: direct ? direct.cands : null });
        log(`Sala ${o.room}: datos publicados como ${me}; esperando a ${other}...`);
        const peer = await waitFor(api, o.room, (r) => (r[other] && r[other].v ? r[other] : null), o.waitPeerS, `al jugador ${other}`, log);
        out.peer = { colo: peer.colo, country: peer.country, transport: peer.transport };
        log(`  ${other} conectado (PoP ${peer.colo}, pais ${peer.country})`);

        // TURN to TURN between the two PCs
        if (leg && peer.relay) {
            const c = await leg.connectPeer(peer.relay, 0x4001);
            out.permission_and_channel = c;
        }
        if (me === "B") {
            if (leg && peer.relay) wireEcho(leg);
            let dres = null;
            if (direct && peer.direct) {
                direct.sock.on("message", (m, rinfo) => { const p = readPacket(m); if (p && p.kind === K_PROBE) { m[4] = K_REPLY; direct.sock.send(m, rinfo.port, rinfo.address); } });
                const f = await punch(direct.sock, peer.direct, 15000);
                dres = { works: !!f, kind: f?.kind ?? null };
                out.direct = dres;
            }
            await roomPut(api, o.room, "B", { v: VERSION, relay: leg?.relayed ?? null, transport: out.transport, colo: worker.colo ?? null,
                country: worker.country ?? null, direct: direct ? direct.cands : null, echoReady: true, directSeen: dres });
            log("  B listo: devolviendo ecos. Dejalo abierto hasta que A termine.");
            const fin = await waitFor(api, o.room, (r) => (r.A?.finished ? r.A : null), o.waitPeerS + o.rates.length * (o.seconds + 10) * (o.direct ? 2 : 1) + 120, "a que A termine", log);
            out.result_from_A = fin.summary ?? null;
            await roomPut(api, o.room, "B", { v: VERSION, ack: true }).catch(() => {});
            return out;
        }

        // A: punches first (B does it at the same time), then waits for B's echo flag
        let dsock = null, dpeer = null;
        if (direct && peer.direct) {
            const f = await punch(direct.sock, peer.direct, 15000);
            if (f) { dsock = direct.sock; dpeer = f; }
            out.direct = { works: !!f, kind: f?.kind ?? null };
        } else if (o.direct) {
            out.direct = { works: false, error: "the other side did not run with --direct" };
        }
        await waitFor(api, o.room, (r) => (r.B?.echoReady ? r.B : null), 60, "a que B este listo", log);
        if (leg && peer.relay) {
            const setReply = wireSender(leg);
            const send = (b) => leg.c.sendTo(peer.relay, b);
            const first = await quickCheck(send, setReply, 5000);
            if (first === null) {
                out.relay = { works: false, error: "no echo came back A -> TURN -> TURN -> B -> ... -> A" };
                log("  relay entre las dos PCs: NO funciona");
            } else {
                out.relay = { works: true, first_echo_ms: Math.round(first * 100) / 100 };
                log(`  relay entre las dos PCs funciona (primer eco ${out.relay.first_echo_ms} ms)`);
                out.relay.runs = await hairpinRuns(o, send, setReply, log, "relay A<->B");
            }
        } else {
            out.relay = { works: false, error: leg ? "peer has no relayed address" : "no TURN transport worked here" };
        }
        if (dsock) {
            let cb = null;
            dsock.on("message", (m) => { const p = readPacket(m); if (p && p.kind === K_REPLY && cb) cb(p); });
            const send = (b) => dsock.send(b, dpeer.port, dpeer.ip);
            out.direct.runs = await hairpinRuns(o, send, (f) => { cb = f; }, log, "directo A<->B");
        }
        const rp = out.relay?.runs?.[0]?.rtt_ms?.p50, dp = out.direct?.runs?.[0]?.rtt_ms?.p50;
        if (rp != null && dp != null) out.relay_minus_direct_p50_ms = Math.round((rp - dp) * 100) / 100;
        const summary = { relay: out.relay?.runs?.map((r) => ({ rate: r.rate_pps, p50: r.rtt_ms?.p50, p90: r.rtt_ms?.p90, loss: r.loss_pct })) ?? null,
            direct: out.direct?.runs?.map((r) => ({ rate: r.rate_pps, p50: r.rtt_ms?.p50, p90: r.rtt_ms?.p90, loss: r.loss_pct })) ?? null };
        await roomPut(api, o.room, "A", { v: VERSION, finished: true, summary });
        return out;
    } finally {
        if (leg) await leg.close();
        if (direct) try { direct.sock.close(); } catch { /* closed */ }
    }
}

export async function main(argv, logFn = console.log) {
    const o = parseArgs(argv);
    const log = o.quiet ? () => {} : logFn;
    if (o.help || !o.worker) {
        logFn("uso: node probe.mjs --worker https://<tu-worker>.workers.dev --key <PROBE_KEY> [--role A|B --room XXXXX] [--direct]\n" +
            "     [--seconds 60] [--rates 68,205] [--out archivo.json]   (ver README.md)");
        return null;
    }
    if (o.mode === "pair") {
        if (o.role !== "A" && o.role !== "B") throw new Error("--role must be A or B");
        if (!o.room && o.role === "A") { o.room = newRoomCode(); logFn(`Codigo de sala: ${o.room}  (pasaselo a tu amigo: --role B --room ${o.room})`); }
        if (!/^[A-Z0-9]{5}$/.test(o.room ?? "")) throw new Error("--room must be 5 letters/digits");
    }
    if (!o.key) throw new Error("missing --key (or PROBE_KEY)");
    const api = new Api(o.worker, o.key);
    const report = { probe: VERSION, when: new Date().toISOString(), mode: o.mode, role: o.role, room: o.room,
        node: process.version, platform: `${os.platform()} ${os.release()}`, params: { seconds: o.seconds, rates: o.rates, payload_bytes: o.size, direct: o.direct } };

    log("== 1. Worker (PoP y latencia HTTP)");
    report.worker = await measureWorker(api, o.httpSamples, log);

    log("== 2. Credenciales TURN de vida corta");
    const creds = await getCreds(api);
    if (creds.error) {
        report.turn = { credentials: false, error: creds.error, upstreamStatus: creds.upstreamStatus, status: creds.status };
        log(`  NO se pudieron obtener credenciales: ${creds.error}${creds.upstreamStatus ? ` (API de Cloudflare respondio ${creds.upstreamStatus})` : ""}`);
    } else {
        report.turn = { credentials: true, ttl_s: creds.ttl, credential_api_status: creds.upstreamStatus };
        log(`  ok (vencen en ${creds.ttl} s)`);
        log("== 3. Transportes TURN (STUN binding + allocation por cada puerto)");
        let list = transportList(creds.urls, !o.noExtraPorts);
        if (o.transports) list = list.filter((t) => o.transports.includes(`${t.kind}:${t.port}`));
        report.turn.transports = [];
        for (const t of list) {
            const r = await testTransport(t, creds, o);
            report.turn.transports.push(r);
            log(`  ${t.kind}:${t.port}${t.documented ? "" : " (extra)"}: ${r.allocate_ok ? `allocation OK en ${r.allocate_ms} ms` : `allocation FALLA (${r.allocate_error ?? r.error ?? "?"})`}` +
                (r.binding_rtt_ms ? `, RTT STUN p50 ${r.binding_rtt_ms.p50} ms` : ""));
        }
        const best = pickTransport(report.turn.transports, list);
        report.turn.used_for_hairpin = best ? `${best.kind}:${best.port}` : null;
        if (o.mode === "loop") {
            log("== 4. Hairpin TURN -> TURN en esta PC (dos allocations, una hace eco)");
            report.hairpin = best ? await loopHairpin(o, creds, best, log) : { works: false, error: "no TURN transport worked" };
        }
        if (o.mode === "pair") {
            log("== 4. Prueba entre dos PCs por la sala");
            report.pair = await pairFlow(o, api, creds, best, report.worker, log);
        }
    }
    if (o.mode === "pair" && o.role === "A") {
        // B shows A's summary: give it a moment to read it, then wipe the room (it holds the direct candidates)
        await waitFor(api, o.room, (r) => r.B?.ack, 20, "el aviso de B", () => {}).catch(() => {});
        await api.send("DELETE", `/room/${o.room}`).catch(() => {});
    }

    log("\n== RESUMEN ==");
    log(summaryText(report));
    const file = o.out ?? `probe_report_${o.mode}${o.role ? "_" + o.role : ""}_${report.when.replace(/[:.]/g, "-")}.json`;
    fs.writeFileSync(file, JSON.stringify(report, null, 2));
    log(`\nInforme guardado en: ${file}  (es el UNICO archivo que hay que mandar)`);
    return report;
}

export function summaryText(r) {
    const L = [];
    L.push(`PoP del Worker: ${r.worker?.colo ?? "?"} (pais ${r.worker?.country ?? "?"}), RTT HTTP p50 ${r.worker?.http_rtt_ms?.p50 ?? "?"} ms`);
    if (!r.turn?.credentials) {
        L.push(`TURN: sin credenciales (${r.turn?.error ?? "?"})`);
        return L.join("\n");
    }
    const ok = (r.turn.transports ?? []).filter((t) => t.allocate_ok).map((t) => `${t.transport}:${t.port}`);
    const bad = (r.turn.transports ?? []).filter((t) => !t.allocate_ok).map((t) => `${t.transport}:${t.port}`);
    L.push(`TURN funciona en: ${ok.join(", ") || "NINGUNO"}${bad.length ? ` | falla en: ${bad.join(", ")}` : ""}`);
    if (r.hairpin) {
        L.push(`Hairpin TURN->TURN (una PC): ${r.hairpin.works ? "FUNCIONA" : `NO (${r.hairpin.error ?? "?"})`}`);
        for (const x of r.hairpin.runs ?? []) L.push("  " + humanRun("hairpin", x));
    }
    if (r.pair) {
        if (r.pair.peer) L.push(`Otro jugador: PoP ${r.pair.peer.colo} (pais ${r.pair.peer.country})`);
        if (r.role === "A") {
            L.push(`Relay entre las dos PCs: ${r.pair.relay?.works ? "FUNCIONA" : `NO (${r.pair.relay?.error ?? "?"})`}`);
            for (const x of r.pair.relay?.runs ?? []) L.push("  " + humanRun("relay", x));
            if (r.pair.direct) L.push(`Directo: ${r.pair.direct.works ? `FUNCIONA (${r.pair.direct.kind})` : "no se pudo"}`);
            for (const x of r.pair.direct?.runs ?? []) L.push("  " + humanRun("directo", x));
            if (r.pair.relay_minus_direct_p50_ms != null) L.push(`Relay agrega (p50, primera tasa): ${r.pair.relay_minus_direct_p50_ms} ms de ida y vuelta`);
        } else {
            L.push(`(B solo devuelve ecos; los numeros los mide A)`);
            if (r.pair.result_from_A) L.push(`Resumen recibido de A: ${JSON.stringify(r.pair.result_from_A)}`);
        }
    }
    return L.join("\n");
}

const isMain = process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href;
if (isMain) {
    main(process.argv.slice(2)).then(() => process.exit(0), (e) => { console.error(`ERROR: ${e?.message ?? e}`); process.exit(1); });
}
