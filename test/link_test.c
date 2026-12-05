/* The audio link (src/audio_link.h) offline: what the SurgeXXL Audio Send writes, SurgeXXL reads, in order.
 *   link_test            exit 1 on a failure
 * 1. Order: MPC runs the sender and the reader in no fixed order each period (docs/NOTES.md in mpc-vst-plugins). With a
 *    random order per period, the reader settles after a few underruns and then reads every frame, in order, no gaps.
 *    Steady order (sender first / reader first) settles with at most one underrun.
 * 2. Several readers each hear everything.
 * 3. One sender at a time: a second is BUSY, takes over when the first is released or stops writing.
 * 4. No sender (or one that stopped): the reader is inactive and gives silence.
 * 5. The file is removed when the last user closes it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio_link.h"

static int fails;
#define CHECK(c, ...) do { printf("%s ", (c) ? "ok  " : "FAIL"); printf(__VA_ARGS__); printf("\n"); if (!(c)) fails++; } while (0)

static float counter;   /* the sender's ramp: frame k carries k on both channels */
static void send_block(sxxl_tx_t *t, int n, int *state) {
    float lr[2 * 512];
    for (int i = 0; i < n; ++i) lr[2 * i] = lr[2 * i + 1] = counter++;
    *state = sxxl_tx_write(t, lr, n);
}

typedef struct { sxxl_rx_t rx; float last; long gaps, frames, silent; int started; } reader_t;

/* one host block as SurgeXXL reads it: the block start, then Surge's 32-frame pulls */
static void read_block(reader_t *r, int n) {
    sxxl_rx_block(&r->rx, n);
    for (int k = 0; k < n / 32; ++k) {
        float l[32], rr[32];
        int got = r->rx.active && sxxl_rx_pull(&r->rx, l, rr, 32);
        if (!got) { r->silent += 32; continue; }
        for (int i = 0; i < 32; ++i) {
            if (l[i] != rr[i]) r->gaps++;
            if (r->started && l[i] != r->last + 1) r->gaps++;
            r->last = l[i];
            r->started = 1;
        }
        r->frames += 32;
    }
}

static uint32_t order_test(const char *what, int mode, int maxUnder, long join, unsigned seed) {
    sxxl_link_t *Ls = sxxl_link_open(0), *Lr = sxxl_link_open(1);
    sxxl_tx_t tx;
    reader_t r;
    memset(&r, 0, sizeof r);
    sxxl_tx_init(&tx, Ls);
    sxxl_rx_init(&r.rx, Lr);
    int st = 0;
    long settledAt = -1;
    uint32_t under = 0;
    for (long p = 0; p < 20000; ++p) {
        seed = seed * 1103515245u + 12345u;
        int senderFirst = mode == 0 ? (seed >> 16) & 1 : mode == 1;
        int reads = p >= join;   /* join > 0: SurgeXXL loaded while the sender already runs */
        if (senderFirst) { send_block(&tx, 128, &st); if (reads) read_block(&r, 128); }
        else { if (reads) read_block(&r, 128); send_block(&tx, 128, &st); }
        if (r.rx.underruns != under) under = r.rx.underruns, settledAt = p, r.started = 0, r.gaps = 0;
    }
    int64_t lagNow = (int64_t)(Lr->write - r.rx.read);
    CHECK(st == SXXL_TX_SENDING, "%s: the sender sends", what);
    CHECK((int)r.rx.underruns <= maxUnder, "%s: %u underruns (at most %d), the last in period %ld", what, r.rx.underruns,
          maxUnder, settledAt);
    CHECK(r.gaps == 0, "%s: every frame after the last underrun in order (%ld gaps)", what, r.gaps);
    CHECK(lagNow >= 0 && lagNow <= 4 * 128 + 32 + 128, "%s: the reader stays %lld frames behind", what, (long long)lagNow);
    sxxl_tx_release(&tx);
    sxxl_link_close(Ls, 0);
    sxxl_link_close(Lr, 1);
    return r.rx.underruns;
}

int main(void) {
    order_test("sender first", 1, 1, 0, 1);
    order_test("reader first", 2, 1, 0, 1);
    order_test("sender first, reader joins late", 1, 1, 500, 1);
    order_test("reader first, reader joins late", 2, 1, 500, 1);
    uint32_t total = 0;
    for (unsigned seed = 1; seed <= 20; ++seed) {
        char what[64];
        snprintf(what, sizeof what, "random order, seed %u, reader joins late", seed);
        total += order_test(what, 0, 4, 500 + seed, seed);
    }
    CHECK(total > 0, "random order: the lag grew on an underrun in some runs (%u underruns over 20 runs)", total);

    /* several readers */
    {
        sxxl_link_t *Ls = sxxl_link_open(0);
        sxxl_tx_t tx;
        sxxl_tx_init(&tx, Ls);
        reader_t rs[3];
        sxxl_link_t *Lr[3];
        for (int i = 0; i < 3; ++i) { memset(&rs[i], 0, sizeof rs[i]); Lr[i] = sxxl_link_open(1); sxxl_rx_init(&rs[i].rx, Lr[i]); }
        CHECK(sxxl_ld32(&Ls->readers) == 3, "3 readers counted (%u)", sxxl_ld32(&Ls->readers));
        int st;
        for (int p = 0; p < 2000; ++p) {
            send_block(&tx, 128, &st);
            for (int i = 0; i < 3; ++i) read_block(&rs[i], 128);
        }
        for (int i = 0; i < 3; ++i)
            CHECK(rs[i].gaps == 0 && rs[i].frames > 1990 * 128, "reader %d heard %ld frames, %ld gaps", i, rs[i].frames, rs[i].gaps);
        sxxl_tx_release(&tx);
        for (int i = 0; i < 3; ++i) sxxl_link_close(Lr[i], 1);
        sxxl_link_close(Ls, 0);
    }

    /* one sender at a time */
    {
        sxxl_link_t *A = sxxl_link_open(0), *B = sxxl_link_open(0), *R = sxxl_link_open(1);
        sxxl_tx_t ta, tb;
        sxxl_tx_init(&ta, A);
        sxxl_tx_init(&tb, B);
        int sa, sb;
        send_block(&ta, 128, &sa);
        send_block(&tb, 128, &sb);
        CHECK(sa == SXXL_TX_SENDING && sb == SXXL_TX_BUSY, "the second sender is BUSY (%d %d)", sa, sb);
        sxxl_tx_release(&ta);
        send_block(&tb, 128, &sb);
        CHECK(sb == SXXL_TX_SENDING, "it takes over when the first is released");
        /* B stops writing (its track no longer processed): A waits, then takes over */
        int n = 0;
        do { send_block(&ta, 128, &sa); ++n; } while (sa == SXXL_TX_BUSY && n < 1000);
        CHECK(sa == SXXL_TX_SENDING && n * 128 >= (int)SXXL_LINK_STALL && n * 128 <= (int)SXXL_LINK_STALL + 256,
              "a stopped sender is taken over after %d frames", n * 128);
        /* no sender: the reader is inactive */
        sxxl_tx_release(&ta);
        sxxl_tx_release(&tb);
        reader_t r;
        memset(&r, 0, sizeof r);
        sxxl_rx_init(&r.rx, R);
        read_block(&r, 128);
        CHECK(!r.rx.active && r.silent == 128, "no sender: the reader gives silence");
        sxxl_link_close(A, 0);
        sxxl_link_close(B, 0);
        sxxl_link_close(R, 1);
    }
    {
        /* a sender that keeps the link but stops writing counts as gone for the reader */
        sxxl_link_t *S = sxxl_link_open(0), *R = sxxl_link_open(1);
        sxxl_tx_t t;
        sxxl_tx_init(&t, S);
        reader_t r;
        memset(&r, 0, sizeof r);
        sxxl_rx_init(&r.rx, R);
        int st;
        for (int p = 0; p < 10; ++p) { send_block(&t, 128, &st); read_block(&r, 128); }
        CHECK(r.rx.active, "the reader is active while the sender writes");
        int p = 0;
        while (r.rx.active && p < 1000) read_block(&r, 128), ++p;
        CHECK(!r.rx.active && p * 128 >= (int)SXXL_LINK_STALL && p * 128 <= (int)SXXL_LINK_STALL + 256,
              "a sender that stopped writing is gone for the reader after %d frames", p * 128);
        sxxl_tx_release(&t);
        sxxl_link_close(S, 0);
        sxxl_link_close(R, 1);
    }

    char path[160];
    sxxl_link_path(path, sizeof path);
    CHECK(access(path, F_OK) != 0, "the link file is gone after the last close (%s)", path);
    printf(fails ? "link_test: %d FAILED\n" : "link_test: all passed\n", fails);
    return fails != 0;
}
