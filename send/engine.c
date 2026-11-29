/* SurgeXXL Audio Send: an insert effect that hands its track's audio to SurgeXXL's audio input (src/audio_link.h).
 * Put it on an audio track (or any track whose audio should reach SurgeXXL): the audio goes on to the track's output
 * unchanged, or not at all with TRACK OUTPUT = SILENT, so only what SurgeXXL makes of it is heard. SEND LEVEL sets the
 * level into SurgeXXL. Readouts: the link's state and the input's peak level.
 * mpc-vst-plugins engine (wrapper/engine.h): an effect, 128-frame interleaved int16 blocks. GPL-3.0-or-later. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "params.h"
#include "engine.h"
#include "audio_link.h"

typedef struct {
    sxxl_link_t *link;
    sxxl_tx_t tx;
    float send_db, gain, gain_now;
    int thru;
    int state;           /* SXXL_TX_* of the last block */
    float peak;          /* the input's peak since the level text last changed */
    int peak_frames;     /* frames into the current level window */
    int level_step;      /* the shown level, in 3 dB steps below 0 dBFS; -1 = no signal */
    float buf[2 * 128];
} Send;

static void *create(const char *dir) {
    (void)dir;
    Send *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->link = sxxl_link_open(0);
    sxxl_tx_init(&s->tx, s->link);
    s->gain = s->gain_now = 1.0f;
    s->thru = 1;
    s->level_step = -1;
    return s;
}

static void destroy(void *p) {
    Send *s = p;
    sxxl_tx_release(&s->tx);
    sxxl_link_close(s->link, 0);
    free(s);
}

static void midi(void *p, const uint8_t *m, int len) { (void)p; (void)m; (void)len; }

static void set_param(void *p, const char *key, const char *val) {
    Send *s = p;
    if (!strcmp(key, "state")) {   /* the project's chunk: "send=<dB> thru=<0|1>" (get_param below) */
        float db;
        int thru;
        char b[32];
        if (sscanf(val, "send=%f thru=%d", &db, &thru) == 2) {
            snprintf(b, sizeof b, "%g", (double)db);
            set_param(p, "send", b);
            s->thru = thru != 0;
        }
        return;
    }
    if (!strcmp(key, "send")) {
        float db = (float)atof(val);
        s->send_db = db < -24.f ? -24.f : db > 12.f ? 12.f : db;
        s->gain = powf(10.f, s->send_db / 20.f);
    } else if (!strcmp(key, "thru"))
        s->thru = atoi(val) != 0;
}

static const char *status_text(const Send *s) {
    if (!s->link) return "NO LINK (CANNOT OPEN)";
    if (s->state == SXXL_TX_BUSY) return "BUSY: ANOTHER SEND IS ON";
    if (s->state != SXXL_TX_SENDING) return "IDLE";
    return sxxl_ld32(&s->link->readers) ? "SENDING TO SURGEXXL" : "NO SURGEXXL LOADED";
}

static int get_param(void *p, const char *key, char *buf, int n) {
    Send *s = p;
    if (!strcmp(key, "send")) return snprintf(buf, n, "%g", (double)s->send_db);
    if (!strcmp(key, "send_display")) return snprintf(buf, n, "%+.1f dB", (double)s->send_db);
    if (!strcmp(key, "thru")) return snprintf(buf, n, "%d", s->thru);
    if (!strcmp(key, "state")) return snprintf(buf, n, "send=%g thru=%d", (double)s->send_db, s->thru);
    if (!strcmp(key, "status")) return snprintf(buf, n, "%s", status_text(s));
    if (!strcmp(key, "level")) {
        if (s->level_step < 0) return snprintf(buf, n, "NO SIGNAL");
        if (s->level_step == 0) return snprintf(buf, n, "0 dB  CLIP");
        return snprintf(buf, n, "-%d dB", 3 * s->level_step);
    }
    return 0;
}

static void process(void *p, const int16_t *in, int16_t *out, int frames) {
    Send *s = p;
    if (frames > 128) frames = 128;   /* the wrapper's block; never more */
    float g0 = s->gain_now, g1 = s->gain, dg = (g1 - g0) / (float)frames, pk = s->peak;
    for (int i = 0; i < frames; ++i) {
        float l = in[2 * i] * (1.0f / 32768.0f), r = in[2 * i + 1] * (1.0f / 32768.0f);
        float al = fabsf(l), ar = fabsf(r);
        pk = al > pk ? al : pk;
        pk = ar > pk ? ar : pk;
        float g = g0 + dg * (float)(i + 1);
        s->buf[2 * i] = l * g;
        s->buf[2 * i + 1] = r * g;
    }
    s->gain_now = g1;
    s->state = sxxl_tx_write(&s->tx, s->buf, frames);
    if (s->thru) memcpy(out, in, sizeof(int16_t) * 2 * (size_t)frames);
    else memset(out, 0, sizeof(int16_t) * 2 * (size_t)frames);

    /* the level readout: a peak over ~300 ms windows, in 3 dB steps, so its text (and MPC's redraw) changes rarely */
    s->peak = pk;
    if ((s->peak_frames += frames) >= 13230) {
        int step = -1;
        if (pk >= 1.0f / 32768.0f * 4.0f) {   /* above the last couple of bits */
            float db = 20.0f * log10f(pk);
            step = db >= -0.5f ? 0 : (int)ceilf(-db / 3.0f);
            if (step > 30) step = -1;
        }
        s->level_step = step;
        s->peak = 0.f;
        s->peak_frames = 0;
    }
}

static const mpc_engine_t ENGINE = {create, destroy, midi, set_param, get_param, NULL, process, NULL};
const mpc_engine_t *mpc_engine(void) { return &ENGINE; }
