#!/bin/bash
# Shop client tests (parts T1, T2, G4): builds test_shop.c with the game's own modules and runs it.
#   port/tests/shop/run.sh <scratch dir> [folder of card PNGs]        (Linux: in the image bt3-port-local:jammy)
# Linux: gcc with AddressSanitizer + UndefinedBehaviorSanitizer (leaks too), the local server (server.py, 127.0.0.1)
# for the HTTP part, then the "connection refused" part. Also builds the Windows test (mingw) into <scratch>/win: run it
# there natively (test_shop.exe port/tests/shop <scratch> <port> [cards]) with server.py on the host.
# Data: vectors.txt / blobs.json, made by make_data.mjs (node, with the backend's tt-asset-crypto.ts).
cd "$(dirname "$0")/../../.." || exit 1
T=${1:?scratch dir}; CARDS=${2:-}
mkdir -p "$T/blobs" "$T/win"
rm -rf "$T/cache" "$T/cache2" "$T/cache3" "$T"/blobs/*
G=port/src/gs
SRC="port/tests/shop/test_shop.c $G/json_lite.c $G/net_http.c $G/tt_gcm.c $G/tt_asset.c $G/online_cache.c $G/tbo_card.c $G/update_sign.c /tmp/shopstub/net_login_stub_for_tests.c"
# (the token's default source is gs/net_login.c; the test sets its own, so a stub stands in for the real one)
mkdir -p /tmp/shopstub
cat > /tmp/shopstub/net_login_stub_for_tests.c <<'EOF'
#include <stddef.h>
int Port_Login_GetAccessToken(char *out, size_t size, int timeoutMs, char *why, size_t whySize) {
    (void)timeoutMs, (void)whySize;
    if (size) out[0] = 0;
    if (whySize) why[0] = 0;
    return 0;
}
EOF
I=$(dirname "$(find /opt/sdl3-mingw -name SDL.h -path '*x86_64*' | head -1)")/..
gcc -std=gnu99 -g -O1 -Wall -Wextra -DTT_GCM_SEAL -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer \
    $SRC -lSDL3 -o "$T/test_shop" || { echo "LINUX BUILD FAILED"; exit 1; }
x86_64-w64-mingw32-gcc -std=gnu99 -O2 -Wall -DTT_GCM_SEAL -I"$I" $SRC -L"$I/../lib" -lSDL3 -lwinhttp -o "$T/win/test_shop.exe" || echo "WINDOWS BUILD FAILED"
cp "$I/../bin/SDL3.dll" "$T/win/" 2>/dev/null
PORT=18761
python3 port/tests/shop/server.py $PORT "$T/blobs" > "$T/server.log" 2>&1 &
SP=$!
sleep 1
export ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1
"$T/test_shop" port/tests/shop "$T" $PORT $CARDS; rc=$?
kill $SP 2>/dev/null
"$T/test_shop" port/tests/shop "$T" refused:18799 > "$T/refused.txt" 2>&1; rc2=$?
grep -E "connection refused|FAILED|ms$|GOOD" "$T/refused.txt"
echo "linux: main $rc, refused $rc2"
[ $rc -eq 0 ] && [ $rc2 -eq 0 ]
