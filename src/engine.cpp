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
// Wavetables folder). wt_pic numbers the shipped tables (the skin showed a still of each before the live waveform).
// The user folder is "SurgeXXL" next to the "Synths" folder the plugin is installed in (/sdcard/SurgeXXL on a Force):
// Patches/ and Wavetables/ there, as Surge's own user folder.
//
// The OSC page's waveform (wf_/wb_1..N, each column's top and bottom): a producer and a consumer, both on the audio
// thread after each block, under the wrapper's lock like every engine call (so no thread, no locks). The producer
// renders one cycle of the selected oscillator when its type, parameters or table change, as Surge's own display renders
// it (a display instance of the oscillator: one voice, no drift, the parameters without modulation), a slice per host
// block (a cycle in ~8), into each column's highest and lowest level. MPC can only switch pre-drawn frames, so each
// column is two stacked filmstrips of levels. The consumer is a beam going round the columns a few per block, like a
// CRT's, reporting (mpc_engine_changed) each it passes that differs from what MPC shows; a cycle finished mid-sweep
// shows from where the beam is. display.conf in the user folder sets the pace.
// Value pop-overs (value_pop): MPC cuts a value text too wide for its box ("Inharmo..."), so when the host sets one of
// the pop-over targets (tools/gen_params.py POP_KEYS: the OSC, FILTER and FX controls whose values are Surge's words) to
// a value MPC would cut, the engine puts that control's pop-over up (the whole text, over its value) for a second and
// reports it like a waveform column. A list (a Surge whole-number parameter: Twist's engines, a filter's subtypes) of
// which at least kPopListShare of the values are cut pops up for every value, so turning through it doesn't flicker
// between a pop-over and none. value_fit.inc (tools/panel_art.py) says what MPC cuts.
// Pick mode (modulation from any page): a source picked in a page's MOD list (mod_pick_src) turns it on (mod_mode).
// mod_pick_src goes back to option 0 (no cell) at once (changed()), so no cell stays lit and a tap on the same source
// again is a change MPC sends: picking it again starts over with nothing selected. The skin shows a prompt bar and a
// plate over every control that can be a modulation target, so a tap reaches the plate, not the control (its value
// doesn't move), while Q-Links still turn the controls. A plate's tap sets mod_pick to its target's number: the
// routing from the source is made (or selected), the bar's DEPTH and CLEAR act on it (mod_sel: shown, else dimmed),
// and mod_pick goes back to 0 after kFlashFrames (the plate lit meanwhile). CL.ALL (mod_has: the source has a routing)
// asks (mod_ask) whether to remove the source's routings to what this page shows or all of them. DONE ends it. The
// marks mm_<key> (none, modulated, modulated by the picked source, can't be, selected) are worked out when display_rev changes, so the wrapper reports them with the
// rest. The open list's marks msrc_<n> (wrapper/engine.h mpc_engine_popup() says which page's list is open) are
// reported by changed() as the list opens and closes. Every page with targets has the triangle and its own list
// (mod_pick_src on OSC, mod_pick_src_<t> on page t), so a pick says the page. MPC echoes what is reported as a set of
// the same value: mod_mode, the marks and a 0 soon after mod_pick or a list went back to 0 ignore host writes.
// Pick mode's undo: MPC's UNDO puts back what a tap changed (see Undo below), so each tap in pick mode is a step the
// engine can take back: the routings and pick mode's state before and after it.
// The MOD list (the MOD page, see "The MOD list" below): the edited scene's routings as rows, sorted by target, each
// with its number, source (a popup that re-routes it), target and depth; NEW (the MOD page's source list) starts pick
// mode, CLEAR removes the selected row, CLEAR ALL asks, then removes them all. Its taps are UNDO steps as pick mode's.
//
// FX: Spring Reverb is not built (tools/gen_params.py REMOVED_FX); a patch that uses it loads with that slot off.
// Output: Surge's stereo out, through RMXXXL's brickwall limiter (-0.3 dBFS), to MPC's int16.
// State: the whole Surge patch (Surge's own saveRaw: parameters, modulation, wavetables, step sequences, MSEGs) as
// base64 text in the plugin chunk, with the page selections in front.
#include <ctype.h>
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
#include "dsp/Oscillator.h"
#include "dsp/oscillators/AliasOscillator.h"
#include "dsp/oscillators/StringOscillator.h"

#include "audio_link.h"
#include "denormals.h"
#include "diag.h"
#include "limiter.h"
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

#include "value_fit.inc"

// whether MPC cuts this value text in pop-over target t's box (value_fit.inc): wider than its room even narrowed to
// kFitMinScale. The sum of advances leaves out kerning and JUCE's sub-pixel layout, so a text within 1 px of the room
// counts as cut (OSC's value texts, all types: the closest cut one needs 86.2 px of 86, the closest that fits 81)
bool valueCut(const char *s, int t) {
  const int *adv = kFitAdv[kFitTargets[t].font];
  long w = 0;
  for (const unsigned char *c = (const unsigned char *)s; *c; ++c) {
    if (*c >= 32 && *c < 127) w += adv[*c - 32];
    else if ((*c & 0xc0) != 0x80) w += adv[95];       // a UTF-8 sequence's first byte
  }
  return w * kFitMinScale >= kFitTargets[t].room - 64;
}

// the pop-over target a parameter is (its index in kFitTargets), or -1
int popTarget(int param) {
  static int of[P_COUNT];
  static bool init = false;
  if (!init) {
    for (int &x : of) x = -1;
    for (int t = 0; t < (int)(sizeof kFitTargets / sizeof kFitTargets[0]); ++t) of[kFitTargets[t].param] = t;
    init = true;
  }
  return param >= 0 && param < P_COUNT ? of[param] : -1;
}

const float kSampleRate = 44100.0f;
const char *const kVersion = "0.2.0";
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

// ---- value text, compact ----------------------------------------------------------------------------------------
// Surge's value text for the values under the controls, shortened so it can be drawn bigger in a control's width
// (a Force's screen is ~215 ppi): no trailing zeros after a decimal point ("12.50" -> "12.5", "0.00" -> "0"), short
// units ("semitones" -> "st", "cents" -> "ct"), "(Left)" / "(Right)" / "(Center)" -> "L" / "R" / "C".
std::string compactValue(const std::string &in) {
  std::string out;
  out.reserve(in.size());
  for (size_t i = 0; i < in.size();) {
    if (isdigit((unsigned char)in[i])) {                      // a number: no trailing zeros, 4 significant digits
      size_t j = i;
      while (j < in.size() && isdigit((unsigned char)in[j])) ++j;
      std::string num = in.substr(i, j - i);
      if (j + 1 < in.size() && in[j] == '.' && isdigit((unsigned char)in[j + 1])) {
        size_t k = j + 1;
        while (k < in.size() && isdigit((unsigned char)in[k])) ++k;
        std::string frac = in.substr(j + 1, k - j - 1);
        // at most 4 significant digits ("297.94" -> "297.9"), Hz from 1000 up in kHz ("3838.59 Hz" -> "3.84 kHz")
        double v = atof(in.substr(i, k - i).c_str());
        bool khz = in.compare(k, 3, " Hz") == 0 && v >= 1000.0;
        if (khz) v /= 1000.0;
        int ints = 1;
        for (double t = v; t >= 10.0; t /= 10.0) ++ints;
        int dec = std::max(0, std::min((int)frac.size(), 4 - ints));
        char t[64];
        snprintf(t, sizeof t, "%.*f", dec, v);
        num = t;
        if (num.find('.') != std::string::npos) {
          while (num.back() == '0') num.pop_back();
          if (num.back() == '.') num.pop_back();
        }
        if (khz) num += " k", k += 1;                          // " Hz" -> " kHz"
        j = k;
      }
      out += num;
      i = j;
      continue;
    }
    out += in[i++];
  }
  if (out == "-0" || out.compare(0, 3, "-0 ") == 0) out.erase(0, 1);
  static const char *const kShort[][2] = {{" semitones", " st"}, {" semitone", " st"}, {" cents", " ct"},
                                          {" (Left)", " L"}, {" (Right)", " R"}, {" (Center)", " C"}};
  for (auto &r : kShort) {
    size_t at = out.find(r[0]);
    if (at != std::string::npos) out.replace(at, strlen(r[0]), r[1]);
  }
  return out;
}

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
  // Pick mode (modulation from any page, see the top of this file): on from a source picked in a page's MOD list until
  // DONE. picked: a plate was tapped, and modSlot is that routing (DEPTH and CLEAR act on it); before that they act on
  // nothing. pickShown: the plate lit for kFlashFrames after its tap (mod_pick, 0: none).
  static constexpr int kTargets = MOD_TARGET_COUNT;
  static constexpr uint64_t kFlashFrames = 44100 / 4;
  static constexpr float kNewDepth = 0.25f;
  bool pickOn = false, picked = false;
  int pickSrc = ms_lfo1;
  int pickShown = 0;
  uint64_t pickUntil = 0;
  std::string pickMsg;
  bool asking = false;                  // CL.ALL tapped: THIS PAGE / ALL PAGES / CANCEL shown (mod_ask)
  static constexpr const char *kSourceNames[MOD_SOURCE_COUNT] = MOD_SOURCE_NAMES;
  int pickPage = 0;                     // the page whose list the source was picked from (CLEAR ALL's "other pages")
  int listPage = -1;                    // the page whose source list is open (-1: none)
  static constexpr int kSources = MOD_SOURCE_COUNT;
  static constexpr int kPages = MOD_PAGE_COUNT;
  static constexpr int kListParam[kPages] = MOD_LIST_PARAMS;   // each page's source list (-1: none)
  static constexpr const char *kPageNames[kPages] = MOD_PAGE_NAMES;
  static constexpr int kTargetPage[kTargets] = MOD_TARGET_PAGES;
  unsigned char srcMarks[kSources], srcShown[kSources];   // msrc_<n>: worked out (srcMarkStates()), reported
  unsigned srcMarksRev = 0;
  int srcMarksPage = -2;
  int targetParam[kTargets];            // mod_pick option n's control: kKeys index of MOD_TARGETS[n - 1]
  unsigned char marks[kTargets];        // mm_<key>: 0 None, 1 Mod, 2 Source, 3 Can't (markStates())
  unsigned marksRev = 0;                // the display_rev they were worked out for
  // Undo (pick mode's taps, see undoableSet())
  struct Route {
    ModSlot m;
    float depth;
  };
  struct PickState {
    bool on, picked, asking, mlAsk;
    int src, page;
    ModSlot sel;
    std::string msg;
  };
  struct Step {
    int param, value;
    std::vector<Route> before, after;
    PickState pb, pa;
  };
  std::vector<Step> undoSteps, redoSteps;
  static constexpr size_t kMaxSteps = 64;
  static constexpr float kZeroDepth = 1e-5f;    // DEPTH 0: the least depth that keeps a routing (P_MOD_DEPTH)
  // The MOD list (the MOD page): rows mlTop.. of mlSlots(); the selected routing (mlHasSel), CLEAR ALL's question
  static constexpr int kRows = ML_ROWS;
  static constexpr int kRowStride = P_ML_ROW_2 - P_ML_ROW_1;   // a row's parameters: row, num, src, tgt, depth
  int mlTop = 0;
  ModSlot mlSelM{-1, 0, 0, 0};
  bool mlHasSel = false, mlAsk = false;
  std::string mlMsg;
  bool restB[P_COUNT];                  // an undoable parameter rests at its second rest (restValue), else at 0
  bool restDue[P_COUNT];                // ... and is to be reported there (changed())
  // The pop-over (see "The pop-over" below): the sub-page shown (0: closed, 1 BROWSE, 2 VOICE, 3 the keyboard over
  // BROWSE), the one its tabs chose
  static constexpr int kPbRows = PB_ROWS;
  static constexpr uint64_t kAuditionFrames = 44100 * 3 / 10;
  static constexpr uint64_t kTouchFrames = 44100 / 2;   // pb_nav moving this soon after a pad's touch: the finger drags
  static constexpr float kWheelStep = 0.01f;            // a data wheel click (1.28 / 128, docs/NOTES.md "Input probe")
  static constexpr float kDragRows = 4.5f;              // rows scrolled per unit of pb_nav dragged (~250 px: 1:1)
  static constexpr size_t kKbMax = 40;                  // the keyboard's text, at most
  int vpView = 0, vpPage = 1;
  // the browser: every patch's source and type (per patchOrder position), the lists, what is selected and shown
  std::vector<std::string> pbSources, pbTypeNames;
  std::vector<int> posSource, posType;
  std::vector<std::string> nameLower;   // every patch's name in lower case (the search)
  std::vector<int> pbTypes;             // the selected source's types: -1 (All), then indices into pbTypeNames
  std::vector<int> pbList;              // the patch list's rows: patchOrder positions, or a source's title (-1 - source)
  std::vector<int> pbInGroup;           // per source: its patches in the list (a title's count)
  int pbPatches = 0;                    // patches in the list (its titles not counted)
  int pbSrc = 0, pbType = 0;            // the selected rows of SOURCE (pbSources) and TYPE (pbTypes)
  std::string pbWantType = "All";       // the type last chosen: selected again in every source that has it
  int pbTop[3] = {0, 0, 0};             // each list's first row shown
  float pbBarV[3] = {0, 0, 0};          // each scroll bar's thumb top, as reported (pbBarSync) or as MPC set it (a drag)
  float pbBarEnd[3] = {0, 0, 0};        // ... and its end (the thumb as long as the share of the list shown)
  bool pbFresh = true;                  // no source or type chosen yet: the browsed patch's, when the pop-over opens
  int pbFocus = 0, pbLastFocus = 3;     // the column the data wheel steps (PB_FOCUS: 0 none shown yet), the last one
  float navHost = 0.5f;                 // pb_nav as MPC has it (its next move is from there)
  struct Touch {                        // a pad's touch: a tap, or the start of a drag
    int col = -1;                       // its column (-1: none)
    uint64_t at = 0;                    // its time, then its last drag move's
    float acc = 0, moved = 0;           // rows dragged not yet scrolled; all rows dragged
    bool undo = false;                  // the tap selected a row, which a drag takes back:
    int prevSel = -1, prevBrowse = 0;   // ... the column's selection before it
    std::string prevType;               // ... (SOURCE: the type selected before)
    bool prevDue = false;               // ... (PATCHES: the audition pending before)
    uint64_t prevAt = 0;
  } touch;
  bool pbGroup = true, pbInfo = true, pbOpts = false;   // browser.conf: group by source, source / type on the rows
  std::string pbFind;                   // the search text
  std::vector<std::string> pbWords;     // ... lower case, its words
  std::string kbText;                   // the keyboard's text
  int kbShift = 0;                      // 0 off, 1 the next letter a capital, 2 every letter
  bool auditionDue = false;             // a patch was selected: load it at auditionAt (once the selection rests)
  uint64_t auditionAt = 0;
  std::string revertState;              // the sound before the first patch the browser loaded (REVERT)
  bool haveRevert = false, revertArmed = false;
  int armBrowse = 0, revertBrowse = 0;  // the browse position when REVERT was armed; the one REVERT puts back

  float outL[BLOCK_SIZE], outR[BLOCK_SIZE];
  int outPos = BLOCK_SIZE;
  // the audio input: what a SurgeXXL Audio Send on some track hands over (src/audio_link.h), into Surge's input
  // before each block (the Audio In oscillator, Vocoder, Ring Modulator and Audio Input effects read it)
  sxxl_link_t *link = nullptr;
  sxxl_rx_t rx;
  bool rxLive = false;                  // a sender was there at this host block's start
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

  // the OSC page's waveform (see the top of this file)
  static constexpr int kWaveCols = P_WF_128 - P_WF_1 + 1;
  static constexpr int kWavePeriod = 512;      // samples per cycle at Surge's oversampled rate
  static constexpr int kWaveWarm = 2 * kWavePeriod;   // rendered first, so band-limited oscillators settle
  static constexpr int kWaveSlice = 3;         // display oscillator blocks per host block: a cycle in ~8 host blocks
  int waveLevels = 2;                          // levels per column (the wf_/wb_ parameters' range)
  unsigned char waveTop[kWaveCols], waveBot[kWaveCols];       // the last finished cycle: each column's max and min
  unsigned char shownTop[kWaveCols], shownBot[kWaveCols];     // what MPC was told
  int waveCursor = 0;                          // the beam: the column it passes next
  bool waveBotDue = false;                     // the beam's column still has its bottom to report
  float waveBudget = 0;                        // columns the beam may pass before the next block
  float waveSweep = 2;                         // display.conf "sweep": columns per 128 frames; 0: all at once
  bool waveOff = false;                        // display.conf "sweep = off", or tapped off: nothing drawn or reported
  int waveIntervalMs = 50;                     // display.conf "interval_ms": how often a changed oscillator is redrawn
  uint64_t waveHash = 0;                       // what the last finished (or the running) cycle shows
  uint64_t waveStruct = 0;                     // the running cycle's oscillator, type and table (waveKey's first part)
  uint64_t waveAt = 0;                         // frames when the last cycle started
  unsigned char *oscBuf = nullptr;             // the display oscillator is built here (16-byte aligned)
  Oscillator *dispOsc = nullptr;               // the display oscillator while a cycle is being rendered
  float dispNote = 60;
  int dispSample = 0;                          // samples of the cycle rendered so far (warm-up included)
  float colMax[kWaveCols], colMin[kWaveCols], colLast[kWaveCols];
  // the audio input on the display: an oscillator that plays the input (Audio In; String's Audio In exciter; Alias's
  // audio buffer wave) is drawn from the input Surge actually got, kept here at the oversampled rate (capIn, after each
  // block), and redrawn every interval while a Send is live, like a scope: the display oscillator reads that history in
  // place of storage.audio_in, and the cycle starts at a rising zero crossing of its output
  static constexpr int kCapLen = 16384;        // ~186 ms at 88.2 kHz; a power of two
  static constexpr int kScopePeriod = 2048;    // Audio In's window: ~23 ms (other oscillators: one cycle, kWavePeriod)
  float capL[kCapLen], capR[kCapLen];
  uint32_t capW = 0;                           // samples captured so far
  bool dispInput = false;                      // the running cycle is drawn from the input
  uint32_t dispRead = 0;                       // the input sample the display oscillator reads next
  int dispWarm = kWaveWarm, dispPeriod = kWavePeriod;
  int dispWait = 0;                            // samples waited for the zero crossing (-1: started)
  float dispPrev = 0.f;
  bool inputDrawn = false;                     // the display shows live input (one more cycle when it stops: silence)
  int waveUs = 0;                              // the slowest slice so far (the offline test reads it)
  // the value pop-overs (value_pop, see the top of this file): up for kPopFrames after their control is set.
  // kPopListShare: a list pops up for every value when at least this share of them is cut (0: every list always; above
  // 1: only a value that is cut), a candidate for a preference
  static constexpr uint64_t kPopFrames = 44100;
  static constexpr float kPopListShare = 0.5f;
  int popWant = 0;                             // the pop-over that should be up: target 1.., 0 none
  int popShown = 0;                            // what MPC was told
  uint64_t popUntil = 0;                       // frames when it goes
  // the plugin's own timing, shown under the waveform from the last tap on it: song_pos() opens every host block,
  // before the wrapper's reports to MPC and the rendering, so a block's work is from there to the end of its last render
  using Clock = std::chrono::steady_clock;
  Clock::time_point blockStart, renderEnd;
  bool haveBlock = false;
  int blockFrames = 128;
  int peakPct = 0;                             // the most of a block's time the plugin took in the last 1.5-3 s (5 % steps)
  int peakNow = 0, peakPrev = 0;               // ... in this 1.5 s window and in the one before it
  Clock::time_point peakWindow;
  int lateBlocks = 0;                          // blocks that began more than two block times after the one before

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
    pbLoadConf();
    makeOrders();
    lim.Init();
    for (int i = 0; i < P_COUNT; ++i) trigLast[i] = 0, trigAt[i] = 0, restB[i] = restDue[i] = false;
    for (int j = 0; j < kTargets; ++j) {
      targetParam[j] = keyIndex().at(kKeys[P_MM_FIRST + j].key + 3);   // "mm_<key>" -> <key>
      marks[j] = 0;
    }
    memset(srcMarks, 0, sizeof srcMarks), memset(srcShown, 0, sizeof srcShown);
    waveInit();
    link = sxxl_link_open(1);
    sxxl_rx_init(&rx, link);
    if (!link) sxxl::Diag::get().log("audio link: cannot open (%s); no audio input", strerror(errno));
    sxxl::Diag::get().log("ready: %d patches, %d wavetables", numPatches(), (int)wtOrder.size());
    return true;
  }

  // ---- the OSC page's waveform ----
  void waveInit() {
    waveLevels = (int)kKeys[P_WF_1].hi + 1;
    int mid = (waveLevels - 1) / 2;
    memset(waveTop, mid, sizeof waveTop), memset(waveBot, mid, sizeof waveBot);
    memset(shownTop, mid, sizeof shownTop), memset(shownBot, mid, sizeof shownBot);
    if (posix_memalign((void **)&oscBuf, 16, oscillator_buffer_size)) oscBuf = nullptr;
    // display.conf: the sweep's pace, made the first time with the defaults (to tune on the device)
    std::string conf = userDir + "/display.conf";
    if (FILE *f = fopen(conf.c_str(), "r")) {
      char line[128];
      while (fgets(line, sizeof line, f)) {
        float v;
        if (strstr(line, "sweep") && strstr(line, "off")) waveOff = true;
        else if (sscanf(line, " sweep = %f", &v) == 1) waveSweep = clampf(v, 0.f, (float)kWaveCols);
        else if (sscanf(line, " interval_ms = %f", &v) == 1) waveIntervalMs = clampi((int)v, 0, 5000);
      }
      fclose(f);
    } else {
      waveSaveConf();
    }
    sxxl::Diag::get().log("display: %d columns, %d levels, sweep %g, interval %d ms", kWaveCols, waveLevels, waveSweep,
                          waveIntervalMs);
  }

  void waveSaveConf() {
    std::string conf = userDir + "/display.conf";
    if (FILE *f = fopen(conf.c_str(), "w")) {
      fprintf(f, "# SurgeXXL: the OSC page's waveform display. Read when an instance starts; a tap on the display\n"
                 "# steps the speed and writes it here.\n"
                 "# sweep: columns the display's beam passes per 128 audio frames (2.9 ms), left to right, redrawing\n"
                 "# those that changed; 0 = all at once; off = no drawing at all\n");
      if (waveOff) fprintf(f, "sweep = off\n");
      else fprintf(f, "sweep = %g\n", waveSweep);
      fprintf(f, "# interval_ms: at most one new cycle drawn per this many ms while a control turns\n"
                 "interval_ms = %d\n", waveIntervalMs);
      fclose(f);
    }
  }

  // a tap on the display: the next speed (off, then 1, 2, 4, 8 columns a block, then off again), the timing counted anew
  void waveTap() {
    static const float kSpeeds[] = {1, 2, 4, 8};
    if (waveOff) {
      waveOff = false, waveSweep = kSpeeds[0];
    } else {
      float next = 0;
      for (float v : kSpeeds)
        if (v > waveSweep + 0.01f) { next = v; break; }
      if (next > 0) waveSweep = next;
      else waveOff = true, waveAbort();
    }
    peakPct = peakNow = peakPrev = 0, lateBlocks = 0;
    waveSaveConf();
    sxxl::Diag::get().log("display: %s", waveInfo().c_str());
  }
  std::string waveInfo() {
    char t[96];
    if (waveOff) snprintf(t, sizeof t, "WAVE OFF  (tap to draw)    peak %d %%   late %d", peakPct, lateBlocks);
    else if (waveSweep <= 0) snprintf(t, sizeof t, "SWEEP ALL    peak %d %%   late %d", peakPct, lateBlocks);
    else snprintf(t, sizeof t, "SWEEP %g    peak %d %%   late %d", waveSweep, peakPct, lateBlocks);
    return t;
  }

  // the plugin's timing: called as each host block opens (song_pos) and as each render ends
  void blockOpens(int nframes) {
    auto now = Clock::now();
    if (haveBlock) {
      double period = blockFrames / (double)kSampleRate;
      double work = std::chrono::duration<double>(renderEnd - blockStart).count();
      double gap = std::chrono::duration<double>(now - blockStart).count();
      if (renderEnd > blockStart) {
        int pct = (int)ceil(work / period * 20.0) * 5;
        if (pct > peakNow) peakNow = pct;
      }
      // a rolling peak: a spike (a wavetable loading, a burst of notes) is gone 3 s later; late blocks are counted on
      if (std::chrono::duration<double>(now - peakWindow).count() >= 1.5) peakPrev = peakNow, peakNow = 0, peakWindow = now;
      peakPct = std::max(peakNow, peakPrev);
      if (gap > 2 * period + 0.001 && gap < 0.25) ++lateBlocks;   // a longer pause is the host idling, not a dropout
    }
    blockStart = now, blockFrames = nframes > 0 ? nframes : 128, haveBlock = true;
  }

  // what the display shows: the selected oscillator, its type and its table (a change of these ends a cycle being
  // rendered: the display oscillator was built for them), then its parameters as set, without modulation (a change
  // of these lets the cycle finish; the next one has the new values)
  uint64_t waveStructKey() {
    OscillatorStorage &o = oscData();
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    mix((uint32_t)scene()), mix((uint32_t)osc), mix((uint32_t)o.type.val.i);
    for (int i = 0; i < n_osc_params; ++i) mix(o.p[i].ctrltype);
    mix((uintptr_t)o.wt.TableF32Data), mix(o.wt.n_tables), mix(o.wt.size), mix((uint32_t)o.wt.current_id);
    return h;
  }
  uint64_t waveKey(uint64_t structKey) {
    OscillatorStorage &o = oscData();
    uint64_t h = structKey;
    auto mix = [&h](uint64_t v) { h = (h ^ v) * 1099511628211ull; };
    for (int i = 0; i < n_osc_params; ++i)
      mix((uint32_t)o.p[i].val.i), mix(o.p[i].deform_type), mix(o.p[i].extend_range);
    return h;
  }

  void waveAbort() {
    if (dispOsc) dispOsc->~Oscillator(), dispOsc = nullptr;
  }

  // a new cycle of the selected oscillator, rendered as Surge's own display renders it (one voice, no drift, the
  // parameters without modulation); the display oscillator reads its parameters from dispParams
  pdata dispParams alignas(16)[n_scene_params];
  void waveStart(uint64_t key, uint64_t structKey) {
    waveAbort();
    auto &st = synth->storage;
    OscillatorStorage &o = oscData();
    memcpy(dispParams, patch().scenedata[scene()], sizeof dispParams);
    dispParams[o.pitch.param_id_in_scene].f = 0;
    for (int i = 0; i < n_osc_params; ++i) dispParams[o.p[i].param_id_in_scene].i = o.p[i].val.i;
    dispOsc = spawn_osc(o.type.val.i, &st, &o, dispParams, oscBuf);
    waveHash = key, waveStruct = structKey, waveAt = frames, dispSample = 0;
    for (int c = 0; c < kWaveCols; ++c) colMax[c] = -1e9f, colMin[c] = 1e9f, colLast[c] = 0.f;
    if (!dispOsc) return;
    dispInput = usesInput();
    bool scope = o.type.val.i == ot_audioinput;
    if (!dispOsc->allow_display() && !scope) {   // (none of Surge's; Audio In is drawn from the input below)
      waveAbort();
      for (int c = 0; c < kWaveCols; ++c) colMax[c] = colMin[c] = colLast[c] = 0.f;
      wavePublish();
      return;
    }
    dispWarm = scope ? 256 : kWaveWarm;        // Audio In: only its filters to settle
    dispPeriod = scope ? kScopePeriod : kWavePeriod;
    dispWait = dispInput ? 0 : -1;             // a cycle from the input waits for a zero crossing, up to one period
    dispPrev = 0.f;
    // the history it reads: far enough back that the whole cycle (warm-up, wait, period) is already captured
    dispRead = capW - (uint32_t)(dispWarm + 2 * dispPeriod + BLOCK_SIZE_OS);
    dispNote = 69.f + 12.f * log2f((float)(st.dsamplerate_os / kWavePeriod / 440.0));
    dispOsc->init(dispNote, true, false);
  }

  // whether the selected oscillator plays the audio input
  bool usesInput() {
    OscillatorStorage &o = oscData();
    switch (o.type.val.i) {
      case ot_audioinput: return true;
      case ot_string: return o.p[StringOscillator::str_exciter_mode].val.i == StringOscillator::constant_audioin;
      case ot_alias: return o.p[AliasOscillator::ao_wave].val.i == AliasOscillator::aow_audiobuffer;
      default: return false;
    }
  }

  // the next slice of the running cycle; the finished cycle goes to the beam
  void waveSliceRender() {
    auto t0 = std::chrono::steady_clock::now();
    auto &st = synth->storage;
    float saved[2][BLOCK_SIZE_OS];
    if (dispInput) memcpy(saved, st.audio_in, sizeof saved);
    for (int b = 0; b < kWaveSlice && dispOsc; ++b) {
      if (dispInput)                           // the next stretch of the captured input, where Surge's is read
        for (int i = 0; i < BLOCK_SIZE_OS; ++i, ++dispRead)
          st.audio_in[0][i] = capL[dispRead & (kCapLen - 1)], st.audio_in[1][i] = capR[dispRead & (kCapLen - 1)];
      dispOsc->process_block(dispNote);
      for (int i = 0; i < BLOCK_SIZE_OS; ++i, ++dispSample) {
        if (dispSample < dispWarm) continue;
        float x = dispOsc->output[i];
        if (!std::isfinite(x)) x = 0.f;
        if (dispWait >= 0) {                   // waiting for a rising zero crossing (or a period, for a flat input)
          bool rise = dispPrev < 0.f && x >= 0.f;
          dispPrev = x;
          if (!rise && ++dispWait < dispPeriod) continue;
          dispWait = -1, dispSample = dispWarm;
        }
        int c = (dispSample - dispWarm) * kWaveCols / dispPeriod;
        if (c >= kWaveCols) break;
        colMax[c] = std::max(colMax[c], x), colMin[c] = std::min(colMin[c], x), colLast[c] = x;
      }
      if (dispWait < 0 && dispSample >= dispWarm + dispPeriod) waveAbort(), wavePublish();
    }
    if (dispInput) memcpy(st.audio_in, saved, sizeof saved);
    int us = (int)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    waveUs = std::max(waveUs, us);
  }
  int waveLevel(float v) {
    float mid = (waveLevels - 1) * 0.5f;
    return clampi((int)lroundf(mid + clampf(v / 1.05f, -1.f, 1.f) * mid), 0, waveLevels - 1);
  }
  // each column spans from the previous column's last sample too, so the curve connects like a line plot (a saw's
  // jump between two columns is drawn); the cycle repeats, so the first column connects to the last
  void wavePublish() {
    for (int c = 0; c < kWaveCols; ++c)
      if (colMax[c] < colMin[c]) colMax[c] = colMin[c] = colLast[c] = 0.f;
    for (int c = 0; c < kWaveCols; ++c) {
      float prev = colLast[(c + kWaveCols - 1) % kWaveCols];
      waveTop[c] = (unsigned char)waveLevel(std::max(colMax[c], prev));
      waveBot[c] = (unsigned char)waveLevel(std::min(colMin[c], prev));
    }
  }

  // after each rendered block (the audio thread, under the wrapper's lock like every engine call): the producer renders
  // a slice of the cycle, starting a new one when the oscillator changed; the beam moves on
  void waveTick(int n) {
    if (waveOff || !oscBuf) return;
    waveBudget = std::min(waveBudget + (waveSweep > 0 ? waveSweep * n / 128.f : (float)kWaveCols), (float)kWaveCols);
    uint64_t sk = waveStructKey();
    if (dispOsc && sk != waveStruct) waveAbort(), waveHash = 0;   // another oscillator, type or table: start over
    if (!dispOsc) {
      uint64_t key = waveKey(sk);
      // the input on the display: redrawn every interval while a Send is live, once more when it stops
      bool live = rxLive && usesInput();
      if (live || inputDrawn) {
        if (frames - waveAt >= (uint64_t)waveIntervalMs * 44) waveStart(key, sk), inputDrawn = live;
      } else if (key != waveHash && frames - waveAt >= (uint64_t)waveIntervalMs * 44) {
        waveStart(key, sk);
      }
    }
    if (dispOsc) waveSliceRender();
  }

  // whether a host set of parameter i to v moves it: MPC echoes what the wrapper reports (a type change moves every
  // slider, the engine's own value_pop and waveform) as a set of the value it has, which is nobody turning anything
  bool movesValue(int i, const char *key, float v) {
    char b[64];
    if (i == P_VALUE_POP || getNow(key, b, sizeof b) <= 0) return false;
    return fabsf(v - (float)atof(b)) > 1e-3f;
  }

  // after a host set of parameter i that moved it: its pop-over up for a second when MPC cuts its new value text or it
  // is a list that pops up whole (listPops), any pop-over down when not or when i is not a target (another control, a
  // type, a slot: the targets show something else now)
  void popAfterSet(int i) {
    int t = popTarget(i);
    char key[48], txt[256];
    snprintf(key, sizeof key, "%s_display", kKeys[i].key);
    if (t >= 0 && getNow(key, txt, sizeof txt) > 0 && (valueCut(txt, t) || listPops(i, t))) {
      popWant = t + 1;
      popUntil = frames + kPopFrames;
    } else {
      popWant = 0;
    }
  }

  // whether target t's parameter i is a list (a Surge whole-number parameter, up to 64 values) of whose distinct value
  // texts at least kPopListShare are cut
  bool listPops(int i, int t) {
    Parameter *p = kKeys[i].bind != B_ENGINE ? resolve(kKeys[i]) : nullptr;
    if (!p || p->valtype != vt_int || p->ctrltype == ct_none) return false;
    int lo = p->val_min.i, hi = p->val_max.i;
    if (hi <= lo || hi - lo >= 64) return false;
    std::vector<std::string> seen;
    int cut = 0;
    char txt[256];
    for (int v = lo; v <= hi; ++v) {
      p->get_display(txt, true, p->value_to_normalized((float)v));   // (Surge's getParameterDisplay(ID, ..., x) drops x)
      std::string s = compactValue(txt);
      if (std::find(seen.begin(), seen.end(), s) != seen.end()) continue;
      seen.push_back(s);
      cut += valueCut(s.c_str(), t);
    }
    return cut >= kPopListShare * seen.size();
  }

  // mpc_engine_changed: the pop-over first, then the waveform's columns
  int changed(char *key, int len) {
    for (int i = 0; i < P_COUNT; ++i)          // a pick mode tap: back at a rest (a plate after its flash)
      if (restDue[i] && !(i == P_MOD_PICK && pickShown && frames < pickUntil)) {
        restDue[i] = false;
        if (i == P_MOD_PICK) pickShown = 0;
        return snprintf(key, len, "%s", kKeys[i].key) > 0;
      }
    const unsigned char *sm = srcMarkStates();
    for (int n = 0; n < kSources; ++n)
      if (sm[n] != srcShown[n]) {
        srcShown[n] = sm[n];
        return snprintf(key, len, "%s", kKeys[P_MSRC_FIRST + n].key) > 0;
      }
    if (pickShown && frames >= pickUntil) {    // the tapped plate's flash is over
      pickShown = 0;
      return snprintf(key, len, "%s", kKeys[P_MOD_PICK].key) > 0;
    }
    if (popWant && frames >= popUntil) popWant = 0;
    if (popShown != popWant) {
      popShown = popWant;
      return snprintf(key, len, "%s", kKeys[P_VALUE_POP].key) > 0;
    }
    return waveChanged(key, len);
  }

  // mpc_engine_changed: the beam goes round the columns at the sweep's pace; each column it passes that differs from
  // what MPC shows is reported, its top and its bottom one after the other
  int waveChanged(char *key, int len) {
    if (loading) return 0;
    if (waveBotDue) {
      waveBotDue = false;
      int c = (waveCursor + kWaveCols - 1) % kWaveCols;
      shownBot[c] = waveBot[c];
      return snprintf(key, len, "wb_%d", c + 1) > 0;
    }
    if (waveOff) return 0;
    while (waveBudget >= 1.f) {
      int c = waveCursor;
      waveCursor = (waveCursor + 1) % kWaveCols;
      waveBudget -= 1.f;
      bool top = shownTop[c] != waveTop[c], bot = shownBot[c] != waveBot[c];
      if (top) {
        shownTop[c] = waveTop[c];
        waveBotDue = bot;
        return snprintf(key, len, "wf_%d", c + 1) > 0;
      }
      if (bot) {
        shownBot[c] = waveBot[c];
        return snprintf(key, len, "wb_%d", c + 1) > 0;
      }
    }
    return 0;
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
    waveAbort();
    if (synth) {
      joinLoader();                             // a load in flight finishes first
      delete synth;
    }
    sxxl_link_close(link, 1);
    free(oscBuf);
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
    wtOrder.clear();
    for (int id : st.wtOrdering)
      if (st.wt_list[id].category >= st.firstUserWTCategory) wtOrder.push_back(id);
    for (int id : st.wtOrdering)
      if (st.wt_list[id].category < st.firstUserWTCategory) wtOrder.push_back(id);
    pbBuild();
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
  void loadBrowsed() {
    int id = patchAt(browse);
    if (id < 0 || loading) return;
    loadedPath = synth->storage.patch_list[id].path.generic_string();
    loadedName = synth->storage.patch_list[id].name;
    joinLoader();
    waveAbort();                               // the display oscillator belongs to the patch being replaced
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
    browse = pos;
    bump();
  }
  void savePatch() {
    fs::path dir = fs::path(userDir) / "Patches" / "SurgeXXL";
    std::error_code ec;
    fs::create_directories(dir, ec);
    int n = 1;
    char name[64];
    for (; n < 1000; ++n) {
      snprintf(name, sizeof name, "SurgeXXL %03d", n);
      if (!fs::exists(dir / (std::string(name) + ".fxp"), ec)) break;
    }
    patch().name = name;
    patch().category = "SurgeXXL";
    fs::path file = dir / (std::string(name) + ".fxp");
    synth->savePatchToPath(file, false);   // no patch database (its rescan would parse every patch on the Force)
    synth->storage.refresh_patchlist();
    makeOrders();
    loadedPath = file.generic_string();
    loadedName = name;
    // browse to it in the refreshed list
    auto &st = synth->storage;
    for (int pos = 0; pos < numPatches(); ++pos)
      if (st.patch_list[patchAt(pos)].path.generic_string() == loadedPath) browse = pos;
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
    picked = asking = false, pickMsg.clear();
    undoSteps.clear(), redoSteps.clear();      // MPC's history of the taps before is about another patch
    bump();
  }

  // ---- The pop-over ----
  // The VOICE / PATCH pop-over covers any page from the triangle in its top left corner (vp_open; CLOSE). Its tabs
  // (vp_page) show BROWSE, the patch browser, or VOICE (the scenes, play mode; both have the macros). The engine reports
  // vp_view (Closed, Browse, Voice, Keys: the keyboard over BROWSE), vp_shown and vp_back, which the skin's parts are
  // shown by; MPC can't tell the plugin a page change, so the pop-over stays open over the next page as pick mode's bar
  // does.
  // The browser: SOURCE (All, Factory, User, each third-party author), TYPE (All, then the patch folders' names the
  // source has: Basses, Leads...) and the patches of both (and of the search's words), in Surge's order, each list
  // kPbRows rows at a time from pbTop. The patch list's selection is the browse position (the PATCH page's too): a patch
  // selected loads once the selection has rested kAuditionFrames (the wheel can run through a list loading only where
  // it stops). The first load since the pop-over opened keeps the sound before it (revertState), which REVERT puts back.
  // Touch: every row and column title is a pad (gen_params: pb<x>_tap_<r>, pb<x>_head), whose touch gives it MPC's
  // focus, and the data wheel then moves pb_nav, the pads' shared value. The engine tells a wheel click from a drag by
  // time: pb_nav moving within kTouchFrames of a pad's touch (or of the drag's last move) is that finger dragging, which
  // scrolls the touched column (and takes back the row the touch selected); later, it is the wheel, which steps the
  // selection of the column with the focus (pb_focus, framed: the last one touched). A title's touch only gives its
  // column the wheel. MPC's next move starts from the pb_nav it read, so the engine keeps it (navHost) and puts it back
  // to the middle near the ends.
  // Grouped (pbGrouped: OPTIONS' group by source, SOURCE All, and a TYPE or a search), the patch list has a title row
  // before each source's patches; the wheel steps over the titles.
  static bool lessNoCase(const std::string &a, const std::string &b) {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
                                        [](char x, char y) { return tolower((unsigned char)x) < tolower((unsigned char)y); });
  }
  static std::string lower(std::string s) {
    for (auto &c : s) c = (char)tolower((unsigned char)c);
    return s;
  }
  // a patch category's source and type: a factory category is its type ("Basses"; "Tutorials/Formula Modulator":
  // Tutorials), a third-party one "<author>/<type>", a user one the folder under the user's Patches
  void sourceAndType(int cat, std::string &src, std::string &type) {
    auto &st = synth->storage;
    std::string name = cat >= 0 && cat < (int)st.patch_category.size() ? st.patch_category[cat].name : "";
    std::string first = name.substr(0, name.find('/')), rest;
    if (name.find('/') != std::string::npos) rest = name.substr(name.find('/') + 1), rest = rest.substr(0, rest.find('/'));
    if (cat >= st.firstUserCategory) src = "User", type = first;
    else if (cat >= st.firstThirdPartyCategory) src = first, type = rest;
    else src = "Factory", type = first;
    if (type.empty() || type == "_Unsorted") type = "Unsorted";
    if (type == "Bass") type = "Basses";       // one author's single "Bass" among 30 "Basses"
  }
  // every patch's source and type, the lists anew (after a rescan, a SAVE): the same source and type stay selected
  void pbBuild() {
    std::string keepS = pbSrc < (int)pbSources.size() ? pbSources[pbSrc] : "", keepT = pbTypeName(pbType);
    auto &pl = synth->storage.patch_list;
    std::vector<std::string> authors, types;
    bool user = false;
    std::vector<std::string> ps(numPatches()), pt(numPatches());
    nameLower.assign(numPatches(), "");
    for (int pos = 0; pos < numPatches(); ++pos) {
      sourceAndType(pl[patchAt(pos)].category, ps[pos], pt[pos]);
      nameLower[pos] = lower(pl[patchAt(pos)].name);
      if (ps[pos] == "User") user = true;
      else if (ps[pos] != "Factory" && std::find(authors.begin(), authors.end(), ps[pos]) == authors.end()) authors.push_back(ps[pos]);
      if (std::find(types.begin(), types.end(), pt[pos]) == types.end()) types.push_back(pt[pos]);
    }
    std::sort(authors.begin(), authors.end(), lessNoCase);
    std::sort(types.begin(), types.end(), lessNoCase);
    pbSources = {"All", "Factory"};
    if (user) pbSources.push_back("User");
    pbSources.insert(pbSources.end(), authors.begin(), authors.end());
    pbTypeNames = types;
    posSource.assign(numPatches(), 0), posType.assign(numPatches(), 0);
    for (int pos = 0; pos < numPatches(); ++pos) {
      posSource[pos] = (int)(std::find(pbSources.begin(), pbSources.end(), ps[pos]) - pbSources.begin());
      posType[pos] = (int)(std::find(types.begin(), types.end(), pt[pos]) - types.begin());
    }
    auto s = std::find(pbSources.begin(), pbSources.end(), keepS);
    pbSrc = s == pbSources.end() ? 0 : (int)(s - pbSources.begin());
    pbFilter(keepT);
  }
  std::string pbTypeName(int t) {
    if (t < 0 || t >= (int)pbTypes.size()) return "";
    return pbTypes[t] < 0 ? "All" : pbTypeNames[pbTypes[t]];
  }
  bool pbGrouped() {
    return pbGroup && pbSrc == 0 && pbType < (int)pbTypes.size() && (pbTypes[pbType] >= 0 || !pbWords.empty());
  }
  bool pbMatch(int pos) {                      // every word of the search in the patch's name
    for (auto &w : pbWords)
      if (nameLower[pos].find(w) == std::string::npos) return false;
    return true;
  }
  // the selected source's types and the patches of its selected type and the search (keepType still selected if the
  // source has it), grouped by source if pbGrouped()
  void pbFilter(const std::string &keepType) {
    std::vector<int> ts;
    for (int pos = 0; pos < numPatches(); ++pos)
      if ((pbSrc == 0 || posSource[pos] == pbSrc) && std::find(ts.begin(), ts.end(), posType[pos]) == ts.end())
        ts.push_back(posType[pos]);
    std::sort(ts.begin(), ts.end());           // (pbTypeNames is sorted)
    pbTypes = {-1};
    pbTypes.insert(pbTypes.end(), ts.begin(), ts.end());
    pbType = 0;
    for (int t = 0; t < (int)pbTypes.size(); ++t)
      if (pbTypeName(t) == keepType) pbType = t;
    std::vector<int> hits;
    for (int pos = 0; pos < numPatches(); ++pos)
      if ((pbSrc == 0 || posSource[pos] == pbSrc) && (pbTypes[pbType] < 0 || posType[pos] == pbTypes[pbType]) &&
          pbMatch(pos))
        hits.push_back(pos);
    pbPatches = (int)hits.size();
    pbInGroup.assign(pbSources.size(), 0);
    pbList.clear();
    if (pbGrouped()) {
      std::vector<std::vector<int>> by(pbSources.size());
      for (int pos : hits) by[posSource[pos]].push_back(pos);
      for (int s = 1; s < (int)by.size(); ++s)
        if (!by[s].empty()) {
          pbList.push_back(-1 - s);
          pbList.insert(pbList.end(), by[s].begin(), by[s].end());
          pbInGroup[s] = (int)by[s].size();
        }
    } else {
      pbList = hits;
    }
    for (int l = 0; l < 3; ++l) pbTop[l] = clampi(pbTop[l], 0, pbMaxTop(l));
    int sel = pbSel(2);                        // the patch list from the browsed patch, else from its start
    pbTop[2] = sel >= 0 ? clampi(sel - 1, 0, pbMaxTop(2)) : 0;
    pbShow(0), pbShow(1), pbShow(2);
    for (int l = 0; l < 3; ++l) pbBarSync(l);
  }
  // the browsed patch's source and type selected (the pop-over opening on a patch the lists don't have)
  void pbFromBrowse() {
    if (browse < 0 || browse >= numPatches()) return;
    pbSrc = posSource[browse];
    pbWantType = pbTypeNames[posType[browse]];
    pbFilter(pbWantType);
    pbFresh = false;
  }
  int pbCount(int l) { return l == 0 ? (int)pbSources.size() : l == 1 ? (int)pbTypes.size() : (int)pbList.size(); }
  int pbMaxTop(int l) { return std::max(0, pbCount(l) - kPbRows); }
  bool pbPickable(int l, int idx) { return idx >= 0 && idx < pbCount(l) && (l < 2 || pbList[idx] >= 0); }
  int pbSel(int l) {
    if (l == 0) return pbSrc;
    if (l == 1) return pbType;
    auto it = std::find(pbList.begin(), pbList.end(), browse);
    return it == pbList.end() ? -1 : (int)(it - pbList.begin());
  }
  bool browsing() const { return vpView == 1; }
  // the row lit for list l: the selection's (1..kPbRows), none (0) if it is not among the rows shown (or BROWSE isn't)
  int pbRow(int l) {
    int sel = pbSel(l);
    if (!browsing() || sel < pbTop[l] || sel >= pbTop[l] + kPbRows) return 0;
    return sel - pbTop[l] + 1;
  }
  void pbShow(int l) {                         // the rows shown so that the selection is among them (and its title)
    int sel = pbSel(l);
    if (sel < 0) return;
    if (sel < pbTop[l]) pbTop[l] = sel;
    else if (sel >= pbTop[l] + kPbRows) pbTop[l] = sel - kPbRows + 1;
    if (l == 2 && sel == pbTop[2] && sel > 0 && pbList[sel - 1] < 0) pbTop[2] = sel - 1;
    pbBarSync(l);
  }
  // the scroll bar for the rows shown: its thumb from the first row's place in the list to the last's (at least two of
  // the Q edge positions long). pb<x>_bar: the top's frame, PB_BAR_FRAMES - 1 at the bar's top .. 1 at its bottom;
  // pb<x>_bar_end: the end's, 1 at the top .. PB_BAR_FRAMES - 1 at the bottom; both 0 (no bar) if the rows all fit
  static constexpr int kBarQ = PB_BAR_FRAMES - 2;
  void pbBarSync(int l) {
    int cnt = pbCount(l), m = pbMaxTop(l);
    if (!m) {
      pbBarV[l] = pbBarEnd[l] = 0;
      return;
    }
    int qb = clampi((int)lroundf((float)(pbTop[l] + kPbRows) / cnt * kBarQ), 2, kBarQ);
    int qa = std::min((int)lroundf((float)pbTop[l] / cnt * kBarQ), qb - 2);
    pbBarV[l] = (float)(PB_BAR_FRAMES - 1 - qa) / (PB_BAR_FRAMES - 1);
    pbBarEnd[l] = (float)(qb + 1) / (PB_BAR_FRAMES - 1);
  }
  // a host set of a scroll bar (a drag on its thumb, or MPC's echo of the value reported): the rows shown follow
  void pbSetBar(int l, float v) {
    if (fabsf(v - pbBarV[l]) < 1e-5f) return;
    int m = pbMaxTop(l);
    float lo = 1.f / (PB_BAR_FRAMES - 1);
    if (!m || v < lo) restDue[P_PBS_BAR + l * kPadStride] = true;   // (back to no bar, or to the bottom's frame)
    if (m) {
      float qa = (PB_BAR_FRAMES - 1) * (1.f - v);                     // the thumb's top, 0 at the bar's top
      pbTop[l] = clampi((int)lroundf(qa / kBarQ * pbCount(l)), 0, m);
      pbBarSync(l);
      pbBarV[l] = std::max(v, lo);
    }
    pbOpts = false;
    bump();
  }
  void pbScroll(int l, int rows) {
    pbTop[l] = clampi(pbTop[l] + rows, 0, pbMaxTop(l));
    pbBarSync(l);
  }
  static int pbSelParam(int l) { return l == 0 ? P_PBS_SEL : l == 1 ? P_PBT_SEL : P_PBP_SEL; }
  static int pbListOf(int i) {
    if (i >= P_PBS_1 && i <= P_PBS_DN) return 0;
    if (i >= P_PBT_1 && i <= P_PBT_DN) return 1;
    if (i >= P_PBP_1 && i <= P_PBP_DN) return 2;
    return -1;
  }
  // the pads' parameters: per column (s, t, p) its rows' taps, its title's, its scroll bar
  static constexpr int kPadStride = P_PBT_TAP_1 - P_PBS_TAP_1;
  static constexpr int kRowKindStride = P_PBP_KIND_2 - P_PBP_KIND_1;
  void pbSelect(int l, int idx) {
    if (l == 0) {
      pbSrc = idx;
      pbFilter(pbWantType);
    } else if (l == 1) {
      pbType = idx;
      pbWantType = pbTypeName(pbType);
      pbFilter(pbWantType);
    } else {
      browse = pbList[idx];
      auditionDue = true, auditionAt = frames + kAuditionFrames;
    }
    pbShow(l);
    bump();
  }
  void pbFocusOn(int l) {
    pbFocus = l + 1, pbLastFocus = pbFocus, pbOpts = false;
  }
  // a touch on row r (0-based) of column l: the column takes the wheel; a row with something on it is selected (taken
  // back if the touch turns out to be a drag)
  void pbTap(int l, int r) {
    pbFocusOn(l);
    touch = Touch();
    touch.col = l, touch.at = frames;
    int idx = pbTop[l] + r;
    if (pbPickable(l, idx) && idx != pbSel(l)) {
      touch.undo = true;
      touch.prevSel = pbSel(l), touch.prevBrowse = browse, touch.prevType = pbWantType;
      touch.prevDue = auditionDue, touch.prevAt = auditionAt;
      pbSelect(l, idx);
    }
    bump();
  }
  void pbHead(int l) {                         // a column title's touch: the wheel, nothing else (a drag scrolls)
    pbFocusOn(l);
    touch = Touch();
    touch.col = l, touch.at = frames;
    bump();
  }
  void pbUntap() {                             // a drag: the selection as before its touch, the rows as dragged
    if (!touch.undo) return;
    touch.undo = false;
    int l = touch.col, top = pbTop[l];
    if (l == 2) {
      if (!auditionDue) return;                // (loaded already: it stays)
      browse = touch.prevBrowse, auditionDue = touch.prevDue, auditionAt = touch.prevAt;
      return;
    }
    if (touch.prevSel < 0) return;
    pbWantType = touch.prevType;
    if (l == 0) pbSrc = touch.prevSel, pbFilter(pbWantType);
    else pbType = touch.prevSel, pbFilter(pbTypeName(pbType));
    pbTop[l] = top;
    pbBarSync(l);
  }
  // the wheel: steps (a click each) of the selection in column l, over the titles; with nothing selected the first
  // step selects the first row shown
  void pbStep(int l, int steps) {
    int cnt = pbCount(l), sel = pbSel(l), dir = steps > 0 ? 1 : -1, idx = sel;
    if (!cnt || !steps) return;
    if (sel < 0) {
      idx = pbTop[l];
      while (idx < cnt && !pbPickable(l, idx)) ++idx;
      if (idx >= cnt) return;
      steps -= dir;
    }
    for (int k = 0; k < abs(steps); ++k) {
      int j = idx + dir;
      while (j >= 0 && j < cnt && !pbPickable(l, j)) j += dir;
      if (j < 0 || j >= cnt) break;
      idx = j;
    }
    if (idx != sel) pbSelect(l, idx);
    else pbShow(l);
  }
  // a host set of pb_nav: MPC's read-back plus the wheel's or the drag's move (or its echo of the value reported)
  void pbNav(float v) {
    float d = v - navHost;
    navHost = v;
    if (v < 0.2f || v > 0.8f) navHost = 0.5f, restDue[P_PB_NAV] = true;   // room both ways for the next moves
    if (fabsf(d) < 1e-5f || fabsf(d) > 0.3f) return;                       // an echo, or from a value not ours
    if (touch.col >= 0 && frames - touch.at < kTouchFrames) {               // the finger dragging
      touch.at = frames;
      touch.moved += fabsf(d) * kDragRows;
      if (touch.moved >= 0.5f) pbUntap();
      touch.acc += d * kDragRows;
      int rows = (int)(touch.acc + (touch.acc > 0 ? 1e-4f : -1e-4f));   // (toward 0: the rest waits for the next move)
      if (rows) touch.acc -= rows, pbScroll(touch.col, rows);
    } else {                                   // the wheel
      touch.col = -1;
      int l = (pbFocus ? pbFocus : pbLastFocus) - 1;
      pbFocusOn(l);
      int steps = (int)lroundf(d / kWheelStep);
      pbStep(l, steps ? steps : (d > 0 ? 1 : -1));
    }
    bump();
  }
  // a push of the wheel: SOURCE and TYPE give it to the next column, PATCHES loads the selected patch now
  void pbPush() {
    int l = (pbFocus ? pbFocus : pbLastFocus) - 1;
    if (l < 2) {
      pbFocusOn(l + 1);
    } else {
      pbFocusOn(2);
      int id = patchAt(browse);
      if (pbSel(2) >= 0 && id >= 0 && synth->storage.patch_list[id].path.generic_string() != loadedPath)
        auditionDue = true, auditionAt = frames;
    }
    bump();
  }
  void pbPage(int l, int dir) {
    pbFocusOn(l);
    pbScroll(l, dir * kPbRows);
    bump();
  }
  std::string pbRowText(int l, int r) {
    int idx = pbTop[l] + r;
    if (l == 2 && !pbCount(2) && r == 0) return pbWords.empty() ? "" : "No patch has \"" + pbFind + "\"";
    if (idx < 0 || idx >= pbCount(l)) return "";
    if (l == 0) return pbSources[idx];
    if (l == 1) return pbTypeName(idx);
    if (pbList[idx] < 0) return "";
    int id = patchAt(pbList[idx]);
    return id >= 0 ? synth->storage.patch_list[id].name : "";
  }
  // row r of the patch list: what it is (gen_params PB_KINDS: Plain, Title, Member, Last), its title's text, its info
  int pbKind(int r) {
    int idx = pbTop[2] + r;
    if (!browsing() || idx >= pbCount(2)) return 0;
    if (pbList[idx] < 0) return 1;
    if (!pbGrouped()) return 0;
    return idx + 1 >= pbCount(2) || pbList[idx + 1] < 0 ? 3 : 2;
  }
  std::string pbHeadText(int r) {
    int idx = pbTop[2] + r;
    if (idx < 0 || idx >= pbCount(2) || pbList[idx] >= 0) return "";
    int s = -1 - pbList[idx];
    return pbSources[s] + "   " + std::to_string(pbInGroup[s]);
  }
  std::string pbInfoText(int r) {             // what the lists don't say: the source (unless grouped), the type
    int idx = pbTop[2] + r;
    if (!pbInfo || idx < 0 || idx >= pbCount(2) || pbList[idx] < 0) return "";
    std::string s;
    if (pbSrc == 0 && !pbGrouped()) s = pbSources[posSource[pbList[idx]]];
    if (pbTypes[pbType] < 0) s += (s.empty() ? "" : ", ") + pbTypeNames[posType[pbList[idx]]];
    return s;
  }
  std::string pbPos() { return std::to_string(pbPatches); }
  // the search: its words, the patch list anew
  void pbSetFind(const std::string &s) {
    pbFind = s;
    pbWords.clear();
    std::string w, ls = lower(s);
    for (char c : ls + " ")
      if (c == ' ') {
        if (!w.empty()) pbWords.push_back(w), w.clear();
      } else {
        w += c;
      }
    pbFilter(pbTypeName(pbType));
  }
  // browser.conf (the user folder): the options, the same for every instance
  void pbLoadConf() {
    if (FILE *f = fopen((userDir + "/browser.conf").c_str(), "r")) {
      char line[128], v[16];
      while (fgets(line, sizeof line, f)) {
        if (sscanf(line, " group_by_source = %15s", v) == 1) pbGroup = !strcmp(v, "on");
        else if (sscanf(line, " source_and_type = %15s", v) == 1) pbInfo = !strcmp(v, "on");
      }
      fclose(f);
    }
  }
  void pbSaveConf() {
    if (FILE *f = fopen((userDir + "/browser.conf").c_str(), "w")) {
      fprintf(f, "# SurgeXXL: the patch browser's OPTIONS (the pop-over's BROWSE), the same for every instance.\n"
                 "# group_by_source: with SOURCE All and a TYPE or a search, each source's patches under its name\n"
                 "group_by_source = %s\n"
                 "# source_and_type: on each patch's row, its source and type where the lists don't say them\n"
                 "source_and_type = %s\n", pbGroup ? "on" : "off", pbInfo ? "on" : "off");
      fclose(f);
    }
  }
  // ---- the on-screen keyboard (vp_view Keys): for the search now; SAVE AS and the patch's name and notes later ----
  static const char *kbKeyName(int n) {
    static const char *keys[] = KB_KEYS;
    return n >= 1 && n <= KB_KEY_COUNT ? keys[n - 1] : "";
  }
  void kbOpen() {
    kbText = pbFind, kbShift = 0, pbOpts = false;
    vpView = 3;
    bump();
  }
  void kbKey(int n) {
    std::string k = kbKeyName(n);
    if (k == "DEL") {
      if (!kbText.empty()) kbText.pop_back();
    } else if (k == "CLEAR") {
      kbText.clear();
    } else if (k == "SHIFT") {
      kbShift = (kbShift + 1) % 3;
    } else if (k == "DONE") {
      vpView = vpPage;
    } else if (kbText.size() < kKbMax && (k == "SPACE" || k.size() == 1)) {
      char c = k == "SPACE" ? ' ' : k[0];
      if (isalpha((unsigned char)c)) {
        c = (char)(kbShift ? toupper((unsigned char)c) : tolower((unsigned char)c));
        if (kbShift == 1) kbShift = 0;
      }
      kbText += c;
    }
    if (kbText != pbFind) pbSetFind(kbText);   // the list follows the typing
    bump();
  }
  std::string kbInfo() {
    if (pbWords.empty()) return "Type a part of a patch name";
    if (!pbPatches) return "No patch found";
    return pbPatches == 1 ? "1 patch found" : std::to_string(pbPatches) + " patches found";
  }
  void vpToggle(bool open) {
    if (open == (vpView != 0)) return;
    vpView = open ? vpPage : 0;
    pbFocus = 0, pbOpts = false, touch = Touch();   // the wheel's column framed again once a pad has the focus
    if (open) {
      revertArmed = true, armBrowse = browse;  // the next patch loaded keeps the sound (and selection) before it
      if (pbFresh || pbSel(2) < 0) pbFromBrowse();
      pbShow(2);
    }
    bump();
  }
  // after each block: the selected patch loads once the selection has rested
  void auditionTick() {
    if (!auditionDue || loading || frames < auditionAt) return;
    auditionDue = false;
    int id = patchAt(browse);
    if (id < 0 || synth->storage.patch_list[id].path.generic_string() == loadedPath) return;
    if (revertArmed) {
      revertState = stateString();     // (its browse position is already the new patch's: revertBrowse is the old)
      haveRevert = !revertState.empty(), revertArmed = false, revertBrowse = armBrowse;
    }
    loadBrowsed();
  }
  void revert() {
    if (!haveRevert) return;
    auditionDue = false;
    finishLoad(true);
    setState(revertState.c_str());
    haveRevert = false, revertArmed = true, loadedPath.clear();
    browse = armBrowse = revertBrowse;  // the selection as before the browsing (lit if it's in the list shown);
                                        // SOURCE and TYPE stay where the browsing was
    pbShow(2);
    sxxl::Diag::get().log("REVERT: %s", loadedName.c_str());
    bump();
  }
  // a host set of the pop-over's parameters (also while a patch loads: they don't touch the synth, but REVERT waits)
  bool vpSet(int i, float v) {
    int n = (int)lroundf(v);
    switch (i) {
      case P_VP_OPEN: if (fires(i, v)) vpToggle(vpView == 0); return true;
      case P_VP_CLOSE: if (fires(i, v)) vpToggle(false); return true;
      case P_VP_PAGE:
        vpPage = clampi(n + 1, 1, 2);
        if (vpView) vpView = vpPage;
        pbOpts = false;
        bump();
        return true;
      case P_VP_VIEW: case P_VP_SHOWN: case P_VP_BACK: case P_PB_POS: case P_PB_FOCUS: case P_PB_FIND:
      case P_PB_FIND_STATE: case P_PB_OPTS: case P_KB_TEXT: case P_KB_INFO: case P_KB_SHIFT:
      case P_PBS_BAR_END: case P_PBT_BAR_END: case P_PBP_BAR_END:
        return true;                           // the engine's to report
      case P_VP_REVERT: if (fires(i, v)) revert(); return true;
      case P_PB_NAV: pbNav(v); return true;
      case P_PB_PUSH: if (fires(i, v)) pbPush(); return true;
      case P_PB_FIND_OPEN: if (fires(i, v)) kbOpen(); return true;
      case P_PB_FIND_CLEAR: if (fires(i, v)) pbOpts = false, pbSetFind(""), bump(); return true;
      case P_PB_OPTS_TAP: if (fires(i, v)) pbOpts = !pbOpts && browsing(), bump(); return true;
      case P_PB_GROUP: case P_PB_INFO: {
        bool &opt = i == P_PB_GROUP ? pbGroup : pbInfo;
        if (opt != (n != 0)) {
          opt = n != 0;
          pbFilter(pbTypeName(pbType));
          pbSaveConf();
          bump();
        }
        return true;
      }
      case P_KB_KEY:
        if (n >= 1 && n <= KB_KEY_COUNT) {
          kbKey(n);
          restDue[i] = true;                   // back to none: the next tap of the same key sets it again
        }
        return true;
      default: break;
    }
    if (i >= P_PBS_TAP_1 && i < P_PBS_TAP_1 + 3 * kPadStride) {
      int l = (i - P_PBS_TAP_1) / kPadStride, k = (i - P_PBS_TAP_1) % kPadStride;
      if (k == kPbRows + 1) pbSetBar(l, v);
      else if (fires(i, v)) k < kPbRows ? pbTap(l, k) : pbHead(l);
      return true;
    }
    if (i >= P_PBP_KIND_1 && i < P_PBP_KIND_1 + kPbRows * kRowKindStride) return true;   // the engine's to report
    int l = pbListOf(i);
    if (l < 0) return false;
    if (i == pbSelParam(l) + 1 && fires(i, v)) pbPage(l, -1);
    else if (i == pbSelParam(l) + 2 && fires(i, v)) pbPage(l, 1);
    return true;                               // (a row's text, its selection: the engine's to report)
  }
  // what the pop-over's parameters read (-1: not one of them)
  int vpGet(int i, bool disp, char *buf, int len) {
    switch (i) {
      case P_VP_PAGE: return snprintf(buf, len, "%d", vpPage - 1);
      case P_VP_VIEW: return snprintf(buf, len, "%d", vpView);
      case P_VP_SHOWN: return snprintf(buf, len, "%d", vpView ? 1 : 0);
      case P_VP_BACK: return snprintf(buf, len, "%d", vpView && haveRevert ? 1 : 0);
      case P_PB_POS: return put(buf, len, pbPos());
      case P_VP_OPEN: case P_VP_CLOSE: case P_VP_REVERT: case P_PB_PUSH: case P_PB_FIND_OPEN: case P_PB_FIND_CLEAR:
      case P_PB_OPTS_TAP: case P_KB_KEY:
        return snprintf(buf, len, "0");
      case P_PB_NAV: return snprintf(buf, len, "%.6f", navHost);
      case P_PB_FOCUS: return snprintf(buf, len, "%d", browsing() ? pbFocus : 0);
      case P_PB_FIND: return put(buf, len, pbFind);
      case P_PB_FIND_STATE: return snprintf(buf, len, "%d", browsing() ? (pbFind.empty() ? 1 : 2) : 0);
      case P_PB_OPTS: return snprintf(buf, len, "%d", browsing() && pbOpts ? 1 : 0);
      case P_PB_GROUP: return snprintf(buf, len, "%d", pbGroup ? 1 : 0);
      case P_PB_INFO: return snprintf(buf, len, "%d", pbInfo ? 1 : 0);
      case P_KB_TEXT: return put(buf, len, kbText + "|");
      case P_KB_INFO: return put(buf, len, kbInfo());
      case P_KB_SHIFT: return snprintf(buf, len, "%d", vpView == 3 ? kbShift + 1 : 0);
      case P_PBS_BAR_END: case P_PBT_BAR_END: case P_PBP_BAR_END:
        return snprintf(buf, len, "%.6f", pbBarEnd[i - P_PBS_BAR_END]);
      default: break;
    }
    if (i >= P_PBS_TAP_1 && i < P_PBS_TAP_1 + 3 * kPadStride) {
      int l = (i - P_PBS_TAP_1) / kPadStride, k = (i - P_PBS_TAP_1) % kPadStride;
      if (k == kPbRows + 1) return snprintf(buf, len, "%.6f", pbBarV[l]);
      return snprintf(buf, len, "0");
    }
    if (i >= P_PBP_KIND_1 && i < P_PBP_KIND_1 + kPbRows * kRowKindStride) {
      int r = (i - P_PBP_KIND_1) / kRowKindStride, k = (i - P_PBP_KIND_1) % kRowKindStride;
      if (k == 0) return snprintf(buf, len, "%d", pbKind(r));
      return put(buf, len, k == 1 ? pbHeadText(r) : pbInfoText(r));
    }
    int l = pbListOf(i);
    if (l < 0) return -1;
    if (i == pbSelParam(l)) {
      if (disp) return put(buf, len, pbRowText(l, pbSel(l) - pbTop[l]));
      return snprintf(buf, len, "%d", pbRow(l));
    }
    if (i > pbSelParam(l)) return snprintf(buf, len, "0");      // up, down
    return put(buf, len, pbRowText(l, i - (pbSelParam(l) - kPbRows)));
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

  // ---- Pick mode ----
  // the routing DEPTH and CLEAR act on: in pick mode only the one a plate's tap picked
  bool modLive(ModSlot &m) { return !(pickOn && !picked) && currentMod(m); }

  // source src picked from list parameter i (page t's)
  void pickStart(int src, int i, int t) {
    pickSrc = src, pickOn = true, picked = false, learn = false, asking = false;
    pickPage = t;
    pickMsg.clear();
    pickUntil = frames;                         // a plate still lit goes out (changed())
    bump();
  }

  // the page whose source list parameter i is (-1: not one)
  static int listPageOf(int i) {
    for (int t = 0; t < kPages; ++t)
      if (kListParam[t] == i) return t;
    return -1;
  }

  // a page's source list opened or closed (mpc_engine_popup): mod_pick_src is page 0's (OSC), mod_pick_src_<t> page t's.
  // A list opened in pick mode says which page is up: CL.ALL's THIS PAGE is that one from then on.
  void popup(const char *key, int open) {
    if (strncmp(key, "mod_pick_src", 12)) return;
    listPage = !open ? -1 : key[12] == '_' ? atoi(key + 13) : 0;
    if (listPage >= kPages) listPage = -1;
    if (pickOn && listPage >= 0) pickPage = listPage;
  }

  // the Surge parameters page t's targets show now (the selected oscillator, LFO and FX slot)
  std::vector<long> pageParams(int t) {
    std::vector<long> out;
    for (int j = 0; j < kTargets; ++j)
      if (kTargetPage[j] == t)
        if (Parameter *p = resolve(kKeys[targetParam[j]])) out.push_back(p->id);
    return out;
  }

  // the open list's mark on each source: 0 no list open or no routing, 1 routings on other pages only, 2 one on this
  // page at least; + 3 for pick mode's source
  const unsigned char *srcMarkStates() {
    if (srcMarksRev == rev && srcMarksPage == listPage) return srcMarks;
    srcMarksRev = rev, srcMarksPage = listPage;
    memset(srcMarks, 0, sizeof srcMarks);
    if (listPage < 0) return srcMarks;
    auto here = pageParams(listPage);
    for (auto &m : modSlots()) {
      if (m.src < 1 || m.src > kSources) continue;
      bool h = std::find(here.begin(), here.end(), m.ptag) != here.end();
      unsigned char &s = srcMarks[m.src - 1];
      s = std::max<unsigned char>(s, h ? 2 : 1);
    }
    if (pickOn && pickSrc >= 1 && pickSrc <= kSources) srcMarks[pickSrc - 1] += 3;
    return srcMarks;
  }

  // the routings from pick mode's source
  std::vector<ModSlot> pickRoutings() {
    std::vector<ModSlot> out;
    for (auto &m : modSlots())
      if (m.src == pickSrc) out.push_back(m);
    return out;
  }

  // CL.ALL asks (mod_ask) how much: the source's routings to what this page shows (THIS PAGE) or all of them (ALL
  // PAGES), the prompt counting both; CANCEL, or anything else done in pick mode, leaves them
  std::string srcName() { return pickSrc >= 1 && pickSrc <= kSources ? kSourceNames[pickSrc - 1] : "-"; }
  bool onPage(const ModSlot &m, const std::vector<long> &page) {
    return std::find(page.begin(), page.end(), m.ptag) != page.end();
  }
  void clearAsk() {
    auto v = pickRoutings();
    if (v.empty()) {
      asking = false, pickMsg = "No " + srcName() + " routings";
    } else {
      auto page = pageParams(pickPage);
      int here = 0;
      for (auto &m : v) here += onPage(m, page);
      asking = true;
      pickMsg = "Clear " + srcName() + "?  " + std::to_string(here) + " on " + kPageNames[pickPage] + ", " +
                std::to_string(v.size()) + " in all";
    }
    bump();
  }
  void clearScope(bool every) {
    if (!asking) return;
    auto page = pageParams(pickPage);
    int n = 0;
    for (auto &m : pickRoutings())
      if (every || onPage(m, page)) synth->clearModulation(m.ptag, (modsources)m.src, m.srcScene, m.index, true), ++n;
    asking = false;
    ModSlot sel;
    picked = picked && currentMod(sel) && sel.src == pickSrc;   // the selected routing may have gone
    pickMsg = "Removed " + std::to_string(n) + " " + srcName() + (n == 1 ? " routing" : " routings");
    bump();
  }
  void disarm() {
    if (asking) asking = false, pickMsg.clear();
  }
  bool pickSelected(ModSlot &m) { return pickOn && picked && currentMod(m) && m.src == pickSrc; }

  // a tap on target n's plate: the routing from the picked source to it, made at kNewDepth unless there is one already
  // (then it is selected); either way it becomes the one DEPTH and CLEAR act on, and the plate flashes
  void pickTarget(int n) {
    asking = false;
    pickPage = kTargetPage[n - 1];              // the page that is up: CL.ALL's THIS PAGE
    pickShown = n, pickUntil = frames + kFlashFrames;
    Parameter *p = resolve(kKeys[targetParam[n - 1]]);
    if (!p || p->ctrltype == ct_none || !synth->isValidModulation(p->id, (modsources)pickSrc)) {
      pickMsg = srcName() + " can't modulate " + (p ? p->get_full_name() : "this");
      picked = false;
      bump();
      return;
    }
    auto find = [&]() {
      auto v = modSlots();
      for (size_t i = 0; i < v.size(); ++i)
        if (v[i].ptag == p->id && v[i].src == pickSrc && v[i].index == 0) return (int)i;
      return -1;
    };
    int at = find();
    if (at < 0) {
      synth->setModDepth01(p->id, (modsources)pickSrc, scene(), 0, kNewDepth);
      at = find();
    }
    if (at >= 0) modSlot = at;
    picked = at >= 0;
    pickMsg.clear();
    bump();
  }

  std::string pickPrompt() {
    if (!pickOn) return "";
    if (!pickMsg.empty()) return pickMsg;
    ModSlot m;
    if (picked && currentMod(m)) return srcName() + "  >  " + paramName(m.ptag);
    return srcName() + ": tap a control";
  }

  // what each target's mark shows, worked out again when the display changes (rev): the selected oscillator, LFO, FX
  // slot and scene change which Surge parameter a control is, and a routing made or cleared bumps rev too
  const unsigned char *markStates() {
    if (marksRev == rev) return marks;
    marksRev = rev;
    auto v = modSlots();
    ModSlot sel;
    long selTag = pickSelected(sel) ? sel.ptag : -1;
    for (int j = 0; j < kTargets; ++j) {
      Parameter *p = resolve(kKeys[targetParam[j]]);
      int s = 0;
      if (!p || p->ctrltype == ct_none) {
        s = pickOn ? 3 : 0;
      } else {
        bool any = false, mine = false;
        for (auto &m : v)
          if (m.ptag == p->id) any = true, mine = mine || m.src == pickSrc;
        if (pickOn && !synth->isValidModulation(p->id, (modsources)pickSrc)) s = 3;
        else if (p->id == selTag) s = 4;
        else if (pickOn && mine) s = 2;
        else if (any) s = 1;
      }
      marks[j] = (unsigned char)s;
    }
    return marks;
  }

  // ---- The MOD list ----
  // The MOD page lists the routings modSlots() has (the edited scene's and the global ones it plays), sorted by target,
  // in the pages' order: Surge's control group (oscillators, mixer, filters, envelopes, LFOs, FX, then the global and
  // scene-wide ones the PATCH page has; Surge numbers those first), within it Surge's parameter order, then by source:
  // a routing re-routed from another source stays among its target's. kRows rows show from mlTop; the selection is a routing,
  // kept in view (paging moves it to the first row shown), and follows a touch of a row's source or depth.
  int mlGroup(long ptag) {
    if (ptag < 0 || ptag >= (long)patch().param_ptr.size()) return endCG;
    int g = patch().param_ptr[ptag]->ctrlgroup;
    return g == cg_GLOBAL ? endCG : g;           // PATCH's (the last page with targets) after FX
  }
  std::vector<ModSlot> mlSlots() {
    auto v = modSlots();
    std::stable_sort(v.begin(), v.end(), [this](const ModSlot &a, const ModSlot &b) {
      int ga = mlGroup(a.ptag), gb = mlGroup(b.ptag);
      return ga != gb ? ga < gb : a.ptag != b.ptag ? a.ptag < b.ptag : a.src != b.src ? a.src < b.src : a.index < b.index;
    });
    return v;
  }
  // row r's (0-based, on the page) routing
  bool mlRow(int r, ModSlot &m) {
    auto v = mlSlots();
    int at = mlTop + r;
    if (r < 0 || r >= kRows || at >= (int)v.size()) return false;
    m = v[at];
    return true;
  }
  // the selected routing's position in mlSlots() (-1: none), mlTop and the selection made to fit the list as it is now
  int mlFix() {
    auto v = mlSlots();
    int n = (int)v.size();
    mlTop = clampi(std::min(mlTop, n - 1), 0, std::max(0, n - 1));
    int at = -1;
    for (int j = 0; mlHasSel && j < n; ++j)
      if (sameSlot(v[j], mlSelM)) at = j;
    if (at < 0 && n) at = clampi(mlTop, 0, n - 1), mlSelM = v[at], mlHasSel = true;   // gone: the first row shown
    if (!n) mlHasSel = false;
    if (at >= 0 && (at < mlTop || at >= mlTop + kRows)) at = mlTop, mlSelM = v[at];
    return at;
  }
  void mlSelect(int r) {
    ModSlot m;
    if (mlRow(r, m) && !(mlHasSel && sameSlot(m, mlSelM))) mlSelM = m, mlHasSel = true, bump();
  }
  void mlPage(int dir) {
    int n = (int)mlSlots().size();
    int top = clampi(mlTop + dir * kRows, 0, std::max(0, (n - 1) / kRows * kRows));
    if (top == mlTop) return;
    mlTop = top;
    if (mlFix() >= 0 && mlTop < n) mlSelM = mlSlots()[mlTop];   // the first row shown
    bump();
  }
  static int mlRowOf(int i) { return i >= P_ML_ROW_1 && i < P_ML_ROW_1 + kRows * kRowStride ? (i - P_ML_ROW_1) / kRowStride : -1; }
  static bool mlSrcParam(int i) { return mlRowOf(i) >= 0 && (i - P_ML_ROW_1) % kRowStride == P_ML_SRC_1 - P_ML_ROW_1; }
  std::string srcNameOf(int src) {
    if (src >= 1 && src <= kSources) return kSourceNames[src - 1];
    return src >= 0 && src < n_modsources ? modsource_names[src] : "-";
  }
  // a pick in row r's source list: the routing from source src instead, at the same depth to the same target
  void mlReroute(int r, int src) {
    mlAsk = false;
    ModSlot m;
    if (!mlRow(r, m)) return;
    mlSelM = m, mlHasSel = true;
    if (src < 1 || src > kSources || src == m.src) return bump();
    if (!synth->isValidModulation(m.ptag, (modsources)src)) {
      mlMsg = srcNameOf(src) + " can't modulate " + paramName(m.ptag);
      return bump();
    }
    for (auto &o : modSlots())
      if (o.ptag == m.ptag && o.src == src && o.index == 0) {
        mlMsg = srcNameOf(src) + " modulates it already";
        return bump();
      }
    float d = synth->getModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index);
    synth->clearModulation(m.ptag, (modsources)m.src, m.srcScene, m.index, true);
    synth->setModDepth01(m.ptag, (modsources)src, scene(), 0, d);
    for (auto &o : modSlots())
      if (o.ptag == m.ptag && o.src == src && o.index == 0) mlSelM = o;
    mlMsg = srcNameOf(m.src) + " > " + srcNameOf(src);
    bump();
  }
  void mlClear() {
    mlAsk = false;
    ModSlot m;
    if (mlFix() < 0 || !mlHasSel) return bump();
    m = mlSelM;
    synth->clearModulation(m.ptag, (modsources)m.src, m.srcScene, m.index, true);
    mlMsg = "Removed " + srcNameOf(m.src) + " > " + paramName(m.ptag);
    mlFix();
    bump();
  }
  void mlClearAll(bool yes) {
    auto v = mlSlots();
    if (!yes) {                                  // CLEAR ALL: the question first
      mlAsk = !v.empty();
      mlMsg = v.empty() ? "No routings" : "Clear all " + std::to_string(v.size()) + (v.size() == 1 ? " routing?" : " routings?");
      return bump();
    }
    if (!mlAsk) return;
    for (auto &m : v) synth->clearModulation(m.ptag, (modsources)m.src, m.srcScene, m.index, true);
    mlAsk = false, mlHasSel = false, mlTop = 0;
    mlMsg = "Removed " + std::to_string(v.size()) + (v.size() == 1 ? " routing" : " routings");
    bump();
  }
  std::string mlInfo() {
    if (pickOn && !mlAsk) return pickPrompt() + (pickPage == 5 && !picked ? " on any page" : "");
    return mlMsg;
  }

  // ---- triggers ----
  static bool isTrigger(int i) {
    switch (i) {
      case P_WT_PREV: case P_WT_NEXT: case P_WT_CAT_PREV: case P_WT_CAT_NEXT: case P_WT_RESCAN:
      case P_PATCH_PREV: case P_PATCH_NEXT: case P_CAT_PREV: case P_CAT_NEXT: case P_PATCH_LOAD: case P_PATCH_SAVE:
      case P_PANIC: case P_MOD_LEARN: case P_MOD_CLEAR: case P_MOD_DONE: case P_MOD_CLEAR_ALL:
      case P_MOD_CLEAR_HERE: case P_MOD_CLEAR_EVERY: case P_MOD_ASK_CANCEL: case P_WAVE_TAP:
      case P_ML_UP: case P_ML_DOWN: case P_ML_CLEAR: case P_ML_CLEAR_ALL: case P_ML_YES: case P_ML_NO:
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
      case P_PATCH_PREV: browse = clampi(browse - 1, 0, numPatches() - 1); bump(); break;
      case P_PATCH_NEXT: browse = clampi(browse + 1, 0, numPatches() - 1); bump(); break;
      case P_CAT_PREV: stepCategory(-1); break;
      case P_CAT_NEXT: stepCategory(1); break;
      case P_PATCH_LOAD: loadBrowsed(); break;
      case P_PATCH_SAVE: savePatch(); break;
      case P_PANIC: synth->allNotesOff(); break;
      case P_WAVE_TAP: waveTap(); break;
      case P_MOD_LEARN: learn = !learn; modMsg = learn ? "Touch a control to modulate" : ""; bump(); break;
      case P_MOD_CLEAR: {
        ModSlot m;
        if (pickOn) disarm();
        if (modLive(m)) {
          synth->clearModulation(m.ptag, (modsources)m.src, m.srcScene, m.index, true);
          if (pickOn) picked = false, pickMsg = "Removed: " + paramName(m.ptag);
        }
        bump();
        break;
      }
      case P_MOD_CLEAR_ALL: if (pickOn) clearAsk(); break;
      case P_MOD_CLEAR_HERE: clearScope(false); break;
      case P_MOD_CLEAR_EVERY: clearScope(true); break;
      case P_MOD_ASK_CANCEL: disarm(); bump(); break;
      case P_MOD_DONE: pickOn = picked = asking = false, pickMsg.clear(), pickUntil = frames; bump(); break;
      case P_ML_UP: mlPage(-1); break;
      case P_ML_DOWN: mlPage(1); break;
      case P_ML_CLEAR: mlClear(); break;
      case P_ML_CLEAR_ALL: mlClearAll(false); break;
      case P_ML_YES: mlClearAll(true); break;
      case P_ML_NO: mlAsk = false, mlMsg.clear(); bump(); break;
      default: break;
    }
  }

  // ---- Undo ----
  // MPC's UNDO (a Force, 2026-12-02) undoes a parameter a tap or a Q-Link changed by setting it back to its value before;
  // what the plugin reports itself it doesn't record. Pick mode's taps (a source in a list, a plate, CLEAR, CL.ALL and
  // its answers, DONE; the MOD page's CLEAR too) are reported back at a rest after each tap, so MPC's UNDO of one sets
  // it back to the rest it had before, and its REDO to the tap's value again. Each is a step here: the routings and pick
  // mode's state before and after it. MPC sends an UNDO only if it changes the value (a Force, 2026-12-02: rests of 0
  // every time, and UNDO never came), so the rests take turns: 0 and a second (restValue), the other one after each tap.
  // A rest other than the one reported takes back the last step if it was that parameter's (the same one is an echo);
  // the tap's value again, with the routings as that step found them, redoes it (a new tap of the same thing would do
  // the same). DEPTH is MPC's own: its UNDO sets the depth back, on the routing selected then, which the
  // steps after it put back first.
  static bool undoable(int i) {
    switch (i) {
      case P_MOD_PICK: case P_MOD_CLEAR: case P_MOD_CLEAR_ALL: case P_MOD_CLEAR_HERE: case P_MOD_CLEAR_EVERY:
      case P_MOD_ASK_CANCEL: case P_MOD_DONE:
      case P_ML_CLEAR: case P_ML_CLEAR_ALL: case P_ML_YES: case P_ML_NO:
        return true;
      default:
        return listPageOf(i) >= 0 || mlSrcParam(i);
    }
  }

  std::vector<Route> routes() {
    std::vector<Route> out;
    for (auto &m : modSlots()) out.push_back({m, synth->getModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index)});
    return out;
  }
  static bool sameSlot(const ModSlot &a, const ModSlot &b) {
    return a.ptag == b.ptag && a.src == b.src && a.srcScene == b.srcScene && a.index == b.index;
  }
  static bool sameRoutes(const std::vector<Route> &a, const std::vector<Route> &b) {
    if (a.size() != b.size()) return false;
    for (auto &r : a) {
      auto it = std::find_if(b.begin(), b.end(), [&](const Route &q) { return sameSlot(q.m, r.m); });
      if (it == b.end() || fabsf(it->depth - r.depth) > 1e-4f) return false;
    }
    return true;
  }
  // the routings from what step `from` left to what `to` had: those not in `to` cleared, the others at its depths
  void applyRoutes(const std::vector<Route> &from, const std::vector<Route> &to) {
    for (auto &r : from)
      if (std::none_of(to.begin(), to.end(), [&](const Route &q) { return sameSlot(q.m, r.m); }))
        synth->clearModulation(r.m.ptag, (modsources)r.m.src, r.m.srcScene, r.m.index, true);
    for (auto &r : to) synth->setModDepth01(r.m.ptag, (modsources)r.m.src, r.m.srcScene, r.m.index, r.depth);
  }
  PickState pickState() {
    PickState st{pickOn, false, asking, mlAsk, pickSrc, pickPage, {-1, 0, 0, 0}, pickMsg};
    ModSlot m;
    if (picked && currentMod(m)) st.picked = true, st.sel = m;
    return st;
  }
  void setPickState(const PickState &st) {
    pickOn = st.on, asking = st.asking, mlAsk = st.mlAsk, pickSrc = st.src, pickPage = st.page, pickMsg = st.msg, picked = false;
    if (st.picked) {
      auto v = modSlots();
      for (size_t j = 0; j < v.size(); ++j)
        if (sameSlot(v[j], st.sel)) modSlot = (int)j, picked = true;
    }
    pickUntil = frames;                         // no plate lit
  }

  // a host set of an undoable parameter i: a tap (its step recorded), MPC's echo of the 0 reported (nothing), or MPC's
  // UNDO / REDO of a tap
  // every set of a pick mode parameter goes to surgexxl.log (sxxl::Diag), to see on a device what MPC's UNDO and REDO
  // send: the time, the parameter, the value, and what the engine made of it
  void undoTrace(int i, float v, const char *what) {
    sxxl::Diag::get().log("undo: %.3f s %s = %g: %s (steps %zu, redo %zu)", frames / 44100.0, kKeys[i].key, v, what,
                          undoSteps.size(), redoSteps.size());
  }
  // an undoable parameter's second rest: a trigger's UNDO_REST, a list's or mod_pick's last option ("Rest")
  static int restOpt(int i) { return i == P_MOD_PICK ? kTargets + 1 : kSources + 1; }
  float restValue(int i) const { return restB[i] ? (isTrigger(i) ? UNDO_REST : (float)restOpt(i)) : 0.f; }
  void undoableSet(int i, float v) {
    int n = (int)lroundf(v);
    bool trig = isTrigger(i);
    if (trig ? v < 0.5f : (n == 0 || n == restOpt(i))) {
      if (trig) trigLast[i] = v;
      bool b = trig ? v > 0.5f * UNDO_REST : n != 0;
      if (b == restB[i]) return undoTrace(i, v, "echo");
      restB[i] = b;
      bool mine = !undoSteps.empty() && undoSteps.back().param == i;
      undoStep(i);
      return undoTrace(i, v, mine ? "UNDO" : "a rest, not the last step's");
    }
    if (trig ? !fires(i, v) : (i == P_MOD_PICK ? n > kTargets : n > kSources)) {
      restDue[i] = true;                         // MPC reads it at the tap's value: back to where it rests
      return undoTrace(i, v, "no tap");
    }
    undoTrace(i, v, !redoSteps.empty() && redoSteps.back().param == i ? "tap or REDO" : "tap");
    if (!redoStep(i, n)) {
      Step s{i, n, routes(), {}, pickState(), {}};
      tap(i, n);
      s.after = routes(), s.pa = pickState();
      undoSteps.push_back(std::move(s));
      if (undoSteps.size() > kMaxSteps) undoSteps.erase(undoSteps.begin());
      redoSteps.clear();
    }
    restB[i] = !restB[i], restDue[i] = true;     // changed() reports it at the other rest (a plate after its flash)
  }
  void tap(int i, int n) {
    if (i == P_MOD_PICK) {
      if (pickOn) pickTarget(n);
    } else if (int t = listPageOf(i); t >= 0) {
      pickStart(n, i, t);
    } else if (mlSrcParam(i)) {
      mlReroute(mlRowOf(i), n);
    } else {
      action(i);
    }
  }
  void undoStep(int i) {
    if (undoSteps.empty() || undoSteps.back().param != i) return;
    Step s = std::move(undoSteps.back());
    undoSteps.pop_back();
    applyRoutes(s.after, s.before);
    setPickState(s.pb);
    redoSteps.push_back(std::move(s));
    bump();
  }
  bool redoStep(int i, int n) {
    if (redoSteps.empty()) return false;
    Step &s = redoSteps.back();
    if (s.param != i || s.value != n || !sameRoutes(routes(), s.before)) return false;
    applyRoutes(s.before, s.after);
    setPickState(s.pa);
    if (i == P_MOD_PICK && s.pa.on) pickShown = n, pickUntil = frames + kFlashFrames;   // the plate flashes again
    undoSteps.push_back(std::move(s));
    redoSteps.pop_back();
    bump();
    return true;
  }

  // ---- set ----
  void set(const char *key, const char *val) {
    auto it = keyIndex().find(key);
    int i = it == keyIndex().end() ? -1 : it->second;
    bool moved = i >= 0 && !loading && movesValue(i, key, (float)atof(val));
    setNow(key, val);
    if (moved && !loading) popAfterSet(i);
  }
  void setNow(const char *key, const char *val) {
    if (!strcmp(key, "state")) {
      finishLoad(true);
      sxxl::Diag::get().log("state: restoring %d bytes", (int)strlen(val));
      setState(val);
      haveRevert = auditionDue = false, pbFresh = true;
      sxxl::Diag::get().log("state: restored (%s)", loadedName.c_str());
      return;
    }
    if (!strcmp(key, "test_crash") && getenv("SXXL_TEST_CRASH")) {   // the offline test of the crash log only
      volatile int *z = nullptr;
      *z = 1;
    }
    finishLoad(false);
    auto it = keyIndex().find(key);
    if (it != keyIndex().end() && vpSet(it->second, (float)atof(val))) return;   // (also while a patch loads)
    if (loading) return;                       // the load owns the synth (a Q-Link moved meanwhile is dropped)
    if (!strcmp(key, "lfo_bpm")) return;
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
      if (k.bind != B_CONT) bump();     // types, modes and the scene change what the pages show
      return;
    }
    if (undoable(i)) {
      undoableSet(i, v);
      return;
    }
    switch (i) {
      case P_OSC_SEL: osc = clampi((int)lroundf(v), 0, n_oscs - 1); bump(); break;
      case P_LFO_SEL: lfo = clampi((int)lroundf(v), 0, 5); bump(); break;
      case P_FX_SEL: fxPos = clampi((int)lroundf(v), 0, n_fx_slots - 1); bump(); break;
      case P_WT: wtSelectPos((int)lroundf(v)); break;
      case P_PATCH: browse = clampi((int)lroundf(v), 0, std::max(0, numPatches() - 1)); bump(); break;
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

      case P_ML_SEL: mlSelect(clampi((int)lroundf(v), 0, kRows - 1)); break;
      case P_MOD_DEPTH: {
        ModSlot m;
        if (modLive(m)) {
          if (pickOn) disarm();
          // Surge deletes a routing set to depth 0: DEPTH turned through 0 (the data wheel, MPC's value overlay) lost the
          // routing and with it the selection, and could never go negative (a Force, 2026-12-02). 0 is kZeroDepth
          // instead, which shows as +0.0 % and is silent; only CLEAR removes a routing.
          float d = clampf(v, -1.f, 1.f);
          if (std::fabs(d) < kZeroDepth) d = std::signbit(d) ? -kZeroDepth : kZeroDepth;
          synth->setModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index, d);
        }
        break;
      }
      default:
        if (i >= P_SEQ_1 && i <= P_SEQ_16) {
          patch().stepsequences[scene()][lfoIndex()].steps[i - P_SEQ_1] = clampf(v, -1.f, 1.f);
        } else if (i >= P_MACRO_1 && i <= P_MACRO_8) {
          synth->setMacroParameter01(i - P_MACRO_1, clampf(v, 0.f, 1.f));
        } else if (int r = mlRowOf(i); r >= 0 && (i - P_ML_ROW_1) % kRowStride == P_ML_DEPTH_1 - P_ML_ROW_1) {
          ModSlot m;
          if (mlRow(r, m)) {                     // as DEPTH: 0 keeps the routing, silent (kZeroDepth)
            float d = clampf(v, -1.f, 1.f);
            if (std::fabs(d) < kZeroDepth) d = std::signbit(d) ? -kZeroDepth : kZeroDepth;
            synth->setModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index, d);
            if (mlAsk) mlAsk = false, mlMsg.clear(), bump();
            mlSelect(r);
          }
        } else if (isTrigger(i) && fires(i, v)) {
          action(i);
        }
        break;
    }
  }

  // ---- get ----
  int put(char *buf, int len, const std::string &s) { return snprintf(buf, len, "%s", s.c_str()) > 0 ? (int)strlen(buf) : 1; }

  int get(const char *key, char *buf, int len) {
    if (len <= 0) return 0;
    buf[0] = 0;
    if (!strcmp(key, "display_rev")) return snprintf(buf, len, "%u", rev);
    if (!strcmp(key, "state")) return getState(buf, len);
    finishLoad(false);
    if (loading && strncmp(key, "pb", 2) && strncmp(key, "vp_", 3) && strncmp(key, "kb_", 3)) {   // the last answers, until the load is done
      if (!strncmp(key, "patch_name", 10)) return put(buf, len, "Loading...");
      auto c = textCache.find(key);
      return c == textCache.end() ? 0 : put(buf, len, c->second);
    }
    int n = getNow(key, buf, len);
    if (n > 0) textCache[key].assign(buf);
    return n;
  }
  // What a double tap puts a control back to (vst.json "double_tap": "reset"; the wrapper asks for "<key>_default"):
  // Surge's own default for the parameter the control shows now (the one Surge gives a DAW, get_default_value_f01),
  // in the units getNow() answers in. 0 (no answer) for the plugin's own controls: the wrapper then takes params.json's.
  int getDefault(const KeyDef &kd, char *buf, int len) {
    if (kd.bind == B_ENGINE) return 0;
    Parameter *p = resolve(kd);
    if (!p) return 0;
    if (p->ctrltype == ct_none) return getNow(kd.key, buf, len);   // a slot this type doesn't use: stays as it is
    switch (kd.bind) {
      case B_CONT: return snprintf(buf, len, "%.6f", p->get_default_value_f01());
      case B_INT:
        for (int j = 0; j < kd.nvals; ++j)
          if (kd.vals[j] == p->val_default.i) return snprintf(buf, len, "%d", j);
        return getNow(kd.key, buf, len);
      case B_BOOL: return snprintf(buf, len, "%d", p->val_default.b ? 1 : 0);
      case B_INTR: return snprintf(buf, len, "%d", clampi(p->val_default.i, (int)kd.lo, (int)kd.hi));
      default: return 0;
    }
  }

  int getNow(const char *key, char *buf, int len) {
    if (!strcmp(key, "state")) return getState(buf, len);
    if (!strcmp(key, "test_removed_fx")) return snprintf(buf, len, "%d", removedFx);
    if (!strcmp(key, "test_user_dir")) return put(buf, len, userDir);
    if (!strcmp(key, "test_num_patches")) return snprintf(buf, len, "%d", numPatches());
    if (!strcmp(key, "test_num_wt")) return snprintf(buf, len, "%d", (int)wtOrder.size());
    if (!strcmp(key, "test_wave_us")) return snprintf(buf, len, "%d", waveUs);
    std::string k(key);
    if (k.size() > 8 && k.compare(k.size() - 8, 8, "_default") == 0) {
      auto d = keyIndex().find(k.substr(0, k.size() - 8));
      return d == keyIndex().end() ? 0 : getDefault(kKeys[d->second], buf, len);
    }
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
        return put(buf, len, compactValue(t));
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
    if (int n = vpGet(i, disp, buf, len); n >= 0) return n;
    auto &st = synth->storage;
    switch (i) {
      case P_OSC_SEL: return snprintf(buf, len, "%d", osc);
      case P_VALUE_POP:
        if (disp) return put(buf, len, popShown ? kKeys[kFitTargets[popShown - 1].param].key : "Off");
        return snprintf(buf, len, "%d", popShown);
      case P_LFO_SEL: return snprintf(buf, len, "%d", lfo);
      case P_FX_SEL: return snprintf(buf, len, "%d", fxPos);
      case P_WT:
        if (disp) return put(buf, len, oscData().wavetable_display_name);
        return snprintf(buf, len, "%d", wtPos());
      // as Surge's own display: a table's name and folder only for a type that plays one (Wavetable, Window); otherwise
      // the type's name (the oscillator still keeps a table, which < > and TABLE still pick)
      case P_WT_NAME:
        if (!oscUsesWt()) return put(buf, len, osc_type_names[clampi(oscData().type.val.i, 0, n_osc_types - 1)]);
        return put(buf, len, oscData().wavetable_display_name);
      case P_WT_FOLDER: return put(buf, len, oscUsesWt() ? wtFolder() : std::string("No wavetable"));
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
        float d = modLive(m) ? synth->getModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index) : 0.f;
        if (disp) {
          char t[32];
          snprintf(t, sizeof t, "%+.1f %%", d * 100.f);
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
      case P_MOD_MODE: return snprintf(buf, len, "%d", pickOn ? 1 : 0);
      case P_MOD_PICK: return snprintf(buf, len, "%d", pickShown ? pickShown : (int)restValue(i));
      case P_MOD_BAR: return put(buf, len, pickPrompt());
      case P_MOD_SEL: {
        ModSlot m;
        return snprintf(buf, len, "%d", pickSelected(m) ? 1 : 0);
      }
      case P_MOD_HAS: return snprintf(buf, len, "%d", pickOn && !pickRoutings().empty() ? 1 : 0);
      case P_MOD_ASK: return snprintf(buf, len, "%d", pickOn && asking ? 1 : 0);
      case P_WAVE_INFO: return put(buf, len, waveInfo());
      case P_ML_SEL: return snprintf(buf, len, "%d", std::max(0, mlFix() - mlTop));
      case P_ML_POS: {
        int n = (int)mlSlots().size();
        char t[48];
        if (!n) snprintf(t, sizeof t, "none");
        else snprintf(t, sizeof t, "%d-%d / %d", mlTop + 1, std::min(n, mlTop + kRows), n);
        return put(buf, len, t);
      }
      case P_ML_INFO: return put(buf, len, mlInfo());
      case P_ML_ASK: return snprintf(buf, len, "%d", mlAsk ? 1 : 0);
      case P_PATCH: {
        if (disp) {
          int id = patchAt(browse);
          return put(buf, len, id >= 0 ? st.patch_list[id].name : std::string("-"));
        }
        return snprintf(buf, len, "%d", browse);
      }
      case P_PATCH_NAME: return put(buf, len, loading ? "Loading..." : loadedName);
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
        if (i >= P_MM_FIRST && i < P_MM_FIRST + kTargets) return snprintf(buf, len, "%d", markStates()[i - P_MM_FIRST]);
        if (i >= P_MSRC_FIRST && i < P_MSRC_FIRST + kSources) return snprintf(buf, len, "%d", srcShown[i - P_MSRC_FIRST]);
        if (i >= P_WF_1 && i <= P_WF_128) return snprintf(buf, len, "%d", shownTop[i - P_WF_1]);
        if (i >= P_WB_1 && i <= P_WB_128) return snprintf(buf, len, "%d", shownBot[i - P_WB_1]);
        if (i >= P_MACRO_1_NAME && i <= P_MACRO_8_NAME) {
          const char *n = patch().CustomControllerLabel[i - P_MACRO_1_NAME];
          if (!n[0] || !strcmp(n, "-")) {
            char t[16];
            snprintf(t, sizeof t, "MACRO %d", i - P_MACRO_1_NAME + 1);
            return put(buf, len, t);
          }
          return put(buf, len, n);
        }
        if (listPageOf(i) >= 0) return disp ? put(buf, len, "-") : snprintf(buf, len, "%d", (int)restValue(i));
        if (int r = mlRowOf(i); r >= 0) {
          ModSlot m;
          bool on = r < kRows && (mlFix(), mlRow(r, m));
          switch ((i - P_ML_ROW_1) % kRowStride) {
            case P_ML_ROW_1 - P_ML_ROW_1: return snprintf(buf, len, "%d", on ? 1 : 0);
            case P_ML_NUM_1 - P_ML_ROW_1: return on ? snprintf(buf, len, "%d", mlTop + r + 1) : put(buf, len, "");
            case P_ML_SRC_1 - P_ML_ROW_1:     // the field shows the source; the value rests (UNDO, as a pick list's)
              if (disp) return put(buf, len, on ? srcNameOf(m.src) : std::string("-"));
              return snprintf(buf, len, "%d", (int)restValue(i));
            case P_ML_TGT_1 - P_ML_ROW_1: return put(buf, len, on ? paramName(m.ptag) : std::string(""));
            default: {                        // depth
              float d = on ? synth->getModDepth01(m.ptag, (modsources)m.src, m.srcScene, m.index) : 0.f;
              if (disp) {
                char t[32];
                snprintf(t, sizeof t, "%+.1f %%", d * 100.f);
                return put(buf, len, on ? t : "");
              }
              return snprintf(buf, len, "%.6f", d);
            }
          }
        }
        return snprintf(buf, len, "%g", restValue(i));     // triggers rest at 0 (pick mode's: or UNDO_REST)
    }
  }

  // ---- state ----
  int getState(char *buf, int len) {
    finishLoad(false);
    if (loading) return 0;
    std::string s = stateString();
    if (s.empty() || (int)s.size() + 1 > len) return 0;     // never a cut state: the host keeps the last good one
    memcpy(buf, s.c_str(), s.size() + 1);
    return (int)s.size();
  }
  std::string stateString() {
    void *data = nullptr;
    unsigned n = synth->saveRaw(&data);
    char head[96];
    snprintf(head, sizeof head, "SXXL1 %d %d %d %d %d %d ", osc, lfo, fxPos, browse, modSlot, modNewSrc);
    // Surge's patch keeps an LFO's steps only while its shape is Step Seq; the STEP SEQ page edits any LFO's, so they
    // all go in the state too (restored after the patch)
    std::string steps = "STEPS";
    auto &P = patch();
    char t[48];
    for (int sc = 0; sc < n_scenes; ++sc)
      for (int l = 0; l < n_lfos; ++l) {
        auto &q = P.stepsequences[sc][l];
        for (int i = 0; i < n_stepseqsteps; ++i) snprintf(t, sizeof t, " %.6g", q.steps[i]), steps += t;
        snprintf(t, sizeof t, " %d %d %.6g %llu", q.loop_start, q.loop_end, q.shuffle, (unsigned long long)q.trigmask);
        steps += t;
      }
    return std::string(head) + b64enc((const unsigned char *)data, n) + " " + steps;
  }
  void setState(const char *s) {
    int o, l, f, b, ms, mn, used = 0;
    if (sscanf(s, "SXXL1 %d %d %d %d %d %d %n", &o, &l, &f, &b, &ms, &mn, &used) != 6 || !used) return;
    std::vector<unsigned char> raw;
    std::string body(s + used), steps;
    size_t sp = body.find(" STEPS");
    if (sp != std::string::npos) steps = body.substr(sp + 6), body.resize(sp);
    if (!b64dec(body.c_str(), raw) || raw.empty()) return;
    waveAbort();                               // the display oscillator belongs to the patch being replaced
    synth->loadRaw(raw.data(), (int)raw.size(), false);
    osc = clampi(o, 0, n_oscs - 1);
    lfo = clampi(l, 0, 5);
    fxPos = clampi(f, 0, n_fx_slots - 1);
    browse = clampi(b, 0, std::max(0, numPatches() - 1));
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
    if (n < 1 || loading) return;              // the load stops every voice anyway
    int st = m[0] & 0xf0, ch = m[0] & 0x0f;
    int d1 = n > 1 ? m[1] & 0x7f : 0, d2 = n > 2 ? m[2] & 0x7f : 0;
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
    blockOpens(nframes);
    rxLive = sxxl_rx_block(&rx, nframes) != 0;
    if (loading) return;
    if (b > 0) bpm = b;
    playing = play;
    ppq = p;
    synth->time_data.tempo = bpm;
    if (p >= 0) synth->time_data.ppqPos = p;
  }

  void surgeBlock() {
    // Surge clears its input buffers itself when process_input is off: only a live link turns it on
    synth->process_input = rxLive && sxxl_rx_pull(&rx, synth->input[0], synth->input[1], BLOCK_SIZE);
    synth->process();
    for (int i = 0; i < BLOCK_SIZE_OS; ++i, ++capW)   // the input as Surge got it (zeros when there is none)
      capL[capW & (kCapLen - 1)] = synth->storage.audio_in[0][i], capR[capW & (kCapLen - 1)] = synth->storage.audio_in[1][i];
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
    auditionTick();
    if (loading) {                             // silence while the patch loads
      memset(out, 0, sizeof(int16_t) * 2 * n);
      frames += n;
      return;
    }
    for (int i = 0; i < n; ++i) {
      if (outPos >= BLOCK_SIZE) surgeBlock();
      bufL[i] = outL[outPos];
      bufR[i] = outR[outPos];
      ++outPos;
    }
    for (int i = 0; i < n; ++i)
      if (!std::isfinite(bufL[i]) || !std::isfinite(bufR[i])) bufL[i] = bufR[i] = 0.f;   // never a NaN to MPC
    lim.Process(bufL.data(), bufR.data(), n, 0.0f, -0.3f, 100.0f, kSampleRate);
    for (int i = 0; i < n; ++i) {
      out[2 * i] = (int16_t)lroundf(clampf(bufL[i], -1.f, 1.f) * 32767.f);
      out[2 * i + 1] = (int16_t)lroundf(clampf(bufR[i], -1.f, 1.f) * 32767.f);
    }
    frames += n;
    waveTick(n);
    renderEnd = Clock::now();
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
  try { ((Inst *)p)->midi(m, n); }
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

// the value pop-over and the waveform columns the sweep has just passed (wrapper/engine.h), one key per call, 0 when none is left this block
extern "C" int mpc_engine_changed(void *p, char *key, int len) {
  try { return p ? ((Inst *)p)->changed(key, len) : 0; }
  GUARD("engine_changed", return 0)
}

// a page's MOD source list opened or closed (wrapper/engine.h): its marks follow (changed())
extern "C" void mpc_engine_popup(void *p, const char *key, int open) {
  try { if (p) ((Inst *)p)->popup(key, open); }
  GUARD("engine_popup", return)
}
