// (part chat13) The players' chat of a session (PROTOCOL.md section 20): channels, who writes / reads, its own caps (never a
// disconnection), the mask of the grave words from the backend's list, and the lines attached to a player's report.
// No network: fakes.mjs.
import test from "node:test";
import assert from "node:assert/strict";
import { setup } from "./fakes.mjs";
import { LIMITS } from "../src/match.js";
import { CHAT_LIMITS, chatRate, cleanLine, compileSevere, maskLine } from "../src/chat.js";

const all = (ws, t = "chat") => ws.sent.filter((x) => x.t === t);
const say = (h, ws, ch, text) => h.m.webSocketMessage(ws, JSON.stringify({ t: "chat", ch, text }));
const fight = (n = 1) => ({ t: "fight", n, map: 3, players: [0, 1, 2, 3].map((s) => ({ slot: s, team: s < 2 ? 0 : 1, character: 5 + s })) });
const SEVERE = ["badword", "slurx"]; // stand-ins for the backend's list (the real words are the backend's data)

test("chat: 'all' reaches the 4 players (the writer too: his 'sent'), with the place and the nick; nothing to the backend", async () => {
    const h = setup();
    const ws = await h.four();
    await say(h, ws[1], "all", "  hola   che  ¿todo bien? ñandú ");
    for (const k of [0, 1, 2, 3]) {
        assert.deepEqual(ws[k].last("chat"), { t: "chat", from: 1, nick: "P1", ch: "all", text: "hola che ¿todo bien? ñandú" });
    }
    await h.advance(60_000);
    assert.equal(h.be.ingest.length, 0);
});

test("chat: 'team' only to the writer's team (the fight's teams, the leader's teams before it, a matchmaker room's)", async () => {
    const h = setup();
    const ws = await h.four();
    // the 4-player code lobby's start configuration without teams, no room message: not known yet
    await say(h, ws[0], "team", "vamos");
    assert.equal(ws[0].last("chatNo").code, "no_team");
    h.m.s.host.cfg.teams = "ABAB";
    await h.advance(2000);
    await say(h, ws[0], "team", "vamos");
    assert.equal(ws[2].last("chat")?.text, "vamos");
    assert.equal(ws[1].last("chat"), undefined);
    assert.equal(ws[3].last("chat"), undefined);
    assert.equal(ws[0].last("chat").ch, "team");
    await h.msg(ws[0], fight(1)); // the fight says 0,1 vs 2,3
    await h.advance(2000);
    await say(h, ws[3], "team", "dale");
    assert.equal(ws[2].last("chat").text, "dale");
    assert.equal(ws[1].last("chat"), undefined);
});

test("chat: the caps drop the excess with 'wait' and never close the connection; the general cap is not touched", async () => {
    const h = setup();
    const ws = await h.four();
    await say(h, ws[2], "all", "uno");
    await say(h, ws[2], "all", "dos");
    const no = ws[2].last("chatNo");
    assert.equal(no.code, "wait");
    assert.ok(no.retryInMs > 0 && no.retryInMs <= 1000);
    assert.equal(all(ws[0]).length, 1, "the second one was dropped");
    for (let i = 0; i < 6; i++) { await h.advance(1000); await say(h, ws[2], "all", `l${i}`); }
    assert.equal(all(ws[0]).length, 5, "at most 5 in 10 s");
    assert.equal(ws[2].last("chatNo").code, "wait");
    // a flood (a modified client): no disconnection, no more answers past QUIET_AFTER, and other messages still work
    for (let i = 0; i < 40; i++) await say(h, ws[2], "all", "spam");
    assert.ok(!ws[2].closed, "never disconnected for chatting");
    assert.ok(all(ws[2], "chatNo").length <= CHAT_LIMITS.QUIET_AFTER + 2);
    await h.advance(11_000);
    await say(h, ws[2], "all", "ya");
    assert.equal(ws[0].last("chat").text, "ya");
    assert.ok(!ws[2].closed);
});

test("chat: bad lines are refused without closing; 100 characters at most; control and direction characters are dropped", async () => {
    const h = setup();
    const ws = await h.four();
    await say(h, ws[0], "everyone", "x");
    assert.equal(ws[0].last("chatNo").code, "bad_chat");
    await say(h, ws[0], "all", "   ");
    assert.equal(ws[0].last("chatNo").code, "bad_chat");
    await say(h, ws[0], "all", "a".repeat(101));
    assert.equal(ws[0].last("chatNo").code, "bad_chat");
    await say(h, ws[0], "all", "é".repeat(100));
    assert.equal(ws[1].last("chat").text, "é".repeat(100), "100 characters (not bytes)");
    await h.advance(1500);
    await say(h, ws[0], "all", "a‮b\u0007c​d\nz");
    assert.equal(ws[1].last("chat").text, "a b c d z");
    await h.m.webSocketMessage(ws[0], '{"t":"chat",' + '"x":1,'.repeat(300) + '"ch":"all","text":"y"}');
    assert.equal(ws[0].last("chatNo").code, "bad_chat", "a message over 1 KB");
    await h.m.webSocketMessage(ws[0], '{"t":"chat",oops');
    assert.equal(ws[0].last("chatNo").code, "bad_chat");
    assert.ok(!ws[0].closed);
    assert.equal(cleanLine(42), null);
});

test("chat: spectators read 'all' only and cannot write; the watching leader neither; a quick room's guest only reads", async () => {
    const s = setup();
    const w = [await s.connect(true)];
    await s.hello(w[0], 0);
    for (let i = 1; i < 5; i++) { w.push(await s.connect(false, `203.0.113.${30 + i}`)); await s.hello(w[i], i); }
    const spec = w.find((x) => x.last("welcome")?.slot >= LIMITS.PLAY_PLACES);
    await s.msg(spec, { t: "chat", ch: "all", text: "hola" });
    assert.equal(spec.last("chatNo").code, "readonly");
    s.m.s.room = { t: "AABB", f: "----" };
    await s.msg(w[0], { t: "chat", ch: "all", text: "bienvenidos" });
    assert.equal(spec.last("chat").text, "bienvenidos", "spectators read 'all'");
    await s.advance(1500);
    await s.msg(w[0], { t: "chat", ch: "team", text: "secreto" });
    assert.notEqual(spec.last("chat").text, "secreto", "never the team channel");
    assert.equal(w[1].last("chat").text, "secreto");
    // the leader moved to a spectator's place: read only
    s.m.s.lead = spec.last("welcome").slot;
    s.m.s.players[0].slot = 0;
    const lead = spec; // (the spectator's place is now the leader's)
    await s.msg(lead, { t: "chat", ch: "all", text: "soy el lider" });
    assert.equal(lead.last("chatNo").code, "readonly");
    // a guest in a quick room: reads, cannot write
    const g = setup();
    const ws = await g.four();
    g.m.s.mm = { mode: "quick", teams: [0, 0, 1, 1], slots: [] };
    g.m.s.players[3].guest = true;
    await g.msg(ws[3], { t: "chat", ch: "all", text: "hola" });
    assert.equal(ws[3].last("chatNo").code, "readonly");
    await g.msg(ws[0], { t: "chat", ch: "all", text: "hola invitado" });
    assert.equal(ws[3].last("chat").text, "hola invitado");
    // a code lobby's guest writes
    const c = setup();
    const cw = await c.four();
    c.m.s.players[2].guest = true; c.m.s.players[2].accountId = null;
    await c.msg(cw[2], { t: "chat", ch: "all", text: "soy invitado" });
    assert.equal(cw[0].last("chat").text, "soy invitado");
});

test("chat: the backend's grave words become *** (inside a word, disguised, spaced out), not across words; common swearing passes", async () => {
    const h = setup();
    h.be.chatFilter = SEVERE;
    const ws = await h.four();
    await say(h, ws[0], "all", "sos un B4DW0RD jaja");
    assert.equal(ws[1].last("chat").text, "sos un *** jaja");
    await h.advance(1500);
    await say(h, ws[0], "all", "re badwordsss, s l u r x y listo");
    assert.equal(ws[1].last("chat").text, "re *** *** y listo");
    await h.advance(1500);
    await say(h, ws[0], "all", "bad word, sl urx, puta madre");
    assert.equal(ws[1].last("chat").text, "bad word, sl urx, puta madre", "not across words; the moderate list is never covered");
    assert.equal(h.be.chatFilterCalls, 1, "one call for the list (cached)");
    // pure functions
    const res = compileSevere(["badword", "Nope!", "ab", 7]);
    assert.equal(res.length, 1, "only words of 3..32 letters a-z");
    assert.equal(maskLine("bááádwórd", res).text, "***", "accents and repeated letters");
    assert.equal(maskLine("nada", []).text, "nada");
});

test("chat: without the list (an older backend, or it is down) lines pass unmasked and the list is asked again later, not per line", async () => {
    const h = setup();
    const ws = await h.four();
    await say(h, ws[0], "all", "badword");
    assert.equal(ws[1].last("chat").text, "badword");
    await h.advance(1500);
    await say(h, ws[0], "all", "otra");
    assert.equal(h.be.chatFilterCalls, 1, "a failure is not asked again within 60 s");
    h.be.chatFilter = SEVERE;
    await h.advance(61_000);
    await say(h, ws[0], "all", "badword");
    assert.equal(ws[1].last("chat").text, "***");
    assert.equal(h.be.chatFilterCalls, 2);
});

test("chat: a report carries the reported one's last lines the reporter could read (as written), the session's close deletes them", async () => {
    const h = setup();
    h.be.chatFilter = SEVERE;
    const ws = await h.four();
    await h.msg(ws[0], fight(1));
    const lines = ["uno", "dos badword", "tres", "cuatro", "cinco", "seis"];
    for (const l of lines) { await say(h, ws[3], "all", l); await h.advance(2100); }
    await say(h, ws[3], "team", "secreto del equipo");
    await h.advance(2100);
    await h.msg(ws[0], { t: "report", slot: 3, why: "toxic" });
    assert.equal(ws[0].last("reportAck").ok, true);
    await h.advance(1);
    const rep = h.be.ingest.find((x) => x.path === "/tagteam/ingest/report" && x.body.source === "player");
    assert.deepEqual(rep.body.chat.map((x) => x.text), ["dos badword", "tres", "cuatro", "cinco", "seis"], "the last 5, as written, no team line of the other team");
    assert.ok(rep.body.chat.every((x) => x.ch === "all" && /^\d{4}-\d{2}-\d{2}T/.test(x.at)));
    // his partner sees the team line
    await h.msg(ws[2], { t: "report", slot: 3, why: "other" });
    await h.advance(1);
    const rep2 = h.be.ingest.filter((x) => x.path === "/tagteam/ingest/report" && x.body.source === "player")[1];
    assert.equal(rep2.body.chat.at(-1).text, "secreto del equipo");
    // somebody who never wrote: no chat field
    await h.msg(ws[0], { t: "report", slot: 1, why: "cheat" });
    await h.advance(1);
    const rep3 = h.be.ingest.filter((x) => x.path === "/tagteam/ingest/report" && x.body.source === "player")[2];
    assert.equal(rep3.body.chat, undefined);
    // the lines are gone with the session
    assert.ok((await h.ctx.storage.list({ prefix: "chat:" })).size > 0);
    await h.msg(ws[0], { t: "close" });
    assert.equal((await h.ctx.storage.list({ prefix: "chat:" })).size, 0);
});

test("chat: the rate function", () => {
    const st = {};
    assert.equal(chatRate(st, 0), 0);
    assert.equal(chatRate(st, 500), 500);
    for (let t = 1000; t <= 4000; t += 1000) assert.equal(chatRate(st, t), 0);
    assert.equal(chatRate(st, 5000), 5000, "the 6th waits for the oldest to leave the 10 s");
    assert.equal(chatRate(st, 10_000), 0);
});
