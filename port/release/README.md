# Making a release

`.github/workflows/release.yml` builds both archives for every push to `main` (as artifacts of the run) and, for a
tag `v*`, a **draft** release with them attached; publishing the draft makes it the one games see. The same build
runs locally with `port/release/build.sh` (docker). The tag is the release's full number: `v0.1.38.10` builds
programs that call themselves `0.1.38.10` (`BT3_VERSION`); the games compare that with the newest release's tag to
offer updates. Raise `PORT_RELEASE` (port/src/port_release.h) when the matchmaking service must tell versions apart.

When a release changes what goes over the line (`NET_VERSION`, port/src/gs/net.c), older games cannot play it
anywhere: the service keeps its queues and codes apart by that number, and by address each side says "another
version". After publishing such a release, set the Worker's variable `MIN_RELEASE` to its `PORT_RELEASE` (Cloudflare
dashboard > the Worker > Settings > Variables), so that older games are told to update instead of finding nobody;
if the Worker checks build keys (`BUILD_KEYS`), the new release's key must be in it first. 0.1.39 is such a release
(`PORT_RELEASE` 139, `NET_VERSION` 6: lobbies replace the rooms of two): `MIN_RELEASE` 139 once it is out.

**Tag Team: only the latest version plays online (part rachajuego13).** Every published version raises `PORT_RELEASE` by
one (139 -> 140) and is tagged with that number (`v0.1.40`, or `v0.1.40.<n>`); the workflow's first step
(`port/release/check_release.sh`) refuses a tag that does not name `PORT_RELEASE` or whose number was already published.
Once the new release can be downloaded, the owner sets that number as the minimum in the BTLeague panel (Configuración >
versión mínima del juego, `minGameVersion`, e.g. `0.1.40`): older games are then told "Tu versión está desactualizada" and
cannot enter the Lobby, Quick Match or Ranked. Besides, every program carries the commit it was built from (`BT3_COMMIT`,
given by the workflow / tools/build.sh) in its hello: two different builds never play together, even with the same number.
**Tag Team 1.0.0 (part rc100).** `PORT_RELEASE` = major * 10000 + minor * 100 + patch: below 10000 the numbers mean what
they meant (144 = 0.1.44); the first public release is `PORT_RELEASE 10000`, tag `v1.0.0`, panel minimum `1.0.0`, and the
next ones 10001 = `v1.0.1`, 10100 = `v1.1.0`. A release has no Mac zip (the owner: the Mac is not a target for now):
release.yml no longer waits for macos.yml (which still runs on its own as a build check) and signs and attaches the
Linux and Windows zips. The release folder also holds `LEEME.txt` (the player's notes in Spanish), the port's Spanish
(`translations/port/es.json`, from `port/translations/pending/es.json`) and `bt3_settings.default.txt` (English menus,
render thread on; the setup makes it the player's `bt3_settings.txt` only when there is none).
**Tag Team: the release's files, ONE contract (part rachajuego13; the owner: the update must be automatic, never by
hand).** The program's name is `PORT_GAME_NAME` in `port/src/port_release.h` (`Tenkaichi3TagTeamDecomp`). A release has,
for each system, `<name>-windows-x64.zip` (`-linux-x64`, `-macos-arm64`) with every file in ONE folder `<name>/` (paths
with `/`), holding the program `<name>.exe` (`<name>` on Linux / Mac), `<name>.dat` and `<name>-setup.exe`
(`<name>-setup`), and beside each zip its signature `<zip>.sig` (128 hex digits, `port/tools/update_key.py sign`). The
game's update (`gs/net_update.c`, `GAME = PORT_GAME_NAME`) looks for exactly these names. `port/tools/package.py` makes
them (the setup is built for the name: `BT3_SETUP_GAME`, `port/release/inside.sh` / `macos.yml`), the workflow signs
them (an unsigned tag now STOPS: games could never install it), and `port/release/check_release.sh <tag> --artifacts
port/build` checks every file against the contract before the draft is made. The player's own files are never written
by an update (`user_file` in `gs/net_update.c`: `saves/` with the Tag Team's session, PC id, online cache of skins and
replays, `bt3_settings.txt`, `gamedata/`, `mods/`, `textures/`, `songs/`, `stages/`, logs...), and a failed install puts
every file back.
Two repository secrets (Settings > Secrets and variables > Actions):

| secret | what | without it |
|---|---|---|
| `BT3_BUILD_KEY` | the build key the programs sign their matchmaking requests with (port/matchmaking/README.md) | the programs sign nothing |
| `UPDATE_SIGNING_KEY` | the private key the archives are signed with for the automatic update | the release is unsigned: games announce it but do not install it themselves (the workflow log says so) |

## The update signing key (once)

The game installs an update only when the zip's signature (`<zip>.sig`, attached by the workflow) is right for the
public key compiled into it. Until the key below is set, `port/src/update_key.h` holds a placeholder of zeros and no
game installs anything by itself.

1. On your own computer, in the repository:

       python3 port/tools/update_key.py generate

   It writes the **private** key to `update_signing_key.txt` (not shown on the screen; the file is readable by you
   only; `--out <file>` for another place) and prints the **public** key as a line for the source.
2. On GitHub: Settings > Secrets and variables > Actions > New repository secret. Name `UPDATE_SIGNING_KEY`; value:
   the one line of `update_signing_key.txt`. Then delete that file, or keep it offline. Whoever has it can make
   updates that every game installs. Never commit it.
3. In `port/src/update_key.h`, replace the zeros of `PORT_UPDATE_KEY_RELEASE` with the printed public key, and commit.
   (`python3 port/tools/update_key.py public --key-file update_signing_key.txt` prints it again.)
4. Tag the next release. The workflow signs the zips (`update_key.py sign`), checks the signatures, and
   attaches `Tenkaichi3TagTeamDecomp-linux-x64.zip.sig` and `Tenkaichi3TagTeamDecomp-windows-x64.zip.sig` to the
   draft (no Mac zip since part rc100). If the secret does
   not match the key in update_key.h the job stops: no game could check those signatures.

Games built before step 3 cannot update themselves (they have no key): their players update by hand once, to the
first release that has the key; from then on the games update themselves. A new key later works the same way, and
again only for games built with it. A fork that publishes its own releases makes its own key and names its own
repository in `PORT_UPDATE_REPO`.

Checking a release by hand: `python3 port/tools/update_key.py verify Tenkaichi3Decomp-linux-x64.zip` (with the .sig
beside it) says `signature good`.

## Credits

The in-game updater (download, progress bar, unpacking with miniz, the rename trick that replaces a running program,
the restart) is based on PR #107 by JosephLlacchua; the signature check, the version from the tag, the player's
choice of when, the protection of the player's files and the undoing of a failed install were added on top of it.
How it works: docs/port/README.md, "Automatic updates".
