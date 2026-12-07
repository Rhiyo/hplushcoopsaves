/*
 * hexenmod - winhttp.dll proxy loaded by Heretic + Hexen (KEX).
 * Forwards every winhttp export to the real system DLL, then runs our mod code.
 */
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include "proxy_names.h"
#include "game.h"

#ifndef HM_VERSION
#define HM_VERSION "dev"
#endif

void *g_real[PROXY_COUNT];

static HMODULE g_self;
static FILE *g_log;

void hm_log(const char *fmt, ...)
{
    if (!g_log) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(g_log, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

/* Directory our DLL lives in (the game dir), with trailing backslash. */
static void self_dir(char *out, DWORD size)
{
    DWORD n = GetModuleFileNameA(g_self, out, size);
    while (n > 0 && out[n - 1] != '\\' && out[n - 1] != '/') n--;
    out[n] = 0;
}

static BOOL proxy_init(void)
{
    char path[MAX_PATH];
    UINT n = GetSystemDirectoryA(path, MAX_PATH);
    if (n == 0 || n > MAX_PATH - 16) return FALSE;
    lstrcatA(path, "\\winhttp.dll");
    HMODULE real = LoadLibraryA(path);
    if (!real) {
        hm_log("ERROR: could not load real winhttp from %s (err %lu)", path, GetLastError());
        return FALSE;
    }
    int missing = 0;
    for (int i = 0; i < PROXY_COUNT; i++) {
        g_real[i] = (void *)GetProcAddress(real, proxy_names[i]);
        if (!g_real[i]) missing++;
    }
    hm_log("real winhttp: %s @%p, %d/%d exports resolved", path, (void *)real, PROXY_COUNT - missing, PROXY_COUNT);
    return TRUE;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = inst;
        DisableThreadLibraryCalls(inst);
        char logpath[MAX_PATH];
        self_dir(logpath, MAX_PATH);
        if (lstrlenA(logpath) + sizeof "hexenmod.log" <= MAX_PATH) { /* else: no log, the mod still runs */
            lstrcatA(logpath, "hexenmod.log");
            g_log = fopen(logpath, "w");
        }
        HMODULE exe = GetModuleHandleA(NULL);
        char exepath[MAX_PATH];
        GetModuleFileNameA(exe, exepath, MAX_PATH);
        hm_log("hexenmod %s loaded into %s (base %p)", HM_VERSION, exepath, (void *)exe);
        if (!proxy_init()) return FALSE;
        game_init();
    } else if (reason == DLL_PROCESS_DETACH) {
        hm_log("hexenmod unloading");
        if (g_log) fclose(g_log);
        g_log = NULL;
    }
    return TRUE;
}
