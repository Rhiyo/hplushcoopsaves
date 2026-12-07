Download `coop-saves-*.zip`, copy `winhttp.dll` into the game folder (Linux/Steam Deck: also set the launch option
`WINEDLLOVERRIDES="winhttp=n,b" %command%`). Only the host needs it.

Built for the Steam version of Heretic + Hexen current as of December 2026; it switches itself off on any other build.

**Changes since 0.0.1**

- Load Co-op Match now starts straight in the saved game, instead of showing the start of the level first.
- After a load the game waits (black screen, usually about half a second) until every player's game has the loaded
  level, so nobody is attacked while another player is still loading in.
- The host always gets the save's host character, so a save made online can be continued on LAN or locally.
- Fixed a crash when loading with a split-screen player who was in a different slot when the game was saved.
- Fixes from a code review: mostly edge cases around players leaving, rejoining and dying.
- Linux install steps added to the README.

Early release, tested on Linux (Proton): split-screen and a LAN game between two PCs. Online play with a second
account and Windows are untested. Please attach `hexenmod.log` from the game folder to bug reports.
