# Co-op Saves for Heretic + Hexen

Save and load co-op games in the [Heretic + Hexen](https://store.steampowered.com/app/3286930/) remaster (KEX
engine, Steam). The stock game refuses to save in multiplayer; this mod lets the host save, keeps every player's gear
by identity, and brings players back where they left off when they rejoin.

**Only the host needs the mod.** The game is host-authoritative (clients receive snapshots), so everything runs on the
host and friends join with an unmodified game.

## Features

- Host can save and load in co-op: Esc menu, **quicksave (F5) and quickload (F9)** (gamepad too), map-start autosave.
- **Load Co-op Match** in the Multiplayer menu resumes a saved co-op game with friends.
- Each co-op game gets its own quicksave/autosave slots, so separate games never overwrite each other.
- Players who leave and rejoin (even on another day) get their weapons, ammo, items, armor, class and morph back.
- Deathmatch is untouched.

## Install

1. Download `coop-saves-<version>.zip` from [Releases](../../releases) or
   [Nexus Mods](https://www.nexusmods.com/heretichexen/mods/2) and copy `winhttp.dll` into the game folder,
   next to `heretic.exe`.
   To find it: Steam → right-click **Heretic + Hexen** → **Manage** → **Browse local files**.
2. **Linux / Steam Deck only:** tell Proton to use it. Without this step the mod is silently ignored.
   1. In Steam, right-click **Heretic + Hexen** → **Properties…**
   2. On the **General** tab, find **Launch Options** and paste:

      ```
      WINEDLLOVERRIDES="winhttp=n,b" %command%
      ```

      If you already have launch options, put `WINEDLLOVERRIDES="winhttp=n,b"` in front of them and keep a single
      `%command%`, for example `WINEDLLOVERRIDES="winhttp=n,b" gamemoderun %command%`.
   3. Close the window and start the game.

   **Windows** needs nothing extra.

**Check it loaded:** the Multiplayer menu shows **Load Co-op Match**, and there is a `hexenmod.log` in the game folder
with a line from this launch saying `game hooks installed`. No Load Co-op Match and no fresh log means the mod wasn't
loaded (on Linux: the launch option is missing or mistyped).

**Uninstall:** delete `winhttp.dll` from the game folder (and remove the launch option on Linux).

## Usage

**Resume a saved co-op game:** Multiplayer → **Load Co-op Match** → pick a save (it lists co-op saves for the current
game) → adjust settings if you like → **Start Lobby** → wait for friends → **Start Game**. The match starts straight
in the saved game.

**Loading takes a moment longer than in single player:** after any load the host's screen stays black for a short
time (about half a second in testing, up to 10 seconds at most) while the other players' games catch up. Nothing in
the game moves until then, so nobody is attacked while someone is still loading in.

**During a co-op game (host):** Esc → **Save Game** / **Load Game**, or quicksave **F5** / quickload **F9**. Autosaves
happen at the start of each map. Co-op saves are listed separately from single-player saves.

## How it loads

- `winhttp.dll` is a proxy: Windows loads it from the game folder before the system copy. It forwards every export to
  the real `winhttp.dll`, then installs its hooks with [MinHook](https://github.com/TsudaKageyu/minhook).
- It only activates on the exact game build it was made for (PE timestamp and image size). On any other build it does
  nothing, so a game update can't crash it; it just needs an updated release.
- The game's menu (SolidJS, inside `Common.kpf`) is patched **in memory**: the DLL hooks the engine's file read and,
  for `menu/index.js`, applies a list of exact-once text replacements and prepends a small helper (`ui/hx.js`). If any
  replacement doesn't match, the original menu is served. No game files are modified or redistributed.
- The menu talks to the DLL through the engine's command channel (`hx_*` commands).

## Design decisions

**Saving**
- Only the host saves or loads; clients are refused, deathmatch is left as stock.
- Co-op saves are named `mp_<game id>_<name>`. A new match gets a fresh game id, and loading a save adopts its id, so
  quick/auto saves stay per game. New saves are timestamped (the engine's counter resets every session).
- Match settings and skill are stored in the save header and offered again in Load Co-op Match.
- Load Co-op Match starts a normal match on the save's map and loads the save as part of the match start, before the
  fresh level is shown or sent to anyone (loading straight from the lobby crashes the engine). Joining players need
  nothing: they are told which level is running the same way as anyone joining a game in progress.
- After every load the game is held until each connected player's game has the loaded level (their games confirm
  what they have received), with a 10 second limit. While it is held the host's views are black and other players'
  inputs are dropped. The game's screen wipe is skipped for local players, because a player can't move while it
  plays.

**Player identity**
- Online: the player's PlayFab account id (the game logs in with Steam) — permanent across sessions.
- LAN: the lobby's per-run connection number isn't an identity, so players are keyed by **player name**.
- Split-screen guests: by the name the game gives them (`<host name> (1)`, ...). Duplicate identities in one game
  are told apart by slot order.
- The host is not matched by identity: whoever hosts a save gets the save's host character. So a save made online
  can be continued as a LAN or local match and the other way round.

**Player records** (`<save>.hxp` next to each co-op save)
- Recorded for every player on save and for a player when they leave, including dead players (the game only wipes gear
  at respawn).
- Absent players' records go through the same level-end rules as present players: keys stripped, items capped to what
  carries over, starting gear with pistol start, nothing stripped within a Hexen hub.

**Rejoining**
- Anyone joining a game in progress spawns next to the host.
- A returning player gets their recorded state back (class and morph included) and skips the class picker; if they
  left dead, the game's respawn rules apply. New players start fresh and get the picker.
- Loading a save with players in different slots than when it was saved gives each player their own state.

**Scope**
- Bugs in the original game are deliberately left alone.

## Status

Early release, tested on Linux (Proton) only.

- **Tested:** host save/load, quicksave/quickload, autosave, Load Co-op Match, split-screen, and a LAN game between
  two PCs (the joining PC without the mod, with its own split-screen guest).
- **Not tested:** online play with a second account, more than three players, a returning online player after the
  game was restarted, Windows.

Bug reports with `hexenmod.log` are very welcome.

## Building

Needs `x86_64-w64-mingw32-gcc`, Python 3 and `zip` (no game files):

```sh
git clone --recursive https://github.com/Rhiyo/hplushcoopsaves
make -C dll VERSION=0.0.2 dist   # -> build/coop-saves-0.0.2.zip
make -C dll install              # copies winhttp.dll to GAME_DIR (Steam default path)
```

Engine addresses live in `dll/game.h`, `dll/players.c` and `dll/menu.c`; menu patches in `ui/patch_menu.py`.

## License

MIT. MinHook is BSD-2-Clause. Unofficial fan project, not affiliated with Nightdive Studios, id Software or Raven
Software.
