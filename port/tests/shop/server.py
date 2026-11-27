#!/usr/bin/env python3
"""Shop client tests (part T1): a small local HTTP server that plays the backend and R2 badly on purpose, for test_shop.c.
   python3 port/tests/shop/server.py <port> <blob folder>
Only 127.0.0.1; no real service is ever called. Routes (all under /tagteam/):
  ok                 200 JSON {"ok":true,"method":..,"auth":"yes"/"no","len":<body length>} (any method)
  need2              200 only with "Authorization: Bearer tok-two", else 401 (the token renewal)
  r429?k=&n=         the first n calls of key k: 429 Retry-After: 1, then 200
  asleep?k=&n=       the first n calls: 503 with an HTML page (a sleeping service), then 200
  maint              503 with the backend's JSON {"statusCode":503,"code":"maintenance"} (awake: not waited for)
  slow?ms=           waits, then 200
  big?n=             200 with n bytes and their Content-Length
  bigclose?n=        200 with n bytes, no Content-Length (the end = the connection closed)
  cut                Content-Length 1000, 100 bytes sent, connection closed
  redirect           302 to /tagteam/ok
  drop?k=            counts the call, closes the connection without an answer
  count?k=           {"count": calls of drop / r429 / asleep with key k}
  files/c/<hash>     the file <blob folder>/<hash>; ?bad=1: 403 {"code":"bad_signature"}; ?extra=1: 10 bytes more
  error409           409 {"statusCode":409,"code":"price_changed","price":120}
  quit               stops the server
"""
import json as _json, os, sys, threading, time

class json:  # (compact, as the backend writes it: {"a":1})
    @staticmethod
    def dumps(o):
        return _json.dumps(o, separators=(",", ":"))
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

PORT, BLOBS = int(sys.argv[1]), sys.argv[2]
counts, lock = {}, threading.Lock()

def bump(k):
    with lock:
        counts[k] = counts.get(k, 0) + 1
        return counts[k]

class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def send(self, code, body=b"", ctype="application/json", extra=None, length=True):
        if isinstance(body, str):
            body = body.encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        if length:
            self.send_header("Content-Length", str(len(body)))
        else:
            self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)
        if not length:
            self.close_connection = True

    def handle_any(self):
        u = urlparse(self.path)
        q = {k: v[0] for k, v in parse_qs(u.query).items()}
        n = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(n) if n else b""
        p = u.path
        auth = self.headers.get("Authorization") or ""
        if not p.startswith("/tagteam/"):
            return self.send(404, '{"statusCode":404}')
        p = p[len("/tagteam/"):]
        if p == "ok":
            return self.send(200, json.dumps({"ok": True, "method": self.command, "auth": "yes" if auth else "no", "len": len(body)}))
        if p == "need2":
            if auth == "Bearer tok-two":
                return self.send(200, '{"ok":true}')
            return self.send(401, '{"statusCode":401,"message":"Unauthorized"}')
        if p in ("r429", "asleep"):
            c = bump(q.get("k", ""))
            if c <= int(q.get("n", "1")):
                if p == "r429":
                    return self.send(429, '{"statusCode":429}', extra={"Retry-After": "1"})
                return self.send(503, "<html><body>Service is waking up</body></html>", ctype="text/html")
            return self.send(200, json.dumps({"ok": True, "calls": c}))
        if p == "maint":
            return self.send(503, '{"statusCode":503,"code":"maintenance","message":"down"}')
        if p == "slow":
            time.sleep(int(q.get("ms", "1000")) / 1000.0)
            return self.send(200, '{"ok":true}')
        if p == "big":
            return self.send(200, b"a" * int(q.get("n", "10")), ctype="application/octet-stream")
        if p == "bigclose":
            return self.send(200, b"b" * int(q.get("n", "10")), ctype="application/octet-stream", length=False)
        if p == "cut":
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", "1000")
            self.end_headers()
            self.wfile.write(b"c" * 100)
            self.wfile.flush()
            self.close_connection = True
            return
        if p == "redirect":
            return self.send(302, "", extra={"Location": "/tagteam/ok"})
        if p == "drop":
            bump(q.get("k", ""))
            self.close_connection = True
            return
        if p == "count":
            with lock:
                return self.send(200, json.dumps({"count": counts.get(q.get("k", ""), 0)}))
        if p == "error409":
            return self.send(409, '{"statusCode":409,"error":"Conflict","code":"price_changed","price":120}')
        if p.startswith("files/c/"):
            h = p[len("files/c/"):]
            if auth:
                return self.send(400, '{"statusCode":400,"code":"token_sent"}')
            if q.get("bad"):
                return self.send(403, '{"statusCode":403,"code":"bad_signature"}')
            if len(h) != 64 or any(c not in "0123456789abcdef" for c in h):
                return self.send(400, '{"statusCode":400}')
            path = os.path.join(BLOBS, h)
            if not os.path.isfile(path):
                return self.send(404, '{"statusCode":404}')
            data = open(path, "rb").read()
            if q.get("extra"):
                data += b"\0" * 10
            return self.send(200, data, ctype="application/octet-stream")
        if p == "quit":
            self.send(200, '{"ok":true}')
            threading.Thread(target=srv.shutdown).start()
            return
        return self.send(404, '{"statusCode":404}')

    do_GET = do_POST = do_PUT = do_DELETE = handle_any

srv = ThreadingHTTPServer(("127.0.0.1", PORT), H)
srv.daemon_threads = True
print(f"server: 127.0.0.1:{PORT}", flush=True)
srv.serve_forever()
