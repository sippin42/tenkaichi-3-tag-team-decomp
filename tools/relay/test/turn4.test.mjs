// (part turn4, D4) A link the copies move from direct to TURN in the middle of a fight: its route is TURN from then on,
// so the next fight's live.route says "mixed" (the owner's decision: "mixed" when some links are direct and some TURN).
import test from "node:test";
import assert from "node:assert/strict";
import { setup } from "./fakes.mjs";

const result = (n) => ({
    t: "result", n, hash: "9f".repeat(16),
    r: { winnerTeam: 0, durationSec: 180, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s, leftAtFrame: null })) },
});
const fight = (n) => ({ t: "fight", n, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s })) });
const linksOk = (me) => ({ t: "links", links: [0, 1, 2, 3].filter((k) => k !== me).map((k) => ({ peer: k, direct: { ok: true, p50: 30, loss: 0 }, turn: { ok: true, p50: 90, loss: 0 } })) });
// copies 0 and 1 moved their link to TURN after 100 s of the fight (direct way gone): route "turn", 1 switch
const stats = (me) => [0, 1, 2, 3].filter((k) => k !== me).map((k) => {
    const sw = (me === 0 && k === 1) || (me === 1 && k === 0);
    return { peer: k, route: sw ? "turn" : "direct", p50: sw ? 90 : 30, p90: 40, loss: 0, secDirect: sw ? 100 : 180, secTurn: sw ? 80 : 0, switches: sw ? 1 : 0 };
});

test("a link moved to TURN in a fight: its link-quality is by time on each route; the next fight's live.route is mixed", async () => {
    const h = setup({ LIVE_ROUTE_MIXED: "1" });
    const ws = await h.four();
    for (let i = 0; i < 4; i++) await h.msg(ws[i], linksOk(i));
    await h.msg(ws[0], fight(1));
    await h.advance(1);
    for (let i = 0; i < 4; i++) await h.msg(ws[i], { ...result(1), links: stats(i) });
    assert.equal(ws[0].last("fightDone").status, "ok");
    await h.advance(1);
    const live1 = h.be.ingest.filter((x) => x.path === "/tagteam/ingest/live" && x.body.state === "started");
    assert.equal(live1[0].body.route, "direct", "fight 1 began with the 6 links direct");
    const lq = h.be.ingest.filter((x) => x.path === "/tagteam/ingest/link-quality").map((x) => x.body);
    assert.equal(lq.length, 6);
    assert.equal(lq.filter((x) => x.route === "direct").length, 6, "link 0-1 was direct most of fight 1 (100 s against 80 s)");
    await h.msg(ws[0], fight(2));
    await h.advance(1);
    const live2 = h.be.ingest.filter((x) => x.path === "/tagteam/ingest/live" && x.body.state === "started");
    assert.equal(live2.length, 2);
    assert.equal(live2[1].body.route, "mixed", "link 0-1 is TURN now, the other 5 direct");
});

test("without LIVE_ROUTE_MIXED the mixed session says turn (as before)", async () => {
    const h = setup({ LIVE_ROUTE_MIXED: "0" });
    const ws = await h.four();
    for (let i = 0; i < 4; i++) await h.msg(ws[i], linksOk(i));
    await h.msg(ws[0], fight(1));
    await h.advance(1);
    for (let i = 0; i < 4; i++) await h.msg(ws[i], { ...result(1), links: stats(i) });
    await h.msg(ws[0], fight(2));
    await h.advance(1);
    const live = h.be.ingest.filter((x) => x.path === "/tagteam/ingest/live" && x.body.state === "started");
    assert.equal(live[1].body.route, "turn");
});
