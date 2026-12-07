/*
 * Heretic + Hexen (KEX) engine layout for the supported build.
 * Addresses are RVAs (Ghidra address - 0x140000000). See NOTES.md for how each was found.
 */
#pragma once
#include <stdint.h>

/* Supported build: Steam heretic.exe, PE TimeDateStamp 0x68f17b81, SizeOfImage 0x152d000. */
#define HH_PE_TIMESTAMP   0x68f17b81u
#define HH_SIZE_OF_IMAGE  0x152d000u

/* Globals */
#define RVA_GAME0         0x12723e8  /* void* : game instance for local player 0 (DAT_1412723e8) */
#define RVA_CONSOLE       0xf4a500   /* console object; vtable slot 0x158 = printf(this, fmt, ...) */
#define RVA_OSIRIS        0x124d670  /* game-instance object (vtable +0xa0 save, +0xa8 load) passed as self to RVA_LOAD_GAME */
#define RVA_CVAR_MANAGER  0x1038bd0  /* void* : cvar manager passed to RVA_CVAR_FIND */

#define RVA_MP_MANAGER    0x1334a38  /* kexMultiplayerManager*; +0x110 lobby driver, +0x4c session state (0/3 = none) */

/* Game instance fields */
#define G_NETMODE         0x6dd4     /* int: 0 single player, 1 client, otherwise host */
#define G_NOT_IN_LEVEL    0x6da8     /* int: nonzero while no level is running */
#define G_GAMEACTION      0x6da4     /* int: pending action for the game tick (FUN_140378a20); 1 = load the level */
#define RVA_CUR_GAME_IDX  0xe7ad40   /* uint: index of that instance (DAT_140e7ad40) */
#define RVA_CUR_GAME_PTR  0x10394a8  /* void* : game instance the engine is running right now (DAT_1410394a8) */
#define RVA_INIT_NEW      0x37d330   /* void(skill, map, char): G_InitNew: sets up a new game and builds its first level
                                        (calls G_DoLoadLevel last). Host match start: FUN_14033cb10; the save
                                        loader FUN_14037b3e0 also goes through it. */
#define RVA_GAME_TICK     0x378a20   /* void(void): G_Ticker, once per game tic per instance (from TryRunTics
                                        FUN_140347340, which then advances gametic and runs the network) */
#define RVA_DISPLAY       0x33b070   /* void(int): D_Display: draws the current instance's view into its screen buffer;
                                        on a state change it starts the screen wipe from what the buffer held */
#define RVA_VIEW_OVERLAY  0x1615e0   /* void(char): draws, over every local view, what is not part of the screen buffer:
                                        the crosshair and the name of the player being looked at (cvar
                                        hud_playername). Called from the instance's draw FUN_140155a80. */
#define G_SCREEN          0x18ab20   /* uint8_t*: the instance's screen buffer, one palette index per pixel (D_Display
                                        copies G_SCREEN_W * G_SCREEN_H bytes of it as the wipe's start picture) */
#define G_WIPE_STATE      0x5ab0     /* int: the state the screen last showed. D_Display starts the screen wipe when it
                                        differs from G_NOT_IN_LEVEL (the current state); a level load sets it to -1.
                                        The engine cancels a wipe by copying the current state into it (FUN_14033cb10,
                                        Net_ReadWorldSpawn). While a wipe runs (flag G+0x5abc) that instance's
                                        NetUpdate FUN_1403408e0 does nothing: it reads no input and sends nothing. */
#define G_SCREEN_W        0xda430    /* int */
#define G_SCREEN_H        0xda434    /* int */
/* Host snapshots (sender FUN_14034b030, lowest-ack FUN_14034ad30) */
#define G_NET_ACK         0x6160     /* int*: [0] = number of the newest snapshot sent; [slot] = newest one that
                                        slot's client has confirmed */
#define G_CMD_QUEUED      0x60d0     /* int*: [slot] = inputs received from that client and not yet played. The game
                                        tic plays all of them at once (P_Ticker FUN_140404060) and zeroes it; a level
                                        load zeroes it too (FUN_14033ec50). Receiver FUN_140340020 caps it at 64. */
#define G_SLOTS           0x5e18     /* int: number of player slots */
#define G_CONSOLEPLAYER   0x6e54     /* int: this machine's player slot */
#define G_INGAME_ARR      0x6dd8     /* uint8_t*: playeringame[slot] */
#define RVA_NET_RESET     0x133721c  /* int: snapshot number when the level last (re)started (set by FUN_140349d00 in
                                        every level load); a client that confirmed a later one has loaded the level */
#define RVA_NET_STAMP     0x1337218  /* int: counts snapshots built (FUN_14034c8d0 adds 1 each time). A thing whose own stamp
                                        (+0x2fc) is older than the previous snapshot gets a new network slot; things
                                        read from a save have stamp 0 */
#define RVA_NET_LEFT_OUT  0x13371f0  /* int: entities that did not fit in the newest snapshot; -1 = all sent */
#define G_DEATHMATCH      0x6dd0     /* byte: deathmatch mode (printed as "deathmatch: %i" at startup) */
#define G_SKILL           0x6db4     /* int: gameskill 0-4 (first byte G_DoSaveGame writes) */

/* Functions */
#define RVA_DO_SAVE       0x149d70   /* bool(void* osiris, kexStr* name, char flag): save command handler */
#define RVA_LOAD_GAME     0x14a0e0   /* const char*(void* gameInstance, kexStr* id): load save by id, NULL = ok */

#define RVA_SAVE_HEADER   0x49c9c0   /* msvcStr*(msvcStr* out): builds the save's HEADER JSON (jsoncpp writeString) */
#define RVA_OP_NEW        0x87aee0   /* void* operator new(size_t) */
#define RVA_OP_DELETE     0x87aeac   /* void operator delete(void*, size_t) */
#define RVA_JS_EXEC       0x4c9c50   /* void(void* ui, kexStr* cmd, void*, void*): kex.ExecuteCommand from the menu */
#define RVA_CVAR_FIND     0x1e0100   /* cvar*(void* manager, const char* name) */

/* Byte patches. Each turns a "je" that skips a multiplayer refusal into an unconditional jmp; the client-only
 * refusal is enforced in our save hook instead. Bytes are verified before patching. */
typedef struct hh_patch {
    uint32_t rva;
    uint8_t orig[2], repl[2];
    const char *name;
} hh_patch;
static const hh_patch HH_PATCHES[] = {
    /* RVA_DO_SAVE: skip "Cannot save in multiplayer." */
    {0x149db6, {0x74, 0x34}, {0xEB, 0x34}, "save handler multiplayer check"},
    /* "save" console command (FUN_140158d40, used by F5 "save quick"): silently returned in network games */
    {0x158d95, {0x74, 0x10}, {0xEB, 0x10}, "save console command multiplayer check"},
    /* "load" console command (FUN_140158e40, used by F9 "load quick"); clients are refused in our load hook */
    {0x158e95, {0x74, 0x10}, {0xEB, 0x10}, "load console command multiplayer check"},
    /* map-start autosave (FUN_14049d540): "if (d_autosave && netmode == 0 && ...)": drop the netmode test (jne -> nop).
     * Clients' autosaves are skipped silently in our save hook. */
    {0x49d5a2, {0x75, 0x1d}, {0x90, 0x90}, "autosave multiplayer check"},
};

/* Engine string (layout seen in the save/load code: data pointer at +0x10, length at +0x18). */
typedef struct kexStr {
    char inline_buf[16];
    char *data;
    uint64_t length;
    uint64_t capacity;
} kexStr;

/* MSVC std::string (jsoncpp output): inline buffer when cap < 16, else heap pointer in the first 8 bytes. */
typedef struct msvcStr {
    union { char buf[16]; char *ptr; } u;
    uint64_t size;
    uint64_t cap; /* excluding the terminator */
} msvcStr;

void hm_log(const char *fmt, ...);

/* game.c */
extern uint8_t *g_base;
#define AT(rva) ((void *)(g_base + (rva)))
void *game0(void);
int netmode(void);
int deathmatch(void);
int hook(uint32_t rva, void *detour, void **orig, const char *name);

/* players.c: per-player gear by lobby ID (UNID) */
int players_init(void);
void players_on_saved(const char *save_id);  /* after a successful host save in co-op */
void players_before_load(const char *save_id);       /* host is about to load this co-op save */
void players_after_load(const char *save_id, int ok); /* ... and the load finished (ok = succeeded) */
void players_match_loaded(void);                         /* a Load Co-op Match save went in: no class picker for the host */
void players_new_campaign(void);
const char *cvar_str(const char *name); /* game.c: a cvar's current value, NULL if unknown */
int load_pending(void); /* game.c: a Load Co-op Match is waiting for the host to be in the level */
int menu_init(void); /* menu.c: serve the patched menu from memory */
int game_init(void);
