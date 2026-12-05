/* SPDX-License-Identifier: GPL-3.0-or-later
 * shot_host: drives the whole plugin (mpc-vst-plugins' wrapper and the engine) as MPC does and writes what MPC would show,
 * for tools/screenshots.py. Run from the plugin folder (the wrapper finds Surge's data beside its own binary, as on the
 * device): copy it into <stage>/Synths/plugin, like test/run_tests.sh does host_test.
 *
 * Commands on stdin, one per line ('#' starts a comment):
 *   set <key> <norm>         setParameter, as a Q-Link, a touch or the data wheel does (normalized 0..1)
 *   pick <key> <text...>     set the option (or whole-number step) whose display text is <text>
 *   tap <key>                press and release a button (1, a block, 0)
 *   on <note> <vel> / off <note>   MIDI note on / off
 *   run <blocks>             render that many 128-frame blocks
 *   wait                     render until a patch load has finished (the loader runs on its own thread)
 *   snap <name>              one JSON line on stdout: every parameter's normalized value, display text and name
 * Messages go to stderr; exit status 1 on a bad command. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "params.h"

typedef struct AEffect AEffect;
typedef intptr_t (*cb)(AEffect *, int32_t, int32_t, intptr_t, void *, float);
struct AEffect { int32_t magic; intptr_t (*d)(AEffect *, int32_t, int32_t, intptr_t, void *, float);
 void *p; void (*setP)(AEffect *, int32_t, float); float (*getP)(AEffect *, int32_t);
 int32_t np, npar, ni, no, flags; intptr_t r1, r2; int32_t a, b, c; float io; void *obj, *user; int32_t uid, ver;
 void (*pr)(AEffect *, float **, float **, int32_t); void *pdr; char f[56]; };
typedef struct { int32_t type, byteSize, deltaFrames, flags, noteLength, noteOffset; unsigned char m[4]; char x[4]; } ME;
typedef struct { int32_t n; intptr_t r; void *ev[2]; } EV;
extern AEffect *VSTPluginMain(cb);

static double ti[16];
static intptr_t host(AEffect *e, int32_t op, int32_t i, intptr_t v, void *p, float o) {
    (void)e, (void)i, (void)v, (void)p, (void)o;
    if (op == 7) { ti[4] = 120.0; ((int32_t *)&ti[8])[5] = 1 << 10; return (intptr_t)ti; }
    return 0;
}

static void run(AEffect *a, int blocks) {
    float L[128], R[128], *o[2] = {L, R};
    for (int k = 0; k < blocks; k++) a->pr(a, 0, o, 128);
}
static int find(const char *key) {
    for (int i = 0; i < NPARAMS; i++)
        if (!strcmp(PARAMS[i].key, key)) return i;
    fprintf(stderr, "shot_host: no parameter %s\n", key);
    exit(1);
}
static void display(AEffect *a, int i, char *out) {
    char d[256] = "";
    a->d(a, 7, i, 0, d, 0);
    snprintf(out, 256, "%s", d);
}
static void midi(AEffect *a, int st, int note, int vel) {
    ME m = {1, sizeof(ME), 0, 0, 0, 0, {(unsigned char)st, (unsigned char)note, (unsigned char)vel, 0}};
    EV ev = {1, 0, {&m, 0}};
    a->d(a, 25, 0, 0, &ev, 0);
}
static void json_str(const char *s) {
    putchar('"');
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') printf("\\%c", c);
        else if (c < 0x20) printf("\\u%04x", c);
        else putchar(c);
    }
    putchar('"');
}
static void snap(AEffect *a, const char *name) {
    char t[256];
    printf("{\"name\":"), json_str(name), printf(",\"values\":[");
    for (int i = 0; i < NPARAMS; i++) printf("%s%.6g", i ? "," : "", a->getP(a, i));
    printf("],\"display\":[");
    for (int i = 0; i < NPARAMS; i++) { display(a, i, t); printf("%s", i ? "," : ""); json_str(t); }
    printf("],\"names\":[");
    for (int i = 0; i < NPARAMS; i++) { t[0] = 0; a->d(a, 8, i, 0, t, 0); printf("%s", i ? "," : ""); json_str(t); }
    printf("]}\n");
    fflush(stdout);
}
/* the normalized position whose display is `text`: an option list's option, else a whole-number range's step */
static int pick(AEffect *a, int i, const char *text) {
    const param_t *p = &PARAMS[i];
    int steps = p->nopts ? p->nopts - 1 : (int)lroundf(p->max - p->min);
    char d[256];
    if (steps <= 0 || steps > 100000) return 0;
    for (int k = 0; k <= steps; k++) {
        a->setP(a, i, (float)k / steps);
        run(a, 1);                     /* some take effect in the audio block (the wavetable) */
        display(a, i, d);
        if (!strcmp(d, text)) return 1;
    }
    return 0;
}

int main(void) {
    AEffect *a = VSTPluginMain(host);
    if (!a) { fprintf(stderr, "shot_host: no instance\n"); return 1; }
    a->d(a, 0, 0, 0, 0, 0);            /* effOpen */
    a->d(a, 10, 0, 0, 0, 44100.0f);    /* effSetSampleRate */
    a->d(a, 11, 0, 128, 0, 0);         /* effSetBlockSize */
    a->d(a, 12, 0, 1, 0, 0);           /* effMainsChanged: on */
    char line[1024];
    int n = 0;
    while (fgets(line, sizeof line, stdin)) {
        ++n;
        line[strcspn(line, "\r\n")] = 0;
        char cmd[32] = "", key[128] = "";
        int off = 0;
        if (sscanf(line, " %31s%n", cmd, &off) < 1 || cmd[0] == '#') continue;
        const char *rest = line + off;
        while (*rest == ' ') ++rest;
        if (!strcmp(cmd, "set")) {
            float v;
            if (sscanf(rest, "%127s %f", key, &v) != 2) goto bad;
            a->setP(a, find(key), v);
        } else if (!strcmp(cmd, "pick")) {
            int o2 = 0;
            if (sscanf(rest, "%127s %n", key, &o2) < 1) goto bad;
            if (!pick(a, find(key), rest + o2)) { fprintf(stderr, "shot_host: line %d: %s has no \"%s\"\n", n, key, rest + o2); return 1; }
        } else if (!strcmp(cmd, "tap")) {
            if (sscanf(rest, "%127s", key) != 1) goto bad;
            int i = find(key);
            a->setP(a, i, 1), run(a, 1), a->setP(a, i, 0);
        } else if (!strcmp(cmd, "on") || !strcmp(cmd, "off")) {
            int note = 60, vel = 100;
            sscanf(rest, "%d %d", &note, &vel);
            midi(a, cmd[1] == 'n' ? 0x90 : 0x80, note, cmd[1] == 'n' ? vel : 64);
        } else if (!strcmp(cmd, "run")) {
            run(a, atoi(rest));
        } else if (!strcmp(cmd, "wait")) {
            int i = find("patch_name");
            char d[256];
            for (int k = 0; k < 20000; k++) {
                run(a, 1);
                if (k > 2) usleep(1000);
                display(a, i, d);
                if (k > 8 && strcmp(d, "Loading...")) break;
            }
        } else if (!strcmp(cmd, "snap")) {
            snap(a, rest);
        } else {
        bad:
            fprintf(stderr, "shot_host: line %d: %s\n", n, line);
            return 1;
        }
    }
    a->d(a, 1, 0, 0, 0, 0);            /* effClose */
    return 0;
}
