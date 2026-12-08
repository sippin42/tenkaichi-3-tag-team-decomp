#!/bin/sh
# (part rachajuego13) "Only the latest version plays online": every published version raises PORT_RELEASE
# (port/src/port_release.h), the number the game tells the online service (<R/10000>.<R/100%100>.<R%100>, e.g. 140 = 0.1.40,
# 10000 = 1.0.0; part rc100) and the one
# the owner sets as the panel's minimum (minGameVersion). This check refuses to make a release when that number did not
# change:
#   port/release/check_release.sh <tag> [<tags already published, one per line, from a file; - = stdin>]
#   port/release/check_release.sh <tag> --artifacts <folder>      (after the build and the signing: the release's files)
#   - the tag must name this source's PORT_RELEASE: v0.1.40 or v0.1.40.<n> for 140, v1.0.0 or v1.0.0.<n> for 10000;
#   - no OTHER tag may have the same number already (v0.1.40, v0.1.40.<n>): a second release of 0.1.40 would be let in by
#     the panel's minimum together with the first one, and the two programs differ.
# Exit 0 = good; 1 = refused (the reason on stderr). The release workflow runs it for a tag v* before building.
set -e
cd "$(dirname "$0")/../.."
TAG=$1
NAME=$(sed -n 's/^#define PORT_GAME_NAME "\([A-Za-z0-9_-]*\)".*/\1/p' port/src/port_release.h | head -1)
[ -n "$NAME" ] || { echo "check_release: no PORT_GAME_NAME in port/src/port_release.h" >&2; exit 1; }
# (part rachajuego13) THE CONTRACT of a release for the automatic update (port/release/README.md): <NAME>-windows-x64.zip
# (and -linux-x64, -macos-arm64), every file in one folder <NAME>/, with the program <NAME>.exe (<NAME> on Linux / Mac),
# <NAME>.dat and <NAME>-setup(.exe); beside each zip its <zip>.sig (128 hex digits); the update looks for exactly that
# (gs/net_update.c: GAME = PORT_GAME_NAME)
if [ "$2" = --artifacts ]; then
    DIR=$3
    grep -q '^#define GAME PORT_GAME_NAME' port/src/gs/net_update.c || { echo "check_release: gs/net_update.c does not take its name from PORT_GAME_NAME" >&2; exit 1; }
    [ -f "$DIR/$NAME-windows-x64.zip" ] || { echo "check_release: no $NAME-windows-x64.zip in $DIR" >&2; exit 1; }
    for z in "$DIR"/*-x64.zip "$DIR"/*-arm64.zip; do
        [ -f "$z" ] || continue
        b=$(basename "$z")
        case $b in
        "$NAME-windows-x64.zip") prog="$NAME.exe"; setup="$NAME-setup.exe" ;;
        "$NAME-linux-x64.zip" | "$NAME-macos-arm64.zip") prog="$NAME"; setup="$NAME-setup" ;;
        *) echo "check_release: $b is not named for $NAME (the update would not find it)" >&2; exit 1 ;;
        esac
        sig=""; [ -f "$z.sig" ] && sig=$(tr -d ' \r\n' < "$z.sig")
        printf '%s' "$sig" | grep -Eq '^[0-9a-fA-F]{128}$' || { echo "check_release: $b has no valid $b.sig (an unsigned release is never installed by the games)" >&2; exit 1; }
        python3 - "$z" "$NAME" "$prog" "$setup" <<'PY' || exit 1
import sys, zipfile
z, name, prog, setup = sys.argv[1:5]
names = zipfile.ZipFile(z).namelist()
bad = [n for n in names if not n.startswith(name + "/") or "\\" in n]
need = [name + "/" + f for f in (prog, name + ".dat", setup) if name + "/" + f not in names]
if bad or need:
    print(f"check_release: {z}: " + (f"{len(bad)} file(s) outside the folder {name}/ (e.g. {bad[0]})" if bad else "") + (f" missing {need}" if need else ""), file=sys.stderr)
    sys.exit(1)
print(f"check_release: {z.split('/')[-1]}: {len(names)} files in {name}/, {prog}, {name}.dat, {setup}, signed")
PY
    done
    echo "check_release: the release's files keep the contract ($NAME)"
    exit 0
fi
[ -n "$TAG" ] || { echo "usage: check_release.sh <tag> [tags file]" >&2; exit 1; }
R=$(sed -n 's/^#define PORT_RELEASE \([0-9][0-9]*\).*/\1/p' port/src/port_release.h | head -1)
[ -n "$R" ] || { echo "check_release: no PORT_RELEASE in port/src/port_release.h" >&2; exit 1; }
# (part rc100) PORT_RELEASE = major * 10000 + minor * 100 + patch: 144 = v0.1.44, 10000 = v1.0.0
BASE="v$((R / 10000)).$((R / 100 % 100)).$((R % 100))"
case $TAG in
"$BASE" | "$BASE".[0-9]*) ;;
*) echo "check_release: the tag $TAG does not name this source's version ($BASE, PORT_RELEASE $R): raise PORT_RELEASE in port/src/port_release.h (one more than the last published) and tag $BASE" >&2; exit 1 ;;
esac
if [ -n "$2" ]; then
    if [ "$2" = - ]; then LIST=$(cat); else LIST=$(cat "$2"); fi
    SAME=$(printf '%s\n' "$LIST" | sed 's#^refs/tags/##; s#\^{}$##' | grep -E "^${BASE}(\.[0-9]+)?\$" | grep -vx "$TAG" | sort -u | tr '\n' ' ')
    if [ -n "$SAME" ]; then
        echo "check_release: version $BASE (PORT_RELEASE $R) was already published as: $SAME- raise PORT_RELEASE (to $((R + 1))) for a new release" >&2
        exit 1
    fi
fi
echo "check_release: $TAG = PORT_RELEASE $R, not published before: good"
