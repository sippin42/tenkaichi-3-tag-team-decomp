# TAG_TEAM_MENU_PROPOSAL — the in-game Tag Team menu, the user's design (part 118, recon + proposal, nothing implemented)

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
    Battle Settings       ( Triangle: Tag Team options -> 2.4 )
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
Disabled rows (more than 4 fighters, 3 screens, pads 3 / 4): **visible in grey** with "Coming later" in the message
window (recommended: the user sees what is planned; a grey row is the movie's own "unavailable" look, as "1P VS 2P"
without a second pad [VERIFICADO DuelMenu greys it]).

### 2.4 Battle Settings + the mod's options

```
  Battle Settings (the game's)                        TAG TEAM OPTIONS (port screen, kit rows over the same background)
    Time limit        [ 240 ]                          > New mechanics         [ ON  ]
    COM level         [ 5   ]   (one level, all CPUs)    Revive                [ ON  ]
    Referee           [ ON  ]                            Fusion                [ ON  ]
    Transformations   [ ON  ]                              Fusion time         [ 30 s / 60 s / No limit ]
    Map setting       [ ... ]                              Fusion buffs        [ ON  ]
    Default                                              CPU assists clashes   [ ON  ]
  (Triangle) Tag Team options                            Restore defaults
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

## 5. Parts (p119 on), risks, tests

| Part | Content | Test | Risk |
|---|---|---|---|
| p119 | Main-menu item "Tag Team" (icon per answer Q1, plate label composed) -> the Duel screen in "Tag Team" mode: title composed (1.2), branch plates relabelled, the mode sub-panels (2.3) with grey rows, Battle Settings + Triangle -> Tag Team options screen (2.4) writing the settings | pad recordings of the menu path; window captures; the settings file | medium: the orange title's letters (fallback: capitals / Menu font); the movie's relabelling |
| p120 | Runtime match setup: the chosen branch / mode fills `bt3_match.c` (ctrl, team table for FFA later); the team select in "Tag Team" mode (cap 2 per side, pads by branch, 1-member sides = absent slots); Start builds the battle (split screen on); `tt_*` remembered | recordings of each mode reaching the fight; the same fights as the BT3_MATCH presets (smoke) | medium |
| p121 | Free-for-all of 4: team table + `Bt3TagTeam_SameTeam` everywhere, last-standing victory, time up by fighter, the AI's target over 3 enemies, revive / fusion / assist off; HUD rival = the target | headless com FFA traces; window captures; SYNCTEST (team modes unchanged) | high: the "% 2" assumption is in many places |
| p122 | Per-player pause / end menus (one per human, in its own view; the winning team's end menu) | recordings with 2 pads | medium |
| later | pads 3 / 4 (PADS_3_4.md), 3 screens, more than 4 fighters, teams of 3 (revive / fusion rules above) | -- | the user adds them |

## 6. Questions for the user (6, with my recommendation)

1. The icon: Dragon Net Battle's (hide TBO now) or the main menu heading's dragon emblem? **Recommendation: Dragon Net
   Battle's, hiding the vanilla TBO entry now** (the user's earlier decision).
2. The item's place: right after Duel? **Recommendation: yes.**
3. Disabled modes: visible in grey (with "Coming later") or not listed? **Recommendation: grey.**
4. The mod's options from Battle Settings with Triangle (a port screen), or a second page with Right? **Recommendation:
   Triangle.**
5. Free-for-all: revive, fusion and the clash assist off (no teammates)? **Recommendation: yes.**
6. Free-for-all of 4 before or after the 2-side modes ship? **Recommendation: after (p121): the 2-side modes first.**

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
