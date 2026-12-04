// (part puntos15; the owner 2026-12-04) The ranked points of each fight, to the game:
//  - "points" after a match ingest: each player's OWN pointsDelta / pointsAfter of that fight (the end menu shows them,
//    the online menu counts up / down to them). Sent with the fight's Zeni, to the same copies (the ones that declared
//    "zeni", still connected): a game without this part ignores the message (unknown types are skipped), so it needs no
//    capability of its own. Only ranked: quick / lobbies have no points.
//  - "points" with preview:true to the copy that SURRENDERS (leave why 3, ranked matchmaker room, the fight going on),
//    right before its socket is closed: what the backend says it will lose (POST /tagteam/ingest/surrender-preview,
//    the backend's own Elo function, nothing computed here). One call, short timeout, no retry; an older backend
//    (404) or none answering: nothing is sent (the game shows the real result when its profile catches up).
// Message: {t:"points", n, applied:true, delta, after} | {t:"points", n, applied:false, reason} |
//          {t:"points", n, preview:true, applied:true, delta, after, before}
import { CAPS } from "./cosmetics.js";
import { isInt } from "./util.js";

export const PREVIEW_TIMEOUT_MS = 2500;
const PTS_MAX = 100_000_000;
const REASON_RE = /^[a-z_]{1,32}$/;

// The message for one account out of the match ingest's answer; null = nothing to say (not ranked, a duplicate, the
// account not in it, numbers that make no sense).
export function pointsMessage(n, body, json, accountId) {
    if (!Number.isInteger(n) || body?.mode !== "ranked" || !json || typeof json !== "object" || !accountId) return null;
    if (json.status === "duplicate") return null; // (the backend's duplicate answer has no numbers: the first one said them)
    if (json.pointsApplied === false) {
        const reason = typeof json.skippedReason === "string" && REASON_RE.test(json.skippedReason) ? json.skippedReason : "skipped";
        return { t: "points", n, applied: false, reason };
    }
    if (json.pointsApplied !== true || !Array.isArray(json.players) || json.players.length > 8) return null;
    const mine = json.players.filter((p) => p && typeof p.accountId === "string" && p.accountId.toLowerCase() === accountId.toLowerCase());
    if (mine.length !== 1) return null;
    const { pointsDelta: delta, pointsAfter: after } = mine[0];
    if (!isInt(delta, -PTS_MAX, PTS_MAX) || !isInt(after, 0, PTS_MAX)) return null;
    return { t: "points", n, applied: true, delta, after };
}

// After a match ingest (called from Match.sendZeni): each connected copy with "zeni" gets its own line.
export function sendPoints(match, body, json) {
    const s = match.s, n = Number(/-(\d+)$/.exec(String(body?.matchId ?? ""))?.[1]);
    if (!s || !Number.isInteger(n)) return;
    for (let k = 0; k < 4; k++) {
        const p = s.players[k];
        if (!p?.accountId || p.left || !p.caps?.includes(CAPS.ZENI)) continue;
        const msg = pointsMessage(match.gameNOf(n), body, json, p.accountId);
        if (msg) match.sendSlot(k, msg);
    }
}

// The backend's answer to the preview, checked; null = nothing to send.
export function previewMessage(n, json, accountId) {
    if (!Number.isInteger(n) || !json || typeof json !== "object" || json.applied !== true) return null;
    if (typeof json.accountId !== "string" || json.accountId.toLowerCase() !== String(accountId).toLowerCase()) return null;
    const { pointsDelta: delta, pointsAfter: after, pointsBefore: before } = json;
    if (!isInt(delta, -PTS_MAX, PTS_MAX) || !isInt(after, 0, PTS_MAX) || !isInt(before, 0, PTS_MAX) || before + delta !== after) return null;
    return { t: "points", n, preview: true, applied: true, delta, after, before };
}

// leave why 3 (called from Match.onLeave, before the socket is closed): the surrendering copy's preview. `call` is the
// backend's POST (backend.js previewSurrender).
export async function sendSurrenderPreview(match, ws, slot, call) {
    const s = match.s, f = s?.fight, me = s?.players?.[slot];
    if (!s?.mm || s.mm.mode !== "ranked" || !f || f.done || !f.surrendered?.[slot]) return;
    if (!me?.accountId || !me.caps?.includes(CAPS.ZENI) || !Array.isArray(f.players)) return;
    const players = f.players.map((p) => ({ accountId: s.players[p.slot]?.accountId, team: p.team }));
    if (players.some((p) => typeof p.accountId !== "string" || !/^[0-9a-f]{24}$/i.test(p.accountId))) return;
    const body = { mode: "ranked", accountId: me.accountId, players };
    if (s.mm.backendMm) { body.sessionId = s.mm.ref; body.fightIndex = f.n; }
    let r;
    try { r = await call(match.env, body, match.fetchFn, PREVIEW_TIMEOUT_MS); } catch { return; }
    const msg = r?.ok ? previewMessage(match.gameN(f.n), r.json, me.accountId) : null;
    if (msg) match.send(ws, msg);
}
