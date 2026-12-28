/* nDrive - calculator file system backend.
 * Copyright (C) 2026 Rodrigo. GNU GPL v3 or later.
 */
#include "calcfs.h"

#include <fcntl.h>
#include <libndls.h>
#include <string.h>

#include "resident.h"
#include "usbbg.h"

#define S_DIR 0040000u

typedef struct {
    unsigned short st_dev;
    unsigned int st_ino, st_mode;
    unsigned short st_nlink, st_uid, st_gid, st_rdev;
    unsigned int st_size, st_atime, st_mtime, st_ctime;
} NucStat;

static struct {
    int fd;                             /* the file that the computer is reading, and when it last did */
    uint32_t read_ms;
    char path[FS_PATH_MAX];
    void *(*opendir)(const char *);
    struct { char d_name[1]; } *(*readdir)(void *);
    int (*closedir)(void *);
    int (*stat)(const char *, NucStat *);
    int (*mkdir)(const char *, int);
    int (*rmdir)(const char *);
    void *(*malloc)(size_t);
    void (*free)(void *);
} fs = { .fd = -1 };

/* The folder shown as "/" to the computer: "" (everything) or e.g. "/documents". */
static char base[32];

static const char *real(const char *path, char *out) {
    if (!base[0]) return path;
    size_t b = strlen(base), n = strlen(path);
    if (n == 1 && path[0] == '/') n = 0;
    if (b + n + 1 > FS_PATH_MAX + sizeof(base)) n = 0;
    memcpy(out, base, b);
    memcpy(out + b, path, n);
    out[b + n] = 0;
    return out;
}
#define REAL(p) real((p), (char[FS_PATH_MAX + sizeof(base)]){0})

void calcfs_set_root(const char *dir) {
    size_t n = strlen(dir);
    if (n >= sizeof(base)) return;
    memcpy(base, dir, n + 1);
}

bool calcfs_save(const char *path, const char *text) {
    int fd = resident_open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return false;
    size_t n = strlen(text);
    bool ok = resident_write(fd, text, n) == (int)n;
    return resident_close(fd) >= 0 && ok;
}

/* ------------------------------------------------------- NspireLogs.zip
 * /documents/NspireLogs.zip is an empty placeholder: the OS builds the archive
 * of its log files only when the TI link asks for that name. For a computer
 * that reads files directly, the OS's own routine is called when the folder is
 * listed, and the placeholder then reads as the archive it wrote. */
#define LOGS_ZIP "/documents/NspireLogs.zip"

static struct {
    bool on;
    void (*build)(char *path);
    char path[64];              /* the archive the OS wrote, "" if none */
    uint32_t size, built_at;
} logs;

void calcfs_virtual_logs(bool on, void (*build)(char *path)) {
    logs.on = on && build;
    logs.build = build;
}

/* Build the archive unless that was done in the last half minute (a listing
   is soon followed by the read, which must find the size it was told). */
static uint32_t logs_size(void) {
    uint32_t t = resident_seconds();
    if (logs.path[0] && t - logs.built_at < 30u) return logs.size;
    static char buf[64];
    strcpy(buf, LOGS_ZIP);
    logs.build(buf);
    buf[49] = 0;
    NucStat st;
    memset(&st, 0, sizeof(st));
    logs.path[0] = 0;
    logs.size = 0;
    if (!strcmp(buf, LOGS_ZIP) || fs.stat(buf, &st) < 0 || !st.st_size) return 0;
    strcpy(logs.path, buf);
    logs.size = st.st_size;
    logs.built_at = t;
    return logs.size;
}

/* ---------------------------------------------------------- scratch file */

static const char *const scratch_paths[2] = { "/tmp/ndrive.swp", "/documents/ndless/ndrive.swp.tns" };
static const char *scratch_path;

static int scratch_open(void *ctx) {
    (void)ctx;
    for (unsigned i = 0; i < 2; ++i) {
        int fd = resident_open(scratch_paths[i], O_RDWR | O_CREAT | O_TRUNC, 0666);
        if (fd >= 0) { scratch_path = scratch_paths[i]; return fd; }
    }
    return -1;
}

static int scratch_io(void *ctx, int h, uint32_t off, void *buf, uint32_t len, bool write) {
    (void)ctx;
    if (resident_seek(h, (int)off, SEEK_SET) < 0) return -1;
    for (uint32_t done = 0; done < len;) {
        int n = write ? resident_write(h, (const char *)buf + done, len - done)
                      : resident_read(h, (char *)buf + done, len - done);
        if (n <= 0) return -1;
        done += (uint32_t)n;
    }
    return 0;
}

static void scratch_close(void *ctx, int h) {
    (void)ctx;
    resident_close(h);
    if (scratch_path) resident_remove(scratch_path);
    scratch_path = NULL;
}

static bool is_scratch(const char *name) {
    return !strcmp(name, "ndrive.swp") || !strcmp(name, "ndrive.swp.tns");
}

/* stat() looks for a file in its folder from the beginning. For every file of a
   folder of 300 that takes 5 s, and the calculator stands still. But an open
   folder begins with what the file system knows of the entry that readdir()
   returns next (Nucleus's DSTAT), so all of it can be read there. */
enum { DSTAT_NAME = 0x0d, DSTAT_ATTR = 0x10d, DSTAT_TIME = 0x118, DSTAT_DATE = 0x11a, DSTAT_SIZE = 0x120, DSTAT_END = 0x124 };

typedef struct { uint32_t size, mtime; bool is_dir; } Entry;
#define YEARS_70_80 315532800u          /* TI-OS's stat() counts the seconds from 1980 on */

/* 0 if there is no such time */
static uint32_t unix_time(uint32_t date, uint32_t time) {
    uint32_t y = (date >> 9) + 1980u, m = date >> 5 & 15u, d = date & 31u;
    if (time >> 11 > 23u || (time >> 5 & 63u) > 59u || !m) return 0;
    if (m > 2u) m -= 3u; else { m += 9u; --y; }
    uint32_t days = y * 365u + y / 4u - y / 100u + y / 400u + (153u * m + 2u) / 5u + d - 719469u;
    return days * 86400u + (time >> 11) * 3600u + (time >> 5 & 63u) * 60u + (time & 31u) * 2u;
}

static Entry entry_of(const uint8_t *dstat) {
    #define H(at) (uint32_t)(dstat[at] | dstat[(at) + 1] << 8)
    Entry e = { H(DSTAT_SIZE) | H(DSTAT_SIZE + 2) << 16, unix_time(H(DSTAT_DATE), H(DSTAT_TIME)),
                (dstat[DSTAT_ATTR] & 0x10) != 0 };
    #undef H
    return e;
}

static int list(void *ctx, const char *dir, FsListCb cb, void *user) {
    (void)ctx;
    if (!dir[0]) dir = "/";
    dir = REAL(dir);
    void *d = fs.opendir(dir);
    if (!d) return -1;
    char path[FS_PATH_MAX];
    size_t dl = strlen(dir);
    if (dl == 1 && dir[0] == '/') dl = 0;           /* children of the root are "/name" */
    int result = 0;
    enum { UNKNOWN, YES, NO } quick = UNKNOWN;
    for (;;) {
        uint8_t dstat[DSTAT_END];
        memcpy(dstat, d, sizeof(dstat));                /* of the entry that comes now */
        __typeof__(fs.readdir(d)) e = fs.readdir(d);
        if (!e) break;
        const char *name = e->d_name;
        if (!strcmp(name, ".") || !strcmp(name, "..") || is_scratch(name)) continue;
        size_t nl = strlen(name);
        if (dl + nl + 2 > sizeof(path)) continue;
        memcpy(path, dir, dl);
        path[dl] = '/';
        memcpy(path + dl + 1, name, nl + 1);
        Entry it = entry_of(dstat);
        bool same_name = !strncmp((const char *)dstat + DSTAT_NAME, name, DSTAT_ATTR - DSTAT_NAME);
        if (quick != YES || !same_name) {
            /* The first one is asked for in both ways: TI-OS may be another one. */
            NucStat st;
            memset(&st, 0, sizeof(st));
            if (fs.stat(path, &st) < 0) continue;
            Entry real = { st.st_size, st.st_mtime ? st.st_mtime + YEARS_70_80 : 0, (st.st_mode & S_DIR) != 0 };
            /* (Its seconds are half of what they should be, its days can be off by one: minutes will do.) */
            bool same = same_name && it.is_dir == real.is_dir && it.mtime / 60u % 60u == real.mtime / 60u % 60u &&
                (real.is_dir || it.size == real.size);
            if (quick == UNKNOWN) quick = same ? YES : NO;
            if (!same) it = real;
        }
        if (logs.on && !it.size && !strcmp(path, LOGS_ZIP)) it.size = logs_size();
        if (cb(user, name, it.is_dir, it.size, it.mtime) < 0) { result = -1; break; }
    }
    fs.closedir(d);
    return result;
}

static void read_done(void *ctx) {
    (void)ctx;
    if (fs.fd >= 0) resident_close(fs.fd);
    fs.fd = -1;
    fs.path[0] = 0;
}

bool calcfs_left_open(void) { return fs.fd >= 0 && usb_millis() - fs.read_ms > 1000u; }

static int read_at(void *ctx, const char *path, uint32_t off, void *buf, uint32_t len) {
    fs.read_ms = usb_millis();
    if (fs.fd < 0 || strcmp(fs.path, path)) {
        read_done(ctx);
        const char *file = REAL(path);
        if (logs.on && logs.path[0] && !strcmp(file, LOGS_ZIP)) file = logs.path;
        fs.fd = resident_open(file, O_RDONLY, 0);
        if (fs.fd < 0) return -1;
        size_t n = strlen(path);
        if (n >= sizeof(fs.path)) n = sizeof(fs.path) - 1;
        memcpy(fs.path, path, n);
        fs.path[n] = 0;
    }
    if (resident_seek(fs.fd, (int)off, SEEK_SET) < 0) { read_done(ctx); return -1; }
    uint32_t got = 0;
    while (got < len) {
        int n = resident_read(fs.fd, (char *)buf + got, len - got);
        if (n < 0) { read_done(ctx); return -1; }
        if (n == 0) break;
        got += (uint32_t)n;
    }
    return (int)got;
}

static int create(void *ctx, const char *path) {
    (void)ctx;
    return resident_open(REAL(path), O_WRONLY | O_CREAT | O_TRUNC, 0666);
}

static int write_all(void *ctx, int h, const void *buf, uint32_t len) {
    (void)ctx;
    uint32_t done = 0;
    while (done < len) {
        int n = resident_write(h, (const char *)buf + done, len - done);
        if (n <= 0) return -1;
        done += (uint32_t)n;
    }
    return (int)done;
}

static int close_h(void *ctx, int h) { (void)ctx; return resident_close(h); }
static int mk(void *ctx, const char *p) { (void)ctx; return fs.mkdir(REAL(p), 0777) < 0 ? -1 : 0; }
static int rm(void *ctx, const char *p) { (void)ctx; return fs.rmdir(REAL(p)) < 0 ? -1 : 0; }
static int ul(void *ctx, const char *p) { (void)ctx; return resident_remove(REAL(p)); }
static int rn(void *ctx, const char *a, const char *b) { (void)ctx; return resident_rename(REAL(a), REAL(b)); }
static uint32_t now(void *ctx) { (void)ctx; return resident_seconds(); }
static int space(void *ctx, uint64_t *total, uint64_t *available) {
    (void)ctx;
    return resident_free_space(total, available) ? 0 : -1;
}

/* TI-OS has one heap for everything. Below 1 MB it warns ("Low Memory"), and it
   crashes or restarts when an app of its own finds nothing there: the Scratchpad
   needs some 200 KB. So large pieces are to be had only while more than that is
   left; what the computer writes goes to the scratch file then. */
#define LARGE (200u << 10)
#define LEAVE (3u << 19)
static void *alloc(size_t n) {
    void *p = fs.malloc(n);
    if (!p || n < LARGE) return p;
    void *more = fs.malloc(LEAVE);
    if (more) { fs.free(more); return p; }
    fs.free(p);
    return NULL;
}
static void release(void *p) { fs.free(p); }

bool calcfs_init(FsBackend *b, FsAllocator *a) {
    fs.opendir = resident_native(e_opendir);
    fs.readdir = resident_native(e_readdir);
    fs.closedir = resident_native(e_closedir);
    fs.stat = resident_native(e_stat);
    fs.mkdir = resident_native(e_mkdir);
    fs.rmdir = resident_native(e_rmdir);
    fs.malloc = resident_native(e_malloc);
    fs.free = resident_native(e_free);
    if (!fs.opendir || !fs.readdir || !fs.closedir || !fs.stat || !fs.mkdir ||
        !fs.rmdir || !fs.malloc || !fs.free) return false;
    fs.fd = -1;
    for (unsigned i = 0; i < 2; ++i) resident_remove(scratch_paths[i]);     /* left by a reset */
    FsBackend be = { NULL, list, read_at, read_done, create, write_all, close_h, mk, rm, ul, rn, now, space,
                     scratch_open, scratch_io, scratch_close };
    *b = be;
    a->alloc = alloc;
    a->free = release;
    return true;
}
