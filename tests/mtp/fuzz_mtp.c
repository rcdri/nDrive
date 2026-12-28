/* fuzz_mtp ROUNDS SEED: nDrive's MTP responder against a computer that says anything at any time: every operation with good and bad
 * handles, names and sizes, commands and data cut off, too long or missing, resets in the middle, a storage that is full or fails, and no
 * memory. The file system is in memory. In half of the rounds the computer keeps to USB's packets, as the transport hands them on: then it can
 * cancel whatever it likes in the middle, and every sound command must be answered all the same. Build it with the address and
 * undefined-behaviour sanitizers (run_host_tests.sh does). */
#include "mtp.h"
#include "memfs.h"

static void received(void *u, const char *p) { (void)u; if (!strlen(p) || strlen(p) >= FS_PATH_MAX) abort(); }

/* ----------------------------------------------------------- a computer */
static Mtp *m;
static uint32_t top, answers, good;             /* the highest handle heard of */
static uint32_t mps, last_tid, cancelled, asked; /* the size of a packet, 0: pieces of any size */
static uint32_t this_one;                       /* the round's own seed: "fuzz_mtp 1 THIS" does it alone */
static void w32(uint8_t *p, uint32_t v) { for (int k = 0; k < 4; ++k) p[k] = (uint8_t)(v >> (8 * k)); }
static bool feed(const uint8_t *d, uint32_t n)  /* one transfer. Has all of it arrived? */
{
    if (mps) {
        uint32_t stop = one_in(60) ? rnd() % (n / mps + 1) * mps : n;
        for (uint32_t at = 0, k; at < stop; at += k) {
            k = (1 + rnd() % (16384 / mps)) * mps; if (k > stop - at) k = stop - at;
            uint8_t *q = malloc(k); memcpy(q, d + at, k);
            uint32_t last = at + k == n ? n % mps : 0;
            if (last) mtp_rx_end(m, q, k, last); else mtp_rx(m, q, k);
            free(q);
        }
        cancelled += stop < n;
        return stop == n;
    }
    while (n) {                                 /* in packets of any size, each in a piece of memory of its own */
        uint32_t k = one_in(3) ? 1 + rnd() % 20 : 512; if (k > n) k = n;
        uint8_t *q = malloc(k); memcpy(q, d, k); mtp_rx(m, q, k); free(q);
        d += k; n -= k;
        if (one_in(400)) { mtp_reset(m); return false; }
        if (one_in(300)) return false;          /* the rest never comes */
    }
    return true;
}
static bool hear(void)                          /* false: it has stopped listening */
{
    uint8_t *b = malloc(16384); bool end; uint32_t code = 0, got = 0; uint8_t h[24] = {0};
    for (int k = 0; mtp_tx_pending(m) && k < 100000; ++k) {
        if (one_in(500)) { free(b); ++cancelled; return false; }        /* the computer does not want to know */
        uint32_t max = one_in(4) ? 32 + rnd() % 600 : 16384, n = mtp_tx(m, b, max, &end);
        if (n > max) { printf("more than there is room for\n"); abort(); }
        if (!got) memcpy(h, b, n < 24 ? n : 24);
        got += n;
        if (end) { if (h[4] == 3) { ++answers; last_tid = h[8] | h[9] << 8 | (uint32_t)h[10] << 16 | (uint32_t)h[11] << 24; code = h[6] | h[7] << 8; good += code == 0x2001; if (got >= 24 && code == 0x2001) { uint32_t x = h[20] | h[21] << 8 | (uint32_t)h[22] << 16; if (x > top && x < 100000) top = x; } } got = 0; }
    }
    free(b);
    return true;
}
static uint32_t handle(void)
{
    switch (rnd() % 12) { case 0: return 0; case 1: return 0xffffffffu; case 2: return top + 1 + rnd() % 3; case 3: return rnd(); default: return 1 + rnd() % (top + 1); }
}
static uint32_t str(uint8_t *d)                 /* a name as MTP has it */
{
    static const uint16_t odd[] = { '/', '\\', 1, 31, 0xd800, 0xdc00, 0xffff, 0x4e2d, 0xe9, '.', ' ', '%' };
    unsigned n = one_in(30) ? 255 : one_in(20) ? 100 + rnd() % 150 : 1 + rnd() % 4;
    d[0] = (uint8_t)(n + (n < 255));
    for (unsigned i = 0; i < n; ++i) { uint16_t c = one_in(25) ? odd[rnd() % 12] : (uint16_t)('a' + rnd() % 5); d[1 + 2 * i] = (uint8_t)c; d[2 + 2 * i] = (uint8_t)(c >> 8); }
    d[1 + 2 * n] = d[2 + 2 * n] = 0;
    if (one_in(40)) d[0] = (uint8_t)rnd();
    return 1 + 2 * n + 2;
}
static void command(uint16_t op, unsigned np, const uint32_t *p, const uint8_t *data, uint32_t n, bool with_data)
{
    uint8_t c[64]; static uint32_t tid; static bool number_off;
    uint32_t q[5];
    for (unsigned i = 0; i < 5; ++i) q[i] = i < np ? p[i] : rnd();
    bool sound = (with_data || op != 0x9811) && !number_off;     /* (that one needs data; the numbers go up by one, and after a copy that has been cancelled nDrive counts on it) */
    number_off = false;
    if (one_in(60)) np = rnd() % 6;
    w32(c, 12 + 4 * np); c[4] = 1; c[5] = 0; c[6] = (uint8_t)op; c[7] = (uint8_t)(op >> 8); w32(c + 8, ++tid);
    for (unsigned i = 0; i < np; ++i) w32(c + 12 + 4 * i, q[i]);
    if (one_in(80)) { w32(c, one_in(2) ? rnd() % 40 : rnd()); sound = false; }
    if (one_in(100)) { unsigned at = rnd() % 12; c[at] = (uint8_t)rnd(); sound = false; number_off = at >= 8; }
    if (!feed(c, 12 + 4 * np)) sound = false;
    if (with_data && one_in(50)) sound = false;
    else if (with_data) {
        uint8_t *b = malloc(12 + n + 40); uint32_t len = 12 + n;
        w32(b, len); b[4] = 2; b[5] = 0; memcpy(b + 6, c + 6, 6); if (n) memcpy(b + 12, data, n);
        if (one_in(60)) { w32(b, one_in(2) ? rnd() % (2 * len) : rnd()); sound = false; }
        if (one_in(60)) { len = rnd() % (len + 1); sound = false; }
        if (!feed(b, len)) sound = false;
        free(b);
    }
    if (one_in(60) || !hear() || !sound || !mps) return;
    ++asked;
    if (last_tid != tid) { printf("seed %u: no answer to command %04x, the last one was to number %u of %u\n", this_one, op, last_tid, tid); abort(); }
}
static void step(void)
{
    static uint8_t d[70000]; uint32_t p[5] = { 0x00010001, 0, handle(), 0, 0 }, n;
    static const uint16_t easy[] = { 0x1001, 0x1002, 0x1003, 0x1004, 0x1005, 0x9810, 0x9802, 0x9801, 0x9811, 0x100a, 0x9999, 0x1014 };
    if (one_in(30)) p[0] = rnd();
    switch (rnd() % 16) {
    case 0: command(easy[rnd() % 12], 3, (uint32_t[]){ one_in(2) ? p[0] : handle(), 0xdc00 + rnd() % 0x48, 0 }, NULL, 0, false); break;
    case 1: case 2: p[1] = one_in(5) ? 0x3001 : 0; command(one_in(4) ? 0x1006 : 0x1007, 3, p, NULL, 0, false); break;
    case 3: command(0x1008, 1, p + 2, NULL, 0, false); break;
    case 4: command(0x1009, 1, p + 2, NULL, 0, false); break;
    case 5: command(0x101b, 3, (uint32_t[]){ handle(), rnd() % 5000, one_in(3) ? 0xffffffffu : rnd() % 5000 }, NULL, 0, false); break;
    case 6: case 7: if (one_in(3)) command(0x100b, 2, (uint32_t[]){ handle(), 0 }, NULL, 0, false); break;
    case 8: command(0x1019, 3, (uint32_t[]){ handle(), 0x00010001, handle() }, NULL, 0, false); break;
    case 9: command(0x9803, 2, (uint32_t[]){ handle(), 0xdc00 + rnd() % 0x48 }, NULL, 0, false); break;
    case 10: n = str(d); command(0x9804, 2, (uint32_t[]){ handle(), one_in(8) ? 0xdc44 : 0xdc07 }, d, n, true); break;
    case 11: memset(d, 0, 4); command(0x9811, 1, (uint32_t[]){ handle() }, d, one_in(4) ? rnd() % 3000 : 4, true); break;
    default: {                                  /* a folder, or a file and what is in it */
        bool dir = one_in(3); uint32_t size = dir ? 0 : one_in(10) ? rnd() % 60000 : rnd() % 1200, len = one_in(40) ? rnd() % 70000 : size;
        memset(d, 0, 52); w32(d, 0x00010001); d[4] = dir ? 1 : 0; d[5] = 0x30; w32(d + 8, one_in(40) ? rnd() : size);
        n = 52 + str(d + 52); d[n++] = 0; d[n++] = 0; d[n++] = 0;
        if (one_in(50)) n = rnd() % n;
        command(0x100c, 2, (uint32_t[]){ 0x00010001, handle() }, d, n, true);
        if (!dir && !one_in(30)) { for (uint32_t i = 0; i < len; ++i) d[i] = (uint8_t)(i * 7); command(0x100d, 0, p, d, len, true); }
    } }
}
int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    long rounds = argc > 1 ? atol(argv[1]) : 1000; uint32_t seed = argc > 2 ? (uint32_t)atol(argv[2]) : 1;
    for (long r = 0; r < rounds; ++r) {
        this_one = seed + (uint32_t)r; rs = this_one * 2654435761u | 1; for (int k = 0; k < 6; ++k) rnd();
        room = one_in(3) ? rnd() % 20000 : 1u << 20; fails = one_in(2) ? 0 : 5 + rnd() % 300; no_memory = 0; top = 5;
        m = mtp_create(&fs, &mem, received, NULL); if (!m) abort();
        add("/documents", true); add("/phoenix", true); mtp_remount(m, one_in(2), one_in(2) ? "Calculator" : "A name that is much longer than there is room for it");
        unsigned files = one_in(2) ? 0 : rnd() % 600;          /* enough that the list of objects has to grow */
        for (unsigned k = 0; k < files; ++k) { char p[80]; snprintf(p, sizeof p, "/documents/f%u", k); add(p, one_in(9)); }
        no_memory = one_in(3) ? 3 + rnd() % 200 : 0; mps = one_in(2) ? 0 : one_in(2) ? 64 : 512;
        for (unsigned k = 20 + rnd() % 400; k--;) step();
        mtp_reset(m); if (open_files) { printf("seed %u: %d files stay open\n", this_one, open_files); abort(); }
        mtp_destroy(m); for (int i = 0; i < NODES; ++i) if (node[i].used) drop(i);
        if (pieces) { printf("seed %u: %ld pieces of memory are not given back\n", this_one, pieces); abort(); }
    }
    printf("PASS %ld rounds of MTP nonsense: %u answers, %u of them good; %u things cancelled, and all of %u sound commands answered\n", rounds, answers, good, cancelled, asked);
    return 0;
}
