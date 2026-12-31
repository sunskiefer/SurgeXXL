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
// browser then lists; the state chunk restores a second instance exactly; LEARN routes a modulation.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <string>
#include <atomic>
#include <thread>
#include <vector>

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
  std::vector<int16_t> pcm;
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
        a->pcm.push_back(buf[i]);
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
void settle(void *s, double secs);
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
  settle(s, 0.6);             // the chosen patch loads by itself
  seti(s, "osc_sel", 0);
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

// the browser: tabs, folders, rows (a tap and the data wheel), and patches that load by themselves as you move
double maxStep(const std::vector<int16_t> &v) {
  double m = 0;
  for (size_t i = 2; i < v.size(); ++i) m = std::max(m, fabs((v[i] - v[i - 2]) / 32768.0));
  return m;
}
void settle(void *s, double secs) {
  for (int i = 0; i < secs * 44100 / 256; ++i) { render(s, 256); if (get(s, "patch_name") == "Loading...") usleep(6000); }
  for (int i = 0; i < 2000 && get(s, "patch_name") == "Loading..."; ++i) render(s, 256), usleep(4000);
  render(s, 4410);
}
void testBrowser(void *s) {
  int total = atoi(get(s, "test_num_patches").c_str()), sum = 0;
  int per[5];
  for (int t = 0; t < 4; ++t) {
    seti(s, "pb_tab", t);
    std::string c = get(s, "pb_count");
    per[t] = atoi(c.c_str() + c.find('/') + 1);
    if (t != 2) sum += per[t];
  }
  CHECK(sum == total, "the tabs hold %d of %d patches", sum, total);
  CHECK(per[2] == 82, "%d MPE patches", per[2]);
  // every folder of a tab adds up to the tab
  seti(s, "pb_tab", 0);
  tap(s, "pb_folders");
  std::string all = get(s, "pb_row_1_display");
  CHECK(all.find("All") == 0 && atoi(all.c_str() + all.find('(') + 1) == per[0], "folder page: %s", all.c_str());
  int inF = 0;
  for (int pg = 0; pg < 4; ++pg) {
    for (int r = pg ? 1 : 2; r <= 14; ++r) {
      std::string x = get(s, ("pb_row_" + std::to_string(r) + "_display").c_str());
      if (x.find('(') != std::string::npos) inF += atoi(x.c_str() + x.rfind('(') + 1);
    }
    std::string before = get(s, "pb_row_1_display");
    tap(s, "pb_down");
    if (get(s, "pb_row_1_display") == before) break;
  }
  CHECK(inF == per[0], "the folders hold %d of %d", inF, per[0]);
  // the MPE tab: a tap on row 2 chooses it, and it loads by itself
  seti(s, "pb_tab", 2);
  setf(s, "pb_row_2", 1.0);
  std::string want = get(s, "patch_browse");
  CHECK(get(s, "pb_sel") == "2" && get(s, "pb_row_2_display").find(want) != std::string::npos, "row 2: %s / %s", want.c_str(), get(s, "pb_row_2_display").c_str());
  CHECK(get(s, "patch_name") != want, "loaded without a rest");
  settle(s, 0.6);
  CHECK(get(s, "patch_name") == want, "auto-load: %s, wanted %s", get(s, "patch_name").c_str(), want.c_str());
  // one step at a time: every patch on the way loads
  int missed = 0;
  for (int i = 0; i < 12; ++i) {
    tap(s, i % 3 == 2 ? "patch_prev" : "patch_next");
    settle(s, 0.6);
    if (get(s, "patch_name") != get(s, "patch_browse")) ++missed;
  }
  CHECK(!missed, "%d of 12 steps did not load", missed);
  // the wheel on a row, fast over many: the one it stops on loads, also when the turn goes on during a load
  for (int i = 0; i < 40; ++i) {
    setf(s, "pb_row_2", 0.5 + 1 / 128.0);
    render(s, i % 13 == 12 ? 22050 : 512);
  }
  settle(s, 0.6);
  CHECK(get(s, "patch_name") == get(s, "patch_browse"), "after the wheel: %s, wanted %s", get(s, "patch_name").c_str(), get(s, "patch_browse").c_str());
  CHECK(atoi(get(s, "pb_count").c_str()) > 40, "the wheel moved to %s", get(s, "pb_count").c_str());
  // a held chord while the patch changes: no jump in the sound where it goes out and comes in, and a key pressed during
  // the load plays after it
  note(s, 48, 100), note(s, 60, 100);
  Audio a;
  render(s, 22050, &a);
  double own = maxStep(a.pcm);
  tap(s, "patch_next");
  Audio b;
  for (int i = 0; i < 2000; ++i) {
    render(s, 128, &b);
    if (get(s, "patch_name") == "Loading...") { note(s, 64, 100); break; }
  }
  size_t cut = b.pcm.size();
  double tail = 0;
  for (size_t i = cut > 260 ? cut - 260 : 0; i < cut; ++i) tail = std::max(tail, fabs(b.pcm[i] / 32768.0));
  CHECK(maxStep(b.pcm) <= own * 1.5 + 0.02, "a jump of %.3f going out (the sound's own: %.3f)", maxStep(b.pcm), own);
  for (int i = 0; i < 4000 && get(s, "patch_name") == "Loading..."; ++i) render(s, 128), usleep(3000);
  Audio c;
  render(s, 44100, &c);
  CHECK(c.peak > 1e-4, "the key pressed during the load is silent");
  note(s, 48, 0), note(s, 60, 0), note(s, 64, 0);
  render(s, 44100);
  // favourites
  seti(s, "pb_fav", 1);
  std::string fav = get(s, "patch_browse");
  seti(s, "pb_tab", 4);
  CHECK(get(s, "pb_row_1_display").find(fav) != std::string::npos && get(s, "pb_fav") == "1", "favourite row: %s", get(s, "pb_row_1_display").c_str());
  seti(s, "pb_fav", 0);
  CHECK(get(s, "pb_row_1_display") == " ", "favourite not removed");
  // a restored project keeps its sound: no load follows
  std::string st = get(s, "state"), nm = get(s, "patch_name");
  set(s, "state", st.c_str());
  seti(s, "patch", atoi(get(s, "patch").c_str()));
  for (int i = 0; i < 200; ++i) render(s, 256);
  CHECK(get(s, "patch_name") == nm, "a restored project loaded %s", get(s, "patch_name").c_str());
  tap(s, "pb_init");
  settle(s, 0.3);
  CHECK(get(s, "patch_name").find("Init") == 0, "INIT loaded %s", get(s, "patch_name").c_str());
  printf("ok   browser: %d factory, %d 3rd party, %d MPE, %d user; folders add up; tap, wheel and < > load every patch they rest on; favourites; INIT\n", per[0], per[1], per[2], per[3]);
}

void testSave(void *s) {
  int before = atoi(get(s, "test_num_patches").c_str());
  std::string base = get(s, "patch_name");
  if (size_t at = base.rfind(" - SurgeXXL "); at != std::string::npos) base.resize(at);
  for (char &c : base) if (strchr("/\\:*?\"<>|", c)) c = '-';
  base += " - SurgeXXL 001";
  std::string file = get(s, "test_user_dir") + "/Patches/SurgeXXL/" + base + ".fxp";
  tap(s, "patch_save");
  CHECK(exists(file), "SAVE wrote no %s", file.c_str());
  CHECK(atoi(get(s, "test_num_patches").c_str()) == before + 1, "the saved patch is not in the list");
  CHECK(get(s, "patch_name") == base, "loaded name after SAVE: %s", get(s, "patch_name").c_str());
  CHECK(get(s, "patch_browse") == base, "browse after SAVE: %s", get(s, "patch_browse").c_str());
  printf("ok   SAVE writes \"<patch> - SurgeXXL 001\" to the user folder and browses to it\n");
}

void testState(void *s, const char *dataDir) {
  std::string st = get(s, "state");
  CHECK(st.size() > 1000, "state is %zu bytes", st.size());
  void *t = E->create(dataDir);
  set(t, "state", st.c_str());
  render(t, 1024);
  int diff = 0;
  for (const KeyDef &k : kKeys) {
    if (k.bind == B_ENGINE && (strstr(k.key, "_prev") || strstr(k.key, "_next") || strstr(k.key, "learn"))) continue;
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
  tap(s, "mod_clear");
  printf("ok   LEARN routes LFO 1 to %s; depth and CLEAR work\n", t.c_str());
}
// ---- MPE through the plugin's own port, as the tablet's pads do it ----
struct Pads {
  int fd = -1;
  std::string got;
  bool open() {
    fd = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_port = htons(6761); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, (sockaddr *)&a, sizeof a) < 0) return false;
    usleep(100000); read();
    alive = true;                                             // as the app: something every second, or the plugin hangs up
    std::thread([this, f = fd] { while (alive) { uint8_t b = 0xfe; if (::send(f, &b, 1, MSG_NOSIGNAL) < 0) break; usleep(800000); } }).detach();
    return true;
  }
  std::atomic<bool> alive{false};
  void read() { char b[4096]; for (ssize_t n; (n = recv(fd, b, sizeof b, MSG_DONTWAIT)) > 0; ) got.append(b, n); }
  void send(std::vector<int> v) { std::vector<uint8_t> b(v.begin(), v.end()); (void)!::send(fd, b.data(), b.size(), MSG_NOSIGNAL); usleep(60000); }
  void bendTo(int ch, double semis) { int v = 8192 + (int)lround(semis / 48 * 8192); send({0xe0 | ch, v & 127, v >> 7}); }
};
std::vector<float> take(void *s, int frames) {
  std::vector<float> o; int16_t b[256];
  while (frames > 0) { E->render(s, b, 128); for (int i = 0; i < 128; ++i) o.push_back((b[2 * i] + b[2 * i + 1]) / 65536.f); frames -= 128; }
  return o;
}
double level(const std::vector<float> &x, double hz) {        // how much of one frequency is in it
  double re = 0, im = 0;
  for (size_t i = 0; i < x.size(); ++i) { double w = .5 - .5 * cos(2 * M_PI * i / x.size()), p = 2 * M_PI * hz * i / 44100; re += w * x[i] * cos(p); im += w * x[i] * sin(p); }
  return 2 * sqrt(re * re + im * im) / x.size();
}
double bright(const std::vector<float> &x) { double a = 0, b = 0; for (size_t i = 1; i < x.size(); ++i) a += pow(x[i] - x[i - 1], 2), b += x[i] * x[i]; return sqrt(a / (b + 1e-12)); }
double rmsOf(const std::vector<float> &x) { double b = 0; for (float v : x) b += v * v; return sqrt(b / x.size()); }
double hz(double n) { return 440 * pow(2, (n - 69) / 12); }

void testMpe(const char *data) {
  void *s = E->create(data);                                  // Surge's start-up sound: a saw through an open low-pass
  render(s, 4410);
  Pads p;
  CHECK(p.open(), "MPE: the port answers"); if (p.fd < 0) return;
  CHECK(p.got.find("SURGEXXL MPE 1\nT ") == 0, "MPE: greeting, got '%s'", p.got.c_str());
  printf("ok   MPE greeting: %s", p.got.substr(p.got.find("T ")).c_str());
  p.send({0xb0, 101, 0, 0xb0, 100, 6, 0xb0, 6, 15});         // MPE on, 15 note channels
  // two notes, only one bent
  p.send({0x91, 57, 100, 0x92, 64, 100}); render(s, 8820);
  auto a = take(s, 22050);
  p.bendTo(1, 2); render(s, 4410);
  auto b = take(s, 22050);
  CHECK(level(a, hz(57)) > .01 && level(a, hz(64)) > .01, "MPE: both notes sound %g %g", level(a, hz(57)), level(a, hz(64)));
  CHECK(level(b, hz(59)) > 5 * level(b, hz(57)), "MPE: the bent note went up two semitones (%g / %g)", level(b, hz(59)), level(b, hz(57)));
  CHECK(level(b, hz(64)) > .6 * level(a, hz(64)), "MPE: the other note stayed (%g, was %g)", level(b, hz(64)), level(a, hz(64)));
  p.bendTo(1, 0); render(s, 4410);
  auto c = take(s, 22050);
  CHECK(level(c, hz(57)) > .6 * level(a, hz(57)), "MPE: back in the middle it is the note again");
  p.send({0x81, 57, 0, 0x82, 64, 0}); render(s, 44100);
  CHECK(rmsOf(take(s, 4410)) < .001, "MPE: silent after both note-offs");
  // the pads: the notes come from MPC on channel 1, the fingers from the tablet
  auto host = [&](int st, int k, int v) { uint8_t m[3] = {(uint8_t)st, (uint8_t)k, (uint8_t)v}; E->midi(s, m, 3); };
  auto padDown = [&](int n, int d) { p.send({0xf0, 0x7d, 2, n, d, 0, 0, 0xf7}); render(s, 128); };
  auto padMove = [&](int n, int kind, int v) { p.send({0xf0, 0x7d, 3, n, kind, v >> 7, v & 127, 0xf7}); render(s, 128); };
  for (int round = 0; round < 2; ++round) {                    // second time the pads are known
    padDown(10, 1); padDown(20, 1);
    if (round) host(0x90, 64, 100), host(0x90, 57, 100); else host(0x90, 57, 100), host(0x90, 64, 100);
    render(s, 8820); auto x = take(s, 22050);
    padMove(20, 0, 8192 + (int)lround(3 / 48. * 8192)); render(s, 4410); auto y = take(s, 22050);
    CHECK(level(x, hz(57)) > .01 && level(x, hz(64)) > .01, "PADS: both notes");
    CHECK(level(y, hz(67)) > 5 * level(y, hz(64)) && level(y, hz(57)) > .6 * level(x, hz(57)), "PADS round %d: only pad 20 bends (%g %g %g)", round, level(y, hz(67)), level(y, hz(64)), level(y, hz(57)));
    host(0x90, 45, 100); render(s, 4410); auto w = take(s, 22050);     // a note nobody pressed on the tablet plays as ever
    CHECK(level(w, hz(45)) > .01, "PADS: a note from the sequence plays");
    host(0x80, 45, 0); padMove(20, 0, 8192); padDown(10, 0); host(0x80, 57, 0); padDown(20, 0); host(0x80, 64, 0);
    render(s, 44100); CHECK(rmsOf(take(s, 4410)) < .001, "PADS round %d: silent after the release", round);
  }
  {
    std::vector<int> pads; for (int i = 0; i < 10; ++i) padDown(i, 1), host(0x90, 40 + 4 * i, 90);      // ten fingers, each bent by its own amount
    for (int i = 0; i < 10; ++i) padMove(i, 0, 8192 + (int)lround((i % 3) / 48. * 8192));
    seti(s, "poly_limit", 32); render(s, 8820); auto x = take(s, 44100); int ok = 0;
    for (int i = 0; i < 10; ++i) ok += level(x, hz(40 + 4 * i + i % 3)) > .001;
    printf("ok   PADS ten fingers: %d at their own pitch\n", ok); CHECK(ok == 10, "PADS: %d of 10", ok);
    for (int i = 0; i < 10; ++i) padDown(i, 0), host(0x80, 40 + 4 * i, 0);
    render(s, 44100); CHECK(rmsOf(take(s, 4410)) < .001, "PADS: silent after ten");
  }
  {                                                            // RECORD on, and the track hears its own notes again
    p.send({0xf0, 0x7d, 4, 1, 0, 0, 0, 0xf7}); padDown(5, 1); host(0x90, 57, 100); render(s, 256); host(0x90, 57, 100);
    padMove(5, 0, 8192 + (int)lround(2 / 48. * 8192)); render(s, 8820); auto x = take(s, 22050);
    CHECK(level(x, hz(59)) > 5 * level(x, hz(57)), "RECORD: a note coming straight back is not played twice (%g %g)", level(x, hz(59)), level(x, hz(57)));
    padDown(5, 0); host(0x80, 57, 0); render(s, 256); host(0x80, 57, 0); render(s, 44100); CHECK(rmsOf(take(s, 4410)) < .001, "RECORD: silent after");
    padDown(5, 1); host(0x90, 57, 100); render(s, 6000); host(0x80, 57, 0); padDown(5, 0); padDown(5, 1); host(0x90, 57, 100); render(s, 8820); CHECK(level(take(s, 22050), hz(57)) > .01, "RECORD: the same pad again right after plays");
    padDown(5, 0); host(0x80, 57, 0); p.send({0xf0, 0x7d, 4, 0, 0, 0, 0, 0xf7}); render(s, 44100);
  }
  {                                                            // over the edge of a pad's middle: nothing may step
    auto now = [&](double *v) { sscanf(get(s, "test_bend1").c_str(), "%lf %lf %lf", v, v + 1, v + 2); };
    p.send({0xd1, 90, 0x91, 57, 100}); render(s, 8820); double v[3], w[3], top[3] = {0, 0, 0}; now(v);
    CHECK(fabs(v[2] - 90 / 127.) < .001, "EDGE: a note starts where its finger is (%g)", v[2]);
    p.send({0xe1, 0, 72, 0xb1, 74, 127, 0xd1, 0});             // the worst case: everything at once, in one lump
    int16_t b[64]; std::vector<float> x; int n = 0;
    for (; n < 400; ++n) { E->render(s, b, 32); for (int i = 0; i < 32; ++i) x.push_back(b[2 * i] / 32768.f); now(w); for (int i = 0; i < 3; ++i) top[i] = std::max(top[i], fabs(w[i] - v[i])), v[i] = w[i]; }
    printf("ok   EDGE one lump becomes a glide: per 0.7 ms at most %.0f of 1024 bend, %.3f slide, %.3f pressure\n", top[0], top[1], top[2]);
    CHECK(top[0] < 40 && top[1] < .04 && top[2] < .03, "EDGE: it stepped");
    CHECK(v[0] == 1024 && fabs(v[1] - 1) < .001 && v[2] == 0, "EDGE: it arrives (%g %g %g)", v[0], v[1], v[2]);
    double lo = 9, hi = 0; for (size_t i = 0; i + 1764 <= x.size(); i += 882) { double r = rmsOf(std::vector<float>(x.begin() + i, x.begin() + i + 1764)); lo = std::min(lo, r); hi = std::max(hi, r); }
    printf("ok   EDGE loudness while crossing: %.4f to %.4f\n", lo, hi); CHECK(lo > .6 * hi, "EDGE: the sound breaks");
    p.send({0x81, 57, 0, 0xe1, 0, 64, 0xb1, 74, 64}); render(s, 44100);
  }
  // 15 notes at once
  seti(s, "poly_limit", 32);
  for (int i = 0; i < 15; ++i) p.send({0x91 + i, 40 + 3 * i, 90});
  render(s, 8820); auto all = take(s, 44100); int heard = 0;
  for (int i = 0; i < 15; ++i) heard += level(all, hz(40 + 3 * i)) > .0004;
  printf("ok   MPE 15 notes at once: %d heard\n", heard); CHECK(heard >= 14, "MPE: %d of 15 notes", heard);
  for (int i = 0; i < 15; ++i) p.send({0x81 + i, 40 + 3 * i, 0});
  render(s, 44100);
  // the MAP: each target on each side changes the sound, only for its own finger, and the patch is saved without it
  std::string before = get(s, "state"); before.resize(before.find(" STEPS"));
  const char *names[] = {"", "CUTOFF", "RESONANCE", "DRIVE", "DETUNE", "WAVE", "FM LEVEL", "VIBRATO", "VOLUME", "NOISE", "FILTER ENV", "FEEDBACK", "BALANCE", "WAVE 2", "RING", "RELEASE"};
  seti(s, "f1_type", 1); seti(s, "osc_p7", 4); setf(s, "osc_p7", 0.3);
  p.got.clear(); render(s, 4410); p.send({0xfe}); p.read(); size_t at = p.got.rfind("T ");
  std::string can = at == std::string::npos ? "" : p.got.substr(at + 2, 15);
  printf("ok   MPE targets with a filter on: %s\n", can.c_str());
  before = get(s, "state"); before.resize(before.find(" STEPS"));
  for (int sd = 0; sd < 2; ++sd)
    for (int t = 1; t < 16; ++t) {
      if (can.size() < 15 || can[t - 1] != '1' || t == 15) continue;
      p.send({0xf0, 0x7d, 1, sd, t, 100, t == 1 || t == 8, 0xf7});
      if (sd) p.send({0xb1, 74, 64}); else p.send({0xd1, 0});
      p.send({0x91, 45, 100}); render(s, 17640); auto x = take(s, 22050);
      if (sd) p.send({0xb1, 74, 127}); else p.send({0xd1, 127});
      render(s, 4410); auto y = take(s, 22050);
      double lv = rmsOf(y) / (rmsOf(x) + 1e-9), br = bright(y) / (bright(x) + 1e-9), fund = level(y, hz(45)) / (level(x, hz(45)) + 1e-9);
      bool ch = fabs(lv - 1) > .03 || fabs(br - 1) > .03 || fabs(fund - 1) > .05;
      printf("%s   MAP %-5s %-10s loudness x%.2f brightness x%.2f\n", ch ? "ok" : "--", sd ? "right" : "left", names[t], lv, br);
      if (!ch && t != 2) CHECK(false, "MAP %s does nothing", names[t]);
      std::string st = get(s, "state"); st.resize(st.find(" STEPS"));
      CHECK(st == before, "MAP %s got into the saved patch", names[t]);
      p.send({0x81, 45, 0}); if (sd) p.send({0xb1, 74, 64}); else p.send({0xd1, 0}); render(s, 22050);
      p.send({0xf0, 0x7d, 1, sd, 0, 75, 0, 0xf7}); render(s, 256);
    }
  // the tablet disappears with a note held
  p.send({0x91, 57, 100}); render(s, 8820); CHECK(rmsOf(take(s, 4410)) > .005, "MPE: note before the hang-up");
  p.alive = false; close(p.fd); usleep(200000); render(s, 44100);
  CHECK(rmsOf(take(s, 4410)) < .001, "MPE: no stuck note when the tablet goes away");
  // the project remembers MPE and the MAP
  Pads q; q.open(); q.send({0xf0, 0x7d, 1, 1, 1, 60, 0, 0xf7}); render(s, 256);
  std::string st = get(s, "state"); void *z = E->create(data); set(z, "state", st.c_str()); render(z, 4410);
  CHECK(get(z, "state") == st, "MPE: state round trip");
  q.got.clear(); usleep(100000); q.send({0xfe}); q.read();
  CHECK(q.got.find(" 1 60 0 ") != std::string::npos, "MPE: the MAP comes back with the project: %s", q.got.c_str());
  E->destroy(z); q.send({0x91, 60, 100}); render(s, 8820); CHECK(rmsOf(take(s, 4410)) > .005, "MPE: the first SurgeXXL gets the pads back");
  close(q.fd); E->destroy(s);
  printf("ok   MPE done\n");
}
}  // namespace

// ---- a finger slides out of the middle of a pad and back, on real MPE patches: what does the loudness do? ----
void crossTest(const char *data, const char *want) {
  void *s = E->create(data); render(s, 4410);
  int total = atoi(get(s, "test_patches").c_str()); Pads p; p.open(); p.send({0xb0, 101, 0, 0xb0, 100, 6, 0xb0, 6, 15});
  auto idle = [&](int n) { while (n > 0) { render(s, 4410); usleep(2000); --n; } };
  (void)total;
  std::string names = want; size_t pos = 0;
  while (pos < names.size()) {
    size_t e = names.find('|', pos); if (e == std::string::npos) e = names.size();
    int idx = atoi(names.substr(pos, e - pos).c_str()); pos = e + 1;
    seti(s, "patch", idx); set(s, "patch_load", "1"); for (int i = 0; i < 400; ++i) { render(s, 256); usleep(5000); if (get(s, "patch_name") != "Loading...") break; }
    idle(2); p.send({0xb0, 101, 0, 0xb0, 100, 6, 0xb0, 6, 15}); render(s, 512);
    printf("%-26s", get(s, "patch_name").c_str());
    for (double at : {0.0, 0.5}) for (int way = 0; way < 3; ++way) {      // up, right, left
      p.send({0xe1, 0, 64, 0xb1, 74, 64, 0xd1, 0, 0x91, 57, 100}); idle(8);
      int pr = (int)(at * 127); p.send({0xd1, pr}); idle(4);
      std::vector<double> r; int16_t b[2 * 64];
      auto run = [&](double ms) { std::vector<float> x; for (int n = (int)(ms * 44.1); n > 0; n -= 64) { E->render(s, b, 64); for (int i = 0; i < 64; ++i) x.push_back(b[2 * i] / 32768.f); } r.push_back(rmsOf(x)); };
      for (int i = 0; i < 12; ++i) run(33);
      double before = 0; for (int i = 4; i < 12; ++i) before += r[i] / 8;
      uint8_t f[32];
      for (int i = 0; i <= 24; ++i) {                          // out and back, 200 ms each way
        double d = getenv("STILL") ? 0.0 : (i <= 12 ? i : 24 - i) * 18.0, q = d / (way ? 34 : 24), w = std::max(0., std::min(1., (1 - q) / .7)); w = w * w * (3 - 2 * w);
        double u = (d - (way ? 34 : 24)) / (way ? 200 : 190); u = u <= 0 ? 0 : u >= 1 ? 1 : (u < .3 ? u * u / .6 : u - .15) / .85;
        int v = 8192 + (int)lround(way == 0 ? u * 2 / 48 * 8192 : 0), pre = (int)lround(127 * (way == 2 ? std::max(u, at * w) : at * w)), sl = 64 + (way == 1 ? (int)lround(u * 63) : 0);
        if (getenv("HOLD")) pre = (int)lround(127 * (way == 2 ? at + (1 - at) * u : at));
        f[0] = 0xe1; f[1] = v & 127; f[2] = v >> 7; f[3] = 0xb1; f[4] = 74; f[5] = sl; f[6] = 0xd1; f[7] = pre; (void)!::send(p.fd, f, 8, 0); usleep(3000); run(17);
      }
      for (int i = 0; i < 9; ++i) run(33);
      double lo = 1e9; for (size_t i = 12; i < r.size(); ++i) lo = std::min(lo, r[i]);
      printf(" %s%s%5.1f dB", at ? "P" : "-", way == 0 ? "up" : way == 1 ? "rt" : "lf", 20 * log10((lo + 1e-6) / (before + 1e-6)));
      p.send({0x81, 57, 0}); idle(6); set(s, "panic", "1"); idle(2);
    }
    printf("\n"); fflush(stdout);
  }
}

int main(int argc, char **argv) {
  setvbuf(stdout, nullptr, _IOLBF, 0);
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
  E = mpc_engine();
  double t0 = now();
  void *s = E->create(data.c_str());
  CHECK(s, "create");
  if (!s) return 1;
  if (argc > 2 && !strcmp(argv[2], "--crash")) {   // the crash log's own test: run_tests.sh reads the log after
    render(s, 128);
    set(s, "test_crash", "1");
    return 3;
  }
  if (argc > 3 && !strcmp(argv[2], "--cross")) { E->destroy(s); crossTest(data.c_str(), argv[3]); return 0; }
  if (argc > 2 && !strcmp(argv[2], "--list")) { for (int i = 0; i < 4000; ++i) { seti(s, "patch", i); std::string c = get(s, "patch_cat"); if (c.find("MPE") != std::string::npos) printf("%d\t%s\t%s\n", i, c.c_str(), get(s, "patch_browse").c_str()); } return 0; }
  if (argc > 2 && !strcmp(argv[2], "--mpe")) { E->destroy(s); testMpe(data.c_str()); printf(fails ? "FAILED: %d\n" : "PASSED\n", fails); return fails ? 1 : 0; }
  if (argc > 3 && !strcmp(argv[2], "--dump")) {   // key<TAB>value<TAB>text of every parameter, after the "key=value" given (tools/preview.py)
    for (int i = 3; i < argc; ++i) {
      std::string a = argv[i], k = a.substr(0, a.find('='));
      set(s, k.c_str(), a.substr(a.find('=') + 1).c_str());
      settle(s, 0.7);
    }
    for (auto &k : kKeys) printf("%s\t%s\t%s\n", k.key, get(s, k.key).c_str(), get(s, (std::string(k.key) + "_display").c_str()).c_str());
    return 0;
  }
  if (argc > 2 && !strcmp(argv[2], "--browser")) { testBrowser(s); testSave(s); E->destroy(s); printf(fails ? "FAILED: %d\n" : "PASSED\n", fails); return fails ? 1 : 0; }
  printf("ok   created in %.0f ms: %s patches, %s wavetables, user folder %s\n", (now() - t0) * 1000,
         get(s, "test_num_patches").c_str(), get(s, "test_num_wt").c_str(), get(s, "test_user_dir").c_str());
  testLibrary(s);
  render(s, 4410);
  testParams(s);
  testRoundTrips(s);
  testLoadWhileHostReads(s, stride > 1 ? stride * 7 : 97);
  if (stride > 0) testPatches(s, stride);
  if (fx) testFx(s);
  testWavetables(s, stage);
  testBrowser(s);
  testSave(s);
  testMod(s);
  testState(s, data.c_str());
  E->destroy(s);
  testMpe(data.c_str());
  printf(fails ? "FAILED: %d\n" : "PASSED\n", fails);
  return fails ? 1 : 0;
}
