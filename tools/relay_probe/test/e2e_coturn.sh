#!/bin/bash
# LOCAL end-to-end test, NO Cloudflare account: runs inside ONE Docker container (node:22-slim) with
#   - coturn (a real TURN server, REST "use-auth-secret" mode, self-signed TLS) instead of turn.cloudflare.com,
#   - test/mock_turn_api.mjs instead of rtc.live.cloudflare.com (fake key ID / token),
#   - `wrangler dev --local` running worker.js (Durable Object included) with fake secrets,
# then the probe in loop mode (UDP, TCP, TLS) and in pair mode A + B with --direct.
# Usage (from the host):  docker run --rm --name bt3-p263-e2e -v <folder>:/src:ro node:22-slim bash /src/test/e2e_coturn.sh [seconds]
set -u
SECS=${1:-10}
export DEBIAN_FRONTEND=noninteractive WRANGLER_SEND_METRICS=false
apt-get update -qq >/dev/null && apt-get install -y -qq coturn openssl ca-certificates >/dev/null 2>&1 || { echo "apt failed"; exit 1; }
IP=$(hostname -I | awk '{print $1}')
echo "container IP $IP; coturn $(turnserver --version 2>/dev/null | head -1)"
openssl req -x509 -newkey rsa:2048 -nodes -keyout /tmp/k.pem -out /tmp/c.pem -days 1 -subj "/CN=localtest" >/dev/null 2>&1
turnserver -n --listening-ip="$IP" --relay-ip="$IP" --listening-port=3478 --tls-listening-port=5349 \
  --cert=/tmp/c.pem --pkey=/tmp/k.pem --use-auth-secret --static-auth-secret=localsecret --realm=probe.local \
  --no-cli --no-dtls --log-file=/tmp/turn.log --simple-log >/dev/null 2>&1 &
mkdir -p /work && cd /work && tar -C /src --exclude=node_modules --exclude=.wrangler -cf - . | tar -xf -
npm install --no-fund --no-audit >/dev/null 2>&1 || { echo "npm install failed"; exit 1; }
node test/mock_turn_api.mjs 9999 "$IP" localsecret fakeid faketoken >/tmp/mock.log 2>&1 &
npx --no-install wrangler dev --local --port 8787 --ip 127.0.0.1 --var TURN_API_BASE:http://127.0.0.1:9999 \
  TURN_KEY_ID:fakeid TURN_KEY_API_TOKEN:faketoken PROBE_KEY:fakeprobe >/tmp/wrangler.log 2>&1 &
READY=0
for i in $(seq 1 240); do node -e "fetch('http://127.0.0.1:8787/').then(()=>process.exit(0),()=>process.exit(1))" && { READY=1; break; }; sleep 1; done
if [ $READY = 0 ]; then echo "wrangler dev did not start:"; tail -40 /tmp/wrangler.log; exit 1; fi
echo "wrangler dev ready after ~${i}s"
P="node probe.mjs --worker http://127.0.0.1:8787 --key fakeprobe --stun $IP:3478 --insecure-tls --http-samples 5"
mkdir -p /out
echo "=== loop, all transports, ${SECS}s per rate"
$P --seconds "$SECS" --out /out/loop.json
echo "=== loop over TCP only (stream framing), 5 s"
$P --seconds 5 --transports tcp:3478 --rates 205 --out /out/loop_tcp.json | grep -E "hairpin|TURN"
echo "=== loop over TLS only, 5 s"
$P --seconds 5 --transports tls:5349 --rates 205 --out /out/loop_tls.json | grep -E "hairpin|TURN"
echo "=== pair A + B with --direct, ${SECS}s per rate"
$P --role B --room E2E01 --direct --seconds "$SECS" --out /out/pair_B.json >/out/pair_B.log 2>&1 &
$P --role A --room E2E01 --direct --seconds "$SECS" --out /out/pair_A.json
sleep 3
echo "--- B's log tail"; tail -6 /out/pair_B.log
echo "=== IPs or secrets in the JSON reports? (must print nothing)"
# (the "platform" line is skipped: a kernel version such as 6.6.87.1 looks like an address)
grep -v '"platform"' /out/*.json | grep -E -o '([0-9]{1,3}\.){3}[0-9]{1,3}|fakeprobe|faketoken|fakeid|localsecret'
cp /out/*.json /src_out/ 2>/dev/null || true
echo E2E_DONE
