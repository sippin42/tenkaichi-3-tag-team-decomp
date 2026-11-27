#!/bin/bash
# Awards (part G-T1): the table is what tt_tags.json gives, then port/src/bt3_tags.c against the backend's vectors.
#   port/tests/tags/run.sh <scratch dir> [vectors file]   (Linux: in the image bt3-port-local:jammy, from any folder)
# 1. port/tools/gen_tags_table.py --check (the committed table = the json; byte for byte, LF);
# 2. test_tags (64-bit, AddressSanitizer + UBSan) on port/tags/tt_tags_vectors.json; the Windows test (mingw) is built
#    too. (The game's own flags: the game build compiles bt3_tags.c with them, port/tools/undefined.py.)
cd "$(dirname "$0")/../../.." || exit 1
T=${1:?scratch dir}
mkdir -p "$T"
python3 port/tools/gen_tags_table.py --check || exit 1
S="port/tests/tags/test_tags.c port/src/bt3_tags_table.c"
V=${2:-port/tags/tt_tags_vectors.json}
gcc -std=gnu99 -g -O1 -Wall -Wextra -Wno-unused-parameter -Iport/include -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    $S -o "$T/test_tags" || { echo "LINUX BUILD FAILED"; exit 1; }
x86_64-w64-mingw32-gcc -std=gnu99 -O2 -Wall -Iport/include $S -o "$T/test_tags.exe" && echo "windows test built: $T/test_tags.exe" \
    || echo "WINDOWS BUILD FAILED"
"$T/test_tags" "$V"
