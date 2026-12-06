First release. Download `coop-saves-*.zip`, copy `winhttp.dll` into the game folder (Linux/Steam Deck: also set the
launch option `WINEDLLOVERRIDES="winhttp=n,b" %command%`). Only the host needs it.

Built for the Steam version of Heretic + Hexen current as of December 2026; it switches itself off on any other build.

Early release: host saving, loading, quicksave/quickload, autosave and the Load Co-op Match menu have been tested.
Restoring returning players' gear has not yet been tested with real players; please attach `hexenmod.log` from the
game folder to bug reports.
