/*
 * In-memory menu patch: the game reads menu/index.js out of Common.kpf through its file system (FUN_140121470,
 * VFS vtable slot +0x70). We let it read the original, then hand back a patched copy (our helper prepended and
 * every patch from ui/patch_menu.py applied). Nothing is written to disk and no developer mode is needed.
 * If any patch does not match exactly once (game update), the original menu is served unchanged.
 */
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "game.h"
#include "menu_patch.h"

#define RVA_VFS_READ   0x121470 /* buf*(vfs*, buf* out, strview* name, tag) */
#define RVA_TAG_ALLOC  0x2216a0 /* void*(size, tag, file, line): kpf tagged allocation */
#define RVA_BUF_ATTACH 0x0f2490 /* void(buf*, void* data, int): set data, release the old one */
#define RVA_TAG_MARK   0x221b80 /* void(void* data, ...): as kpf.cpp does after attaching */

typedef struct strview { const char *p; size_t n; } strview;
typedef struct vfsbuf { char *data; void *ref; int64_t size; int32_t status; int32_t flags; } vfsbuf;

typedef vfsbuf *(*vfs_read_fn)(void *vfs, vfsbuf *out, strview *name, uint64_t tag);
static vfs_read_fn o_vfs_read;

/* Replace the one occurrence of old in *s (length *n) with repl; returns 0 if old is not there exactly once. */
static int replace_once(char **s, size_t *n, const char *old, const char *repl)
{
    size_t lo = strlen(old), lr = strlen(repl);
    char *hit = NULL;
    for (char *q = *s; (q = strstr(q, old)) != NULL; q += lo) {
        if (hit) return 0;
        hit = q;
    }
    if (!hit) return 0;
    size_t at = (size_t)(hit - *s), nn = *n - lo + lr;
    char *t = malloc(nn + 1);
    if (!t) return 0;
    memcpy(t, *s, at);
    memcpy(t + at, repl, lr);
    memcpy(t + at + lr, hit + lo, *n - at - lo + 1);
    free(*s);
    *s = t;
    *n = nn;
    return 1;
}

static vfsbuf *hk_vfs_read(void *vfs, vfsbuf *out, strview *name, uint64_t tag)
{
    vfsbuf *r = o_vfs_read(vfs, out, name, tag);
    if (!name || name->n != 13 || !name->p || _strnicmp(name->p, "menu/index.js", 13) != 0) return r;
    if (!out || out->status != 0 || !out->data || out->size <= 0) { hm_log("menu: index.js not read (status %d)", out ? out->status : -1); return r; }
    if (out->size > 13 && memcmp(out->data, "/* hexenmod ", 12) == 0) { hm_log("menu: index.js already patched (loose file)"); return r; }

    size_t n = (size_t)out->size;
    char *s = malloc(n + 1);
    if (!s) return r;
    memcpy(s, out->data, n);
    s[n] = 0;
    for (size_t i = 0; i < MENU_PATCH_COUNT; i++) {
        if (!replace_once(&s, &n, MENU_PATCHES[i].old, MENU_PATCHES[i].repl)) {
            hm_log("menu: patch '%s' did not match exactly once; serving the original menu (game updated?)",
                   MENU_PATCHES[i].name);
            free(s);
            return r;
        }
    }
    size_t lh = strlen(MENU_HELPER), total = lh + n;
    typedef char *(*alloc_fn)(int64_t size, uint64_t tag, const char *file, int line);
    char *d = ((alloc_fn)AT(RVA_TAG_ALLOC))((int64_t)total + 1, tag, "kexEngine\\source\\enginelib\\kpf.cpp", 0x341);
    if (!d) { free(s); hm_log("menu: allocation failed, serving the original menu"); return r; }
    memcpy(d, MENU_HELPER, lh);
    memcpy(d + lh, s, n + 1);
    free(s);
    ((void (*)(vfsbuf *, void *, int))AT(RVA_BUF_ATTACH))(out, d, 0);
    ((void (*)(void *))AT(RVA_TAG_MARK))(d);
    out->size = (int64_t)total;
    hm_log("menu: served patched index.js (%u patches, %llu bytes)", (unsigned)MENU_PATCH_COUNT, (unsigned long long)total);
    return r;
}

int menu_init(void)
{
    return hook(RVA_VFS_READ, hk_vfs_read, (void **)&o_vfs_read, "menu file read");
}
