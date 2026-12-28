/* fuzz_vfat ROUNDS SEED [KIND]: nDrive's drive mode against a computer that writes, renames, moves and deletes whatever it likes. KIND:
 *   0  everything has arrived when nDrive looks: the calculator has to hold exactly what the computer sees, and the computer goes on
 *      seeing what it has written
 *   1  nDrive looks in between, with a part of the sectors still to come; when the rest is there the two have to agree again
 *   2  sectors arrive damaged, or are another disk's: anything may be in them, but nothing may crash, hang or take all the memory
 *   3  the storage or the memory of the calculator fails, or is full
 *   4  the storage is nearly full, and the drive says so: whatever fits when all is done has to be saved, also if the computer first deletes
 *      something and then writes; and what does not fit must not cost any other file
 *   5  somebody uses the calculator at the same time: files and folders are made, changed, renamed and deleted there after the computer has
 *      seen the drive. What he has made or changed must still be there afterwards, unless the computer has done something to the very same file
 * Without KIND: all of them in turn. */
#include <time.h>
#include <unistd.h>
#include <signal.h>
#include "vfat.h"
#include "hostfat.h"
#include "memfs.h"
#define ROOT "/documents"
static uint8_t *img, *mark; static uint32_t secs, cap; static Vfat *v;
static long lost_after_partial, partial, too_late, no_room; static bool fits;
typedef struct { char path[1100]; bool dir; uint32_t size, hash; } Seen;
static Seen *seen; static int nseen, capseen;
static void see(void *u, const char *p, bool dir, uint32_t size, uint32_t hash)
{
    (void)u;
    if (nseen == capseen) seen = realloc(seen, sizeof *seen * (size_t)(capseen = capseen ? 2 * capseen : 256));
    snprintf(seen[nseen].path, sizeof seen->path, "%s", p); seen[nseen].dir = dir; seen[nseen].size = size; seen[nseen++].hash = hash;
}
static uint32_t hash_of(const Node *n) { uint32_t h = 2166136261u; for (uint32_t i = 0; i < n->n; ++i) h = (h ^ n->data[i]) * 16777619u; return h; }
/* the computer's trash, its index, a file for its own use: nDrive does not put them on the calculator */
static bool is_own(const char *p) { return !strncmp(p, "/.Trashes", 9) || !strncmp(p, "/System Volume Information", 26) || !strcmp(p, "/desktop.ini"); }
/* do the calculator and the computer have the same files? NULL or what is wrong */
static const char *agree(void)
{
    static char why[1500]; int here = 0;
    nseen = 0; int r = host_walk(see, NULL); if (r) { snprintf(why, sizeof why, "the computer cannot read its own drive: %d", r); return why; }
    for (int i = 0; i < NODES; ++i) here += node[i].used && inside(node[i].path, ROOT);
    for (int k = 0; k < nseen; ++k) {
        if (is_own(seen[k].path)) { memmove(seen + k, seen + k + 1, sizeof *seen * (size_t)(nseen - k - 1)); --nseen; --k; continue; }
        char p[1200]; snprintf(p, sizeof p, ROOT "%s", seen[k].path); int i = find(p);
        if (i < 0) { snprintf(why, sizeof why, "%s is not on the calculator", seen[k].path); return why; }
        if (node[i].dir != seen[k].dir || node[i].n != seen[k].size || (!node[i].dir && hash_of(node + i) != seen[k].hash)) { snprintf(why, sizeof why, "%s is another one on the calculator: %u bytes, not %u", seen[k].path, node[i].n, seen[k].size); return why; }
    }
    if (here != nseen) {
        for (int i = 0; i < NODES; ++i) if (node[i].used && inside(node[i].path, ROOT)) { int k = 0; while (k < nseen && strcmp(seen[k].path, node[i].path + strlen(ROOT))) ++k; if (k == nseen) { snprintf(why, sizeof why, "%s is still on the calculator", node[i].path); return why; } }
    }
    return NULL;
}
static void name(char *out)
{
    static const char *const odd[] = { "é", "ソ", "曲", "ß", "Ж", " ", ".", "~1", "'", "[", "+", "𝄞" };
    int n = 1 + (int)(rnd() % (one_in(12) ? 60 : 8)), l = 0;
    for (int i = 0; i < n; ++i) l += sprintf(out + l, "%s", one_in(6) ? odd[rnd() % 12] : (char[]){ (char)("abcABCxyz019"[rnd() % 12]), 0 });
    if (one_in(2)) l += sprintf(out + l, "%s", one_in(3) ? ".mp3.tns" : ".tns");
    while (l && (out[l - 1] == ' ' || out[l - 1] == '.')) out[--l] = 0;
    while (*out == ' ' || *out == '.') memmove(out, out + 1, strlen(out));
    if (!*out) strcpy(out, "x");
}
static const char *any(bool dir)                /* one of the computer's files or folders ("" when there is none) */
{
    nseen = 0; host_walk(see, NULL);
    for (int t = 0; t < 40 && nseen; ++t) { Seen *s = seen + rnd() % (unsigned)nseen; if (s->dir == dir && !(s->dir && is_own(s->path))) return s->path; }
    return "";
}
static void new_path(char *out) { char n[300]; name(n); snprintf(out, 1100, "%s/%s", one_in(3) ? "" : any(true), n); }
static uint8_t data[200000];
static bool in_trash(uint32_t size, uint32_t hash) { for (int k = 0; k < nseen; ++k) if (is_own(seen[k].path) && seen[k].size == size && seen[k].hash == hash) return true; return false; }
static void fill(uint32_t n) { uint32_t s = rnd() | 1; for (uint32_t i = 0; i < n; ++i) { s = s * 1664525u + 1013904223u; data[i] = (uint8_t)(s >> 24); } }
static uint32_t some_size(void) { return one_in(8) ? 0 : one_in(10) ? rnd() % sizeof data : rnd() % 9000; }
static bool tell;
static void host_does_something(void)
{
    char a[1100], b[1100] = ""; uint32_t n = some_size();
    unsigned what = rnd() % 10;
    switch (what) {
    case 0: case 1: new_path(a); fill(n); host_write(a, data, n); break;
    case 2: snprintf(a, sizeof a, "%s", any(false)); if (*a) { fill(n); host_write(a, data, n); } break;           /* over an old one */
    case 3: snprintf(a, sizeof a, "%s", any(false)); if (*a) { fill(n); host_patch(a, rnd() % 40000, data, n); } break;
    case 4: snprintf(a, sizeof a, "%s", any(false)); if (*a) host_unlink(a); break;
    case 5: snprintf(a, sizeof a, "%s", any(one_in(4))); new_path(b); if (*a && !inside(b, a)) host_rename(a, b); break;        /* (FatFs would move a folder into itself) */
    case 6: new_path(a); host_mkdir(a); break;
    case 7: snprintf(a, sizeof a, "%s", any(true)); if (*a) host_unlink(a); break;                                  /* only an empty one goes */
    case 8:                                     /* its trash, and an index of its own */
        host_mkdir("/.Trashes"); host_mkdir("/System Volume Information"); snprintf(a, sizeof a, "%s", any(one_in(6))); snprintf(b, sizeof b, "/.Trashes/%u", rnd() % 1000);
        if (one_in(2)) { if (*a && !is_own(a)) host_rename(a, b); } else { snprintf(a, sizeof a, "/System Volume Information/%u", rnd() % 4); fill(n); host_write(a, data, n); if (one_in(3)) { strcpy(a, "/desktop.ini"); host_write(a, data, n); } }
        break;
    default:                                    /* as programs save: a new file, the old one away, the new one in its place */
        snprintf(a, sizeof a, "%s", any(false)); new_path(b); if (*a && strcmp(a, b)) { fill(n); if (!host_write(b, data, n)) { host_unlink(a); host_rename(b, a); } }
    }
    if (tell) printf("   %s %s %s %u\n", (const char *[]){ "new", "new", "over", "patch", "delete", "rename", "mkdir", "rmdir", "trash", "save" }[what], a, b, n);
}
/* the changed sectors go to the calculator, each with a chance of ONE in SOME of staying behind; false: it did not take them */
static bool send(unsigned some, bool damage)
{
    uint32_t *l = malloc(sizeof *l * secs), n = 0; bool ok = true;
    for (uint32_t i = 0; i < secs; ++i) if (mark[i] && !one_in(some)) l[n++] = i;
    int how = (int)(rnd() % 3);
    for (uint32_t i = 0; i < n; ++i) { uint32_t k = how == 0 ? i : how == 1 ? n - 1 - i : i + rnd() % (n - i), x; if (how) { x = l[k]; if (how == 2) { l[k] = l[i]; l[i] = x; } } else x = l[k];
        uint8_t s[512]; memcpy(s, img + (size_t)x * 512, 512);
        if (damage && one_in(4)) for (unsigned c = 1 + rnd() % 30; c--;) s[rnd() % 512] = rnd() % 3 ? (uint8_t)rnd() : 0;
        if (vfat_write(v, x, 1, s) != VFAT_OK) { ok = false; break; }
        mark[x] = 0; }
    free(l); return ok;
}
static bool no(void *u, unsigned d, unsigned t) { (void)u; (void)d; (void)t; return false; }
/* ------------------------------------------ somebody at the calculator */
static struct { char was[FS_PATH_MAX], path[FS_PATH_MAX]; uint32_t size, hash; } mine[64]; static int nmine; static long his;    /* what he has made or changed; WAS: where the computer has seen it */
static char seen_first[NODES][FS_PATH_MAX]; static uint32_t first_size[NODES], first_hash[NODES]; static int nfirst; static bool his_too[NODES];
static void touched(const char *p) { for (int f = 0; f < nfirst; ++f) { char q[FS_PATH_MAX + 40]; snprintf(q, sizeof q, ROOT "%s", seen_first[f]); his_too[f] |= !strcmp(q, p) || inside(q, p); } }
static int a_node(bool dir) { for (int t = 0; t < 60; ++t) { int i = (int)(rnd() % 80); if (node[i].used && node[i].dir == dir && inside(node[i].path, ROOT)) return i; } return -1; }
static void rename_mine(const char *a, const char *b)
{
    for (int k = 0; k < nmine; ++k) {
        if (!strcmp(mine[k].path, a)) strcpy(mine[k].path, b);
        else if (inside(mine[k].path, a)) { char q[2 * FS_PATH_MAX]; snprintf(q, sizeof q, "%s%s", b, mine[k].path + strlen(a)); strcpy(mine[k].path, q); }
    }
}
static void somebody_does_something(void)
{
    char n[300], p[2 * FS_PATH_MAX]; int d = one_in(3) ? -1 : a_node(true), i; const char *folder = d < 0 ? ROOT : node[d].path; name(n); snprintf(p, sizeof p, "%s/%s", folder, n);
    if (strlen(p) > 250) return;
    ++his;
    switch (rnd() % 7) {
    case 0: case 1: case 2: {                   /* a new file, or an old one saved again */
        uint32_t s = 1 + rnd() % 6000; bool old = one_in(2) && (i = a_node(false)) >= 0; char was[FS_PATH_MAX] = "";
        if (!old) { if (find(p) >= 0 || (i = add(p, false)) < 0) return; }
        else { strcpy(was, node[i].path); touched(was); for (int k = 0; k < nmine; ++k) if (!strcmp(mine[k].path, was)) { strcpy(was, mine[k].was); mine[k] = mine[--nmine]; break; } }
        fill(s); free(node[i].data); node[i].data = memcpy(malloc(s + 1), data, s); node[i].n = s;
        if (nmine < 64) { strcpy(mine[nmine].was, was); strcpy(mine[nmine].path, node[i].path); mine[nmine].size = s; mine[nmine++].hash = hash_of(node + i); }
        break; }
    case 3: if ((i = a_node(false)) >= 0) { for (int k = 0; k < nmine; ++k) if (!strcmp(mine[k].path, node[i].path)) mine[k--] = mine[--nmine]; touched(node[i].path); drop(i); } break;
    case 4: case 5: if ((i = a_node(one_in(2))) >= 0) { char from[FS_PATH_MAX]; strcpy(from, node[i].path); if (!inside(p, from) && !f_rename(NULL, from, p)) { rename_mine(from, p); touched(from); } } break;
    default: if (one_in(3) && (i = a_node(true)) >= 0) { char gone[FS_PATH_MAX]; strcpy(gone, node[i].path); touched(gone); for (int k = 0; k < nmine; ++k) if (inside(mine[k].path, gone)) mine[k--] = mine[--nmine]; for (int k = 0; k < NODES; ++k) if (node[k].used && inside(node[k].path, gone)) drop(k); drop(i); }
    }
}
/* is all that he has done still there? NULL or what is not */
static const char *his_work(void)
{
    static char why[1500]; nseen = 0; host_walk(see, NULL);
    for (int k = 0; k < nmine; ++k) {
        bool there = false, both = false;
        for (int i = 0; i < NODES && !there; ++i) there = node[i].used && !node[i].dir && node[i].n == mine[k].size && hash_of(node + i) == mine[k].hash;
        if (there) continue;
        if (*mine[k].was) {                     /* has the computer left that one alone? */
            int f = 0, s = 0; while (f < nfirst && strcmp(seen_first[f], mine[k].was + strlen(ROOT))) ++f;
            while (s < nseen && strcmp(seen[s].path, mine[k].was + strlen(ROOT))) ++s;
            both = f == nfirst || s == nseen || seen[s].size != first_size[f] || seen[s].hash != first_hash[f];
        } else for (int s = 0; s < nseen; ++s) both |= !strcmp(seen[s].path, mine[k].path + strlen(ROOT));
        if (!both) { snprintf(why, sizeof why, "%s (%u bytes, first %s) is lost", mine[k].path, mine[k].size, *mine[k].was ? mine[k].was : "nowhere"); return why; }
    }
    for (int f = 0; f < nfirst; ++f) {          /* and what neither of them has touched is as it was */
        int s = 0; while (s < nseen && strcmp(seen[s].path, seen_first[f])) ++s;
        if (his_too[f] || s == nseen || seen[s].size != first_size[f] || seen[s].hash != first_hash[f]) continue;
        char q[FS_PATH_MAX + 40]; snprintf(q, sizeof q, ROOT "%s", seen_first[f]); int i = find(q);
        if (i < 0 || node[i].n != first_size[f] || hash_of(node + i) != first_hash[f]) { snprintf(why, sizeof why, "nobody has touched %s, and it is %s", q, i < 0 ? "gone" : "another one"); return why; }
    }
    return NULL;
}

static long at_round; static uint32_t at_seed; static int at_kind;
static void too_long(int s) { (void)s; static const char m[] = "it does not end\n"; if (write(1, m, sizeof m - 1)) {} abort(); }
#define SAY(...) do { printf("round %ld (seed %u, kind %d): ", at_round, at_seed, at_kind); printf(__VA_ARGS__); printf("\n"); abort(); } while (0)
int main(int argc, char **argv)
{
    long rounds = argc > 1 ? atol(argv[1]) : 400; uint32_t seed = argc > 2 ? (uint32_t)atol(argv[2]) : 1; int only = argc > 3 ? atoi(argv[3]) : -1; long syncs = 0; size_t most = 0; double slowest = 0;
    signal(SIGALRM, too_long); tell = getenv("TELL") && atoi(getenv("TELL")) > 1; fs_tell = tell && atoi(getenv("TELL")) > 2; setvbuf(stdout, NULL, _IOLBF, 0);
    for (long r = 0; r < rounds; ++r) {
        int kind = only >= 0 ? only : (int)(r % 6); at_round = r; at_seed = seed + (uint32_t)r; at_kind = kind; alarm(60);
        rs = (seed + (uint32_t)r) * 2654435761u | 1; for (int k = 0; k < 6; ++k) rnd();
        room = 30u << 20; fails = no_memory = 0; limit = 0; most_used = 0;
        add(ROOT, true); add("/ndless", true);
        for (unsigned k = one_in(5) ? 0 : rnd() % 60; k--;) {   /* what is on it */
            char n[300], p[FS_PATH_MAX + 400]; name(n); int d = -1; if (!one_in(3)) for (int t = 0; t < 30; ++t) { int i = (int)(rnd() % NODES); if (node[i].used && node[i].dir && inside(node[i].path, ROOT)) { d = i; break; } }
            snprintf(p, sizeof p, "%s/%s", d < 0 ? ROOT : node[d].path, n); bool twin = strlen(p) > 300;
            for (int i = 0; i < NODES && !twin; ++i) twin = node[i].used && !strcasecmp(node[i].path, p);       /* (names that differ only in their letters' size get another one on the drive) */
            if (twin) continue;
            int i = add(p, one_in(4)); if (i >= 0 && !node[i].dir) { uint32_t s = some_size(); fill(s); node[i].data = memcpy(malloc(s + 1), data, s); node[i].n = s; }
        }
        static const uint32_t rams[] = { 0, 65536, 1u << 20, 8u << 20 }; uint32_t ram = rams[rnd() % 4];
        if (kind == 3) { no_memory = one_in(2) ? 2 + rnd() % 60 : 0; }
        if (one_in(3)) limit = 24u << 20;
        uint32_t shown = one_in(3) && ram > 100000 ? VFAT_FREE_UNKNOWN : one_in(2) ? 4u << 20 : 20u << 20;
        if (kind == 4) { ram = 8u << 20; room = one_in(3) ? 0 : rnd() % 300000; shown = room; }
        VfatResult o = vfat_open(&v, &fs, &mem, ROOT, ram, shown);
        if (o != VFAT_OK) { if (kind != 3) SAY("it does not open: %d", o); goto next; }
        secs = vfat_sectors(v); if (secs > cap) { cap = secs; img = realloc(img, (size_t)cap * 512); mark = realloc(mark, cap); }
        memset(mark, 0, secs);
        if (vfat_read(v, 0, secs, img) != VFAT_OK) SAY("it cannot be read");
        if (host_mount(img, mark, secs)) SAY("the computer cannot use the drive");
        const char *w = agree(); if (w) SAY("before anything: %s", w);
        nmine = nfirst = 0;
        for (int k = 0; k < nseen; ++k) if (!seen[k].dir && strlen(seen[k].path) < FS_PATH_MAX && nfirst < NODES) { strcpy(seen_first[nfirst], seen[k].path); first_size[nfirst] = seen[k].size; his_too[nfirst] = false; first_hash[nfirst++] = seen[k].hash; }
        if (kind == 3) { fails = one_in(2) ? 5 + rnd() % 200 : 0; if (one_in(3)) room = rnd() % 60000; }
        bool whole = true, was_partial = false;
        for (unsigned b = kind == 5 ? 1 : 1 + rnd() % 5; b--;) {
            for (unsigned k = 1 + rnd() % 8; k--;) { if (kind == 5) for (unsigned j = rnd() % 4; j--;) somebody_does_something(); host_does_something(); }
            if (kind == 2 && one_in(3)) {       /* a few sectors of the FAT, the root folder, or anywhere */
                uint32_t first = 2048 + (one_in(2) ? 0 : rnd() % 200);
                for (unsigned k = 1 + rnd() % 6; k--;) { uint32_t x = (first + rnd() % 300) % secs; for (int c = 0; c < 512; ++c) if (one_in(3)) img[(size_t)x * 512 + c] = rnd() & 1 ? (uint8_t)rnd() : (uint8_t)(rnd() % 12); mark[x] = 1; }
                host_mount(img, mark, secs);
            }
            bool last = !b; unsigned some = kind == 1 && !last ? 2 + rnd() % 6 : 0;
            if (!send(some, kind == 2)) { whole = false; if (kind < 2 && ram > 100000) { /* the drive is larger than what may be written to it in one go: not today's question */ } }
            was_partial |= some != 0;
            uint32_t old_n = 0; static struct { char path[FS_PATH_MAX]; uint32_t size, hash; bool wanted; } old[NODES];
            if (kind == 4) {                    /* what the computer still has as it was must be on the calculator afterwards, too */
                nseen = 0; host_walk(see, NULL);
                for (int i = 0; i < NODES; ++i) if (node[i].used && !node[i].dir && inside(node[i].path, ROOT)) {
                    strcpy(old[old_n].path, node[i].path); old[old_n].size = node[i].n; old[old_n].hash = hash_of(node + i); old[old_n].wanted = false;
                    for (int k = 0; k < nseen; ++k) if (!seen[k].dir && seen[k].size == old[old_n].size && seen[k].hash == old[old_n].hash && !strcmp(seen[k].path, node[i].path + strlen(ROOT))) old[old_n].wanted = true;
                    ++old_n;
                }
                /* is there room when what the computer has deleted is gone? (Not for a new version of a file: both have to be there for a moment.) */
                uint64_t freed = room, needed = 0; fits = true;
                for (uint32_t i = 0; i < old_n; ++i) { bool there = false; for (int k = 0; k < nseen; ++k) there |= !strcmp(seen[k].path, old[i].path + strlen(ROOT)); if (!there && !in_trash(old[i].size, old[i].hash)) freed += old[i].size; }
                for (int k = 0; k < nseen; ++k) { bool there = seen[k].dir; for (uint32_t i = 0; i < old_n; ++i) there |= old[i].wanted && !strcmp(seen[k].path, old[i].path + strlen(ROOT)); if (!there) needed += seen[k].size; }
                fits = needed <= freed;
            }
            VfatSyncHooks hooks = { one_in(10) ? no : NULL, NULL, NULL }; VfatReport rep; struct timespec t0, t1; clock_gettime(CLOCK_MONOTONIC, &t0);
            if (tell) { int left = 0; for (uint32_t i = 0; i < secs; ++i) if (mark[i]) { if (!left++) printf("   not there yet:"); printf(" %u", i); } if (left) printf("\n"); }
            VfatResult s = vfat_sync(v, &hooks, &rep); clock_gettime(CLOCK_MONOTONIC, &t1); ++syncs;
            if (tell) printf("  sync %d: %u written, %u moved, %u deleted, %u + %u folders, %u errors %s\n", s, rep.files_written, rep.files_moved, rep.files_deleted, rep.dirs_created, rep.dirs_removed, rep.errors, rep.first_error);
            double ms = (double)(t1.tv_sec - t0.tv_sec) * 1e3 + (double)(t1.tv_nsec - t0.tv_nsec) / 1e6; if (ms > slowest) slowest = ms;
            if (rep.errors && !strncmp(rep.first_error, "Already deleted", 15)) { whole = false; ++too_late; }      /* back from the trash, and it was too large to be kept: nDrive says so, and shows the computer a new drive */
            if (kind == 0 && whole && s == VFAT_OK) { w = rep.errors ? rep.first_error : agree(); if (w) SAY("%s", w); }
            if (kind == 0 && whole && s != VFAT_OK && s != VFAT_CANCELLED) SAY("sync says %d", s);
            if (kind == 4 && whole && s == VFAT_OK) {
                if (!rep.errors) { w = agree(); if (w) SAY("%s", w); }
                else { ++no_room; whole = false; if (fits && !strncmp(rep.first_error, "Cannot write", 12)) SAY("%s, but there is room", rep.first_error); for (uint32_t i = 0; i < old_n; ++i) { int k = find(old[i].path); if (old[i].wanted && (k < 0 || node[k].n != old[i].size || hash_of(node + k) != old[i].hash)) SAY("%s, and %s is lost", rep.first_error, old[i].path); } }
            }
            if (kind == 1 && last && whole && s == VFAT_OK) { ++partial; w = rep.errors ? rep.first_error : agree(); if (w && was_partial) { ++lost_after_partial; if (getenv("TELL")) printf("round %ld, seed %u: %s\n", r, at_seed, w); } }
            if (kind == 5) { w = his_work(); if (w) SAY("%s (sync %d, %u errors %s)", w, s, rep.errors, rep.first_error); }
            if (s == VFAT_CANCELLED) whole = false;
            uint8_t some_secs[8 * 512]; uint32_t x = rnd() % (secs - 8); if (vfat_read(v, x, 8, some_secs) != VFAT_OK && kind < 3) SAY("sector %u cannot be read", x);
        }
    next:
        vfat_close(v); v = NULL; if (open_files) SAY("%d files stay open", open_files);
        if (pieces) SAY("%ld pieces of memory are not given back", pieces);
        if (most_used > most) most = most_used;
        for (int i = 0; i < NODES; ++i) if (node[i].used) drop(i);
    }
    printf("PASS %ld rounds, %ld syncs; %.1f MB of memory at most, %.0f ms for the slowest; of %ld drives that nDrive has looked at too early %ld are not the same in the end; %ld files came back from the trash too late; %ld times there was no room; %ld things done on the calculator meanwhile\n", rounds, syncs, (double)most / 1e6, slowest, partial, lost_after_partial, too_late, no_room, his);
    return lost_after_partial != 0;
}
