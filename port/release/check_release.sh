#!/bin/sh
# (part rachajuego13) "Only the latest version plays online": every published version raises PORT_RELEASE
# (port/src/port_release.h), the number the game tells the online service (0.<R/100>.<R%100>, e.g. 140 = 0.1.40) and the one
# the owner sets as the panel's minimum (minGameVersion). This check refuses to make a release when that number did not
# change:
#   port/release/check_release.sh <tag> [<tags already published, one per line, from a file; - = stdin>]
#   - the tag must name this source's PORT_RELEASE: v0.1.40 or v0.1.40.<n> for 140;
#   - no OTHER tag may have the same number already (v0.1.40, v0.1.40.<n>): a second release of 0.1.40 would be let in by
#     the panel's minimum together with the first one, and the two programs differ.
# Exit 0 = good; 1 = refused (the reason on stderr). The release workflow runs it for a tag v* before building.
set -e
cd "$(dirname "$0")/../.."
TAG=$1
[ -n "$TAG" ] || { echo "usage: check_release.sh <tag> [tags file]" >&2; exit 1; }
R=$(sed -n 's/^#define PORT_RELEASE \([0-9][0-9]*\).*/\1/p' port/src/port_release.h | head -1)
[ -n "$R" ] || { echo "check_release: no PORT_RELEASE in port/src/port_release.h" >&2; exit 1; }
BASE="v0.$((R / 100)).$((R % 100))"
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
