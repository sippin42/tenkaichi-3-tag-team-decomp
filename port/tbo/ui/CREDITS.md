# Tenkaichi Budokai Online: credits for the pictures

The pictures of the Tenkaichi Budokai Online screens (this folder; `tbo/ui/` in a release).

- **The announcer** (`hosts_*.png`): by **MarshallPunk**.
- **The Dragon Radar** (`radar.png`): fan art by **chestergreen**. Changed for the port: every second frame of the
  animation, scaled and laid out as one sheet of frames.
- **The buttons** (`btn_*.png`): by **pluantoine**, under the
  [Creative Commons Attribution 4.0 International license](https://creativecommons.org/licenses/by/4.0/) (CC BY 4.0).
  Changed for the port: cut out of the sheet, their background removed and scaled; the left and right directions
  combined into one picture (`btn_leftright.png`).

- **The online ranks S and D** (`ranks_sd.png`, part 260): made for the port by `port/tools/rank_art.py` from the
  letters of DejaVu Sans Condensed Bold (`port/third_party/fonts/dejavu`, its licence there); masters in
  `port/assets/ranks`. A first draft, to be redrawn by a modder if wanted: 128 x 96 RGBA, row 0 the 64 x 64 S and D,
  row 1 (y 64) the 32 x 32 S and D (any size with that layout). The other ranks (Z, A, B, C) are the game's own
  letters, read from the player's disc, not shipped.

A picture replaced by one of another size: run `python3 port/tools/tbo_sizes.py` (the screens lay the pictures out
by their sizes, `include/menu/tbo_sizes.h`).
