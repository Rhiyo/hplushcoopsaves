/* hexenmod menu helper, prepended to menu/index.js by patch_menu.py.
 * Load Match flow: Multiplayer -> "Load Co-op Match" -> pick an mp_ save -> Create Match opens with the
 * save's settings filled in (editable) -> Start Lobby -> host's Start Game loads the save, then re-applies
 * the (possibly edited) settings, because loading restores the saved ones. */
window.hx = {
  save: null,        // { id, d: parsed save description }
  returning: false,  // set by the save picker so the create screen keeps the picked save
  G: null, U: null, mapdb: null, // setGlobals, globals, mapdb (minified nG, nU, r0)

  label() {
    const d = this.save.d;
    return (d.gamename || '') + ' - ' + (d.mapname || d.loadmap || '');
  },

  pick(id, saves) {
    const s = saves.find(x => x.id === id);
    this.save = s ? { id, d: s.description } : null;
  },

  onCreate(setGlobals, globals, mapdb, gamePwads) {
    this.G = setGlobals; this.U = globals; this.mapdb = mapdb; this.pw = gamePwads;
    if (!this.returning) { this.save = null; return; }
    this.returning = false;
    if (this.save) {
      try { this.apply(); } catch (e) { this.log('apply failed: ' + e); }
    }
  },

  log(msg) { try { kex.ExecuteCommand('hx_log ' + msg); } catch (e) {} },

  // Fill the create-match settings from the picked save.
  apply() {
    const d = this.save.d, set = (k, v) => this.G('launchGameParameters', k, v), m = this.mapdb;
    const pw = d.pwads || '';
    const games = Object.values(m.games).filter(g => g.iwad === d.iwad);
    const game = games.find(g => this.pw(g) === pw) || games.find(g => !this.pw(g)) || games[0];
    let ep;
    if (game) {
      const eps = m.maps[game.id] || {};
      for (const k of Object.keys(eps)) {
        if ((eps[k] || []).some(x => x.lump === d.loadmap)) { ep = parseInt(k, 10); break; }
      }
      set('game', game.id);
      if (ep !== undefined) set('episode', ep);
    }
    set('iwad', d.iwad);
    set('pwads', pw);
    if (d.loadmap) set('map', d.loadmap);
    set('isDeathmatch', false);
    const hm = d.hexenmod || {}, cv = hm.cvars || {}, on = v => v === '1' || v === 'true';
    if (hm.skill !== undefined) set('difficulty', hm.skill);
    const params = { pistolStart: 'd_pistolStart', fastMonsters: 'd_fastMonsters', noMonsters: 'd_noMonsters',
                     respawnMonsters: 'd_respawnMonsters', altCoop: 'd_modernCooperative' };
    for (const [k, c] of Object.entries(params)) if (cv[c] !== undefined) set(k, on(cv[c]));
    for (const c of ['d_friendlyfire', 'd_itemBehaviour']) if (cv[c] !== undefined) kex.CvarSet(c, cv[c], 0);
    const opts = this.U.ex_options || [];
    const exSet = [];
    for (const [k, v] of Object.entries(d.ex_options || {})) {
      const o = opts.find(o => o.cvar === k || o.cvar === 'ex_' + k || String(o.cvar).endsWith(k));
      const name = o ? o.cvar : 'ex_' + k;
      kex.CvarSet(name, v ? '1' : '0', 0);
      exSet.push(name + '=' + (v ? 1 : 0));
    }
    const p = this.U.launchGameParameters;
    this.log('Load Match settings from ' + this.save.id + ': game ' + (game ? game.id : '?') + ' episode ' + ep +
      ' map ' + p.map + ' skill ' + p.difficulty + ' pistol ' + p.pistolStart + ' fast ' + p.fastMonsters +
      ' nomonsters ' + p.noMonsters + ' respawn ' + p.respawnMonsters + ' altcoop ' + p.altCoop +
      ' ex ' + exSet.join(',') + (d.hexenmod ? '' : ' (old save: no hexenmod block, defaults used)'));
  },

  // Label shown at the top of Create Match while loading a match.
  el() {
    const d = document.createElement('div');
    d.className = 'hx-save-label';
    d.style.cssText = 'text-align:center;padding:0.4em 0 0.8em;opacity:0.85;';
    d.textContent = 'Save: ' + this.label();
    return d;
  },

  // Host pressed Start Game in a Load Match lobby: start the match normally (on the save's map, so everyone
  // joins a running game), and the DLL loads the save once the host is in the level, then re-applies the
  // settings below (loading restores the saved ones).
  start(launch) {
    const s = this.save, p = this.U.launchGameParameters, x = c => kex.ExecuteCommand(c);
    this.G('launchGameParameters', 'isDeathmatch', false); // a loaded match is always co-op
    x('hx_pending ' + s.id);
    const b = v => (v ? 1 : 0);
    x('hx_after d_pistolStart ' + b(p.pistolStart));
    x('hx_after d_fastMonsters ' + b(p.fastMonsters));
    x('hx_after d_noMonsters ' + b(p.noMonsters));
    x('hx_after d_respawnMonsters ' + b(p.respawnMonsters));
    x('hx_after d_modernCooperative ' + b(p.altCoop));
    for (const k of Object.keys(s.d.ex_options || {})) {
      const o = (this.U.ex_options || []).find(o => o.cvar === k || o.cvar === 'ex_' + k || String(o.cvar).endsWith(k));
      const n = o ? o.cvar : 'ex_' + k, v = parseInt(kex.CvarGet(n, 0), 10);
      if (!isNaN(v)) x('hx_after ' + n + ' ' + v);
    }
    x('hx_after_skill ' + p.difficulty);
    this.save = null;
    if (!this.timer) this.timer = setInterval(() => { try { x('hx_tick'); } catch (e) {} }, 500);
    setTimeout(() => { clearInterval(this.timer); this.timer = null; }, 120000);
    launch();
  },
};

// tell the DLL the patched menu is running (logged in hexenmod.log)
setTimeout(() => { try { kex.ExecuteCommand("hx_loaded"); } catch (e) {} }, 1000);

// Player identity survey: log what IDs the engine gives each lobby player, so we can pick a stable key for the
// per-player save slots (compare across sessions/platforms).
try {
  engine.on('LobbyPlayerUpdate', () => {
    try {
      for (const id of mp.GetPlayerUNIDs()) {
        const p = mp.GetPlayerByUNID(id);
        if (!p || !p.isValid) continue;
        hx.log('player unid ' + id + ' platform ' + p.GetInfo('platform') + ' crossfriends ' +
               p.GetInfo('CrossFriendsID') + ' local ' + p.localIndex + ' name ' + p.GetInfo('playername'));
      }
    } catch (e) { hx.log('player survey failed: ' + e); }
  });
} catch (e) {}

// Save-list helpers: campaign saves are named mp_<campaign>_quick / _auto / _<timestamp>.
hx.kind = id => {
  const m = /^(?:mp_(?:[0-9a-f]{8}_)?)?(quick|auto)$/.exec(id);
  return m ? m[1] : '';
};
hx.tag = id => {
  const m = /^mp_([0-9a-f]{8})_/.exec(id);
  return m ? ' · Game #' + m[1].slice(0, 4).toUpperCase() : '';
};
