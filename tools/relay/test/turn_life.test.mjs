// (part menus12, H) TURN credentials in long sessions: they always outlive the session that gave them (session end +
// 10 min), so the game never needs to renew them (one reservation per lobby, refreshed with the same login). These tests
// pin that rule: if someone makes sessions longer or credentials shorter, they fail.
import test from "node:test";
import assert from "node:assert/strict";
import { setup } from "./fakes.mjs";
import { LIMITS } from "../src/match.js";

test("TURN life: the welcome's credentials last the whole session + 10 min (a session never passes 4 h)", async () => {
    const h = setup();
    const w = await h.connect(true);
    await h.hello(w, 0);
    const t = w.last("welcome").turn;
    assert.ok(t && t.username, "the welcome has TURN credentials");
    await h.m.load();
    const end = h.m.s.sessionExpiresAt;
    assert.equal(end - h.c.t, LIMITS.SESSION_TTL_MS);
    assert.ok(t.expiresAt >= end + 600_000, "credentials end 10 min after the session at least");
    assert.ok(t.ttl <= 48 * 3600, "within the TURN API maximum");
});

test("TURN life: a renewal near the session's end still covers it (minimum 10 min), and is rate-limited", async () => {
    const h = setup();
    const w = await h.connect(true);
    await h.hello(w, 0);
    await h.m.load();
    const end = h.m.s.sessionExpiresAt;
    h.c.t = end - 60_000; // one minute before the hard close
    await h.msg(w, { t: "turn" });
    const r = w.last("turn");
    assert.equal(r.renewed, true);
    assert.ok(r.turn.expiresAt >= end + 600_000, "a late renewal still outlives the session");
    const calls = h.be.turnCalls;
    await h.msg(w, { t: "turn" });
    assert.equal(w.last("turn").renewed, false, "a second renewal within 10 min gets the same credentials");
    assert.equal(h.be.turnCalls, calls, "and does not call the TURN API");
});

test("TURN life: the session closes at its 4 h, before any credential it gave expires", async () => {
    const h = setup();
    const w = await h.connect(true);
    await h.hello(w, 0);
    const t = w.last("welcome").turn;
    await h.m.load();
    h.c.t = h.m.s.sessionExpiresAt;
    await h.m.alarm();
    await h.m.load();
    assert.ok(!h.m.s || h.m.s.phase === "closed", "the session is over (closed or already freed)");
    assert.ok(w.closed, "its copies were sent away");
    assert.ok(t.expiresAt > h.c.t, "the credentials were still valid when the session closed");
});
