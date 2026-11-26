#!/usr/bin/env node
// Gets ONE Tag Team access token of a test account through the backend's device flow (TAGTEAM_API.md, "Flujo de
// dispositivo"), the same way the game will: for the smoke test of a deployed Worker (client/sim4.mjs --tokens).
//   node client/token.mjs --api https://<backend>
// It prints the code and the link on the screen (stderr); you open the link, sign in with the test account and
// approve; the access token (valid 10 minutes) is the only thing written to stdout. Nothing is saved anywhere.
// The refresh token is not printed: the session simply expires on its own (or revoke it from the admin panel).

const args = process.argv.slice(2);
const opt = (k, d) => { const i = args.indexOf(k); return i >= 0 ? args[i + 1] : d; };
const api = String(opt("--api", "")).replace(/\/+$/, "");
if (!/^https?:\/\//.test(api)) { console.error("usage: node client/token.mjs --api https://<backend>"); process.exit(1); }

const post = async (path, body) => {
    const r = await fetch(api + path, { method: "POST", headers: { "content-type": "application/json" }, body: JSON.stringify(body) });
    let j = null;
    try { j = await r.json(); } catch { /* */ }
    if (r.status !== 200 && r.status !== 201) throw new Error(`${path}: HTTP ${r.status} ${JSON.stringify(j)?.slice(0, 200)}`);
    return j;
};

const start = await post("/tagteam/auth/device/start", {});
console.error(`Code: ${start.userCode}`);
console.error(`Open: ${start.verificationUrl}`);
console.error("Sign in there with the test account and approve. Waiting...");
let interval = start.interval ?? 5;
const until = Date.now() + (start.expiresIn ?? 600) * 1000;
while (Date.now() < until) {
    await new Promise((r) => setTimeout(r, interval * 1000));
    const p = await post("/tagteam/auth/device/poll", { deviceCode: start.deviceCode });
    if (p.status === "pending") continue;
    if (p.status === "slow_down") { interval = p.interval ?? interval + 5; continue; }
    if (p.status === "approved") {
        console.error(`Approved: ${p.nick} (token valid ${p.accessTokenExpiresIn} s)`);
        process.stdout.write(p.accessToken + "\n");
        process.exit(0);
    }
    console.error(`Device flow ended: ${p.status}`);
    process.exit(2);
}
console.error("The code expired.");
process.exit(2);
