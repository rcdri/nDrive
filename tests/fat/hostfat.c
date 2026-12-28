/* hostfat.c: the computer's side of the drive for fuzz_vfat.c: a second copy of FatFs, one that writes, on an image in memory. (Its names
 * stay in here: run_host_tests.sh makes all but the host_ functions local.) */
#include "ff.c"
#undef MIN
#include "ffunicode.c"
#include "diskio.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "hostfat.h"
static uint8_t *img, *changed;                  /* the disk, and which of its sectors have been written */
static uint32_t secs;
static FATFS vol;
DSTATUS disk_status(BYTE d) { return d ? STA_NOINIT : 0; }
DSTATUS disk_initialize(BYTE d) { return d ? STA_NOINIT : 0; }
DRESULT disk_read(BYTE d, BYTE *b, LBA_t s, UINT n) { if (d || s + n > secs) return RES_PARERR; memcpy(b, img + (size_t)s * 512, n * 512u); return RES_OK; }
DRESULT disk_write(BYTE d, const BYTE *b, LBA_t s, UINT n)
{
    if (d || s + n > secs) return RES_PARERR;
    for (UINT k = 0; k < n; ++k)
        if (memcmp(img + (size_t)(s + k) * 512, b + k * 512u, 512)) { memcpy(img + (size_t)(s + k) * 512, b + k * 512u, 512); changed[s + k] = 1; }
    return RES_OK;
}
DRESULT disk_ioctl(BYTE d, BYTE c, void *b) { (void)b; return d ? RES_PARERR : c == CTRL_SYNC ? RES_OK : RES_PARERR; }
int host_mount(uint8_t *image, uint8_t *marks, uint32_t sectors) { f_unmount(""); img = image; changed = marks; secs = sectors; return f_mount(&vol, "", 1); }
int host_write(const char *path, const uint8_t *d, uint32_t n)
{
    FIL f; UINT did; int r = f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS);
    if (r) return r;
    r = f_write(&f, d, n, &did);
    int c = f_close(&f);
    if (!r && !c && did == n) return 0;
    f_unlink(path);                             /* the drive is full */
    return 1000;
}
int host_patch(const char *path, uint32_t at, const uint8_t *d, uint32_t n)
{
    FIL f; UINT did; int r = f_open(&f, path, FA_WRITE | FA_OPEN_EXISTING);
    if (r) return r;
    if (at > f_size(&f)) at = (uint32_t)f_size(&f);
    if (!(r = f_lseek(&f, at))) r = f_write(&f, d, n, &did);
    if (r == 0 && did != n) r = 1000;
    int c = f_close(&f);
    return r ? r : c;
}
int host_mkdir(const char *p) { return f_mkdir(p); }
int host_unlink(const char *p) { return f_unlink(p); }
int host_rename(const char *a, const char *b) { return f_rename(a, b); }
static int walk(char *path, size_t len, int depth, host_seen cb, void *u)
{
    DIR d; FILINFO fi; int r = f_opendir(&d, len ? path : "/");
    if (r) return r;
    while (!(r = f_readdir(&d, &fi)) && fi.fname[0]) {
        size_t n = strlen(fi.fname);
        if (depth > 60 || len + n + 2 > 1000) { f_closedir(&d); return 2000; }
        path[len] = '/'; memcpy(path + len + 1, fi.fname, n + 1);
        bool dir = fi.fattrib & AM_DIR; uint32_t h = 2166136261u, size = 0;
        if (!dir) {
            FIL f; UINT got; static uint8_t b[4096];
            if ((r = f_open(&f, path, FA_READ))) { f_closedir(&d); return r; }
            while (!(r = f_read(&f, b, sizeof b, &got)) && got) for (UINT i = 0; i < got; ++i, ++size) h = (h ^ b[i]) * 16777619u;
            f_close(&f);
            if (r || size != fi.fsize) { f_closedir(&d); return r ? r : 2001; }
        }
        cb(u, path, dir, size, h);
        if (dir && (r = walk(path, len + 1 + n, depth + 1, cb, u))) { f_closedir(&d); return r; }
    }
    f_closedir(&d);
    path[len] = 0;
    return r;
}
int host_walk(host_seen cb, void *u) { static char p[1100]; p[0] = 0; return walk(p, 0, 0, cb, u); }
