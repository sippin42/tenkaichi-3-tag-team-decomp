// STUN/TURN codec against the RFC 5769 test vectors (https://www.rfc-editor.org/rfc/rfc5769.txt). No network.
import test from "node:test";
import assert from "node:assert/strict";
import { encode, decode, attr, checkIntegrity, longTermKey, parseXorAddr, xorAddr, A, channelData, parseTurnUrl } from "../turn.mjs";

const hex = (s) => Buffer.from(s.replace(/[^0-9a-f]/gi, ""), "hex");

// 2.1 Sample Request (short-term credential: the key is the password itself)
const REQ = hex(`00010058 2112a442 b7e7a701bc34d686fa87dfae 80220010 5354554e20746573742063 6c69656e74
  00240004 6e0001ff 80290008 932ff9b151263b36 00060009 6576746a3a68367659202020
  00080014 9aeaa70cbfd8cb56781ef2b5b2d3f249c1b571a2 80280004 e57a3bcf`);

// 2.2 Sample IPv4 Response
const RESP4 = hex(`0101003c 2112a442 b7e7a701bc34d686fa87dfae 8022000b 7465737420766563746f7220
  00200008 0001a147e112a643 00080014 2b91f599fd9e90c38c7489f92af9ba53f06be7d7 80280004 c07d4c96`);

// 2.4 Sample Request with Long-Term Authentication
const REQLTC = hex(`00010060 2112a442 78ad3433c6ad72c029da412e 00060012 e3839ee38388e383aae38383e382afe382b90000
  0015001c 662f2f3439396b393534643 64f4c33346f4c394653547679363473 41
  0014000b 6578616d706c652e6f726700 00080014 f67024656dd64a3e02b8e0712e85c9a28ca89666`);

test("RFC 5769 2.1: MESSAGE-INTEGRITY of the sample request checks with the password", () => {
    const m = decode(REQ);
    assert.ok(m);
    assert.equal(attr(m, A.USERNAME).toString(), "evtj:h6vY");
    assert.equal(checkIntegrity(m, Buffer.from("VOkJxbRl1RmTxUk/WvJxBt")), true);
    assert.equal(checkIntegrity(m, Buffer.from("wrong")), false);
});

test("RFC 5769 2.2: XOR-MAPPED-ADDRESS = 192.0.2.1:32853 and integrity checks", () => {
    const m = decode(RESP4);
    assert.deepEqual(parseXorAddr(attr(m, A.XOR_MAPPED_ADDRESS)), { ip: "192.0.2.1", port: 32853 });
    assert.deepEqual(xorAddr("192.0.2.1", 32853), attr(m, A.XOR_MAPPED_ADDRESS));
    assert.equal(checkIntegrity(m, Buffer.from("VOkJxbRl1RmTxUk/WvJxBt")), true);
});

test("RFC 5769 2.4: long-term key MD5(user:realm:pass) and encode() rebuild the exact message", () => {
    const user = "マトリックス";
    const key = longTermKey(user, "example.org", "TheMatrIX");
    const m = decode(REQLTC);
    assert.equal(attr(m, A.REALM).toString(), "example.org");
    assert.equal(checkIntegrity(m, key), true);
    const built = encode(0x0001, REQLTC.subarray(8, 20), [
        [A.USERNAME, Buffer.from(user, "utf8")],
        [A.NONCE, Buffer.from("f//499k954d6OL34oL9FSTvy64sA")],
        [A.REALM, Buffer.from("example.org")],
    ], key);
    assert.deepEqual(built, REQLTC);
});

test("ChannelData framing: 4-byte header, padded only for streams", () => {
    const d = Buffer.alloc(5, 7);
    assert.equal(channelData(0x4001, d).length, 9);
    assert.equal(channelData(0x4001, d, true).length, 12);
    assert.equal(channelData(0x4001, d).readUInt16BE(0), 0x4001);
    assert.equal(channelData(0x4001, d).readUInt16BE(2), 5);
});

test("parseTurnUrl reads the documented ICE URLs", () => {
    assert.deepEqual(parseTurnUrl("turn:turn.cloudflare.com:3478?transport=udp"), { kind: "udp", host: "turn.cloudflare.com", port: 3478, url: "turn:turn.cloudflare.com:3478?transport=udp" });
    assert.equal(parseTurnUrl("turn:turn.cloudflare.com:80?transport=tcp").kind, "tcp");
    assert.equal(parseTurnUrl("turns:turn.cloudflare.com:443?transport=tcp").kind, "tls");
    assert.equal(parseTurnUrl("stun:stun.cloudflare.com:3478"), null);
});
