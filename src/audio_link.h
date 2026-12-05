/* SurgeXXL audio link: carries a track's audio from the SurgeXXL Audio Send insert effect (send/engine.c) into SurgeXXL's
 * audio input (Surge's "Audio In" oscillator, Vocoder, Ring Modulator and Audio Input effects; src/engine.cpp).
 *
 * MPC OS gives an instrument plugin no audio input, so the audio goes around the host: both plugins live in MPC's one
 * process (mpc-vst-plugins docs/NOTES.md, "Every instance of a plugin lives in one process"), and they map one small
 * file in RAM, /dev/shm/surgexxl-audio-link-v1-<pid> (/tmp when there is no /dev/shm), holding a ring of stereo frames.
 * The idea is OsTirusMPC's Audio Send (Pryonix, GPL-3.0-only); this is a separate implementation with its own layout:
 *  - one writer, any number of readers: the writer never waits for a reader, each reader keeps its own read position,
 *    so every SurgeXXL instance can hear the input;
 *  - one sender at a time: the first Audio Send to run owns the link; another shows BUSY, and takes over when the
 *    owner has stopped writing for a while (removed, bypassed, its track not processed);
 *  - MPC runs plugins on a pool of worker threads in no fixed order (NOTES.md), so in one period the reader may run
 *    before or after the writer. The reader keeps a lag behind the write position and grows it by a host block on
 *    each underrun, up to 4 blocks; with a steady order it stays at one block plus one Surge block.
 * Everything here is lock-free on the audio side; open/close (file work) belong on a non-audio thread.
 * C and C++ (both sides include it). GPL-3.0-or-later, as SurgeXXL. */
#ifndef SXXL_AUDIO_LINK_H
#define SXXL_AUDIO_LINK_H

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define SXXL_LINK_MAGIC 0x4c415853u   /* "SXAL" */
#define SXXL_LINK_VERSION 1u
#define SXXL_LINK_CAP 4096u           /* frames in the ring; a power of two, far above the largest reader lag */
#define SXXL_LINK_STALL 8192u         /* frames without a write after which the sender counts as gone (~190 ms) */

typedef struct {
    uint32_t magic, version;
    uint32_t users;      /* instances that have the file mapped (changed under flock) */
    uint32_t readers;    /* SurgeXXL instances among them (the sender's status shows whether one is there) */
    uint32_t owner;      /* the sending instance's token, 0 = none */
    uint32_t next_token;
    uint64_t write;      /* frames written so far; published (release) after the frames themselves */
    float frames[SXXL_LINK_CAP][2];
} sxxl_link_t;

#ifdef __cplusplus
static_assert(__atomic_always_lock_free(sizeof(uint64_t), 0), "64-bit atomics");
#else
_Static_assert(__atomic_always_lock_free(sizeof(uint64_t), 0), "64-bit atomics");
#endif

static inline uint64_t sxxl_ld64(const uint64_t *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static inline uint32_t sxxl_ld32(const uint32_t *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }

/* ---- mapping (not on the audio thread) ---- */

static inline void sxxl_link_path(char *buf, size_t len) {
    const char *dir = access("/dev/shm", W_OK) == 0 ? "/dev/shm" : "/tmp";
    snprintf(buf, len, "%s/surgexxl-audio-link-v%u-%ld", dir, SXXL_LINK_VERSION, (long)getpid());
}

/* Maps the link, creating it if this is the first user. reader: 1 for SurgeXXL, 0 for the sender. NULL on failure. */
static inline sxxl_link_t *sxxl_link_open(int reader) {
    char path[160];
    sxxl_link_path(path, sizeof path);
    for (int attempt = 0; attempt < 4; ++attempt) {
        int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd < 0) return NULL;
        if (flock(fd, LOCK_EX) != 0) { close(fd); return NULL; }
        struct stat st;
        if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid()) { close(fd); return NULL; }
        if (st.st_nlink == 0) { close(fd); continue; }   /* the last user unlinked it between our open and lock */
        int fresh = st.st_size == 0;
        if (fresh && ftruncate(fd, sizeof(sxxl_link_t)) != 0) { close(fd); return NULL; }
        if (!fresh && st.st_size != (off_t)sizeof(sxxl_link_t)) { close(fd); return NULL; }
        void *m = mmap(NULL, sizeof(sxxl_link_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (m == MAP_FAILED) { close(fd); return NULL; }
        sxxl_link_t *L = (sxxl_link_t *)m;
        if (fresh) { L->magic = SXXL_LINK_MAGIC; L->version = SXXL_LINK_VERSION; }   /* ftruncate zeroed the rest */
        if (L->magic != SXXL_LINK_MAGIC || L->version != SXXL_LINK_VERSION) {
            munmap(m, sizeof(sxxl_link_t)); close(fd); return NULL;
        }
        __atomic_add_fetch(&L->users, 1, __ATOMIC_ACQ_REL);
        if (reader) __atomic_add_fetch(&L->readers, 1, __ATOMIC_ACQ_REL);
        flock(fd, LOCK_UN);
        close(fd);   /* the mapping stays */
        return L;
    }
    return NULL;
}

static inline void sxxl_link_close(sxxl_link_t *L, int reader) {
    if (!L) return;
    char path[160];
    sxxl_link_path(path, sizeof path);
    int fd = open(path, O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    int locked = fd >= 0 && flock(fd, LOCK_EX) == 0;
    if (reader) __atomic_sub_fetch(&L->readers, 1, __ATOMIC_ACQ_REL);
    if (__atomic_sub_fetch(&L->users, 1, __ATOMIC_ACQ_REL) == 0 && locked) unlink(path);
    if (fd >= 0) close(fd);
    munmap(L, sizeof(sxxl_link_t));
}

/* ---- sender (the Audio Send's audio thread) ---- */

typedef struct {
    sxxl_link_t *L;
    uint32_t token;
    uint64_t seen;       /* another owner's write position, last block */
    uint32_t idle;       /* frames that owner has not written */
} sxxl_tx_t;

enum { SXXL_TX_OFF, SXXL_TX_SENDING, SXXL_TX_BUSY };

static inline void sxxl_tx_init(sxxl_tx_t *t, sxxl_link_t *L) {
    memset(t, 0, sizeof *t);
    t->L = L;
    if (L) t->token = __atomic_add_fetch(&L->next_token, 1, __ATOMIC_ACQ_REL) | 0x80000000u;   /* never 0 */
}

static inline void sxxl_tx_release(sxxl_tx_t *t) {
    uint32_t me = t->token;
    if (t->L) __atomic_compare_exchange_n(&t->L->owner, &me, 0u, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

/* One block of the track's audio (interleaved stereo float). Returns SXXL_TX_SENDING when it went into the ring. */
static inline int sxxl_tx_write(sxxl_tx_t *t, const float *lr, int n) {
    sxxl_link_t *L = t->L;
    if (!L) return SXXL_TX_OFF;
    uint32_t owner = sxxl_ld32(&L->owner);
    if (owner != t->token) {
        uint64_t w = sxxl_ld64(&L->write);
        if (owner != 0) {   /* someone else sends: take over only when it has stopped */
            if (w != t->seen) { t->seen = w; t->idle = 0; return SXXL_TX_BUSY; }
            t->idle += (uint32_t)n;
            if (t->idle < SXXL_LINK_STALL) return SXXL_TX_BUSY;
        }
        if (!__atomic_compare_exchange_n(&L->owner, &owner, t->token, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            return SXXL_TX_BUSY;
        t->idle = 0;
    }
    uint64_t w = __atomic_load_n(&L->write, __ATOMIC_RELAXED);   /* only the owner writes it */
    for (int i = 0; i < n; ++i) {
        float *f = L->frames[(w + (uint64_t)i) & (SXXL_LINK_CAP - 1)];
        f[0] = lr[2 * i];
        f[1] = lr[2 * i + 1];
    }
    __atomic_store_n(&L->write, w + (uint64_t)n, __ATOMIC_RELEASE);
    return SXXL_TX_SENDING;
}

/* ---- reader (SurgeXXL's audio thread) ---- */

typedef struct {
    sxxl_link_t *L;
    uint64_t read;       /* next frame to read */
    uint64_t lastWrite;  /* the write position at the last block start */
    uint32_t stall;      /* frames since the write position last moved */
    uint32_t lag;        /* frames kept behind the write position when (re)syncing */
    uint32_t block;      /* the host block size */
    uint32_t underruns;
    int synced, active;
} sxxl_rx_t;

#define SXXL_RX_MARGIN 32u   /* one Surge block: Surge renders up to a block ahead of the host's */

static inline void sxxl_rx_init(sxxl_rx_t *r, sxxl_link_t *L) {
    memset(r, 0, sizeof *r);
    r->L = L;
    r->block = 128;
    r->lag = r->block + SXXL_RX_MARGIN;
}

/* At each host block's start (n = its frames): is a sender there, and is the read position still sensible? */
static inline int sxxl_rx_block(sxxl_rx_t *r, int n) {
    sxxl_link_t *L = r->L;
    if (!L) return r->active = 0;
    if (n > 0 && (uint32_t)n != r->block) {
        r->block = (uint32_t)n;
        if (r->lag < r->block + SXXL_RX_MARGIN) r->lag = r->block + SXXL_RX_MARGIN;
    }
    uint64_t w = sxxl_ld64(&L->write);
    if (w != r->lastWrite) r->lastWrite = w, r->stall = 0;
    else if (r->stall < SXXL_LINK_STALL) r->stall += (uint32_t)n;
    r->active = sxxl_ld32(&L->owner) != 0 && r->stall < SXXL_LINK_STALL;
    if (!r->active) { r->synced = 0; return 0; }
    int64_t avail = (int64_t)(w - r->read);
    if (!r->synced || avail < 0 || avail > (int64_t)(r->lag + 3 * r->block)) {
        r->read = w > r->lag ? w - r->lag : 0;
        r->synced = 1;
    }
    return 1;
}

/* m frames into l and r (silence when no sender, or on an underrun, which also widens the lag). 1 = real audio. */
static inline int sxxl_rx_pull(sxxl_rx_t *r, float *l, float *rr, int m) {
    sxxl_link_t *L = r->L;
    if (L && r->active && r->synced) {
        uint64_t w = sxxl_ld64(&L->write);
        if ((int64_t)(w - r->read) >= m) {
            for (int i = 0; i < m; ++i) {
                const float *f = L->frames[(r->read + (uint64_t)i) & (SXXL_LINK_CAP - 1)];
                l[i] = f[0];
                rr[i] = f[1];
            }
            r->read += (uint64_t)m;
            if (sxxl_ld64(&L->write) - r->read > SXXL_LINK_CAP - (uint64_t)m) r->synced = 0;   /* overwritten while read */
            return 1;
        }
        ++r->underruns;
        if (r->lag < 4 * r->block + SXXL_RX_MARGIN) r->lag += r->block;
        r->synced = 0;
    }
    memset(l, 0, sizeof(float) * (size_t)m);
    memset(rr, 0, sizeof(float) * (size_t)m);
    return 0;
}

#endif
