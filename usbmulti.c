/* SPDX-License-Identifier: GPL-2.0-or-later
 * USB MULTI 0.1 (Digitakt mk1, OS 1.54): USB AUDIO/MIDI with 12 channels to the computer
 * instead of 2. The render already builds a 12-channel block for the USB stream every pass
 * (0x80002160: per frame main L, main R, tracks 1-8, input L, input R; 32-bit samples), which
 * OVERBRIDGE mode sends whole and stock AUDIO/MIDI cuts down to the main pair. These two
 * routines take the place of stock's class-compliant IN writer (0x40003f5e) and its stream
 * start (0x40003d90), packing 48-byte frames instead of 8-byte ones. Everything else (the
 * rate control, the dTD pool, priming endpoint 3 IN, the start callback) is stock's own, called
 * as stock calls it. The descriptors (12 channels, 336-byte packets) and the endpoint's queue
 * head (max packet 336) are patched in mod.json. */
#include <stdint.h>

#define G(a)        (*(volatile int32_t *)(uintptr_t)(a))
#define BUS         ((const uint32_t *)(uintptr_t)0x80002160u)    /* the render's 12-channel USB block */
#define PTR(v)      ((uint32_t *)(uintptr_t)(uint32_t)(v))
#define CH          12
#define FRAME       (CH * 4)                         /* 48 bytes */
#define SLOT_BYTES  (7 * FRAME)                      /* 336: at most 7 frames a packet */
#define SLOTS       28
#define POOL        0x80009A80u                      /* stock's USB pool, unused in AUDIO/MIDI */

#define ST_ON       0x4061013c      /* the stream runs (set by the start callback) */
#define ST_DATA     0x40610138      /* send audio (else silence) */
#define ST_RESTART  0x40610124
#define ST_HAVE     0x406100d8      /* frames in the packet being filled */
#define ST_SLOTIX   0x406100f4      /* next packet slot */
#define ST_BUF      0x406100cc      /* the packet being filled */
#define ST_SKIP     0x40610118      /* frames to drop (alignment at start) */
#define ST_COUNT    0x406100d0      /* packets until the next rate update */
#define ST_ACC      0x406100d4      /* frames-per-packet accumulator, 16.16 */
#define ST_PERPKT   0x401f599c      /* frames in this packet */
#define ST_RATEIX   0x401f5998
#define ST_RATE     0x401f5994      /* frames a packet, 16.16 */

typedef int  (*get_dtd_fn)(void);
typedef void (*prime_fn)(int ep, void *dtd);
typedef int  (*rate_fn)(int ix, void *out);
typedef void (*bzero_fn)(void *dst, int len);
typedef int  (*tail_fn)(void);
#ifndef UM_HOST                     /* UM_HOST: the desk test (test/host.c) supplies these */
#define get_dtd ((get_dtd_fn)0x40003924)
#define prime   ((prime_fn)0x40005cd4)
#define rate    ((rate_fn)0x40003960)
#define bzero_  ((bzero_fn)0x400e8514)
#define start_tail ((tail_fn)0x40003cf0)

static inline uint32_t swap32(uint32_t v)
{
    __asm__("byterev %0" : "+d"(v));
    return v;
}
#endif
#define START_CB 0x40003c62

static int next_slot(void)
{
    int s = G(ST_SLOTIX);
    G(ST_SLOTIX) = (s + 1 > SLOTS - 1) ? 0 : s + 1;
    return s;
}

/* stock 0x40003d90: queue 11 silent packets of 6 frames, the first with the start callback */
int um_start(int arg)
{
    G(0x40610130) = 1;
    G(0x40610128) = 1;
    G(ST_RESTART) = 1;
    for (int i = 0; i < 11; i++) {
        uint32_t *dtd = PTR(get_dtd());
        uint32_t buf = POOL + (uint32_t)next_slot() * SLOT_BYTES;
        bzero_(PTR(buf), 6 * FRAME);
        dtd[2] = buf;
        dtd[3] = (buf + 4096) & ~4095u;
        dtd[1] = ((uint32_t)(6 * FRAME) << 16) | 0x80;
        dtd[0] = 0xdead0001u;
        dtd[8] = 6 * FRAME;
        dtd[9] = i == 0 ? START_CB : 0;
        prime(7, dtd);
    }
    G(0x40610110) = arg;
    return start_tail();
}

/* stock 0x40003f5e: n frames of the render's block into packets. Each caller hands it the
 * main pair copied out of the 12-channel block; it reads the block itself. */
void um_write(const void *src_unused, int n)
{
    (void)src_unused;
    int off = 0;
    if (!G(ST_ON))
        return;
    if (G(ST_RESTART)) {
        G(ST_RESTART) = 0;
        G(ST_HAVE) = 0;
        G(ST_PERPKT) = 6;
        G(ST_ACC) = 0;
        G(ST_RATEIX) = -1;
        G(ST_COUNT) = 0;
    }
    int skip = G(ST_SKIP);
    if (skip > 0) {
        off = n < skip ? n : skip;
        G(ST_SKIP) = skip - off;
        n -= off;
    }
    while (n > 0) {
        int have = G(ST_HAVE);
        int room = G(ST_PERPKT) - have;
        int k = room < n ? room : n;
        if (have == 0 || G(ST_BUF) == 0)
            G(ST_BUF) = (int32_t)(POOL + (uint32_t)next_slot() * SLOT_BYTES);
        uint32_t *dst = PTR(G(ST_BUF) + have * FRAME);
        if (G(ST_DATA)) {
            const uint32_t *s = BUS + off * CH;
            for (int i = 0; i < k * CH; i++)
                dst[i] = swap32(s[i]);
        } else {
            bzero_(dst, k * FRAME);
        }
        off += k;
        n -= k;
        int tot = have + k;
        G(ST_HAVE) = tot;
        if (tot == G(ST_PERPKT)) {
            uint32_t *dtd = PTR(get_dtd());
            uint32_t buf = (uint32_t)G(ST_BUF);
            dtd[2] = buf;
            dtd[3] = (buf + 4096) & ~4095u;
            dtd[1] = ((uint32_t)(tot * FRAME) << 16) | 0x80;
            dtd[8] = tot * FRAME;
            dtd[9] = 0;
            prime(7, dtd);
            G(ST_HAVE) = 0;
            int c = G(ST_COUNT) - 1;
            G(ST_COUNT) = c;
            if (c <= 0) {
                G(ST_RATEIX) = rate(G(ST_RATEIX), PTR(ST_RATE));
                G(ST_COUNT) = 1024;
            }
            uint32_t acc = (uint32_t)G(ST_RATE) + (uint32_t)G(ST_ACC);
            uint32_t whole = acc >> 16;
            G(ST_PERPKT) = (int32_t)whole;
            G(ST_ACC) = (int32_t)(acc - (whole << 16));
        }
    }
}
