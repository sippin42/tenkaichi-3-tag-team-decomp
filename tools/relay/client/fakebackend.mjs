#!/usr/bin/env node
// Part W1: a FAKE BTLeague backend for local end-to-end runs of the matchmaker (wrangler dev --local + client/simmm.mjs).
// It speaks the routes the Worker calls, with the matchmaker contract proposed to B1 (PROTOCOL.md section 10):
//   GET  /tagteam/public/status
//   POST /tagteam/ingest/verify-session      token "tok-<n>" -> account n (synthetic ids), nick "sim<n>"
//   POST /tagteam/ingest/mm/profile          points 1000 + 37 * n (or --points a,b,c...), accept-miss cooldown rule,
//                                            the shape of bto-back B8 (recentOpponents / recentMates, empty here)
//   POST /tagteam/ingest/friends/invite-check  (W1b) nick "sim<n>" -> account n, nothing blocked
//   GET  /tagteam/ingest/mm/config           {matchmaking:{}} = the Worker's defaults (or --no-mm: 404 = old backend)
//   POST /tagteam/ingest/penalty | match | live | link-quality | report   recorded, 200
//   GET  /__stats                            what it received (counts per route, penalties), for the simulator
// Only 127.0.0.1. Synthetic key: --key (default "fake-ingest-key-w1-0001"). Nothing is written to disk.
//   node client/fakebackend.mjs --port 8790 [--key K] [--no-mm] [--points 1000,1200,...]

import http from "node:http";

const args = process.argv.slice(2);
const opt = (k, d) => { const i = args.indexOf(k); return i >= 0 ? args[i + 1] : d; };
const port = Number(opt("--port", "8790"));
const KEY = opt("--key", "fake-ingest-key-w1-0001");
const noMm = args.includes("--no-mm");
const pointsList = (opt("--points", "") || "").split(",").filter(Boolean).map(Number);
const acc = (n) => "cc" + n.toString(16).padStart(4, "0") + "0".repeat(18);
const numOf = (a) => Number.parseInt(a.slice(2, 6), 16);
const stats = { routes: {}, penalties: [], matches: [] };

function send(res, status, body) {
    res.writeHead(status, { "content-type": "application/json" });
    res.end(JSON.stringify(body));
}

const server = http.createServer((req, res) => {
    let raw = "";
    req.on("data", (c) => { raw += c; });
    req.on("end", () => {
        const u = new URL(req.url, "http://127.0.0.1");
        const path = u.pathname;
        stats.routes[path] = (stats.routes[path] ?? 0) + 1;
        let body = null;
        try { body = raw ? JSON.parse(raw) : null; } catch { return send(res, 400, { statusCode: 400 }); }
        if (path === "/__stats") return send(res, 200, stats);
        if (path === "/tagteam/public/status") return send(res, 200, { enabled: true, maintenance: false, maintenanceMessage: "", minGameVersion: "0.1.0", turnOnly: false, serverTime: new Date().toISOString() });
        if (req.headers["x-tagteam-key"] !== KEY) return send(res, 401, { message: "Clave de ingesta inválida", statusCode: 401 });
        if (path === "/tagteam/ingest/verify-session") {
            const m = /^tok-(\d{1,4})-[a-z0-9]{10,}$/.exec(String(body?.accessToken ?? ""));
            if (!m) return send(res, 401, { message: "Sesión inválida o revocada", statusCode: 401 });
            const n = Number(m[1]);
            return send(res, 200, { accountId: acc(n), nick: `sim${n}`, banned: false, dev: false });
        }
        if (path.startsWith("/tagteam/ingest/mm/") && noMm) return send(res, 404, { statusCode: 404, message: `Cannot ${req.method} ${path}` });
        if (path === "/tagteam/ingest/mm/config") return send(res, 200, { matchmaking: {} });
        if (path === "/tagteam/ingest/mm/profile") {
            const now = Date.now();
            return send(res, 200, { accounts: (body?.accounts ?? []).map((a) => {
                const n = numOf(a);
                const misses = stats.penalties.filter((p) => p.accountId === a && p.kind === "accept_miss" && now - p.at < 15 * 60_000);
                return { accountId: a, ok: true, nick: `sim${n}`, points: pointsList[n] ?? 1000 + 37 * n, rank: null, rankedPlayedSeason: 0, banned: false, dev: false, recentOpponents: [], recentMates: [],
                    cooldownUntil: misses.length >= 3 ? new Date(misses[misses.length - 1].at + 5 * 60_000).toISOString() : null };
            }) });
        }
        if (path === "/tagteam/ingest/friends/invite-check") { // W1b: nick "sim<n>" = account n; nothing blocked
            const m = /^sim(\d{1,4})$/i.exec(String(body?.nick ?? ""));
            if (!m) return send(res, 200, { ok: false });
            return send(res, 200, { ok: true, accountId: acc(Number(m[1])), nick: `sim${Number(m[1])}`, friends: false, blocked: false });
        }
        if (path === "/tagteam/ingest/penalty") {
            if (!stats.penalties.some((p) => p.idemKey === body?.idemKey)) stats.penalties.push({ ...body, at: Date.now() });
            return send(res, 200, { ok: true, applied: true });
        }
        if (path === "/tagteam/ingest/match") {
            stats.matches.push({ matchId: body?.matchId, mode: body?.mode, casualKind: body?.casualKind, winnerTeam: body?.winnerTeam, sessionId: body?.sessionId, fightIndex: body?.fightIndex, exits: (body?.players ?? []).map((p) => p.exit).filter(Boolean) });
            return send(res, 200, { status: "applied", matchId: body?.matchId, pointsApplied: body?.mode === "ranked", players: [] });
        }
        if (path.startsWith("/tagteam/ingest/")) return send(res, 200, { ok: true });
        return send(res, 404, { statusCode: 404 });
    });
});
server.listen(port, "127.0.0.1", () => console.log(`fake backend on http://127.0.0.1:${port}${noMm ? " (no matchmaker routes)" : ""}`));
