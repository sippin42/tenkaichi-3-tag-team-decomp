# Tenkaichi 3 Tag Team Decomp

A native PC port of **Dragon Ball Z: Budokai Tenkaichi 3** (PlayStation 2, USA release, SLUS-21678) that adds a
**Tag Team mode: up to four fighters in the same fight, two per side**. It is a fork of
[Tenkaichi3Decomp by z3xox](https://github.com/z3xox/Tenkaichi3Decomp), the real PC port of the game's own
code, with a new renderer, sound and input layer underneath; it is not an emulator.

> **Release 1.0.0** (Windows and Linux, 64-bit): local Tag Team and online Tag Team (2 vs 2). Download it from this
> repository's Releases; see [What this fork adds](#what-this-fork-adds) and [Installing a release](#installing-a-release).

## Credits

This project exists thanks to the work of others:

- **[z3xox](https://github.com/z3xox)**, author of
  [Tenkaichi3Decomp](https://github.com/z3xox/Tenkaichi3Decomp): the native PC port this fork is built on (the
  64-bit build, the renderer, sound, input, saves, online play with rollback, the settings window and the
  updater). Everything under "What works" below is theirs, and every Tag Team feature stands on it. **If you like
  this, go and support the original project.**
- **BT3-Decompiled**: the matching decompilation of the game's code that the port is built on.
- **[RexxColder](https://github.com/RexxColder)** and **JosephLlacchua**: contributions to the original project
  (see [Contributors](#contributors)).
- The **BT3 Tag Team Project**, the PS2 mod by [sippin42](https://github.com/sippin42) ([YouTube channel](https://www.youtube.com/@sippin42)) whose design (fighter roles, cinematics and mechanics) this port
  follows.

This fork is not affiliated with or endorsed by z3xox.

This repository contains **no game data**. You need your own disc image of that release: the setup reads the
game's data from it, and it stays on your computer.

> **Source.** This repository is a fork of
> [github.com/z3xox/Tenkaichi3Decomp](https://github.com/z3xox/Tenkaichi3Decomp), and like the original it never
> ships the game: you need your own disc. We do not make, run or endorse any website that lets you play Budokai
> Tenkaichi 3 in a browser, with or without ads; such sites are not affiliated with this project. A site that runs
> the game without your own disc is handing out the game's copyrighted code and data.

## What this fork adds

Tag Team: each side has a **leader** and a **partner**, so a fight has up to four fighters at once (actors 0 and 1
are the leaders; 2 is the partner of 0 and 3 the partner of 1). A Tag Team fight is set up by the
Tag Team menu, the Lab, a Tag Team replay or an online session; every other mode (Story, Ultimate Battle, Duel,
Training...) plays as in the original, one fighter a side at a time. The old `tagteam` setting (`tagteam=1`) only
counts in test runs (BT3_DEMO, BT3_SYNCTEST, BT3_NET_SCRIPT, or BT3_TAGTEAM_SETTING=1).

Working now (local play):
- Four fighters in one fight, each shown in its own quadrant of the screen with its own camera, HUD and effects
  (flashes, weather and the underwater wobble are drawn per quadrant).
- Cinematics adapted to four fighters: the power's pre-cinematic and transformations stop everyone; the cinematic
  of a connected attack only involves the two fighters in it; the entrance scenes of all four, in order; the win
  and lose scenes of the leader and then the partner.
- Rules: a rush or chaser only starts if its target is also targeting you, and the target is locked once it has
  started; blows hit the fighter they really touch, not just the one you target; ring-outs count for all four
  fighters; extra fighters appear beside their leader.
- **New mechanics** (one option, on by default in Tag Team, easy to switch off): a longer counter Z window, counter Z
  inside a vanish war, no Circle dodge without ki, +1 ki bar for each counter Z, and a way out of the repeated
  ground throw. They follow the PS2 mod's patches.
- Test controllers for the extra fighters (F1, "Tag Team test controllers").

Also in 1.0.0:
- The Tag Team item of the main menu (local play with up to four controllers; 1 against 1 up to 3 against 3, one
  against many, everyone against everyone; computer fighters), revive and fusion between partners, the partner's
  mini HUD, Tag Team replays.
- Online Tag Team, **Dragon Online** in the main menu: 2 against 2 in lobbies by code (with spectators), Quick Match
  and Ranked. Ranked and the shop of skins and accessories need a free account (sign-in with Google in the browser;
  points and the ranking are kept by BTLeague); lobbies and Quick Match can also be played as a guest. Only the
  newest release plays online; the game updates itself.
- The port's own screens in English and Spanish (F1 > UI > Language).

Not in 1.0.0: 3 against 3 online; the macOS build is not released.

## What works

- The whole game loop: boot, opening movie, menus, saving, fights, split screen.
- A GPU renderer (Vulkan) with the PS2's effects (outline, glow, depth tint, distance blur), each switchable.
  An OpenGL 3.3 renderer draws the same picture for machines without a working Vulkan (F1, Video, Renderer; it
  is also tried by itself when Vulkan cannot start). It is slower than Vulkan.
- Internal resolution from 1x to 8x; 4:3, 16:9, 21:9 and wider without stretching the fight.
- Smooth motion (experimental, off by default; F1, Video, or F9): the game computes a fight 30 times a second, as
  on the console; with this the renderer draws pictures in between, for 60, 120 or 240 a second. The fight itself,
  replays and online play are unchanged, and the two players of an online match need not agree on it. The newest
  picture reaches the screen 17 to 29 ms later than without. Known limits: pictures are left out at camera cuts
  and where the camera would pass through scenery; 240 is uneven; little tested with OpenGL. Works in both halves
  of a split screen.
- Music, voices and sound effects; keyboard and controllers, fully rebindable; two players.
- Clashes: Square counts as a direction (off by default; F1, Controls): in a clash of two beams or two rushes the
  game counts newly pressed directions, which is why the stick is turned; with this each press of Square counts as
  one, as a tap of the d-pad does. It changes only your own pad, so it can be used online. A press can be made to
  count for 1, 1.5, 1.75 or 2 (1.75 unless set: the d-pad has four buttons to tap in turn, Square is one).
- Texture packs made for PCSX2 (`.dds` or `.png`): copied into the `textures` folder next to the game, they are used as they are.
- Stages and music from outside the disc: a stage model (`.unk`) dropped into the `stages` folder next to the
  game, or a song (`.mp3`, converted in the background when the game starts, or `.adx`) into `songs`, is added to the stage select, its name written in the game's own
  lettering (cut from the disc's name pictures while the game runs). They are not written to the save and are
  not offered in an online match. See [docs/port/adding_stages.md](docs/port/adding_stages.md) and
  [adding_songs.md](docs/port/adding_songs.md).
- Script mods: small Lua programs in the `mods` folder next to the game (`mods/<name>/mod.lua`) that draw over the
  picture, read the fight and change how the fight camera is shown. They cannot change a fight, so they work online
  and with replays. F1 > Mods switches them on and off and shows their settings. See [docs/port/mods.md](docs/port/mods.md)
  and the examples in `port/examples/mods`.
- In the game, **F1** opens the settings, or **START + SELECT** on a controller (which also works the window: d-pad and
  Cross, Circle to leave, L1 / R1 for the tabs). Controls has a row to choose another key or button. When a newer release
  is available, the main menu says so and the window offers to download it in the background, check its signature
  and, when you choose "Restart now", install it and start the new version (your saves, settings, game data, mods
  and texture packs are never touched).
  **Esc** asks before it closes the game, and the window has an "Exit game" button. Its Cheats tab has "Unlock everything" (a debug function the game's
  developers left in: all characters, stages, music, items and Zenni).

- **Online play, experimental** (from release 0.1.8): the main menu's **Tenkaichi Budokai Online**, the game's own
  online screens. To play friends, one player opens a **lobby** (Lobby > Open Lobby) and gets a six-character code;
  the others type it on **Join**: no port forwarding. A lobby has up to eight places: two play, six watch, and its
  owner chooses who plays, the rules, rematches and tournaments; playing one friend is a lobby of two. Lobby > Host
  by Address and Join > By Address do the same without a code (the owner's address and port, typed on a keypad).
  Quick Match pairs you with a stranger. (Since 0.1.39 there are no rooms of two and no Watch button: a spectator is
  a lobby member in a spectator's place. The first online window, "Dragon Net Battle", is kept under F1 > Online >
  Advanced, and opens and joins lobbies the same way.)
  Both players get the same roster with everything unlocked, each sees their own fighter's view full screen, and leaving
  the match puts each player back where they were with their own save. Linux and Windows play against each
  other. With rollback (the lobby's owner chooses how many frames, and the input delay) your own moves come out at
  once and the game corrects itself when the other player's buttons arrive.
  The owner also chooses the battle (single, team, or DP battle with a limit of 10, 15 or 20), the time limit and the
  game speed, on the lobby's page.
  Each player sees their own gauges on the left with the players' names under them, and hears the voice language
  chosen in their own save.
  The two players can write to each other: Tab opens a line, Enter sends it, Esc or Tab puts it away (the keyboard
  does not play while a line is typed; a controller does; the key can be changed under Controls). Lines show in the
  lower left corner for a few seconds. F1 > Online turns the chat off; the line also has "Mute rival". It is not
  part of the game's state and a copy without it simply sees nothing.

Online play is new. It has been played over the internet between a Linux and a Windows machine. The input delay
is chosen from the connection when a match starts (or set by the host), both players need the same release (the
game says so when they differ; 0.1.10 does not play against 0.1.8 / 0.1.9, 0.1.15 does not play against
0.1.14 and earlier, and 0.1.39 does not play against 0.1.38.x). F1, Video has a meter for the frame rate and, in a match, the ping, rollbacks and waits. The 32-bit
Linux build has no rollback. [docs/netplay_notes.md](docs/netplay_notes.md) is the working log of how it is built
and what was checked.

Lobby codes and quick matches go through a small matchmaking service (a Cloudflare Worker; its whole source is in
[port/matchmaking](port/matchmaking), and `BT3_MATCH_URL` points the game at another copy of it). The game tells it
the name of your Profile and the addresses it can be reached at; the service keeps them with the code for at
most ten minutes and hands them to the player who enters the code. The games then send to each other
directly. Where the routers do not allow that, the match goes through a relay (Cloudflare's TURN service), which
passes the match's packets (the buttons pressed) on and keeps nothing. By address none of this is used.

See [docs/port/README.md](docs/port/README.md) for the running log of what is done, what is verified and what is not.

## Requirements

- A 64-bit x86 processor and a graphics card with Vulkan support. Most of the work is on the processor (the
  game's arithmetic is reproduced exactly as on the PS2); a recent mid-range CPU is recommended.
- Linux (glibc 2.35 or newer) or Windows 10 / 11.
- macOS on Apple Silicon: **experimental**, built from source only (see below).
- About 4 GB of disc space, and your disc image as an `.iso` file.

## Installing a release

Unpack the release, start `Tenkaichi3TagTeamDecomp-setup` (`Tenkaichi3TagTeamDecomp-setup.exe` on Windows), choose your disc image, press Play. The
setup checks that the image is the unmodified USA release and unpacks the game's data next to the program.

On a machine without a working Vulkan the setup window and the game use OpenGL by themselves. To ask for OpenGL
from the start (a Vulkan driver that starts but is incomplete, as on Intel Ivy Bridge), set `BT3_GPU_API=gl`:
`BT3_GPU_API=gl ./Tenkaichi3TagTeamDecomp-setup`, and the same for `./Tenkaichi3TagTeamDecomp`. The setup also runs
without a window: `./Tenkaichi3TagTeamDecomp-setup --install <disc image>`.

**Updates.** Once per start the game asks GitHub for the newest release (F1 > Misc > "Check for updates" turns that
off). A newer one is announced over the main menu; F1 has Update now, Later and What's new. The download runs while
you play, its signature is checked, and "Restart now" replaces the program's files (the old ones are kept as `.old`
until the next start, and put back if anything fails) and starts the new version. Updating by hand, by copying the
new files over the old ones, works as before. The in-game updater is based on PR #107 by JosephLlacchua.

## Building from source

```
python3 install.py --iso <your disc image>
```

does everything on Linux: checks the tools, reads the disc, builds the 64-bit program and runs the game's demo
fight as a test. `python3 install.py --check` lists what is missing. `port/setup/build.sh && ./Tenkaichi3Decomp-setup` is
the same with a window.

### macOS (experimental)

Apple Silicon Macs, native arm64, built from source on the Mac itself; there is no macOS release archive. The
attract-demo fight gives the same state as the Linux program on every frame, the rewind test (rollback) passes,
and the game draws through Metal with sound; online play against Linux / Windows has not been tried on two machines
yet. With [Homebrew](https://brew.sh):

```
xcode-select --install                       # (once: Apple's command line tools)
brew install llvm sdl3 shaderc spirv-cross
python3 install.py --iso <your disc image>   # then ./play.sh
```

`python3 install.py --check` lists what is missing. How the build works and what is left:
[docs/port/macos_plan.md](docs/port/macos_plan.md).

The release archives for Linux and Windows are built from the repository alone, with no disc involved:
`port/release/build.sh` (needs only docker) or the GitHub workflow in `.github/workflows/release.yml`. The
repository carries the shape of the game's built-in data tables without their values (`port/data`); the
finished program fetches the values from your disc when it starts.

## Layout

| Path | Contents |
|---|---|
| `src/`, `include/` | The game's code, from BT3-Decompiled; changes for PC are inside `#ifdef PORT` |
| `port/src/` | The PC side: memory, files, memory card, movies; `gs/` renderer, sound, input, settings window |
| `port/tools/` | The build: pointer rewriting for 64-bit, packaging, extraction |
| `port/data/` | The game's built-in data tables as shape only (labels, sizes, pointer slots), no values |
| `port/release/` | The container and scripts that build the release archives |
| `port/setup/` | The setup window |
| `port/third_party/` | Dear ImGui (MIT), the maths library of newlib |
| `docs/` | Notes on the game (from the decompilation) and `docs/port/` on the port |

This project was made with the help of AI.

## Contributors

Of the original project:

- [RexxColder](https://github.com/RexxColder): the OpenGL 3.3 renderer beside Vulkan (the split of the renderer
  into a shared recorder and two back ends), and stages and songs from outside the disc (the manifest, the
  install scripts, the menu changes and their documentation), in
  [pull request #1](https://github.com/z3xox/Tenkaichi3Decomp/pull/1). Both were brought onto the main line
  with changes; the documents under `docs/port/` say which.

This fork: the Tag Team mode, by [sippin42](https://github.com/sippin42) ([YouTube channel](https://www.youtube.com/@sippin42)).

## Licence

The port's own code (everything under `port/` except `port/third_party/`, the setup, the build tools, and the
PC changes inside `#ifdef PORT`) is under the [GNU Affero General Public License, version 3](LICENSE)
(AGPL-3.0-only) in every commit after `06e4671` (2026-10-14). Up to and including that commit it was under the
[MIT licence](LICENSE-MIT), and that code, as it was then, stays available under MIT; contributions made under
MIT keep their MIT notice inside the AGPL whole. Whoever passes the program on, changed or not, or runs a
changed version for others over a network (a lobby or relay server, a web page), has to offer its source under
the same licence. The libraries in `port/third_party/` keep their own licences (Dear ImGui: MIT; newlib's maths
library: its BSD-style terms, in that folder).
The Tag Team additions of this fork follow the same licence as the port's own code (AGPL-3.0-only).
The game's code in `src/` and `include/` comes from the decompilation and is not ours to license: it belongs
to the game's rights holders.

## Legal

This project is not affiliated with or endorsed by the game's developers, publishers or rights holders. It
exists for preservation, study and interoperability, and distributes none of the game's assets. All rights to
the game belong to their owners. You need your own legally obtained copy of the game to use it.
