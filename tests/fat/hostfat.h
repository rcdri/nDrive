/* hostfat.h: see hostfat.c. Everything returns 0 when it has worked. */
#include <stdbool.h>
#include <stdint.h>
typedef void (*host_seen)(void *user, const char *path, bool dir, uint32_t size, uint32_t hash);
int host_mount(uint8_t *image, uint8_t *marks, uint32_t sectors);
int host_write(const char *path, const uint8_t *d, uint32_t n);
int host_patch(const char *path, uint32_t at, const uint8_t *d, uint32_t n);
int host_mkdir(const char *path);
int host_unlink(const char *path);
int host_rename(const char *a, const char *b);
int host_walk(host_seen cb, void *user);
