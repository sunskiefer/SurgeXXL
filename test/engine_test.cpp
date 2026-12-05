// SPDX-License-Identifier: GPL-3.0-or-later
// SurgeXXL's offline engine test: the engine (src/engine.cpp, with Surge) driven through the mpc-vst-plugins engine
// interface, as the wrapper drives it. Built for x86 (ASan/UBSan) and for the Force (run under qemu-arm), by
// test/run_tests.sh. Exit status 1 on any failure.
//
//   engine_test <stage dir> [--patches all|N] [--fx] [--quick]
// <stage dir> holds Synths/<plugin>/data (tools/stage_data.sh), like a Force's card; the user folder is made beside
// it (<stage>/SurgeXXL), so the test starts from an empty one.
//
// Checks: every parameter answers (value and value text); continuous and option round trips; every patch (or every
// Nth) loads and plays notes with finite, bounded output (and how many patches had a removed FX turned off); every FX
// type plays; wavetables (factory picture numbers, a user wavetable added and rescanned); SAVE writes a patch the
// browser then lists; the state chunk restores a second instance exactly; LEARN routes a modulation; the OSC page's
// waveform follows every oscillator type and its parameters, swept a few columns a block, quiet at rest.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <string>
#include <vector>

#include "audio_link.h"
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

const mpc_engine_t *E;
int fails = 0;

#define CHECK(c, ...)                         \
  do {                                        \
    if (!(c)) {                               \
      printf("FAIL ");                        \
      printf(__VA_ARGS__);                    \
      printf("\n");                           \
      ++fails;                                \
    }                                         \
  } while (0)

std::string get(void *s, const char *k) {
  static char buf[1 << 22];
  int n = E->get_param(s, k, buf, sizeof buf);
  return n > 0 ? std::string(buf) : std::string();
}
void set(void *s, const char *k, const char *v) { E->set_param(s, k, v); }
void setf(void *s, const char *k, double v) {
  char b[32];
  snprintf(b, sizeof b, "%.6f", v);
  set(s, k, b);
}
void seti(void *s, const char *k, int v) {
  char b[32];
  snprintf(b, sizeof b, "%d", v);
  set(s, k, b);
}

struct Audio {
  double peak = 0, sumsq = 0;
  long n = 0;
  bool finite = true;
};
void render(void *s, int frames, Audio *a = nullptr) {
  int16_t buf[256];
  while (frames > 0) {
    int n = frames > 128 ? 128 : frames;
    E->render(s, buf, n);
    if (a)
      for (int i = 0; i < 2 * n; ++i) {
        double v = buf[i] / 32768.0;
        if (fabs(v) > a->peak) a->peak = fabs(v);
        a->sumsq += v * v;
        ++a->n;
      }
    frames -= n;
  }
}
// sound check on the float side is the engine's job (it zeroes NaN/inf before int16); here: did anything play, and
// did the engine keep producing blocks (no hang)
void note(void *s, int key, int vel) {
  uint8_t m[3] = {(uint8_t)(vel ? 0x90 : 0x80), (uint8_t)key, (uint8_t)(vel ? vel : 64)};
  E->midi(s, m, 3);
}
void tap(void *s, const char *k) {
  set(s, k, "0");
  set(s, k, "1");
  render(s, 128);
  set(s, k, "0");
}
bool waitLoaded(void *s) {
  // Surge loads on its own thread while process() returns silence: pace the blocks (on the device they come in real time)
  for (int i = 0; i < 5000; ++i) {
    render(s, 128);
    if (i > 2) usleep(1000);
    if (get(s, "patch_name") != "Loading...") return true;
  }
  return false;
}
double now() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec * 1e-9;
}
bool exists(const std::string &p) {
  struct stat st;
  return stat(p.c_str(), &st) == 0;
}

void testParams(void *s) {
  int n = 0;
  for (const KeyDef &k : kKeys) {
    if (!strcmp(k.key, "state")) continue;
    std::string v = get(s, k.key);
    CHECK(!v.empty() || k.bind == B_ENGINE, "param %s: no value", k.key);
    if (k.bind == B_CONT) {
      std::string d = get(s, (std::string(k.key) + "_display").c_str());
      CHECK(!d.empty(), "param %s: no value text", k.key);
    }
    ++n;
  }
  printf("ok   %d parameters answer\n", n);
}

// "<key>_default" (a double tap: vst.json "double_tap": "reset"): Surge's own default, in the units the control reads in;
// none for the plugin's own controls (the wrapper takes params.json's)
void testDefaults(void *s) {
  int n = 0;
  for (const KeyDef &k : kKeys) {
    std::string def = get(s, (std::string(k.key) + "_default").c_str());
    if (k.bind == B_ENGINE) {
      CHECK(def.empty(), "param %s: a default from the engine (%s)", k.key, def.c_str());
      continue;
    }
    if (get(s, (std::string(k.key) + "_display").c_str()) == " ") continue;   // unused by the current type
    if (!strcmp(k.key, "scene")) continue;
    CHECK(!def.empty(), "param %s: no default", k.key);
    std::string keep = get(s, k.key);
    if (k.bind == B_CONT) setf(s, k.key, atof(def.c_str()) < 0.5 ? 0.9 : 0.1);
    set(s, k.key, def.c_str());
    render(s, 64);
    std::string now = get(s, k.key);
    CHECK(k.bind == B_CONT ? fabs(atof(now.c_str()) - atof(def.c_str())) < 1e-3 : now == def,
          "param %s: reset to %s, reads %s", k.key, def.c_str(), now.c_str());
    set(s, k.key, keep.c_str());
    render(s, 64);
    ++n;
  }
  // one of Surge's own defaults: the amp envelope's sustain at the top
  CHECK(fabs(atof(get(s, "aeg_s_default").c_str()) - 1.0) < 1e-3, "amp EG sustain default %s", get(s, "aeg_s_default").c_str());
  printf("ok   %d controls reset to Surge's defaults\n", n);
}

void testRoundTrips(void *s) {
  int nc = 0, no = 0;
  for (const KeyDef &k : kKeys) {
    if (k.bind == B_CONT) {
      std::string d = get(s, (std::string(k.key) + "_display").c_str());
      if (d == " ") continue;     // a parameter the current type doesn't use
      std::string keep = get(s, k.key);
      setf(s, k.key, 0.3);
      double v = atof(get(s, k.key).c_str());
      CHECK(fabs(v - 0.3) < 0.04,   // whole-number Surge parameters land on their nearest step
             "round trip %s: set 0.3, read %f", k.key, v);
      set(s, k.key, keep.c_str());
      ++nc;
    } else if (k.bind == B_INT || k.bind == B_BOOL) {
      if (!strcmp(k.key, "scene")) continue;
      std::string keep = get(s, k.key);
      int opts = k.bind == B_BOOL ? 2 : k.nvals;
      for (int o = 0; o < opts; ++o) {
        seti(s, k.key, o);
        render(s, 64);
        int r = atoi(get(s, k.key).c_str());
        CHECK(r == o, "option %s: set %d, read %d", k.key, o, r);
      }
      set(s, k.key, keep.c_str());
      render(s, 64);
      ++no;
    }
  }
  printf("ok   round trips: %d continuous, %d option parameters\n", nc, no);
}

// What MPC does around a LOAD: the press bumps display_rev, so the host reads every value and value text again on the
// next poll while the patch is still loading, keeps sending blocks, and the player keeps playing notes (and Q-Links
// keep moving). A load must survive all of that (2026-10-13: a Force crashed on LOAD; the host's reads raced Surge's
// own patch-load thread).
void readAll(void *s) {
  for (const KeyDef &k : kKeys) {
    get(s, k.key);
    std::string d = std::string(k.key) + "_display";
    get(s, d.c_str());
  }
}
void testLoadWhileHostReads(void *s, int stride) {
  int total = atoi(get(s, "test_num_patches").c_str()), loads = 0, hung = 0;
  if (stride <= 0) stride = 97;
  for (int i = 0; i < total; i += stride) {
    seti(s, "patch", i);
    note(s, 60, 100);
    render(s, 256);
    set(s, "patch_load", "0");
    set(s, "patch_load", "1");
    bool done = false;
    for (int b = 0; b < 3000 && !done; ++b) {
      readAll(s);                                  // the host re-reads every page
      note(s, 62 + (b & 7), b & 1 ? 0 : 90);       // and the pads keep playing
      setf(s, "macro_1", (b % 10) / 10.0);         // and a Q-Link moves
      seti(s, "osc_sel", b % 3);
      render(s, 128);
      if (b > 2) usleep(500);
      done = get(s, "patch_name") != "Loading...";
    }
    set(s, "patch_load", "0");
    if (!done) ++hung;
    ++loads;
    readAll(s);
  }
  note(s, 60, 0);
  printf("ok   %d loads with the host reading every value and text, playing notes and moving Q-Links meanwhile\n", loads);
  CHECK(hung == 0, "%d loads never finished", hung);
}

void testPatches(void *s, int stride) {
  int total = atoi(get(s, "test_num_patches").c_str());
  int loaded = 0, silent = 0, removed = 0, hung = 0;
  double worst = 0;
  std::string worstName;
  std::vector<std::string> silentNames;
  for (int i = 0; i < total; i += stride) {
    seti(s, "patch", i);
    std::string name = get(s, "patch_browse"), cat = get(s, "patch_cat");
    tap(s, "patch_load");
    if (!waitLoaded(s)) {
      CHECK(false, "patch %d %s: never finished loading", i, name.c_str());
      ++hung;
      continue;
    }
    ++loaded;
    if (atoi(get(s, "test_removed_fx").c_str()) > 0) {
      ++removed;
      printf("     removed FX turned off: %s / %s\n", cat.c_str(), name.c_str());
    }
    Audio a;
    double t0 = now();
    note(s, 48, 100);
    note(s, 60, 100);
    note(s, 64, 90);
    render(s, 22050, &a);
    note(s, 48, 0);
    note(s, 60, 0);
    note(s, 64, 0);
    render(s, 8820, &a);
    double dt = now() - t0;
    if (dt > worst) worst = dt, worstName = cat + " / " + name;
    if (a.peak < 1e-4) ++silent, silentNames.push_back(cat + " / " + name);
    // let it ring out so the next patch starts clean
    E->set_param(s, "panic", "0");
    E->set_param(s, "panic", "1");
    render(s, 4410);
    E->set_param(s, "panic", "0");
  }
  printf("ok   patches: %d of %d loaded and played (every %d), %d with a removed FX turned off, %d silent with "
         "a held C chord, slowest %.1f ms for 0.7 s of audio (%s)\n",
         loaded, total, stride, removed, silent, worst * 1000, worstName.c_str());
  for (auto &n : silentNames) printf("     silent: %s\n", n.c_str());
  CHECK(hung == 0, "%d patches hung", hung);
}

void testFx(void *s) {
  const KeyDef *ft = nullptr;
  for (const KeyDef &k : kKeys)
    if (!strcmp(k.key, "fx_type")) ft = &k;
  seti(s, "fx_sel", 0);
  for (int o = 1; o < ft->nvals; ++o) {
    seti(s, "fx_type", o);
    render(s, 256);
    for (int p = 1; p <= 12; ++p) {     // the type's parameters at their middle
      char k[16];
      snprintf(k, sizeof k, "fx_p%d", p);
      if (get(s, (std::string(k) + "_display").c_str()) != " ") setf(s, k, 0.5);
    }
    Audio a;
    note(s, 60, 110);
    render(s, 22050, &a);
    note(s, 60, 0);
    render(s, 22050, &a);
    CHECK(a.peak < 1.01, "fx type %d: peak %f", o, a.peak);
    tap(s, "panic");
    render(s, 4410);
  }
  seti(s, "fx_type", 0);
  printf("ok   every FX type (%d) played\n", ft->nvals - 1);
}

// The whole library is listed (made with no HOME, as MPC makes it: 0.1.0-0.1.3 could not), factory and third party,
// and every third-party wavetable has its picture.
void testLibrary(void *s) {
  int np = atoi(get(s, "test_num_patches").c_str()), nw = atoi(get(s, "test_num_wt").c_str());
  CHECK(np == 3008, "%d patches listed, expected 3008 ", np);
  CHECK(nw == 761, "%d wavetables listed, expected 761 ", nw);
  int third = 0, factory = 0;
  for (int i = 0; i < np; ++i) {
    seti(s, "patch", i);
    std::string c = get(s, "patch_cat");
    if (!c.compare(0, 9, "3RD PARTY")) ++third;
    else if (!c.compare(0, 7, "FACTORY")) ++factory;
  }
  CHECK(third > 0 && factory > 0, "patch categories: %d factory, %d third party", factory, third);
  seti(s, "patch", 0);
  seti(s, "osc_sel", 0);
  seti(s, "osc_type", 0);                     // Classic: no table shown, as in Surge's own display
  render(s, 512);
  CHECK(get(s, "wt_name") == "Classic" && get(s, "wt_folder") == "No wavetable", "Classic shows %s / %s",
        get(s, "wt_name").c_str(), get(s, "wt_folder").c_str());
  seti(s, "osc_type", 2);                     // Wavetable: its table's name and folder
  render(s, 512);
  int wpics = 0, wthird = 0;
  for (int i = 0; i < nw; ++i) {
    seti(s, "wt", i);
    render(s, 128);
    if (!get(s, "wt_folder").compare(0, 9, "3RD PARTY")) {
      ++wthird;
      if (atoi(get(s, "wt_pic").c_str()) > 0) ++wpics;
    }
  }
  CHECK(wthird > 0 && wpics == wthird, "third-party wavetables: %d listed, %d with a picture", wthird, wpics);
  printf("ok   library: %d factory + %d third-party patches, %d third-party wavetables (all with pictures)\n", factory,
         third, wthird);
}

void testWavetables(void *s, const std::string &stage) {
  seti(s, "osc_sel", 0);
  seti(s, "osc_type", 2);     // Wavetable
  render(s, 512);
  int n = atoi(get(s, "test_num_wt").c_str()), pics = 0;
  for (int i = 0; i < n; i += 7) {
    seti(s, "wt", i);
    render(s, 256);
    if (atoi(get(s, "wt_pic").c_str()) > 0) ++pics;
    CHECK(!get(s, "wt_name").empty(), "wavetable %d: no name", i);
  }
  CHECK(pics > 0, "no wavetable picture numbers");
  // a user wavetable: copied into the user folder, then WT RESCAN
  std::string user = get(s, "test_user_dir") + "/Wavetables/SurgeXXL Test.wt";
  std::string src = stage + "/Synths/plugin/data/wavetables/Basic/Sine Octaves.wt";
  if (!exists(src)) src = stage + "/Synths/plugin/data/wavetables/Basic/Sine HQ.wav";
  std::string cmd = "cp \"" + src + "\" \"" + user + "\"";
  CHECK(system(cmd.c_str()) == 0, "copy a user wavetable");
  tap(s, "wt_rescan");
  int n2 = atoi(get(s, "test_num_wt").c_str());
  CHECK(n2 == n + 1, "rescan: %d wavetables, expected %d", n2, n + 1);
  bool found = false;
  for (int i = 0; i < n2 && !found; ++i) {
    seti(s, "wt", i);
    render(s, 256);
    if (get(s, "wt_name").find("SurgeXXL Test") != std::string::npos) {
      found = true;
      CHECK(atoi(get(s, "wt_pic").c_str()) == 0, "user wavetable has a factory picture");
      CHECK(get(s, "wt_folder").find("USER") == 0, "user wavetable folder: %s", get(s, "wt_folder").c_str());
      Audio a;
      note(s, 60, 100);
      render(s, 11025, &a);
      note(s, 60, 0);
      render(s, 4410);
      CHECK(a.peak > 1e-3, "user wavetable is silent");
    }
  }
  CHECK(found, "the user wavetable is not in the list");
  printf("ok   wavetables: %d listed, pictures on factory tables, a user wavetable loads after RESCAN\n", n);
}

void testSave(void *s) {
  int before = atoi(get(s, "test_num_patches").c_str());
  tap(s, "patch_save");
  std::string file = get(s, "test_user_dir") + "/Patches/SurgeXXL/SurgeXXL 001.fxp";
  CHECK(exists(file), "SAVE wrote no %s", file.c_str());
  CHECK(atoi(get(s, "test_num_patches").c_str()) == before + 1, "the saved patch is not in the list");
  CHECK(get(s, "patch_name") == "SurgeXXL 001", "loaded name after SAVE: %s", get(s, "patch_name").c_str());
  CHECK(get(s, "patch_browse") == "SurgeXXL 001", "browse after SAVE: %s", get(s, "patch_browse").c_str());
  printf("ok   SAVE writes SurgeXXL 001 to the user folder and browses to it\n");
}

// Value pop-overs (value_pop): blocks as the wrapper runs them, each followed by mpc_engine_changed() until none is
// left (what the wrapper reports to MPC)
void popRun(void *s, int frames) {
  char key[64];
  for (; frames > 0; frames -= 128) {
    render(s, 128);
    while (mpc_engine_changed(s, key, sizeof key) > 0) {}
  }
}
void testPop(void *s) {
  std::string type = get(s, "osc_type"), ftype = get(s, "f1_type");
  seti(s, "osc_type", 10);                    // Twist: most of its engines' names are cut, so the list pops up whole
  popRun(s, 512);
  setf(s, "osc_p1", 0.25);
  popRun(s, 128);
  CHECK(get(s, "osc_p1_display") == "Harmonic" && get(s, "value_pop") == "1",
        "a list that pops up whole didn't for %s: %s", get(s, "osc_p1_display").c_str(), get(s, "value_pop").c_str());
  setf(s, "osc_p1", 0.75);
  popRun(s, 128);
  CHECK(get(s, "osc_p1_display") == "Inharmonic String" && get(s, "value_pop") == "1",
        "a value MPC cuts (%s) didn't pop up: %s", get(s, "osc_p1_display").c_str(), get(s, "value_pop").c_str());
  popRun(s, 22050);
  set(s, "osc_p1", get(s, "osc_p1").c_str());  // MPC's echo of the value the wrapper reported: not a turn
  popRun(s, 18000);
  CHECK(get(s, "value_pop") == "1", "the pop-over went before its second");
  popRun(s, 4500);
  CHECK(get(s, "value_pop") == "0", "the pop-over stayed past its second (an echo restarted it?)");
  setf(s, "osc_p1", 0.875);
  popRun(s, 128);
  seti(s, "osc_type", 9);                     // String: its balance is a number, with words at three values
  popRun(s, 128);
  CHECK(get(s, "value_pop") == "0", "a type change left the pop-over up");
  setf(s, "osc_p6", 0.6);
  popRun(s, 128);
  CHECK(get(s, "value_pop") == "0", "a number that fits (%s) popped up: %s", get(s, "osc_p6_display").c_str(),
        get(s, "value_pop").c_str());
  setf(s, "osc_p6", 0.5);
  popRun(s, 128);
  CHECK(get(s, "value_pop") == "6", "a number MPC cuts (%s) didn't pop up: %s", get(s, "osc_p6_display").c_str(),
        get(s, "value_pop").c_str());
  setf(s, "osc_p6", 0.6);
  popRun(s, 128);
  CHECK(get(s, "value_pop") == "0", "a number that fits (%s) left the pop-over up: %s",
        get(s, "osc_p6_display").c_str(), get(s, "value_pop").c_str());
  seti(s, "f1_type", 13);                     // LP K35: every subtype is cut
  popRun(s, 512);
  seti(s, "f1_subtype", 2);
  popRun(s, 128);
  CHECK(get(s, "value_pop") == "8", "filter 1's subtype (%s) didn't pop up: %s", get(s, "f1_subtype_display").c_str(),
        get(s, "value_pop").c_str());
  set(s, "osc_type", type.c_str());
  set(s, "f1_type", ftype.c_str());
  popRun(s, 512);
  printf("ok   value pop-overs: up for a second on a value MPC cuts or a list that is mostly cut, not on a number that "
         "fits or an echo; down on another control or type\n");
}

int waveRun(void *s, int blocks, int *maxPerBlock = nullptr, bool *order = nullptr);
void testState(void *s, const char *dataDir) {
  std::string st = get(s, "state");
  CHECK(st.size() > 1000, "state is %zu bytes", st.size());
  void *t = E->create(dataDir);
  set(t, "state", st.c_str());
  render(t, 1024);
  waveRun(s, 400), waveRun(t, 400);           // both have drawn their waveform (the same one)
  int diff = 0;
  for (const KeyDef &k : kKeys) {
    if (k.bind == B_ENGINE && (strstr(k.key, "_prev") || strstr(k.key, "_next") || strstr(k.key, "learn"))) continue;
    if (!strcmp(k.key, "wave_info")) continue;   // the instance's own timing, not part of the sound
    // pick mode's taps rest where the instance's last tap left them (MPC's UNDO needs it), not part of the sound
    if (!strncmp(k.key, "mod_pick", 8) || !strncmp(k.key, "mod_clear", 9) || !strcmp(k.key, "mod_done") ||
        !strcmp(k.key, "mod_ask_cancel"))
      continue;
    // the MOD list's taps and source lists rest likewise; its selection and info are the instance's
    if (!strncmp(k.key, "ml_src_", 7) || !strncmp(k.key, "ml_clear", 8) || !strcmp(k.key, "ml_yes") ||
        !strcmp(k.key, "ml_no") || !strcmp(k.key, "ml_sel") || !strcmp(k.key, "ml_info"))
      continue;
    // the pop-over and what its browser lists show are the instance's view, not part of the sound
    if (!strncmp(k.key, "vp_", 3) || !strncmp(k.key, "pb", 2) || !strncmp(k.key, "kb_", 3)) continue;
    std::string a = get(s, k.key), b = get(t, k.key);
    if (a != b && !(k.bind == B_CONT && fabs(atof(a.c_str()) - atof(b.c_str())) < 1e-4)) {
      ++diff;
      if (diff < 10) printf("     state: %s %s != %s\n", k.key, a.c_str(), b.c_str());
    }
  }
  CHECK(diff == 0, "state restore: %d values differ", diff);
  E->destroy(t);
  printf("ok   state chunk (%zu bytes of text) restores a second instance\n", st.size());
}

void testMod(void *s) {
  seti(s, "mod_slot", 64);                    // past the end: a new routing
  seti(s, "mod_src", 16);                     // Voice LFO 1 (Surge's source 17)
  tap(s, "mod_learn");
  CHECK(get(s, "mod_target").find("LEARN") == 0, "learn armed: %s", get(s, "mod_target").c_str());
  setf(s, "f1_cutoff", 0.5);
  std::string t = get(s, "mod_target");
  CHECK(t.find("Cutoff") != std::string::npos, "learned target: %s", t.c_str());
  setf(s, "mod_depth", 0.5);
  double d = atof(get(s, "mod_depth").c_str());
  CHECK(fabs(d - 0.5) < 0.01, "mod depth %f", d);
  Audio a;
  note(s, 60, 100);
  render(s, 22050, &a);
  note(s, 60, 0);
  CHECK(a.peak > 1e-3, "modulated patch is silent");
  set(s, "mod_clear", "1");                  // (pick mode's CLEAR too: MPC sends 1 once, the engine reports its rest)
  render(s, 128 * 130);
  printf("ok   LEARN routes LFO 1 to %s; depth and CLEAR work\n", t.c_str());
}

// Pick mode (modulation from a page): a source picked in a page's MOD list, then a tap on a control's plate (mod_pick
// = its target number) makes the routing; DEPTH and CLEAR act on it, the marks follow, DONE ends it. MPC's echoes of
// what the engine reports (mod_pick_src's value, mod_pick 0) change nothing.
std::string modCount(void *s) {
  std::string d = get(s, "mod_slot_display");               // "n / N" or "NEW (N used)"
  size_t at = d.find_first_of("/(");
  return at == std::string::npos ? d : d.substr(at + 1);
}
// the keys mpc_engine_changed() reports over a few blocks
std::vector<std::string> reportedKeys(void *s, int blocks) {
  std::vector<std::string> out;
  char key[64];
  for (int b = 0; b < blocks; ++b) {
    render(s, 128);
    while (mpc_engine_changed(s, key, sizeof key) > 0) out.push_back(key);
  }
  return out;
}
bool has(const std::vector<std::string> &v, const char *k) { return std::find(v.begin(), v.end(), k) != v.end(); }

// MPC's UNDO history as a Force keeps it (2026-12-02): a tap's set is a step (the value MPC read before it, the value
// set); UNDO sets the value from before, but sends nothing if the parameter reads that now; REDO sets the tap's value.
// What the plugin reports itself is no step. A pick mode button sends 1 once per tap (as a plate its option).
struct MpcStep { std::string key, before, after; };
std::vector<MpcStep> mpcUndo, mpcRedo;
void mpcSet(void *s, const char *k, const std::string &v) {
  mpcUndo.push_back({k, get(s, k), v});
  mpcRedo.clear();
  set(s, k, v.c_str());
}
void mpcSeti(void *s, const char *k, int v) { mpcSet(s, k, std::to_string(v)); }
void ptap(void *s, const char *k) {             // a pick mode button: 1, then long enough for the next tap to count
                                                // (the wrapper asks what changed after every block, as reportedKeys)
  mpcSet(s, k, "1");
  reportedKeys(s, 130);
}
bool mpcUndoPress(void *s) {                    // false: MPC sent nothing
  if (mpcUndo.empty()) return false;
  MpcStep st = mpcUndo.back();
  mpcUndo.pop_back(), mpcRedo.push_back(st);
  if (get(s, st.key.c_str()) == st.before) return false;
  set(s, st.key.c_str(), st.before.c_str());
  return true;
}
bool mpcRedoPress(void *s) {
  if (mpcRedo.empty()) return false;
  MpcStep st = mpcRedo.back();
  mpcRedo.pop_back(), mpcUndo.push_back(st);
  if (get(s, st.key.c_str()) == st.after) return false;
  set(s, st.key.c_str(), st.after.c_str());
  return true;
}
void echo(void *s, const char *k) { set(s, k, get(s, k).c_str()); }   // MPC's echo of a value the plugin reported

void testPick(void *s) {
  const int pitch = P_MM_OSC_PITCH - P_MM_FIRST + 1;           // osc_pitch's target number (mod_pick option)
  const int lfo2 = 18;                                         // Voice LFO 2: Surge's source 18, the list's option 18
  const std::string lfo2Mark = "msrc_18";
  CHECK(get(s, "mod_mode") == "0", "pick mode on at start");
  CHECK(get(s, "mm_osc_pitch") == "0", "pitch marked before any routing: %s", get(s, "mm_osc_pitch").c_str());
  std::string before = modCount(s);
  mpcSeti(s, "mod_pick", pitch);                               // a plate's value while pick mode is off: nothing
  reportedKeys(s, 130);
  CHECK(modCount(s) == before, "a pick outside pick mode routed: %s", modCount(s).c_str());
  mpc_engine_popup(s, "mod_pick_src", 1);                      // the OSC page's list opens
  reportedKeys(s, 2);
  CHECK(get(s, lfo2Mark.c_str()) == "0", "LFO 2's cell marked with no routing: %s", get(s, lfo2Mark.c_str()).c_str());
  mpcSeti(s, "mod_pick_src", lfo2);
  mpc_engine_popup(s, "mod_pick_src", 0);                      // ... and closes with the pick
  CHECK(get(s, "mod_mode") == "1", "pick mode not on after a source pick");
  auto rep = reportedKeys(s, 2);
  std::string rest = get(s, "mod_pick_src");                  // at a rest: no cell lit, and not what it was (0)
  CHECK(has(rep, "mod_pick_src") && rest != "0" && rest != std::to_string(lfo2), "the picked cell stays lit: %s",
        rest.c_str());
  echo(s, "mod_pick_src");                                     // MPC's echo of that: pick mode goes on as it is
  CHECK(get(s, "mod_mode") == "1", "the rest's echo ended pick mode");
  CHECK(get(s, "mod_bar").find("tap") != std::string::npos, "prompt: %s", get(s, "mod_bar").c_str());
  CHECK(atof(get(s, "mod_depth").c_str()) == 0.0, "depth before a tap: %s", get(s, "mod_depth").c_str());
  CHECK(get(s, "mod_sel") == "0" && get(s, "mod_has") == "0", "DEPTH/CLEAR or CLEAR ALL shown before a routing");
  mpcSeti(s, "mod_pick", pitch);
  CHECK(get(s, "mod_pick") == std::to_string(pitch), "the tapped plate isn't lit: %s", get(s, "mod_pick").c_str());
  CHECK(get(s, "mm_osc_pitch") == "4", "pitch mark after the pick (selected): %s", get(s, "mm_osc_pitch").c_str());
  CHECK(get(s, "mod_sel") == "1" && get(s, "mod_has") == "1", "DEPTH/CLEAR or CLEAR ALL dimmed with a routing");
  std::string bar = get(s, "mod_bar");
  CHECK(bar.find("LFO 2") != std::string::npos && bar.find("Pitch") != std::string::npos, "prompt after pick: %s",
        bar.c_str());
  CHECK(fabs(atof(get(s, "mod_depth").c_str()) - 0.25) < 1e-3, "new routing's depth %s", get(s, "mod_depth").c_str());
  setf(s, "mod_depth", 0.0);                                   // through 0 (the data wheel): the routing stays
  CHECK(get(s, "mod_sel") == "1" && fabs(atof(get(s, "mod_depth").c_str())) < 1e-3, "DEPTH 0 removed the routing");
  CHECK(get(s, "mod_depth_display") == "+0.0 %", "DEPTH 0 shows %s", get(s, "mod_depth_display").c_str());
  setf(s, "mod_depth", -0.6);
  CHECK(fabs(atof(get(s, "mod_depth").c_str()) + 0.6) < 1e-3, "depth set %s", get(s, "mod_depth").c_str());
  echo(s, "mod_pick");                                         // MPC's echo of the lit plate
  CHECK(get(s, "mod_bar").find("Pitch") != std::string::npos, "an echo ended the pick: %s", get(s, "mod_bar").c_str());
  // the flash: mod_pick goes back to a rest (no plate lit: not a target) and is reported, a quarter of a second later
  rep = reportedKeys(s, 120);
  int plate = atoi(get(s, "mod_pick").c_str());
  CHECK(has(rep, "mod_pick") && (plate == 0 || plate > MOD_TARGET_COUNT), "the plate's flash didn't end: %d", plate);
  echo(s, "mod_pick");
  CHECK(get(s, "mod_sel") == "1", "the rest's echo undid the tap");
  CHECK(get(s, "mm_osc_pitch") == "4", "the selection went with the flash: %s", get(s, "mm_osc_pitch").c_str());
  int cant = 0;
  for (int j = 0; j < MOD_TARGET_COUNT; ++j)
    cant += get(s, kKeys[P_MM_FIRST + j].key) == "3";
  // the list opened again: LFO 2's cell says pick mode's source, with a routing on this page; on the FX page, elsewhere
  mpc_engine_popup(s, "mod_pick_src", 1);
  rep = reportedKeys(s, 2);
  CHECK(has(rep, lfo2Mark.c_str()) && get(s, lfo2Mark.c_str()) == "5", "LFO 2's cell on OSC: %s",
        get(s, lfo2Mark.c_str()).c_str());
  mpc_engine_popup(s, "mod_pick_src", 0);
  mpc_engine_popup(s, "mod_pick_src_6", 1);
  reportedKeys(s, 2);
  CHECK(get(s, lfo2Mark.c_str()) == "4", "LFO 2's cell on FX: %s", get(s, lfo2Mark.c_str()).c_str());
  mpc_engine_popup(s, "mod_pick_src_6", 0);
  rep = reportedKeys(s, 2);
  CHECK(has(rep, lfo2Mark.c_str()) && get(s, lfo2Mark.c_str()) == "0", "LFO 2's cell marked with the list closed");
  // the same source picked again: nothing selected, the routing still there
  mpcSeti(s, "mod_pick_src", lfo2);
  CHECK(get(s, "mod_sel") == "0" && get(s, "mm_osc_pitch") == "2", "picking LFO 2 again kept the selection: %s",
        get(s, "mm_osc_pitch").c_str());
  ptap(s, "mod_done");
  CHECK(get(s, "mod_mode") == "0" && get(s, "mod_bar").empty(), "DONE didn't end pick mode");
  CHECK(get(s, "mm_osc_pitch") == "1", "pitch mark outside pick mode: %s", get(s, "mm_osc_pitch").c_str());
  std::string made = modCount(s);
  // picked again: the routing is selected (not made twice), its depth as set; CLEAR removes it
  mpcSeti(s, "mod_pick_src", lfo2);
  mpcSeti(s, "mod_pick", pitch);
  CHECK(modCount(s) == made, "a second pick made another routing: %s -> %s", made.c_str(), modCount(s).c_str());
  CHECK(fabs(atof(get(s, "mod_depth").c_str()) + 0.6) < 1e-3, "selected routing's depth %s", get(s, "mod_depth").c_str());
  ptap(s, "mod_clear");
  CHECK(get(s, "mm_osc_pitch") == "0", "pitch mark after CLEAR: %s", get(s, "mm_osc_pitch").c_str());
  CHECK(get(s, "mod_bar").find("Removed") == 0, "prompt after CLEAR: %s", get(s, "mod_bar").c_str());
  CHECK(modCount(s) == before, "CLEAR left %s routings (before: %s)", modCount(s).c_str(), before.c_str());
  CHECK(get(s, "mod_sel") == "0" && get(s, "mod_has") == "0", "DEPTH/CLEAR or CLEAR ALL shown after CLEAR");
  std::string other = get(s, "mod_slot_display");
  ptap(s, "mod_clear");                                         // nothing picked now: CLEAR does nothing
  CHECK(get(s, "mod_slot_display") == other, "CLEAR with nothing picked removed a routing");
  // CL.ALL: two routings on this page (OSC) and one on FILTER; it asks, CANCEL leaves them, THIS PAGE removes the two,
  // ALL PAGES the last one
  mpcUndo.clear();                                             // MPC's history from here on (UNDO below)
  // (a tap within a plate's flash, a quarter of a second, would have the lit plate as MPC's value before it, and its
  // UNDO would be a tap on that plate: taps here are as far apart as fingers make them)
  for (int n : {P_MM_F1_CUTOFF - P_MM_FIRST + 1, pitch, P_MM_OSC_P2 - P_MM_FIRST + 1}) {   // (on FILTER, then back on
    mpcSeti(s, "mod_pick", n);                                                            // OSC: THIS PAGE is OSC)
    reportedKeys(s, 130);
  }
  std::string three = modCount(s);
  ptap(s, "mod_clear_all");
  CHECK(get(s, "mod_ask") == "1" && get(s, "mod_bar").find("2 on OSC, 3 in all") != std::string::npos,
        "CL.ALL's question: %s", get(s, "mod_bar").c_str());
  ptap(s, "mod_ask_cancel");
  CHECK(get(s, "mod_ask") == "0" && modCount(s) == three, "CANCEL: ask %s, %s routings", get(s, "mod_ask").c_str(),
        modCount(s).c_str());
  ptap(s, "mod_clear_here");                                    // not asked: nothing
  CHECK(modCount(s) == three, "THIS PAGE unasked removed routings");
  ptap(s, "mod_clear_all");
  ptap(s, "mod_clear_here");
  CHECK(get(s, "mod_bar").find("Removed 2") == 0 && get(s, "mod_ask") == "0", "THIS PAGE: %s",
        get(s, "mod_bar").c_str());
  CHECK(get(s, "mm_f1_cutoff") == "2" && get(s, "mod_has") == "1", "THIS PAGE took FILTER's routing too");
  ptap(s, "mod_clear_all");
  ptap(s, "mod_clear_every");
  CHECK(modCount(s) == before && get(s, "mod_bar").find("Removed 1") == 0, "ALL PAGES: %s routings, %s",
        modCount(s).c_str(), get(s, "mod_bar").c_str());
  // MPC's UNDO, step by step back through the history above; REDO
  CHECK(mpcUndoPress(s), "UNDO of ALL PAGES sent nothing (it rests where it was before the tap)");
  CHECK(modCount(s) != before, "UNDO of ALL PAGES left %s routings", modCount(s).c_str());
  CHECK(get(s, "mm_f1_cutoff") == "2" && get(s, "mod_ask") == "1" && get(s, "mod_bar").find("Clear LFO 2?") == 0,
        "UNDO of ALL PAGES: mark %s, ask %s, %s", get(s, "mm_f1_cutoff").c_str(), get(s, "mod_ask").c_str(),
        get(s, "mod_bar").c_str());
  echo(s, "mod_clear_every");                                  // the echo of UNDO's value: nothing more
  CHECK(get(s, "mod_ask") == "1", "an echo of UNDO took another step back");
  CHECK(mpcUndoPress(s) && get(s, "mod_ask") == "0", "UNDO of CL.ALL left the question up");
  CHECK(mpcUndoPress(s), "UNDO of THIS PAGE sent nothing");
  CHECK(modCount(s) == three && get(s, "mm_osc_p2") == "4", "UNDO of THIS PAGE: %s routings (want %s), osc_p2 %s",
        modCount(s).c_str(), three.c_str(), get(s, "mm_osc_p2").c_str());
  CHECK(mpcRedoPress(s), "REDO of THIS PAGE sent nothing");
  CHECK(get(s, "mm_osc_p2") == "0" && get(s, "mm_f1_cutoff") == "2", "REDO of THIS PAGE: osc_p2 %s, f1_cutoff %s",
        get(s, "mm_osc_p2").c_str(), get(s, "mm_f1_cutoff").c_str());
  CHECK(mpcUndoPress(s) && modCount(s) == three, "UNDO again after REDO: %s routings", modCount(s).c_str());
  for (int k = 0; k < 4; ++k) CHECK(mpcUndoPress(s), "UNDO %d of CL.ALL, THIS PAGE unasked, CANCEL, CL.ALL", k + 1);
  CHECK(get(s, "mod_ask") == "0" && modCount(s) == three, "UNDO back to before CL.ALL: ask %s, %s routings",
        get(s, "mod_ask").c_str(), modCount(s).c_str());
  reportedKeys(s, 130);
  // the three plate taps that made them, back one by one: each UNDO arrives, as each rests elsewhere than before
  for (int k = 3; k > 0; --k) {
    CHECK(mpcUndoPress(s), "UNDO of plate tap %d sent nothing", k);
    reportedKeys(s, 130);
  }
  CHECK(modCount(s) == before, "UNDO of the three plate taps left %s routings (want %s)", modCount(s).c_str(),
        before.c_str());
  CHECK(mpcRedoPress(s) && get(s, "mm_f1_cutoff") == "4", "REDO of a plate tap: f1_cutoff %s",
        get(s, "mm_f1_cutoff").c_str());
  reportedKeys(s, 130);
  ptap(s, "mod_done");
  CHECK(get(s, "mod_mode") == "0", "DONE");
  CHECK(mpcUndoPress(s) && get(s, "mod_mode") == "1", "UNDO of DONE left pick mode off");
  ptap(s, "mod_done");
  CHECK(mpcUndoPress(s) && mpcUndoPress(s) && modCount(s) == before, "UNDO of DONE and of the plate: %s routings",
        modCount(s).c_str());
  ptap(s, "mod_done");
  // another page's list: its own parameter (FILTER's), the page in CL.ALL's question
  mpc_engine_popup(s, "mod_pick_src_2", 1);
  mpcSeti(s, "mod_pick_src_2", lfo2);
  mpc_engine_popup(s, "mod_pick_src_2", 0);
  rep = reportedKeys(s, 2);
  CHECK(get(s, "mod_mode") == "1" && has(rep, "mod_pick_src_2") && get(s, "mod_pick_src_2") != std::to_string(lfo2),
        "a pick from FILTER's list: mode %s", get(s, "mod_mode").c_str());
  mpcSeti(s, "mod_pick", P_MM_F1_CUTOFF - P_MM_FIRST + 1);
  reportedKeys(s, 130);
  ptap(s, "mod_clear_all");
  CHECK(get(s, "mod_bar").find(" on FILTER, ") != std::string::npos, "CL.ALL's question on FILTER: %s",
        get(s, "mod_bar").c_str());
  ptap(s, "mod_ask_cancel");
  for (int k = 0; k < 2; ++k) ptap(s, "mod_clear_all"), ptap(s, "mod_clear_every");   // leave no routing behind
  ptap(s, "mod_done");
  printf("ok   pick mode: LFO 2 -> Pitch made, depth, list marks, selected again, cleared, CL.ALL page/all, UNDO/REDO,"
         " FILTER's list (%d targets can't take LFO 2)\n", cant);
}

// The MOD list (the MOD page): NEW (the MOD page's source list) starts pick mode, whose plates make the routings; the
// rows show them sorted by target, each row's depth and source can be changed in place (a source pick is a step of
// MPC's UNDO, as pick mode's taps), CLEAR removes the selected row, CLEAR ALL asks first; UP / DOWN page the rows.
int mlCount(void *s) {                                         // "a-b / n" or "none"
  std::string p = get(s, "ml_pos");
  size_t at = p.find('/');
  return at == std::string::npos ? 0 : atoi(p.c_str() + at + 1);
}
// the row (1..) whose target's name has `target` and whose source is one of `sources` (the patch has routings of its own)
int mlRowOf(void *s, const char *target, std::vector<std::string> sources = {"LFO 2", "Velocity"}) {
  for (int r = 1; r <= ML_ROWS; ++r) {
    std::string n = std::to_string(r);
    if (get(s, ("ml_row_" + n).c_str()) == "1" && get(s, ("ml_tgt_" + n).c_str()).find(target) != std::string::npos &&
        std::find(sources.begin(), sources.end(), get(s, ("ml_src_" + n + "_display").c_str())) != sources.end())
      return r;
  }
  return 0;
}
// ... on whichever page it is: UP to the first page, then DOWN until it shows (0: on none)
int mlFind(void *s, const char *target, std::vector<std::string> sources = {"LFO 2", "Velocity"}) {
  for (int k = 0; k < 10; ++k) tap(s, "ml_up");
  for (int k = 0; k < 10; ++k) {
    if (int r = mlRowOf(s, target, sources)) return r;
    tap(s, "ml_down");
  }
  return 0;
}
void testModList(void *s) {
  const int lfo2 = 18, velocity = 1;
  const int pitch = P_MM_OSC_PITCH - P_MM_FIRST + 1, cutoff = P_MM_F1_CUTOFF - P_MM_FIRST + 1;
  mpcUndo.clear(), mpcRedo.clear();
  int before = mlCount(s);
  CHECK(get(s, "ml_ask") == "0", "CLEAR ALL's question up at start");
  // NEW: the MOD page's list starts pick mode; the target is tapped on another page (here: Cutoff, then Pitch)
  mpc_engine_popup(s, "mod_pick_src_5", 1);
  mpcSeti(s, "mod_pick_src_5", lfo2);
  mpc_engine_popup(s, "mod_pick_src_5", 0);
  reportedKeys(s, 2);
  CHECK(get(s, "mod_mode") == "1" && get(s, "ml_info").find("any page") != std::string::npos,
        "NEW: mode %s, info %s", get(s, "mod_mode").c_str(), get(s, "ml_info").c_str());
  for (int n : {cutoff, pitch}) mpcSeti(s, "mod_pick", n), reportedKeys(s, 130);
  ptap(s, "mod_done");
  CHECK(mlCount(s) == before + 2, "NEW made %d routings, not 2", mlCount(s) - before);
  int rc = mlFind(s, "Cutoff"), nc = atoi(get(s, ("ml_num_" + std::to_string(rc)).c_str()).c_str());
  int rp = mlFind(s, "Pitch"), np = atoi(get(s, ("ml_num_" + std::to_string(rp)).c_str()).c_str());
  CHECK(rp > 0 && rc > 0 && nc > np, "rows by target: Pitch %d, Cutoff %d", np, nc);
  std::string rs = std::to_string(rp);
  CHECK(get(s, ("ml_src_" + rs + "_display").c_str()) == "LFO 2", "row %d's source: %s", rp,
        get(s, ("ml_src_" + rs + "_display").c_str()).c_str());
  // depth in place: through 0 the routing stays (silent), as DEPTH's
  std::string dk = "ml_depth_" + rs;
  setf(s, dk.c_str(), -0.5);
  CHECK(fabs(atof(get(s, dk.c_str()).c_str()) + 0.5) < 1e-3 && get(s, (dk + "_display").c_str()) == "-50.0 %",
        "row depth -0.5 reads %s (%s)", get(s, dk.c_str()).c_str(), get(s, (dk + "_display").c_str()).c_str());
  CHECK(get(s, "ml_sel") == std::to_string(rp - 1), "a depth touch didn't select row %d: %s", rp,
        get(s, "ml_sel").c_str());
  setf(s, dk.c_str(), 0.0);
  CHECK(mlRowOf(s, "Pitch") == rp && get(s, (dk + "_display").c_str()) == "+0.0 %", "row depth 0 removed the routing");
  setf(s, dk.c_str(), -0.5);
  // the source in place: Velocity instead, the same depth; the value rests (reported), UNDO puts LFO 2 back
  mpcSeti(s, ("ml_src_" + rs).c_str(), velocity);
  auto rep = reportedKeys(s, 2);
  rp = mlRowOf(s, "Pitch"), rs = std::to_string(rp), dk = "ml_depth_" + rs;
  CHECK(get(s, ("ml_src_" + rs + "_display").c_str()) == "Velocity" && fabs(atof(get(s, dk.c_str()).c_str()) + 0.5) < 1e-3,
        "re-routed: %s at %s", get(s, ("ml_src_" + rs + "_display").c_str()).c_str(), get(s, dk.c_str()).c_str());
  CHECK(has(rep, ("ml_src_" + rs).c_str()) && get(s, ("ml_src_" + rs).c_str()) != std::to_string(velocity),
        "the source list's value didn't go to a rest: %s", get(s, ("ml_src_" + rs).c_str()).c_str());
  CHECK(mpcUndoPress(s), "UNDO of a source pick sent nothing");
  rp = mlRowOf(s, "Pitch"), rs = std::to_string(rp);
  CHECK(get(s, ("ml_src_" + rs + "_display").c_str()) == "LFO 2", "UNDO of the source: %s",
        get(s, ("ml_src_" + rs + "_display").c_str()).c_str());
  CHECK(mpcRedoPress(s) && get(s, ("ml_src_" + rs + "_display").c_str()) == "Velocity", "REDO of the source: %s",
        get(s, ("ml_src_" + rs + "_display").c_str()).c_str());
  // CLEAR: the selected row
  rc = mlFind(s, "Cutoff");
  seti(s, "ml_sel", rc - 1);
  ptap(s, "ml_clear");
  CHECK(mlFind(s, "Cutoff") == 0 && mlCount(s) == before + 1 && get(s, "ml_info") == "Removed LFO 2 > " +
        std::string("Filter 1 Cutoff"), "CLEAR: %d routings, %s", mlCount(s), get(s, "ml_info").c_str());
  CHECK(mpcUndoPress(s) && mlFind(s, "Cutoff") > 0, "UNDO of CLEAR left Cutoff out");
  // CLEAR ALL asks; CANCEL leaves them, YES removes them all, UNDO puts them back
  int all = mlCount(s);
  ptap(s, "ml_clear_all");
  CHECK(get(s, "ml_ask") == "1" && get(s, "ml_info") == "Clear all " + std::to_string(all) + " routings?",
        "CLEAR ALL's question: %s %s", get(s, "ml_ask").c_str(), get(s, "ml_info").c_str());
  ptap(s, "ml_no");
  CHECK(get(s, "ml_ask") == "0" && mlCount(s) == all, "CANCEL: ask %s, %d routings", get(s, "ml_ask").c_str(), mlCount(s));
  ptap(s, "ml_yes");                                          // not asked: nothing
  CHECK(mlCount(s) == all, "YES unasked removed routings");
  ptap(s, "ml_clear_all");
  ptap(s, "ml_yes");
  CHECK(mlCount(s) == 0 && get(s, "ml_pos") == "none" && get(s, "ml_row_1") == "0", "YES left %d routings", mlCount(s));
  CHECK(mpcUndoPress(s) && mlCount(s) == all && get(s, "ml_ask") == "1", "UNDO of YES: %d routings, ask %s",
        mlCount(s), get(s, "ml_ask").c_str());
  ptap(s, "ml_no");
  // more routings than rows: DOWN shows the next page, the selection moves into it; UP back
  mpc_engine_popup(s, "mod_pick_src_5", 1);
  mpcSeti(s, "mod_pick_src_5", lfo2);
  mpc_engine_popup(s, "mod_pick_src_5", 0);
  for (int k = 0; k < 7; ++k) mpcSeti(s, "mod_pick", P_MM_OSC_P1 - P_MM_FIRST + 1 + k), reportedKeys(s, 130);
  ptap(s, "mod_done");
  int n = mlCount(s);
  CHECK(n > ML_ROWS, "%d routings, not more than a page", n);
  CHECK(get(s, "ml_pos") == "1-" + std::to_string(ML_ROWS) + " / " + std::to_string(n), "first page: %s",
        get(s, "ml_pos").c_str());
  tap(s, "ml_down");
  CHECK(get(s, "ml_pos").find(std::to_string(ML_ROWS + 1) + "-") == 0 && get(s, "ml_sel") == "0" &&
        get(s, "ml_num_1") == std::to_string(ML_ROWS + 1), "DOWN: %s, selected %s, row 1 is %s", get(s, "ml_pos").c_str(),
        get(s, "ml_sel").c_str(), get(s, "ml_num_1").c_str());
  const int last = (n - 1) / ML_ROWS * ML_ROWS + 1;           // the last page's first number
  for (int k = 0; k < 10; ++k) tap(s, "ml_down");             // past the last page: it stays
  const int shown = n - last + 1;                              // the rows the last page fills; the rest are hidden
  CHECK(get(s, "ml_pos") == std::to_string(last) + "-" + std::to_string(n) + " / " + std::to_string(n) &&
        get(s, ("ml_row_" + std::to_string(shown)).c_str()) == "1" &&
        (shown == ML_ROWS || get(s, ("ml_row_" + std::to_string(shown + 1)).c_str()) == "0"),
        "DOWN to the end: %s", get(s, "ml_pos").c_str());
  tap(s, "ml_up");
  CHECK(get(s, "ml_pos").find(std::to_string(last - ML_ROWS) + "-") == 0, "UP: %s", get(s, "ml_pos").c_str());
  for (int k = 0; k < 10; ++k) tap(s, "ml_up");
  CHECK(get(s, "ml_pos").find("1-") == 0, "UP to the top: %s", get(s, "ml_pos").c_str());
  // a host write to a display-only one (MPC's echo) changes nothing
  echo(s, "ml_row_1"), echo(s, "ml_ask");
  CHECK(mlCount(s) == n, "an echo changed the list");
  ptap(s, "ml_clear_all");
  ptap(s, "ml_yes");
  CHECK(mlCount(s) == 0, "the list isn't empty after CLEAR ALL: %d", mlCount(s));
  printf("ok   MOD list: NEW, rows by target, depth and source in place (UNDO/REDO), CLEAR, CLEAR ALL asks (UNDO), "
         "%d routings paged by %d\n", n, ML_ROWS);
}

// The OSC page's waveform (wf_1..wf_128): blocks as the wrapper runs them, each followed by mpc_engine_changed()
// until it says none is left (main() sets display.conf's interval to 2 ms, so a change is drawn at once). Returns the
// values reported; *maxPerBlock the most in one block, *order false when the beam went backwards within a block (it
// goes round: one wrap to the left edge is allowed).
// The VOICE / PATCH pop-over: opened and closed from its corner, its sub-pages; the browser's three lists (SOURCE,
// TYPE, patches): a touch on a row (it selects), on a column's title (the wheel's column, nothing else), the data wheel
// stepping the selection of that column (pb_nav, the pads' shared value; MPC's read-back plus 0.01 a click), a drag
// (pb_nav moving right after a touch: the rows scroll, the touch's selection is taken back), the scroll bars, paging, a
// patch loading once the selection rests (or on a push of the wheel), REVERT; grouped by source, the search with the
// keyboard, OPTIONS
std::string row(void *s, char x, int r) { return get(s, ("pb" + std::string(1, x) + "_" + std::to_string(r)).c_str()); }
std::string rowKey(char x, const char *what, int r) { return "pb" + std::string(1, x) + "_" + what + "_" + std::to_string(r); }
int rowOf(void *s, char x, const std::string &text) {
  for (int r = 1; r <= PB_ROWS; ++r)
    if (row(s, x, r) == text) return r;
  return 0;
}
void touchRow(void *s, char x, int r) { tap(s, rowKey(x, "tap", r).c_str()); }
void nav(void *s, double d) {                  // a move of pb_nav from what MPC read back
  setf(s, "pb_nav", atof(get(s, "pb_nav").c_str()) + d);
  reportedKeys(s, 1);
}
void wheel(void *s, int clicks) {
  for (int i = 0; i < abs(clicks); ++i) nav(s, clicks > 0 ? 0.01 : -0.01);
}
void settle(void *s) { render(s, 44100 * 6 / 10); }   // past a touch: pb_nav's next move is the wheel's
int kbKey(const char *name) {
  static const char *keys[] = KB_KEYS;
  for (int i = 0; i < KB_KEY_COUNT; ++i)
    if (!strcmp(keys[i], name)) return i + 1;
  return 0;
}
void type(void *s, const char *text) {
  for (const char *c = text; *c; ++c) {
    char k[2] = {(char)toupper((unsigned char)*c), 0};
    seti(s, "kb_key", kbKey(*c == ' ' ? "SPACE" : k));
    reportedKeys(s, 1);
  }
}
int kind(void *s, int r) { return atoi(get(s, ("pbp_kind_" + std::to_string(r)).c_str()).c_str()); }
void testPopover(void *s) {
  CHECK(get(s, "vp_view") == "0" && get(s, "vp_shown") == "0", "pop-over: closed at first");
  tap(s, "vp_open");
  CHECK(get(s, "vp_view") == "1" && get(s, "vp_shown") == "1", "pop-over: open on BROWSE (%s)", get(s, "vp_view").c_str());
  seti(s, "vp_page", 1);
  CHECK(get(s, "vp_view") == "2", "pop-over: VOICE (%s)", get(s, "vp_view").c_str());
  tap(s, "vp_close");
  CHECK(get(s, "vp_view") == "0", "pop-over: CLOSE");
  tap(s, "vp_open");
  CHECK(get(s, "vp_view") == "2", "pop-over: opens on the sub-page last shown");
  seti(s, "vp_page", 0);
  CHECK(get(s, "pb_focus") == "0", "browser: no column framed before a touch (%s)", get(s, "pb_focus").c_str());
  // the lists open on the browsed patch's source and type
  CHECK(row(s, 's', 1) == "All" && row(s, 's', 2) == "Factory", "browser: sources %s, %s", row(s, 's', 1).c_str(),
        row(s, 's', 2).c_str());
  // SOURCE: Factory; TYPE: Leads
  int r = rowOf(s, 's', "Factory");
  CHECK(r > 0, "browser: Factory in SOURCE");
  touchRow(s, 's', r);
  CHECK(get(s, "pbs_sel") == std::to_string(r) && get(s, "pb_focus") == "1", "browser: Factory selected (%s, focus %s)",
        get(s, "pbs_sel").c_str(), get(s, "pb_focus").c_str());
  CHECK(row(s, 't', 1) == "All", "browser: TYPE starts with All");
  tap(s, "pbt_dn");
  CHECK(get(s, "pb_focus") == "2", "browser: DOWN gives its column the wheel");
  tap(s, "pbt_up");
  for (int i = 0; i < 6 && !rowOf(s, 't', "Leads"); ++i) tap(s, "pbt_dn");
  r = rowOf(s, 't', "Leads");
  CHECK(r > 0, "browser: Leads in Factory's types");
  touchRow(s, 't', r);
  CHECK(get(s, "pb_pos") == "131", "browser: Factory Leads are 131 (%s)", get(s, "pb_pos").c_str());
  CHECK(kind(s, 1) == 0 && get(s, "pbp_info_1").empty(), "browser: one source and type: no titles, no info (%d, %s)",
        kind(s, 1), get(s, "pbp_info_1").c_str());
  // the list from its top (the scroll bar to the top), a touch on row 2: it loads once it rests
  setf(s, "pbp_bar", 0.9999);   // (a drag to the top)
  std::string first[PB_ROWS + 1];
  for (int i = 1; i <= PB_ROWS; ++i) first[i] = row(s, 'p', i);
  std::string name = row(s, 'p', 2), before = get(s, "patch_name");
  touchRow(s, 'p', 2);
  CHECK(get(s, "pbp_sel") == "2" && get(s, "pb_focus") == "3", "browser: row 2 selected (%s)", get(s, "pbp_sel").c_str());
  CHECK(get(s, "patch_name") == before, "browser: nothing loaded before the selection rests");
  render(s, 44100 / 2);
  waitLoaded(s);
  CHECK(get(s, "patch_name") == name, "browser: %s loaded (%s)", name.c_str(), get(s, "patch_name").c_str());
  CHECK(get(s, "vp_back") == "1", "browser: REVERT shown after a load");
  // the wheel: rows 3..7, then past row 7: the list scrolls, the selection stays on the last row
  settle(s);
  wheel(s, 5);
  CHECK(get(s, "pbp_sel") == "7" && row(s, 'p', 7) == first[7], "browser: the wheel to row 7 (%s)", get(s, "pbp_sel").c_str());
  wheel(s, 1);
  CHECK(get(s, "pbp_sel") == "7" && row(s, 'p', 6) == first[7], "browser: the wheel past the last row scrolls (%s)",
        get(s, "pbp_sel").c_str());
  std::string eighth = row(s, 'p', 7);
  echo(s, "pb_nav");                             // MPC's echo of the value reported: nothing
  echo(s, "pbp_sel");
  CHECK(row(s, 'p', 7) == eighth && get(s, "pbp_sel") == "7", "browser: an echo moves nothing");
  wheel(s, -7);
  CHECK(get(s, "pbp_sel") == "1" && row(s, 'p', 1) == first[1], "browser: the wheel back to the first row (%s, %s)",
        get(s, "pbp_sel").c_str(), row(s, 'p', 1).c_str());
  nav(s, 0.02);                                  // a fast click: two rows
  CHECK(get(s, "pbp_sel") == "3", "browser: a fast wheel click steps two (%s)", get(s, "pbp_sel").c_str());
  nav(s, -0.02);
  render(s, 44100 / 2);
  waitLoaded(s);
  CHECK(get(s, "patch_name") == first[1], "browser: only where the wheel stopped loads (%s)", get(s, "patch_name").c_str());
  // a drag: a touch on row 4 and the finger moving up at once: the rows scroll, row 4 isn't selected after all
  touchRow(s, 'p', 4);
  CHECK(get(s, "pbp_sel") == "4", "browser: the drag's touch selects at first");
  for (int i = 0; i < 3; ++i) nav(s, 0.1);
  CHECK(row(s, 'p', 1) == first[2] && get(s, "pbp_sel") == "0", "browser: the drag scrolls one row, takes the touch's "
        "selection back (row 1 %s, lit %s)", row(s, 'p', 1).c_str(), get(s, "pbp_sel").c_str());
  for (int i = 0; i < 3; ++i) nav(s, -0.1);
  CHECK(row(s, 'p', 1) == first[1] && get(s, "pbp_sel") == "1", "browser: dragged back (%s)", row(s, 'p', 1).c_str());
  render(s, 44100 / 2);
  CHECK(get(s, "patch_name") == first[1], "browser: the dragged-over row didn't load (%s)", get(s, "patch_name").c_str());
  // a column's title: the wheel's column, nothing selected; a push of the wheel hands it to the next column
  std::string srcSel = get(s, "pbs_sel");
  tap(s, "pbs_head");
  CHECK(get(s, "pb_focus") == "1" && get(s, "pbs_sel") == srcSel, "browser: SOURCE's title gives it the wheel (%s)",
        get(s, "pb_focus").c_str());
  settle(s);
  wheel(s, 1);
  CHECK(get(s, "pbs_sel") == std::to_string(atoi(srcSel.c_str()) + 1), "browser: the wheel steps SOURCE (%s)",
        get(s, "pbs_sel").c_str());
  wheel(s, -1);
  CHECK(get(s, "pbs_sel") == srcSel && get(s, "pb_pos") == "131", "browser: back to Factory, Leads still chosen (%s, %s)",
        get(s, "pbs_sel").c_str(), get(s, "pb_pos").c_str());
  tap(s, "pb_push");
  CHECK(get(s, "pb_focus") == "2", "browser: a push hands the wheel to TYPE (%s)", get(s, "pb_focus").c_str());
  tap(s, "pb_push");
  CHECK(get(s, "pb_focus") == "3", "browser: ... and to the patches (%s)", get(s, "pb_focus").c_str());
  wheel(s, 1);
  tap(s, "pb_push");                             // loads at once
  render(s, 256);
  waitLoaded(s);
  CHECK(get(s, "patch_name") == first[2], "browser: a push loads the selected patch at once (%s)",
        get(s, "patch_name").c_str());
  // the scroll bars: to the bottom, the end of the list; SOURCE's too; one that fits has none
  // (the thumb: 7 of 131 rows, its top and end frames two edge positions apart at least)
  CHECK(atof(get(s, "pbp_bar_end").c_str()) > 0 &&
        atof(get(s, "pbp_bar").c_str()) > atof(get(s, "pbp_bar_end").c_str()), "browser: the thumb (%s .. %s)",
        get(s, "pbp_bar").c_str(), get(s, "pbp_bar_end").c_str());
  setf(s, "pbp_bar", 0.0);
  std::string last = row(s, 'p', PB_ROWS);
  CHECK(fabs(atof(get(s, "pbp_bar_end").c_str()) - 1.0) < 1e-4 && !last.empty(),
        "browser: the scroll bar at the bottom: its end there (%s)", get(s, "pbp_bar_end").c_str());
  tap(s, "pbp_dn");
  CHECK(last == row(s, 'p', PB_ROWS), "browser: the scroll bar had the end of the list: DOWN stays");
  setf(s, "pbp_bar", 0.9999);   // (a drag to the top)
  CHECK(row(s, 'p', 1) == first[1], "browser: the scroll bar to the top (%s)", row(s, 'p', 1).c_str());
  CHECK(get(s, "pbt_bar") == "0.000000" || atof(get(s, "pbt_bar").c_str()) > 0, "browser: TYPE's bar answers");
  // SOURCE All with Leads: grouped by source, a title row before each source's patches, the wheel over the titles
  setf(s, "pbs_bar", 0.9999);   // (a drag to the top)
  touchRow(s, 's', 1);
  CHECK(atoi(get(s, "pb_pos").c_str()) > 131, "browser: All sources' Leads (%s)", get(s, "pb_pos").c_str());
  setf(s, "pbp_bar", 0.9999);   // (a drag to the top)
  CHECK(kind(s, 1) == 1 && get(s, "pbp_head_1").find("Factory") == 0 && row(s, 'p', 1).empty(),
        "browser: the first row is Factory's title (%d, %s)", kind(s, 1), get(s, "pbp_head_1").c_str());
  // the whole list, a page at a time (the last page overlaps the one before: its rows already seen are skipped): the
  // titles' counts add up to the patches
  auto page = [&](std::vector<std::string> &rows) {
    rows.clear();
    for (int i = 1; i <= PB_ROWS; ++i)
      rows.push_back(std::to_string(kind(s, i)) + "|" + get(s, ("pbp_head_" + std::to_string(i)).c_str()) + "|" +
                     row(s, 'p', i) + "|" + get(s, ("pbp_info_" + std::to_string(i)).c_str()));
  };
  int titles = 0, sum = 0;
  std::vector<std::string> prev, cur;
  page(cur);
  for (int guard = 0; guard < 1000; ++guard) {
    int skip = 0;                              // rows of this page the last one showed
    if (!prev.empty())
      for (int k = PB_ROWS; k > 0 && !skip; --k)
        if (std::equal(prev.end() - k, prev.end(), cur.begin())) skip = k;
    if (!prev.empty() && skip == PB_ROWS) break;   // DOWN at the end: the same rows
    for (int i = skip; i < PB_ROWS; ++i)
      if (cur[i][0] == '1') {
        std::string h = cur[i].substr(2, cur[i].find('|', 2) - 2);
        ++titles, sum += atoi(h.c_str() + h.rfind(' ') + 1);
      }
    prev = cur;
    tap(s, "pbp_dn");
    page(cur);
  }
  CHECK(titles > 5 && sum == atoi(get(s, "pb_pos").c_str()), "browser: %d titles counting %d of %s patches", titles, sum,
        get(s, "pb_pos").c_str());
  CHECK(kind(s, PB_ROWS) == 3, "browser: the list's last row closes its box (%d)", kind(s, PB_ROWS));
  setf(s, "pbp_bar", 0.9999);   // (a drag to the top)
  touchRow(s, 'p', 2);
  settle(s);
  bool onTitle = false;
  for (int i = 0; i < 40; ++i) {
    wheel(s, 1);
    int lit = atoi(get(s, "pbp_sel").c_str());
    if (lit < 1 || kind(s, lit) == 1) onTitle = true;
  }
  CHECK(!onTitle, "browser: the wheel stepped onto a title");
  // OPTIONS: the panel; group by source off: no titles, the source on each row
  tap(s, "pb_opts_tap");
  CHECK(get(s, "pb_opts") == "1", "browser: OPTIONS shows its panel");
  seti(s, "pb_group", 0);
  setf(s, "pbp_bar", 0.9999);   // (a drag to the top)
  CHECK(kind(s, 1) == 0 && !row(s, 'p', 1).empty() && !get(s, "pbp_info_1").empty() &&
        get(s, "pbp_info_1").find(',') == std::string::npos,
        "browser: ungrouped, the source on the row, not the type (%d, %s)", kind(s, 1), get(s, "pbp_info_1").c_str());
  CHECK(exists(std::string(get(s, "test_user_dir")) + "/browser.conf"), "browser: OPTIONS kept in browser.conf");
  touchRow(s, 'p', 1);
  CHECK(get(s, "pb_opts") == "0", "browser: a touch elsewhere closes OPTIONS");
  seti(s, "pb_group", 1);
  // the search: the keyboard over BROWSE, the list following the typing (TYPE All: the four Clarinets)
  setf(s, "pbt_bar", 0.9999);   // (a drag to the top)
  touchRow(s, 't', 1);
  CHECK(get(s, "pb_find_state") == "1", "search: the field empty (%s)", get(s, "pb_find_state").c_str());
  tap(s, "pb_find_open");
  CHECK(get(s, "vp_view") == "3" && get(s, "kb_shift") == "1" && get(s, "pb_find_state") == "0",
        "search: the keyboard shown (%s)", get(s, "vp_view").c_str());
  type(s, "clarinet");                           // (4 Clarinets, 2 Bass Clarinets, 2 Closeup Clarinets)
  CHECK(get(s, "kb_text") == "clarinet|" && get(s, "pb_pos") == "8" && get(s, "kb_info") == "8 patches found",
        "search: %s finds %s (%s)", get(s, "kb_text").c_str(), get(s, "pb_pos").c_str(), get(s, "kb_info").c_str());
  CHECK(get(s, "kb_key") == "0", "search: the key reported back");
  seti(s, "kb_key", kbKey("DEL"));
  CHECK(get(s, "kb_text") == "clarine|", "search: DEL (%s)", get(s, "kb_text").c_str());
  seti(s, "kb_key", kbKey("DONE"));
  CHECK(get(s, "vp_view") == "1" && get(s, "pb_find") == "clarine" && get(s, "pb_find_state") == "2",
        "search: DONE, back to the lists (%s)", get(s, "vp_view").c_str());
  setf(s, "pbp_bar", 0.9999);   // (a drag to the top)
  CHECK(kind(s, 1) == 1 && kind(s, 2) == 3 && row(s, 'p', 2) == "Clarinet" && get(s, "pbp_info_2") == "Winds",
        "search: grouped, each Clarinet its source's (%d %d %s, %s)", kind(s, 1), kind(s, 2), row(s, 'p', 2).c_str(),
        get(s, "pbp_info_2").c_str());
  tap(s, "pb_find_open");
  seti(s, "kb_key", kbKey("CLEAR"));
  seti(s, "kb_key", kbKey("SHIFT"));
  type(s, "zq");
  CHECK(get(s, "kb_text") == "Zq|" && get(s, "kb_info") == "No patch found" && row(s, 'p', 1).find("No patch") == 0,
        "search: SHIFT for one letter, nothing found (%s, %s, %s)", get(s, "kb_text").c_str(), get(s, "kb_info").c_str(),
        row(s, 'p', 1).c_str());
  seti(s, "vp_page", 0);                         // the BROWSE tab: the keyboard closes
  CHECK(get(s, "vp_view") == "1", "search: the tab closes the keyboard");
  tap(s, "pb_find_clear");
  CHECK(get(s, "pb_find_state") == "1" && atoi(get(s, "pb_pos").c_str()) > 1000, "search: X clears it (%s)",
        get(s, "pb_pos").c_str());
  // REVERT: the sound from before the first load
  tap(s, "vp_revert");
  CHECK(get(s, "patch_name") == before, "browser: REVERT back to %s (%s)", before.c_str(), get(s, "patch_name").c_str());
  CHECK(get(s, "vp_back") == "0", "browser: REVERT once");
  int rs = atoi(get(s, "pbp_sel").c_str());      // the list on the reverted patch, or none lit: not the one tried first
  CHECK(rs < 1 || rs > PB_ROWS || row(s, 'p', rs) == before, "browser: after REVERT row %d (%s) is lit, not %s", rs,
        rs >= 1 && rs <= PB_ROWS ? row(s, 'p', rs).c_str() : "", before.c_str());
  tap(s, "vp_open");
  CHECK(get(s, "vp_view") == "0" && get(s, "pb_focus") == "0" && get(s, "pbp_sel") == "0",
        "pop-over: the corner closes it (nothing of BROWSE shown)");
  printf("ok   the VOICE / PATCH pop-over: touch, wheel, drag, scroll bars, groups, search, OPTIONS\n");
}

int waveRun(void *s, int blocks, int *maxPerBlock, bool *order) {
  int total = 0;
  char key[64];
  for (int b = 0; b < blocks; ++b) {
    render(s, 128);
    int inBlock = 0, last = -1, wraps = 0;
    while (mpc_engine_changed(s, key, sizeof key) > 0) {
      int c = atoi(key + 3);                         // wf_N (a column's top) or wb_N (its bottom), in that order
      if (c < last) ++wraps;
      last = c, ++inBlock, ++total;
    }
    if (order && wraps > 1) *order = false;
    if (maxPerBlock && inBlock > *maxPerBlock) *maxPerBlock = inBlock;
  }
  return total;
}
std::vector<int> waveLevels(void *s, const char *which = "wf") {
  std::vector<int> v;
  char k[16];
  for (int c = 1; c <= P_WF_128 - P_WF_1 + 1; ++c)
    snprintf(k, sizeof k, "%s_%d", which, c), v.push_back(atoi(get(s, k).c_str()));
  return v;
}
// The audio input: a SurgeXXL Audio Send (here its link code, src/audio_link.h) writes a tone each host block; with
// oscillator 1 on Audio In and the others muted, a held note plays it; with the link silent (or no sender) it does not.
// The host blocks come as the wrapper gives them: song_pos() first, then render() (here split as MPC's sample-accurate
// MIDI would split it).
void testAudioIn(void *s) {
  sxxl_link_t *L = sxxl_link_open(0);
  CHECK(L, "audio in: the sender's link opens");
  if (!L) return;
  sxxl_tx_t tx;
  sxxl_tx_init(&tx, L);
  seti(s, "osc_sel", 0);
  seti(s, "osc_type", 4);   // Audio In
  set(s, "mute_o1", "0");
  set(s, "mute_o2", "1");
  set(s, "mute_o3", "1");
  set(s, "mute_noise", "1");
  set(s, "mute_r12", "1");
  set(s, "mute_r23", "1");
  render(s, 1024);
  double ph = 0;
  auto run = [&](int blocks, double amp, bool send) {
    Audio a;
    float lr[256];
    int16_t out[256];
    for (int b = 0; b < blocks; ++b) {
      for (int i = 0; i < 128; ++i) lr[2 * i] = lr[2 * i + 1] = (float)(amp * sin(ph)), ph += 2 * M_PI * 220 / 44100.0;
      if (send) sxxl_tx_write(&tx, lr, 128);
      E->song_pos(s, -1, 120, 0, 128);
      for (int off = 0, n; off < 128; off += n) {
        n = off == 0 ? 37 : 128 - off;
        E->render(s, out, n);
        char key[64];
        while (mpc_engine_changed(s, key, sizeof key) > 0) {}   // the waveform's columns, as the wrapper asks
        for (int i = 0; i < 2 * n; ++i) {
          double v = out[i] / 32768.0;
          a.peak = std::max(a.peak, fabs(v));
          a.sumsq += v * v;
          ++a.n;
        }
      }
    }
    return a.n ? sqrt(a.sumsq / a.n) : 0.0;
  };
  note(s, 60, 110);
  run(40, 0.5, true);                       // settle
  double withTone = run(200, 0.5, true);
  run(100, 0.0, true);                      // the tone's tail (the patch's effects) dies away
  double silentLink = run(200, 0.0, true);
  // the OSC page's waveform shows the input: a tone spans the levels, silence is a flat line
  const int levels = (int)kKeys[P_WF_1].hi + 1, mid = (levels - 1) / 2;
  auto span = [&]() {
    auto v = waveLevels(s), vb = waveLevels(s, "wb");
    return std::make_pair(*std::min_element(vb.begin(), vb.end()), *std::max_element(v.begin(), v.end()));
  };
  auto quiet = span();
  CHECK(quiet.first == mid && quiet.second == mid, "audio in: the waveform of a silent input is flat (%d..%d)",
        quiet.first, quiet.second);
  double toneAgain = run(200, 0.5, true);
  auto tone = span();
  CHECK(tone.second - tone.first >= levels / 4, "audio in: the waveform shows the input tone (levels %d..%d)", tone.first,
        tone.second);
  // String with its Audio In exciter: drawn from the input too
  seti(s, "osc_type", 9);
  run(4, 0.0, true);                          // Surge applies a type change (and its defaults) in the next block
  setf(s, "osc_p1", 1.0);                     // the exciter's last mode: Audio In
  render(s, 512);
  CHECK(get(s, "osc_p1_display").find("Audio") != std::string::npos, "audio in: String's exciter is %s",
        get(s, "osc_p1_display").c_str());
  run(200, 0.0, true);
  auto strQuiet = span();
  run(200, 0.5, true);
  auto strTone = span();
  CHECK(strQuiet.first == mid && strQuiet.second == mid, "audio in: String excited by silence is flat (%d..%d)",
        strQuiet.first, strQuiet.second);
  CHECK(strTone.second - strTone.first >= levels / 8, "audio in: String excited by the tone moves (levels %d..%d)",
        strTone.first, strTone.second);
  seti(s, "osc_type", 4);
  sxxl_tx_release(&tx);
  run(100, 0.5, false);                     // the sender gone: past the stall time, the input is off
  double noSender = run(200, 0.5, false);
  note(s, 60, 0);
  tap(s, "panic");
  render(s, 4410);
  CHECK(withTone > 0.02, "audio in: a held note plays the sent tone (rms %.4f)", withTone);
  CHECK(silentLink < 0.002, "audio in: silence when the sender sends silence (rms %.4f)", silentLink);
  CHECK(toneAgain > 0.02, "audio in: the tone again (rms %.4f)", toneAgain);
  CHECK(noSender < 0.002, "audio in: silence when the sender is gone (rms %.4f)", noSender);
  sxxl_link_close(L, 0);
  seti(s, "osc_type", 0);
  set(s, "mute_o2", "0");
  set(s, "mute_o3", "0");
  printf("ok   audio in: tone rms %.3f, silent link %.4f, no sender %.4f; waveform levels %d..%d (Audio In), %d..%d "
         "(String)\n", withTone, silentLink, noSender, tone.first, tone.second, strTone.first, strTone.second);
}

void testWave(void *s) {
  const int levels = (int)kKeys[P_WF_1].hi + 1, mid = (levels - 1) / 2;
  const char *types[] = {"Classic", "Sine", "Wavetable", "S&H Noise", "Audio In", "FM3", "FM2", "Window", "Modern",
                         "String", "Twist", "Alias"};
  seti(s, "osc_sel", 0);
  waveRun(s, 400);                                       // whatever was showing settles
  CHECK(waveRun(s, 200) == 0, "wave: columns reported with nothing changed");
  for (int t = 0; t < 12; ++t) {
    seti(s, "osc_type", t);
    int maxPer = 0;
    bool order = true;
    int n = waveRun(s, 400, &maxPer, &order);
    auto v = waveLevels(s), vb = waveLevels(s, "wb");
    int lo = *std::min_element(vb.begin(), vb.end()), hi = *std::max_element(v.begin(), v.end()), crossed = 0;
    for (size_t c = 0; c < v.size(); ++c) crossed += vb[c] > v[c];
    CHECK(crossed == 0, "wave: %s: %d columns with the bottom above the top", types[t], crossed);
    if (t == 4) CHECK(lo == mid && hi == mid, "wave: Audio In is not a flat line (%d..%d)", lo, hi);
    else CHECK(hi - lo >= levels / 8, "wave: %s spans only levels %d..%d", types[t], lo, hi);
    CHECK(order, "wave: %s: a sweep went backwards", types[t]);
    CHECK(maxPer <= 6, "wave: %s: %d values in one block (sweep 2 columns per 128 frames)", types[t], maxPer);
    CHECK(waveRun(s, 200) == 0, "wave: %s keeps reporting columns at rest", types[t]);
    printf("     wave %-10s levels %3d..%3d, %3d values reported, slowest slice so far %4d us\n", types[t], lo, hi, n,
           atoi(get(s, "test_wave_us").c_str()));
  }
  // a parameter moves the picture: Classic's Shape from saw to square
  seti(s, "osc_type", 0);
  waveRun(s, 400);
  auto before = waveLevels(s);
  setf(s, "osc_p1", 1.0);
  waveRun(s, 400);
  auto after = waveLevels(s);
  int moved = 0;
  for (size_t i = 0; i < before.size(); ++i) moved += before[i] != after[i];
  CHECK(moved > 32, "wave: Classic Shape moved only %d columns", moved);
  // a wavetable's morph position too
  seti(s, "osc_type", 2);
  seti(s, "wt", 40);
  waveRun(s, 400);
  setf(s, "osc_p1", 0.0);
  waveRun(s, 400);
  before = waveLevels(s);
  setf(s, "osc_p1", 1.0);
  waveRun(s, 400);
  after = waveLevels(s);
  moved = 0;
  for (size_t i = 0; i < before.size(); ++i) moved += before[i] != after[i];
  printf("     wave: wavetable %s, morph 0 -> 1 moved %d columns\n", get(s, "wt_name").c_str(), moved);
  // a control that moves every block (a Q-Link turning): the display still follows, a cycle at a time
  seti(s, "osc_type", 0);
  waveRun(s, 400);
  int turning = 0;
  for (int b = 0; b < 120; ++b) setf(s, "osc_p1", (b % 60) / 59.0), turning += waveRun(s, 1);
  CHECK(turning > 64, "wave: only %d values drawn while a control turned for 120 blocks", turning);
  // a tap steps the speed: 2 (main()'s display.conf) -> 4 -> 8 -> OFF (nothing drawn) -> 1 -> 2
  const char *want[] = {"SWEEP 4", "SWEEP 8", "WAVE OFF", "SWEEP 1", "SWEEP 2"};
  for (int i = 0; i < 5; ++i) {
    tap(s, "wave_tap");
    std::string info = get(s, "wave_info");
    CHECK(info.find(want[i]) == 0, "wave: tap %d shows \"%s\", expected %s", i + 1, info.c_str(), want[i]);
    if (i == 2) {
      setf(s, "osc_p1", 0.3);
      CHECK(waveRun(s, 400) == 0, "wave: values reported while OFF");
    }
  }
  printf("     wave: %d values drawn while a control turned; taps step 4, 8, OFF, 1, 2: %s\n", turning,
         get(s, "wave_info").c_str());
  seti(s, "osc_type", 2);         // back to Wavetable: the state test saves the table with the patch
  // the timing under the display: blocks as the wrapper opens them (song_pos), one of them 20 ms late
  for (int b = 0; b < 40; ++b) {
    if (b == 30) usleep(20000);
    E->song_pos(s, -1.0, 120.0, 0, 128);
    render(s, 128);
    usleep(1000);
  }
  std::string timing = get(s, "wave_info");
  CHECK(timing.find("late 1") != std::string::npos && timing.find("peak 0 %") == std::string::npos,
        "wave: timing after a late block: %s", timing.c_str());
  printf("     wave: timing after one late block: %s\n", timing.c_str());
  // the cost: one cycle, timed
  double t0 = now();
  for (int i = 0; i < 20; ++i) setf(s, "osc_p1", i & 1 ? 0.2 : 0.8), waveRun(s, 70);
  printf("ok   wave: every oscillator type drawn, the beam left to right, top and bottom of at most 3 columns a block, quiet at rest "
         "(20 cycles in %.0f ms incl. audio)\n", (now() - t0) * 1000);
}
}  // namespace

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: engine_test <stage dir> [--patches all|N] [--fx] [--quick]\n");
    return 2;
  }
  std::string stage = argv[1];
  int stride = 0;
  bool fx = false;
  for (int i = 2; i < argc; ++i) {
    if (!strcmp(argv[i], "--patches") && i + 1 < argc) stride = !strcmp(argv[++i], "all") ? 1 : atoi(argv[i]);
    if (!strcmp(argv[i], "--fx")) fx = true;
  }
  std::string data = stage + "/Synths/plugin/data";
  // the waveform's thread looks for changes every 2 ms here (the default 50 ms would make the test wait)
  mkdir((stage + "/SurgeXXL").c_str(), 0755);
  if (FILE *f = fopen((stage + "/SurgeXXL/display.conf").c_str(), "w")) fputs("sweep = 2\ninterval_ms = 2\n", f), fclose(f);
  E = mpc_engine();
  double t0 = now();
  void *s = E->create(data.c_str());
  CHECK(s, "create");
  if (!s) return 1;
  if (argc > 2 && !strcmp(argv[2], "--values")) {   // every continuous control's value text at 0, 1/4 .. 1 (text sizes)
    for (int t = 0; t < 12; ++t) {
      seti(s, "osc_type", t);
      render(s, 256);
      for (const KeyDef &k : kKeys) {
        if (k.bind != B_CONT && !(k.bind == B_ENGINE && k.hi > k.lo && strncmp(k.key, "w", 1))) continue;
        if (t > 0 && strncmp(k.key, "osc_p", 5)) continue;   // the rest don't change with the osc type
        for (int v = 0; v <= 4; ++v) {
          setf(s, k.key, k.lo + (k.hi - k.lo) * v / 4.0);
          render(s, 128);
          printf("%s\t%s\n", k.key, get(s, (std::string(k.key) + "_display").c_str()).c_str());
        }
      }
    }
    return 0;
  }
  if (argc > 2 && !strcmp(argv[2], "--crash")) {   // the crash log's own test: run_tests.sh reads the log after
    render(s, 128);
    set(s, "test_crash", "1");
    return 3;
  }
  printf("ok   created in %.0f ms: %s patches, %s wavetables, user folder %s\n", (now() - t0) * 1000,
         get(s, "test_num_patches").c_str(), get(s, "test_num_wt").c_str(), get(s, "test_user_dir").c_str());
  testLibrary(s);
  render(s, 4410);
  std::string init = get(s, "state");
  testParams(s);
  testRoundTrips(s);
  testDefaults(s);
  testLoadWhileHostReads(s, stride > 1 ? stride * 7 : 97);
  if (stride > 0) testPatches(s, stride);
  if (fx) testFx(s);
  // the loads above leave a patch loaded that depends on their stride (its routings, its sound): the tests after them
  // start from the new instance's sound (Init)
  set(s, "state", init.c_str());
  render(s, 4410);
  testWavetables(s, stage);
  testWave(s);
  testPop(s);
  testSave(s);
  testMod(s);
  testPick(s);
  testModList(s);
  testPopover(s);
  testState(s, data.c_str());
  testAudioIn(s);
  E->destroy(s);
  printf(fails ? "FAILED: %d\n" : "PASSED\n", fails);
  return fails ? 1 : 0;
}
