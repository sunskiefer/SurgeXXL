#!/usr/bin/env python3
"""Copy mpc-vst-plugins' wrapper/vst2_wrap.c into the build with SurgeXXL's changes.

    python3 tools/wrap_chunk.py <mpc-vst-plugins dir> <out file>

1. A bigger state chunk. The framework's wrapper keeps the plugin's state chunk in a fixed 8192-byte buffer. A Surge
   sound is far bigger (the whole patch: parameters, modulation, the wavetables it uses, step sequences, MSEGs: 35-160
   KB, as base64 text 50-210 KB), so SurgeXXL builds the wrapper with that buffer CHUNK_MAX bytes long (vst.json
   "defines"). The same change, a CHUNK_MAX define defaulting to 8192, is offered upstream (docs/UPSTREAM.md); once
   mpc-vst-plugins has it, that part goes.
2. The OSC page's waveform columns (wf_N, wb_N; src/engine.cpp) go to MPC in the block the engine names them
   (mpc_engine_changed), not with the other engine and CC changes every 1024 frames: the engine paces them itself, a
   few per block, and a 1024-frame batch put up to 256 audioMasterAutomate calls into one audio callback (dropouts
   on a Force, 2026-11-27). The display_rev poll leaves them out, so they are never reported twice.
Everything else is the framework's file as it is.
"""
import os
import sys

OLD = "    char chunk[8192];"
NEW = "    char chunk[CHUNK_MAX];   /* SurgeXXL (tools/wrap_chunk.py): the state chunk's buffer, from vst.json */"
GUARD = ("#ifndef CHUNK_MAX\n#define CHUNK_MAX 8192 /* SurgeXXL (tools/wrap_chunk.py): the state chunk buffer's size */\n"
         "#endif\n")
WAVE_KEY = ("/* SurgeXXL (tools/wrap_chunk.py): the waveform's columns, which the engine reports and paces itself */\n"
            "static int sxxl_wave(int i) {\n"
            "    const char *k = PARAMS[i].key;\n"
            "    return k[0] == 'w' && (k[1] == 'f' || k[1] == 'b') && k[2] == '_';\n"
            "}\n")
REV_OLD = "                if (PARAMS[i].momentary || popup_is(i) || reset_is(i) || PARAMS[i].string_display) continue;"
REV_NEW = ("                if (PARAMS[i].momentary || popup_is(i) || reset_is(i) || PARAMS[i].string_display || sxxl_wave(i))"
           " continue;   /* SurgeXXL */")
NOW_OLD = "        pthread_mutex_unlock(&w->lock);\n    }\n    if ((w->cc_report -= n) <= 0) {"
NOW_NEW = ("        pthread_mutex_unlock(&w->lock);\n"
           "        for (int i = 0; i < NPARAMS; i++)   /* SurgeXXL: the waveform's columns at once, outside the lock */\n"
           "            if (w->cc_changed[i] && sxxl_wave(i)) {\n"
           "                w->cc_changed[i] = 0;\n"
           "                w->master(&w->fx, audioMasterAutomate, i, 0, 0, get_norm(w, i));\n"
           "            }\n"
           "    }\n    if ((w->cc_report -= n) <= 0) {")


def once(text, old, new):
    if text.count(old) != 1:
        sys.exit("wrap_chunk: mpc-vst-plugins' vst2_wrap.c changed; update tools/wrap_chunk.py (%r)" % old[:50])
    return text.replace(old, new)


def main():
    src = os.path.join(sys.argv[1], "wrapper", "vst2_wrap.c")
    out = sys.argv[2]
    text = open(src).read()
    if "CHUNK_MAX" not in text:          # upstream has it already: leave that part as it is
        text = once(text, OLD, NEW)
        text = once(text, '#include "params.h"\n', '#include "params.h"\n' + GUARD)
    text = once(text, '#include "params.h"\n', '#include "params.h"\n' + WAVE_KEY)
    text = once(text, REV_OLD, REV_NEW)
    text = once(text, NOW_OLD, NOW_NEW)
    open(out, "w").write(text)


if __name__ == "__main__":
    main()
