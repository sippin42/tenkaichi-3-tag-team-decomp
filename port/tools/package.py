#!/usr/bin/env python3
"""Makes the release folder and zip: the finished port without any game data, plus the setup window.

    BT3_CC=clang64 python3 port/tools/undefined.py && BT3_CC=clang64 python3 port/tools/link.py
    port/setup/build.sh
    python3 port/tools/package.py          -> port/build/release/ and port/build/NAME-linux-x64.zip
    BT3_CC=win64 python3 port/tools/package.py   (after the win64 build and `port/setup/build.sh win`)
                                           -> port/build/release-win/ and port/build/NAME-windows-x64.zip
    BT3_CC=mac64 python3 port/tools/package.py   (on a Mac, after the mac64 build and `port/setup/build.sh`; EXPERIMENTAL)
                                           -> port/build/release-mac/ and port/build/NAME-macos-arm64.zip

NAME = PORT_GAME_NAME of port/src/port_release.h (Tenkaichi3TagTeamDecomp; part rachajuego13), in one folder NAME/ of the zip.
Contents:  NAME, NAME.dat   the game without the data tables of the original programs (strip_data.py)
           NAME-setup       the setup window: reads the user's own disc image and unpacks it into gamedata/
           lib/            SDL3, so that it does not have to be installed
           a11y_<code>.txt the screen reader's lines in other languages (port/lang; its own labels, no game text)

           fonts/          the fonts of F1 > UI with their licences (port/third_party/fonts as it is)
           translations/labels/   menu and battle language catalogs
           translations/ui/       optional bundled game UI catalogs
           translations/port/     text added by the PC port
           tbo/ui/         the pictures of the Tenkaichi Budokai Online screens (port/tbo/ui), their credits in licenses/
           README.txt, licenses/
The user needs nothing but their disc image. Nothing from the disc is in the zip."""
import os, pathlib, re, shutil, subprocess, sys, zipfile
sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))

ROOT = pathlib.Path(__file__).resolve().parents[2]
# (part rachajuego13) the program's name in a release: NAME, NAME.dat, NAME-setup, the zip NAME-<system>.zip with one folder
# NAME/ inside: PORT_GAME_NAME of port/src/port_release.h (the Tag Team's Tenkaichi3TagTeamDecomp), the same name the
# automatic update looks for (gs/net_update.c). The setup is built under its own file name (port/setup/build.sh:
# Tenkaichi3Decomp-setup[.exe]) for that name (BT3_SETUP_GAME=NAME, port/release/inside.sh) and copied in as NAME-setup.
_m = re.search(r'^#define PORT_GAME_NAME "([A-Za-z0-9_-]+)"', (ROOT / "port/src/port_release.h").read_text(), re.M)
NAME = _m.group(1) if _m else "Tenkaichi3Decomp"
SETUP_BUILT = "Tenkaichi3Decomp-setup"  # (port/setup/build.sh's output, whatever the name it is built for)
OUT = ROOT / "port/build/release"
ZIP = ROOT / ("port/build/" + NAME + "-linux-x64.zip")

README = """Dragon Ball Z: Budokai Tenkaichi 3 - PC port (Linux, 64-bit)

1. Start  Tenkaichi3Decomp-setup
2. Choose your own disc image of the USA release (SLUS-21678), an .iso file.
   The setup checks it and unpacks the game's data next to this file. About 4 GB are needed.
   Optional: a disc image of the European release (SLES-54945) as well, for Spanish, German, French and
   Italian (menus, battle screen and text as that release has them). It can also be added later: start the
   setup again and press "Add languages...".
3. Press Play. Later, start  Tenkaichi3Decomp  itself (or the setup again, and press Play).

Tag Team: this is the Tag Team version of the port. The main menu has a Tag Team item (fights of up to four
fighters, two per side, with players and the computer) and Dragon Online (2 vs 2 over the internet: Lobby by code,
Quick Match and Ranked). Ranked and the shop need a free account (the game opens the sign-in page in your browser;
Google account); Lobby and Quick Match can also be played as a guest. Only the newest version plays online: when the
game says an update is needed, press START and it updates itself.

In the game, F1 opens the settings: resolution, widescreen, controls and sound.
Language: a new install starts in Spanish when the system is in Spanish, else in English (a language already chosen
is kept). F1 > UI > Language changes it: "Restart now" there starts the game again in it. Spanish is included for the
port's own screens (online, Tag Team), the main menus' labels and the settings window (F1); the game's own text
follows the disc (with the European disc added, its languages too). LEEME.txt has these notes in Spanish.
Saves are kept in saves/. A file placed in gamedata/mods/<same path as the original> replaces the original.
Texture packs (PCSX2 naming, .dds or .png) go into textures/, stages and music from outside the disc into
stages/ and songs/: see the note in each folder. Script mods (Lua) go into mods/: see mods/README.txt.
F1 > UI has three font settings: "Menu font" draws menu labels (starts on DejaVu Sans Condensed Bold), "Battle font"
draws announcements and HUD text (starts on Anton), and "Dialogue / UI font" draws the game's ordinary text (starts
on DejaVu Sans Condensed); "Original" in each is the game's own lettering. Their fonts and licences are
in fonts/. To add a .ttf, put it there and list it in fonts.tsv. The third column says where it can be used:
1 = Menu, 2 = Dialogue / UI, 4 = Battle, added up for several (3 = Menu and Dialogue / UI, 7 = all three).
The game makes the menu and battle label list from your disc data on its first start (gamedata/game-text/, in the
background). Menu and Battle font choices appear when the list is ready.

Screen reader: with Prism's library (prism.dll, libprism.so; release 0.18.3) placed next to the program, the menus
and the fight's gauges are spoken and shown in braille. a11y_es.txt is its Spanish; another language is a file
a11y_<code>.txt of the same kind, and lines of your own go into a11y_<code>_own.txt, which no update replaces.

Updates: the game asks GitHub whether there is a newer release when it starts and every 5 minutes while it is open
(F1 > Misc > "Check for updates" turns that off; "Check for updates now" asks at once). With "Automatic updates"
(F1 > Misc, on by default) a newer release is downloaded by itself in the background and its signature checked, and
a notice in the menus offers Restart now, which installs it over this folder and starts the new version (if anything
goes wrong, every file is put back), or Later; without it the notice offers Update first. The game never restarts
by itself. Your saves, settings (bt3_settings.txt), game data (gamedata/, mods in it), texture
packs, songs and stages are never touched. Updating by hand (the new files copied over the old ones) works as before.

This package contains no game data. The game's data comes from your disc and stays on your computer.

The port's own code is under the GNU AGPL, version 3 (licenses/tenkaichi3decomp-agpl.txt; code from before the
change of licence also under MIT, licenses/tenkaichi3decomp-mit.txt). Its source, this release's tag included:
https://github.com/sippin42/tenkaichi-3-tag-team-decomp
It is a fork of Tenkaichi3Decomp by z3xox, whose work this builds on: https://github.com/z3xox/Tenkaichi3Decomp
""".replace("Start  Tenkaichi3Decomp-setup", "Start  " + NAME + "-setup").replace("start  Tenkaichi3Decomp  itself", "start  " + NAME + "  itself")

WIN_README = README.replace("(Linux, 64-bit)", "(Windows, 64-bit)").replace("Start  " + NAME + "-setup\n", "Start  " + NAME + "-setup.exe\n") \
    .replace("start  " + NAME + "  itself", "start  " + NAME + ".exe  itself")

MAC_README = README.replace("(Linux, 64-bit)", "(macOS, Apple Silicon) - EXPERIMENTAL") \
    .replace("1. Start  " + NAME + "-setup\n", """0. macOS blocks programs downloaded from the internet that are not signed by Apple, and this one is not.
   Start the setup once with right-click > Open, then "Open" (or: System Settings > Privacy & Security > Open
   Anyway); it then lets the rest of this folder through itself. If something is still refused, once in Terminal
   (drag this folder onto the window after the command to fill in its place):
       xattr -dr com.apple.quarantine <this folder>
1. Start  """ + NAME + """-setup  (double-click; it opens a Terminal window beside the setup window)
""").replace("libprism.so", "libprism.dylib") \
    .replace("Updates: the game asks GitHub", "Updates: the Mac version does not install updates itself yet: download the new release by hand.\nOn Linux and Windows, the game asks GitHub")

TEXTURES_NOTE = """Texture packs go here.

Put a pack's replacement textures into this folder, in subfolders or not: the game looks through all of it when it
starts. The files have to be named the way the PCSX2 emulator names texture replacements for this game
(for example 1dd4c76113969303-56e3d4469d2ad392-00005e54.dds), so a pack made for PCSX2 can be copied in as it is.
Read: .dds files (DXT1, DXT3, DXT5 or plain 32-bit) and .png files.

In the game, F1 > Video has a switch for the pack.
"""

STAGES_NOTE = """Stages from outside the disc.

Put a stage's model file (.unk, the kind made for this game's mods) into this folder. It gets one more cell at the
end of the stage select, named after the file ("My_Map.unk" is shown as "My Map"). Up to 26 stages.

Optional: a file maps.txt here, one line per stage, "file.unk|Name In The Menu", gives other names and an order.

Added stages are not written to your save, and they are not offered in an online match (Tenkaichi Budokai Online).
"""

SONGS_NOTE = """Music from outside the disc.

Put a song as an .mp3, .wav, .flac or .adx file (ADX is the game's own music format) into this folder. It is added
to the music choice of the stage select, before "Random", named after the file. Up to 40 songs. An .mp3, .wav or
.flac is played as it is (miniaudio decodes it; there is no conversion pass and no .adx written next to it), so a
new song is in the list from the next start. An .adx is played by the game's own decoder. A file that cannot be
read stays in the list and is silent (the log says why). An .adx that an earlier version wrote next to an .mp3 is
not listed while the .mp3 is there (it can be deleted). Anything else (ogg, m4a...) has to be converted first
(ffmpeg can write the formats above, or ADX: ffmpeg -i song.ogg -ar 24000 -ac 2 -c:a adpcm_adx song.adx).

Optional: a file songs.txt here, one line per song, "file|Name In The Menu", gives other names and an order.

Added songs are not written to your save, and they are not offered in an online match (Tenkaichi Budokai Online).
"""


MODS_NOTE = """Script mods.

Each mod is a folder here with a file mod.lua in it (a Lua script): mods/<name>/mod.lua. A mod can draw over the
game's picture, read the fight (health, ki, positions) and change how the fight camera is shown. It cannot change a
fight, read or write files or reach the network, so mods can be used in an online match.

In the game, F1 > Mods lists them: switch each on or off, change its settings, see why one stopped, and load them all
again after adding or changing one. Your choices are kept in bt3_mods.txt. A mod starts switched off.

The ones that come with the game: modern_hud (a HUD in the style of later games), modern_camera (inertia, tilt, hit
reactions, distance, height and zoom), modern_look (anime shading, rim light, colours, ambient shadows), skill_list
(your moves and their buttons while you hold charge), and two small examples to start from (example_hud,
example_camera).

How to write one: docs/port/mods.md in the source repository.
"""


def take_program(exe, out):
    """The program without the game's data, and its list, into the release folder. A program built from the blank
    tables (port/data) is that already; one built with the tables' values has them taken out by strip_data.py."""
    import toolchain
    out.mkdir(parents=True)
    name = NAME + ".exe" if exe.suffix == ".exe" else NAME
    # where the game's own variables lie in the program (make_state.py, at link time): the program reads it from
    # beside itself to save and restore its state, which an online session is built on
    mem = pathlib.Path(str(exe) + ".mem")
    if not mem.exists():
        sys.exit(f"missing {mem.name}: link.py makes it")
    shutil.copy2(mem, out / (name + ".mem"))
    if (toolchain.DATA / "SKELETON").exists():
        dat = pathlib.Path(str(exe)[:-4] + ".dat" if exe.suffix == ".exe" else str(exe) + ".dat")
        if not dat.exists():
            sys.exit(f"missing {dat.name}: link.py makes it")
        shutil.copy2(exe, out / name)
        shutil.copy2(dat, out / (NAME + ".dat"))
        print("program built from the blank data tables (no disc involved)")
        return
    r = subprocess.run([sys.executable, str(ROOT / "port/tools/strip_data.py"), "--exe", str(exe), "--out", str(out)], capture_output=True, text=True)
    print(r.stdout.strip())
    if r.returncode or "NOT matched" in r.stdout:
        sys.exit("strip_data.py failed or left game data in the program: not packaging\n" + r.stderr)
    (out / ("bt3.exe" if exe.suffix == ".exe" else "bt3")).rename(out / name)  # strip_data.py writes bt3 and bt3.dat
    (out / "bt3.dat").rename(out / (NAME + ".dat"))

def take_lang(out):
    """The screen reader's lines in other languages (port/lang/a11y_<code>.txt, read by port/src/gs/a11y.c from beside
    the program). They hold the reader's own labels only, none of the game's text."""
    for p in sorted((ROOT / "port/lang").glob("a11y_*.txt")):
        if not p.name.endswith("_own.txt"):
            shutil.copy2(p, out / p.name)

def take_translations(out):
    """Bundled label, UI, and port-text catalogs."""
    target = out / "translations"
    for kind in ("labels", "ui", "port"):
        (target / kind).mkdir(parents=True, exist_ok=True)
        for source in sorted((ROOT / "port/translations" / kind).glob("*.json")):
            if re.fullmatch(r"[a-z]{2,3}(?:-[A-Za-z]{2,3})?", source.stem):
                shutil.copy2(source, target / kind / source.name)

# (part rc100) the Tag Team's Spanish for the port's own text (online menu, Tag Team screens...): it lives in
# port/translations/pending/es.json and the game reads it as translations/port/es.json beside the program (the friends'
# test packages had it the same way). Offered in F1 > UI > Language. (part idioma102) A new install starts in it when the
# system is in Spanish (no menu_lang in DEFAULT_SETTINGS: gs/menu_translation.c chooses).
def take_tagteam_spanish(out):
    es = ROOT / "port/translations/pending/es.json"
    target = out / "translations/port/es.json"
    if es.exists() and not target.exists():
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(es, target)

# (part rc100) the release's starting settings: the setup copies bt3_settings.default.txt to bt3_settings.txt once, only
# when the player has none (port/setup/native.cpp Native_DefaultSettings); an update never writes bt3_settings.txt.
# The render thread on, as every tested Tag Team package had. The update check keeps its default (on). (part idioma102)
# No menu_lang any more: the game takes the system's language at its first start (Spanish when it is Spanish, else
# English; never the language list) and saves it.
DEFAULT_SETTINGS = 'render_thread=1\n'

LEEME = """Dragon Ball Z: Budokai Tenkaichi 3 - Tag Team (PC) - notas en espanol

1. Abri  {setup}
2. Elegi tu propia imagen del disco USA (SLUS-21678), un archivo .iso. El setup la revisa y deja los datos del juego
   en esta carpeta (hacen falta unos 4 GB). El juego no viene en este paquete: los datos salen de tu disco.
3. Toca Play. Despues abri  {game}  directamente (o el setup otra vez y Play).

- Idioma: una instalacion nueva arranca en espanol si Windows esta en espanol, si no en ingles (un idioma ya elegido
  se conserva). Para cambiarlo: F1 > Interfaz > Idioma, y despues "Reiniciar ahora", que vuelve a abrir el juego en
  ese idioma. En espanol quedan las pantallas propias del port (online, Tag Team), los rotulos de los menus
  principales y el panel F1; el texto propio del juego sigue al disco (con el disco europeo agregado desde el setup,
  "Add languages...", tambien en espanol).
- Tag Team: en el menu principal, Tag Team (peleas de hasta 4 luchadores, 2 por lado, jugadores y CPU).
- Online: Dragon Online en el menu principal (2 contra 2: sala con codigo, Partida rapida y Ranked). Ranked y la tienda
  necesitan una cuenta gratis (el juego abre en tu navegador la pagina para entrar con Google); la sala y la Partida
  rapida tambien se pueden jugar como invitado.
- Solo la ultima version juega online. Cuando el juego diga que hace falta actualizar, toca START y se actualiza solo.
  Tus partidas, ajustes y datos del juego no se tocan.
- F1 abre los ajustes (video, controles, sonido). README.txt tiene todo en ingles.

Codigo del port: GNU AGPL 3 (carpeta licenses). Fuente: https://github.com/sippin42/tenkaichi-3-tag-team-decomp
Basado en Tenkaichi3Decomp de z3xox: https://github.com/z3xox/Tenkaichi3Decomp
"""

def take_tagteam_files(out, windows):
    """(part rc100) bt3_settings.default.txt and LEEME.txt (the notes in Spanish) of a Tag Team release; CRLF on Windows."""
    eol = "\r\n" if windows else "\n"
    ext = ".exe" if windows else ""
    (out / "bt3_settings.default.txt").write_bytes(DEFAULT_SETTINGS.replace("\n", eol).encode("ascii"))
    leeme = LEEME.format(setup=NAME + "-setup" + ext, game=NAME + ext)
    (out / "LEEME.txt").write_bytes(leeme.replace("\n", eol).encode("ascii"))

def take_fonts(out, lic):
    """The fonts the settings offer, and their licences next to them and in licenses/. Only what is in the
    repository: the list of menu labels (gamedata/game-text) is made from the disc, by the game at its first start
    on the player's machine (port/src/gs/menu_labels.c), and never packaged."""
    src = ROOT / "port/third_party/fonts"
    for p in sorted(src.rglob("*")):
        if p.is_file():
            (out / "fonts" / p.relative_to(src)).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(p, out / "fonts" / p.relative_to(src))
            if p.name == "LICENSE":
                shutil.copy2(p, lic / f"{p.parent.name}-fonts.txt")

def take_example_mods(out):
    """The example script mods (port/examples/mods) into mods/, each in its own folder. A mod starts switched off, so
    they change nothing until the player switches one on in F1 > Mods. (The automatic update leaves mods/ alone: a
    player who updates keeps their own mods and gets these from a fresh download.)"""
    src = ROOT / "port/examples/mods"
    for d in sorted(p for p in src.iterdir() if p.is_dir() and (p / "mod.lua").exists()):
        shutil.copytree(d, out / "mods" / d.name)

def take_tbo_art(out, lic):
    """The pictures of the Tenkaichi Budokai Online screens, and who made them (port/tbo/ui/CREDITS.md)."""
    src = ROOT / "port/tbo/ui"
    (out / "tbo/ui").mkdir(parents=True, exist_ok=True)
    for p in sorted(src.glob("*.png")):
        shutil.copy2(p, out / "tbo/ui" / p.name)
    shutil.copy2(src / "CREDITS.md", lic / "tbo-ui-credits.txt")

def bundle_sdl_dependencies(dll, out, lic, prefix):
    """MSYS2 SDL can import libiconv; the official SDL archive is self-contained.
    Collect vendor DLLs from the SDL bin folder, never Windows system DLLs."""
    todo, seen = [dll], set()
    while todo:
        current = todo.pop()
        if current.name.lower() in seen:
            continue
        seen.add(current.name.lower())
        result = subprocess.run([prefix + "objdump", "-p", str(current)], capture_output=True, text=True, check=True)
        for name in re.findall(r"DLL Name:\s*(\S+)", result.stdout):
            source = dll.parent / name
            if source.exists() and name.lower() not in seen:
                shutil.copy2(source, out / name)
                todo.append(source)
            elif name.lower().startswith("lib") and not source.exists():
                sys.exit("missing SDL runtime dependency: " + name)
    if "libiconv-2.dll" in seen:
        notices = dll.parent.parent / "share/licenses/libiconv"
        shutil.copy2(notices / "COPYING.LIB", lic / "libiconv-lgpl.txt")
        shutil.copy2(notices / "README", lic / "libiconv-readme.txt")
        (lic / "libiconv-source.txt").write_text(
            "libiconv source: https://ftp.gnu.org/pub/gnu/libiconv/\n"
            "MSYS2 build recipe: https://github.com/msys2/MINGW-packages/tree/master/mingw-w64-libiconv\n")

def main_win():
    """BT3_CC=win64: bt3.exe (cross-built or built in MSYS2), Tenkaichi3Decomp-setup.exe (port/setup/build.sh win), SDL3.dll."""
    import toolchain
    out, zpath = ROOT / "port/build/release-win", ROOT / ("port/build/" + NAME + "-windows-x64.zip")
    exe, setup = ROOT / "port/build/bt3.exe", ROOT / ("port/build/" + SETUP_BUILT + ".exe")
    dll = next((p for p in [toolchain.sdl3() / "bin/SDL3.dll"] if p.exists()), None) if toolchain.sdl3() else None
    if dll is None:
        dll = next((pathlib.Path(d) / "SDL3.dll" for d in os.environ.get("PATH", "").split(os.pathsep) if (pathlib.Path(d) / "SDL3.dll").exists()), None)
    for need in (exe, setup, pathlib.Path(str(exe) + ".map")):
        if not need.exists():
            sys.exit(f"missing {need.relative_to(ROOT)}: build first (BT3_CC=win64 undefined.py and link.py; port/setup/build.sh win)")
    if dll is None:
        sys.exit("SDL3.dll not found")
    if out.exists():
        shutil.rmtree(out)
    take_program(exe, out)
    take_lang(out)
    take_translations(out)
    take_tagteam_spanish(out)
    take_tagteam_files(out, True)
    if (NAME + ".exe").encode() not in setup.read_bytes():  # (part rachajuego13) built for this name: BT3_SETUP_GAME
        sys.exit(f"the setup does not start {NAME}.exe: build it with BT3_SETUP_GAME={NAME} sh port/setup/build.sh win")
    shutil.copy2(setup, out / (NAME + "-setup.exe"))
    shutil.copy2(dll, out / "SDL3.dll")
    (out / "README.txt").write_text(WIN_README.replace("\n", "\r\n"))
    lic = out / "licenses"
    lic.mkdir()
    bundle_sdl_dependencies(dll, out, lic, toolchain.PREFIX)
    shutil.copy2(ROOT / "LICENSE", lic / "tenkaichi3decomp-agpl.txt")
    shutil.copy2(ROOT / "LICENSE-MIT", lic / "tenkaichi3decomp-mit.txt")
    shutil.copy2(ROOT / "port/third_party/imgui/LICENSE.txt", lic / "dear-imgui.txt")
    shutil.copy2(ROOT / "port/third_party/newlib_libm/COPYING.NEWLIB", lic / "newlib.txt")
    shutil.copy2(ROOT / "port/third_party/xxhash/LICENSE", lic / "xxhash.txt")
    shutil.copy2(ROOT / "port/third_party/miniaudio/LICENSE", lic / "miniaudio.txt")
    shutil.copy2(ROOT / "port/third_party/miniz/LICENSE", lic / "miniz.txt")
    shutil.copy2(ROOT / "port/third_party/lua/LICENSE", lic / "lua.txt")  # (the script mods)
    shutil.copy2(ROOT / "port/third_party/monocypher/LICENCE.md", lic / "monocypher.txt")  # (the update's signature check)

    take_fonts(out, lic)
    take_tbo_art(out, lic)
    (out / "textures").mkdir()
    (out / "textures/README.txt").write_text(TEXTURES_NOTE.replace("\n", "\r\n"))
    for kind, note in (("stages", STAGES_NOTE), ("songs", SONGS_NOTE), ("mods", MODS_NOTE)):
        (out / kind).mkdir()
        (out / kind / "README.txt").write_text(note.replace("\n", "\r\n"))
    take_example_mods(out)
    (lic / "sdl3.txt").write_text("SDL3 (SDL3.dll) is distributed under the zlib license: https://www.libsdl.org/license.php\n")
    for f in (out / (NAME + ".exe"), out / (NAME + "-setup.exe")):
        subprocess.run([toolchain.PREFIX + "strip", "--strip-debug", str(f)], check=False)
    if zpath.exists():
        zpath.unlink()
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for p in sorted(out.rglob("*")):
            if p.is_file():
                z.write(p, NAME + "/" + p.relative_to(out).as_posix())  # (part rachajuego13: "/" between the parts: the update reads it so)
    print(f"{zpath.relative_to(ROOT)}: {zpath.stat().st_size / 1e6:.1f} MB")
    for p in sorted(out.rglob("*")):
        if p.is_file():
            print(f"  {p.stat().st_size:>10,}  {p.relative_to(out)}")

def main_mac():
    """BT3_CC=mac64, on a Mac: bt3_mac (port/tools/link.py), Tenkaichi3Decomp-setup (port/setup/build.sh), and Homebrew's
    SDL3 into lib/. Both programs are made to look for SDL3 only in lib/ (not in Homebrew's folder, whose SDL3 may be
    another version or not there), and signed again ad hoc (a changed Mach-O file has to be, on Apple Silicon)."""
    out, zpath = ROOT / "port/build/release-mac", ROOT / ("port/build/" + NAME + "-macos-arm64.zip")
    exe, setup = ROOT / "port/build/bt3_mac", ROOT / SETUP_BUILT
    sdl = pathlib.Path(os.environ.get("BT3_SDL3", "/opt/homebrew/opt/sdl3")) / "lib"
    dylib = sdl / "libSDL3.0.dylib"
    for need in (exe, setup, pathlib.Path(str(exe) + ".map"), dylib):
        if not need.exists():
            sys.exit(f"missing {need}: build first (BT3_CC=mac64 undefined.py and link.py; port/setup/build.sh; brew install sdl3)")
    if out.exists():
        shutil.rmtree(out)
    take_program(exe, out)
    take_lang(out)
    take_translations(out)
    shutil.copy2(setup, out / (NAME + "-setup"))
    (out / "lib").mkdir()
    shutil.copy2(dylib.resolve(), out / "lib/libSDL3.0.dylib")
    (out / "lib/libSDL3.0.dylib").chmod(0o755)

    def tool(*cmd):
        r = subprocess.run(list(cmd), capture_output=True, text=True)
        if r.returncode:
            sys.exit(" ".join(cmd) + ":\n" + r.stdout + r.stderr)
        return r.stdout

    tool("install_name_tool", "-id", "@rpath/libSDL3.0.dylib", str(out / "lib/libSDL3.0.dylib"))
    for f in (out / NAME, out / (NAME + "-setup")):
        for line in tool("otool", "-L", str(f)).splitlines()[1:]:
            dep = line.strip().split(" (")[0]
            if "libSDL3" in dep and not dep.startswith("@rpath/"):
                tool("install_name_tool", "-change", dep, "@rpath/libSDL3.0.dylib", str(f))
        rpaths = re.findall(r"cmd LC_RPATH\n\s+cmdsize \d+\n\s+path (\S+)", tool("otool", "-l", str(f)))
        for r in rpaths:
            if r != "@executable_path/lib":
                tool("install_name_tool", "-delete_rpath", r, str(f))
        if "@executable_path/lib" not in rpaths:
            tool("install_name_tool", "-add_rpath", "@executable_path/lib", str(f))
    for f in (out / "lib/libSDL3.0.dylib", out / NAME, out / (NAME + "-setup")):
        tool("codesign", "--force", "--sign", "-", str(f))
    # macOS on Apple Silicon kills a program whose page zero is missing before it starts (no message): 4 GB, as linked
    seg = re.search(r"segname __PAGEZERO\n\s+vmaddr \S+\n\s+vmsize (\S+)", tool("otool", "-l", str(out / NAME)))
    if seg is None or int(seg.group(1), 16) != 0x100000000:
        sys.exit(f"{NAME}: its __PAGEZERO is {seg.group(1) if seg else 'missing'}, not 4 GB: macOS would kill it at start")
    # nothing may still point into Homebrew: a player has no Homebrew
    left = [f"{f.name}: {line.strip()}" for f in (out / NAME, out / (NAME + "-setup"), out / "lib/libSDL3.0.dylib")
            for line in tool("otool", "-L", str(f)).splitlines()[1:] if "/opt/homebrew" in line or "/usr/local/" in line]
    if left:
        sys.exit("still linked against Homebrew:\n  " + "\n  ".join(left))

    (out / "README.txt").write_text(MAC_README)
    lic = out / "licenses"
    lic.mkdir()
    shutil.copy2(ROOT / "LICENSE", lic / "tenkaichi3decomp-agpl.txt")
    shutil.copy2(ROOT / "LICENSE-MIT", lic / "tenkaichi3decomp-mit.txt")
    shutil.copy2(ROOT / "port/third_party/imgui/LICENSE.txt", lic / "dear-imgui.txt")
    shutil.copy2(ROOT / "port/third_party/newlib_libm/COPYING.NEWLIB", lic / "newlib.txt")
    shutil.copy2(ROOT / "port/third_party/xxhash/LICENSE", lic / "xxhash.txt")
    shutil.copy2(ROOT / "port/third_party/miniaudio/LICENSE", lic / "miniaudio.txt")
    shutil.copy2(ROOT / "port/third_party/miniz/LICENSE", lic / "miniz.txt")
    shutil.copy2(ROOT / "port/third_party/lua/LICENSE", lic / "lua.txt")  # (the script mods)
    shutil.copy2(ROOT / "port/third_party/monocypher/LICENCE.md", lic / "monocypher.txt")  # (the update's signature check)

    take_fonts(out, lic)
    take_tbo_art(out, lic)
    (out / "textures").mkdir()
    (out / "textures/README.txt").write_text(TEXTURES_NOTE)
    for kind, note in (("stages", STAGES_NOTE), ("songs", SONGS_NOTE), ("mods", MODS_NOTE)):
        (out / kind).mkdir()
        (out / kind / "README.txt").write_text(note)
    take_example_mods(out)
    (lic / "sdl3.txt").write_text("SDL3 (lib/libSDL3.0.dylib) is distributed under the zlib license: https://www.libsdl.org/license.php\n")
    if zpath.exists():
        zpath.unlink()
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for p in sorted(out.rglob("*")):
            if p.is_file():
                info = zipfile.ZipInfo.from_file(p, NAME + "/" + p.relative_to(out).as_posix())  # (keeps the programs executable)
                info.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(info, p.read_bytes(), compresslevel=9)
    print(f"{zpath.relative_to(ROOT)}: {zpath.stat().st_size / 1e6:.1f} MB")
    for p in sorted(out.rglob("*")):
        if p.is_file():
            print(f"  {p.stat().st_size:>10,}  {p.relative_to(out)}")
    for f in (NAME, NAME + "-setup", "lib/libSDL3.0.dylib"):  # the oldest macOS each one starts on
        minos = re.search(r"minos (\S+)", tool("otool", "-l", str(out / f)))
        print(f"  {f}: macOS {minos.group(1) if minos else '?'} or later")

def main():
    exe = ROOT / "port/build/bt3_64"
    setup = ROOT / SETUP_BUILT
    for need in (exe, setup, pathlib.Path(str(exe) + ".map")):
        if not need.exists():
            sys.exit(f"missing {need.relative_to(ROOT)}: build first (see the top of this file)")
    if OUT.exists():
        shutil.rmtree(OUT)
    take_program(exe, OUT)
    take_lang(OUT)
    take_translations(OUT)
    take_tagteam_spanish(OUT)
    take_tagteam_files(OUT, False)
    shutil.copy2(setup, OUT / (NAME + "-setup"))
    (OUT / "lib").mkdir()
    lib = next((p for d in ("/usr/local/lib", "/usr/lib", "/usr/lib64", "/usr/lib/x86_64-linux-gnu") for p in sorted(pathlib.Path(d).glob("libSDL3.so.0"))), None)
    if lib is None:
        sys.exit("libSDL3.so.0 not found")
    shutil.copy2(lib.resolve(), OUT / "lib/libSDL3.so.0")
    (OUT / "README.txt").write_text(README)
    lic = OUT / "licenses"
    lic.mkdir()
    shutil.copy2(ROOT / "LICENSE", lic / "tenkaichi3decomp-agpl.txt")
    shutil.copy2(ROOT / "LICENSE-MIT", lic / "tenkaichi3decomp-mit.txt")
    shutil.copy2(ROOT / "port/third_party/imgui/LICENSE.txt", lic / "dear-imgui.txt")
    shutil.copy2(ROOT / "port/third_party/newlib_libm/COPYING.NEWLIB", lic / "newlib.txt")
    shutil.copy2(ROOT / "port/third_party/xxhash/LICENSE", lic / "xxhash.txt")
    shutil.copy2(ROOT / "port/third_party/miniaudio/LICENSE", lic / "miniaudio.txt")
    shutil.copy2(ROOT / "port/third_party/miniz/LICENSE", lic / "miniz.txt")
    shutil.copy2(ROOT / "port/third_party/lua/LICENSE", lic / "lua.txt")  # (the script mods)
    shutil.copy2(ROOT / "port/third_party/monocypher/LICENCE.md", lic / "monocypher.txt")  # (the update's signature check)

    take_fonts(OUT, lic)
    take_tbo_art(OUT, lic)
    (OUT / "textures").mkdir()
    (OUT / "textures/README.txt").write_text(TEXTURES_NOTE)
    for kind, note in (("stages", STAGES_NOTE), ("songs", SONGS_NOTE), ("mods", MODS_NOTE)):
        (OUT / kind).mkdir()
        (OUT / kind / "README.txt").write_text(note)
    take_example_mods(OUT)
    (lic / "sdl3.txt").write_text("SDL3 (lib/libSDL3.so.0) is distributed under the zlib license: https://www.libsdl.org/license.php\n")
    for f in (OUT / NAME, OUT / (NAME + "-setup")):
        subprocess.run(["strip", "--strip-debug", str(f)], check=False)  # the symbol names stay (crash reports use them)
    if ZIP.exists():
        ZIP.unlink()
    with zipfile.ZipFile(ZIP, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for p in sorted(OUT.rglob("*")):
            if p.is_file():
                info = zipfile.ZipInfo.from_file(p, NAME + "/" + p.relative_to(OUT).as_posix())
                info.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(info, p.read_bytes(), compresslevel=9)
    print(f"{ZIP.relative_to(ROOT)}: {ZIP.stat().st_size / 1e6:.1f} MB")
    for p in sorted(OUT.rglob("*")):
        if p.is_file():
            print(f"  {p.stat().st_size:>10,}  {p.relative_to(OUT)}")
    portable(OUT)

def portable(out):
    """Says whether the release would run on other people's machines: no CPU level above the baseline demanded
    or used, and no newer C library than Ubuntu 22.04's (2.35). Build with port/release/build_linux.sh to pass."""
    bad = []
    for f in (NAME, NAME + "-setup", "lib/libSDL3.so.0"):
        note = subprocess.run(["readelf", "-n", str(out / f)], capture_output=True, text=True).stdout
        need = next((l.split(":", 1)[1].strip() for l in note.splitlines() if "ISA needed" in l), "")
        if any(v in need for v in ("x86-64-v2", "x86-64-v3", "x86-64-v4")):
            bad.append(f"{f}: stamped as needing {need}")
        dis = subprocess.run(["objdump", "-d", str(out / f)], capture_output=True, text=True).stdout
        if f != "lib/libSDL3.so.0" and ("%ymm" in dis or "%zmm" in dis):
            bad.append(f"{f}: contains AVX instructions")
        if "%zmm" in dis:
            bad.append(f"{f}: contains AVX-512 instructions")
        syms = subprocess.run(["objdump", "-T", str(out / f)], capture_output=True, text=True).stdout
        vers = sorted({tuple(int(x) for x in v.split(".")) for v in __import__("re").findall(r"GLIBC_(\d+\.\d+)", syms)})
        if vers and vers[-1] > (2, 35):
            bad.append(f"{f}: needs glibc {vers[-1][0]}.{vers[-1][1]}")
    print("portable: yes (baseline x86-64, glibc <= 2.35)" if not bad else "NOT PORTABLE:\n  " + "\n  ".join(bad))

if os.environ.get("BT3_CC") == "win64":
    main_win()
elif os.environ.get("BT3_CC") == "mac64":
    main_mac()
else:
    main()
