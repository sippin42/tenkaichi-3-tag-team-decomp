/* The number of the release this source is: major * 10000 + minor * 100 + patch, so 0.1.29 is 129, a 0.2.0 would be
   200 and 1.0.0 is 10000 (part rc100: the Tag Team's first public release; every number below 10000 means what it
   meant before, 0.<minor>.<patch>); 1.0.1 is 10001 (part rel101), 1.0.2 is 10002 (part rel102). The hellos' game.version (gs/net_relay4.c) and the release check
   (port/release/check_release.sh) spell it <major>.<minor>.<patch>. Raised by hand in the commit a release is tagged on. The matchmaking service is told it (gs/net_match.c) and can refuse
   releases older than the one its keeper names (port/matchmaking: the variable MIN_RELEASE). */
#ifndef PORT_RELEASE_H
#define PORT_RELEASE_H
#define PORT_RELEASE 10002
/* (part rachajuego13) THE program's name in a Tag Team release (the owner's name for the game, 2026-11-27): the program
   <name>.exe, its <name>.dat, <name>-setup.exe, the release's <name>-windows-x64.zip (-linux-x64, -macos-arm64) with one
   folder <name>/ inside and the zip's <name>-...zip.sig. port/tools/package.py, port/release/inside.sh (the setup's name)
   and the automatic update (gs/net_update.c) take it from here; port/release/check_release.sh checks the release's files
   against it. The contract: port/release/README.md. */
#define PORT_GAME_NAME "Tenkaichi3TagTeamDecomp"
/* (The full number of a release, 0.1.38.9, is PORT_VERSION: generated from the release's tag by port/tools/undefined.py
   into port_version.h; a local build is "dev".)
   Where releases are published: the game asks GitHub for the newest one once per start and can install it
   (gs/net_update.c, "Check for updates") and opens this repository's release page from the settings window. A fork that publishes
   its own releases names its own repository here. */
#define PORT_UPDATE_REPO "sippin42/tenkaichi-3-tag-team-decomp"
#endif
