// Minimal STUN / TURN client (RFC 5389 / RFC 5766, long-term credentials) for the relay probe (part 263, R0).
// Node.js >= 18, standard library only. Transports to the TURN server: UDP, TCP and TLS (the relayed side is
// always UDP: Cloudflare does not implement RFC 6062 TCP relaying).
//
// Nothing here prints or stores the credential: the password only feeds the MD5 key in memory.

import { createHash, createHmac, randomBytes } from "node:crypto";
import dgram from "node:dgram";
import net from "node:net";
import tls from "node:tls";
import dns from "node:dns/promises";
import { EventEmitter } from "node:events";

export const COOKIE = 0x2112a442;

export const T = {
    BINDING: 0x0001, BINDING_OK: 0x0101,
    ALLOCATE: 0x0003, ALLOCATE_OK: 0x0103, ALLOCATE_ERR: 0x0113,
    REFRESH: 0x0004, REFRESH_OK: 0x0104,
    SEND_IND: 0x0016, DATA_IND: 0x0017,
    PERMISSION: 0x0008, PERMISSION_OK: 0x0108,
    CHANNEL_BIND: 0x0009, CHANNEL_BIND_OK: 0x0109,
};

export const A = {
    MAPPED_ADDRESS: 0x0001, USERNAME: 0x0006, MESSAGE_INTEGRITY: 0x0008, ERROR_CODE: 0x0009,
    CHANNEL_NUMBER: 0x000c, LIFETIME: 0x000d, XOR_PEER_ADDRESS: 0x0012, DATA: 0x0013, REALM: 0x0014,
    NONCE: 0x0015, XOR_RELAYED_ADDRESS: 0x0016, REQUESTED_TRANSPORT: 0x0019, XOR_MAPPED_ADDRESS: 0x0020,
    SOFTWARE: 0x8022, FINGERPRINT: 0x8028,
};

// ---- message codec ----

export function newTxn() {
    return randomBytes(12);
}

// Builds a STUN message. attrs: [[type, Buffer], ...]. If `key` is given, MESSAGE-INTEGRITY is appended
// (HMAC-SHA1 over the message with the length field already counting the integrity attribute, RFC 5389 15.4).
export function encode(type, txn, attrs = [], key = null) {
    const parts = [];
    for (const [t, v] of attrs) {
        const h = Buffer.alloc(4);
        h.writeUInt16BE(t, 0);
        h.writeUInt16BE(v.length, 2);
        const pad = Buffer.alloc((4 - (v.length & 3)) & 3);
        parts.push(h, v, pad);
    }
    let body = Buffer.concat(parts);
    const head = Buffer.alloc(20);
    head.writeUInt16BE(type, 0);
    head.writeUInt32BE(COOKIE, 4);
    txn.copy(head, 8);
    if (key) {
        head.writeUInt16BE(body.length + 24, 2);
        const mac = createHmac("sha1", key).update(Buffer.concat([head, body])).digest();
        const h = Buffer.alloc(4);
        h.writeUInt16BE(A.MESSAGE_INTEGRITY, 0);
        h.writeUInt16BE(20, 2);
        body = Buffer.concat([body, h, mac]);
    }
    head.writeUInt16BE(body.length, 2);
    return Buffer.concat([head, body]);
}

export function isStun(buf) {
    return buf.length >= 20 && (buf[0] & 0xc0) === 0 && buf.readUInt32BE(4) === COOKIE;
}

export function decode(buf) {
    if (!isStun(buf)) return null;
    const len = buf.readUInt16BE(2);
    if (20 + len > buf.length) return null;
    const attrs = [];
    let at = 20;
    while (at + 4 <= 20 + len) {
        const t = buf.readUInt16BE(at), l = buf.readUInt16BE(at + 2);
        if (at + 4 + l > 20 + len) break;
        attrs.push({ type: t, value: buf.subarray(at + 4, at + 4 + l), offset: at });
        at += 4 + ((l + 3) & ~3);
    }
    return { type: buf.readUInt16BE(0), txn: buf.subarray(8, 20), attrs, raw: buf.subarray(0, 20 + len) };
}

export function attr(msg, type) {
    const a = msg.attrs.find((x) => x.type === type);
    return a ? a.value : null;
}

// Checks MESSAGE-INTEGRITY of a received message against `key`. Returns true / false / null (no attribute).
export function checkIntegrity(msg, key) {
    const a = msg.attrs.find((x) => x.type === A.MESSAGE_INTEGRITY);
    if (!a) return null;
    const upto = Buffer.from(msg.raw.subarray(0, a.offset));
    upto.writeUInt16BE(a.offset - 20 + 24, 2);
    const mac = createHmac("sha1", key).update(upto).digest();
    return mac.equals(a.value);
}

export function xorAddr(ip, port) {
    const v = Buffer.alloc(8);
    v[1] = 1;
    v.writeUInt16BE(port ^ (COOKIE >>> 16), 2);
    const p = ip.split(".").map(Number);
    const c = [0x21, 0x12, 0xa4, 0x42];
    for (let i = 0; i < 4; i++) v[4 + i] = p[i] ^ c[i];
    return v;
}

export function parseXorAddr(v) {
    if (!v || v.length < 8 || v[1] !== 1) return null;
    const c = [0x21, 0x12, 0xa4, 0x42];
    const port = v.readUInt16BE(2) ^ (COOKIE >>> 16);
    const ip = [0, 1, 2, 3].map((i) => v[4 + i] ^ c[i]).join(".");
    return { ip, port };
}

export function errorCode(msg) {
    const v = attr(msg, A.ERROR_CODE);
    if (!v || v.length < 4) return null;
    return { code: (v[2] & 7) * 100 + v[3], reason: v.subarray(4).toString("utf8") };
}

export function longTermKey(username, realm, password) {
    return createHash("md5").update(`${username}:${realm}:${password}`, "utf8").digest();
}

export function channelData(ch, data, padTo4 = false) {
    const pad = padTo4 ? (4 - (data.length & 3)) & 3 : 0;
    const b = Buffer.alloc(4 + data.length + pad);
    b.writeUInt16BE(ch, 0);
    b.writeUInt16BE(data.length, 2);
    data.copy(b, 4);
    return b;
}

// ---- transports ----

// A connection to the TURN server; emits "packet" (Buffer: one STUN message or one ChannelData message).
class UdpConn extends EventEmitter {
    constructor(host, port) {
        super();
        this.kind = "udp";
        this.host = host;
        this.port = port;
        this.sock = dgram.createSocket("udp4");
        this.sock.on("message", (m) => this.emit("packet", m));
        this.sock.on("error", (e) => this.emit("error", e));
    }
    async open(timeoutMs) {
        await new Promise((res, rej) => {
            const t = setTimeout(() => rej(new Error("udp connect timeout")), timeoutMs);
            this.sock.connect(this.port, this.host, (e) => { clearTimeout(t); e ? rej(e) : res(); });
        });
    }
    send(buf) {
        try { this.sock.send(buf); } catch { /* socket closed */ }
    }
    close() {
        try { this.sock.close(); } catch { /* already */ }
    }
}

class StreamConn extends EventEmitter {
    constructor(kind, host, port, servername, insecure) {
        super();
        this.kind = kind;
        this.host = host;
        this.port = port;
        this.servername = servername;
        this.insecure = insecure;
        this.buf = Buffer.alloc(0);
    }
    async open(timeoutMs) {
        await new Promise((res, rej) => {
            const t = setTimeout(() => { rej(new Error(`${this.kind} connect timeout`)); try { this.s?.destroy(); } catch {} }, timeoutMs);
            const done = (e) => { clearTimeout(t); e ? rej(e) : res(); };
            if (this.kind === "tls") {
                const sni = net.isIP(this.servername) ? undefined : this.servername; // (SNI cannot be an IP, RFC 6066)
                this.s = tls.connect({ host: this.host, port: this.port, servername: sni, rejectUnauthorized: !this.insecure }, () => done());
            } else {
                this.s = net.connect({ host: this.host, port: this.port }, () => done());
            }
            this.s.setNoDelay(true);
            this.s.on("error", (e) => { done(e); this.emit("error", e); });
            this.s.on("data", (d) => this.feed(d));
        });
    }
    feed(d) {
        this.buf = this.buf.length ? Buffer.concat([this.buf, d]) : d;
        for (;;) {
            if (this.buf.length < 4) return;
            let need;
            if ((this.buf[0] & 0xc0) === 0x40) {
                need = 4 + ((this.buf.readUInt16BE(2) + 3) & ~3); // over TCP, ChannelData is padded to 4 (RFC 5766 11.5)
            } else {
                need = 20 + this.buf.readUInt16BE(2);
            }
            if (this.buf.length < need) return;
            const pkt = this.buf.subarray(0, need);
            this.buf = this.buf.subarray(need);
            this.emit("packet", pkt);
        }
    }
    send(buf) {
        try { this.s.write(buf); } catch { /* closed */ }
    }
    close() {
        try { this.s.destroy(); } catch { /* already */ }
    }
}

export async function resolve4(host) {
    if (net.isIPv4(host)) return host;
    const r = await dns.lookup(host, { family: 4 });
    return r.address;
}

// ---- TURN client ----

export class TurnClient extends EventEmitter {
    // opts: {kind: udp|tcp|tls, host, port, username, credential, servername?, insecureTls?}
    constructor(opts) {
        super();
        this.o = opts;
        this.pending = new Map(); // txn hex -> {resolve, timer}
        this.realm = null;
        this.nonce = null;
        this.key = null;
        this.integrityBad = 0;
        this.channels = new Map(); // ch -> "ip:port"
        this.byPeer = new Map(); // "ip:port" -> ch
    }

    async open(timeoutMs = 3000) {
        const ip = await resolve4(this.o.host);
        this.serverIp = ip;
        this.conn = this.o.kind === "udp" ? new UdpConn(ip, this.o.port) : new StreamConn(this.o.kind, ip, this.o.port, this.o.servername ?? this.o.host, this.o.insecureTls);
        this.conn.on("packet", (p) => this.onPacket(p));
        this.conn.on("error", () => {});
        await this.conn.open(timeoutMs);
    }

    close() {
        for (const p of this.pending.values()) { clearTimeout(p.timer); p.resolve(null); }
        this.pending.clear();
        this.conn?.close();
    }

    onPacket(p) {
        if (p.length >= 4 && (p[0] & 0xc0) === 0x40) {
            const ch = p.readUInt16BE(0), len = p.readUInt16BE(2);
            if (4 + len > p.length) return;
            const peer = this.channels.get(ch);
            this.emit("data", p.subarray(4, 4 + len), peer ?? null, ch);
            return;
        }
        const m = decode(p);
        if (!m) return;
        if (m.type === T.DATA_IND) {
            const peer = parseXorAddr(attr(m, A.XOR_PEER_ADDRESS)), data = attr(m, A.DATA);
            if (peer && data) this.emit("data", data, `${peer.ip}:${peer.port}`, 0);
            return;
        }
        const k = Buffer.from(m.txn).toString("hex");
        const w = this.pending.get(k);
        if (w) {
            this.pending.delete(k);
            clearTimeout(w.timer);
            w.resolve(m);
        }
    }

    // One request/response with retransmissions on UDP. Resolves the response message or null on timeout.
    transact(buf, txn, timeoutMs = 3000) {
        const k = txn.toString("hex");
        return new Promise((resolve) => {
            const tries = this.o.kind === "udp" ? [0, 250, 750, 1500] : [0];
            const timers = [];
            for (const at of tries) timers.push(setTimeout(() => this.conn.send(buf), at));
            const timer = setTimeout(() => { this.pending.delete(k); resolve(null); }, timeoutMs);
            this.pending.set(k, { resolve: (m) => { timers.forEach(clearTimeout); resolve(m); }, timer });
        });
    }

    authAttrs() {
        return [
            [A.USERNAME, Buffer.from(this.o.username, "utf8")],
            [A.REALM, Buffer.from(this.realm, "utf8")],
            [A.NONCE, Buffer.from(this.nonce, "utf8")],
        ];
    }

    takeLogin(m) {
        const r = attr(m, A.REALM), n = attr(m, A.NONCE);
        if (r) this.realm = r.toString("utf8");
        if (n) this.nonce = n.toString("utf8");
        if (this.realm && this.nonce) this.key = longTermKey(this.o.username, this.realm, this.o.credential);
    }

    // An authenticated request; handles 401 (first time) and 438 (stale nonce). Returns {msg, rounds} or {error}.
    async request(type, attrs, timeoutMs = 3000) {
        for (let round = 1; round <= 4; round++) {
            const txn = newTxn();
            const buf = this.key ? encode(type, txn, [...attrs, ...this.authAttrs()], this.key) : encode(type, txn, attrs);
            const m = await this.transact(buf, txn, timeoutMs);
            if (!m) return { error: "timeout", rounds: round };
            if ((m.type & 0x0110) === 0x0110) {
                const e = errorCode(m);
                if (e && (e.code === 401 || e.code === 438) && round < 4) {
                    this.takeLogin(m);
                    if (this.key) continue;
                }
                return { error: e ? `${e.code} ${e.reason}` : "error", code: e?.code, rounds: round };
            }
            if (this.key) {
                const ok = checkIntegrity(m, this.key);
                if (ok === false) this.integrityBad++;
            }
            return { msg: m, rounds: round };
        }
        return { error: "too many rounds" };
    }

    // STUN Binding (no auth). Returns {ms, mapped} or {error}.
    async binding(timeoutMs = 2000) {
        const txn = newTxn();
        const t0 = process.hrtime.bigint();
        const m = await this.transact(encode(T.BINDING, txn), txn, timeoutMs);
        if (!m) return { error: "timeout" };
        const ms = Number(process.hrtime.bigint() - t0) / 1e6;
        if (m.type !== T.BINDING_OK) return { error: "binding error" };
        return { ms, mapped: parseXorAddr(attr(m, A.XOR_MAPPED_ADDRESS)) };
    }

    async allocate(timeoutMs = 3000) {
        const t0 = process.hrtime.bigint();
        let r = await this.request(T.ALLOCATE, [[A.REQUESTED_TRANSPORT, Buffer.from([17, 0, 0, 0])]], timeoutMs);
        if (r.code === 437) { // an allocation already exists for this 5-tuple: give it up and ask again
            await this.request(T.REFRESH, [[A.LIFETIME, Buffer.from([0, 0, 0, 0])]], timeoutMs);
            r = await this.request(T.ALLOCATE, [[A.REQUESTED_TRANSPORT, Buffer.from([17, 0, 0, 0])]], timeoutMs);
        }
        const ms = Number(process.hrtime.bigint() - t0) / 1e6;
        if (r.error) return { error: r.error, ms };
        if (r.msg.type !== T.ALLOCATE_OK) return { error: `unexpected ${r.msg.type.toString(16)}`, ms };
        const relayed = parseXorAddr(attr(r.msg, A.XOR_RELAYED_ADDRESS));
        const mapped = parseXorAddr(attr(r.msg, A.XOR_MAPPED_ADDRESS));
        const lt = attr(r.msg, A.LIFETIME);
        this.relayed = relayed;
        this.allocated = true;
        return { ms, rounds: r.rounds, relayed, mapped, lifetime: lt ? lt.readUInt32BE(0) : null };
    }

    async refresh(lifetime = 600) {
        const v = Buffer.alloc(4);
        v.writeUInt32BE(lifetime, 0);
        return this.request(T.REFRESH, [[A.LIFETIME, v]]);
    }

    async permit(ip) {
        const r = await this.request(T.PERMISSION, [[A.XOR_PEER_ADDRESS, xorAddr(ip, 0)]]);
        return r.error ? { error: r.error } : { ok: r.msg.type === T.PERMISSION_OK };
    }

    async bind(ch, ip, port) {
        const v = Buffer.alloc(4);
        v.writeUInt16BE(ch, 0);
        const r = await this.request(T.CHANNEL_BIND, [[A.CHANNEL_NUMBER, v], [A.XOR_PEER_ADDRESS, xorAddr(ip, port)]]);
        if (r.error) return { error: r.error };
        if (r.msg.type !== T.CHANNEL_BIND_OK) return { error: "bind refused" };
        this.channels.set(ch, `${ip}:${port}`);
        this.byPeer.set(`${ip}:${port}`, ch);
        return { ok: true };
    }

    // Sends `data` to peer "ip:port": through its channel if bound, else in a Send indication.
    sendTo(peer, data, useChannel = true) {
        const ch = useChannel ? this.byPeer.get(peer) : undefined;
        if (ch) {
            this.conn.send(channelData(ch, data, this.o.kind !== "udp"));
            return;
        }
        const [ip, port] = peer.split(":");
        this.conn.send(encode(T.SEND_IND, newTxn(), [[A.XOR_PEER_ADDRESS, xorAddr(ip, Number(port))], [A.DATA, data]]));
    }

    async release() {
        if (this.allocated) {
            this.allocated = false;
            await this.refresh(0).catch(() => {});
        }
    }
}

// Parses an ICE "turn:" / "turns:" URL into {kind, host, port}.
export function parseTurnUrl(u) {
    const m = /^(turns?):([^:?]+):(\d+)(?:\?transport=(udp|tcp))?$/i.exec(String(u));
    if (!m) return null;
    const secure = m[1].toLowerCase() === "turns";
    const transport = (m[4] || "udp").toLowerCase();
    return { kind: secure ? "tls" : transport, host: m[2], port: Number(m[3]), url: u };
}
