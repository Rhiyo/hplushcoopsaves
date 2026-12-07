/*
 * Per-player gear by lobby ID (UNID), for co-op saves.
 *
 * The game keeps players by slot number. A save stores each in-game slot, and loading puts slot N back into
 * slot N, whoever sits there now. A player who joins mid-game gets the first free slot and is reset to
 * starting gear at a start spot. This module adds:
 *   - a table UNID -> last known gear, written next to every co-op save as <save>.hxp and read back on load
 *     (players present are recorded on save; a leaving player is recorded when they leave; absent players
 *     keep their last entry);
 *   - a known player gets their gear back (same class, morph and time left; if they left dead, the game's
 *     respawn rules apply). Anyone who joins a game in progress appears next to the host;
 *   - after a load: a saved slot now held by a different player gets that player's own state and place.
 * Engine layout: see NOTES.md ("Players").
 */
#include <windows.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "game.h"

/* ---- engine layout (game instance G = game0()) ---- */
#define G_MAXPLAYERS     0x5e18   /* int: number of player slots */
#define G_INGAME         0x6dd8   /* uint8_t*: playeringame[slot] */
#define G_PLAYERS        0x6e38   /* player_t**: players[slot] */
#define G_CONSOLEPLAYER  0x6e54   /* int: local player's slot (host: 0) */
#define G_SLOTCLASS      0x6e20   /* int32_t*: class setting per slot (used when a player is reborn) */
#define G_NODES          0x7fa8   /* uint64_t*: lobby UNID per slot (0 = none) */
#define G_NOT_IN_LEVEL_  0x6da8
#define G_NUM_WEAPONS    0x18af38 /* int */
#define G_AMMO_BEGIN     0x18afb0 /* ammo type list: [begin, end) of 8-byte entries */
#define G_AMMO_END       0x18afb8
#define G_NUM_INVTYPES   0x18b228 /* int: inventory capacity; unused entries have type 0xff */

#define P_MO        0x000  /* mobj* */
#define P_CLASS     0x008  /* int */
#define P_STATE     0x00c  /* int: 0 alive, 1 dead, 2 reborn */
#define P_HEALTH    0x040  /* int */
#define P_KEYS      0x084  /* int bitmask (co-op joiners copy the host's) */
#define P_WEAPONS   0x0a8  /* {int type, int value}* (count = G_NUM_WEAPONS) */
#define P_AMMO      0x0b8  /* {int type, int amount}* */
#define P_MAXAMMO   0x0c8  /* {int type, int max}* */
#define P_INV       0x0d8  /* {int type, int count}* (G_NUM_INVTYPES entries, 0xff = empty) */
#define P_INV_SEL   0x0e8  /* int */
#define P_MORPH_CLASS 0x15c /* int: class while morphed, -1 = not morphed */
#define P_MORPH_TICS  0x160
#define P_RAW       0x180  /* the save writes bytes [0, 0x180) raw */

#define MO_X        0x020
#define MO_Y        0x024
#define MO_ANGLE    0x040
#define MO_HEALTH   0x0d8
#define MO_PLAYER   0x0f8

/* functions */
#define RVA_PLAYER_NET    0x33fc70 /* void(uint64 unid, char joining): host-side join/leave of a node */
#define RVA_COOP_SPAWN    0x37a660 /* void(uint slot): spawn at the player's start / any start / near a player */
#define RVA_SPAWN_NEAR    0x379dc0 /* bool({uint slot; mobj* anchor}*, uint angle, char relaxed) */
#define RVA_INIT_WEAPONS  0x3552d0 /* void(list*) */
#define RVA_INIT_AMMO     0x355500 /* void(list*) (ammo and max ammo) */
#define RVA_INIT_INV      0x3557d0 /* void(list*) */
#define RVA_INV_ADD       0x355610 /* bool(list*, int type, int count) */
#define RVA_REMOVE_MOBJ   0x3ce130 /* void(mobj*) */
#define RVA_SPAWN_PLAYER  0x3ce330 /* void(slot, fixed x, fixed y, angle): P_SpawnPlayer */
#define RVA_FITS          0x3c4e90 /* char(mobj*, x, y, radius, fn, fn): position check used by CheckSpot */
#define RVA_FITS_FN1      0x3c4150
#define RVA_FITS_FN2      0x3c3e10
#define RVA_MORPH         0x356090 /* char(player*, const char* class, int flags=0xf): morph cheat's call */
#define RVA_SHOW_MENU     0x3524d0 /* void(slot, const char* menu): open an in-game menu for a player (sent to remotes) */
#define RVA_FINISH_LEVEL  0x3790d0 /* void(slot, char reset): a player's state at level end (keys, powers, items) */
#define RVA_SAME_HUB      0x37e860 /* char(void): the next map is in the current hub (keys/items kept) */
#define RVA_MAP_LOOKUP    0x15c470 /* void*(table*, int key) */
#define G_ITEM_DEFS      0x18b200 /* item table (def +0x2c: most carried into the next level) */
#define G_POWERS_BEGIN   0x18b1a8 /* power defs (int id first): player power timers at +0x5c + id*4 */
#define G_POWERS_END     0x18b1b0
#define RVA_RESET_PLAYER  0x356880 /* void(player*, char free_lists) */
#define G_MAP_A          0x18c900 /* map ids read by the save header ("loadmap") */
#define G_MAP_B          0x18c908
#define G_IS_HEXEN       0x268    /* int: 1 = Hexen (morph is "Pig", else "Chicken") */

#define MAXSLOTS 8
#define MAXW 64
#define MAXA 32
#define MAXI 64

typedef struct gear {
    uint64_t unid;
    int32_t slot;    /* slot at the last save */
    int32_t present; /* in the game at the last save */
    int32_t cls;
    int32_t valid;   /* gear below is usable */
    uint8_t raw[P_RAW];
    int32_t nw, w[MAXW][2];
    int32_t na, a[MAXA][3]; /* type, amount, max */
    int32_t ni, inv[MAXI][2];
    int32_t inv_sel;
    int32_t died;    /* recorded while dead: on return the game's own respawn rules apply to this gear */
    int32_t away_saved; /* a save was made while they were away: they come back next to the host */
    int32_t has_pos, x, y, angle, map_a, map_b; /* where they were (fixed-point), and on which map */
    int32_t fresh;   /* a level ended with pistol start while they were away: starting gear on return */
} gear;

#define MAXENTRIES 32
static gear g_tab[MAXENTRIES];
static int g_ntab;

static uint64_t g_joining;            /* UNID inside the join handler */
static int g_loading;                 /* inside a host load (table already read from the save) */
static gear g_backup[MAXENTRIES];     /* table before a load, restored if the load fails */
static int g_nbackup;
static uint64_t g_spawn_pending[MAXSLOTS]; /* joiners not spawned yet (joined between levels) */

/* ---- access helpers ---- */

static uint8_t *G(void) { return game0(); }
static int maxslots(void)
{
    int n = *(int *)(G() + G_MAXPLAYERS);
    return n > MAXSLOTS ? MAXSLOTS : n;
}
static int ingame(int s) { return (*(uint8_t **)(G() + G_INGAME))[s] != 0; }
static uint8_t *player(int s) { return (*(uint8_t ***)(G() + G_PLAYERS))[s]; }
static uint64_t unid_of(int s)
{
    uint64_t *nodes = *(uint64_t **)(G() + G_NODES);
    return nodes ? nodes[s] : 0;
}
static void map_key(int *a, int *b)
{
    uint8_t *ma = *(uint8_t **)(G() + G_MAP_A), *mb = *(uint8_t **)(G() + G_MAP_B);
    *a = ma ? *(int *)(ma + 0x20) : -1;
    *b = mb ? *(int *)(mb + 0x58) : -1;
}
/* ---- identity ----
 *   online (PlayFab): UNID = the player's PlayFab account id (16 hex digits as a number): permanent. Split-screen
 *     guests log in as their own guest accounts ("GUEST_<primary>_<name>"), so they have their own ids.
 *   offline split-screen (local driver): every player has UNID -1; the key adds which seat it is.
 *   LAN (lanLobbyDriver): UNID is a counter (1, 2, 3... in connection order), not an identity, so LAN players are
 *     keyed by their player name instead (user decision). Same name twice in a game: told apart by slot order. */
#define DRV_PLAYERS      0xf0      /* driver vtable: kexArray<shared ptr>* (data at +0, count at +0xc) */
#define LP_GET_UNID      0x28      /* lobbyPlayer_s vtable: uint64 GetUNID() */
#define LP_INFO          0x10      /* lobbyPlayer_s: kexTMap<kexStr,kexStr> (size, count, load, buckets) */

/* The lobby's name for the player with this UNID ("playername" in their info), or NULL. Read-only walk of the
 * engine's structures (FUN_14016c560 for the player list, typeMap.h layout for the map: node = key kexStr,
 * value kexStr at +0x28, next at +0x50; hash = h * 0x1003f + c). */
static const char *lobby_name(uint64_t unid)
{
    uint8_t *mgr = *(uint8_t **)AT(RVA_MP_MANAGER);
    void **drv = mgr ? *(void ***)(mgr + 0x110) : NULL;
    if (!drv) return NULL;
    typedef uint8_t *(*players_fn)(void *drv);
    uint8_t *arr = ((players_fn)(*(void ***)drv)[DRV_PLAYERS / 8])(drv);
    if (!arr) return NULL;
    void ***it = *(void ****)arr;
    uint32_t n = *(uint32_t *)(arr + 0xc);
    for (uint32_t i = 0; it && i < n && i < 64; i++) {
        void **sp = it[i];                 /* shared pointer: { player*, refcount* } */
        uint8_t *pl = sp ? (uint8_t *)sp[0] : NULL;
        if (!pl) continue;
        typedef uint64_t (*unid_fn)(void *pl);
        if (((unid_fn)(*(void ***)pl)[LP_GET_UNID / 8])(pl) != unid) continue;
        uint64_t *map = (uint64_t *)(pl + LP_INFO);
        if (!map[0] || !map[3]) return NULL;
        uint32_t h = 0;
        for (const char *c = "playername"; *c; c++) h = h * 0x1003f + (uint8_t)*c;
        for (uint8_t *node = ((uint8_t **)map[3])[h % map[0]]; node; node = *(uint8_t **)(node + 0x50)) {
            const char *key = *(const char **)(node + 0x10);
            if (key && strcmp(key, "playername") == 0) {
                const char *val = *(const char **)(node + 0x28 + 0x10);
                return val && *val ? val : NULL;
            }
        }
        return NULL;
    }
    return NULL;
}

/* Identity of slot s before telling same-identity players apart; 0 = none. */
static uint64_t g_lan_unid[MAXSLOTS], g_lan_key[MAXSLOTS]; /* last name key seen per slot (the lobby drops a
                                                               leaving player before we may get to ask) */
static uint64_t base_key(int s)
{
    uint64_t u = unid_of(s);
    if (!u) return 0;
    if (u >= 0x100000000ull) return u; /* PlayFab account, or -1 for offline split-screen */
    const char *name = lobby_name(u);
    if (name) {
        uint64_t h = 0xcbf29ce484222325ull; /* FNV-1a of the name */
        for (const char *c = name; *c; c++) h = (h ^ (uint8_t)*c) * 0x100000001b3ull;
        h = (h & 0x00ffffffffffffffull) | 0x4c00000000000000ull; /* 'L': never 0, never a small number */
        if (g_lan_unid[s] != u) hm_log("players: slot %d LAN player '%s' (connection %llu)", s, name, (unsigned long long)u);
        g_lan_unid[s] = u;
        g_lan_key[s] = h;
        return h;
    }
    return g_lan_unid[s] == u ? g_lan_key[s] : 0;
}

/* Table key for slot s, 0 if the slot has no usable identity. Players with the same identity in one game
 * (offline seats, two LAN players with the same name) are numbered in slot order. */
static uint64_t pid(int s)
{
    uint64_t u = base_key(s);
    if (!u) return 0;
    uint64_t n = 0;
    for (int i = 0; i < s; i++) if (ingame(i) && base_key(i) == u) n++;
    return u ^ (n << 48);
}

static int host_slot(void) { return *(int *)(G() + G_CONSOLEPLAYER); }
static int active(void) { return G() && netmode() == 2 && !deathmatch(); }
/* Each local (split-screen) player has their own game instance, and the engine calls its functions once per
 * instance with this global pointing at it. The hooks only act for the host's instance (the one G() returns). */
#define RVA_CUR_GAME 0x10394a8
static int host_hook(void) { return active() && *(void **)AT(RVA_CUR_GAME) == (void *)G(); }

static gear *find(uint64_t unid)
{
    for (int i = 0; i < g_ntab; i++)
        if (g_tab[i].unid == unid) return &g_tab[i];
    return NULL;
}

/* Who held slot s when the loaded save was made (NULL: slot not in the save). */
static gear *saved_owner(int s)
{
    for (int i = 0; i < g_ntab; i++)
        if (g_tab[i].present && g_tab[i].slot == s) return &g_tab[i];
    return NULL;
}

static gear *find_or_add(uint64_t unid)
{
    gear *e = find(unid);
    if (e) return e;
    if (g_ntab == MAXENTRIES) { /* drop the oldest absent entry */
        int drop = 0;
        for (int i = 0; i < g_ntab; i++) if (!g_tab[i].present) { drop = i; break; }
        memmove(&g_tab[drop], &g_tab[drop + 1], (g_ntab - drop - 1) * sizeof(gear));
        g_ntab--;
    }
    e = &g_tab[g_ntab++];
    memset(e, 0, sizeof *e);
    e->unid = unid;
    e->slot = -1;
    return e;
}

/* ---- capture / restore ---- */

static int capture(gear *e, int s)
{
    uint8_t *p = player(s);
    /* A dead player still holds their gear until they respawn (the respawn decides what they keep), so dead
     * players are recorded too, flagged. */
    if (!p || !*(void **)(p + P_WEAPONS)) return 0;
    uint8_t *g = G();
    e->died = *(int *)(p + P_STATE) != 0 || *(int *)(p + P_HEALTH) <= 0 || !*(void **)(p + P_MO);
    e->away_saved = 0;
    e->fresh = 0;
    uint8_t *mo = *(int *)(g + G_NOT_IN_LEVEL) == 0 ? *(uint8_t **)(p + P_MO) : NULL; /* no level, no position */
    e->has_pos = mo && !e->died;
    if (e->has_pos) {
        e->x = *(int *)(mo + MO_X);
        e->y = *(int *)(mo + MO_Y);
        e->angle = *(int *)(mo + MO_ANGLE);
        map_key(&e->map_a, &e->map_b);
    }
    memcpy(e->raw, p, P_RAW);
    e->cls = *(int *)(p + P_CLASS);

    int32_t *w = *(int32_t **)(p + P_WEAPONS);
    int nw = *(int *)(g + G_NUM_WEAPONS);
    e->nw = 0;
    for (int i = 0; w && i < nw && e->nw < MAXW; i++, e->nw++) {
        e->w[e->nw][0] = w[i * 2];
        e->w[e->nw][1] = w[i * 2 + 1];
    }
    int32_t *am = *(int32_t **)(p + P_AMMO), *mx = *(int32_t **)(p + P_MAXAMMO);
    int na = (int)((*(int64_t *)(g + G_AMMO_END) - *(int64_t *)(g + G_AMMO_BEGIN)) >> 3);
    e->na = 0;
    for (int i = 0; am && mx && i < na && e->na < MAXA; i++, e->na++) {
        e->a[e->na][0] = am[i * 2];
        e->a[e->na][1] = am[i * 2 + 1];
        e->a[e->na][2] = mx[i * 2 + 1];
    }
    int32_t *inv = *(int32_t **)(p + P_INV);
    int ni = *(int *)(g + G_NUM_INVTYPES);
    e->ni = 0;
    for (int i = 0; inv && i < ni && e->ni < MAXI && inv[i * 2] != 0xff; i++, e->ni++) {
        e->inv[e->ni][0] = inv[i * 2];
        e->inv[e->ni][1] = inv[i * 2 + 1];
    }
    e->inv_sel = *(int32_t *)(p + P_INV_SEL);
    e->valid = 1;
    return 1;
}

typedef void (*list_fn)(void *list);
typedef char (*inv_add_fn)(void *list, int type, int count);

/* Put e's gear into slot s, the way the save loader does, and mark the player alive. The caller makes sure
 * the slot's class is e->cls first. */
static void restore(gear *e, int s)
{
    uint8_t *p = player(s);
    int keys = *(int *)(p + P_KEYS);
    if (e->fresh) { /* pistol start since they left: starting gear, as everyone else got */
        *(int *)(p + P_STATE) = 2;
        return;
    }
    if (!e->died) {
        /* raw block, leaving alone everything that is (or may be) a pointer or belongs to the moment: body/class/
         * state, the last input (0x10), the camera target pointer (0x20), the four lists, the message fields,
         * the refcounted pointer at 0x148 and the 8 bytes at 0x150 (cleared by the game at every level end) */
        memcpy(p + 0x28, e->raw + 0x28, P_WEAPONS - 0x28);
        memcpy(p + 0xf0, e->raw + 0xf0, 0x110 - 0xf0);
        memcpy(p + 0x158, e->raw + 0x158, P_RAW - 0x158);
    }
    *(int *)(p + P_KEYS) = keys | *(int *)(e->raw + P_KEYS);
    *(int32_t *)(p + P_MORPH_CLASS) = -1; /* never come back morphed (e.g. left as a pig) */
    *(int32_t *)(p + P_MORPH_TICS) = 0;

    ((list_fn)AT(RVA_INIT_WEAPONS))(p + P_WEAPONS);
    int32_t *w = *(int32_t **)(p + P_WEAPONS);
    int nw = *(int *)(G() + G_NUM_WEAPONS);
    for (int j = 0; w && j < e->nw; j++)
        for (int i = 0; i < nw; i++)
            if (w[i * 2] == e->w[j][0]) { w[i * 2 + 1] = e->w[j][1]; break; }

    ((list_fn)AT(RVA_INIT_AMMO))(p + P_AMMO);
    ((list_fn)AT(RVA_INIT_AMMO))(p + P_MAXAMMO);
    int32_t *am = *(int32_t **)(p + P_AMMO), *mx = *(int32_t **)(p + P_MAXAMMO);
    int na = (int)((*(int64_t *)(G() + G_AMMO_END) - *(int64_t *)(G() + G_AMMO_BEGIN)) >> 3);
    for (int j = 0; am && mx && j < e->na; j++)
        for (int i = 0; i < na; i++)
            if (am[i * 2] == e->a[j][0]) { am[i * 2 + 1] = e->a[j][1]; mx[i * 2 + 1] = e->a[j][2]; break; }

    ((list_fn)AT(RVA_INIT_INV))(p + P_INV);
    for (int j = 0; j < e->ni; j++) ((inv_add_fn)AT(RVA_INV_ADD))(p + P_INV, e->inv[j][0], e->inv[j][1]);
    *(int32_t *)(p + P_INV_SEL) = e->inv_sel;
    /* died: respawn (G_PlayerReborn) keeps or clears these lists by the match's co-op rules, as if they had
     * stayed and respawned; health/armor come from the respawn */
    *(int *)(p + P_STATE) = e->died ? 2 : 0;
}

/* ---- sidecar file <saves>/<id>.hxp ---- */

#define HXP_MAGIC 0x34505848u /* "HXP4" */

/* Open the sidecar for a save id. The path is wide all the way: the profile folder may not fit the ANSI code page. */
static FILE *sidecar_open(const char *id, const wchar_t *mode)
{
    wchar_t base[MAX_PATH] = L"", path[MAX_PATH * 2], wid[160];
    PWSTR w = NULL;
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_SavedGames, 0, NULL, &w)) && w) {
        size_t n = wcslen(w);
        if (n < MAX_PATH) memcpy(base, w, (n + 1) * sizeof(wchar_t));
        CoTaskMemFree(w);
    }
    if (!base[0]) {
        DWORD k = GetEnvironmentVariableW(L"USERPROFILE", base, MAX_PATH);
        if (!k || k >= MAX_PATH - 16) return NULL;
        wcscat(base, L"\\Saved Games");
    }
    size_t i = 0;
    for (const char *c = id; *c; c++, i++) {
        if (i + 1 >= sizeof wid / sizeof *wid) return NULL;
        if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_')) return NULL;
        wid[i] = (wchar_t)*c;
    }
    wid[i] = 0;
    int r = _snwprintf(path, sizeof path / sizeof *path, L"%ls\\Nightdive Studios\\Heretic\\saves\\%ls.hxp", base, wid);
    if (r <= 0 || (size_t)r >= sizeof path / sizeof *path) return NULL;
    return _wfopen(path, mode);
}

/* A record read from disk is only used if everything that later indexes or loops on it is in range. */
static int gear_sane(const gear *e)
{
    return e->nw >= 0 && e->nw <= MAXW && e->na >= 0 && e->na <= MAXA && e->ni >= 0 && e->ni <= MAXI
        && e->cls >= 0 && e->cls < 16 && e->slot >= -1 && e->slot < MAXSLOTS;
}

static void table_write(const char *id)
{
    FILE *f = sidecar_open(id, L"wb");
    if (!f) { hm_log("players: cannot write the player table for %s", id); return; }
    uint32_t hdr[3] = {HXP_MAGIC, (uint32_t)sizeof(gear), (uint32_t)g_ntab};
    fwrite(hdr, sizeof hdr, 1, f);
    fwrite(g_tab, sizeof(gear), g_ntab, f);
    fclose(f);
}

static void table_read(const char *id)
{
    g_ntab = 0;
    FILE *f = sidecar_open(id, L"rb");
    if (!f) { hm_log("players: no player table for %s (older save?)", id); return; }
    uint32_t hdr[3];
    if (fread(hdr, sizeof hdr, 1, f) == 1 && hdr[0] == HXP_MAGIC && hdr[1] == sizeof(gear) && hdr[2] <= MAXENTRIES)
        g_ntab = (int)fread(g_tab, sizeof(gear), hdr[2], f);
    else
        hm_log("players: the player table for %s has an unknown format, ignored", id);
    fclose(f);
    for (int i = 0; i < g_ntab; i++) {
        if (!gear_sane(&g_tab[i])) {
            hm_log("players: the player table for %s is damaged (entry %d), ignored", id, i);
            g_ntab = 0;
            break;
        }
    }
}

static void log_table(const char *what)
{
    hm_log("players: %s, %d known:", what, g_ntab);
    for (int i = 0; i < g_ntab; i++)
        hm_log("  unid %llu slot %d %s class %d map %d/%d pos %d,%d%s %s", (unsigned long long)g_tab[i].unid, g_tab[i].slot,
               g_tab[i].present ? "present" : "absent", g_tab[i].cls, g_tab[i].map_a, g_tab[i].map_b,
               g_tab[i].x >> 16, g_tab[i].y >> 16, g_tab[i].away_saved ? " (saved while away)" : "",
               !g_tab[i].valid ? "no gear" : g_tab[i].died ? "gear recorded (dead)" : "gear recorded");
}

/* ---- hooks ---- */

typedef void (*player_net_fn)(uint64_t unid, char joining);
static player_net_fn o_player_net;

static void hk_player_net(uint64_t unid, char joining)
{
    if (!host_hook()) { o_player_net(unid, joining); return; }
    if (!joining) {
        for (int s = 0; s < maxslots(); s++) {
            if (ingame(s) && unid_of(s) == unid) {
                if (!pid(s)) { hm_log("players: slot %d left (no name or id known for them, not recorded)", s); continue; }
                gear *e = find_or_add(pid(s));
                int ok = capture(e, s);
                e->present = 0;
                hm_log("players: unid %llu left slot %d (%s)", (unsigned long long)unid, s,
                       !ok ? "nothing to record, kept previous gear" : e->died ? "dead: gear recorded" : "gear recorded");
            }
        }
        o_player_net(unid, joining);
        return;
    }
    hm_log("players: unid %llu joining", (unsigned long long)unid);
    g_joining = unid;
    o_player_net(unid, joining);
    g_joining = 0;
    for (int s = 0; s < maxslots(); s++) {
        if (ingame(s) && unid_of(s) == unid) {
            uint8_t *p = player(s);
            /* Level not running (the engine's own test), or no body: the spawn happens at level setup. The body
             * pointer alone isn't enough: a player who left during an intermission leaves a stale one behind. */
            if (p && (*(int *)(G() + G_NOT_IN_LEVEL) != 0 || !*(void **)(p + P_MO))) {
                g_spawn_pending[s] = unid;
                hm_log("players: slot %d will spawn when the level starts", s);
            }
        }
    }
}

typedef void (*coop_spawn_fn)(unsigned slot);
static coop_spawn_fn o_coop_spawn;

/* Spawn slot's player next to the host (behind, then the sides, then in front); else the game's own co-op spot. */
static void spawn_beside_host(unsigned slot)
{
    int hs = host_slot();
    uint8_t *host = (hs >= 0 && hs < MAXSLOTS && (int)slot != hs) ? player(hs) : NULL;
    uint8_t *hmo = host ? *(uint8_t **)(host + P_MO) : NULL;
    if (hmo) {
        struct { uint32_t slot, pad; void *anchor; } who = {slot, 0, hmo};
        typedef char (*near_fn)(void *who, uint32_t angle, char relaxed);
        uint32_t base = *(uint32_t *)(hmo + MO_ANGLE);
        static const int order[8] = {4, 3, 5, 2, 6, 1, 7, 0};
        for (int relaxed = 0; relaxed < 2; relaxed++)
            for (int k = 0; k < 8; k++)
                if (((near_fn)AT(RVA_SPAWN_NEAR))(&who, base + (uint32_t)order[k] * 0x20000000u, (char)relaxed)) {
                    hm_log("players: slot %d spawned next to the host", slot);
                    return;
                }
        hm_log("players: no room next to the host, using a start spot");
    }
    o_coop_spawn(slot);
}

/* Put a player's body in the level as part of a load (a mid-game join always goes next to the host instead):
 *   not in the loaded save (new, or saved while they were away) -> next to the host
 *   dead in the save                                            -> the game's own co-op respawn spot
 *   otherwise                                                   -> where the save has them, if the spot is free */
static void place(unsigned slot, gear *e)
{
    const char *why = !e || !e->valid ? "new player" : e->away_saved ? "saved without them" : NULL;
    if (!why && e->died) { o_coop_spawn(slot); hm_log("players: slot %d respawned at a start spot (left while dead)", slot); return; }
    if (!why) {
        int a, b;
        map_key(&a, &b);
        int hs = host_slot();
        uint8_t *hmo = hs >= 0 && hs < MAXSLOTS && (int)slot != hs && player(hs) ? *(uint8_t **)(player(hs) + P_MO) : NULL;
        typedef char (*fits_fn)(void *mo, int x, int y, int r, void *f1, void *f2);
        if (!e->has_pos || a != e->map_a || b != e->map_b)
            why = "different map";
        else if (hmo && !((fits_fn)AT(RVA_FITS))(hmo, e->x, e->y, 0x50, AT(RVA_FITS_FN1), AT(RVA_FITS_FN2)))
            why = "their spot is blocked";
        else {
            typedef void (*spawn_fn)(unsigned slot, int x, int y, int angle);
            ((spawn_fn)AT(RVA_SPAWN_PLAYER))(slot, e->x, e->y, e->angle);
            hm_log("players: slot %d back where they were", slot);
            return;
        }
    }
    hm_log("players: slot %d next to the host (%s)", slot, why);
    spawn_beside_host(slot);
}

/* Morph them again if they left morphed, with the time they had left. */
static void remorph(unsigned slot, gear *e)
{
    uint8_t *p = player((int)slot);
    int morph = *(int32_t *)(e->raw + P_MORPH_CLASS), tics = *(int32_t *)(e->raw + P_MORPH_TICS);
    if (e->died || morph == -1 || !p || !*(void **)(p + P_MO)) return;
    typedef char (*morph_fn)(void *player, const char *cls, int flags);
    const char *cls = *(int *)(G() + G_IS_HEXEN) == 1 ? "Pig" : "Chicken";
    char ok = ((morph_fn)AT(RVA_MORPH))(p, cls, 0xf);
    if (ok == 1 && tics > 0) *(int32_t *)(p + P_MORPH_TICS) = tics;
    hm_log("players: slot %d morphed again as %s (%d tics left): %s", slot, cls, tics, ok == 1 ? "ok" : "failed");
}

static void hk_coop_spawn(unsigned slot)
{
    if (!host_hook() || slot >= MAXSLOTS) { o_coop_spawn(slot); return; }
    uint64_t raw = unid_of((int)slot), u = pid((int)slot);
    gear *own = g_loading ? saved_owner((int)slot) : NULL;
    /* a joiner, or (during a load) a connected player whose slot was not theirs in the save */
    int joining = raw && (raw == g_joining || raw == g_spawn_pending[slot] || (g_loading && !(own && own->unid == u)));
    g_spawn_pending[slot] = 0;
    if (!joining) { o_coop_spawn(slot); return; }

    uint8_t *p = player((int)slot);
    gear *e = find(u);
    if (e && e->valid) {
        /* Hexen has no class choice before joining: the game shows the class picker after the player is in
         * (FUN_140340020 -> "playerClassMP"), so the class here is only a default. Come back as the recorded
         * class; picking another one in that picker changes class the game's way, keeping the gear. */
        *(int *)(p + P_CLASS) = e->cls;
        (*(int32_t **)(G() + G_SLOTCLASS))[slot] = e->cls; /* also the class a respawn uses */
        restore(e, (int)slot);
        hm_log("players: slot %d unid %llu: restored gear as class %d%s", slot, (unsigned long long)u, e->cls,
               e->died ? " (left while dead: respawn rules apply)" : "");
    } else {
        *(int *)(p + P_STATE) = 2;
        hm_log("players: slot %d unid %llu: %s, starting gear", slot, (unsigned long long)u,
               !e ? "new player" : "no gear recorded");
    }
    if (g_loading) {
        place(slot, e && e->valid ? e : NULL); /* part of a load: a player who is in the save gets their saved spot */
    } else {
        hm_log("players: slot %d joined mid-game: next to the host", slot); /* user rule: every mid-game join */
        spawn_beside_host(slot);
    }
    if (e && e->valid) remorph(slot, e);
    /* during a load "present" still means "was in the save" (saved_owner); players_after_load sets it afterwards */
    if (!g_loading && u) find_or_add(u)->present = 1;
}

/* A player who joined between levels is spawned by the level start (map start spot), not the co-op spawn:
 * give a known player their recorded state there too. */
typedef void *(*spawn_player_fn)(unsigned slot, int x, int y, int angle);
static spawn_player_fn o_spawn_player;

static void *hk_spawn_player(unsigned slot, int x, int y, int angle)
{
    if (!host_hook() || slot >= MAXSLOTS || !g_spawn_pending[slot] || g_spawn_pending[slot] != unid_of((int)slot))
        return o_spawn_player(slot, x, y, angle);
    g_spawn_pending[slot] = 0;
    gear *e = find(pid((int)slot));
    uint8_t *p = player((int)slot);
    if (e && e->valid && p) {
        *(int *)(p + P_CLASS) = e->cls;
        (*(int32_t **)(G() + G_SLOTCLASS))[slot] = e->cls;
        restore(e, (int)slot);
        hm_log("players: slot %d joined between levels: restored gear as class %d", slot, e->cls);
    }
    void *mo = o_spawn_player(slot, x, y, angle);
    if (e && e->valid) remorph(slot, e);
    if (!g_loading && pid((int)slot)) find_or_add(pid((int)slot))->present = 1;
    return mo;
}

/* Level end: the game strips keys, powers and items that don't carry over from each player in the game (unless
 * the next map is in the same hub), and resets everyone with pistol start. Absent players' records get the same,
 * so a key from an earlier level never comes back. */
typedef void (*finish_fn)(unsigned slot, char reset);
static finish_fn o_finish;

static void hk_finish(unsigned slot, char reset)
{
    int hub = ((char (*)(void))AT(RVA_SAME_HUB))() != 0;
    o_finish(slot, reset);
    if (!host_hook() || (int)slot != host_slot()) return; /* once per level end */
    const char *ps = cvar_str("d_pistolStart");
    int pistol = reset || (ps && (atoi(ps) != 0 || strcmp(ps, "true") == 0));
    uint8_t *g = G();
    int n = 0;
    for (int i = 0; i < g_ntab; i++) {
        gear *e = &g_tab[i];
        if (e->present || !e->valid) continue;
        n++;
        if (!hub && !reset) {
            *(int *)(e->raw + P_KEYS) = 0;
            for (uint8_t **pw = *(uint8_t ***)(g + G_POWERS_BEGIN); pw && pw != *(uint8_t ***)(g + G_POWERS_END); pw++) {
                int id = **(int **)pw;
                if (id >= 0 && 0x5c + id * 4 + 4 <= P_RAW) *(int *)(e->raw + 0x5c + id * 4) = 0;
            }
            int k = 0;
            for (int j = 0; j < e->ni; j++) {
                uint8_t *def = ((uint8_t *(*)(void *, int))AT(RVA_MAP_LOOKUP))(g + G_ITEM_DEFS, e->inv[j][0]);
                int keep = def ? *(int *)(def + 0x2c) : e->inv[j][1];
                if (e->inv[j][1] < keep) keep = e->inv[j][1];
                if (keep > 0) { e->inv[k][0] = e->inv[j][0]; e->inv[k][1] = keep; k++; }
            }
            e->ni = k;
        }
        if (pistol) e->fresh = 1;
    }
    if (n) hm_log("players: level end applied to %d absent player(s)%s%s", n,
                  hub ? " (same hub: keys and items kept)" : "", pistol ? " (pistol start: starting gear)" : "");
}

/* Class picker ("playerClassMP"): the game opens it for each player once they are in. A returning player keeps
 * their recorded class, so they don't get it. While a Load Co-op Match is pending, it is held for everyone and
 * shown after the load to players the save doesn't know. */
typedef void (*show_menu_fn)(unsigned slot, const char *menu);
static show_menu_fn o_show_menu;
static uint8_t g_held_picker[MAXSLOTS];

/* A Load Co-op Match save has just gone in at match start. The host's game start (FUN_1401f76e0) asks for the
 * host's class picker right after; the host's class comes from the save. Before the load moved to match start the
 * picker was held by load_pending(); now the load is already done by then. A host with a recorded identity (LAN,
 * online) was skipped by the "returning" rule, a host in a local match has none and got the picker (2026-12-07). */
static DWORD g_match_loaded_at;
void players_match_loaded(void) { g_match_loaded_at = GetTickCount() | 1; }

static void hk_show_menu(unsigned slot, const char *menu)
{
    if (host_hook() && menu) hm_log("players: the game asks for menu '%s' for slot %u", menu, slot);
    if (!host_hook() || slot >= MAXSLOTS || !menu || strcmp(menu, "playerClassMP") != 0) { o_show_menu(slot, menu); return; }
    gear *e = find(pid((int)slot));
    if (g_match_loaded_at && (int)slot == host_slot()) {
        DWORD age = GetTickCount() - g_match_loaded_at;
        g_match_loaded_at = 0;
        if (age < 15000) {
            hm_log("players: slot %d is the host of a loaded match, no class picker", slot);
            return;
        }
    }
    if (load_pending()) {
        g_held_picker[slot] = 1;
        hm_log("players: slot %d class picker held until the save is loaded", slot);
        return;
    }
    if (e && e->valid) {
        hm_log("players: slot %d is returning as class %d, no class picker", slot, e->cls);
        return;
    }
    o_show_menu(slot, menu);
}

static void show_held_pickers(void)
{
    for (int s = 0; s < MAXSLOTS; s++) {
        if (!g_held_picker[s]) continue;
        g_held_picker[s] = 0;
        gear *e = find(pid(s));
        if (s == host_slot()) continue; /* the host's class comes from the save they loaded */
        if (s < maxslots() && ingame(s) && !(e && e->valid)) {
            hm_log("players: slot %d is not in the save, showing the class picker", s);
            o_show_menu((unsigned)s, "playerClassMP");
        }
    }
}

/* ---- save / load ---- */

void players_on_saved(const char *save_id)
{
    if (!active()) return;
    for (int i = 0; i < g_ntab; i++) g_tab[i].present = 0;
    for (int s = 0; s < maxslots(); s++) {
        uint64_t u0 = pid(s);
        if (ingame(s) && u0 && find(u0)) find(u0)->present = 2; /* mark: in game now */
    }
    for (int i = 0; i < g_ntab; i++) {
        if (g_tab[i].present != 2) g_tab[i].away_saved = 1; /* saved without them */
        g_tab[i].present = 0;
    }
    for (int s = 0; s < maxslots(); s++) {
        uint64_t u = pid(s);
        if (!ingame(s) || !u) continue;
        gear *e = find_or_add(u);
        int ok = capture(e, s);
        e->present = 1;
        e->slot = s;
        if (!ok) hm_log("players: slot %d had nothing to record, kept previous gear", s);
    }
    table_write(save_id);
    log_table(save_id);
}

static uint64_t g_pending_backup[MAXSLOTS];

void players_before_load(const char *save_id)
{
    if (!active()) return;
    memcpy(g_backup, g_tab, sizeof g_tab);
    g_nbackup = g_ntab;
    table_read(save_id);
    log_table(save_id);
    memcpy(g_pending_backup, g_spawn_pending, sizeof g_spawn_pending);
    memset(g_spawn_pending, 0, sizeof g_spawn_pending);
    g_loading = 1;
}

static void after_load(const char *save_id, int ok);

/* The work after a load calls engine functions (position check, spawn, remove) that act on the engine's "current"
 * game instance. With split-screen the loader can return with a guest's instance current, which has no level:
 * the position check crashed there (2026-12-07, null subsector in FUN_1403c4e90). So the host's instance is made
 * current for the duration, the way the engine switches instances itself (pointer + index), and put back. */
void players_after_load(const char *save_id, int ok)
{
    uint8_t **cur = (uint8_t **)AT(RVA_CUR_GAME_PTR);
    unsigned *idx = (unsigned *)AT(RVA_CUR_GAME_IDX);
    uint8_t *was = *cur;
    unsigned was_idx = *idx;
    if (g_loading && was != game0())
        hm_log("players: after the load the engine's current instance was %u, not the host's; switched for the fix-ups", was_idx);
    *cur = game0();
    *idx = 0;
    after_load(save_id, ok);
    *cur = was;
    *idx = was_idx;
}

static void after_load(const char *save_id, int ok)
{
    if (!g_loading) return;
    g_loading = 0;
    if (!ok) {
        memcpy(g_tab, g_backup, sizeof g_tab);
        g_ntab = g_nbackup;
        memcpy(g_spawn_pending, g_pending_backup, sizeof g_spawn_pending); /* nothing was loaded: as before */
        for (int s = 0; s < MAXSLOTS; s++) if (g_held_picker[s]) { g_held_picker[s] = 0; o_show_menu((unsigned)s, "playerClassMP"); }
        return;
    }
    (void)save_id;
    /* The host's own character is whatever the save holds for the host. The host's identity can differ from when
     * the save was made (online it is their account, on LAN their player name), and the save lives on the host's
     * machine, so the host is not matched by identity: the saved host record simply becomes theirs. Without this
     * a save made online and loaded as a LAN match (or the reverse) reset the host to starting gear (seen
     * 2026-12-07). Other players are still matched by identity. */
    {
        int hs = host_slot();
        uint64_t hu = hs >= 0 && hs < MAXSLOTS && ingame(hs) ? pid(hs) : 0;
        gear *ho = hu ? saved_owner(hs) : NULL;
        if (ho && ho->unid != hu) {
            gear *stale = find(hu); /* an older record under the host's current identity: superseded */
            hm_log("players: host slot %d: the save's host record (unid %llu) is now unid %llu%s", hs,
                   (unsigned long long)ho->unid, (unsigned long long)hu, stale ? " (older record replaced)" : "");
            if (stale) {
                int si = (int)(stale - g_tab), hi = (int)(ho - g_tab);
                memmove(&g_tab[si], &g_tab[si + 1], (size_t)(g_ntab - si - 1) * sizeof g_tab[0]);
                g_ntab--;
                if (hi > si) hi--;
                ho = &g_tab[hi];
            }
            ho->unid = hu;
        }
    }
    /* Slots restored from the save but now held by a different player: give them their own gear.
     * Two passes: first take out every such body, then place the players, so that a player whose saved spot is
     * under another mismatched body (two players who swapped slots) still finds it free. */
    uint8_t fix[MAXSLOTS] = {0};
    for (int s = 0; s < maxslots() && s < MAXSLOTS; s++) {
        uint64_t u = pid(s);
        if (!ingame(s) || !u) continue;
        gear *owner = saved_owner(s);
        if (!owner || owner->unid == u) continue; /* spawned by the loader (handled) or their own save state */
        uint8_t *p = player(s);
        uint8_t *mo = p ? *(uint8_t **)(p + P_MO) : NULL;
        if (!p || !mo || *(uint8_t **)(mo + MO_PLAYER) != p) {
            hm_log("players: slot %d held unid %llu's save but has no body, left as loaded", s, (unsigned long long)owner->unid);
            continue;
        }
        /* the body and state in this slot are the other player's */
        *(void **)(mo + MO_PLAYER) = NULL;
        *(void **)(p + P_MO) = NULL;
        ((void (*)(void *))AT(RVA_REMOVE_MOBJ))(mo);
        fix[s] = 1;
    }
    for (int s = 0; s < maxslots() && s < MAXSLOTS; s++) {
        if (!fix[s]) continue;
        uint64_t u = pid(s);
        gear *owner = saved_owner(s);
        gear *mine = find(u);
        uint8_t *p = player(s);
        if (mine && mine->valid && !mine->fresh) {
            *(int *)(p + P_CLASS) = mine->cls;
            (*(int32_t **)(G() + G_SLOTCLASS))[s] = mine->cls;
            restore(mine, s);
        } else { /* new player, or pistol start since they left: starting gear, not the other player's state */
            ((void (*)(void *, char))AT(RVA_RESET_PLAYER))(p, 1);
            if (mine && mine->valid) {
                *(int *)(p + P_CLASS) = mine->cls;
                (*(int32_t **)(G() + G_SLOTCLASS))[s] = mine->cls;
            }
            *(int *)(p + P_STATE) = 2;
        }
        hm_log("players: slot %d held unid %llu's save; gave it to unid %llu (%s)", s,
               (unsigned long long)(owner ? owner->unid : 0), (unsigned long long)u,
               !mine ? "new player" : !mine->valid ? "nothing recorded" : mine->fresh ? "starting gear" : "own gear");
        place((unsigned)s, mine && mine->valid ? mine : NULL);
        if (mine && mine->valid && !mine->fresh) remorph((unsigned)s, mine);
    }
    /* from here on "present" means "in the game now": players who were in the save but are not connected count
     * as absent (level-end rules apply to their record; they are placed by the usual rules when they join) */
    for (int i = 0; i < g_ntab; i++) g_tab[i].present = 0;
    for (int s = 0; s < maxslots(); s++) {
        uint64_t u = pid(s);
        if (ingame(s) && u) find_or_add(u)->present = 1;
    }
    show_held_pickers();
}

void players_new_campaign(void)
{
    g_ntab = 0;
    memset(g_spawn_pending, 0, sizeof g_spawn_pending);
    memset(g_held_picker, 0, sizeof g_held_picker);
}

int players_init(void)
{
    return hook(RVA_PLAYER_NET, hk_player_net, (void **)&o_player_net, "player join/leave")
        && hook(RVA_COOP_SPAWN, hk_coop_spawn, (void **)&o_coop_spawn, "co-op spawn")
        && hook(RVA_SHOW_MENU, hk_show_menu, (void **)&o_show_menu, "in-game menu")
        && hook(RVA_SPAWN_PLAYER, hk_spawn_player, (void **)&o_spawn_player, "player spawn")
        && hook(RVA_FINISH_LEVEL, hk_finish, (void **)&o_finish, "level finish");
}
