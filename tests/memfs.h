/* memfs.h: a storage and a memory for the fuzzers, all of it in the PC's memory, where both can be full or fail. */
#ifndef MEMFS_H
#define MEMFS_H
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fs.h"

static uint32_t rs;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static bool one_in(unsigned n) { return n && rnd() % n == 0; }

/* ------------------------------------------------------------ a storage */
typedef struct { bool used, dir; char path[FS_PATH_MAX]; uint8_t *data; uint32_t n; } Node;
#define NODES 700
static Node node[NODES];
static uint32_t room, fails;                    /* bytes left; one call in FAILS does not work */
static int find(const char *p) { for (int i = 0; i < NODES; ++i) if (node[i].used && !strcmp(node[i].path, p)) return i; return -1; }
static bool parent_there(const char *p)
{
    char q[FS_PATH_MAX]; snprintf(q, sizeof q, "%s", p);
    char *s = strrchr(q, '/'); if (!s) return false;
    if (s == q) return true;
    *s = 0; int i = find(q); return i >= 0 && node[i].dir;
}
static int add(const char *p, bool dir)
{
    if (strlen(p) >= FS_PATH_MAX || !parent_there(p)) return -1;
    for (int i = 0; i < NODES; ++i) if (!node[i].used) { node[i] = (Node){ .used = true, .dir = dir }; strcpy(node[i].path, p); return i; }
    return -1;
}
static void drop(int i) { room += node[i].n; free(node[i].data); node[i] = (Node){0}; }
static int f_list(void *c, const char *dir, FsListCb cb, void *user)
{
    (void)c;
    if (one_in(fails)) return -1;
    size_t l = strcmp(dir, "/") ? strlen(dir) : 0;
    if (l) { int i = find(dir); if (i < 0 || !node[i].dir) return -1; }
    for (int i = 0; i < NODES; ++i) {
        if (!node[i].used || strncmp(node[i].path, dir, l) || node[i].path[l] != '/' || strchr(node[i].path + l + 1, '/')) continue;
        char *name = strdup(node[i].path + l + 1);              /* gone when the callback is over, as the calculator's buffer is */
        int r = cb(user, name, node[i].dir, node[i].n, 1000u + (uint32_t)i);
        free(name);
        if (r < 0) break;
    }
    return 0;
}
static int f_read(void *c, const char *p, uint32_t off, void *buf, uint32_t len)
{
    (void)c;
    int i = find(p);
    if (i < 0 || node[i].dir || one_in(fails)) return -1;
    if (off >= node[i].n) return 0;
    if (len > node[i].n - off) len = node[i].n - off;
    memcpy(buf, node[i].data + off, len);
    return (int)len;
}
static void f_read_done(void *c) { (void)c; }
static int open_files;
static int f_create(void *c, const char *p)
{
    (void)c;
    int i = find(p);
    if (one_in(fails) || (i >= 0 && node[i].dir)) return -1;
    if (i < 0) i = add(p, false);
    if (i < 0) return -1;
    room += node[i].n; free(node[i].data); node[i].data = NULL; node[i].n = 0;
    ++open_files;
    return i;
}
static int f_write(void *c, int h, const void *b, uint32_t n)
{
    (void)c;
    if (h < 0 || h >= NODES || !node[h].used) { printf("written to a file that is not open\n"); abort(); }
    if (one_in(fails) || n > room) return -1;
    node[h].data = realloc(node[h].data, node[h].n + n + 1);
    memcpy(node[h].data + node[h].n, b, n);
    node[h].n += n; room -= n;
    return (int)n;
}
static int f_close(void *c, int h) { (void)c; (void)h; if (--open_files < 0) { printf("closed twice\n"); abort(); } return one_in(fails) ? -1 : 0; }
static int f_mkdir(void *c, const char *p) { (void)c; return one_in(fails) || find(p) >= 0 ? -1 : add(p, true) < 0 ? -1 : 0; }
static bool inside(const char *p, const char *dir) { size_t l = strlen(dir); return !strncmp(p, dir, l) && p[l] == '/'; }
static int f_rmdir(void *c, const char *p)
{
    (void)c;
    int i = find(p);
    if (i < 0 || !node[i].dir || one_in(fails)) return -1;
    for (int k = 0; k < NODES; ++k) if (node[k].used && inside(node[k].path, p)) return -1;
    drop(i); return 0;
}
static bool fs_tell;                            /* print what is done to it */
static int f_unlink(void *c, const char *p) { (void)c; int i = find(p); if (fs_tell) printf("      unlink %s: %d\n", p, i); if (i < 0 || node[i].dir || one_in(fails)) return -1; drop(i); return 0; }
static int f_rename(void *c, const char *a, const char *b)
{
    (void)c;
    int i = find(a);
    if (fs_tell) printf("      rename %s to %s: %d, %d\n", a, b, i, find(b));
    if (i < 0 || find(b) >= 0 || !parent_there(b) || inside(b, a) || one_in(fails)) return -1;
    char from[FS_PATH_MAX]; strcpy(from, a);
    size_t la = strlen(from), lb = strlen(b);
    for (int k = 0; k < NODES; ++k) if (node[k].used && inside(node[k].path, from) && strlen(node[k].path) - la + lb >= FS_PATH_MAX) return -1;
    for (int k = 0; k < NODES; ++k)
        if (node[k].used && inside(node[k].path, from)) { char q[2 * FS_PATH_MAX]; snprintf(q, sizeof q, "%s%s", b, node[k].path + la); strcpy(node[k].path, q); }
    strcpy(node[i].path, b);
    return 0;
}
static uint32_t f_now(void *c) { (void)c; return rnd(); }
static int f_space(void *c, uint64_t *total, uint64_t *left) { (void)c; if (one_in(fails)) return -1; *total = 1u << 20; *left = room; return 0; }
static uint8_t *scratch; static uint32_t scratch_n, scratch_cap;
static int f_scratch_open(void *c) { (void)c; if (one_in(fails)) return -1; scratch_n = 0; return NODES; }
static int f_scratch_io(void *c, int h, uint32_t off, void *buf, uint32_t len, bool write)
{
    (void)c;
    if (h != NODES || one_in(fails) || off > scratch_n || (!write && off + len > scratch_n)) return -1;
    if (off + len > scratch_n) { if (off + len - scratch_n > room) return -1; room -= off + len - scratch_n; scratch_n = off + len; }
    if (scratch_n > scratch_cap) scratch = realloc(scratch, scratch_cap = 2 * scratch_n);
    if (write) memcpy(scratch + off, buf, len); else memcpy(buf, scratch + off, len);
    return 0;
}
static void f_scratch_close(void *c, int h) { (void)c; if (h != NODES) abort(); room += scratch_n; scratch_n = 0; }
static const FsBackend fs = { .list = f_list, .read = f_read, .read_done = f_read_done, .create = f_create, .write = f_write, .close = f_close, .mkdir = f_mkdir,
    .rmdir = f_rmdir, .unlink = f_unlink, .rename = f_rename, .now = f_now, .space = f_space,
    .scratch_open = f_scratch_open, .scratch_io = f_scratch_io, .scratch_close = f_scratch_close };

/* ------------------------------------------------------------- a memory */
static unsigned no_memory; static long pieces;
static size_t in_use, most_used, limit;         /* bytes; LIMIT: how many there are, 0: enough */
static void *m_alloc(size_t n)
{
    if (one_in(no_memory) || (limit && in_use + n > limit)) return NULL;
    size_t *p = malloc(n + 16);
    *p = n; in_use += n; if (in_use > most_used) most_used = in_use;
    ++pieces;
    return memset(p + 16 / sizeof *p, 0xA5, n);
}
static void m_free(void *p)
{
    if (!p) { printf("free(NULL)\n"); abort(); }
    size_t *q = (size_t *)p - 16 / sizeof(size_t);
    in_use -= *q; --pieces; free(q);
}
static const FsAllocator mem = { m_alloc, m_free };
#endif
