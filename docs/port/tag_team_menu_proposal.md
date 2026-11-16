# TAG_TEAM_MENU_PROPOSAL — the in-game Tag Team menu (part 117, recon + proposal, nothing implemented)

2026-11-15. Base: branch `tagteam` at 785756d (p116). Builds on MENU_RECON.md (2026-11-12, the full flow map) and
LOCAL_MENU_PROPOSAL.md; this file does not repeat them, it turns them into a concrete menu with mock-ups. Marks:
**[VERIFICADO]** read in the code / docs; **[INFERIDO]** reasoning without a run.

Already decided by the user: a "Tag Team" item on the MAIN menu; the match is set up in the game, no F1; the six rules
live there (New mechanics, Revive, Fusion, CPU assists clashes, Fusion time 30 / 60 / no limit, Fusion buffs on / off);
START to join, per-player pauses, end and free-mode menus come in later parts; characters are picked INSIDE the match
setup (not before searching a match), lobby variant A (TAGTEAM_ONLINE_LOBBY_DESIGN.md: each player picks their own
character in the Tag Team screen, the setup then builds the battle directly, the game's 1-cursor-per-side select is
not used for 4 players).

## 1. What exists and what must be built

### 1.1 Exists today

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

### 1.2 To build

1. The main-menu item "Tag Team" + its label (and a message-window line).
2. A port screen "Tag Team" (hub): Mode, Players / pads, Rules, Start.
3. The rules screen (6 rows) with "Restore defaults".
4. A runtime match setup: the menu fills `bt3_match.c` (today env only), and the battle is built from it (screen mode
   split on, `Bt3TagTeam_Absent` from the setup, not only BT3_MATCH).
5. The character pick inside the Tag Team flow (per player; with 2 pads: captains pick for their CPU partners).
6. Later parts: START to join (needs PADS_3_4.md), per-player pauses, end menu of the winning team, free-for-all.

## 2. Three flow designs (text mock-ups)

### Design A (recommended) — a Tag Team hub of its own (port screens), then the pick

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

### Design B — the Duel menu with Tag Team rows (variant A of MENU_RECON)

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

### Design C — one grid screen (the online lobby's layout, used offline)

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

## 3. Where the options live

- The same keys as today in bt3_settings.txt: `new_mechanics` (1), `revive` (1), `fusion` (1), `fusion_time` (30;
  60; 0 = no limit), `fusion_buffs` (1), `assist_cpu` (1). The screen writes them (`Port_SettingSave` +
  `Port_SettingsWrite`) when a row changes; `BT3_*` still overrides one run (tests and launchers unchanged).
- "Restore defaults" writes the six defaults above.
- When they count (VERIFICADO, part 112): from the next battle started from the menus; Fusion time / buffs also at the
  next fusion of a battle in progress; "Fight again" keeps a battle's rules.
- The mode, the players and the last picks: proposed new keys `tt_mode`, `tt_slot0..3_ctrl`, `tt_slot0..3_chara` /
  `_costume` (remembered for the next visit, as the team select keeps its choices) [proposal].

## 4. Online (not implemented)

- The room's owner sets the rules in the Tag Team lobby; they travel in the lobby's STATE / GO and become an immutable
  `TtRules` block on every peer at the session's start (TAGTEAM_ONLINE_LOBBY_DESIGN.md 4.3) -- never read from a
  player's own settings during a session (the code already forces the rules off online: `Bt3NewMech_BeginFight`
  ignores the settings when `Port_NetSession() || Port_NetActive()`) [VERIFICADO in bt3_newmech.c].
- Revive and Fusion stay OFF online until the lobby carries them (VERIFICADO: `sRevive = 0`, `sFusion = 0` online);
  the rules screen shows them greyed with "set by the room's owner" in a lobby.
- The same rules screen is reused as the lobby's "Rules" page (owner only).

## 5. Parts, order, risks

| Part | Content | Testable without real pads | Risk |
|---|---|---|---|
| p118 | Main-menu item "Tag Team" (label from the disc's letters) + hub screen (Mode / Players / Rules / Start rows, Start not wired yet) + the Rules screen with the six options and Restore defaults (writes the settings) | yes: pad recordings of the menu path, captures, the settings file after | low: menus are outside the fight (SYNCTEST unchanged); the label composer may lack a letter (fallback: a fixed picture) |
| p119 | Runtime match setup: the hub's Mode / Players fill `bt3_match.c`; Start builds the battle (split screen on, absent slots, CPU slots) with the last characters or defaults; the BT3_MATCH presets give the same fights | yes (recordings; every preset compared with its launcher) | medium: the battle setup path outside the select (the demo / replay precedent) |
| p120 | The pick screen (lobby variant A): per human slot (2 pads), CPU partners picked by their captain, stage / music | yes with 2 pads | medium-high: a roster UI with the game's names / faces |
| p121 | START to join + the Players row with pads 3 / 4 (needs PADS_3_4 step 1-3) | virtual SDL pads only | medium |
| p122+ | per-player pauses, the end menu of the winning team, free-for-all (MENU_RECON parts 6, 8) | yes | medium |

Each part: `#ifdef PORT`, Tag Team only, tagteam=0 and the PS2 matching build untouched, SYNCTEST both references.

## 6. Questions for the user (6 at most, with my recommendation)

1. Flow: hub of its own (A), the Duel menu's rows (B) or one grid (C)? **Recommendation: A.**
2. Where the item goes on the main menu: right after "Duel"? **Recommendation: yes** (the TBO item stays where it is).
3. With one human, the default Mode: 2 vs 2 with both partners CPU? **Recommendation: yes.**
4. CPU level of the CPU slots: the game's Battle Settings "COM level" for all, or a level per slot?
   **Recommendation: the game's setting for now** (one place).
5. With 2 pads, who picks the CPU partners: each team's human (captain)? **Recommendation: yes** (P1 picks Team A's
   partner, P2 Team B's; P1 both in 1-human modes).
6. Remember the last mode, players and characters for the next visit? **Recommendation: yes.**
