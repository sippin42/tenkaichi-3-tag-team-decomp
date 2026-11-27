#!/usr/bin/env node
// Simulates the 4 copies of the game against the meeting point (Node >= 22: built-in WebSocket; no dependencies).
// It does NOT send any game traffic: candidates and link measurements are invented; it only walks the protocol:
//   create -> 3 joins with the code -> ready (candidates) -> start (T0) -> links -> route -> fight -> 4 results -> close
//
//   node client/sim4.mjs --url ws://127.0.0.1:8787                     (wrangler dev --local --var DEV_ALLOW_GUESTS:1)
//   node client/sim4.mjs --url wss://<worker> --tokens a,b,c,d          (4 real session tokens of 4 test accounts)
//   options: --mismatch (copy 3 reports another winner)  --leave (copy 2 leaves during the fight)  --version 0.1.0
//            --mixed (link 0-1 measures TURN clearly better: mixed routes)
//            --odd-version V / --odd-fp HEX (copy 3 has another game version / disc fingerprint: it must be refused)
//            --series B (every copy's result carries series {bestOf: B, game: 1, final: true})  --summary '<json>'
//            --probe (only copy 0: create + hello, print the first welcome or error, exit; for server-rule checks)
//            --caps (part C1: the 4 copies declare "caps":["cosmetics","zeni"]; prints what each copy got of each slot's
//                    cosmetics and its own Zeni, never a key or a URL)  --verify-files <API origin> (with --caps: every
//                    file of the other slots is downloaded, its sha256Cipher checked, decrypted with AES-256-GCM and
//                    its sha256 checked; the origin goes in front of local-store URLs "/tagteam/files/...")
//            --zeni-wait MS (with --caps: how long to wait for the Zeni after the fight, default 30000)
// Prints what each player received and the number of messages each one SENT (they count against the free quota).
// Exit code: 0 = the walk finished, 2 = a player got an "error" (its code is printed).

const args = process.argv.slice(2);
const opt = (k, d) => { const i = args.indexOf(k); return i >= 0 ? args[i + 1] : d; };
const has = (k) => args.includes(k);
const base = opt("--url", "ws://127.0.0.1:8787").replace(/\/+$/, "");
const tokens = (opt("--tokens", "") || "guest,guest,guest,guest").split(",");
const version = opt("--version", "0.1.0");
const fp = "ab".repeat(16);
const versionOf = (i) => (i === 3 && opt("--odd-version") ? opt("--odd-version") : version);
const fpOf = (i) => (i === 3 && opt("--odd-fp") ? opt("--odd-fp") : fp);

function player(i, path) {
    return new Promise((resolve, reject) => {
        const ws = new WebSocket(`${base}${path}`);
        const p = { i, ws, got: [], sent: 0, waiters: [] };
        p.send = (o) => { p.sent++; ws.send(JSON.stringify(o)); };
        p.wait = (t, ms = 15000) => new Promise((res, rej) => {
            const found = p.got.find((m) => m.t === t && !m._used);
            if (found) { found._used = true; return res(found); }
            const timer = setTimeout(() => rej(new Error(`player ${i}: no "${t}" in ${ms} ms; got ${p.got.map((m) => m.t).join(",")}`)), ms);
            p.waiters.push({ t, res: (m) => { clearTimeout(timer); res(m); } });
        });
        ws.addEventListener("message", (ev) => {
            const m = JSON.parse(ev.data);
            p.got.push(m);
            if (m.t === "wait") console.log(`  player ${i} <- wait ${JSON.stringify(m)}`);
            if (m.t === "error") {
                console.log(`  player ${i} <- error ${JSON.stringify(m)}`);
                console.log(`RESULT error ${m.code}`);
                process.exit(2);
            }
            const w = p.waiters.findIndex((x) => x.t === m.t);
            if (w >= 0) { m._used = true; p.waiters.splice(w, 1)[0].res(m); }
        });
        ws.addEventListener("open", () => resolve(p));
        ws.addEventListener("error", () => reject(new Error(`player ${i}: WebSocket error on ${path}`)));
    });
}

const cands = (i) => [{ k: "host", a: `192.168.1.${20 + i}:7000` }, { k: "srflx", a: `198.51.100.${10 + i}:${40000 + i}` }, { k: "relay", a: `104.30.0.${i + 1}:${50000 + i}` }];
const hello = (p) => p.send({ t: "hello", p: 1, token: tokens[p.i], game: { version: versionOf(p.i), fp: fpOf(p.i) }, ...(has("--caps") ? { caps: ["cosmetics", "zeni"] } : {}) });

// part C1: one line per slot of what copy `p` got, without keys or URLs; with --verify-files, the files are checked
async function showCosmetics(p, n) {
    const got = [];
    const need = new Map(); // slot -> chunks still missing (a slot's manifest may come in several messages)
    while (need.size < 4 || [...need.values()].some((x) => x > 0)) {
        const m = await p.wait("cosmetics", 20000);
        got.push(m);
        need.set(m.slot, (need.has(m.slot) ? need.get(m.slot) : (m.chunks ?? 1)) - 1);
    }
    got.sort((a, b) => a.slot - b.slot);
    let bad = 0;
    for (const m of got) {
        if (m.n !== n) bad++;
        const parts = Object.entries(m.chars ?? {}).map(([ch, v]) => `char ${ch}: ${[...Object.keys(v.skins).map((c) => `skin${c}`), ...Object.keys(v.acc)].join("+")}`).join("; ");
        const items = Object.values(m.items ?? {});
        const files = items.reduce((t, it) => t + (it.files?.length ?? 0), 0);
        const hasKeys = items.some((it) => (it.files ?? []).some((f) => f.key));
        let check = "";
        if (opt("--verify-files") && hasKeys) {
            const ok = [];
            for (const it of items) for (const f of it.files) ok.push(await verifyFile(f));
            check = `  files checked: ${ok.filter(Boolean).length}/${ok.length}`;
            bad += ok.filter((x) => !x).length;
        }
        console.log(`  copy ${p.i} <- cosmetics n${m.n} slot ${m.slot}${m.self ? " (self)" : ""}${m.chunks ? ` [${m.chunk}/${m.chunks}]` : ""}${m.character !== undefined && m.character !== null ? ` plays ${m.character}` : ""}: ${m.state}${m.why ? " (" + m.why + ")" : ""}${m.partial ? " partial" : ""}  ${parts || "-"}  items ${items.length} (${items.map((it) => it.slug).join(",") || "-"}) files ${files}${m.self ? "" : hasKeys ? " with keys" : ""}${check}`);
    }
    return bad;
}
async function verifyFile(f) {
    const { createHash, createDecipheriv } = await import("node:crypto");
    try {
        const url = f.url.startsWith("/") ? opt("--verify-files").replace(/\/+$/, "") + f.url : f.url;
        const r = await fetch(url);
        if (r.status !== 200) return false;
        const buf = Buffer.from(await r.arrayBuffer());
        if (buf.length !== f.sizeCipher || createHash("sha256").update(buf).digest("hex") !== f.sha256Cipher) return false;
        const d = createDecipheriv("aes-256-gcm", Buffer.from(f.key, "base64"), Buffer.from(f.iv, "base64"));
        d.setAuthTag(buf.subarray(buf.length - 16));
        const plain = Buffer.concat([d.update(buf.subarray(0, buf.length - 16)), d.final()]);
        return plain.length === f.size && createHash("sha256").update(plain).digest("hex") === f.sha256;
    } catch {
        return false;
    }
}

const t0 = Date.now();
const ps = [];
ps.push(await player(0, "/v1/session/new"));
hello(ps[0]);
const w0 = await ps[0].wait("welcome", 120000);
console.log(`lobby ${w0.code}  session ${w0.sessionId}  turn: ${w0.turn ? "yes" : "no"}`);
if (has("--probe")) {
    console.log(`RESULT welcome slot ${w0.slot} nick ${w0.nick}`);
    ps[0].send({ t: "close" });
    await ps[0].wait("closed");
    process.exit(0);
}
for (let i = 1; i < 4; i++) {
    ps.push(await player(i, `/v1/session/${w0.code.toLowerCase()}`));
    hello(ps[i]);
    const w = await ps[i].wait("welcome", 120000);
    console.log(`player ${i} -> slot ${w.slot} (${w.nick})`);
}
for (const p of ps) p.send({ t: "ready", cand: cands(p.i), nat: { symmetric: false }, ...(p.i === 0 ? { cfg: { rules: 7 } } : {}) });
const starts = await Promise.all(ps.map((p) => p.wait("start")));
console.log(`start: same T0 = ${new Set(starts.map((s) => s.t0)).size === 1}, t0In = ${starts[0].t0In} ms, same key = ${new Set(starts.map((s) => s.key)).size === 1}, turnOnly = ${starts[0].turnOnly}`);
const slow = (a, b) => has("--mixed") && Math.min(a, b) === 0 && Math.max(a, b) === 1; // link 0-1: direct much slower than TURN
for (const p of ps) {
    p.send({ t: "links", links: [0, 1, 2, 3].filter((k) => k !== p.i).map((k) => ({ peer: k, direct: { ok: true, p50: slow(p.i, k) ? 150 : 25 + k + p.i, loss: 0 }, turn: { ok: true, p50: 88, loss: 0 } })) });
}
const routeOf = ps.map(() => ({}));
for (const p of ps) for (let k = 0; k < 3; k++) { const r = await p.wait("route"); routeOf[p.i][r.peer] = r.route; }
console.log("routes: " + [[0, 1], [0, 2], [0, 3], [1, 2], [1, 3], [2, 3]].map(([a, b]) => `${a}-${b}:${routeOf[a][b]}`).join(" "));
ps[0].send({ t: "fight", n: 1, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s })) });
for (let i = 1; i < 4; i++) await ps[i].wait("fight"); // as the game: the others fight once the host's fight is known
let c1bad = 0;
if (has("--caps")) for (const p of ps) c1bad += await showCosmetics(p, 1);
await new Promise((r) => setTimeout(r, Number(opt("--fight-ms", "300")))); // the fight itself (the "started" report goes out)
if (has("--leave")) { ps[2].send({ t: "leave", frame: 1234 }); await ps[0].wait("peer"); console.log("player 2 left; the others were told"); }
const extra = {
    ...(opt("--series") ? { series: { bestOf: Number(opt("--series")), game: 1, final: true, winnerTeam: 0 } } : {}),
    ...(opt("--summary") ? { summary: JSON.parse(opt("--summary")) } : {}),
};
const res = (winner) => ({ t: "result", n: 1, hash: "9f".repeat(16), r: { winnerTeam: winner, durationSec: 300, map: 3, ...extra, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s, leftAtFrame: has("--leave") && s === 2 ? 1234 : null })) } });
for (const p of ps) {
    if (has("--leave") && p.i === 2) continue;
    p.send({ ...res(has("--mismatch") && p.i === 3 ? 1 : 0), links: [0, 1, 2, 3].filter((k) => k !== p.i).map((k) => {
        const turn = routeOf[p.i][k] === "turn";
        return { peer: k, route: turn ? "turn" : "direct", p50: turn ? 88 : 30, loss: 0, secDirect: turn ? 0 : 300, secTurn: turn ? 300 : 0 };
    }) });
}
const done = await ps[0].wait("fightDone", 90000);
console.log(`fight 1: ${done.status} (${done.reporters} copies)  matchId ${w0.sessionId}-1`);
if (has("--caps")) {
    for (const p of ps) {
        if (has("--leave") && p.i === 2) continue;
        try {
            const z = await p.wait("zeni", Number(opt("--zeni-wait", "30000")));
            console.log(`  copy ${p.i} <- zeni n${z.n}: applied ${z.applied} delta ${z.delta} capLost ${z.capLost} balanceAfter ${z.balanceAfter} breakdown ${JSON.stringify(z.breakdown)}`);
        } catch {
            console.log(`  copy ${p.i}: no zeni message`);
        }
    }
    console.log(`RESULT c1 ${c1bad === 0 ? "ok" : "bad " + c1bad}`);
}
ps[0].send({ t: "close" });
await ps[1].wait("closed");
const sent = ps.map((p) => p.sent);
console.log(`messages sent by each player: ${sent.join(" / ")}  total ${sent.reduce((a, b) => a + b, 0)}  (${Date.now() - t0} ms)`);
for (const p of ps) try { p.ws.close(); } catch { /* */ }
process.exit(0);
