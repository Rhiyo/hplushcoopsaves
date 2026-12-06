#!/usr/bin/env python3
"""Patch the game's menu bundle (menu/index.js in Common.kpf) for multiplayer saves.

Usage: python3 -I patch_menu.py <Common.kpf> <output index.js>

Every replacement must match exactly once, otherwise nothing is written (the game was probably updated).
Changes:
  - new route /mploadgame (same SaveLoadGame component) listing only "mp_" saves
  - /loadgame and /savegame list mp saves while in multiplayer, others otherwise; Load Match lists only the
    active game's mp saves
  - pause menu: Save/Load Game (and gamepad quicksave/quickload) available to the multiplayer host; Cheats stay
    single-player
  - local split-screen goes through the match menu too (Create Match / Load Match, no Join Match)
  - multiplayer menu: "Load Co-op Match" (between Create Match and Join Match) opens the mp save picker; picking opens
    Create Match ("Load Co-op Match") with the save's settings filled in (game/episode/level/mode hidden, the rest
    editable); Start Lobby as usual; the host's Start Game loads the save and re-applies the edited settings
    (helper: hx.js, prepended to the bundle)
"""
import os
import sys
import zipfile

PATCHES = [
    (
        "route",
        'path:["/savegame","/loadgame"],component:pA',
        'path:["/savegame","/loadgame","/mploadgame"],component:pA',
    ),
    (
        "save/load mode + mp flag",
        '_="/loadgame"===o.pathname?"load":"save",h=osiris.GetSaves()',
        '_="/savegame"===o.pathname?"save":"load",hxMp="/mploadgame"===o.pathname||mp.isActive,'
        'h=osiris.GetSaves()',
    ),
    (
        "filter saves by mp_ prefix",
        '.filter(e=>void 0!=e).sort((e,t)=>t.description.time-e.description.time)',
        '.filter(e=>void 0!=e&&e.id.startsWith("mp_")===hxMp&&(!hxMp||!e.description||!e.description.iwad||e.description.iwad===nU.activeGame.iwad)).sort((e,t)=>t.description.time-e.description.time)',
    ),
    (
        "pause menu: host may save and load (mp saves); cheats stay single-player",
        'return!mp.isActive},get children(){return[e6(iL,{onPrimary:s,get children(){return r("saveGame")}}),'
        'e6(iL,{onPrimary:"/loadgame",get children(){return r("loadGame")}}),'
        'e6(iL,{onPrimary:"/cheats",get children(){return r("cheats")}})]}}',
        'return!mp.isActive||mp.IsLocalArbitrator()},get children(){return[e6(iL,{onPrimary:s,get children(){return r("saveGame")}}),'
        'e6(iL,{onPrimary:"/loadgame",get children(){return r("loadGame")}})]'
        '.concat(mp.isActive?[]:[e6(iL,{onPrimary:"/cheats",get children(){return r("cheats")}})])}}',
    ),
    (
        "pause menu: gamepad quicksave/quickload for host",
        'mp.isActive||(e.action===Y.Prev?(kex.ExecuteCommand("load quick"),e.handled=!0)',
        'mp.isActive&&!mp.IsLocalArbitrator()||(e.action===Y.Prev?(kex.ExecuteCommand("load quick"),e.handled=!0)',
    ),
    (
        "pause menu: quickload hint for host",
        'n=!mp.isActive&&nU.useGamepadHints?r("quickLoad"):void 0',
        'n=(!mp.isActive||mp.IsLocalArbitrator())&&nU.useGamepadHints?r("quickLoad"):void 0',
    ),
    (
        "pause menu: quicksave hint for host",
        'i=!mp.isActive&&nU.useGamepadHints?r("quickSave"):void 0',
        'i=(!mp.isActive||mp.IsLocalArbitrator())&&nU.useGamepadHints?r("quickSave"):void 0',
    ),
    (
        "local (split-screen): go to the match menu (Create Match / Load Match) instead of straight to Create Match",
        '(nG("lobby","driver",e),"local"===e)n("/mp/create");',
        '(nG("lobby","driver",e),"local"===e)n("/mp/tasks");',
    ),
    (
        "multiplayer menu: no Join Match for local split-screen",
        'e6(iL,{onPrimary:"/mp/browse",get children(){return a("joinMatch")}})',
        '"local"===nU.lobby.driver?null:e6(iL,{onPrimary:"/mp/browse",get children(){return a("joinMatch")}})',
    ),
    (
        "multiplayer menu: Load Match between Create Match and Join Match",
        'e6(iL,{onPrimary:"/mp/create",get children(){return a("createMatch")}}),',
        'e6(iL,{onPrimary:"/mp/create",get children(){return a("createMatch")}}),'
        'e6(iL,{onPrimary:"/mploadgame",get children(){return"Load Co-op Match"}}),',
    ),
    (
        "create match: start lobby (unchanged; kept as an anchor check)",
        'e6(iL,{classList:{highlight:!0},onPrimary:u,get children(){return n("startLobby")}})',
        'e6(iL,{classList:{highlight:!0},onPrimary:u,get children(){return n("startLobby")}})',
    ),
    (
        "create match: heading",
        'tA(t,()=>n("createMatch"))',
        'tA(t,()=>hx.save?"Load Match":n("createMatch"))',
    ),
    (
        "create match: apply picked save after reset",
        'nY(!osiris.gameModded);let o=mp.GetFilterCategoriesForDriver',
        'nY(!osiris.gameModded);hx.onCreate(nG,nU,r0,nj);let o=mp.GetFilterCategoriesForDriver',
    ),
    (
        "save picker: navigate hook",
        'function pA(){var e,t,r,a;let n=ih(),',
        'function pA(){var e,t,r,a;let hxNav=rf(),n=ih(),',
    ),
    (
        "save picker: Load Match picks a save and opens Create Match",
        'if("load"===_){let t=osiris.LoadGame(e);',
        'if("load"===_){if("/mploadgame"===o.pathname){hx.pick(e,h),hx.returning=!0,hxNav("/mp/create",{replace:!0});return}'
        'let t=osiris.LoadGame(e);',
    ),
    (
        "save picker: title",
        'tA(y,()=>s("loadGame"))',
        'tA(y,()=>"/mploadgame"===o.pathname?"Load Match":s("loadGame"))',
    ),
    ("hide game mode when continuing", '[e6(ss,{get label(){return e("gameMode")}', '[hx.save?hx.el():null,hx.save?null:e6(ss,{get label(){return e("gameMode")}'),
    ("hide game when continuing", 'return e6(ss,{get label(){return e("game")}', 'return hx.save?null:e6(ss,{get label(){return e("game")}'),
    ("hide episode when continuing", 'return e6(ss,{get label(){return e("episode")}', 'return hx.save?null:e6(ss,{get label(){return e("episode")}'),
    ("hide level when continuing", ',e6(ss,{get label(){return e("level")}', ',hx.save?null:e6(ss,{get label(){return e("level")}'),
    (
        "multiplayer Esc menu (lobby in pause mode): Save Game / Load Game for the host, co-op only",
        'e6(iL,{onPrimary:"/options",get children(){return i("options")}})',
        'e6(to,{get when(){return mp.IsLocalArbitrator()&&o.pause&&!nU.launchGameParameters.isDeathmatch},get children(){return['
        'e6(iL,{onPrimary:"/savegame",get children(){return i("saveGame")}}),'
        'e6(iL,{onPrimary:"/loadgame",get children(){return i("loadGame")}})]}}),'
        'e6(iL,{onPrimary:"/options",get children(){return i("options")}})',
    ),
    (
        "lobby: Start Game starts the match, then the DLL loads the save",
        'get children(){return e6(iL,{classList:{highlight:!0},onPrimary:b,get children(){return i("startGame")}})}',
        'get children(){return e6(iL,{classList:{highlight:!0},onPrimary:()=>hx.save?hx.start(b):(kex.ExecuteCommand("hx_campaign_new"),b()),'
        'get children(){return i("startGame")}})}',
    ),
    ("save list: newest quicksave first", 'g=h.findIndex(e=>"quick"===e.id)', 'g=h.findIndex(e=>"quick"===hx.kind(e.id))'),
    ("save list: newest autosave first", '(g=h.findIndex(e=>"auto"===e.id))', '(g=h.findIndex(e=>"auto"===hx.kind(e.id)))'),
    ("save list: quick/auto row style", '{quick:"quick"===e.id||"auto"===e.id}', '{quick:""!==hx.kind(e.id)}'),
    ("save list: Quicksave label", 'get when(){return"quick"===e.id}', 'get when(){return"quick"===hx.kind(e.id)}'),
    ("save list: Autosave label", 'get when(){return"auto"===e.id}', 'get when(){return"auto"===hx.kind(e.id)}'),
    ("save list: campaign tag after the game name", 'tA(a,()=>e.description.gamename)', 'tA(a,()=>e.description.gamename+hx.tag(e.id))'),
]


def main():
    kpf, out = sys.argv[1], sys.argv[2]
    with zipfile.ZipFile(kpf) as z:
        js = z.read("menu/index.js").decode("utf-8")
    for name, old, new in PATCHES:
        n = js.count(old)
        if n != 1:
            sys.exit(f"patch '{name}': expected 1 match, found {n}; nothing written")
        js = js.replace(old, new)
    helper = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "hx.js"), encoding="utf-8").read()
    with open(out, "w", encoding="utf-8") as f:
        f.write(helper + "\n" + js)
    print(f"patched {len(PATCHES)} places -> {out}")


if __name__ == "__main__":
    main()
