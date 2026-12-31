// SPDX-License-Identifier: GPL-3.0-or-later
// SurgeXXL: Surge XT (the Surge Synth Team's open-source hybrid synthesizer) as an MPC OS VST2 instrument for the
// Akai Force. The sound engine is Surge XT 1.3.4's own, vendored and built headless (third_party/surge, see
// src/VENDORED.md), the way Surge's VCV Rack modules build it. This file is the plugin layer: it drives one
// SurgeSynthesizer from MPC through the mpc-vst-plugins engine interface (wrapper/engine.h).
//
// Parameters (tools/gen_params.py, src/param_table.inc): most keys are Surge's own parameters for what the pages are
// showing, the edited scene (Surge's "Active Scene"), the selected oscillator, LFO and FX slot. A continuous one is
// Surge's normalised 0..1 value with Surge's own value text; an option list is a Surge int parameter, option i setting
// the Surge value listed for it. Changing the selection changes what every such key reads, so the engine bumps
// "display_rev" and the wrapper re-reads the values (HAS_DISPLAY_REV).
//
// Patches: the browse list is Surge's own (factory, third party, then the user's folder), in Surge's order; LOAD loads
// the browsed patch on the plugin's own load thread (nothing else touches the synth meanwhile), SAVE writes the sound as "SurgeXXL NNN" to the user folder.
// Wavetables: the selected oscillator's table is picked from Surge's list (factory, third party, the user's
// Wavetables folder); wt_pic tells the skin which picture to show (factory and third-party tables have one).
// The user folder is "SurgeXXL" next to the "Synths" folder the plugin is installed in (/sdcard/SurgeXXL on a Force):
// Patches/ and Wavetables/ there, as Surge's own user folder.
//
// FX: Spring Reverb is not built (tools/gen_params.py REMOVED_FX); a patch that uses it loads with that slot off.
// Output: Surge's stereo out, through RMXXXL's brickwall limiter (-0.3 dBFS), to MPC's int16.
// State: the whole Surge patch (Surge's own saveRaw: parameters, modulation, wavetables, step sequences, MSEGs) as
// base64 text in the plugin chunk, with the page selections in front.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <string>
#include <pthread.h>
#include <chrono>
#include <unordered_map>
#include <vector>

#include "SurgeSynthesizer.h"
#include "SurgeStorage.h"
#include "dsp/Effect.h"

#include "denormals.h"
#include "diag.h"
#include "limiter.h"
#include "mpe_port.h"
#include "param_ids.h"

extern "C" {
#include "engine.h"
}

namespace {

enum Bind { B_CONT, B_INT, B_BOOL, B_INTR, B_ENGINE };
struct KeyDef {
  const char *key;
  Bind bind;
  const char *pat;
  int nvals;
  int vals[64];
  float lo, hi;
};
const KeyDef kKeys[] = {
#include "param_table.inc"
};
const int kNumKeys = sizeof(kKeys) / sizeof(kKeys[0]);
static_assert(sizeof(kKeys) / sizeof(kKeys[0]) == P_COUNT, "param_table.inc and param_ids.h disagree");

const char *kWtPictures[] = {
#include "wt_pictures.inc"
};
const int kNumWtPictures = sizeof(kWtPictures) / sizeof(kWtPictures[0]);

const float kSampleRate = 44100.0f;
const char *const kVersion = "0.3.1";
const uint64_t kGestureFrames = 15435;   // 0.35 s: trigger sets closer than this are one Q-Link turn
const int kRemovedFx[] = {27};           // Spring Reverb (Surge's fx type number)
const char *kSlotNames[n_fx_slots] = {"A1", "A2", "A3", "A4", "B1", "B2", "B3", "B4",
                                      "S1", "S2", "S3", "S4", "G1", "G2", "G3", "G4"};

std::unordered_map<std::string, int> &keyIndex() {
  static std::unordered_map<std::string, int> m;
  if (m.empty())
    for (int i = 0; i < kNumKeys; ++i) m[kKeys[i].key] = i;
  return m;
}

int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// ---- base64 (the state chunk is text) ---------------------------------------------------------------------------
const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string b64enc(const unsigned char *d, size_t n) {
  std::string o;
  o.reserve((n + 2) / 3 * 4);
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = d[i] << 16 | (i + 1 < n ? d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
    o += kB64[v >> 18 & 63];
    o += kB64[v >> 12 & 63];
    o += i + 1 < n ? kB64[v >> 6 & 63] : '=';
    o += i + 2 < n ? kB64[v & 63] : '=';
  }
  return o;
}

bool b64dec(const char *s, std::vector<unsigned char> &out) {
  int val[256];
  for (int i = 0; i < 256; ++i) val[i] = -1;
  for (int i = 0; i < 64; ++i) val[(unsigned char)kB64[i]] = i;
  uint32_t acc = 0;
  int bits = 0;
  out.clear();
  for (; *s; ++s) {
    if (*s == '=') break;
    int v = val[(unsigned char)*s];
    if (v < 0) return false;
    acc = acc << 6 | v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back((unsigned char)(acc >> bits & 0xff));
    }
  }
  return true;
}

// ---- the instance -----------------------------------------------------------------------------------------------
struct ModSlot {
  long ptag;
  int src, srcScene, index;
};

struct Inst : public SurgeSynthesizer::PluginLayer {
  SurgeSynthesizer *synth = nullptr;
  std::unordered_map<std::string, Parameter *> byName;
  std::vector<int> wtPicOf;             // wt_list index -> picture (1-based; 0: none)

  int osc = 0, lfo = 0, fxPos = 0;      // the selected oscillator, LFO (0-5) and FX slot (display position 0-15)
  int browse = 0;                       // patch browse position in patchOrder
  // the browser page: the open list (positions in patchOrder) or, with inFolders, the tab's folders
  enum { T_FACTORY, T_3RD, T_MPE, T_USER, T_FAV, N_TABS };
  static constexpr int kRows = 14;
  int tab = T_FACTORY, folder = -1, top = 0;   // folder: a category, -1 = the whole tab
  bool inFolders = false;
  std::vector<int> list, folders, folderCount;
  std::vector<std::string> favs;               // paths
  // moving through patches loads them: once the choice has rested for kSettle, the sound fades out, the patch loads and
  // fades in. A move during a load is not lost: the patch it ended on loads next.
  static constexpr int kSettle = 44100 * 35 / 100, kFade = 44100 * 25 / 1000;
  bool wantLoad = false, mustLoad = false;     // mustLoad: LOAD was pressed (also reloads the loaded patch)
  int64_t loadAt = 0;
  float fadeGain = 1.f;
  bool fadingOut = false;
  struct HeldNote { uint8_t ch, note, vel; };
  std::vector<HeldNote> heldInLoad;            // keys pressed while a patch loads: played when it is there
  std::vector<int> patchOrder, wtOrder; // Surge's orderings with the user's own first (the knob reaches them)
  std::string loadedPath, loadedName = "Init";
  // LOAD runs Surge's loadPatch on our own thread. While it runs nothing else touches the synth: render() plays
  // silence, set() and MIDI are dropped and get() answers from textCache (the last answer per key). The wrapper
  // serializes every engine call, so `loading` is only read and written under its lock; the loader thread only sets
  // loadDone. (Surge's own patch-load thread let the host's reads, notes and Q-Links run into the half-loaded patch:
  // a Force crashed on LOAD, 2026-10-13; test/engine_test.cpp testLoadWhileHostReads under ThreadSanitizer.)
  bool loading = false;
  pthread_t loader;
  bool loaderRunning = false;
  int loadId = -1;
  std::atomic<bool> loadDone{false};
  std::unordered_map<std::string, std::string> textCache;
  int modSlot = 0;                      // 0-based; == count: a new routing
  int modNewSrc = ms_lfo1;              // the source a new routing gets
  bool learn = false;
  std::string modMsg;

  float outL[BLOCK_SIZE], outR[BLOCK_SIZE];
  int outPos = BLOCK_SIZE;
  std::vector<float> bufL, bufR;
  sxxl::Limiter lim;

  uint64_t frames = 0;
  unsigned rev = 1;
  int revAgain = 0;                     // blocks until a second display_rev bump (Surge applies type changes later)
  float trigLast[P_COUNT];
  uint64_t trigAt[P_COUNT];
  double ppq = -1, bpm = 120;
  int playing = 0;

  std::string userDir;

  // ---- MPE (src/mpe_port.h): the tablet's pads, an MPE controller or a recorded MIDI track, channels kept ----
  sxxl::MpeQueue mpeq, mpeBack;
  // The tablet's pads press the Force's pads; MPC turns them into notes (its scale, octave and track) and hands them
  // to the plugin on channel 1. The tablet says here which pad went down and how its finger moves; the next note from
  // MPC is that pad's, and plays on a channel of its own so that only it bends.
  struct Pad { bool down = false; int ch = 0, note = -1, known = -1, bend = 8192, slide = 64, press = 0; uint64_t at = 0; } pad[64];
  std::vector<int> waiting;             // pads pressed whose note has not come yet, in order
  int noteCh[128] = {0};                // the channel a note from MPC was put on (0: none)
  bool active_[16][128] = {{false}};    // what sounds on each channel, whoever played it
  int lastCh = 0;
  bool recOut = false;                  // RECORD in the tablet's MPE window: the pads also go to MPC's "MPE Pads" input
  struct SideMap { int target = 0, amount = 75, down = 0; } side[2];   // 0: pressure (left side), 1: slide (right side)
  struct Undo { int sc; bool voice; int dest, src; bool had, wasMuted; float depth; };
  std::vector<Undo> undo;               // what the MAP changed in the patch, so that it is never saved with it
  float vibAmt[16] = {0};               // VIBRATO is made here: Surge has no per-note one without using up an LFO
  double vibPhase = 0;
  bool vibOn = false;
  uint8_t held[16][128] = {{0}};        // notes the tablet holds (let go if it disappears)
  struct Echo { uint8_t b[3]; uint64_t at; };
  std::vector<Echo> echo;               // what the tablet just sent: the same thing coming back through MPC is dropped

  enum { T_PATCH, T_CUTOFF, T_RESO, T_DRIVE, T_DETUNE, T_WAVE, T_FM, T_VIBRATO, T_VOLUME, T_NOISE, T_FENV, T_FEEDBACK,
         T_BALANCE, T_NONE, T_RING, T_RELEASE, T_COUNT, T_OFF = 127 };

  // the parameters a target moves in one scene; only what is really in use in this patch
  void targetParams(int t, int sc, std::vector<Parameter *> &o) {
    auto &S = patch().scene[sc];
    auto on = [&](int k) { return S.osc[k].type.val.i != ot_audioinput && !(&S.mute_o1)[k].val.b; };
    switch (t) {
      case T_CUTOFF: for (auto &f : S.filterunit) if (f.type.val.i) o.push_back(&f.cutoff); break;
      case T_RESO: for (auto &f : S.filterunit) if (f.type.val.i) o.push_back(&f.resonance); break;
      case T_FENV: for (auto &f : S.filterunit) if (f.type.val.i) o.push_back(&f.envmod); break;
      case T_DRIVE: if (S.wsunit.type.val.i) o.push_back(&S.wsunit.drive); break;
      case T_DETUNE:
        for (int k = 0; k < n_oscs; ++k)
          if (on(k)) {
            bool several = false;       // one voice has nothing to detune against
            for (auto &q : S.osc[k].p) several |= q.ctrltype == ct_osccount && q.val.i > 1;
            if (several) for (auto &q : S.osc[k].p) if (q.ctrltype == ct_oscspread || q.ctrltype == ct_oscspread_bipolar) o.push_back(&q);
          }
        break;
      case T_WAVE:
        for (int k = 0; k < n_oscs; ++k) if (on(k)) { auto &q = S.osc[k].p[0]; if (q.ctrltype != ct_none) o.push_back(&q); }
        break;
      case T_FM: if (S.fm_switch.val.i != fm_off) o.push_back(&S.fm_depth); break;
      case T_VOLUME: o.push_back(&S.vca_level); break;
      case T_NOISE: if (!S.mute_noise.val.b) o.push_back(&S.level_noise); break;
      case T_FEEDBACK: if (S.filterblock_configuration.val.i != fc_serial1) o.push_back(&S.feedback); break;
      case T_BALANCE: if (S.filterunit[0].type.val.i && S.filterunit[1].type.val.i) o.push_back(&S.filter_balance); break;
      case T_RING:
        if (!S.mute_ring_12.val.b) o.push_back(&S.level_ring_12);
        if (!S.mute_ring_23.val.b) o.push_back(&S.level_ring_23);
        break;
      case T_RELEASE: o.push_back(&S.adsr[0].r); break;
      default: break;
    }
  }
  bool sceneUsed(int sc) { return patch().scenemode.val.i != sm_single || patch().scene_active.val.i == sc; }
  std::vector<ModulationRouting> &routes(int sc, bool voice) {
    return voice ? patch().scene[sc].modulation_voice : patch().scene[sc].modulation_scene;
  }
  // the patch's own routings of a mapped side rest, and the chosen target gets one; unmap() puts everything back
  void unmap() {
    for (auto it = undo.rbegin(); it != undo.rend(); ++it) {
      auto &v = routes(it->sc, it->voice);
      std::lock_guard<std::recursive_mutex> g(synth->storage.modRoutingMutex);
      for (size_t i = 0; i < v.size(); ++i)
        if (v[i].destination_id == it->dest && v[i].source_id == it->src && v[i].source_index == 0) {
          if (it->had) v[i].depth = it->depth, v[i].muted = it->wasMuted;
          else v.erase(v.begin() + i);
          break;
        }
    }
    undo.clear();
  }
  void map() {
    unmap();
    vibOn = false;
    bool dirty = patch().isDirty;
    for (int s = 0; s < 2; ++s) {
      auto &m = side[s];
      if (m.target == T_PATCH) continue;
      modsources src = s ? ms_timbre : ms_aftertouch;
      bool voice = !isScenelevel(src);
      for (int sc = 0; sc < n_scenes; ++sc) {
        for (bool v : {true, false}) {
          std::lock_guard<std::recursive_mutex> g(synth->storage.modRoutingMutex);
          for (auto &q : routes(sc, v))
            if (q.source_id == src && q.source_index == 0) {
              undo.push_back({sc, v, q.destination_id, src, true, q.muted, q.depth});
              q.muted = true;
            }
        }
        std::vector<Parameter *> ps;
        if (m.target < T_COUNT) targetParams(m.target, sc, ps);
        for (auto *q : ps) {
          if (!synth->isValidModulation(q->id, src)) continue;
          bool had = false;
          for (auto &u : undo) had |= u.sc == sc && u.voice == voice && u.dest == q->param_id_in_scene && u.src == src;
          if (!had) undo.push_back({sc, voice, q->param_id_in_scene, src, false, false, 0.f});
          float d = m.amount / 100.f * reach(m.target) * (m.down ? -1.f : 1.f);
          synth->setModDepth01(q->id, src, sc, 0, d);
          std::lock_guard<std::recursive_mutex> g(synth->storage.modRoutingMutex);
          for (auto &r2 : routes(sc, voice))
            if (r2.destination_id == q->param_id_in_scene && r2.source_id == src && r2.source_index == 0) r2.muted = false;
        }
      }
      if (m.target == T_VIBRATO) vibOn = true;
    }
    patch().isDirty = dirty;
    for (float &v : vibAmt) v = 0;
  }
  static float reach(int t) {           // 100 % on the slider: far enough to hear clearly, not off the end of the scale
    switch (t) {
      case T_CUTOFF: return 0.6f;
      case T_VOLUME: case T_DRIVE: case T_FM: case T_RELEASE: return 0.5f;
      default: return 1.f;
    }
  }
  // which targets this patch has, and its name, for the tablet's MAP menu
  void tellTablet() {
    std::string o = "T ";
    for (int t = 1; t < T_COUNT; ++t) {
      bool ok = t == T_VIBRATO;
      for (int sc = 0; sc < n_scenes && !ok; ++sc) {
        std::vector<Parameter *> ps;
        if (sceneUsed(sc)) targetParams(t, sc, ps);
        for (auto *q : ps) ok |= synth->isValidModulation(q->id, ms_timbre) && synth->isValidModulation(q->id, ms_aftertouch);
      }
      o += ok ? '1' : '0';
    }
    char t[64];
    snprintf(t, sizeof t, " %d %d %d %d %d %d ", side[0].target, side[0].amount, side[0].down, side[1].target, side[1].amount, side[1].down);
    sxxl::MpePort::get().tell(o + t + loadedName + "\n");
  }
  void out(int a, int b, int c, int n = 3) {     // to MPC's "MPE Pads" input, and remembered: it may come straight back
    if (!recOut) return;
    sxxl::MpeEv e{(uint8_t)n, {(uint8_t)a, (uint8_t)b, (uint8_t)c}, true};
    mpeBack.push(e);
    echo.push_back({{e.b[0], e.b[1], e.b[2]}, frames});
  }
  void play3(int a, int b, int c, int n = 3) {
    uint8_t m[3] = {(uint8_t)a, (uint8_t)b, (uint8_t)c};
    follow(m);
    midi(m, n);
    out(a, b, n > 2 ? c : 0, n);
  }
  int freeCh() {
    for (int i = 1; i <= 15; ++i) {
      int c = (lastCh + i - 1) % 15 + 1;
      bool used = false;
      for (bool x : active_[c]) used |= x;
      if (!used) return lastCh = c;
    }
    return lastCh = lastCh % 15 + 1;
  }
  void moved(Pad &p, int kind) {
    if (kind == 0) play3(0xe0 | p.ch, p.bend & 127, p.bend >> 7);
    if (kind == 1) play3(0xb0 | p.ch, 74, p.slide);
    if (kind == 2) play3(0xd0 | p.ch, p.press, 0, 2);
  }
  // a message from MPC (the track): a pad's note goes to its own channel, everything else as ever
  void hostMidi(const uint8_t *m, int n) {
    if (recOut && n > 1 && (m[0] & 0xf0) != 0xf0)   // a track that listens to every input hands our own notes back
      for (size_t i = 0; i < echo.size(); ++i)
        if ((echo[i].b[0] & 0xf0) == (m[0] & 0xf0) && echo[i].b[1] == m[1] && echo[i].b[2] == (n > 2 ? m[2] : 0) && frames - echo[i].at < 1764) {
          echo.erase(echo.begin() + i);
          return;
        }
    if (n >= 3 && !loading && (m[0] & 0xe0) == 0x80) {
      int k = m[1] & 127, v = (m[0] & 0xf0) == 0x90 ? m[2] & 127 : 0;
      if (noteCh[k]) {                  // its note-off, or the same note again
        int c = noteCh[k];
        play3(0x80 | c, k, 0);
        noteCh[k] = 0;
        for (auto &p : pad) if (p.ch == c && p.note == k) { p.ch = 0; if (!p.down && !v) p.known = k; }
        sxxl::MpePort::get().wake();
        if (!v) return;
      }
      if (v && synth->mpeEnabled && !waiting.empty()) {
        while (!waiting.empty() && frames - pad[waiting[0]].at > 44100) waiting.erase(waiting.begin());
        int hit = -1;
        for (size_t i = 0; i < waiting.size() && hit < 0; ++i) if (pad[waiting[i]].known == k) hit = (int)i;
        for (size_t i = 0; i < waiting.size() && hit < 0; ++i) if (pad[waiting[i]].known < 0) hit = (int)i;
        if (hit < 0 && !waiting.empty() && !playing) hit = 0;      // the octave or scale changed (not a sequence's note)
        if (hit >= 0) {
          Pad &p = pad[waiting[hit]];
          waiting.erase(waiting.begin() + hit);
          if (p.ch) play3(0x80 | p.ch, p.note, 0), noteCh[p.note] = 0;
          p.ch = noteCh[k] = freeCh();
          p.note = k;
          for (int i = 0; i < 3; ++i) moved(p, i);
          play3(0x90 | p.ch, k, v);
          sxxl::MpePort::get().wake();
          return;
        }
      }
    }
    midi(m, n);
  }
  void follow(const uint8_t *b) {       // keeps count of what sounds, the bends and the vibrato
    int st = b[0] & 0xf0, c = b[0] & 15;
    if (st == 0x90) active_[c][b[1]] = b[2] > 0;
    if (st == 0x80) active_[c][b[1]] = false;
    if (st == 0xb0 && (b[1] == 120 || b[1] == 123)) memset(active_, 0, sizeof active_);
    if (!vibOn) return;
    for (int s = 0; s < 2; ++s) if (side[s].target == T_VIBRATO) {
      if (s == 1 && st == 0xb0 && b[1] == 74) vibAmt[c] = clampf((b[2] - 64) / 63.f, 0.f, 1.f) * side[s].amount / 100.f;
      if (s == 0 && st == 0xd0) vibAmt[c] = b[1] / 127.f * side[s].amount / 100.f;
    }
  }
  void letGo() {
    for (auto &p : pad) {               // the fingers are gone: their notes end when MPC says so, straight
      p.down = false; p.bend = 8192; p.slide = 64; p.press = 0;
      if (p.ch) for (int i = 0; i < 3; ++i) moved(p, i);
    }
    waiting.clear();
    for (int c = 0; c < 16; ++c)
      for (int k = 0; k < 128; ++k) if (held[c][k]) held[c][k] = 0, synth->releaseNote(c, k, 0);
  }
  void mpeIn() {
    if (mpeq.hangup.exchange(false) || mpeq.lost.exchange(false)) letGo();
    sxxl::MpeEv e;
    bool sent = false;
    while (mpeq.pop(e)) {
      const uint8_t *b = e.b;
      const int st = b[0] & 0xf0, c = b[0] & 15;
      if (b[0] == 0xf0) {               // F0 7D 01 side target amount down F7: the MAP menu
        if (b[1] == 0x7d && b[2] == 1 && b[3] < 2) {
          side[b[3]] = {b[4], clampi(b[5], 0, 100), b[6] ? 1 : 0};
          map(); tellTablet();
        }
        if (b[1] == 0x7d && b[2] == 4) recOut = b[3] != 0;
        if (b[1] == 0x7d && b[2] == 2 && b[3] < 64) {                 // a pad down or up
          Pad &p = pad[b[3]];
          p.down = b[4] != 0;
          if (p.down) p.bend = 8192, p.slide = 64, p.press = 0, p.at = frames, waiting.push_back(b[3]);
        }
        if (b[1] == 0x7d && b[2] == 3 && b[3] < 64 && b[4] < 3) {     // its finger moved
          Pad &p = pad[b[3]];
          if (b[4] == 0) p.bend = b[5] << 7 | b[6];
          else (b[4] == 1 ? p.slide : p.press) = b[6];
          if (p.ch) moved(p, b[4]), sent = true;
        }
        continue;
      }
      if (e.direct) {
        if (st == 0x90 && b[2]) held[c][b[1]] = 1;
        else if (st == 0x80 || st == 0x90) held[c][b[1]] = 0;
      } else {
        bool same = false;
        for (size_t i = 0; i < echo.size(); ++i)
          if (echo[i].b[0] == b[0] && echo[i].b[1] == b[1] && echo[i].b[2] == (e.n > 2 ? b[2] : 0)) { echo.erase(echo.begin() + i); same = true; break; }
        if (same) continue;
      }
      follow(b);
      midi(b, e.n);
    }
    if (sent) sxxl::MpePort::get().wake();
    size_t old = 0;                     // an echo comes back within a few blocks or not at all
    while (old < echo.size() && frames - echo[old].at > 6615) ++old;
    if (old) echo.erase(echo.begin(), echo.begin() + old);
  }
  // Pitch, slide and pressure of the note channels never step: the tablet's come over Wi-Fi in lumps and Surge takes
  // bends as they are, so each value glides to where the finger is. Called before every 32 frames of sound.
  struct Glide { float to[3] = {0, 0, 0}, a[3] = {0, 0, 0}, b[3] = {0, 0, 0}, was[3] = {0, 0, 0}; } gl[16];
  void put(int c, float vib) {
    Glide &g = gl[c];
    float p = clampf(g.b[0] + vib, -8192.f, 8191.f);
    auto &ch = synth->channelState[c];
    if (p != g.was[0]) ch.pitchBend = (int)lroundf(p), g.was[0] = p;
    if (g.b[1] != g.was[1]) ch.timbre = g.was[1] = g.b[1];
    if (g.b[2] != g.was[2]) ch.pressure = g.was[2] = g.b[2];
  }
  void glide() {
    if (!synth->mpeEnabled) return;
    static const float k = 1.f - expf(-(float)BLOCK_SIZE / (0.013f * kSampleRate));
    float s = 0;
    if (vibOn) {
      vibPhase = fmod(vibPhase + 5.5 * BLOCK_SIZE / kSampleRate, 1.0);
      float range = synth->storage.mpePitchBendRange > 0 ? synth->storage.mpePitchBendRange : 48.f;
      s = sinf(6.2831853f * (float)vibPhase) * 8192.f / range;         // up to a semitone each way
    }
    const float near_[3] = {0.5f, 0.0005f, 0.0005f};
    for (int c = 1; c < 16; ++c) {
      Glide &g = gl[c];
      for (int i = 0; i < 3; ++i) {
        g.a[i] += (g.to[i] - g.a[i]) * k;
        g.b[i] += (g.a[i] - g.b[i]) * k;
        if (fabsf(g.to[i] - g.b[i]) < near_[i] && fabsf(g.to[i] - g.a[i]) < near_[i]) g.a[i] = g.b[i] = g.to[i];
      }
      if (vibOn) vibNow[c] += (vibAmt[c] - vibNow[c]) * k;
      put(c, vibOn ? s * vibNow[c] : 0.f);
    }
  }
  float vibNow[16] = {0};
  // a new note starts where its finger is, not on the way there
  void snap(int c) {
    Glide &g = gl[c];
    for (int i = 0; i < 3; ++i) g.a[i] = g.b[i] = g.to[i], g.was[i] = 1e9f;
    vibNow[c] = vibAmt[c];
    put(c, 0.f);
  }

  void surgeParameterUpdated(const SurgeSynthesizer::ID &, float) override {}
  void surgeMacroUpdated(long, float) override {}

  // ---- Surge parameters ----
  SurgePatch &patch() { return synth->storage.getPatch(); }
  int scene() { return clampi(patch().scene_active.val.i, 0, n_scenes - 1); }
  int lfoIndex() { return lfo < 3 ? lfo : lfo + 3; }      // LFO 1-3 = Surge's lfo0-2, S-LFO 1-3 = lfo6-8
  int fxSlot() { return fxslot_order[clampi(fxPos, 0, n_fx_slots - 1)]; }

  Parameter *resolve(const KeyDef &k) {
    char name[96];
    int o = 0;
    for (const char *s = k.pat; *s && o < (int)sizeof(name) - 4; ++s) {
      if (*s == '%' && s[1]) {
        ++s;
        if (*s == 's') o += snprintf(name + o, sizeof(name) - o, "%c", 'a' + scene());
        else if (*s == 'o') o += snprintf(name + o, sizeof(name) - o, "%d", osc + 1);
        else if (*s == 'l') o += snprintf(name + o, sizeof(name) - o, "%d", lfoIndex());
        else if (*s == 'x') o += snprintf(name + o, sizeof(name) - o, "%d", fxSlot() + 1);
      } else {
        name[o++] = *s;
      }
    }
    name[o] = 0;
    auto it = byName.find(name);
    return it == byName.end() ? nullptr : it->second;
  }

  void setInt(Parameter *p, int v) {
    if (p->valtype == vt_bool) {
      synth->setParameter01(synth->idForParameter(p), v ? 1.f : 0.f, false, true);
      return;
    }
    v = clampi(v, p->val_min.i, p->val_max.i);
    synth->setParameter01(synth->idForParameter(p), Parameter::intScaledToFloat(v, p->val_max.i, p->val_min.i), false, true);
  }

  // ---- create ----
  bool init(const char *dataDir) {
    std::string data = dataDir ? dataDir : "";
    // the user folder: "SurgeXXL" next to the folder the plugin's folder is in (<card>/Synths/<plugin>/data)
    std::string up = data;
    for (int i = 0; i < 3 && !up.empty(); ++i) {
      size_t sl = up.find_last_of('/');
      up = sl == std::string::npos ? "" : up.substr(0, sl);
    }
    userDir = (up.empty() ? std::string(".") : up) + "/SurgeXXL";
    surgeXXLUserDataPath() = userDir;
    sxxl::Diag::get().open(userDir);
    sxxl::Diag::get().install();
    sxxl::Diag::get().log("SurgeXXL %s: new instance, data %s", kVersion, data.c_str());
    synth = new SurgeSynthesizer(this, data);
    synth->setSamplerate(kSampleRate);
    synth->time_data.tempo = 120;
    synth->time_data.ppqPos = 0;
    for (auto *p : patch().param_ptr) byName[p->get_storage_name()] = p;
    mapPictures();
    makeOrders();
    readFavs();
    makeList();
    lim.Init();
    for (int i = 0; i < P_COUNT; ++i) trigLast[i] = 0, trigAt[i] = 0;
    echo.reserve(8192);
    mpeq.back = &mpeBack;
    sxxl::MpePort::get().add(&mpeq);
    tellTablet();
    sxxl::Diag::get().log("ready: %d patches, %d wavetables", numPatches(), (int)wtOrder.size());
    return true;
  }

  void mapPictures() {
    auto &st = synth->storage;
    std::string data = st.datapath.generic_string();
    if (!data.empty() && data.back() != '/') data += '/';
    std::unordered_map<std::string, int> pic;
    for (int i = 0; i < kNumWtPictures; ++i) pic[kWtPictures[i]] = i + 1;
    wtPicOf.assign(st.wt_list.size(), 0);
    for (size_t i = 0; i < st.wt_list.size(); ++i) {
      std::string p = st.wt_list[i].path.generic_string();
      if (p.compare(0, data.size(), data) == 0) {
        auto it = pic.find(p.substr(data.size()));
        if (it != pic.end()) wtPicOf[i] = it->second;
      }
    }
  }

  ~Inst() {
    sxxl::MpePort::get().remove(&mpeq);
    if (synth) {
      joinLoader();                             // a load in flight finishes first
      delete synth;
    }
  }

  void bump() { ++rev; revAgain = 3; }

  // ---- patches ----
  void makeOrders() {
    auto &st = synth->storage;
    patchOrder.clear();
    for (int id : st.patchOrdering)
      if (st.patch_list[id].category >= st.firstUserCategory) patchOrder.push_back(id);
    for (int id : st.patchOrdering)
      if (st.patch_list[id].category < st.firstUserCategory) patchOrder.push_back(id);
    // folder by folder (Surge's ordering is by name over everything, so a folder's patches were scattered)
    auto low = [](std::string t) { for (char &c : t) c = (char)tolower((unsigned char)c); return t; };
    std::vector<std::string> cat(st.patch_category.size());
    for (size_t c = 0; c < cat.size(); ++c) cat[c] = low(st.patch_category[c].name);
    std::stable_sort(patchOrder.begin(), patchOrder.end(), [&](int a, int b) {
      int ca = st.patch_list[a].category, cb = st.patch_list[b].category, ga = group(ca), gb = group(cb);
      if (ga != gb) return ga < gb;
      return ca != cb && cat[ca] != cat[cb] ? cat[ca] < cat[cb] : ca < cb;
    });
    wtOrder.clear();
    for (int id : st.wtOrdering)
      if (st.wt_list[id].category >= st.firstUserWTCategory) wtOrder.push_back(id);
    for (int id : st.wtOrdering)
      if (st.wt_list[id].category < st.firstUserWTCategory) wtOrder.push_back(id);
  }
  int numPatches() { return (int)patchOrder.size(); }
  int patchAt(int pos) {
    auto &o = patchOrder;
    if (o.empty()) return -1;
    return o[clampi(pos, 0, (int)o.size() - 1)];
  }
  std::string categoryName(int cat) {
    auto &st = synth->storage;
    if (cat < 0 || cat >= (int)st.patch_category.size()) return "";
    const char *root = cat >= st.firstUserCategory ? "USER" : (cat >= st.firstThirdPartyCategory ? "3RD PARTY" : "FACTORY");
    return std::string(root) + "  " + st.patch_category[cat].name;
  }
  int group(int cat) {                  // 0 user, 1 factory, 2 third party
    auto &st = synth->storage;
    return cat >= st.firstUserCategory ? 0 : (cat >= st.firstThirdPartyCategory ? 2 : 1);
  }
  bool isMpe(int cat) { return synth->storage.patch_category[cat].name.find("MPE") != std::string::npos; }
  bool isFav(int id) {
    return id >= 0 && std::find(favs.begin(), favs.end(), synth->storage.patch_list[id].path.generic_string()) != favs.end();
  }
  bool inTab(int id, int t) {
    int c = synth->storage.patch_list[id].category;
    switch (t) {
      case T_FACTORY: return group(c) == 1;
      case T_3RD: return group(c) == 2;
      case T_MPE: return isMpe(c);
      case T_USER: return group(c) == 0;
      default: return isFav(id);
    }
  }
  std::string favFile() { return (fs::path(userDir) / "favourites.txt").generic_string(); }
  void readFavs() {
    favs.clear();
    if (FILE *f = fopen(favFile().c_str(), "r")) {
      char b[1024];
      while (fgets(b, sizeof b, f)) {
        size_t n = strcspn(b, "\r\n");
        b[n] = 0;
        if (n) favs.push_back(b);
      }
      fclose(f);
    }
  }
  void setFav(bool on) {
    int id = patchAt(browse);
    if (id < 0 || on == isFav(id)) return;
    std::string p = synth->storage.patch_list[id].path.generic_string();
    if (on) favs.push_back(p);
    else favs.erase(std::remove(favs.begin(), favs.end(), p), favs.end());
    if (FILE *f = fopen(favFile().c_str(), "w")) {
      for (auto &q : favs) fprintf(f, "%s\n", q.c_str());
      fclose(f);
    }
    if (tab == T_FAV) makeList();
    bump();
  }
  void makeList() {
    auto &st = synth->storage;
    list.clear();
    folders.clear();
    folderCount.clear();
    for (int pos = 0; pos < numPatches(); ++pos) {
      int id = patchOrder[pos];
      if (!inTab(id, tab)) continue;
      int c = st.patch_list[id].category;
      if (folders.empty() || folders.back() != c) folders.push_back(c), folderCount.push_back(0);
      ++folderCount.back();
      if (folder < 0 || c == folder) list.push_back(pos);
    }
    int sel = selRow();
    top = sel >= 0 ? sel / kRows * kRows : 0;
  }
  int listLen() { return inFolders ? (int)folders.size() + 1 : (int)list.size(); }   // folders: ALL first
  int selRow() {                        // the chosen patch's (or folder's) place in what the rows show, -1: not there
    if (inFolders) {
      for (size_t i = 0; i < folders.size(); ++i)
        if (folders[i] == folder) return (int)i + 1;
      return 0;
    }
    auto it = std::lower_bound(list.begin(), list.end(), browse);
    return it != list.end() && *it == browse ? (int)(it - list.begin()) : -1;
  }
  void showSel() {
    int s = selRow();
    if (s < 0) return;
    if (s < top || s >= top + kRows) top = s / kRows * kRows;
  }
  // every way of moving through patches ends here
  void choose(int pos) {
    pos = clampi(pos, 0, std::max(0, numPatches() - 1));
    bool moved = pos != browse;
    browse = pos;
    if (selRow() < 0 && !inFolders) {   // outside the open list (the Q-Link, a restored project): open its own tab
      int id = patchAt(browse);
      if (id >= 0) {
        int g = group(synth->storage.patch_list[id].category);
        tab = g == 0 ? T_USER : (g == 1 ? T_FACTORY : T_3RD);
        folder = -1;
        makeList();
      }
    }
    showSel();
    if (moved) wantLoad = true, loadAt = (int64_t)frames + kSettle;
    bump();
  }
  void step(int d) {
    if (inFolders) {
      int s = clampi(selRow() + d, 0, (int)folders.size());
      folder = s == 0 ? -1 : folders[s - 1];
      showSel();
      bump();
      return;
    }
    if (list.empty()) return;
    int s = selRow();
    choose(list[s < 0 ? 0 : clampi(s + d, 0, (int)list.size() - 1)]);
  }
  void openTab(int t) {
    tab = clampi(t, 0, N_TABS - 1);
    folder = -1;
    inFolders = false;
    makeList();
    bump();
  }
  void page(int d) {
    int n = listLen(), t = top + d * kRows;
    if (t >= 0 && t < n) top = t;
    bump();
  }
  void nextLetter() {                   // on to the first patch with the next first letter, round at the end
    if (inFolders || list.empty()) return;
    auto L = [&](int i) { return toupper((unsigned char)synth->storage.patch_list[patchAt(list[i])].name.c_str()[0]); };
    int n = (int)list.size(), s = std::max(0, selRow()), c = L(s);
    for (int k = 1; k < n; ++k)
      if (L((s + k) % n) != c) return choose(list[(s + k) % n]);
  }
  void loadInit() {
    auto &st = synth->storage;
    for (const char *want : {"Init Saw", "Init", "Init Sine"})
      for (int pos = 0; pos < numPatches(); ++pos)
        if (group(st.patch_list[patchAt(pos)].category) == 1 && st.patch_list[patchAt(pos)].name == want) {
          choose(pos);
          wantLoad = true, loadAt = (int64_t)frames;
          return;
        }
  }
  void rowSet(int r, float v) {
    if (v > 0.001f && v < 0.999f) {     // the data wheel on a row: move the choice
      if (v == 0.5f) return;
      step(v > 0.5f ? 1 : -1);
      return;
    }
    int i = top + r;
    if (i >= listLen()) return;
    if (inFolders) {
      folder = i == 0 ? -1 : folders[i - 1];
      inFolders = false;
      makeList();
      if (selRow() < 0) top = 0;
      bump();
    } else
      choose(list[i]);
  }
  std::string rowText(int r) {
    int i = top + r;
    if (i >= listLen()) return " ";
    auto &st = synth->storage;
    char t[24];
    if (inFolders) {
      int n = 0;
      if (i == 0)
        for (int c : folderCount) n += c;
      else
        n = folderCount[i - 1];
      snprintf(t, sizeof t, "  (%d)", n);
      return (i == 0 ? std::string("All") : st.patch_category[folders[i - 1]].name) + t;
    }
    snprintf(t, sizeof t, "%03d  ", i + 1);
    return t + st.patch_list[patchAt(list[i])].name;
  }
  // from render(): a rested choice fades the sound out, loads, and fades in
  void autoLoad() {
    if (!wantLoad || (int64_t)frames < loadAt) return;
    int id = patchAt(browse);
    if (id < 0 || (!mustLoad && synth->storage.patch_list[id].path.generic_string() == loadedPath)) {
      wantLoad = false;                 // back on the loaded one: nothing to do
      fadingOut = false;
      return;
    }
    fadingOut = true;
    if (fadeGain > 0.f) return;
    loadBrowsed();
  }
  void loadBrowsed() {
    int id = patchAt(browse);
    if (id < 0 || loading) return;
    wantLoad = mustLoad = false;
    fadingOut = false;
    fadeGain = 0.f;
    heldInLoad.clear();
    sxxl::MpePort::get().use(&mpeq);           // the pads play the SurgeXXL a patch was last loaded in
    undo.clear();                              // the patch the MAP was put on is replaced
    loadedPath = synth->storage.patch_list[id].path.generic_string();
    loadedName = synth->storage.patch_list[id].name;
    joinLoader();
    loading = true;
    loadDone = false;
    loadId = id;
    sxxl::Diag::get().log("LOAD %d: %s", id, loadedPath.c_str());
    // our own thread with a known 8 MB stack (a host may run with a small default) and its own signal stack
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 8 * 1024 * 1024);
    loaderRunning = pthread_create(&loader, &at, loaderMain, this) == 0;
    pthread_attr_destroy(&at);
    if (!loaderRunning) {
      sxxl::Diag::get().log("LOAD: no thread, loading in place");
      loaderBody();
    }
    bump();
  }
  static void *loaderMain(void *self) {
    sxxl::Diag::altStack();
    ((Inst *)self)->loaderBody();
    return nullptr;
  }
  void loaderBody() {
    auto t0 = std::chrono::steady_clock::now();
    try {
      synth->stopSound();
      synth->loadPatch(loadId);
      synth->storage.getPatch().isDirty = false;
    } catch (const std::exception &e) {
      sxxl::Diag::get().log("LOAD %d: exception %s", loadId, e.what());
    } catch (...) {
      sxxl::Diag::get().log("LOAD %d: unknown exception", loadId);
    }
    long ms = (long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    sxxl::Diag::get().log("LOAD %d: done in %ld ms", loadId, ms);
    loadDone = true;
  }
  void joinLoader() {
    if (loaderRunning) pthread_join(loader, nullptr), loaderRunning = false;
  }
  // called under the wrapper's lock: a finished load hands the synth back
  void finishLoad(bool wait) {
    if (!loading || !(wait || loadDone)) return;
    joinLoader();
    synth->patchChanged = false;
    afterPatchLoad();
    for (auto &h : heldInLoad) synth->playNote(h.ch, h.note, h.vel, 0);
    heldInLoad.clear();
  }
  void stepCategory(int dir) {
    int n = numPatches();
    if (n <= 0) return;
    auto &pl = synth->storage.patch_list;
    int cur = pl[patchAt(browse)].category, pos = browse;
    if (dir > 0) {
      while (pos < n - 1 && pl[patchAt(pos)].category == cur) ++pos;
    } else {
      while (pos > 0 && pl[patchAt(pos)].category == cur) --pos;       // into the category before
      int c = pl[patchAt(pos)].category;
      while (pos > 0 && pl[patchAt(pos - 1)].category == c) --pos;     // its first patch
    }
    folder = -1;
    inFolders = false;
    choose(pos);
  }
  void savePatch() {
    fs::path dir = fs::path(userDir) / "Patches" / "SurgeXXL";
    std::error_code ec;
    fs::create_directories(dir, ec);
    int n = 1;
    // "<the loaded patch> - SurgeXXL NNN"
    std::string base = loadedName;
    if (size_t at = base.rfind(" - SurgeXXL "); at != std::string::npos) base.resize(at);
    for (char &c : base)
      if (strchr("/\\:*?\"<>|", c)) c = '-';
    std::string name;
    for (; n < 1000; ++n) {
      char num[16];
      snprintf(num, sizeof num, "%03d", n);
      name = base + " - SurgeXXL " + num;
      if (!fs::exists(dir / (name + ".fxp"), ec)) break;
    }
    patch().name = name;
    patch().category = "SurgeXXL";
    fs::path file = dir / (name + ".fxp");
    unmap();                                // the tablet's MAP is not part of the patch
    synth->savePatchToPath(file, false);
    map();   // no patch database (its rescan would parse every patch on the Force)
    synth->storage.refresh_patchlist();
    makeOrders();
    loadedPath = file.generic_string();
    loadedName = name;
    // browse to it in the refreshed list
    auto &st = synth->storage;
    for (int pos = 0; pos < numPatches(); ++pos)
      if (st.patch_list[patchAt(pos)].path.generic_string() == loadedPath) browse = pos;
    wantLoad = false;
    tab = T_USER, folder = -1, inFolders = false;
    makeList();
    bump();
  }

  int removedFx = 0;                    // FX slots the last load turned off (removed types; the offline test counts them)

  void afterPatchLoad() {
    loading = false;
    // removed FX types: their slots off
    removedFx = 0;
    for (int s = 0; s < n_fx_slots; ++s) {
      int t = patch().fx[s].type.val.i;
      for (int r : kRemovedFx)
        if (t == r) setInt(&patch().fx[s].type, fxt_off), ++removedFx;
    }
    modSlot = 0;
    learn = false;
    undo.clear();
    map();
    tellTablet();
    bump();
  }

  // ---- wavetables ----
  OscillatorStorage &oscData() { return patch().scene[scene()].osc[osc]; }
  int wtCurrent() {
    auto &w = oscData().wt;
    if (w.queue_id >= 0) return w.queue_id;
    auto &list = synth->storage.wt_list;
    if (w.current_id >= 0 && w.current_id < (int)list.size()) return w.current_id;   // (Surge sets it by name on a load)
    const std::string &name = oscData().wavetable_display_name;
    for (size_t i = 0; i < list.size(); ++i)
      if (list[i].name == name) return (int)i;
    return -1;
  }
  int wtPos() {
    int id = wtCurrent();
    auto &o = wtOrder;
    for (size_t i = 0; i < o.size(); ++i)
      if (o[i] == id) return (int)i;
    return 0;
  }
  bool oscUsesWt() {
    int t = oscData().type.val.i;
    return t == ot_wavetable || t == ot_window;
  }
  void wtSelectPos(int pos) {
    auto &o = wtOrder;
    if (o.empty()) return;          // any oscillator keeps a table (Surge loads it whatever the type); it sounds once
                                    // the type is Wavetable or Window
    oscData().wt.queue_id = o[clampi(pos, 0, (int)o.size() - 1)];
    bump();
  }
  void wtStepFolder(int dir) {
    auto &st = synth->storage;
    auto &o = wtOrder;
    if (o.empty()) return;
    int pos = wtPos(), n = (int)o.size();
    int cur = st.wt_list[o[pos]].category;
    if (dir > 0) {
      while (pos < n - 1 && st.wt_list[o[pos]].category == cur) ++pos;
    } else {
      while (pos > 0 && st.wt_list[o[pos]].category == cur) --pos;
      int c = st.wt_list[o[pos]].category;
      while (pos > 0 && st.wt_list[o[pos - 1]].category == c) --pos;
    }
    wtSelectPos(pos);
  }
  std::string wtFolder() {
    auto &st = synth->storage;
    int id = wtCurrent();
    if (id < 0 || id >= (int)st.wt_list.size()) return "";
    int c = st.wt_list[id].category;
    if (c < 0 || c >= (int)st.wt_category.size()) return "";
    const char *root = c >= st.firstUserWTCategory ? "USER" : (c >= st.firstThirdPartyWTCategory ? "3RD PARTY" : "FACTORY");
    return std::string(root) + "  " + st.wt_category[c].name;
  }
  void wtRescan() {
    int id = wtCurrent();
    std::string keep = id >= 0 && id < (int)synth->storage.wt_list.size()
                           ? synth->storage.wt_list[id].path.generic_string() : "";
    synth->storage.refresh_wtlist();
    mapPictures();
    makeOrders();
    // the oscillators keep their tables; the list positions moved, so re-find each current id by its file
    (void)keep;
    bump();
  }

  // ---- modulation ----
  std::vector<ModSlot> modSlots() {
    std::vector<ModSlot> out;
    int sc = scene();
    auto &P = patch();
    for (auto *list : {&P.scene[sc].modulation_voice, &P.scene[sc].modulation_scene})
      for (auto &r : *list) out.push_back({(long)(P.scene_start[sc] + r.destination_id), r.source_id, sc, r.source_index});
    for (auto &r : P.modulation_global)
      if (r.source_scene < 0 || r.source_scene == sc) out.push_back({(long)r.destination_id, r.source_id, r.source_scene < 0 ? sc : r.source_scene, r.source_index});
    return out;
  }
  bool currentMod(ModSlot &m) {
    auto v = modSlots();
    if (modSlot < 0 || modSlot >= (int)v.size()) return false;
    m = v[modSlot];
    return true;
  }
  std::string paramName(long ptag) {
    if (ptag < 0 || ptag >= (long)patch().param_ptr.size()) return "";
    return patch().param_ptr[ptag]->get_full_name();
  }
  void learnTarget(Parameter *p) {
    learn = false;
    ModSlot m;
    int src = currentMod(m) ? m.src : modNewSrc;
    int idx = currentMod(m) ? m.index : 0;
    if (!synth->isValidModulation(p->id, (modsources)src)) {
      modMsg = std::string(modsource_names[src]) + " can't modulate " + p->get_full_name();
      bump();
      return;
    }
    float depth = 0.25f;
    if (currentMod(m)) {          // re-target the routing: its depth moves to the new target
      depth = synth->getModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index);
      synth->clearModulation(m.ptag, (modsources)m.src, m.srcScene, m.index, true);
    }
    synth->setModDepth01(p->id, (modsources)src, scene(), idx, depth);
    auto v = modSlots();
    for (size_t i = 0; i < v.size(); ++i)
      if (v[i].ptag == p->id && v[i].src == src) modSlot = (int)i;
    modMsg = "";
    bump();
  }

  // ---- triggers ----
  static bool isTrigger(int i) {
    switch (i) {
      case P_WT_PREV: case P_WT_NEXT: case P_WT_CAT_PREV: case P_WT_CAT_NEXT: case P_WT_RESCAN:
      case P_PATCH_PREV: case P_PATCH_NEXT: case P_CAT_PREV: case P_CAT_NEXT: case P_PATCH_LOAD: case P_PATCH_SAVE:
      case P_PANIC: case P_MOD_LEARN: case P_MOD_CLEAR:
      case P_PB_FOLDERS: case P_PB_UP: case P_PB_DOWN: case P_PB_LETTER: case P_PB_INIT:
        return true;
      default:
        return false;
    }
  }

  bool fires(int i, float v) {
    bool fire = v >= 0.5f && (trigLast[i] < 0.5f || frames - trigAt[i] > kGestureFrames);
    trigLast[i] = v;
    if (fire) trigAt[i] = frames;
    return fire;
  }

  void action(int i) {
    switch (i) {
      case P_WT_PREV: wtSelectPos(wtPos() - 1); break;
      case P_WT_NEXT: wtSelectPos(wtPos() + 1); break;
      case P_WT_CAT_PREV: wtStepFolder(-1); break;
      case P_WT_CAT_NEXT: wtStepFolder(1); break;
      case P_WT_RESCAN: wtRescan(); break;
      case P_PATCH_PREV: step(-1); break;
      case P_PATCH_NEXT: step(1); break;
      case P_CAT_PREV: stepCategory(-1); break;
      case P_CAT_NEXT: stepCategory(1); break;
      case P_PATCH_LOAD: if (!loading) wantLoad = mustLoad = true, loadAt = (int64_t)frames; bump(); break;
      case P_PATCH_SAVE: savePatch(); break;
      case P_PB_FOLDERS: inFolders = !inFolders; top = 0; showSel(); bump(); break;
      case P_PB_UP: page(-1); break;
      case P_PB_DOWN: page(1); break;
      case P_PB_LETTER: nextLetter(); break;
      case P_PB_INIT: loadInit(); break;
      case P_PANIC: synth->allNotesOff(); break;
      case P_MOD_LEARN: learn = !learn; modMsg = learn ? "Touch a control to modulate" : ""; bump(); break;
      case P_MOD_CLEAR: {
        ModSlot m;
        if (currentMod(m)) synth->clearModulation(m.ptag, (modsources)m.src, m.srcScene, m.index, true);
        bump();
        break;
      }
      default: break;
    }
  }

  // the browser's own keys: they work during a load too, so no step of a turn is lost
  static bool browserKey(const char *k) {
    static const char *const kTheirs[] = {"patch_prev", "patch_next", "cat_prev", "cat_next", "patch", "patch_display", "patch_browse", "patch_cat"};
    if (!strncmp(k, "pb_", 3)) return true;
    for (auto *t : kTheirs)
      if (!strcmp(k, t)) return true;
    return false;
  }

  // ---- set ----
  void set(const char *key, const char *val) {
    if (!strcmp(key, "state")) {
      finishLoad(true);
      sxxl::Diag::get().log("state: restoring %d bytes", (int)strlen(val));
      setState(val);
      sxxl::Diag::get().log("state: restored (%s)", loadedName.c_str());
      return;
    }
    if (!strcmp(key, "test_crash") && getenv("SXXL_TEST_CRASH")) {   // the offline test of the crash log only
      volatile int *z = nullptr;
      *z = 1;
    }
    finishLoad(false);
    if (loading && !browserKey(key)) return;   // the load owns the synth; the browser only reads the patch list (a Q-Link moved meanwhile is dropped)
    if (!strcmp(key, "lfo_bpm")) return;
    auto it = keyIndex().find(key);
    if (it == keyIndex().end()) return;
    int i = it->second;
    const KeyDef &k = kKeys[i];
    float v = (float)atof(val);
    if (k.bind != B_ENGINE) {
      Parameter *p = resolve(k);
      if (!p) return;
      if (learn && i != P_SCENE) {
        learnTarget(p);
      }
      switch (k.bind) {
        case B_CONT: synth->setParameter01(synth->idForParameter(p), clampf(v, 0.f, 1.f), false, false); break;
        case B_INT: {
          int idx = clampi((int)lroundf(v), 0, k.nvals - 1);
          setInt(p, k.vals[idx]);
          break;
        }
        case B_BOOL: setInt(p, v >= 0.5f); break;
        case B_INTR: setInt(p, (int)lroundf(v)); break;
        default: break;
      }
      if (k.bind != B_CONT || p->valtype == vt_int) map(), tellTablet();   // another filter or oscillator type: the MAP follows
      if (k.bind != B_CONT) bump();     // types, modes and the scene change what the pages show
      return;
    }
    switch (i) {
      case P_OSC_SEL: osc = clampi((int)lroundf(v), 0, n_oscs - 1); bump(); break;
      case P_LFO_SEL: lfo = clampi((int)lroundf(v), 0, 5); bump(); break;
      case P_FX_SEL: fxPos = clampi((int)lroundf(v), 0, n_fx_slots - 1); bump(); break;
      case P_WT: wtSelectPos((int)lroundf(v)); break;
      case P_PATCH: choose((int)lroundf(v)); break;
      case P_PB_TAB: openTab((int)lroundf(v)); break;
      case P_PB_FAV: setFav(v >= 0.5f); break;
      case P_PB_SEL: break;
      case P_FX_ON: {
        int bit = 1 << fxSlot();
        int d = patch().fx_disable.val.i;
        patch().fx_disable.val.i = v >= 0.5f ? (d & ~bit) : (d | bit);
        bump();
        break;
      }
      case P_SEQ_START: patch().stepsequences[scene()][lfoIndex()].loop_start = clampi((int)lroundf(v), 1, 16) - 1; break;
      case P_SEQ_END: patch().stepsequences[scene()][lfoIndex()].loop_end = clampi((int)lroundf(v), 1, 16) - 1; break;
      case P_MOD_SLOT: modSlot = clampi((int)lroundf(v), 1, 64) - 1; modSlot = std::min(modSlot, (int)modSlots().size()); bump(); break;
      case P_MOD_SRC: {
        int src = clampi((int)lroundf(v), 0, n_modsources - 2) + 1;
        ModSlot m;
        if (currentMod(m) && src != m.src) {          // re-route the slot from the new source
          if (synth->isValidModulation(m.ptag, (modsources)src)) {
            float d = synth->getModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index);
            synth->clearModulation(m.ptag, (modsources)m.src, m.srcScene, m.index, true);
            synth->setModDepth01(m.ptag, (modsources)src, scene(), 0, d);
            auto vv = modSlots();
            for (size_t j = 0; j < vv.size(); ++j)
              if (vv[j].ptag == m.ptag && vv[j].src == src) modSlot = (int)j;
          } else {
            modMsg = std::string(modsource_names[src]) + " can't modulate " + paramName(m.ptag);
          }
        } else {
          modNewSrc = src;
        }
        bump();
        break;
      }
      case P_MOD_DEPTH: {
        ModSlot m;
        if (currentMod(m)) synth->setModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index, clampf(v, -1.f, 1.f));
        break;
      }
      default:
        if (i >= P_SEQ_1 && i <= P_SEQ_16) {
          patch().stepsequences[scene()][lfoIndex()].steps[i - P_SEQ_1] = clampf(v, -1.f, 1.f);
        } else if (i >= P_MACRO_1 && i <= P_MACRO_8) {
          synth->setMacroParameter01(i - P_MACRO_1, clampf(v, 0.f, 1.f));
        } else if (i >= P_PB_ROW_1 && i <= P_PB_ROW_14) {
          rowSet(i - P_PB_ROW_1, v);
        } else if (isTrigger(i) && fires(i, v)) {
          action(i);
        }
        break;
    }
  }

  // ---- get ----
  int put(char *buf, int len, const std::string &s) { return snprintf(buf, len, "%s", s.c_str()) > 0 ? (int)strlen(buf) : 1; }

  // Surge's "1234.56 Hz", "+7.20 semitones": three figures and a short unit, so a value fits under its knob in big type
  static std::string shortValue(const char *t) {
    char *e = nullptr;
    double v = strtod(t, &e);
    if (!strcmp(t, "Quadratic")) return "Quad";
    if (e == t || (*e && *e != ' ' && *e != '%')) return t;
    std::string unit(e);
    if (size_t b = unit.find(" ("); b != std::string::npos) unit.resize(b);
    while (!unit.empty() && unit[0] == ' ') unit.erase(0, 1);
    if (unit.size() > 1 && isdigit((unsigned char)unit[0])) return t;
    static const char *const kUnits[][2] = {{"semitones", "st"}, {"semitone", "st"}, {"cents", "ct"}, {"octaves", "oct"}, {"octave", "oct"},
                                            {"voices", ""}, {"voice", ""}, {"keys", ""}, {"notes", ""}};
    for (auto &u : kUnits)
      if (unit == u[0]) unit = u[1];
    if (unit == "Hz" && fabs(v) >= 1000) v /= 1000, unit = "kHz";
    if (unit == "ms" && fabs(v) >= 1000) v /= 1000, unit = "s";
    if (unit == "s" && fabs(v) < 1 && v != 0) v *= 1000, unit = "ms";
    double a = fabs(v);
    char n[32];
    snprintf(n, sizeof n, t[0] == '+' ? "%+.*f" : "%.*f", a >= 99.95 ? 0 : (a >= 9.995 ? 1 : 2), v);
    if (strchr(n, '.')) {
      size_t k = strlen(n);
      while (n[k - 1] == '0') n[--k] = 0;
      if (n[k - 1] == '.') n[--k] = 0;
    }
    if (!strcmp(n, "-0") || !strcmp(n, "+0")) strcpy(n, "0");
    return unit.empty() ? std::string(n) : std::string(n) + " " + unit;
  }

  int get(const char *key, char *buf, int len) {
    if (len <= 0) return 0;
    buf[0] = 0;
    if (!strcmp(key, "display_rev")) return snprintf(buf, len, "%u", rev);
    if (!strcmp(key, "state")) return getState(buf, len);
    finishLoad(false);
    if (loading && !browserKey(key)) {         // the last answers, until the load is done
      if (!strncmp(key, "patch_name", 10)) return put(buf, len, "Loading...");
      auto c = textCache.find(key);
      return c == textCache.end() ? 0 : put(buf, len, c->second);
    }
    int n = getNow(key, buf, len);
    if (n > 0) textCache[key].assign(buf);
    return n;
  }
  int getNow(const char *key, char *buf, int len) {
    if (!strcmp(key, "state")) return getState(buf, len);
    if (!strcmp(key, "test_removed_fx")) return snprintf(buf, len, "%d", removedFx);
    if (!strcmp(key, "test_bend1")) return snprintf(buf, len, "%d %.4f %.4f", synth->channelState[1].pitchBend, synth->channelState[1].timbre, synth->channelState[1].pressure);
    if (!strcmp(key, "test_user_dir")) return put(buf, len, userDir);
    if (!strcmp(key, "test_num_patches")) return snprintf(buf, len, "%d", numPatches());
    if (!strcmp(key, "test_num_wt")) return snprintf(buf, len, "%d", (int)wtOrder.size());
    std::string k(key);
    bool disp = false;
    if (k.size() > 8 && k.compare(k.size() - 8, 8, "_display") == 0) {
      disp = true;
      k.resize(k.size() - 8);
    }
    auto it = keyIndex().find(k);
    if (it == keyIndex().end()) return 0;
    int i = it->second;
    const KeyDef &kd = kKeys[i];
    if (kd.bind != B_ENGINE) {
      Parameter *p = resolve(kd);
      if (!p) return 0;
      if (disp) {
        if (p->ctrltype == ct_none) return put(buf, len, " ");
        char t[256];
        synth->getParameterDisplay(synth->idForParameter(p), t);
        return put(buf, len, shortValue(t));
      }
      switch (kd.bind) {
        case B_CONT: return snprintf(buf, len, "%.6f", p->get_value_f01());
        case B_INT: {
          int best = 0;
          for (int j = 0; j < kd.nvals; ++j)
            if (kd.vals[j] == p->val.i) best = j;
          return snprintf(buf, len, "%d", best);
        }
        case B_BOOL: return snprintf(buf, len, "%d", p->val.b ? 1 : 0);
        case B_INTR: return snprintf(buf, len, "%d", clampi(p->val.i, (int)kd.lo, (int)kd.hi));
        default: return 0;
      }
    }
    auto &st = synth->storage;
    switch (i) {
      case P_OSC_SEL: return snprintf(buf, len, "%d", osc);
      case P_LFO_SEL: return snprintf(buf, len, "%d", lfo);
      case P_FX_SEL: return snprintf(buf, len, "%d", fxPos);
      case P_WT:
        if (disp) return put(buf, len, oscData().wavetable_display_name);
        return snprintf(buf, len, "%d", wtPos());
      case P_WT_NAME: return put(buf, len, oscData().wavetable_display_name);
      case P_WT_FOLDER: return put(buf, len, wtFolder() + (oscUsesWt() ? "" : "   (osc type: no wavetable)"));
      case P_WT_PIC: {
        int id = wtCurrent();
        int pic = id >= 0 && id < (int)wtPicOf.size() ? wtPicOf[id] : 0;
        if (disp) return snprintf(buf, len, "%d", pic);
        return snprintf(buf, len, "%d", pic);
      }
      case P_FX_ON: return snprintf(buf, len, "%d", (patch().fx_disable.val.i >> fxSlot() & 1) ? 0 : 1);
      case P_SEQ_START: return snprintf(buf, len, "%d", patch().stepsequences[scene()][lfoIndex()].loop_start + 1);
      case P_SEQ_END: return snprintf(buf, len, "%d", patch().stepsequences[scene()][lfoIndex()].loop_end + 1);
      case P_MOD_SLOT: {
        int n = (int)modSlots().size();
        if (disp) {
          char t[48];
          if (modSlot >= n) snprintf(t, sizeof t, "NEW (%d used)", n);
          else snprintf(t, sizeof t, "%d / %d", modSlot + 1, n);
          return put(buf, len, t);
        }
        return snprintf(buf, len, "%d", modSlot + 1);
      }
      case P_MOD_SRC: {
        ModSlot m;
        int src = currentMod(m) ? m.src : modNewSrc;
        return snprintf(buf, len, "%d", clampi(src - 1, 0, n_modsources - 2));
      }
      case P_MOD_DEPTH: {
        ModSlot m;
        float d = currentMod(m) ? synth->getModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index) : 0.f;
        if (disp) {
          char t[32];
          snprintf(t, sizeof t, "%+.0f %%", d * 100.f);
          return put(buf, len, t);
        }
        return snprintf(buf, len, "%.6f", d);
      }
      case P_MOD_TARGET: {
        ModSlot m;
        if (learn) return put(buf, len, "LEARN: touch a control");
        return put(buf, len, currentMod(m) ? paramName(m.ptag) : std::string("(none: LEARN a target)"));
      }
      case P_MOD_INFO: return put(buf, len, modMsg);
      case P_PATCH: {
        if (disp) {
          int id = patchAt(browse);
          return put(buf, len, id >= 0 ? st.patch_list[id].name : std::string("-"));
        }
        return snprintf(buf, len, "%d", browse);
      }
      case P_PB_TAB: return snprintf(buf, len, "%d", tab);
      case P_PB_FAV: return snprintf(buf, len, "%d", isFav(patchAt(browse)) ? 1 : 0);
      case P_PB_SEL: {
        int r = selRow() - top;
        return snprintf(buf, len, "%d", selRow() >= 0 && r >= 0 && r < kRows ? r + 1 : 0);
      }
      case P_PB_WHERE: {
        static const char *kTab[] = {"Factory", "3rd Party", "MPE", "User", "Favourites"};
        if (inFolders) return put(buf, len, std::string(kTab[tab]) + ": pick a folder");
        return put(buf, len, std::string(kTab[tab]) + ": " + (folder < 0 ? std::string("all folders") : st.patch_category[folder].name));
      }
      case P_PB_COUNT: {
        int r = inFolders ? -1 : selRow();
        return r < 0 ? snprintf(buf, len, "- / %d", (int)list.size()) : snprintf(buf, len, "%d / %d", r + 1, (int)list.size());
      }
      case P_PATCH_NAME: return put(buf, len, loading || mustLoad ? "Loading..." : loadedName);
      case P_PATCH_BROWSE: {
        int id = patchAt(browse);
        return put(buf, len, id >= 0 ? st.patch_list[id].name : std::string("-"));
      }
      case P_PATCH_CAT: {
        int id = patchAt(browse);
        return put(buf, len, id >= 0 ? categoryName(st.patch_list[id].category) : std::string(""));
      }
      default:
        if (i >= P_SEQ_1 && i <= P_SEQ_16) {
          float s = patch().stepsequences[scene()][lfoIndex()].steps[i - P_SEQ_1];
          if (disp) return snprintf(buf, len, "%+.2f", s);
          return snprintf(buf, len, "%.6f", s);
        }
        if (i >= P_MACRO_1 && i <= P_MACRO_8) {
          float m = synth->getMacroParameterTarget01(i - P_MACRO_1);   // where it is going (Surge smooths macros)
          if (disp) return snprintf(buf, len, "%d %%", (int)lroundf(m * 100.f));
          return snprintf(buf, len, "%.6f", m);
        }
        if (i >= P_MACRO_1_NAME && i <= P_MACRO_8_NAME) {
          const char *n = patch().CustomControllerLabel[i - P_MACRO_1_NAME];
          if (!n[0] || !strcmp(n, "-")) {
            char t[16];
            snprintf(t, sizeof t, "MACRO %d", i - P_MACRO_1_NAME + 1);
            return put(buf, len, t);
          }
          return put(buf, len, n);
        }
        if (i >= P_PB_ROW_1 && i <= P_PB_ROW_14) return disp ? put(buf, len, rowText(i - P_PB_ROW_1)) : snprintf(buf, len, "0.5");
        return snprintf(buf, len, "0");     // triggers rest at 0
    }
  }

  // ---- state ----
  int getState(char *buf, int len) {
    finishLoad(false);
    if (loading) return 0;
    void *data = nullptr;
    unmap();
    unsigned n = synth->saveRaw(&data);
    map();
    char head[96];
    snprintf(head, sizeof head, "SXXL1 %d %d %d %d %d %d ", osc, lfo, fxPos, browse, modSlot, modNewSrc);
    // Surge's patch keeps an LFO's steps only while its shape is Step Seq; the STEP SEQ page edits any LFO's, so they
    // all go in the state too (restored after the patch)
    std::string steps = "STEPS";
    auto &P = patch();
    char t[128];
    for (int sc = 0; sc < n_scenes; ++sc)
      for (int l = 0; l < n_lfos; ++l) {
        auto &q = P.stepsequences[sc][l];
        for (int i = 0; i < n_stepseqsteps; ++i) snprintf(t, sizeof t, " %.6g", q.steps[i]), steps += t;
        snprintf(t, sizeof t, " %d %d %.6g %llu", q.loop_start, q.loop_end, q.shuffle, (unsigned long long)q.trigmask);
        steps += t;
      }
    snprintf(t, sizeof t, " MAP %d %d %d %d %d %d %d %d", side[0].target, side[0].amount, side[0].down, side[1].target, side[1].amount,
             side[1].down, synth->mpeEnabled ? 1 : 0, (int)synth->storage.mpePitchBendRange);
    std::string s = std::string(head) + b64enc((const unsigned char *)data, n) + " " + steps + t;
    if ((int)s.size() + 1 > len) return 0;     // never a cut state: the host keeps the last good one
    memcpy(buf, s.c_str(), s.size() + 1);
    return (int)s.size();
  }
  void setState(const char *s) {
    int o, l, f, b, ms, mn, used = 0;
    if (sscanf(s, "SXXL1 %d %d %d %d %d %d %n", &o, &l, &f, &b, &ms, &mn, &used) != 6 || !used) return;
    std::vector<unsigned char> raw;
    std::string body(s + used), steps;
    size_t sp = body.find(" STEPS");
    if (sp != std::string::npos) steps = body.substr(sp + 6), body.resize(sp);
    if (!b64dec(body.c_str(), raw) || raw.empty()) return;
    undo.clear();
    for (auto &sc : patch().scene)               // no table left over from before: the project brings its own
      for (auto &o_ : sc.osc) o_.wt.current_id = o_.wt.queue_id = -1, o_.wavetable_display_name.clear();
    synth->loadRaw(raw.data(), (int)raw.size(), false);
    side[0] = side[1] = SideMap();
    if ((sp = steps.find(" MAP ")) != std::string::npos)
      if (int mpe = 0, range = -1; sscanf(steps.c_str() + sp, " MAP %d %d %d %d %d %d %d %d", &side[0].target, &side[0].amount, &side[0].down,
                                          &side[1].target, &side[1].amount, &side[1].down, &mpe, &range) == 8) {
        synth->mpeEnabled = mpe != 0;            // as it was, so a recorded MPE take plays back right
        if (range > 0) synth->storage.mpePitchBendRange = (float)range;
      }
    osc = clampi(o, 0, n_oscs - 1);
    lfo = clampi(l, 0, 5);
    fxPos = clampi(f, 0, n_fx_slots - 1);
    choose(b);
    wantLoad = mustLoad = fadingOut = false;   // the project's own sound stays
    loadedName = patch().name;
    if (!steps.empty()) {
      const char *q = steps.c_str();
      int nread = 0;
      for (int sc = 0; sc < n_scenes; ++sc)
        for (int l = 0; l < n_lfos; ++l) {
          auto &st = patch().stepsequences[sc][l];
          for (int i = 0; i < n_stepseqsteps; ++i) {
            float v;
            if (sscanf(q, " %f%n", &v, &nread) != 1) goto steps_done;
            st.steps[i] = v;
            q += nread;
          }
          int a, b;
          float sh;
          unsigned long long tm;
          if (sscanf(q, " %d %d %f %llu%n", &a, &b, &sh, &tm, &nread) != 4) goto steps_done;
          st.loop_start = clampi(a, 0, n_stepseqsteps - 1);
          st.loop_end = clampi(b, 0, n_stepseqsteps - 1);
          st.shuffle = sh;
          st.trigmask = tm;
          q += nread;
        }
    }
  steps_done:
    afterPatchLoad();
    modSlot = clampi(ms, 0, 63);
    modNewSrc = clampi(mn, 1, n_modsources - 1);
  }

  // ---- MIDI ----
  void midi(const uint8_t *m, int n) {
    if (n < 1) return;
    if (loading) {                             // the load stops every voice; keys pressed meanwhile play after it
      int st = m[0] & 0xf0, ch = m[0] & 0x0f;
      if (n > 2 && (st == 0x90 || st == 0x80)) {
        for (size_t i = 0; i < heldInLoad.size(); ++i)
          if (heldInLoad[i].ch == ch && heldInLoad[i].note == m[1]) heldInLoad.erase(heldInLoad.begin() + i--);
        if (st == 0x90 && m[2] && heldInLoad.size() < 32) heldInLoad.push_back({(uint8_t)ch, m[1], m[2]});
      }
      return;
    }
    int st = m[0] & 0xf0, ch = m[0] & 0x0f;
    int d1 = n > 1 ? m[1] & 0x7f : 0, d2 = n > 2 ? m[2] & 0x7f : 0;
    if (synth->mpeEnabled && ch) {
      if (st == 0xe0) { gl[ch].to[0] = (float)((d2 << 7 | d1) - 8192); return; }
      if (st == 0xd0) { gl[ch].to[2] = d1 / 127.f; return; }
      if (st == 0xb0 && d1 == 74) { gl[ch].to[1] = d2 > 64 ? (d2 - 64) / 63.f : (d2 - 64) / 64.f; return; }
      if (st == 0x90 && d2) snap(ch);
    }
    switch (st) {
      case 0x90:
        if (d2) synth->playNote(ch, d1, d2, 0);
        else synth->releaseNote(ch, d1, 0);
        break;
      case 0x80: synth->releaseNote(ch, d1, d2); break;
      case 0xa0: synth->polyAftertouch(ch, d1, d2); break;
      case 0xb0:
        if (d1 == 120 || d1 == 123) synth->allNotesOff();
        else synth->channelController(ch, d1, d2);
        break;
      case 0xd0: synth->channelAftertouch(ch, d1); break;
      case 0xe0: synth->pitchBend(ch, (d2 << 7 | d1) - 8192); break;
      default: break;
    }
  }

  // ---- audio ----
  void songPos(double p, double b, int play, int nframes) {
    (void)nframes;
    if (loading) return;
    if (b > 0) bpm = b;
    playing = play;
    ppq = p;
    synth->time_data.tempo = bpm;
    if (p >= 0) synth->time_data.ppqPos = p;
  }

  void surgeBlock() {
    synth->process();
    if (!playing || ppq < 0) synth->time_data.ppqPos += BLOCK_SIZE * bpm / 60.0 / kSampleRate;
    memcpy(outL, synth->output[0], sizeof outL);
    memcpy(outR, synth->output[1], sizeof outR);
    outPos = 0;
    if (synth->patchChanged.exchange(false)) afterPatchLoad();
    if (revAgain > 0 && --revAgain == 0) ++rev;
  }

  void render(int16_t *out, int n) {
    ScopedDenormalDisable ftz;
    if ((int)bufL.size() < n) bufL.resize(n), bufR.resize(n);
    finishLoad(false);
    if (!loading) autoLoad();
    if (loading) {                             // silence while the patch loads
      memset(out, 0, sizeof(int16_t) * 2 * n);
      sxxl::MpeEv e;                             // notes played meanwhile are dropped, as MPC's are
      while (mpeq.pop(e)) { }
      memset(held, 0, sizeof held); memset(active_, 0, sizeof active_); memset(noteCh, 0, sizeof noteCh);
      waiting.clear();
      for (auto &q : pad) q.ch = 0;
      frames += n;
      return;
    }
    mpeIn();
    for (int i = 0; i < n; ++i) {
      if (outPos >= BLOCK_SIZE) glide(), surgeBlock();
      bufL[i] = outL[outPos];
      bufR[i] = outR[outPos];
      ++outPos;
    }
    if (fadingOut || fadeGain < 1.f) {         // around a patch change
      const float st = 1.f / kFade;
      for (int i = 0; i < n; ++i) {
        fadeGain = clampf(fadeGain + (fadingOut ? -st : st), 0.f, 1.f);
        bufL[i] *= fadeGain;
        bufR[i] *= fadeGain;
      }
    }
    for (int i = 0; i < n; ++i)
      if (!std::isfinite(bufL[i]) || !std::isfinite(bufR[i])) bufL[i] = bufR[i] = 0.f;   // never a NaN to MPC
    lim.Process(bufL.data(), bufR.data(), n, 0.0f, -0.3f, 100.0f, kSampleRate);
    for (int i = 0; i < n; ++i) {
      out[2 * i] = (int16_t)lroundf(clampf(bufL[i], -1.f, 1.f) * 32767.f);
      out[2 * i + 1] = (int16_t)lroundf(clampf(bufR[i], -1.f, 1.f) * 32767.f);
    }
    frames += n;
  }
};

// ---- the engine interface ---------------------------------------------------------------------------------------
// No exception may leave the plugin (it would end MPC): each entry point catches, logs and carries on.
#define GUARD(WHERE_, FAIL_)                                                          \
  catch (const std::exception &ex_) {                                             \
    sxxl::Diag::get().log("%s: exception %s", WHERE_, ex_.what());                    \
    FAIL_;                                                                        \
  }                                                                               \
  catch (...) {                                                                   \
    sxxl::Diag::get().log("%s: unknown exception", WHERE_);                         \
    FAIL_;                                                                        \
  }
void *e_create(const char *dir) {
  try {
    Inst *s = new Inst();
    if (!s->init(dir)) {
      delete s;
      return nullptr;
    }
    return s;
  }
  GUARD("create", return nullptr)
}
void e_destroy(void *p) {
  try { delete (Inst *)p; }
  GUARD("destroy", return)
}
void e_midi(void *p, const uint8_t *m, int n) {
  try { ((Inst *)p)->hostMidi(m, n); }
  GUARD("midi", return)
}
void e_set(void *p, const char *k, const char *v) {
  try { ((Inst *)p)->set(k, v); }
  GUARD(k, return)
}
int e_get(void *p, const char *k, char *b, int n) {
  try { return ((Inst *)p)->get(k, b, n); }
  GUARD(k, return 0)
}
void e_render(void *p, int16_t *o, int n) {
  try { ((Inst *)p)->render(o, n); }
  GUARD("render", memset(o, 0, sizeof(int16_t) * 2 * n); return)
}
void e_song_pos(void *p, double ppq, double bpm, int playing, int n) {
  try { ((Inst *)p)->songPos(ppq, bpm, playing, n); }
  GUARD("song_pos", return)
}

const mpc_engine_t kEngine = {e_create, e_destroy, e_midi, e_set, e_get, e_render, nullptr, e_song_pos};

}  // namespace

extern "C" const mpc_engine_t *mpc_engine(void) { return &kEngine; }
