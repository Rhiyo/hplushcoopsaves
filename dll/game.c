/*
 * Game hooks: host-only saving in multiplayer, "mp_" save names, client load refusal.
 */
#include <windows.h>
#include <string.h>
#include <stdio.h>
#include "game.h"
#include "MinHook.h"

uint8_t *g_base;


void *game0(void)
{
    return *(void **)AT(RVA_GAME0);
}

/* 0 = single player / no game, 1 = client, 2+ = host */
int netmode(void)
{
    uint8_t *g = game0();
    return g ? *(int *)(g + G_NETMODE) : 0;
}

/* Deathmatch: the mod stays out of the way entirely (no saving or loading, like the unmodded game). */
int deathmatch(void)
{
    uint8_t *g = game0();
    return g && *(uint8_t *)(g + G_DEATHMATCH) != 0;
}

static void console_print(const char *msg)
{
    void *con = AT(RVA_CONSOLE);
    typedef void (*print_fn)(void *self, const char *fmt, ...);
    print_fn fn = *(print_fn *)(*(uint8_t **)con + 0x158);
    fn(con, "%s", msg);
}

/* Build a kexStr that points at our own buffer. The engine only reads it; we never hand it over for freeing. */
static void kexstr_wrap(kexStr *s, char *buf)
{
    memset(s, 0, sizeof *s);
    s->data = buf;
    s->length = strlen(buf);
    s->capacity = s->length < 16 ? 16 : s->length;
}

static const char *kexstr_cstr(const kexStr *s)
{
    if (!s || !s->data) return "";
    return s->data;
}

/* ---- campaigns ----
 * Every multiplayer game ("campaign") has an 8-hex-digit id; its saves are named mp_<id>_<name> so quick/auto
 * saves of different games never overwrite each other. A new match gets a new id (hx_campaign_new from the
 * menu); loading a save switches to that save's id. Older saves without an id (mp_quick etc.) still load. */
static char g_cid[9];
static char g_pending[128]; /* save to load once the host is in the level (see pending_check) */
static int g_settings_due;  /* the save was loaded at level start; the menu's settings go in at its next tick */
int load_pending(void) { return g_pending[0] != 0; }

static void campaign_new(const char *why)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    uint32_t v = (uint32_t)(t.QuadPart ^ (t.QuadPart >> 32)) ^ (uint32_t)GetTickCount() * 2654435761u;
    snprintf(g_cid, sizeof g_cid, "%08x", v ? v : 1u);
    hm_log("campaign %s (%s)", g_cid, why);
}

/* If id is mp_<8 hex>_..., copy the campaign id into out (9 bytes) and return 1. */
static int campaign_of(const char *id, char *out)
{
    if (strncmp(id, "mp_", 3) != 0 || strlen(id) < 13 || id[11] != '_') return 0;
    for (int i = 3; i < 11; i++)
        if (!((id[i] >= '0' && id[i] <= '9') || (id[i] >= 'a' && id[i] <= 'f'))) return 0;
    memcpy(out, id + 3, 8);
    out[8] = 0;
    return 1;
}

static void campaign_from_save(const char *id)
{
    char c[9];
    if (campaign_of(id, c)) {
        if (strcmp(c, g_cid) != 0) {
            memcpy(g_cid, c, sizeof c);
            hm_log("campaign %s (from save %s)", g_cid, id);
        }
    } else {
        campaign_new("loaded a save without a campaign id");
    }
}

/* Multiplayer name for a save/load request. Returns 0 if the name is already an mp_ save (keep it). */
static int mp_name(const kexStr *name, char *out, size_t outsize, int saving)
{
    const char *n = kexstr_cstr(name);
    if (strncmp(n, "mp_", 3) == 0) return 0;
    if (!g_cid[0]) {
        if (!saving) { /* nothing loaded or started yet this session: old-style name */
            snprintf(out, outsize, "mp_%s", n);
            return 1;
        }
        campaign_new("first save with no campaign");
    }
    int num;
    char tail;
    if (saving && sscanf(n, "save_%d%c", &num, &tail) == 1) {
        /* the engine's new-save counter restarts every session; use a timestamp so saves stay unique */
        SYSTEMTIME t;
        GetLocalTime(&t);
        snprintf(out, outsize, "mp_%s_%04d%02d%02d_%02d%02d%02d", g_cid, t.wYear, t.wMonth, t.wDay, t.wHour,
                 t.wMinute, t.wSecond);
    } else {
        snprintf(out, outsize, "mp_%s_%s", g_cid, n);
    }
    return 1;
}

/* ---- save ---- */

typedef uint64_t (*do_save_fn)(void *self, kexStr *name, char flag);
static do_save_fn o_do_save;

static uint64_t hk_do_save(void *self, kexStr *name, char flag)
{
    int nm = netmode();
    if (nm == 1 || (nm != 0 && deathmatch())) {
        hm_log("save '%s' refused: %s", kexstr_cstr(name), nm == 1 ? "client" : "deathmatch");
        if (strcmp(kexstr_cstr(name), "auto") != 0) console_print("Cannot save in multiplayer.\n");
        return 0;
    }
    if (nm != 0 && (g_pending[0] || g_settings_due) && strcmp(kexstr_cstr(name), "auto") == 0) {
        hm_log("autosave skipped: a Load Match save is about to be loaded");
        return 0;
    }
    if (nm != 0 && name && name->length > 0) {
        char buf[256];
        if (mp_name(name, buf, sizeof buf, 1)) {
            kexStr renamed;
            kexstr_wrap(&renamed, buf);
            hm_log("host save '%s' -> '%s'", kexstr_cstr(name), buf);
            uint64_t r = o_do_save(self, &renamed, flag);
            hm_log("host save result %d", (int)(r & 0xff));
            if (r & 0xff) players_on_saved(buf);
            return r;
        }
    }
    uint64_t r = o_do_save(self, name, flag);
    hm_log("save '%s' netmode %d result %d", kexstr_cstr(name), nm, (int)(r & 0xff));
    if (nm != 0 && (r & 0xff)) players_on_saved(kexstr_cstr(name));
    return r;
}

/* ---- load ---- */

typedef const char *(*load_game_fn)(void *self, kexStr *id);
static load_game_fn o_load_game;

/* In a multiplayer session (lobby or match), by the test the stock save handler uses (FUN_140149d70). */
static int in_session(void)
{
    uint8_t *mgr = *(uint8_t **)AT(RVA_MP_MANAGER);
    if (!mgr || !*(void **)(mgr + 0x110)) return 0;
    int state = *(int *)(mgr + 0x4c);
    return state != 0 && state != 3;
}

static void hold_begin(void);

static const char *hk_load_game(void *self, kexStr *id)
{
    int nm = netmode();
    if (nm != 0 && deathmatch()) {
        hm_log("load '%s' refused: deathmatch", kexstr_cstr(id));
        console_print("Cannot load in deathmatch.\n");
        return "not_found";
    }
    if (nm == 1) {
        hm_log("load '%s' refused: client", kexstr_cstr(id));
        console_print("Only the host can load a game in multiplayer.\n");
        return "not_found";
    }
    if (in_session() && (!game0() || *(int *)((uint8_t *)game0() + G_NOT_IN_LEVEL) != 0)) {
        /* The stock "load" command does nothing in a multiplayer session; our patch lets it through for the host
         * in a level. In a lobby or between levels it must stay off (loading there crashes the engine). */
        hm_log("load '%s' refused: in a multiplayer session with no level running", kexstr_cstr(id));
        return "not_found";
    }
    if (nm != 0) {
        char buf[256];
        if (mp_name(id, buf, sizeof buf, 0)) {
            kexStr renamed;
            kexstr_wrap(&renamed, buf);
            hm_log("host load '%s' -> '%s'", kexstr_cstr(id), buf);
            players_before_load(buf);
            const char *r = o_load_game(self, &renamed);
            hm_log("host load result %s", r ? r : "ok");
            players_after_load(buf, !r);
            if (!r) {
                campaign_from_save(buf);
                hold_begin();
            }
            return r;
        }
    }
    hm_log("load '%s' netmode %d", kexstr_cstr(id), nm);
    if (nm != 0) players_before_load(kexstr_cstr(id));
    const char *r = o_load_game(self, id);
    hm_log("load result %s", r ? r : "ok");
    if (nm != 0) players_after_load(kexstr_cstr(id), !r);
    if (!r && nm != 0) {
        campaign_from_save(kexstr_cstr(id));
        hold_begin();
    }
    return r;
}

/* ---- cvars ---- */

/* String value of a cvar, mirroring how the save writer reads it (FUN_14037c590). NULL if unknown. */
const char *cvar_str(const char *name)
{
    typedef uint8_t *(*find_fn)(void *mgr, const char *name);
    void *mgr = *(void **)AT(RVA_CVAR_MANAGER);
    if (!mgr) return NULL;
    uint8_t *cv = ((find_fn)AT(RVA_CVAR_FIND))(mgr, name);
    if (!cv) return NULL;
    uint32_t flags = *(uint32_t *)(cv + 0x20);
    if (((flags >> 8) & 1) == 0) {
        uint64_t idx = 0;
        if ((flags >> 11) & 1) {
            uint32_t u = (uint32_t)(*(int *)(cv + 0x6c) - 1);
            if ((int)u < 1) idx = u;
        }
        uint8_t *values = *(uint8_t **)(cv + 0x60);
        return values ? *(const char **)(values + idx * 0x20) : NULL;
    }
    typedef const char *(*get_fn)(void *cv, int idx);
    get_fn get = *(get_fn *)(cv + 0x48);
    return get ? get(cv, 0) : NULL;
}

/* ---- save header: remember settings that the HEADER JSON doesn't carry ---- */

/* Settings stored in our "hexenmod" block. The engine restores several of these from the level data itself;
 * we store them so the menu can show them before loading. */
static const char *const HEADER_CVARS[] = {
    "d_pistolStart", "d_fastMonsters", "d_noMonsters", "d_respawnMonsters", "d_modernCooperative",
    "d_friendlyfire", "d_itemBehaviour",
};

static char *msvcstr_data(msvcStr *s)
{
    return s->cap > 15 ? s->u.ptr : s->u.buf;
}

/* Replace the contents of an MSVC std::string using the game's allocator. Only for small strings (the
 * library uses an aligned layout at 4 KiB and above, which we don't reproduce). */
static int msvcstr_set(msvcStr *s, const char *text, size_t n)
{
    if (n <= s->cap) {
        memcpy(msvcstr_data(s), text, n);
    } else {
        uint64_t cap = n | 15;
        if (cap + 1 >= 0x1000 || s->cap + 1 >= 0x1000) return 0;
        typedef void *(*new_fn)(size_t);
        typedef void (*delete_fn)(void *, size_t);
        char *p = ((new_fn)AT(RVA_OP_NEW))(cap + 1);
        if (!p) return 0;
        memcpy(p, text, n);
        if (s->cap > 15) ((delete_fn)AT(RVA_OP_DELETE))(s->u.ptr, s->cap + 1);
        s->u.ptr = p;
        s->cap = cap;
    }
    s->size = n;
    msvcstr_data(s)[n] = 0;
    return 1;
}

typedef msvcStr *(*save_header_fn)(msvcStr *out);
static save_header_fn o_save_header;

static msvcStr *hk_save_header(msvcStr *out)
{
    msvcStr *r = o_save_header(out);
    uint8_t *g = game0();
    if (!g || netmode() < 2 || !out || out->size < 2 || out->size > 4000 || out->cap < out->size) return r;

    const char *json = msvcstr_data(out);
    size_t len = out->size;
    while (len > 0 && json[len - 1] != '}') len--; /* strip trailing whitespace */
    if (len < 2) return r;

    static char buf[4000];
    int n = snprintf(buf, sizeof buf, "%.*s%s\"hexenmod\":{\"mp\":true,\"campaign\":\"%s\",\"skill\":%d,\"cvars\":{",
                     (int)(len - 1), json, len > 2 ? "," : "", g_cid, *(int *)(g + G_SKILL));
    for (size_t i = 0; i < sizeof HEADER_CVARS / sizeof *HEADER_CVARS && n > 0 && n < (int)sizeof buf - 64; i++) {
        const char *v = cvar_str(HEADER_CVARS[i]);
        if (!v || strlen(v) > 32 || strpbrk(v, "\"\\")) continue;
        n += snprintf(buf + n, sizeof buf - n, "%s\"%s\":\"%s\"", buf[n - 1] == '{' ? "" : ",", HEADER_CVARS[i], v);
    }
    if (n <= 0 || n + 4 >= (int)sizeof buf) {
        hm_log("save header too long, not tagged");
        return r;
    }
    memcpy(buf + n, "}}}", 4);
    n += 3;
    if (!msvcstr_set(out, buf, (size_t)n)) {
        hm_log("save header not tagged (size)");
        return r;
    }
    hm_log("save header: %s", msvcstr_data(out));
    return r;
}

/* ---- commands from the menu (kex.ExecuteCommand("hx_...")) ---- */

typedef void (*js_exec_fn)(void *ui, kexStr *cmd, void *a, void *b);
static js_exec_fn o_js_exec;

/* Pending "Load Match": the lobby starts a normal match on the save's map; once the host is in the level we load
 * the save (loading straight from the lobby crashes: the lobby has torn the world down), then re-apply the
 * settings edited on the Create Match screen, because loading restores the saved ones. */
#define MAX_AFTER 24
static char g_after[MAX_AFTER][96];
static int g_after_n;
static int g_after_skill = -1;
static int g_ready_ticks;
static int g_reapply_left;

static void run_after(void *ui, void *a, void *b)
{
    for (int i = 0; i < g_after_n; i++) {
        kexStr k;
        kexstr_wrap(&k, g_after[i]);
        o_js_exec(ui, &k, a, b);
    }
    uint8_t *g = game0();
    if (g && g_after_skill >= 0) *(int *)(g + G_SKILL) = g_after_skill;
    for (int i = 0; i < g_after_n; i++) {
        char name[96];
        if (sscanf(g_after[i], "%95s", name) == 1) {
            const char *v = cvar_str(name);
            hm_log("  %s = %s", name, v ? v : "?");
        }
    }
    if (g) hm_log("  skill = %d", *(int *)(g + G_SKILL));
}

/* ---- hold after a load ----
 * A load replaces the level on the host at once, but every other player's game has to load the level again and be
 * sent the whole world, which takes several snapshots. Stock never loads in multiplayer, so nothing waits for that:
 * monsters would fight the host while the others are still coming in, shown at the map start. So after a load the
 * host's game does not run until every player in the game has confirmed a snapshot that had the whole world in it
 * (the engine's own counters, read-only), or HOLD_MAX_MS passes. Snapshots keep flowing meanwhile: only the game
 * tic is skipped. Nothing is sent that stock doesn't send; the other players need no mod. A player who takes longer
 * than the limit simply comes in a little late, like someone joining a running game. */
#define HOLD_MAX_MS 10000
#define HOLD_SETTLE 10       /* snapshots (about 0.3 s) */
static unsigned g_unwipe; /* bit per local instance: cancel its wipe at its next drawn frame */
static int g_hold;          /* 1: waiting for a full snapshot to go out; 2: for it to be confirmed; 3: settling */
static DWORD g_hold_start;
static int g_hold_tic;

/* Ends a hold. */
static void hold_end(void)
{
    g_hold = 0;
}

static int others_behind(uint8_t *g, int need, int *count)
{
    int *ack = *(int **)(g + G_NET_ACK);
    uint8_t *in = *(uint8_t **)(g + G_INGAME_ARR);
    int n = *(int *)(g + G_SLOTS), host = *(int *)(g + G_CONSOLEPLAYER), behind = 0;
    *count = 0;
    if (!ack || !in) return 0;
    for (int i = 0; i < n && i < 64; i++) {
        if (i == host || !in[i]) continue;
        (*count)++;
        if (ack[i] < need) behind++;
    }
    return behind;
}

static void hold_begin(void)
{
    uint8_t *g = game0();
    int count;
    hold_end();
    if (!g || netmode() != 2 || deathmatch()) return;
    others_behind(g, 0, &count);
    if (!count) return;
    g_hold = 1;
    g_unwipe = 0;
    g_hold_start = GetTickCount();
    hm_log("hold: game paused until the other %d player(s) have the loaded level", count);
}

/* 1 = keep holding */
static int hold_check(uint8_t *g)
{
    int count = 0, behind = 0;
    DWORD waited = GetTickCount() - g_hold_start;
    if (netmode() != 2 || *(int *)(g + G_NOT_IN_LEVEL) != 0) {
        hold_end();
        hm_log("hold: ended (no level running)");
        return 0;
    }
    if (g_hold == 1) {
        behind = others_behind(g, *(int *)AT(RVA_NET_RESET) + 1, &count);
        int *ack = *(int **)(g + G_NET_ACK);
        if (count && !behind && ack && *(int *)AT(RVA_NET_LEFT_OUT) < 0) {
            g_hold = 2;
            g_hold_tic = ack[0];
        }
    }
    if (g_hold == 2) {
        behind = others_behind(g, g_hold_tic, &count);
        int *ack = *(int **)(g + G_NET_ACK);
        if (count && !behind && ack) {
            /* Having the world is not yet "can play": a game that has just reloaded the level confirms it and then
             * stops for about 0.75 s (its screen transition; measured 2026-12-07: no word from it for ~26 tics).
             * So also wait until it has confirmed HOLD_SETTLE more snapshots, i.e. it is talking steadily. */
            g_hold = 3;
            g_hold_tic = ack[0] + HOLD_SETTLE;
        }
    }
    if (g_hold == 3) behind = others_behind(g, g_hold_tic, &count);
    if (!count || (g_hold == 3 && !behind)) {
        hold_end();
        hm_log("hold: everyone is in after %lu ms, game running", (unsigned long)waited);
        return 0;
    }
    if (waited >= HOLD_MAX_MS) {
        hm_log("hold: gave up after %lu ms (stage %d, %d of %d player(s) not in yet), game running",
               (unsigned long)waited, g_hold, behind, count);
        hold_end();
        return 0;
    }
    return 1;
}

typedef void (*tick_fn)(void);
static tick_fn o_game_tick;

static void hk_game_tick(void)
{
    uint8_t *g = game0();
    int mine = g && *(uint8_t **)AT(RVA_CUR_GAME_PTR) == g;
    if (g_hold && mine && hold_check(g)) {
        /* Inputs that arrive while the game is held are dropped, as the engine itself does on a level load.
         * Otherwise they pile up (no tic plays them) and the first tic after the hold plays them all at once:
         * that player would lurch forward by everything they pressed during the pause. */
        int *queued = *(int **)(g + G_CMD_QUEUED);
        int n = *(int *)(g + G_SLOTS);
        for (int i = 0; queued && i < n && i < 64; i++) queued[i] = 0;
        return;
    }
    o_game_tick();
}

/* Loads the pending save. Returns 1 if it loaded. */
static int pending_load(const char *when)
{
    char id[128];
    memcpy(id, g_pending, sizeof id);
    g_pending[0] = 0;
    g_ready_ticks = 0;
    kexStr k;
    kexstr_wrap(&k, id);
    hm_log("Load Match: %s, loading '%s'", when, id);
    players_before_load(id);
    const char *r = o_load_game(AT(RVA_OSIRIS), &k);
    hm_log("Load Match: load result %s (netmode now %d)", r ? r : "ok", netmode());
    players_after_load(id, !r);
    if (r) { /* the match goes on as a normal new one: it must not write into an earlier match's saves or gear */
        campaign_new("Load Match failed");
        players_new_campaign();
        return 0;
    }
    campaign_from_save(id);
    players_match_loaded();
    hold_begin();
    return 1;
}

/* While the game is held, every local player's view is black (palette index 0; D_Display clears with it too) and
 * is not drawn: the loaded level has not run a tic yet (camera, weapon and status bar are not set up).
 *
 * No screen wipe after a hold. The engine's wipe takes about 0.75 s, and while an instance wipes it reads no input
 * and sends nothing (NetUpdate returns early). The stock host does not wipe after a load, only the other players
 * do, so after a load the game ran, monsters attacked, and the player whose screen was still wiping could not
 * move (measured 2026-12-07: a split-screen guest silent for 26 tics). So each local instance's pending wipe is
 * cancelled the way the engine cancels one (shown state = current state) before its first frame after the hold:
 * the picture goes from black straight to the game, for all local players at the same moment. Players on other
 * machines keep their own game's wipe; the hold waits for it (HOLD_SETTLE).
 * Tried and dropped the same day: forcing the host's wipe as well so everyone fades in together (user reported
 * enemies not showing after a load with that build; cause not found). */
typedef void (*display_fn)(uint32_t p);
static display_fn o_display;

static void black_screen(uint8_t *g)
{
    uint8_t *buf = *(uint8_t **)(g + G_SCREEN);
    int w = *(int *)(g + G_SCREEN_W), h = *(int *)(g + G_SCREEN_H);
    if (buf && w > 0 && h > 0 && w <= 16384 && h <= 16384) memset(buf, 0, (size_t)w * (size_t)h);
}

static void hk_display(uint32_t p)
{
    uint8_t *cur = *(uint8_t **)AT(RVA_CUR_GAME_PTR);
    int inst = -1;
    for (int i = 0; cur && i < 8; i++)
        if (*(uint8_t **)((uint8_t *)AT(RVA_GAME0) + i * 16) == cur) inst = i;
    if (g_hold && inst >= 0) {
        if (GetTickCount() - g_hold_start >= HOLD_MAX_MS + 1000) {
            hold_end(); /* the game tic that ends a hold never came: don't leave the screen black */
            hm_log("hold: ended by the display (no game tic for %d ms)", HOLD_MAX_MS + 1000);
        } else {
            g_unwipe |= 1u << inst;
            black_screen(cur);
            return;
        }
    }
    if (inst >= 0 && (g_unwipe & (1u << inst))) {
        g_unwipe &= ~(1u << inst);
        *(int *)(cur + G_WIPE_STATE) = *(int *)(cur + G_NOT_IN_LEVEL);
    }
    o_display(p);
}

/* The crosshair and the "player you are looking at" name are drawn over the views by a separate pass, so they
 * showed on top of the black screen. Not drawn while the game is held. */
typedef void (*overlay_fn)(uint64_t p);
static overlay_fn o_view_overlay;

static void hk_view_overlay(uint64_t p)
{
    if (g_hold) return;
    o_view_overlay(p);
}

/* The save goes in as part of the match's own start: right after the engine has set up the new game and built the
 * fresh level (G_InitNew), before that level has run a tic, been drawn, or been sent to anyone. Players see the
 * lobby, then the saved game. A joiner (mod or no mod) is in the same position as someone joining any running game:
 * whenever their game gets there, the host tells them which level is running and they load it (stock:
 * Net_ReadWorldSpawn). If the conditions below aren't met, nothing is lost: pending_check loads it a moment later,
 * as 0.0.1 did. The save loader itself goes through G_InitNew, hence the depth count. */
typedef void (*init_new_fn)(uint64_t skill, uint64_t map, uint64_t p);
static init_new_fn o_init_new;
static int g_init_depth;

static void hk_init_new(uint64_t skill, uint64_t map, uint64_t p)
{
    uint8_t *g = game0();
    int mine = g && *(uint8_t **)AT(RVA_CUR_GAME_PTR) == g;
    g_init_depth++;
    o_init_new(skill, map, p);
    if (g_pending[0] && mine && g_init_depth == 1) {
        int nm = netmode(), dm = deathmatch(), st = *(int *)(g + G_NOT_IN_LEVEL);
        if (nm >= 2 && !dm && st == 0 && game0() == g) {
            if (pending_load("match start")) {
                /* Things read from a save carry snapshot stamp 0 and network slot 0. The sender gives a thing a
                 * fresh slot only if its stamp is older than the previous snapshot; in a process that has built no
                 * snapshot yet the counter is 0, the loaded things look current, and the sender writes through a
                 * slot table that doesn't exist (crash at 14034d1e2, seen 2026-12-07). Loading later never hit this
                 * because the fresh level had already sent snapshots. Start the counter where "0" is old. */
                int *stamp = (int *)AT(RVA_NET_STAMP);
                if (*stamp < 2) *stamp = 2;
                if (g_after_skill >= 0) *(int *)(g + G_SKILL) = g_after_skill;
                g_settings_due = 1; /* cvars go through the menu's command path: at its next tick (<= 0.5 s) */
            }
        } else {
            hm_log("Load Match: not loading at match start (netmode %d, deathmatch %d, state %d)", nm, dm, st);
        }
    }
    g_init_depth--;
}

/* Called on every menu->engine command (the menu sends hx_tick every 500 ms while a load is pending). */
static void pending_check(void *ui, void *a, void *b)
{
    if (g_settings_due) {
        g_settings_due = 0;
        hm_log("re-applying settings");
        run_after(ui, a, b);
        g_reapply_left = 4;
        return;
    }
    if (g_reapply_left > 0) {
        if (--g_reapply_left == 0) {
            hm_log("re-applying settings (second pass)");
            run_after(ui, a, b);
        }
        return;
    }
    if (!g_pending[0]) return;
    uint8_t *g = game0();
    if (g && netmode() >= 2 && deathmatch()) {
        hm_log("Load Match: match is deathmatch, not loading '%s'", g_pending);
        g_pending[0] = 0;
        return;
    }
    int ready = g && netmode() >= 2 && *(int *)(g + G_NOT_IN_LEVEL) == 0;
    if (!ready) { g_ready_ticks = 0; return; }
    if (++g_ready_ticks < 3) return; /* fallback path: let the level settle for ~1 s */

    if (!pending_load("host is in the level (late path)")) return;
    hm_log("re-applying settings");
    run_after(ui, a, b);
    g_reapply_left = 4; /* once more ~2 s later, in case the load finishes late */
}

static void hk_js_exec(void *ui, kexStr *cmd, void *a, void *b)
{
    const char *c = kexstr_cstr(cmd);
    if (strncmp(c, "hx_", 3) != 0) {
        o_js_exec(ui, cmd, a, b);
        pending_check(ui, a, b);
        return;
    }
    if (strcmp(c, "hx_tick") == 0) {
        pending_check(ui, a, b);
        return;
    }
    if (strcmp(c, "hx_tick") != 0) hm_log("menu command: %s", c);
    int v;
    char arg[128];
    if (strncmp(c, "hx_pending ", 11) == 0) {
        snprintf(g_pending, sizeof g_pending, "%s", c + 11);
        g_after_n = 0;
        g_after_skill = -1;
        g_ready_ticks = 0;
        g_reapply_left = 0;
        g_settings_due = 0;
        return;
    }
    if (strcmp(c, "hx_campaign_new") == 0) {
        g_pending[0] = 0;
        campaign_new("new match");
        players_new_campaign();
        return;
    }
    if (strcmp(c, "hx_cancel") == 0) {
        g_pending[0] = 0;
        return;
    }
    if (strncmp(c, "hx_after ", 9) == 0) {
        if (g_after_n < MAX_AFTER && sscanf(c + 9, "%80[a-zA-Z0-9_] %d", arg, &v) == 2)
            snprintf(g_after[g_after_n++], sizeof g_after[0], "%s %d", arg, v);
        return;
    }
    if (sscanf(c, "hx_after_skill %d", &v) == 1) {
        if (v >= 0 && v <= 4) g_after_skill = v;
        return;
    }
    if (strcmp(c, "hx_loaded") == 0) return;
    if (strncmp(c, "hx_log ", 7) == 0) return; /* already logged above */
    hm_log("unknown hx command");
}

/* ---- setup ---- */

static int check_build(void)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)g_base;
    IMAGE_NT_HEADERS64 *nt = (IMAGE_NT_HEADERS64 *)(g_base + dos->e_lfanew);
    DWORD ts = nt->FileHeader.TimeDateStamp, size = nt->OptionalHeader.SizeOfImage;
    if (ts != HH_PE_TIMESTAMP || size != HH_SIZE_OF_IMAGE) {
        hm_log("unsupported heretic.exe build (timestamp 0x%08lx, size 0x%lx); mod disabled",
               (unsigned long)ts, (unsigned long)size);
        return 0;
    }
    for (size_t i = 0; i < sizeof HH_PATCHES / sizeof *HH_PATCHES; i++) {
        if (memcmp(AT(HH_PATCHES[i].rva), HH_PATCHES[i].orig, 2) != 0) {
            hm_log("%s: bytes differ from expected; mod disabled", HH_PATCHES[i].name);
            return 0;
        }
    }
    return 1;
}

static int patch_bytes(void *at, const uint8_t *bytes, size_t n)
{
    DWORD old;
    if (!VirtualProtect(at, n, PAGE_EXECUTE_READWRITE, &old)) return 0;
    memcpy(at, bytes, n);
    VirtualProtect(at, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, n);
    return 1;
}

int hook(uint32_t rva, void *detour, void **orig, const char *name)
{
    MH_STATUS s = MH_CreateHook(AT(rva), detour, orig);
    if (s == MH_OK) s = MH_EnableHook(AT(rva));
    if (s != MH_OK) {
        hm_log("hook %s failed: %s", name, MH_StatusToString(s));
        return 0;
    }
    return 1;
}

int game_init(void)
{
    g_base = (uint8_t *)GetModuleHandleA(NULL);
    if (!check_build()) return 0;
    if (MH_Initialize() != MH_OK) {
        hm_log("MinHook init failed");
        return 0;
    }
    int ok = hook(RVA_DO_SAVE, hk_do_save, (void **)&o_do_save, "save")
          && hook(RVA_LOAD_GAME, hk_load_game, (void **)&o_load_game, "load")
          && hook(RVA_SAVE_HEADER, hk_save_header, (void **)&o_save_header, "save header")
          && hook(RVA_JS_EXEC, hk_js_exec, (void **)&o_js_exec, "menu command")
          && hook(RVA_INIT_NEW, hk_init_new, (void **)&o_init_new, "match start")
          && hook(RVA_GAME_TICK, hk_game_tick, (void **)&o_game_tick, "game tick")
          && hook(RVA_DISPLAY, hk_display, (void **)&o_display, "display")
          && hook(RVA_VIEW_OVERLAY, hk_view_overlay, (void **)&o_view_overlay, "view overlay")
          && players_init()
          && menu_init();
    if (!ok) {
        MH_DisableHook(MH_ALL_HOOKS);
        return 0;
    }
    for (size_t i = 0; i < sizeof HH_PATCHES / sizeof *HH_PATCHES; i++) {
        if (!patch_bytes(AT(HH_PATCHES[i].rva), HH_PATCHES[i].repl, 2)) {
            hm_log("patching %s failed", HH_PATCHES[i].name);
            while (i-- > 0) patch_bytes(AT(HH_PATCHES[i].rva), HH_PATCHES[i].orig, 2); /* leave the game stock */
            MH_DisableHook(MH_ALL_HOOKS);
            return 0;
        }
    }
    hm_log("game hooks installed (multiplayer saving enabled for host)");
    return 1;
}
