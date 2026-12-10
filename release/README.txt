Co-op Saves for Heretic + Hexen
===============================

An unofficial mod for Heretic + Hexen (the Nightdive remaster, Steam) that lets
the host save and load co-op games.

What it does
------------
- The host can save and load in co-op: Esc menu (Save Game / Load Game),
  quicksave (F5) and quickload (F9), and the map-start autosave.
- Resume a saved co-op game: Multiplayer -> Load Co-op Match -> pick a save
  -> adjust settings if you like -> Start Lobby -> wait for friends ->
  Start Game. The match starts straight in the saved game.
- After any load the host's screen stays black for a moment (about half a
  second, 10 seconds at most) while the other players' games catch up.
  Nothing in the game moves until then.
- Each co-op game keeps its own quicksave/autosave, so games don't overwrite
  each other.
- Players are remembered: a player who leaves and rejoins (even another day)
  gets back their weapons, ammo, items, armor and class, and appears next to
  the host. Online players are recognised by their account, LAN players by
  their player name.
- Deathmatch is left exactly as it was (no saving).

Only the HOST needs the mod. Friends join normally without installing anything.

Install - Windows
-----------------
1. Open the game folder: Steam -> Heretic + Hexen -> right-click -> Manage ->
   Browse local files.
2. Copy winhttp.dll into that folder (next to heretic.exe).
That's it. Start the game normally.

Install - Linux / Steam Deck (Proton)
-------------------------------------
1. Copy winhttp.dll into the game folder as above.
2. Steam -> Heretic + Hexen -> right-click -> Properties -> General ->
   Launch Options, enter:
       WINEDLLOVERRIDES="winhttp=n,b" %command%
   If you already have launch options, put WINEDLLOVERRIDES="winhttp=n,b" in
   front of them and keep a single %command%.
   (Without this, Proton uses its own winhttp.dll and the mod is silently
   ignored.)

Checking it works
-----------------
The Multiplayer menu shows "Load Co-op Match" between Create Match and Join
Match. The mod writes hexenmod.log in the game folder; send that file along
with any bug report.

Uninstall
---------
Delete winhttp.dll (and hexenmod.log) from the game folder, and on Linux remove
the launch option. Your saves are untouched: co-op saves are the ones named
mp_..., and each has a small .hxp file next to it holding the player data.

Game updates
------------
The mod only works with the game version it was built for. After a game update
it switches itself off (the game runs normally, without the co-op saves) until
an updated mod is released. Nothing is changed on disk, so it can't break the
game.

Notes
-----
- Co-op saves are normal save files; the stock game can't load them in
  multiplayer, but nothing breaks if the mod is removed.
- This is an unofficial fan mod, not affiliated with or endorsed by Nightdive
  Studios, id Software or Raven Software.
- MIT licensed (LICENSE.txt). Uses MinHook (BSD license, LICENSE-MinHook.txt).
- Source and issues: https://github.com/Rhiyo/hplushcoopsaves
- Nexus Mods: https://www.nexusmods.com/heretichexen/mods/2
