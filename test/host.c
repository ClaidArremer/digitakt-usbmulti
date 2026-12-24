/* Desk test for usbmulti.c: the OS's memory at its own addresses (mmap), its routines as stubs.
 * Feeds numbered frames through the 12-channel block and checks what the packets carry. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <sys/mman.h>

typedef int  (*get_dtd_fn)(void);
static int dtd_ix;
static int h_get_dtd(void) { uint32_t *d = (uint32_t *)(uintptr_t)(0x80008000u + 64u * (dtd_ix++ & 31)); memset(d, 0, 64); d[0] = 0xdead0001; return (int)(intptr_t)d; }
struct pkt { uint32_t buf, bytes, cb; };
static struct pkt q[100000]; static int nq;
static void h_prime(int ep, void *dtd) {
    uint32_t *d = dtd; if (ep != 7) { printf("FAIL ep %d\n", ep); exit(1); }
    if ((d[1] & 0xff) != 0x80 || (d[1] >> 16) != d[8]) { printf("FAIL token %08x/%u\n", d[1], d[8]); exit(1); }
    if (d[3] != ((d[2] + 4096) & ~4095u)) { printf("FAIL page1\n"); exit(1); }
    /* copy the packet out now: the slot is reused later */
    q[nq].buf = d[2]; q[nq].bytes = d[8]; q[nq].cb = d[9]; nq++;
    static uint8_t store[100000][336]; memcpy(store[nq - 1], (void *)(uintptr_t)d[2], d[8]);
    extern uint8_t (*pkt_data)[336]; pkt_data = store;
}
uint8_t (*pkt_data)[336];
static int rate_mode;
static int h_rate(int ix, void *out) {   /* stock: a table of 16.16 frames a packet, index & 3 */
    static const uint32_t t[2][4] = {{6 << 16, 6 << 16, 6 << 16, 6 << 16},
                                     {0x60100, 0x5ff00, 0x60200, 0x5fe00}};
    if (ix < 0)
        ix = 3;
    ix &= 3; *(uint32_t *)out = t[rate_mode][ix]; return ix + 1;
}
static void h_bzero(void *d, int n) { memset(d, 0, n); }
static int tails; static int h_tail(void) { tails++; return 1234; }
#define UM_HOST 1
#define get_dtd    h_get_dtd
#define prime      h_prime
#define rate       h_rate
#define bzero_     h_bzero
#define start_tail h_tail
static inline uint32_t swap32(uint32_t v) { return __builtin_bswap32(v); }
#include "../usbmulti.c"

static void map(uintptr_t a, size_t n) {
    void *p = mmap((void *)a, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (p != (void *)a) { printf("mmap %lx failed\n", (unsigned long)a); exit(2); }
}
int main(void)
{
    map(0x401f5000, 0x1000); map(0x40610000, 0x1000); map(0x80002000, 0x1000); map(0x80008000, 0x4000);
    int fails = 0;
    for (rate_mode = 0; rate_mode < 2; rate_mode++) {
        nq = 0; dtd_ix = 0; memset((void *)0x40610000, 0, 0x1000); memset((void *)0x401f5000, 0, 0x1000);
        if (um_start(77) != 1234 || G(0x40610110) != 77) { printf("FAIL start tail\n"); fails++; }
        if (nq != 11 || q[0].cb != START_CB || q[1].cb != 0) { printf("FAIL prefill %d\n", nq); fails++; }
        for (int i = 0; i < 11; i++) if (q[i].bytes != 288) { printf("FAIL prefill size\n"); fails++; break; }
        /* the start callback's work: stream on, real data, skip 3 frames */
        G(ST_ON) = 1; G(ST_DATA) = 1; G(ST_SKIP) = 3;
        uint32_t frame = 0; int pre = nq;
        for (int blk = 0; blk < 3000; blk++) {
            uint32_t *bus = (uint32_t *)0x80002160;
            for (int f = 0; f < 32; f++, frame++)
                for (int c = 0; c < CH; c++) bus[f * CH + c] = (frame << 8) | c;
            um_write((void *)0x4399eb80, 32);
        }
        /* every frame after the 3 skipped, in order, each with its 12 channels, byte-reversed */
        uint32_t want = 3; int big = 0, small = 99; long fr = 0;
        for (int i = pre; i < nq; i++) {
            if (q[i].buf < POOL || q[i].buf + SLOT_BYTES > POOL + SLOTS * SLOT_BYTES || (q[i].buf - POOL) % SLOT_BYTES) { printf("FAIL slot %x\n", q[i].buf); fails++; break; }
            if (q[i].bytes % FRAME || q[i].bytes > SLOT_BYTES) { printf("FAIL bytes %u\n", q[i].bytes); fails++; break; }
            int nf = q[i].bytes / FRAME; if (nf > big) big = nf; if (nf < small) small = nf; fr += nf;
            uint32_t *w = (uint32_t *)pkt_data[i];
            for (int f = 0; f < nf; f++, want++)
                for (int c = 0; c < CH; c++)
                    if (__builtin_bswap32(w[f * CH + c]) != ((want << 8) | c)) { printf("FAIL data pkt %d f %d c %d\n", i, f, c); fails++; goto next; }
        }
        next:
        printf("rate %s: %d packets, %ld frames (of %u fed, 3 skipped, %d left in the open packet), %d-%d frames a packet\n",
               rate_mode ? "wobbling" : "steady 6", nq - pre, fr, frame, G(ST_HAVE), small, big);
        if (fr + 3 + G(ST_HAVE) != frame) { printf("FAIL frame count\n"); fails++; }
        /* silence when the host isn't taking data */
        G(ST_DATA) = 0; int before = nq; um_write(0, 32); um_write(0, 32);
        for (int i = before + 1; i < nq; i++)   /* the first one closes the open packet */ for (unsigned b = 0; b < q[i].bytes; b++) if (pkt_data[i][b]) { printf("FAIL silence\n"); fails++; i = nq; break; }
    }
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails != 0;
}
