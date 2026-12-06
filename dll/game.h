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

/* Game instance fields */
#define G_NETMODE         0x6dd4     /* int: 0 single player, 1 client, otherwise host */
#define G_NOT_IN_LEVEL    0x6da8     /* int: nonzero while no level is running */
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
void players_new_campaign(void);
const char *cvar_str(const char *name); /* game.c: a cvar's current value, NULL if unknown */
int load_pending(void); /* game.c: a Load Co-op Match is waiting for the host to be in the level */
int menu_init(void); /* menu.c: serve the patched menu from memory */
int game_init(void);
