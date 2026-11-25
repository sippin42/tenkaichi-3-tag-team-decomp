// LOCAL TEST ONLY: a stand-in for Cloudflare's credential API (POST /v1/turn/keys/<id>/credentials/generate-ice-servers)
// that answers in the documented shape but with credentials for a LOCAL coturn running in "use-auth-secret" (TURN REST)
// mode: username "<expiry>:probe", credential base64(HMAC-SHA1(static secret, username)).
//   node test/mock_turn_api.mjs <port> <turn-host> <static-secret> <fake-key-id> <fake-token>
import http from "node:http";
import { createHmac } from "node:crypto";

const [port, turnHost, secret, keyId, token] = process.argv.slice(2);
http.createServer((req, res) => {
    let body = "";
    req.on("data", (d) => (body += d));
    req.on("end", () => {
        const ok = req.method === "POST" && req.url === `/v1/turn/keys/${keyId}/credentials/generate-ice-servers` &&
            req.headers.authorization === `Bearer ${token}` && req.headers["content-type"] === "application/json";
        let ttl = 0;
        try { ttl = JSON.parse(body).ttl; } catch { /* bad */ }
        if (!ok || !Number.isInteger(ttl)) {
            res.writeHead(401, { "content-type": "application/json" });
            res.end(JSON.stringify({ error: "mock: bad request" }));
            return;
        }
        const username = `${Math.floor(Date.now() / 1000) + ttl}:probe`;
        const credential = createHmac("sha1", secret).update(username).digest("base64");
        res.writeHead(201, { "content-type": "application/json" });
        res.end(JSON.stringify({ iceServers: [
            { urls: [`stun:${turnHost}:3478`] },
            { urls: [`turn:${turnHost}:3478?transport=udp`, `turn:${turnHost}:3478?transport=tcp`, `turns:${turnHost}:5349?transport=tcp`], username, credential },
        ] }));
    });
}).listen(Number(port), "127.0.0.1", () => console.log(`mock TURN API on 127.0.0.1:${port}`));
