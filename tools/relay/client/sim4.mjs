#!/usr/bin/env node
// Simulates the 4 copies of the game against the meeting point (Node >= 22: built-in WebSocket; no dependencies).
// It does NOT send any game traffic: candidates and link measurements are invented; it only walks the protocol:
//   create -> 3 joins with the code -> ready (candidates) -> start (T0) -> links -> route -> fight -> 4 results -> close
//
//   node client/sim4.mjs --url ws://127.0.0.1:8787                     (wrangler dev --local --var DEV_ALLOW_GUESTS:1)
//   node client/sim4.mjs --url wss://<worker> --tokens a,b,c,d          (4 real session tokens of 4 test accounts)
//   options: --mismatch (copy 3 reports another winner)  --leave (copy 2 leaves during the fight)  --version 0.1.0
// Prints what each player received and the number of messages each one SENT (they count against the free quota).

const args = process.argv.slice(2);
const opt = (k, d) => { const i = args.indexOf(k); return i >= 0 ? args[i + 1] : d; };
const has = (k) => args.includes(k);
const base = opt("--url", "ws://127.0.0.1:8787").replace(/\/+$/, "");
const tokens = (opt("--tokens", "") || "guest,guest,guest,guest").split(",");
const version = opt("--version", "0.1.0");
const fp = "ab".repeat(16);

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
            if (m.t === "error") console.log(`  player ${i} <- error ${JSON.stringify(m)}`);
            const w = p.waiters.findIndex((x) => x.t === m.t);
            if (w >= 0) { m._used = true; p.waiters.splice(w, 1)[0].res(m); }
        });
        ws.addEventListener("open", () => resolve(p));
        ws.addEventListener("error", () => reject(new Error(`player ${i}: WebSocket error on ${path}`)));
    });
}

const cands = (i) => [{ k: "host", a: `192.168.1.${20 + i}:7000` }, { k: "srflx", a: `198.51.100.${10 + i}:${40000 + i}` }, { k: "relay", a: `104.30.0.${i + 1}:${50000 + i}` }];
const hello = (p) => p.send({ t: "hello", p: 1, token: tokens[p.i], game: { version, fp } });

const t0 = Date.now();
const ps = [];
ps.push(await player(0, "/v1/session/new"));
hello(ps[0]);
const w0 = await ps[0].wait("welcome", 120000);
console.log(`lobby ${w0.code}  session ${w0.sessionId}  turn: ${w0.turn ? "yes" : "no"}`);
for (let i = 1; i < 4; i++) {
    ps.push(await player(i, `/v1/session/${w0.code.toLowerCase()}`));
    hello(ps[i]);
    const w = await ps[i].wait("welcome", 120000);
    console.log(`player ${i} -> slot ${w.slot} (${w.nick})`);
}
for (const p of ps) p.send({ t: "ready", cand: cands(p.i), nat: { symmetric: false }, ...(p.i === 0 ? { cfg: { rules: 7 } } : {}) });
const starts = await Promise.all(ps.map((p) => p.wait("start")));
console.log(`start: same T0 = ${new Set(starts.map((s) => s.t0)).size === 1}, t0In = ${starts[0].t0In} ms, same key = ${new Set(starts.map((s) => s.key)).size === 1}`);
for (const p of ps) {
    p.send({ t: "links", links: [0, 1, 2, 3].filter((k) => k !== p.i).map((k) => ({ peer: k, direct: { ok: true, p50: 25 + k + p.i, loss: 0 }, turn: { ok: true, p50: 88, loss: 0 } })) });
}
for (const p of ps) for (let k = 0; k < 3; k++) await p.wait("route");
console.log("routes: " + ps[0].got.filter((m) => m.t === "route").map((r) => `0-${r.peer}:${r.route}`).join(" "));
ps[0].send({ t: "fight", n: 1, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s })) });
if (has("--leave")) { ps[2].send({ t: "leave", frame: 1234 }); await ps[0].wait("peer"); console.log("player 2 left; the others were told"); }
const res = (winner) => ({ t: "result", n: 1, hash: "9f".repeat(16), r: { winnerTeam: winner, durationSec: 300, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s, leftAtFrame: has("--leave") && s === 2 ? 1234 : null })) } });
for (const p of ps) {
    if (has("--leave") && p.i === 2) continue;
    p.send({ ...res(has("--mismatch") && p.i === 3 ? 1 : 0), links: [0, 1, 2, 3].filter((k) => k !== p.i).map((k) => ({ peer: k, route: "direct", p50: 30, loss: 0, secDirect: 300, secTurn: 0 })) });
}
const done = await ps[0].wait("fightDone", 90000);
console.log(`fight 1: ${done.status} (${done.reporters} copies)`);
ps[0].send({ t: "close" });
await ps[1].wait("closed");
const sent = ps.map((p) => p.sent);
console.log(`messages sent by each player: ${sent.join(" / ")}  total ${sent.reduce((a, b) => a + b, 0)}  (${Date.now() - t0} ms)`);
for (const p of ps) try { p.ws.close(); } catch { /* */ }
process.exit(0);
