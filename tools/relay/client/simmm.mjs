#!/usr/bin/env node
// Part W1: N copies of the game through the MATCHMAKER (Node >= 22: built-in WebSocket; no dependencies). No game
// traffic: candidates and link measurements are invented. Each copy walks:
//   /v1/hub: hello -> search -> found -> accept -> matched (pass) -> /v1/match/<id>: hello (pass) -> ready -> start ->
//   links -> route x3 -> fight (slot 0) -> result -> fightDone -> leave (why 1)
// and the run prints, per copy, the messages it SENT (they count against the free quota) to the Hub and to the room,
// the wait from search to matched, and the Hub's own counters (GET /v1/hub/stats, only with DEV_HUB_STATS=1).
//
//   node client/fakebackend.mjs --port 8790 &
//   npx wrangler dev --local --port 8787 --var TAGTEAM_BACKEND_URL:http://127.0.0.1:8790 \
//        --var TAGTEAM_INGEST_KEY:fake-ingest-key-w1-0001 --var DEV_HUB_STATS:1
//   node client/simmm.mjs --url ws://127.0.0.1:8787 --n 8 --mode ranked [--backend http://127.0.0.1:8790]
// options: --n N (default 4; a multiple of 4 = N/4 rooms at once)  --mode ranked|quick  --decline K (copy K declines
//          its first "found": it leaves the queue and the others go back with their time; use --n 5)
//          --slow (the first room's link 0-3 measures 400 ms; with --conn best or good the room closes "latency", its 4
//                  go back to the queue with their time, then cancel)
//          --invite (W1b: copy 2k invites copy 2k+1 by nick, it accepts, the 2 search as a group: 2 groups per room)
//          --conn best|good|any  --tokens a,b,... (real tokens instead of the fake backend's "tok-<n>-...")
// Exit code: 0 = every room played its fight "ok"; 2 = an error (printed as RESULT error <code>).

const args = process.argv.slice(2);
const opt = (k, d) => { const i = args.indexOf(k); return i >= 0 ? args[i + 1] : d; };
const has = (k) => args.includes(k);
const base = opt("--url", "ws://127.0.0.1:8787").replace(/\/+$/, "");
const httpBase = base.replace(/^ws/, "http");
const N = Number(opt("--n", "4"));
const mode = opt("--mode", "ranked");
const decline = opt("--decline") === undefined ? -1 : Number(opt("--decline"));
const conn = opt("--conn", "any");
const tokens = opt("--tokens") ? opt("--tokens").split(",") : null;
const game = { version: "0.1.0", fp: "ab".repeat(16) };
const T0 = Date.now();

function sock(url, label) {
    return new Promise((resolve, reject) => {
        const ws = new WebSocket(url);
        const s = { ws, got: [], sent: 0, waiters: [], label };
        s.send = (o) => { s.sent++; ws.send(JSON.stringify(o)); };
        s.wait = (t, ms = 30000) => new Promise((res, rej) => {
            const types = Array.isArray(t) ? t : [t];
            const found = s.got.find((m) => types.includes(m.t) && !m._used);
            if (found) { found._used = true; return res(found); }
            const timer = setTimeout(() => rej(new Error(`${label}: no "${types}" in ${ms} ms; got ${s.got.map((m) => m.t).join(",")}`)), ms);
            s.waiters.push({ types, res: (m) => { clearTimeout(timer); res(m); } });
        });
        ws.addEventListener("message", (ev) => {
            if (ev.data === "pong") return;
            const m = JSON.parse(ev.data);
            s.got.push(m);
            if (m.t === "error" && m.fatal !== false) {
                console.log(`  ${label} <- error ${JSON.stringify(m)}`);
                console.log(`RESULT error ${m.code}`);
                process.exit(2);
            }
            const w = s.waiters.findIndex((x) => x.types.includes(m.t));
            if (w >= 0) { m._used = true; s.waiters.splice(w, 1)[0].res(m); }
        });
        ws.addEventListener("open", () => resolve(s));
        ws.addEventListener("error", () => reject(new Error(`${label}: WebSocket error on ${url}`)));
    });
}

const cands = (k) => [{ k: "host", a: `192.168.1.${20 + k}:7000` }, { k: "srflx", a: `198.51.100.${10 + k}:${40000 + k}` }, { k: "relay", a: `104.30.0.${k + 1}:${50000 + k}` }];
const rooms = new Map(); // url -> {slots: Map(slot -> copy)}

async function copy(i) {
    const c = { i, hubSent: 0, roomSent: 0, waitMs: null, status: null, requeued: [] };
    const hub = await sock(`${base}/v1/hub`, `copy ${i} hub`);
    hub.send({ t: "hello", p: 1, token: tokens ? tokens[i] : `tok-${i}-${"x".repeat(12)}`, caps: ["mm"], game });
    const wel = await hub.wait("welcome", 120000);
    if (mode === "ranked" && !wel.ranked.enabled) { console.log(`RESULT error ranked_${wel.ranked.why}`); process.exit(2); }
    const t1 = Date.now();
    if (has("--invite")) {
        // W1b: even copies invite the next one by nick and lead the group; odd copies accept and let the leader search
        if (i % 2 === 0) {
            await new Promise((r) => setTimeout(r, 400)); // the partner says hello first
            hub.send({ t: "invite", nick: `sim${i + 1}` });
            await hub.wait("inviteSent");
            const res = await hub.wait("inviteResult", 70000);
            if (res.result !== "accepted") { console.log(`RESULT error invite_${res.result}`); process.exit(2); }
            await hub.wait("party", 10000);
            c.party = true;
            hub.send({ t: "search", mode, prefs: { rank: "any", conn, nm: "any" } });
        } else {
            const inv = await hub.wait("invited", 30000);
            hub.send({ t: "inviteReply", id: inv.id, accept: true });
            await hub.wait("party", 10000);
            c.party = true;
        }
    } else {
        hub.send({ t: "search", mode, prefs: { rank: "similar", conn, nm: "any" } });
    }
    await hub.wait("queued", 30000);
    let matched = null;
    for (let round = 0; !matched; round++) {
        const m = await hub.wait(["found", "dropped"], 300000);
        if (m.t === "dropped") { c.status = `dropped ${m.reason}`; break; }
        if (i === decline && round === 0) { hub.send({ t: "decline", key: m.key }); continue; }
        hub.send({ t: "accept", key: m.key });
        const r = await hub.wait(["matched", "requeued", "dropped"], 30000);
        if (r.t === "requeued") { c.requeued.push(r.reason); continue; }
        if (r.t === "dropped") { c.status = `dropped ${r.reason}`; break; }
        matched = r;
    }
    if (!matched) { c.hubSent = hub.sent; hub.ws.close(); return c; }
    c.waitMs = Date.now() - t1;
    // the room
    for (let attempt = 0; ; attempt++) {
        const room = await sock(`${base}${matched.url}`, `copy ${i} room`);
        room.send({ t: "hello", p: 1, pass: matched.pass, caps: ["mm"], game });
        const w = await room.wait("welcome", 60000);
        room.send({ t: "ready", cand: cands(w.slot), nat: { symmetric: false } });
        const st = await room.wait("start", 60000);
        if (!rooms.has(matched.url)) rooms.set(matched.url, { n: rooms.size + 1 });
        const R = rooms.get(matched.url);
        const slow = has("--slow") && R.n === 1;
        room.send({ t: "links", links: [0, 1, 2, 3].filter((k) => k !== w.slot).map((k) => ({ peer: k, direct: { ok: true, p50: slow && w.slot + k === 3 && Math.min(w.slot, k) === 0 ? 400 : 25 + k + w.slot, loss: 0 }, turn: { ok: true, p50: 450, loss: 0 } })) });
        let first = await room.wait(["route", "closed"], 30000);
        for (let k = 1; k < 3 && first.t !== "closed"; k++) { const r = await room.wait(["route", "closed"], 30000); if (r.t === "closed") first = r; }
        if (first.t !== "closed") { // the latency check runs when the 6 links are decided: give the last one a moment
            await new Promise((r) => setTimeout(r, 500));
            const cl = room.got.find((m) => m.t === "closed");
            if (cl) first = cl;
        }
        if (first.t === "closed") {
            // --slow: the room closed before the selector; the Hub puts this copy back in the queue with its time
            c.roomSent += room.sent;
            room.ws.close();
            const again = await hub.wait("requeued", 30000);
            c.status = `room ${first.reason} (worst ${first.worstMs} ms, cap ${first.capMs}) -> ${again.t} ${again.reason}, since kept ${again.since <= t1 + 1000}`;
            c.latency = true;
            hub.send({ t: "cancel" });
            await hub.wait("dropped", 10000);
            break;
        }
        if (w.slot === 0) room.send({ t: "fight", n: 1, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: st.mm.teams[s], character: 5 + s })) });
        else await room.wait("fight", 30000);
        await new Promise((r) => setTimeout(r, 300));
        room.send({ t: "result", n: 1, hash: "9f".repeat(16), r: { winnerTeam: 0, durationSec: 300, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: st.mm.teams[s], character: 5 + s, leftAtFrame: null })) },
            links: [0, 1, 2, 3].filter((k) => k !== w.slot).map((k) => ({ peer: k, route: "direct", p50: 30, loss: 0, secDirect: 300, secTurn: 0 })) });
        const done = await room.wait("fightDone", 90000);
        c.status = done.status;
        c.slot = w.slot;
        c.room = R.n;
        await new Promise((r) => setTimeout(r, 200));
        room.send({ t: "leave", why: 1 });
        c.roomSent += room.sent;
        break;
    }
    if (c.party && i % 2 === 0) hub.send({ t: "party", op: "leave" }); // leave the group (a quick rerun would find it still there)
    c.hubSent = hub.sent;
    await new Promise((r) => setTimeout(r, 300));
    hub.ws.close();
    return c;
}

const all = await Promise.all(Array.from({ length: N }, (_, i) => new Promise((r) => setTimeout(r, i * 60)).then(() => copy(i))));
for (const c of all) {
    console.log(`copy ${c.i}: ${c.status}${c.party ? " (group)" : ""}${c.room ? ` room ${c.room} slot ${c.slot}` : ""}  sent hub ${c.hubSent} room ${c.roomSent}  search->matched ${c.waitMs ?? "-"} ms${c.requeued.length ? `  requeued: ${c.requeued.join(", ")}` : ""}`);
}
const played = all.filter((c) => c.status === "ok");
const hubMsgs = all.reduce((t, c) => t + c.hubSent, 0), roomMsgs = all.reduce((t, c) => t + c.roomSent, 0);
console.log(`rooms played: ${new Set(played.map((c) => c.room)).size}; messages sent: hub ${hubMsgs} (${(hubMsgs / N).toFixed(1)} per copy), rooms ${roomMsgs} (${(roomMsgs / Math.max(1, played.length)).toFixed(1)} per copy that played)  (${Date.now() - T0} ms)`);
try {
    const r = await fetch(`${httpBase}/v1/hub/stats`);
    if (r.status === 200) console.log(`hub stats: ${JSON.stringify(await r.json())}`);
} catch { /* not enabled */ }
if (opt("--backend")) {
    try {
        const b = await (await fetch(`${opt("--backend")}/__stats`)).json();
        console.log(`backend: routes ${JSON.stringify(b.routes)}`);
        console.log(`backend: penalties ${JSON.stringify(b.penalties.map((p) => p.kind))}  matches ${JSON.stringify(b.matches.map((m) => `${m.mode}${m.casualKind ? "/" + m.casualKind : ""} winner ${m.winnerTeam} session ${m.sessionId ?? "-"} fight ${m.fightIndex ?? "-"}${m.exits?.length ? " exits " + m.exits.join("/") : ""}`))}`);
    } catch { /* */ }
}
const lat = all.filter((c) => c.latency).length;
const want = Math.floor((N - (decline >= 0 ? 1 : 0)) / 4) * 4 - (has("--slow") ? 4 : 0);
const ok = played.length === want && (!has("--slow") || lat === 4);
console.log(ok ? "RESULT mm ok" : `RESULT mm bad (${played.length}/${want} copies played ok, ${lat} back to the queue by latency)`);
process.exit(ok ? 0 : 2);
