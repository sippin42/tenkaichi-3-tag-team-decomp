# TAG_TEAM_MENU_PROPOSAL — the in-game Tag Team menu, the user's design (part 118, recon + proposal, nothing implemented)

**FINAL VERSION (part 119b, 2026-11-15), with the user's answers to part 118's questions:** icon = Dragon Net Battle's
WITHOUT hiding the vanilla TBO entry (the shared-icon conflict: section 1.1b); item right after Duel; disabled modes in
grey with "Coming later" ("Próximamente") in the message window; the mod's options open with **SQUARE** from Battle
Settings (Triangle is "back" in the game; Square is free there, section 1.4); free-for-all: revive, fusion and assist
off; free-for-all after the team modes. Correction: the free-for-all the user meant IS in the user's Tag Team ISO
(the mod), reached from the menu as **COM vs COM -> Team** (section 1.6b): the proposal follows it. Parts renumbered:
p120 item / screen / sub-panels / options, p121 runtime fight + team select, p122 free-for-all, p123 pause / end menus
(section 5). **Not implemented: waiting for the user's approval of this final version.** Where a section below still
says Triangle, part 117/118 numbering or "no menu integration", sections 1.1b, 1.4, 1.6b and 5 here supersede it.

2026-11-15. Base: branch `tagteam` at cc2abe7. This version replaces part 117's: the user rejected its flows A / B / C
and gave their own design (below). The part 117 text is kept as an appendix ("discarded"). Marks: **[VERIFICADO]** read
in the code / docs or seen in a window capture; **[INFERIDO]** reasoning without a run. Captures of this part (window
only): `$s\r118_main.png` (main menu), `$s\r118_duel.png` (the Duel / "Versus Menu" screen), `$s` = the old scratchpad.

## 0. The user's design (as given)

- MAIN menu: a new item "Tag Team", with an icon the game already has and the menu does not already use.
- Entering it: the game's Duel menu, reused, its orange title "Versus Menu" replaced by "Tag Team".
- Its 3 branches: "Players vs COM", "Players vs Players", "COM vs COM", each with a sub-panel of modes; "up to N" per
  side everywhere (fewer fighters: 2 vs 1, 1 vs 2, 1 vs 1 ...).
- Below: the Duel's own "Battle Settings" (the COM level there, one level for all) AND a further sub-menu with the MOD's
  options: New mechanics, Revive, Fusion (Time 30 / 60 / no limit, Buffs on / off), CPU assists clashes.
- The last modes / players / characters are remembered (`tt_*` settings).
- For now ONLY up to 4 fighters at once (1 vs 1, 2 vs 1, 1 vs 2, 2 vs 2 with or without humans, free-for-all of 4);
  anything with more than 4 fighters, 3 screens, or controllers 3 / 4 is disabled now (added later by the user).
- Character select: the game's TEAM select (two sides, blue top / red bottom), cut to 2 per side; each human takes the
  slot they pick, the others are CPU.
- Free-for-all of 4 (the user: it exists in the ISO).
- For teams of more than 2 (later, noted only): revive goes to the FIRST teammate knocked out, or a random one
  (deterministic, the simulation's generator) when there is no order; fusion: one fused fighter per team at a time,
  always between 2.
- Online (design only): the room's owner sets the rules.

## 1. Verified / inferred facts behind it

### 1.1 Main menu item and icon

- The main menu is a ring of up to 11 items (`MAINMENU_ITEM_MAX` 12 on the PC), one icon per item: an item shows its
  own icon (`MM_ICON(item)`); the PC's "Tenkaichi Budokai Online" item (11) shows item 4's icon ("Dragon Net Battle",
  the Wii's online mode, never listed by the PS2 game; the PC lists it only with F1 > Online > Advanced) [VERIFICADO
  menu_a.c 13, 208-233].
- So every icon of the plate sheet is an item's. An icon "not used by the menu" today is only Dragon Net Battle's when
  that item stays hidden -- and TBO already borrows it [VERIFICADO]. Candidates (capture `$s\r118_main.png`):
  1. **Dragon Net Battle's icon** (the satellite / globe, item 4): unused while item 4 is hidden, but TBO shows it; the
     user decided earlier to hide the vanilla TBO entry "when the time comes" (TAGTEAM_ONLINE_LOBBY_DESIGN.md
     2026-11-07) -- then it is free for Tag Team. [VERIFICADO the icon; the TBO decision is the user's]
  2. **The main menu heading's dragon emblem** (top left of "Main Menu"): a heading picture, never a plate icon
     [VERIFICADO in the capture; INFERIDO that it can be cut into the plate's icon size without a new asset: it is a
     different texture and size].
  3. **Duel's own icon (the scouter)**: the closest in meaning (Tag Team is a Duel), but it IS used by Duel.
  Recommendation: 1 if TBO is hidden now; else 2.

### 1.1b The icon, final (user: Dragon Net Battle's icon, the TBO entry stays)

- The conflict: TBO already shows item 4's icon (`MM_ICON`), and Tag Team goes right after Duel, so the ring would show
  Duel, **Tag Team, Tenkaichi Budokai Online** with the same picture twice, side by side [VERIFICADO: TBO is inserted
  right after Duel, menu_a.c 218-232].
- Options, cleanest first:
  1. **Share the icon** (Tag Team and TBO both on cell 4): one line (`MM_ICON` maps the new item to 4 as it does TBO);
     the plates still differ by their labels; the cursor's animated icon (the "play" sheet, row 4) is the same too.
     Cost: none; look: two identical icons in a row.
  2. Move TBO to another icon: there is no free cell to move it to -- every one of cells 0..10 is an item's
     [VERIFICADO]; the static sheet is a 4 x 3 grid read as `(icon % 4, icon / 4)`, so a 12th cell (11) exists in the
     texture's layout [VERIFICADO the arithmetic] but whether it holds a picture or is empty is not known
     [INFERIDO: to look at in p120; the animated sheet has rows for icons 0..10 only as far as the code reads].
  3. If the shared icon looks wrong in the capture: the dragon emblem of the "Main Menu" heading for Tag Team
     (candidate 2 of 1.1; candidate 3, Duel's scouter, would repeat Duel's icon right next to Duel -- worse).
- Recommendation: **1 (shared)**; p120 delivers the window capture of the ring with both and, beside it, the same
  ring with option 3 (the dragon emblem), so the user picks on the picture.
- The item's label "Tag Team" on the plate (purple letters) is composed from the disc's own letters of the main menu's
  labels (`MenuLabels_MainItem`, the TBO precedent): T (from "Tour"), a, g (from "Dragon"), e, m (from "Ultimate") are
  all on the main menu's plates [INFERIDO from the visible labels; the composer logs a missing letter].

### 1.2 "Versus Menu" -> "Tag Team" (the orange title of the Duel screen)

- The title is a picture of the Duel archive (capture `$s\r118_duel.png`), not text [VERIFICADO].
- Composing "Tag Team" in that orange style needs letters from the ORANGE titles: "Main Menu" and "Versus Menu" give
  M, a, i, n, e, u, V, r, s; missing: capital **T**, lowercase **g**, lowercase **m**. They exist in other screens'
  orange titles (e.g. "Dragon History" -> g, "Ultimate Battle" -> m, t; a capital T in "Training" / "Tournament"-style
  titles) [INFERIDO: other screens' titles not captured in this part].
- Solutions without new game assets, in order:
  1. a heading composer like `MenuLabels_MainItem`, reading the orange titles of the other menu archives (the same
     letter cutter, port/src/gs/namefont.c) [INFERIDO feasible: same technique, more archives];
  2. "TAG TEAM" in capitals only if all the capitals exist in the orange titles (to check);
  3. the F1 > UI Menu font path, which already redraws labels in a TrueType font when a Menu font is chosen (but with
     "Original" the disc picture would stay: not enough alone).
  Recommendation: 1 (checked letter by letter in p119; the log names any missing one).

### 1.3 The Duel menu (mode 38) [VERIFICADO, MENU_RECON 1.1 / 2.1 / 2.2 / 2.5]

- One Flash movie: top plates 1P VS COM / 1P VS 2P / COM VS COM / Battle Settings; a type panel (Single / Team / DP);
  a DP panel of 3 rows; the settings (5 rules + Default) with value pickers; only pad 0 drives it.
- A movie cannot grow (no new rows / windows); its clips can be hidden, relabelled (labels are 32-px texture rows chosen
  by UV, `labels/<lang>.json`) and anything more is drawn by the port over it (`Ps_*` kit, the game's IconWin / MsgWin).
- The three top branches map 1:1 onto the user's three branches; the type panel (3 rows) and the DP panel (3 rows) are
  the two places for the "sub-panels of modes" (relabelled rows) [VERIFICADO the panels; INFERIDO the relabelling look].

### 1.4 Battle Settings has no free row

- The settings window has 5 rules + "Default" in the movie [VERIFICADO]. Options for the mod's options:
  - (a) a 5th top plate: impossible in the movie;
  - (b) **a prompt inside Battle Settings** ("Triangle: Tag Team options", the port's button pictures) that opens a port
    screen with the 4 rules + Fusion's 2 values (kit rows drawn over the same background) [VERIFICADO the kit exists];
  - (c) relabel the 4th top plate "Battle Settings" -> keep it, and add the mod options as a second page reached with
    Right from the settings list [INFERIDO: the settings level would need a page state].
  Recommendation: **(b)**.
- **Final (user): (b) with SQUARE, not Triangle** (Triangle is "back" in the game). Square is free on that screen
  [VERIFICADO: the Duel menu's input (menu_g_c.c 599-890, every level: top plates, type, DP, settings, value) reads
  only Up / Down / Left / Right, Cross (confirm) and Triangle (back) on pad 0; `PADG_SQUARE` is read nowhere in
  menu_g_b.c / menu_g_c.c nor by the port's code for that screen]. Square opens TAG TEAM OPTIONS from the settings
  list (not while a value is being edited); the prompt "Square: Tag Team options" is drawn with the game's button
  picture (as the revive prompt, p114).

### 1.5 The team select (mode 40) [VERIFICADO, MENU_RECON 1.1 / 3, menu_e_b.c / menu_e.h / menu_f.h]

- 7 Flash movies (0 background, 1 / 2 the two teams' member lists, 3 / 4 character reels, 5 / 6 plates); 2 sides
  (`TEAMSEL_SIDES 2`), each up to 5 members with its state machine (GRID / FORM / PLATE / PANEL / COLOR / TEAM / CUSTOM /
  DONE); one cursor per side on `gPad[side]` (41 reads); `players` = 0 (pad 0 picks side 0 then 1) / 1 (one pad per
  side, split screen) / 2 (pad 0 picks both); a team may be confirmed with ONE member (`memberCount != 0`): the natural
  2 vs 1 / 1 vs 2.
- Hand-off: `BattleSetup_SetRule / SetSide (control human / CPU, pad = side, memberCount) / SetMember / Finish`; with
  Tag Team `BattleSetup_FinishEx` caps at 2 members and takes member 1 of each side as fighters 2 / 3.
- Cutting to 2 per side: cap `memberCount` at 2 (the chips 3-5 left empty) [INFERIDO small].
- "Each human takes the slot they pick, the others CPU": with 2 pads, side A's cursor = P1, side B's = P2 (players 1);
  a side's second slot is CPU unless a second human is on that side (2 vs 2 with 2 humans per side needs pads 3 / 4:
  disabled now). The battle reads who controls each fighter from the match structure (`bt3_match.c` `sCtrl[4]`),
  which the menu fills (today only BT3_MATCH / BT3_SLOT*) [VERIFICADO the structure; the runtime filling is to build].

### 1.6 Free-for-all of 4: what the ISO has, what the port has

- ISO [VERIFICADO in BUILD_NOTES "Parche 194"]: FFA was added by the mod, not by the original game: a flag `G_FFA`
  (default 0, merged inert into the test ISO) over "1P vs 2P -> Team" (2 + 2): 7 "same side" branches forced to
  "different sides" (melee pairs, effect victims, beam / effect clashes, L3 cycles, auto-retarget, Solar Flare) and a
  "last standing" victory through one shared side-dead function; the 1P / 2P winner message is cosmetic (the
  survivor's original side). Menu integration was left pending there.
- Port today [VERIFICADO MATCH_SETUP_MODES section 5]: team = fighter % 2 everywhere (`chr->side`, the 2-entry
  BattleSide arrays, `Bt3TagTeam_GetOpponent`, `IsTeamOut`, `TeamHealth`, the effects' `i % 2 != j % 2`,
  `SetPair` / `SetClash` same-team guards, the HUD's own / rival banks, the AI target rules p103, revive / fusion /
  assist = the teammate `f ^ 2`).
- Needed: a team table `team[4]` in the match setup and every "same team" test through one
  `Bt3TagTeam_SameTeam(a, b)`; victory = last standing; time up = most health per fighter; the AI's target choice over
  3 enemies (p103 already handles 2); per-player pause / end menus (one menu per human, MENU_RECON 4).
- In FFA every fighter is its own team: no teammate -> **revive, fusion, the clash assist and "CPU assists" are off**
  [proposal, as the ISO had none]; the lone fighter's 1 vs 2 armour never applies.

### 1.6b Correction: the free-for-all IS in the user's Tag Team ISO, reached from the menu (part 119b)

Part 118 said "no menu integration" -- true only of patch 194 alone. The later patches of the user's mod integrated it
[VERIFICADO in dbz3_sc-main\ghidra\index\BUILD_NOTES.md, patches 194-215 and 232-234, and PENDING2.md; all merged in
the stable ISO `test_current.iso` = patches 143-240, "Merge ... 2026-10-21"; 211 was reverted]:

| What | How the mod does it | Patches |
|---|---|---|
| Menu path | Duel ("DragonNet" in the notes) -> **COM vs COM -> Team** -> the team select -> fight with `G_FFA` = 1 set automatically (only for that entry; every other mode leaves it as it was) | 200, 205 |
| Who plays | despite the name, **up to 4 HUMANS, no CPU, no AI**: it takes the same route as "1P vs 2P -> Team" (multitap pads; pad 2 picks side 1 in the select; actors 2 / 3 get pads 3 / 4) | 200-202, 204, 207, 234 |
| Sizes | the select's splits 1+1, 1+2, 2+1, 2+2 (2 sides x up to 2 picks); FFA in all of them (patch 200 only did 2+2, 208 the rest) | 208, 212, 214 |
| Hostility | every "same side" test forced to "different" (melee pairs, effect victims, beam / effect clashes, L3 target cycles, auto-retarget, Solar Flare); L3 never targets oneself | 194, 197-199 |
| Victory | K.O.: **last standing** (`CAVE_FFA_Gate` over the shared side-dead test); the 1P / 2P winner text is the survivor's ORIGINAL side (cosmetic); a double K.O. falls into the game's own "both K.O." path | 194 |
| Time up / ring out | NOT adapted: still `hp[0]` against `hp[1]` (side totals) -- a known limit the mod accepted | (item 18, open) |
| Camera / views | one quadrant per human (4, or 3 for 1+2 / 2+1); the victory pose, camera, voice and lips follow the real survivor, not the side's leader | 137-153, 212-215, 232, 261 |
| HUD | the per-quadrant HUD of the team mode (own / rival bank); no FFA-specific HUD | 138-140 |
| Team mechanics | revive OFF (210); the lone fighter's comeback armour OFF ("these are not teams", 209); fusion does not exist in the ISO; clash assists not mentioned for FFA | 209, 210 |
| Pause | the pause menu for pads 3 / 4 (later, for all team modes) | 241-250 |

What this defines for the port's free-for-all (p122):
- **The rules are the mod's:** last standing, everyone hostile, revive / fusion / assists / lone armour off (= the
  user's answer 5), the survivor poses. The port adds what the mod left open: time up by the most health per
  FIGHTER (not per side), and the result naming the winner (fighter / player), not "1P / 2P".
- **The menu path:** the user's own design (part 118) puts FFA under Players vs Players (humans) and COM vs COM
  (CPUs). The mod's path was COM vs COM -> Team with humans. Proposal: keep the part 118 design (the name matches who
  plays) -- humans in Players vs Players -> Free-for-all; CPUs in COM vs COM -> Free-for-all; mixed (2 pads + 2
  CPUs) in Players vs Players -> Free-for-all with the empty slots as CPU. [the user may prefer the mod's path:
  question 2 of section 6]
- **The port's starting point is not the mod's:** the port's two-side assumptions (section 1.6 above: `% 2`
  everywhere, `objId ^ 1` in the AI, the HUD banks) are code of its own, not the mod's hooks; the mod's list of 7
  hostility branches is the checklist of places to find in the port (p122's first step is that inventory, with a
  trace per place).
- Pads 3 / 4 are disabled for now (the user): the port's FFA of 4 starts with up to 2 humans + CPUs, or 4 CPUs.

## 2. Mock-ups (text)

### 2.1 Main menu with the item

```
  Main Menu
     Options
   > Dragon History
     Ultimate Battle
     Dragon World Tour
     Duel
     [icon] Tag Team          <- new, after Duel (plate label composed from the disc's letters)
     Tenkaichi Budokai Online
  "Team battles for up to four fighters."   (message window line, port text)
```

### 2.2 The Duel screen renamed

```
  [icon]  Tag Team                 <- the orange title, composed (1.2)
  > PLAYERS VS COM        ( 1P VS COM plate, relabelled )
    PLAYERS VS PLAYERS    ( 1P VS 2P )
    COM VS COM
    Battle Settings       ( Square: Tag Team options -> 2.4 )
```

### 2.3 The three mode sub-panels (the type panel's 3 rows; "up to" = fewer may be picked in the team select)

```
  PLAYERS VS COM                     PLAYERS VS PLAYERS                   COM VS COM
  > 1 Player   (up to 2 vs 2)          > Player + COM  (2 vs 2, one human  > Team  (up to 2 vs 2 CPU)
    2 Players  (same team, split,         per side, each picks its CPU)     Free-for-all (up to 4 CPU)
                up to 2 vs 2)            2 vs 2 humans  [grey: pads 3/4]
    3 Players  [grey: > 4 fighters /     Free-for-all  (up to 4: 2 pads
                3 screens]                  now, others CPU)
```
Disabled rows (more than 4 fighters, 3 screens, pads 3 / 4): **visible in grey** with "Coming later" ("Próximamente"
in Spanish) in the message window -- **decided by the user** (recommended: the user sees what is planned; a grey row is the movie's own "unavailable" look, as "1P VS 2P"
without a second pad [VERIFICADO DuelMenu greys it]).

### 2.4 Battle Settings + the mod's options

```
  Battle Settings (the game's, unchanged)             TAG TEAM OPTIONS (port screen, kit rows over the same background)
    Time limit        [ ... ]                          > New mechanics         [ ON  ]
    COM level         [ ... ]   (one level, all CPUs)    Revive                [ ON  ]
    (the game's other 3 rules, as they are)              Fusion                [ ON  ]
    ...                                                    Fusion time         [ 30 s / 60 s / No limit ]
    ...                                                    Fusion buffs        [ ON  ]
    Default                                              CPU assists clashes   [ ON  ]
  [Square] Tag Team options   (the game's picture)       Restore defaults
                                                       Triangle: back to Battle Settings (saved on leaving)
                                                       Applies to the next battle; Fusion time / buffs also to the
                                                       next fusion of a battle in progress. Online: the room's owner.
```

### 2.5 The team select cut to 2 per side

```
  +-------------------------------- TEAM A (blue, top) ----------------------------------+
  |  [Goku (Early)  P1 ]  [Krillin   CPU ]                                                 |
  +-------------------------------- TEAM B (red, bottom) --------------------------------+
  |  [Vegeta        P2 ]  [Piccolo   CPU ]                                                 |
  +---------------------------------------------------------------------------------------+
  - "up to 2": a side may be confirmed with 1 (2 vs 1, 1 vs 2, 1 vs 1)
  - P1 drives Team A's cursor, P2 Team B's (Players vs Players); in Players vs COM P1 picks both sides (players 0);
    a second human on the same side (2 Players, same team) takes slot 2 of Team A (controller 2), slot 1 of B = CPU
  - free-for-all of 4: the same screen, the 4 slots are 4 teams (A1, A2, B1, B2 shown as is; the HUD / results treat
    each as its own team)
```

## 3. Persistence

- Rules: the current keys and defaults (`new_mechanics` 1, `revive` 1, `fusion` 1, `fusion_time` 30, `fusion_buffs` 1,
  `assist_cpu` 1); "Restore defaults" writes them; `BT3_*` still override one run.
- New: `tt_branch`, `tt_mode`, `tt_slot0..3_ctrl` (P1 / P2 / CPU / none), `tt_slot0..3_chara` / `_costume` (the team
  select's last picks: the game already keeps them per visit in `gTsProgress->team[2]` [VERIFICADO]; `tt_*` keeps them
  across runs).
- The COM level stays the game's Battle Settings value (`gSaveData->rule[]`, saved by the game).

## 4. Online (design only)

The room's owner sets the rules in the Tag Team lobby; they travel in the lobby's STATE / GO and become an immutable
`TtRules` on every peer (TAGTEAM_ONLINE_LOBBY_DESIGN.md 4.3); revive / fusion stay off online until the lobby carries
them (the code forces them off online today [VERIFICADO bt3_newmech.c]); the options screen of 2.4 is the owner's page.

## 5. Parts (p120 on, renumbered in part 119b: p119 was the PERFECT rule), risks, tests

| Part | Content | Test | Risk |
|---|---|---|---|
| p120 | Main-menu item "Tag Team" right after Duel (icon: Dragon Net Battle's shared with TBO, plus a capture of the dragon-emblem option, 1.1b; plate label composed) -> the Duel screen in "Tag Team" mode: orange title composed (1.2), branch plates relabelled, the mode sub-panels (2.3) with grey "Coming later" rows, Battle Settings + **Square** -> TAG TEAM OPTIONS (2.4) writing the settings | pad recordings of the menu path (BT3_PAD_PLAY); window captures of each screen; the settings file before / after; Duel (vanilla) unchanged (capture + SYNCTEST) | medium: the orange title's letters (fallback: capitals / Menu font); the movie's relabelling; leaving the Duel screen in its vanilla state when entered from Duel |
| p121 | Runtime fight + team select: the chosen branch / mode fills the match setup at run time (`bt3_match.c` ctrl / chara, not only env); the team select in "Tag Team" mode (cap 2 per side, pads by branch, a 1-member side = absent slot); Start builds the battle (split screen when 2 humans); `tt_*` remembered | recordings of each mode reaching the fight; the same fights as the BT3_MATCH presets (smoke); restart / "Fight again" / back to the menu | medium: the team select's 7 movies and its pad reads (41) |
| p122 | Free-for-all of 4 (the mod's rules, 1.6b): team table + `Bt3TagTeam_SameTeam` at every "same team" test (inventory first, checked against the mod's 7 branches), last standing, time up by fighter, the AI's target over 3 rivals, revive / fusion / assists / lone armour off, the survivor poses, result naming the winner; menus: Players vs Players -> Free-for-all (up to 2 pads + CPUs) and COM vs COM -> Free-for-all | headless com FFA traces (who hits whom, victory, time up); window captures; SYNCTEST + the team modes' smoke unchanged | high: the "% 2" assumption is in many places |
| p123 | Per-player pause / end menus (one per human, in its own view; the winner's end menu) | recordings with 2 pads | medium |
| later | pads 3 / 4 (PADS_3_4.md), 3 screens, more than 4 fighters, teams of 3 (revive / fusion rules noted in section 0) | -- | the user adds them |

## 6. Answers (part 118's questions) and the questions left

Answered by the user: 1 Dragon Net Battle's icon, TBO stays (1.1b); 2 right after Duel; 3 grey + "Coming later";
4 Square (1.4); 5 FFA without revive / fusion / assist; 6 FFA after the team modes (p122).

Left (with my recommendation):
1. The shared icon (Tag Team and TBO both with Dragon Net Battle's) or the dragon emblem for Tag Team? **Shared**;
   decided on p120's capture.
2. The free-for-all's place: the part 118 design (Players vs Players -> Free-for-all for humans, COM vs COM ->
   Free-for-all for CPUs) or the mod's path (COM vs COM -> Team = free-for-all with humans)? **The part 118 design**
   (the names say who plays); the mod's path can be added as a shortcut if wanted.
3. Time up in free-for-all: the fighter with the most health wins (the mod never adapted it)? **Yes.**

## 7. Implemented in part 120 (the user approved the final version)

- Main menu: item "Tag Team" (12) right after Duel, before Tenkaichi Budokai Online; icon Dragon Net Battle's, shared
  with TBO (the user's choice); its label "Tag Team" in the disc's lettering, composed from the main menu's own labels as
  TBO's is (menu_labels.c / menu_text.c), written into a THIRD label sheet of each plate state: a copy of the second
  sheet (its own pixels) whose free row 3 holds "Tag Team"; the plates show it as their texture 2 (the movie draws a
  texture by entry, tex + n * 0x40, uploaded per quad: FlashDraw_UploadTex). No voiced line (as TBO).
- Choosing it opens the duel menu (mode 38) with gPortTtMenu set (src/menu/port_ttmenu.c; cleared when the main menu is
  set up again). Duel from the main menu is the game's own, unchanged (capture: "Versus Menu", Single / Team / DP).
- Title: the icon window's words ("Versus Menu") hidden, its emblem kept, "Tag Team" written in their place in the main
  menu's heading style (Ps_Heading, the TrueType heading of the TBO screens). FALLBACK used, not the composer: the disc's
  orange titles of this screen lack T, g and m, and composing a heading from other archives' titles was not attempted.
- The three branches are the duel menu's own plates (1P VS COM, 1P VS 2P, COM VS COM; their disc lettering kept). Their
  battle-type window lists the branch's modes in the Battle font (the clip's own lettering hidden: a one-texel texture
  rectangle; ours written at the clip's origin from a draw callback; white, gold under the cursor with the clip's own
  fade, grey when not available):
    1P VS COM: 1 Player | 2 Players, one team | 3 Players (grey)
    1P VS 2P: Player + COM a side | 2 Players a side (grey: controllers 3 / 4) | Free-for-all (grey, p122)
    COM VS COM: Team | 3 vs 3 (grey: more than 4 fighters) | Free-for-all (grey, p122)
  The message window says what each row is ("up to 2 vs 2", fewer can be picked), "Coming later." with the reason for a
  grey row (the game's font, MsgWin_PortDrawString); the guides' Single / Team / DP lines are not played there.
- Choosing an available mode saves it (tt_branch, tt_mode0..2) and the window says "Mode saved. The fight from this
  menu comes in the next update."; nothing leaves the menu (DECISION, the safest: the game's team select as it is would
  set up a plain duel team battle, not the mode chosen). A grey row: the error sound. The menu opens on the saved
  branch and mode. The duel's own cursors (gProgress) are left alone.
- Battle Settings: the game's own (COM level, etc.). SQUARE there (not while a value is edited; unused by the screen:
  verified) opens TAG TEAM OPTIONS over it: New mechanics, Revive, Fusion, Fusion time (30 s / 60 s / No limit), Fusion
  buffs, CPU assists clashes (On / Off), Restore defaults. Left / Right (or Cross) change, Cross on Restore defaults,
  Triangle back (written to bt3_settings.txt). The same keys and defaults as before (new_mechanics, revive, fusion,
  fusion_time, fusion_buffs, assist_cpu: 1 1 1 30 1 1); they apply as already defined (the next fight started from the
  menus; Fusion time / buffs also the next fusion of a fight going on); BT3_* still override. Lines in the Battle font;
  the prompt "Square: Tag Team options" at the message window's lower right; the window and the buttons are the kit's
  pictures (tbo/ui, the TBO screens' own, no new art).
- Font kind 3 (the Battle font) added to the PC screens' TrueType lines (menu_text.c / tbo_text.c, Ps_SetFontKind);
  Ps_PageIdentity (the kit over a game screen's own 512 x 448).
- Testing hooks: BT3_TRACE_TTMENU (the ring's items, the modes chosen, the options changed), BT3_TRACE_TTROWS,
  BT3_TRACE_CLIPS (a movie's clip names), BT3_TT_TITLE_DX / _DY, BT3_PAD_PLAY_MENU=1 (a pad recording starts when the
  main menu is first up). Launcher match_tests\mode_menu.cmd (the game on the main menu).
- Verified: a pad recording through every screen, window captures (w120b: main menu with the item, the Tag Team screen,
  the three branches' windows, a grey row's message, "Mode saved", Battle Settings with the Square prompt, the options
  with values changed and restored, back to the main menu, Duel unchanged); the settings file afterwards (tt_branch=0,
  tt_mode0=0, revive=0 after Restore then Revive off, the others the defaults).
- Deviations from the mock-ups, all kept small: the plates keep the game's own labels (1P VS COM / 1P VS 2P / COM VS
  COM) instead of "PLAYERS VS COM" etc. (relabelling them needs letters the disc's plates do not have); the title is
  the TrueType heading fallback (1.2, option 3's idea), not the composer; the options screen is a kit window over
  Battle Settings (2.4's mock-up), not a page of the movie.
- Next (p121): the fight from this menu: the saved mode fills the match setup at run time, the team select cut to 2 a
  side, Start.

## 7b. Part 120b: the texts in the Menu font

- The user (after p120): the new texts must be the game's menu lettering as the port draws it, the F1 > UI "Menu font"
  (DejaVu Sans Condensed Bold here); the main-menu item looked lower resolution than its neighbours.
- What the Menu font is [VERIFICADO port/src/gs/menu_text.c, menu_labels.c]: the port REDRAWS the disc's menu label
  textures. The catalogue (gamedata/game-text/labels.tsv, made once from the disc) lists every label texture by the
  FNV-1a hash of its decoded pixels, with each row's place, size and colours; when the renderer decodes a texture
  whose hash is listed, every row is drawn again by menu_text_row() with the Menu font (sFont) in that row's colours, 4x
  the disc's pixels. That covers the main menu's items and heading, the duel menu's plates (1P VS COM ...), battle
  types, Battle Settings rows and values. "Original" keeps the disc's art. The message window's text is the game's
  text box (its own font path), not a label.
- What p120 used instead: the item's "Tag Team" was the disc's letters composed into a THIRD label sheet the catalogue
  does not list, so it was never redrawn (the disc's 512 x 32 pixels: the lower resolution the user saw); the mode
  rows, options and prompts were the PC screens' TrueType lines (tbo_text.c) in the Battle font (Anton); the title was
  Ps_Heading (the Menu font in the main menu's heading style: kept, the user is happy with it).
- p120b:
  - Item: the third sheet's rows are added to the label list at run time (menu_text.c tt_rows_add): the second sheet's
    rows of labels.tsv under the copy's hash, made from the disc the same way the catalogue makes the second sheet's
    (menu_labels.c, MenuLabels_TagTeamSheets). The item goes through exactly the neighbours' path (same function,
    font, colours, resolution) and follows the Menu font; nothing is written to labels.tsv.
  - Mode rows, TAG TEAM OPTIONS (labels, values, arrows), the prompts: drawn as the duel menu's own labels
    (MenuText_LabelRender: menu_text_row with sFont and the place / colours of the battle-type row "Single Battle" of
    labels.tsv, as it is and while chosen; tbo_text.c kinds 3 / 4; Ps_Label). A grey row is that label at 0.4 of its
    colour (the game's own dimming of "1P VS 2P" without a second controller). With Menu font "Original" these use the
    first Menu font of fonts.tsv (the disc has no art for our words); without a catalogue, the kit's lines.
  - The chosen row's animation (the user): each row is drawn with its clip's matrix across and down APART (p120 drew
    it uniformly from the down scale; only the longest row, squeezed to its width, looked right): the chosen row
    squashes down only, as the game's. TAG TEAM OPTIONS' chosen row follows the chosen Battle Settings row's own
    animation, read from its clip (measured: across 1.000, down 1.00 to 1.25 and back: down only too).
  - Message window lines: the game's text box again (MsgWin_PortDrawString), as every other line of that window.
  - The Battle-font line kind of p120 removed (Ps_SetFontKind, kind 3 of menu_text.c / tbo_text.c).
  - Texts unchanged ("2 Players, one team", "CPU assists clashes", ...); TAG TEAM OPTIONS' heading in the title's
    heading style.
- Verified: window captures with DejaVu Sans Condensed Bold and with Fira Sans Condensed Bold (r120b_*.png): the item
  next to Duel / TBO, the rows next to the plates, the options, all following the font; no text cut (the options at
  0.72 of the label's capitals, values squeezed to 84 units at most); frame strips of the animation (r120b_anim_row1,
  _row2, _options: the width stays, the height pulses). SYNCTEST 0 diffs (58 / 59 points compared: the runs were
  slower on a busy machine; the earlier parts compared 64 / 67).

## 7c. Part 120c

- Main menu's message window with "Tag Team" chosen [VERIFICADO src/menu/menu_a.c]: the other items' lines are the
  four guides' VOICED lines (voiceLine = item * 4 + guide + 0x10: the subtitle of the line, from the screen's text file,
  section 28, drawn by MsgWin_Draw; a guide is picked at random when one line ends). "Tag Team" has no voice, so its four
  lines are written by the same text box (MsgWin_PortDrawString: the same window, letters and port text path as the
  neighbours'), one after the other every 4 s while it is chosen, from the first; no random pick (no Rand call: the
  menus' random numbers are left as they were), no voice and no guide's mouth moving. The lines (English):
    "Team up! Up to 2 vs 2, with a friend / or the computer at your side."
    "Your teammate can revive you, and the two / of you can fuse into one fighter!"
    "In Battle Settings, press Square / to choose the Tag Team rules."
    "Every fighter for themselves: a free-for-all / of four is coming soon!"
  Languages: the port ships only English for its own lines (port/translations/port/en.json; no other language's file
  exists in the repository); the lines go through Port_TrLine, so a translations/port/<language>.json that has them
  gives them in that language, English otherwise.
- Menu font "Original" (F1 > UI): the Tag Team menu's lines (mode rows, TAG TEAM OPTIONS, prompts) and its headings (the
  title, "Tag Team Options") are DejaVu Sans Condensed Bold (fonts.tsv: dejavu/DejaVuSansCondensed-Bold.ttf, Menu use,
  shipped in fonts/), not the list's first Menu font (Fira); any other Menu font: that one, as before. The main-menu
  item keeps its disc letters with "Original" (as TBO). The log says "Tag Team menu: Menu font on "Original": its lines
  in DejaVu Sans Condensed Bold". (menu_text.c label_face, MenuText_TtHeading*; tbo_text.c kind 5; Ps_HeadingKind.)
- SYNCTEST: 0 diffs; the counts of points compared depend on how far a run gets in its 420 s, i.e. on the machine's
  load: the p120 binary itself, run again now, compares 58 / 59 (it compared 64 / 67 when it was made). p120c with 520 s
  compares 64 (p54sync_on) and 71 (p43sync_off), 0 diffs; with 420 s 57 / 58, 0 diffs.

## 7d. Part 121

- Choosing an available mode in the Tag Team menu (1 Player, 2 Players one team, Player + COM a side, COM VS COM
  Team) saves it (tt_branch, tt_mode0..2) and goes on to the game's TEAM select (mode 40), the character select of every
  Tag Team mode; the p120 "Mode saved" line is gone. The duel's own remembered top item / battle type (gProgress 0x620 /
  0x624, the same words the team select reads as "players" / battle type) are kept aside and given back at the main
  menu, so the Duel from the main menu is the game's as before. [src/menu/port_ttmenu.c]
- Who picks (the game's own team-select rules, by its "players" = the branch): 1P VS COM -> controller 1 picks both
  sides (one after the other, as the game's 1P VS COM team battle); 1P VS 2P (Player + COM a side) -> controller 1 picks
  the top (blue) side, controller 2 the bottom (red) side, at the same time, each its own CPU ally; COM VS COM ->
  controller 1 picks both. The owners of the fight's slots are pad NUMBERS in one table (kTtCtrl: per mode, slots 0..3 =
  pad 0.., 9 CPU): 1 Player {0, 9, 9, 9}, 2 Players one team {0, 9, 1, 9}, Player + COM {0, 1, 9, 9}, COM Team
  {9, 9, 9, 9}. Pads 3 / 4 are not done (their rows stay grey).
- The slot bar: each side shows only the slots its fighters use, 2 (slots 3..5 are not drawn: their clips "mc_team_2..4"
  hidden every frame, TeamSel_Draw) and cannot be reached (Left / Right skip them, TeamSel_Input); after the 2nd
  fighter the cursor goes to END. END with 1 fighter is allowed (that side plays alone: 2 vs 1, 1 vs 2, 1 vs 1), except
  team A of "2 Players, one team" which needs its 2 (the game's "not allowed" sound). Blue on top, red at the bottom, the
  roster strip with "COM" / "2P" as in the game. [src/menu/menu_e_b.c, PORT blocks]
- The fight: the team select writes the battle (TeamSel_Run): split screen, the Battle Settings' rules (time, announcer,
  handicaps, ...), each side's leader on its pad or the CPU, members 0 / 1 = the side's two picks; the match setup is
  filled at run time (Bt3Match_SetRuntime: slot 2 / 3 = the second picks, or none when the side ended with one), so the
  fight is the Tag Team fight of the match setup: human on pad N, CPU partners with AI, teams 0 + 2 vs 1 + 3, the TAG
  TEAM OPTIONS rules, and the partners' CPU level = Battle Settings' COM level (BattleSetup_FinishEx; it was always 2).
  Cleared at the main menu, the duel menu and the team select's start, so a fight from the game's own menus stays the
  game's. Never with BT3_MATCH or online. The views' layout and the COM VS COM spectator are rebuilt for each fight.
- Remembered: each side's two picks (grid cursor, form, item plate, colour) in tt_ts<side><member>_col / _row / _form /
  _plate / _color, written when the team select is left with a fight; read when it opens from the Tag Team menu. The
  duel's own remembered team is not touched. Stage / music: the game's remembered ones (shared with the duel).
- Back: Triangle, the game's way: inside the select as the game; Triangle with no fighter chosen on the first side leaves
  the select -> the Tag Team
  menu (mode 38 with the Tag Team menu still on).
- After the fight (the game's post-battle choices, Progress_Main [VERIFICADO by reading src/menu/menu_a_b.c, not run]):
  Retry -> the same fight again (the match setup stays); Character select -> the team select of the same Tag Team mode
  (gProgress->mode 40, the mode is kept); the versus menu -> the Tag Team menu; Main menu -> the main menu (everything
  Tag Team cleared, the duel's choice back).
- Tests (window-only captures, one game window at a time, pad recordings tt121_*.pad, BT3_PAD_PLAY_MENU=1):
  1 Player 2 vs 2 (match log "slot 0 0, slot 1 9, slot 2 9 (chara 13), slot 3 9 (chara 29)"); 2 Players one team: END
  with 1 refused on team A, then 2 vs 1 with controller 2 as slot 2 (split screen of the two humans); Player + COM:
  1 vs 2, controller 2 picking the red side, 2 human views; COM VS COM Team 1 vs 1 (observer view). Selection captures
  for 1v1 / 2v1 / 1v2 / 2v2 and one fight frame each in <scratchpad>\p121_caps; tt_ts* keys written (checked in the
  run's settings copy).
- Only the user can judge: the feel of the select with 2 slots (END stays at its place at the right of the bar, the
  gap of the 3 hidden slots left empty), whether "2 Players, one team" should let controller 2 pick its own fighter
  (today controller 1 picks all, as the game's 1P VS COM), the post-battle paths (read in the code, not run to the end of
  a fight), real controllers.
- Launchers: match_tests\mode_menu.cmd (text updated), match_tests\mode_menu_select.cmd (new: how the select works).
- SYNCTEST (520 s, one at a time): 0 diffs, 64 points compared (p54sync_on) and 88 (p43sync_off).

## 7f. Part 122: pads 3 / 4, START to join

- Pads 3 / 4 (players 3 / 4): CONTROLLERS ONLY (the keyboard stays players 1 / 2).
  - Game side [src/sys/pad.c, game_pad.c, include/sys/pad.h]: gPad stays the game's 2 (its place in the game's memory is
    fixed); pads 2 / 3 are gPortPadExtra, reached with Pad_Ptr / PAD_AT; Pad_Init opens 4 sockets, Pad_Update reads 4,
    Pad_SetRepeat sets 4. The game's own loops over PAD_COUNT (its menus, the replay, the vs screens) keep meaning the
    two ports. BtlChar_GetPad -> PAD_AT(chr->pad) (fighters on pads 2 / 3); BtlChar_Reset accepts test_pad_actor /
    match pads 0..3.
  - Port input [port/src/gs/gs_input.c]: 4 players: padslot_p1..p4 (players 3 / 4 default to the 3rd / 4th controller in
    SDL's order: backward compatible, no key changed), pad_p3_* / pad_p4_* bindings, deadzone_p3/p4_*, vibration_p3/p4
    (rumble works for 3 / 4 the same way); keyboard keys only for players 1 / 2 (key_p3/p4_* never read or written).
    stderr lists the controllers when the list changes ("bt3: controllers: N connected" / "controller k: name -> player
    n"). Hot-unplug: the list is refreshed about once a second; each player KEEPS the controller it got (by SDL's id,
    not its place in the list): pulling out controller 3 leaves player 3 without input (idle) and player 4 still on
    controller 4 (before, the controllers after it moved up one place); a controller plugged in again goes to the player
    who has none. Choosing a controller in F1 starts again from the list. Nothing crashes (tested with a virtual
    controller pulled out mid-fight).
  - F1 > Controls [port/src/gs/ui.cpp]: Player 1 / 2 / 3 / 4 (same widgets: controller choice, sticks / triggers /
    vibration, bindings); for players 3 / 4 the keyboard column says "controller only". The Tag Team test controllers
    list has Controller 3 / 4.
  - Match setup [port/src/bt3_match.c]: Bt3Match_Pad returns 0..3 (p3 / p4 slots are humans now; BT3_MATCH=2v2_4h plays
    with 4 controllers).
  - Tag Team menu [src/menu/port_ttmenu.c]: 1P VS 2P > "2 Players a side" enabled ({0, 1, 2, 3}: players 1 / 3 team A,
    2 / 4 team B, 4 views; each side needs its 2 fighters). "3 Players" stays grey (3 humans on one team = more than 2 a
    side, i.e. more than 4 fighters / 3 screens, as the proposal says); the free-for-all rows stay grey (p123).
  - START to join [menu_e_b.c, port_ttmenu.c]: on the Tag Team menu's team select, START on a controller (players 2..4)
    that plays no slot takes the first free COM partner slot the mode allows (1 Player: its ally; Player + COM a side:
    either ally); "START  Press to join" (the START button picture + the game's menu letters, breathing like the revive
    prompt) shows on each side with a free slot, "Player N joined!" / "Player N left" replaces it for 2.5 s; START again
    (before the fight) gives the slot back to the COM. The player who owns a side's second slot picks it (grid, form,
    plates); on the slot bar with the cursor on that slot both that player and the side's own pad answer; END stays the
    side's own pad's. Modes with all their human slots filled show no prompt.
  - Pause [hud_e_d.c, hud_0_b.c, hud_0.c]: players 3 / 4 may pause a Tag Team fight (stops it for everyone); the menu is
    the game's own of that player's SIDE (per-player pause / end menus: p124) and that player's buttons drive it too.
    The end-of-fight menu: as the game does (pads 1 / 2).
  - Recording [port/src/plat_stub.c]: BT3_PAD_REC writes version 2: a 16-byte header "BT3PAD2\0" + ports per frame (4)
    + 4 zero bytes, then 4 reads of 18 bytes a frame. BT3_PAD_PLAY reads both: a file without the header (every older
    recording, the tests' pads) is version 1, 2 ports a frame, players 3 / 4 idle. Online packets unchanged (pads 2 / 3
    idle online; phase E).
  - Testing switches: BT3_VPADS=<n> (n virtual SDL controllers, the real ones left out), BT3_VPAD="frame:pad:button,...",
    BT3_VPAD_HOLD="frame:pad:button:frames,...", BT3_VPAD_UNPLUG="frame:pad" (frames = game frames), BT3_UI_PLAYER=<n>
    (F1 > Controls opens on player n).
- Verified (compact): (a) 4 virtual controllers, BT3_MATCH=2v2_4h: each fighter's input word follows its own controller
  (BT3_TRACE_INPUT); (b) START to join: player 3 joined "1 Player" (log "player 3 (controller 3) joined slot 2", match
  log slot 2 = pad 2), picked its fighter, its fighter took its Square in the fight; captures of the prompt and the notice;
  (c) F1 > Controls with Player 3 / 4; (d) a virtual controller pulled out mid-fight: no crash, the list printed again,
  player 3 idle and player 4 still on its own controller; (d2) player 3 paused a 4-human fight with START ("bt3: pause:
  START of player 3 (pad 2): it plays a fighter: the pause opens"), moved the game's pause menu with its d-pad and
  closed it with Cross on Continue Battle;
  (e) old 2-port recordings replay (SYNCTEST's duel_2p_clean.pad, the user's p121 recording) and a version-2 recording
  replays the same inputs. SYNCTEST: 0 diffs, 64 points compared (p54sync_on) and 83 (p43sync_off), 520 s each, one at a time.
- Only real hardware shows: the controller order the OS / Steam Input gives, XInput's 4-controller limit (a 5th XInput pad
  is not seen), hot-plug during a fight with real devices, two identical controllers keeping their order across restarts
  (SDL lists them by connection), rumble on 3 / 4.

## 7g. Part 123: per-player pause, team-wide result menu

- The pause / result menus of a Tag Team fight (src/battle/hud_e_d.c, hud_0.c, hud_0_b.c; nothing changes without the
  match setup: vanilla Duel and tagteam=0 are the game's).
- Pause, PER PLAYER: START of any human opens it (players 3 / 4 and a player on a side that is not its own port, e.g.
  player 2 on team A of "2 Players, one team"). Only the player who opened it drives it (before: that side's port drove
  it too). "View Skill List" shows THAT player's fighter's list (the fighter its pad plays in the match setup, its real
  object: hud_0.c PauseMenu_PortSkillObj with BtlPause_PortMenuOwner); checked: player 3 on Krillin saw Krillin's
  (Afterimage Strike, Expanding Energy Wave, Destructo Disc), player 1 on Goku saw Goku's.
- Result menu, PER TEAM: the game gives it to a side (the winner's; the human side when the winner is a CPU: part
  "BtlSeq_SetResultPad"; a draw: the game's own choice of side); every human of that side's TEAM drives it: the side's
  port and the pads of its fighters. Rule when two of them press: their buttons are joined (OR) in one word, so either
  can move or confirm; two presses in one frame count as one; the game's own menu engine (one word a frame) does the
  rest. The Yes / No questions (Return to Character Select ...) are the same engine: the same team. Checked: winners
  0 + 2, player 3 (pad 3) moved to Return to Character Select, confirmed, Yes; winners 1 + 3, player 4 did the same.
- The orange title "1P PAUSE" / "2P PAUSE": a PICTURE, not letters. It is the item text of the menus' first row
  (BtlMenuItem.text per controller port, value -1 / -2 = sheet row 0 / 1, data at 0x2C5190 for the pause menu and
  0x2C52B8 for the result menu: both use the same two rows), drawn by BtlMenu_DrawPart from sheet entry 0 of the battle
  menus' sprite sheet (common file, 256 x 32 rows); the menus' data use rows 0..3 only (two more titles of other
  menus); no menu has a 3P / 4P row and nothing on the disc draws one. So 3P / 4P cannot be made with the game's own
  look: implemented the fallback the user asked for: the title is the pausing player's fighter's SIDE's: fighters 0 / 2
  (team A) "1P PAUSE", fighters 1 / 3 (team B) "2P PAUSE"; the result menu shows the side it was given to.
- Testing: BT3_TRACE_PAUSE=1 prints who opened the pause and whose skill list is shown; "bt3: pause: START of player N"
  is printed every time players 3 / 4 (or a player off its side's port) pause.
- SYNCTEST: 0 diffs, 64 points compared (p54sync_on) and 78 (p43sync_off), 520 s each, one at a time.

## 7h. Part 124: fixed leaders + START to join

- The Tag Team modes around FIXED leaders and START to join (the user's decision; src/menu/port_ttmenu.c only):
  | Plate | Window | Team A (leader) | Team B (leader) | Who can join (START) | Filled by the COM |
  |---|---|---|---|---|---|
  | 1P VS COM | none: straight to the character select | player 1 (controller 1) | COM | controllers 2, 3, 4 -> team A's partner (one place: max 2 a side) | team B, and team A's partner while nobody joined |
  | 1P VS 2P > Players vs Players | rows: Players vs Players, Free-for-all (grey, p125), 3 vs 3 (grey) | player 1 | player 2 | controllers 3 / 4: the first -> team A's partner, the second -> team B's; a freed place goes to the next joiner, A first | the partners nobody took |
  | COM VS COM > Team | rows: Team, Free-for-all (grey, p125), 3 vs 3 (grey) | COM | COM | nobody | everything |
  Players 1 / 2 of Players vs Players are fixed: they cannot join or leave. START again (before the fight) gives a joined
  place back to the COM. A side cannot END with fewer fighters than its humans (the game's "not allowed" sound). START
  from a controller that may join when every place it could take is taken: "Team full" / "Teams full" (the notices'
  look). Leaders pick their side's COM slots as before; a joined player picks its own slot.
- Removed: the rows 1 Player, 2 Players one team, 3 Players (1P VS COM has no window now), Player + COM a side and 2
  Players a side (now just Players vs Players). Remembered rows (tt_mode0..2) that are gone or grey fall back to the
  first row (old settings files keep working); the tt_ts* picks are kept.
- The message window: each plate has its own line (the guides' voiced line is not said in the Tag Team menu: it would
  not match): 1P VS COM "You lead your team against the COM. Friends join your team: START.", 1P VS 2P "Players 1 and 2
  lead a team each. Players 3 and 4 join: START.", COM VS COM "Watch two COM teams fight. (up to two fighters a side)";
  the rows: the same for Players vs Players, the old lines for Team and the grey rows.
- A 3rd row stays in the 1P VS 2P window (3 vs 3, grey) because the game's window has three row plates: an empty plate
  would look broken. (The user's later idea of 3 humans vs 3 COM fits there.)
- Tested (light, as asked): one short run per branch with recorded virtual pads: 1P VS COM (player 2 joined team A,
  fight, K.O., end menu Return to Character Select -> the team select, no crash); Players vs Players (players 3 / 4
  joined A / B, fight with slots {0, 1, 2, 3}); COM VS COM Team (a controller's START ignored, fight). Builds 103 stubs,
  smoke passed. SYNCTEST skipped: only the Tag Team menu's PORT code changed (port_ttmenu.c, menu-side only: nothing the
  battle simulation, tagteam=0 or the vanilla Duel runs).
- NOT tested: freeing a place and re-joining, "Team full", controller 2 pressing START in Players vs Players, real
  controllers.

## 7i. Part 125: free-for-all of 4

- FREE-FOR-ALL OF 4 (part 125), mirroring the ISO mod's G_FFA (patches 194..215, its real final state): every pair of
  fighters is hostile (the ISO's 7 "same side" branches: melee pairs, a super / blast's extra victims, the beam / effect
  clash gate, the L3 target cycling of every fighter, the automatic retarget at a knock-out, Solar Flare's blinding;
  here every port test of "same team / other team" goes through Bt3TagTeam_Foes: two different fighters are foes); the
  fight ends with ONE fighter standing (the ISO's CAVE_FFA_Gate: a side is out when nobody stands, or one stands and it
  is not that side's; none standing: the game's own double knock-out); revive, fusion and the lone fighter's armour are
  off (patches 209 / 210), the CPU / players' clash assists off (no allies); the final scene is the survivor's (patch 215).
  New mechanics: as the user's TAG TEAM OPTIONS say (dodge timing, vertical moves, ground throws, war counters: they
  are per fighter, not team rules). Gate: the Tag Team menu's free-for-all rows only (bt3_match.c Bt3Match_Ffa;
  BT3_MATCH_FFA=1 with BT3_MATCH for tests); tagteam=0 and vanilla Duel unchanged.
  | Row | Fighters | Controllers | Who picks | Views |
  |---|---|---|---|---|
  | 1P VS 2P > Free-for-all (players only) | 2..4, chosen with END on the select: team A's bar = fighters 0 / 2, team B's = 1 / 3; fighters take controllers 1..n in order (part 125b: two slots on each bar) | fixed: fighter n on controller n + 1; no START to join | each player its own slot | one per player: 2 split screen, 3-4 quadrants |
  | COM VS COM > Free-for-all (COM only) | 2..4 (END with one or two a side) | none (CPUs, the Battle Settings' COM level) | controller 1 picks every slot | the spectator view (R1 / L1 the followed fighter) |
- Time up: the fighter with the most health wins; a tie is drawn among the tied fighters with the game's own random
  numbers (Rand_Range, deterministic), once, at the moment the time runs out (btl_seq.c -> Bt3TagTeam_FfaTimeUp): there
  is no draw. A simultaneous knock-out of the last fighters stays the game's own (rare; not changed).
- PERFECT: per fighter (the p119 rule with a team of one): the K.O. notice is PERFECT when the winner never lost health
  (Bt3TagTeam_FfaNoteHurt per hit). The game shows PERFECT only for a K.O. (a time up shows its own "Time up").
- End menu: the winner's own controller only (fighter n -> controller n + 1), its Yes / No too; the COM free-for-all:
  controller 1 (as COM VS COM gives it). The menu's title is the winner's side's ("1P PAUSE" for fighters 0 / 2, "2P
  PAUSE" for 1 / 3: a picture). Pause: per player as part 123.
- A knocked-out player's view: after 60 frames it follows the next fighter standing (D-pad Left / Right: another one),
  the port's Tag Team spectator, every knocked-out fighter in a free-for-all; the ISO had no spectator.
- CPU targets with 3 enemies: the AI's target rules of part 103 (locks, K.O. fallback, HIT_BY, STALE, cooldown) take
  "every other fighter standing" as enemies (Bt3TagTeam_Foes in ValidEnemy, the next standing fighter as the default
  opponent, BtlAi_PortOpp through it): checked STALE switches to a fighter of its own old team.
- Option "1 vs 2 buffs" in TAG TEAM OPTIONS (setting lone_buffs, default on; BT3_LONE_BUFFS overrides; Restore defaults
  includes it): off = no armour, no rank buffs, no "up" icons for the lone fighter of a 1 vs 2; the fusion's buffs stay
  fusion_buffs'.
- 1P VS 2P window: its rows are Players vs Players and Free-for-all only (the third plate is not drawn, the cursor wraps
  over two). COM VS COM keeps Team / Free-for-all / 3 vs 3 (grey).
- Main menu: the 4th line back ("Every fighter for themselves: / a free-for-all of four!").
- SYNCTEST: 0 diffs (p54sync_on: 64 common / 0 diffs; p43sync_off: 78 common / 0 diffs).

## 7j. Part 126: TAG TEAM OPTIONS > Partner mini HUD

- New row "Partner mini HUD" On / Off (setting partner_hud, default On, in Restore defaults): the teammate's small panel in a single view; SELECT shows / hides it during the fight. Ten rows now (21 units apart, the Menu font at 0.66; prompts at y 310). Details: MINI_HUD_PROPOSAL.md section 6.

---

## Appendix: part 117's proposal (DISCARDED by the user, kept for reference)

## TAG_TEAM_MENU_PROPOSAL — the in-game Tag Team menu (part 117, recon + proposal, nothing implemented)

2026-11-15. Base: branch `tagteam` at 785756d (p116). Builds on MENU_RECON.md (2026-11-12, the full flow map) and
LOCAL_MENU_PROPOSAL.md; this file does not repeat them, it turns them into a concrete menu with mock-ups. Marks:
**[VERIFICADO]** read in the code / docs; **[INFERIDO]** reasoning without a run.

Already decided by the user: a "Tag Team" item on the MAIN menu; the match is set up in the game, no F1; the six rules
live there (New mechanics, Revive, Fusion, CPU assists clashes, Fusion time 30 / 60 / no limit, Fusion buffs on / off);
START to join, per-player pauses, end and free-mode menus come in later parts; characters are picked INSIDE the match
setup (not before searching a match), lobby variant A (TAGTEAM_ONLINE_LOBBY_DESIGN.md: each player picks their own
character in the Tag Team screen, the setup then builds the battle directly, the game's 1-cursor-per-side select is
not used for 4 players).

### 1. What exists and what must be built

#### 1.1 Exists today

| Piece | Where | Use for the Tag Team menu | Mark |
|---|---|---|---|
| Main menu (mode 4) | src/menu/menu_a.c `MainMenu_*`; item list `MAINMENU_ITEM_MAX`, icons `MM_ICON`, voiced lines `MAINMENU_VOICED` | add the "Tag Team" item (the TBO item is the precedent: `case` -> `gPortScreen = ...; mode 80`) | VERIFICADO (docs/port/menus.md section 2) |
| The item's label | port/src/gs/menu_labels.c `MenuLabels_MainItem`: composed from the disc's own letters of the main menu's labels (+ stage-name letters) into the free row of label sheet 1 | "TAG TEAM": every letter (T, A, G, E, M) is on the main menu's labels [INFERIDO: the TBO label "Tenkaichi Budokai Online" uses a superset] | VERIFICADO / INFERIDO |
| Port screens (mode 80) | src/menu/port_screen.c `PortScreen_Main` switch on `PORT_SCREEN_*`; loads the versus archive itself | the Tag Team hub and rules screen = new port screens | VERIFICADO (MENU_RECON 2.4) |
| Port drawing kit | include/menu/port_screen.h `Ps_Panel`, `Ps_Text*`, `Ps_Heading`, `Ps_Prompt*` (the TBO screens' kit, button pictures port/tbo/ui/btn_*.png); the game's windows `IconWin` / `MsgWin` (`Tb_WinInit`) | rows with a value and a cursor, prompts, the message window line | VERIFICADO |
| Fonts | the Menu font (F1 > UI) or the disc's letters for labels; the Battle font (Anton) is the overlay's (ImGui) only | rows in the kit's text; the Battle font only for in-fight notices | VERIFICADO |
| Duel menu (mode 38) | src/menu/menu_g_c.c, one Flash movie: plates 1P VS COM / 1P VS 2P / COM VS COM / Battle Settings; type Single / Team / DP; DP panel of 3 rows | variant "reuse": the DP panel as the composition (2v2 / 2v1 / 1v2) | VERIFICADO (MENU_RECON 1.1, 2.5) |
| Team select (mode 40) | src/menu/menu_e_b.c: one cursor per side on `gPad[side]`, a team of 1 is allowed | quick path for 2 pads; not for 4 own picks (lobby A) | VERIFICADO |
| The battle setup | `BattleSetup_SetRule / SetSide / SetMember / Finish` (include/battle/battle_setup.h), already used without the select by the demo and replays | the Tag Team screen writes it directly (lobby variant A) | VERIFICADO (lobby design 4.2) |
| The match structure | port/src/bt3_match.c `sCtrl[4] / sChara / sCostume / sNoAi`, presets, `Bt3Match_*` readers -- filled from BT3_MATCH / BT3_SLOT* only | becomes "what the menu hands to the battle" (MENU_RECON part 1: a `Bt3Match_Set` filled by the menu) | VERIFICADO |
| The rules | port/src/bt3_newmech.c: `new_mechanics`, `revive`, `fusion`, `fusion_time`, `fusion_buffs`, `assist_cpu` (`Port_Setting` with defaults 1/1/1/30/1/1, `BT3_*` overrides), taken when a battle starts; fusion time / buffs again at each fusion (p112) | the rules screen writes these same keys | VERIFICADO |
| Settings file | port/src/plat_settings.c `Port_Setting / Port_SettingSave / Port_SettingsWrite` (bt3_settings.txt) | persistence, unchanged keys | VERIFICADO |

#### 1.2 To build

1. The main-menu item "Tag Team" + its label (and a message-window line).
2. A port screen "Tag Team" (hub): Mode, Players / pads, Rules, Start.
3. The rules screen (6 rows) with "Restore defaults".
4. A runtime match setup: the menu fills `bt3_match.c` (today env only), and the battle is built from it (screen mode
   split on, `Bt3TagTeam_Absent` from the setup, not only BT3_MATCH).
5. The character pick inside the Tag Team flow (per player; with 2 pads: captains pick for their CPU partners).
6. Later parts: START to join (needs PADS_3_4.md), per-player pauses, end menu of the winning team, free-for-all.

### 2. Three flow designs (text mock-ups)

#### Design A (recommended) — a Tag Team hub of its own (port screens), then the pick

```
 MAIN MENU                          TAG TEAM                                   (port screen, kit panels)
 +----------------------+           +-----------------------------------------------------------------+
 |  Story               |           |  TAG TEAM                                                       |
 |  Duel                |  Cross    |                                                                 |
 |> TAG TEAM            | --------> |   > Mode            [ 2 vs 2 ]   <  >                           |
 |  Tenkaichi Online    |           |     Players         P1: Controller 1   P2: Controller 2         |
 |  Options ...         |           |                     P3: --- (pads 3/4: later)   P4: ---         |
 +----------------------+           |     Rules           New mech ON  Revive ON  Fusion ON ...  >    |
                                    |     Start                                                       |
                                    |                                                                 |
                                    |  (X) choose   (O) back   (<>) change                            |
                                    +-----------------------------------------------------------------+
```

```
 RULES (Tag Team > Rules)                                         message window: what the row does
 +--------------------------------------------------------------------------------------------------+
 |  RULES                                                                                           |
 |   > New mechanics          [ ON  ]   counter Z window, war counter, ki for dodges, ground throws   |
 |     Revive                 [ ON  ]   L2 + Down + Circle beside a knocked-out teammate (4 points)    |
 |     Fusion                 [ ON  ]   R3 + direction, canon pairs only, once per team                |
 |     Fusion time            [ 30 s ]  30 s / 60 s / No limit                                          |
 |     Fusion buffs           [ ON  ]   ranks, armour, fast ki; off: no buffs and no debuff after       |
 |     CPU assists clashes    [ ON  ]   a CPU teammate joins your beam struggle by itself               |
 |                                                                                                  |
 |     Restore defaults                                                                             |
 |  Applies to the next battle. Fusion time / buffs: also to the next fusion of a battle in progress.|
 |  Online: the room's owner sets them (Revive and Fusion stay off online for now).                  |
 |  (X) change   (O) back   (<>) change                                                              |
 +--------------------------------------------------------------------------------------------------+
```

```
 MODE (the left / right picker of the hub's first row)
   2 vs 2      Team A: P1 + partner      Team B: P2 + partner    (partners: CPU, or the other pad's player later)
   2 vs 1      Team A: P1 + partner      Team B: P2 alone        (the lone fighter's armour + buffs, part 76)
   1 vs 2      Team A: P1 alone          Team B: P2 + partner
   1 vs 1 + CPU partners  (= 2 vs 2 with both partners CPU: the default for one human)
   COM vs COM  (watch: one observer view)
 PLAYERS
   each slot: Controller 1 / Controller 2 / CPU / --- ; CPU slots: AI level from the game's Battle Settings (COM level)
   slots 3 / 4 say "Controller 3 / 4: later" (PADS_3_4.md) -- the place is kept, the choice greyed
```

```
 PICK (after Start; lobby variant A: each human picks their own; with 2 pads a player also picks its CPU partner)
 +-------------------------------+-------------------------------+
 |  TEAM A                       |  TEAM B                       |
 |  P1  [ Goku (Early)   ]  ok   |  P2  [ Vegeta (Scouter) ] ..  |
 |  CPU [ Krillin        ]  ok   |  CPU [ Piccolo          ] ..  |
 +-------------------------------+-------------------------------+
   then stage / music (P1), then the battle (built directly: BattleSetup_*)
```

- Pros: everything in one place, the rules always one press away, no Flash movie edits, the same screen can become the
  online lobby (owner = P1) later. Cons: the pick is new work (a roster list with the game's names / faces; the
  character reel of the team select is a movie [INFERIDO: reusable only as pictures]).

#### Design B — the Duel menu with Tag Team rows (variant A of MENU_RECON)

```
 DUEL (mode 38, the game's movie)                         DP panel relabelled as composition
   1P VS COM   > Single / Team / [Tag Team]   ------>     [2 vs 2] [2 vs 1] [1 vs 2]
   1P VS 2P                                               then the game's Team select (one cursor per side)
   COM VS COM
   Battle Settings  (+ a port-drawn "Tag Team rules" box opened from it)
```

- Pros: the game's own look, least new screens. Cons: the movie cannot grow (rows can only be relabelled), the rules
  box is a port box over a movie, the 4-player pick does not fit (one cursor per side), and the user's decision is a
  MAIN menu item.

#### Design C — one grid screen (the online lobby's layout, used offline)

```
 TAG TEAM (one screen)
   Slot    Control        Character        Team
   1       Controller 1   Goku (Early)     A
   2       Controller 2   Vegeta           B
   3       CPU            Krillin          A
   4       CPU            Piccolo          B
   Rules: NewMech ON | Revive ON | Fusion ON 30 s buffs ON | CPU assists ON        [Start]
```

- Pros: the most direct; identical to the future lobby. Cons: dense; the character column needs the pick UI anyway;
  the least like the game.

**Recommendation: A** (hub + rules + pick), with C's grid as the later online lobby screen.

### 3. Where the options live

- The same keys as today in bt3_settings.txt: `new_mechanics` (1), `revive` (1), `fusion` (1), `fusion_time` (30;
  60; 0 = no limit), `fusion_buffs` (1), `assist_cpu` (1). The screen writes them (`Port_SettingSave` +
  `Port_SettingsWrite`) when a row changes; `BT3_*` still overrides one run (tests and launchers unchanged).
- "Restore defaults" writes the six defaults above.
- When they count (VERIFICADO, part 112): from the next battle started from the menus; Fusion time / buffs also at the
  next fusion of a battle in progress; "Fight again" keeps a battle's rules.
- The mode, the players and the last picks: proposed new keys `tt_mode`, `tt_slot0..3_ctrl`, `tt_slot0..3_chara` /
  `_costume` (remembered for the next visit, as the team select keeps its choices) [proposal].

### 4. Online (not implemented)

- The room's owner sets the rules in the Tag Team lobby; they travel in the lobby's STATE / GO and become an immutable
  `TtRules` block on every peer at the session's start (TAGTEAM_ONLINE_LOBBY_DESIGN.md 4.3) -- never read from a
  player's own settings during a session (the code already forces the rules off online: `Bt3NewMech_BeginFight`
  ignores the settings when `Port_NetSession() || Port_NetActive()`) [VERIFICADO in bt3_newmech.c].
- Revive and Fusion stay OFF online until the lobby carries them (VERIFICADO: `sRevive = 0`, `sFusion = 0` online);
  the rules screen shows them greyed with "set by the room's owner" in a lobby.
- The same rules screen is reused as the lobby's "Rules" page (owner only).

### 5. Parts, order, risks

| Part | Content | Testable without real pads | Risk |
|---|---|---|---|
| p118 | Main-menu item "Tag Team" (label from the disc's letters) + hub screen (Mode / Players / Rules / Start rows, Start not wired yet) + the Rules screen with the six options and Restore defaults (writes the settings) | yes: pad recordings of the menu path, captures, the settings file after | low: menus are outside the fight (SYNCTEST unchanged); the label composer may lack a letter (fallback: a fixed picture) |
| p119 | Runtime match setup: the hub's Mode / Players fill `bt3_match.c`; Start builds the battle (split screen on, absent slots, CPU slots) with the last characters or defaults; the BT3_MATCH presets give the same fights | yes (recordings; every preset compared with its launcher) | medium: the battle setup path outside the select (the demo / replay precedent) |
| p120 | The pick screen (lobby variant A): per human slot (2 pads), CPU partners picked by their captain, stage / music | yes with 2 pads | medium-high: a roster UI with the game's names / faces |
| p121 | START to join + the Players row with pads 3 / 4 (needs PADS_3_4 step 1-3) | virtual SDL pads only | medium |
| p122+ | per-player pauses, the end menu of the winning team, free-for-all (MENU_RECON parts 6, 8) | yes | medium |

Each part: `#ifdef PORT`, Tag Team only, tagteam=0 and the PS2 matching build untouched, SYNCTEST both references.

### 6. Questions for the user (6 at most, with my recommendation)

1. Flow: hub of its own (A), the Duel menu's rows (B) or one grid (C)? **Recommendation: A.**
2. Where the item goes on the main menu: right after "Duel"? **Recommendation: yes** (the TBO item stays where it is).
3. With one human, the default Mode: 2 vs 2 with both partners CPU? **Recommendation: yes.**
4. CPU level of the CPU slots: the game's Battle Settings "COM level" for all, or a level per slot?
   **Recommendation: the game's setting for now** (one place).
5. With 2 pads, who picks the CPU partners: each team's human (captain)? **Recommendation: yes** (P1 picks Team A's
   partner, P2 Team B's; P1 both in 1-human modes).
6. Remember the last mode, players and characters for the next visit? **Recommendation: yes.**
