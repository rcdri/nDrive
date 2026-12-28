/* fuzz_msc ROUNDS SEED: nDrive's disk commands against a computer that sends any command with any length in any direction, half of a
 * data phase, or nonsense; in between the volume is saved and exchanged. */
#include "msc.h"
#include "memfs.h"
static void w32(uint8_t *p, uint32_t v) { for (int k = 0; k < 4; ++k) p[k] = (uint8_t)(v >> (8 * k)); }
int main(int argc, char **argv)
{
    long rounds = argc > 1 ? atol(argv[1]) : 200, commands = 0, good = 0; uint32_t seed = argc > 2 ? (uint32_t)atol(argv[2]) : 1;
    for (long r = 0; r < rounds; ++r) {
        rs = (seed + (uint32_t)r) * 2654435761u | 1; for (int k = 0; k < 6; ++k) rnd();
        room = 30u << 20; fails = one_in(3) ? 20 + rnd() % 200 : 0;
        add("/documents", true); for (unsigned k = rnd() % 20; k--;) { char p[60]; snprintf(p, sizeof p, "/documents/f%u.tns", k); int i = add(p, one_in(5)); if (i >= 0 && !node[i].dir) { node[i].n = rnd() % 9000; node[i].data = calloc(1, node[i].n + 1); } }
        Vfat *v; uint32_t f = fails; fails = 0;
        if (vfat_open(&v, &fs, &mem, "/documents", 65536u << (rnd() % 6), one_in(2) ? VFAT_FREE_UNKNOWN : rnd() % (20u << 20)) != VFAT_OK) abort();
        fails = f; Msc m; msc_init(&m, v); m.mps = one_in(2) ? 64 : 512; m.no_stall = one_in(2);
        for (unsigned n = 50 + rnd() % 300; n--;) {
            static const uint8_t ops[] = { 0x00, 0x03, 0x12, 0x1a, 0x5a, 0x1e, 0x1b, 0x23, 0x25, 0x9e, 0x08, 0x28, 0x0a, 0x2a, 0x28, 0x2a, 0x28, 0x2a, 0x2f, 0x35, 0xff };
            uint8_t cbw[31], op = ops[rnd() % sizeof ops]; for (int k = 0; k < 31; ++k) cbw[k] = (uint8_t)rnd();
            w32(cbw, 0x43425355u); cbw[13] = 0; cbw[14] = (uint8_t)(one_in(20) ? rnd() : 6 + 4 * (rnd() % 3)); cbw[15] = op;
            uint32_t secs = vfat_sectors(v), lba = one_in(8) ? rnd() : one_in(4) ? secs - rnd() % 20 : one_in(2) ? 2048 + rnd() % 300 : rnd() % secs, count = one_in(10) ? rnd() % 65536 : rnd() % 40, len = 0; bool in = !one_in(2);
            if (op == 0x28 || op == 0x2a) { for (int k = 0; k < 4; ++k) cbw[17 + k] = (uint8_t)(lba >> (24 - 8 * k)); cbw[22] = (uint8_t)(count >> 8); cbw[23] = (uint8_t)count; cbw[14] = 10; len = count * 512; in = op == 0x28; }
            else if (op == 0x08 || op == 0x0a) { len = (cbw[19] ? cbw[19] : 256) * 512u; in = op == 0x08; } else if (!one_in(3)) len = rnd() % 300;
            if (one_in(12)) len = one_in(2) ? rnd() % 70000 : 512 * (rnd() % 100);
            if (one_in(15)) in = !in;
            w32(cbw + 8, len); cbw[12] = in ? 0x80 : 0; if (one_in(60)) cbw[rnd() % 31] = (uint8_t)rnd(); m.busy = one_in(30);
            uint8_t *c = malloc(31); memcpy(c, cbw, 31); bool ok = msc_command(&m, c, one_in(80) ? rnd() % 31 : 31); free(c); ++commands;
            if (!ok) continue;
            uint32_t got = 0, xfer = m.xfer;
            for (int k = 0; m.dir != MSC_NONE && got < xfer && k < 400; ++k) {       /* (it may announce gigabytes: 400 pieces are enough) */
                uint32_t max = one_in(3) ? 512 * (1 + rnd() % 32) : 16384; uint8_t *b = malloc(max);
                if (m.dir == MSC_IN) { uint32_t g = msc_in(&m, b, max); if (!g || g > max || g > xfer - got) { printf("%u bytes of %u, room for %u\n", g, xfer - got, max); abort(); } got += g; }
                else { uint32_t g = xfer - got < max ? xfer - got : max; if (one_in(20)) g = 1 + rnd() % g; for (uint32_t i = 0; i < g; ++i) b[i] = (uint8_t)rnd(); uint8_t *d = malloc(g); memcpy(d, b, g); msc_out(&m, d, g); free(d); got += g; }
                free(b); if (one_in(300)) break;
            }
            uint8_t csw[13]; msc_status(&m, csw); good += !csw[12]; if (csw[12] > 2) abort();
            if (one_in(40)) { VfatReport rep; vfat_sync(v, NULL, &rep); }
            if (one_in(120)) { fails = 0; Vfat *n2; if (vfat_open(&n2, &fs, &mem, "/documents", 1u << 20, 1u << 20) == VFAT_OK) { msc_set_volume(&m, n2); vfat_close(v); v = n2; } fails = f; }
        }
        fails = 0; vfat_close(v); for (int i = 0; i < NODES; ++i) if (node[i].used) drop(i);
        if (pieces) { printf("round %ld: %ld pieces of memory are not given back\n", r, pieces); abort(); }
    }
    printf("PASS %ld rounds of disk commands: %ld, %ld of them good\n", rounds, commands, good); return 0;
}
