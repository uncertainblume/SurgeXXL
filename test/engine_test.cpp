// SPDX-License-Identifier: GPL-3.0-or-later
// SurgeXXL's offline engine test: the engine (src/engine.cpp, with Surge) driven through the mpc-vst-plugins engine
// interface, as the wrapper drives it. Built for x86 (ASan/UBSan) and for the Force (run under qemu-arm), by
// test/run_tests.sh. Exit status 1 on any failure.
//
//   engine_test <stage dir> [--patches all|N] [--fx] [--only name,name...]
// <stage dir> holds Synths/<plugin>/data (tools/stage_data.sh), like a Force's card; the user folder is made beside
// it (<stage>/SurgeXXL), so the test starts from an empty one.
//
// Checks: every parameter answers (value and value text); continuous and option round trips; every patch (or every
// Nth) loads and plays notes with finite, bounded output (and how many patches had a removed FX turned off); every FX
// type plays; wavetables (factory picture numbers, a user wavetable added and rescanned); SAVE writes a patch the
// browser then lists; the state chunk restores a second instance exactly; LEARN routes a modulation. Since 0.4.0 also:
// projects of 0.3.6 (test/fixtures), the MPC's MPE settings, the OPTIONS page, Surge's FX and LFO presets, scripted
// wavetables, Hold Notes On Load, MPE Patches Only. Run it from the project's folder.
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

int gPart = 0, gParts = 1;        // --part K/N: of the two long walks over the library (patches, pads) only every Nth patch

void testPatches(void *s, int stride) {
  int total = atoi(get(s, "test_num_patches").c_str());
  int loaded = 0, silent = 0, removed = 0, hung = 0;
  double worst = 0;
  std::string worstName;
  std::vector<std::string> silentNames;
  for (int i = gPart * stride; i < total; i += stride * gParts) {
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
  CHECK(np == 3563, "%d patches listed, expected 3563", np);
  CHECK(nw == 931, "%d wavetables listed, expected 931 (13 of them scripts)", nw);
  int third = 0, factory = 0;
  for (int i = 0; i < np; ++i) {
    seti(s, "patch", i);
    std::string c = get(s, "patch_cat");
    if (!c.compare(0, 9, "3RD PARTY")) ++third;
    else if (!c.compare(0, 7, "FACTORY")) ++factory;
  }
  CHECK(third > 0 && factory > 0, "patch categories: %d factory, %d third party", factory, third);
  {   // folder by folder: each comes once, and CAT goes from one to the next
    std::string seen = ";", was;
    int folders = 0, stops = 0;
    for (int i = 0; i < np; ++i) {
      seti(s, "patch", i);
      std::string c = get(s, "patch_cat");
      if (c == was) continue;
      CHECK(seen.find(";" + c + ";") == std::string::npos, "the folder %s comes twice", c.c_str());
      seen += c + ";", was = c, ++folders;
    }
    seti(s, "patch", 0);
    for (was = ""; get(s, "patch_cat") != was && stops < 1000; ++stops) was = get(s, "patch_cat"), tap(s, "cat_next");
    CHECK(stops == folders && folders > 100, "CAT stops at %d of %d folders", stops, folders);
    tap(s, "cat_prev");
    std::string last = get(s, "patch_cat");
    tap(s, "patch_prev");
    CHECK(last != was && get(s, "patch_cat") != last, "CAT back goes to a folder's first patch: %s", last.c_str());
  }
  seti(s, "patch", 0);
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

// MPE (the switch on the PATCH page). The pitch of a sine patch is counted from its zero crossings, and every check is
// a ratio to the unbent note. A note is held on channel 2; `extra` are messages sent after the note-on.
struct Msg { uint8_t b[3]; };
Msg bend(int ch, int v14) { return {{(uint8_t)(0xe0 | ch), (uint8_t)(v14 & 0x7f), (uint8_t)(v14 >> 7 & 0x7f)}}; }
Msg pressure(int ch, int v) { return {{(uint8_t)(0xd0 | ch), (uint8_t)v, 0}}; }
Msg polyAt(int ch, int key, int v) { return {{(uint8_t)(0xa0 | ch), (uint8_t)key, (uint8_t)v}}; }
Msg cc(int ch, int n, int v) { return {{(uint8_t)(0xb0 | ch), (uint8_t)n, (uint8_t)v}}; }
double mpePitch(void *s, std::vector<Msg> extra, std::vector<Msg> reset) {
  uint8_t on[3] = {0x91, 69, 100}, off[3] = {0x81, 69, 64};
  E->midi(s, on, 3);
  for (auto &m : extra) E->midi(s, m.b, (m.b[0] & 0xf0) == 0xd0 ? 2 : 3);
  render(s, 8820);                                                    // the attack, and Surge's smoothing
  int16_t buf[256];
  long crossings = 0, frames = 0;
  int16_t last = 0;
  while (frames < 44100) {
    E->render(s, buf, 128);
    for (int i = 0; i < 128; ++i) {
      if (last <= 0 && buf[2 * i] > 0) ++crossings;
      last = buf[2 * i];
    }
    frames += 128;
  }
  E->midi(s, off, 3);
  for (auto &m : reset) E->midi(s, m.b, (m.b[0] & 0xf0) == 0xd0 ? 2 : 3);
  render(s, 22050);
  return crossings * 44100.0 / frames;
}
double semis(double f, double ref) { return 12.0 * log2(f / ref); }
// route a source to the oscillator's pitch (LEARN), so a per-note source is heard as a pitch change
void routeToPitch(void *s, int src) {
  seti(s, "mod_slot", 64);
  seti(s, "mod_src", src);
  tap(s, "mod_learn");
  setf(s, "osc_pitch", atof(get(s, "osc_pitch").c_str()));
  setf(s, "mod_depth", 0.5);
  render(s, 512);
}
void testMpe(void *s) {
  tap(s, "panic");
  {   // a known sound whatever the tests before left: Surge's Init Sine template
    int n = atoi(get(s, "test_num_patches").c_str()), at = -1;
    for (int i = 0; i < n && at < 0; ++i) {
      seti(s, "patch", i);
      if (get(s, "patch_browse") == "Init Sine") at = i;
    }
    CHECK(at >= 0, "Init Sine is in the library");
    tap(s, "patch_load");
    CHECK(waitLoaded(s), "Init Sine loads");
  }
  seti(s, "scene", 0);
  seti(s, "osc_sel", 0);
  seti(s, "mpe", 0);
  seti(s, "scene_mode", 0);
  seti(s, "osc_type", 1);                     // Sine
  for (const char *k : {"mix_o2", "mix_o3", "mix_noise", "mix_r12", "mix_r23"}) setf(s, k, 0.0);
  seti(s, "bend_up", 2);
  seti(s, "bend_dn", 2);
  seti(s, "fx_bypass", 3);                    // All Off
  render(s, 4410);
  CHECK(get(s, "mpe") == "0", "MPE is off by default: %s", get(s, "mpe").c_str());
  const int C = 8192;
  double flat = mpePitch(s, {}, {});
  CHECK(flat > 50 && flat < 2000, "the test note is %.1f Hz", flat);
  // MPE off: a bend is the scene's range (2 semitones), and a bend on any channel is global
  double d = semis(mpePitch(s, {bend(1, 16383)}, {bend(1, C)}), flat);
  CHECK(fabs(d - 2.0) < 0.15, "MPE off, full bend: %.2f semitones (want 2)", d);
  double offOther = semis(mpePitch(s, {bend(2, 16383)}, {bend(2, C)}), flat);
  CHECK(fabs(offOther - 2.0) < 0.15, "MPE off, a bend on another channel: %.2f semitones (want 2: it is global)", offOther);
  // MPE on
  seti(s, "mpe", 1);
  seti(s, "mpe_bend", 48);
  render(s, 1024);
  CHECK(get(s, "mpe") == "1" && get(s, "mpe_bend") == "48", "MPE on, range 48: %s %s", get(s, "mpe").c_str(),
        get(s, "mpe_bend").c_str());
  double b48 = semis(mpePitch(s, {bend(1, C + 2048)}, {bend(1, C)}), flat);    // a quarter of full bend
  CHECK(fabs(b48 - 12.0) < 0.15, "MPE on, quarter bend at range 48: %.2f semitones (want 12)", b48);
  double dn48 = semis(mpePitch(s, {bend(1, C - 2048)}, {bend(1, C)}), flat);
  CHECK(fabs(dn48 + 12.0) < 0.15, "MPE on, quarter bend down at range 48: %.2f semitones (want -12)", dn48);
  seti(s, "mpe_bend", 24);
  render(s, 1024);
  double b24 = semis(mpePitch(s, {bend(1, C + 2048)}, {bend(1, C)}), flat);
  CHECK(fabs(b24 - 6.0) < 0.15, "MPE on, quarter bend at range 24: %.2f semitones (want 6)", b24);
  double other = semis(mpePitch(s, {bend(2, 16383)}, {bend(2, C)}), flat);
  CHECK(fabs(other) < 0.1, "MPE on, a bend on channel 3 moved the note on channel 2 by %.2f semitones", other);
  // the global channel (1) bends every note, by the scene's range
  double glob = semis(mpePitch(s, {bend(0, 16383)}, {bend(0, C)}), flat);
  CHECK(fabs(glob - 2.0) < 0.15, "MPE on, a bend on the global channel: %.2f semitones (want 2)", glob);
  // per-note pressure: channel pressure on the note's own channel reaches that voice, on another channel does not
  routeToPitch(s, 3);                         // Channel Aftertouch
  double pOwn = semis(mpePitch(s, {pressure(1, 127)}, {pressure(1, 0)}), flat);
  double pOther = semis(mpePitch(s, {pressure(2, 127)}, {pressure(2, 0)}), flat);
  CHECK(pOwn > 0.5, "MPE on, pressure on the note's channel: %.2f semitones (want a rise)", pOwn);
  CHECK(fabs(pOther) < 0.1, "MPE on, pressure on another channel moved the note by %.2f semitones", pOther);
  // a pad (channel 1, no pressure of its own) plays with its velocity for pressure, and channel 1's pressure counts for every
  // note: it must not stay on for what a controller plays after the pad, or goes on playing when the pad is let go
  auto pad = [&](int vel) { uint8_t m[3] = {(uint8_t)(vel ? 0x90 : 0x80), 48, (uint8_t)(vel ? vel : 64)}; E->midi(s, m, 3); };
  auto unpressed = [&] { uint8_t m[2] = {0xd1, 0}; E->midi(s, m, 2); };      // the controller's own pressure, before its note
  pad(127), render(s, 4410), pad(0), render(s, 22050), unpressed();
  double afterPad = semis(mpePitch(s, {}, {pressure(1, 0)}), flat);
  CHECK(fabs(afterPad) < 0.1, "a pad's velocity stays on as pressure: a controller's note after it is %.2f semitones off", afterPad);
  pad(127), render(s, 4410);
  double padOff = semis(mpePitch(s, {{{0x80, 48, 64}}}, {pressure(1, 0)}), flat);
  CHECK(fabs(padOff) < 0.1, "a controller's note that outlasts a pad is %.2f semitones off", padOff);
  for (const char *how : {"panic", "mpe"}) {
    pad(127), render(s, 4410);
    if (!strcmp(how, "panic")) tap(s, how);
    else seti(s, "mpe", 0), render(s, 128), seti(s, "mpe", 1);
    render(s, 22050), unpressed();
    double left = semis(mpePitch(s, {}, {pressure(1, 0)}), flat);
    CHECK(fabs(left) < 0.1, "after a pad and %s, a controller's note is %.2f semitones off", how, left);
  }
  tap(s, "mod_clear");
  // polyphonic aftertouch (key pressure), for controllers that send it
  routeToPitch(s, 2);                         // Polyphonic Aftertouch
  double paOwn = semis(mpePitch(s, {polyAt(1, 69, 127)}, {polyAt(1, 69, 0)}), flat);
  double paOther = semis(mpePitch(s, {polyAt(1, 60, 127)}, {polyAt(1, 60, 0)}), flat);
  CHECK(paOwn > 0.5, "poly aftertouch on the held key: %.2f semitones (want a rise)", paOwn);
  CHECK(fabs(paOther) < 0.1, "poly aftertouch on another key moved the note by %.2f semitones", paOther);
  tap(s, "mod_clear");
  // per-note timbre (slide): CC 74 on the note's own channel
  routeToPitch(s, 28);                        // Timbre
  double tLow = semis(mpePitch(s, {cc(1, 74, 0)}, {cc(1, 74, 64)}), flat);
  double tHigh = semis(mpePitch(s, {cc(1, 74, 127)}, {cc(1, 74, 64)}), flat);
  double tOther = semis(mpePitch(s, {cc(2, 74, 127)}, {cc(2, 74, 64)}), flat) -
                  semis(mpePitch(s, {cc(2, 74, 0)}, {cc(2, 74, 64)}), flat);
  CHECK(tHigh - tLow > 0.5, "MPE on, timbre (CC 74) on the note's channel: %.2f semitones between 0 and 127", tHigh - tLow);
  CHECK(fabs(tOther) < 0.1, "MPE on, timbre on another channel moved the note by %.2f semitones", tOther);
  tap(s, "mod_clear");
  // the status line names the channels the track delivered (no ALSA sequencer in the test: no port)
  std::string status = get(s, "mpe_status");
  CHECK(status.find("from the track: ch 1-2") != std::string::npos, "MPE status: %s", status.c_str());
  // a patch load keeps the setting
  seti(s, "patch", 0);
  tap(s, "patch_load");
  CHECK(waitLoaded(s), "patch load with MPE on");
  CHECK(get(s, "mpe") == "1" && get(s, "mpe_bend") == "24", "a patch load keeps MPE: %s %s", get(s, "mpe").c_str(),
        get(s, "mpe_bend").c_str());
  printf("ok   MPE: per-note bend %+.1f / %+.1f st (range 48, 24), other channel %+.2f, global channel %+.1f; pressure "
         "%+.1f (other channel %+.2f); poly aftertouch %+.1f (other key %+.2f); timbre %.1f (other channel %+.2f); "
         "off: bend %+.1f, global; kept across a patch load\n",
         b48, b24, other, glob, pOwn, pOther, paOwn, paOther, tHigh - tLow, tOther, d);
}

// MPC's PRESET menu: the "preset" parameter is the VST program (vst.json "programs"); the wrapper names entry n by
// get("preset:<n>") and selects it by set("preset", n).
void testPresets(void *s, const char *dataDir) {
  int n = 0, heads = 0;
  std::string first, firstHead;
  for (;; ++n) {
    char k[32];
    snprintf(k, sizeof k, "preset:%d", n);
    std::string name = get(s, k);
    if (name.empty()) break;
    if (name.compare(0, 3, "== ") == 0) { ++heads; if (firstHead.empty()) firstHead = name; }
    else if (n > 0 && first.empty()) first = name;
  }
  int want = (int)kKeys[P_PRESET].hi + 1;
  CHECK(n == want, "the PRESET menu has %d entries, the parameter's range says %d", n, want);
  CHECK(get(s, "preset:0") == "- Patch page -", "entry 0: %s", get(s, "preset:0").c_str());
  CHECK(get(s, "preset:1") == "== MPE: Basses ==", "entry 1 (the 0.3.1 list keeps its place): %s", get(s, "preset:1").c_str());
  CHECK(get(s, "preset:2") == "Bass Guitar", "entry 2: %s", get(s, "preset:2").c_str());
  CHECK(get(s, "preset:75") == "Ocarina", "entry 75 (the last of the 0.3.1 list): %s", get(s, "preset:75").c_str());
  CHECK(heads == 27 + 13, "%d headings (27 of 0.3.6; 11 Exquis, 1 Luna, 1 of new factory patches)", heads);
  CHECK(n - 1 - heads == 672 + 147, "%d patches (672 of 0.3.6; 135 Exquis, 10 Luna, 2 new in the factory folders)", n - 1 - heads);
  CHECK(get(s, "test_presets_missing").empty(), "entries without their file: %s", get(s, "test_presets_missing").c_str());
  CHECK(get(s, "test_mpe_unlisted").empty(), "MPE patches that are not in the menu: %s", get(s, "test_mpe_unlisted").c_str());
  seti(s, "preset", 1);                       // a heading: nothing happens
  render(s, 256);
  std::string before = get(s, "patch_name");
  CHECK(get(s, "preset") != "1", "a heading is not selectable: preset %s", get(s, "preset").c_str());
  seti(s, "preset", 2);                       // the first patch of the first folder
  CHECK(waitLoaded(s), "preset 2 loads");
  CHECK(get(s, "preset") == "2" && get(s, "patch_name") == first, "preset 2 loaded %s (want %s), preset reads %s",
        get(s, "patch_name").c_str(), first.c_str(), get(s, "preset").c_str());
  Audio a;
  note(s, 60, 100);
  render(s, 22050, &a);
  note(s, 60, 0);
  CHECK(a.peak > 1e-3 && a.finite, "the preset plays (peak %.4f)", a.peak);
  // the last entry, and the project state keeps the entry
  seti(s, "preset", n - 1);
  CHECK(waitLoaded(s), "the last preset loads");
  std::string last = get(s, "patch_name");
  void *t = E->create(dataDir);
  set(t, "state", get(s, "state").c_str());
  render(t, 1024);
  CHECK(get(t, "preset") == get(s, "preset") && get(t, "patch_name") == last, "state keeps the preset: %s %s",
        get(t, "preset").c_str(), get(t, "patch_name").c_str());
  E->destroy(t);
  // a patch loaded from the PATCH page that is not in the menu: entry 0
  CHECK(atoi(get(s, "test_lib:patches_3rdparty/Xenofish/Leads/Granular Saw.fxp").c_str()) >= 0, "a patch outside the menu");
  int np = atoi(get(s, "test_num_patches").c_str());
  for (int i = 0; i < np; ++i) {
    seti(s, "patch", i);
    if (get(s, "patch_browse") == "Granular Saw") break;
  }
  tap(s, "patch_load");
  CHECK(waitLoaded(s), "a PATCH page load");
  CHECK(get(s, "preset") == "0", "after a PATCH page load of another patch the preset is %s", get(s, "preset").c_str());
  printf("ok   PRESET menu: %d entries (%d folders, %d patches), first %s / %s, last %s; headings do nothing; kept in "
         "the state\n", n, heads, n - 1 - heads, firstHead.c_str(), first.c_str(), last.c_str());
}

// Auto Load: the browsed patch loads by itself once the choice has settled, and not before
void testAutoload(void *s) {
  seti(s, "autoload", 1);
  CHECK(get(s, "autoload") == "1", "Auto Load is on");
  std::string was = get(s, "patch_name");
  tap(s, "patch_next");
  std::string pick = get(s, "patch_browse");
  CHECK(pick != was, "next patch browsed: %s", pick.c_str());
  render(s, 4410);                            // 0.1 s: still settling
  CHECK(get(s, "patch_name") == was, "nothing loaded yet: %s", get(s, "patch_name").c_str());
  tap(s, "patch_next");                       // changes again: the wait starts over
  std::string pick2 = get(s, "patch_browse");
  render(s, 8820);                            // 0.2 s after the second step
  CHECK(get(s, "patch_name") == was, "still nothing loaded: %s", get(s, "patch_name").c_str());
  render(s, 8820);
  CHECK(waitLoaded(s), "the auto load finishes");
  CHECK(get(s, "patch_name") == pick2, "loaded %s after the choice settled (want %s)", get(s, "patch_name").c_str(),
        pick2.c_str());
  seti(s, "autoload", 0);
  tap(s, "patch_next");
  render(s, 44100);
  CHECK(get(s, "patch_name") == pick2, "Auto Load off: nothing loads by itself (%s)", get(s, "patch_name").c_str());
  seti(s, "autoload", 1);
  printf("ok   Auto Load: %s -> %s after the choice settled; nothing loaded early or with the switch off\n", was.c_str(),
         pick2.c_str());
}

// What the wrapper does on the audio thread, under the engine lock (measured here, relative to a 2.9 ms block)
void timeHousekeeping(void *s) {
  int nb = 0;
  double t0 = now();
  for (int rep = 0; rep < 20; ++rep)
    for (const KeyDef &k : kKeys)
      if (k.bind != B_ENGINE) { get(s, k.key); ++nb; }
  double all = (now() - t0) * 1000 / 20;                     // the sweep after a display_rev change: every value
  static const char *readouts[] = {"wt_name", "wt_folder", "mod_target", "mod_info", "patch_name", "patch_browse",
                                   "patch_cat", "mpe_status", "macro_1_name", "macro_2_name", "macro_3_name",
                                   "macro_4_name", "macro_5_name", "macro_6_name", "macro_7_name", "macro_8_name"};
  t0 = now();
  for (int rep = 0; rep < 200; ++rep)
    for (const char *k : readouts) get(s, k);
  double poll = (now() - t0) * 1000 / 200;                   // the 100 ms poll of the text readouts
  printf("     audio-thread work under the engine lock: the readout poll (every 100 ms) %.2f ms; the sweep of all %d "
         "values after a display change %.1f ms\n", poll, nb / 20, all);
}

// Every value of `s` against a second instance that restored `s`'s state (what a project reload gives): the count that differ
int stateDiff(void *s, void *t, bool quiet = false, bool skipMod = false) {
  int diff = 0;
  for (const KeyDef &k : kKeys) {
    // Surge numbers a patch's routings again when it loads: the selected routing's slot can point at another one
    if (skipMod && (!strcmp(k.key, "mod_src") || !strcmp(k.key, "mod_depth") || !strcmp(k.key, "mod_target") ||
                    !strcmp(k.key, "mod_info"))) continue;
    if (k.bind == B_ENGINE && (strstr(k.key, "_prev") || strstr(k.key, "_next") || strstr(k.key, "learn") ||
                               !strcmp(k.key, "mpe_status") ||            // the status is what this instance has heard
                               !strcmp(k.key, "fxpre_name") || !strcmp(k.key, "lfopre_name"))) continue;   // and which of
                                                                          // Surge's presets were stepped through here
    // a patch with no wavetable has no table position: the browse position is then whatever was left from before
    if (get(s, "wt_name").empty() && (!strcmp(k.key, "wt") || !strcmp(k.key, "wt_folder") || !strcmp(k.key, "wt_pic")))
      continue;
    std::string a = get(s, k.key), b = get(t, k.key);
    if (a != b && !(k.bind == B_CONT && fabs(atof(a.c_str()) - atof(b.c_str())) < 1e-4)) {
      ++diff;
      if (!quiet && diff < 10) printf("     state: %s %s != %s\n", k.key, a.c_str(), b.c_str());
    }
  }
  return diff;
}

// a library patch by its file ("patches_factory/Leads/X.fxp"), browsed to and loaded
bool loadFile(void *s, const char *rel) {
  int id = atoi(get(s, (std::string("test_lib:") + rel).c_str()).c_str());
  CHECK(id >= 0, "%s is in the library", rel);
  char st[512];
  snprintf(st, sizeof st, "SXXL1 0 0 0 0 0 17 @%s PRG 0 AL 0 MPE %s %s", rel, get(s, "mpe").c_str(), get(s, "mpe_bend").c_str());
  set(s, "state", st);                        // the plugin's own way to open a library patch by file; and then its LOAD
  render(s, 512);
  tap(s, "patch_load");
  return id >= 0 && waitLoaded(s);
}

// The state keeps what it can (a reference to a library patch's file; the last text while nothing changed): it must
// never be stale. Every edit below must show in a restored instance.
void testStateKept(void *s, const char *dataDir) {
  seti(s, "autoload", 0);
  CHECK(loadFile(s, "patches_3rdparty/LinnStrument MPE/Winds/Dark Crystal Flute.fxp"), "a library patch loads");
  std::string volume = get(s, "volume");
  setf(s, "volume", 0.61);                    // Surge keeps these across patch loads, so a reference must carry them
  seti(s, "fx_bypass", 2);
  tap(s, "patch_load");
  CHECK(waitLoaded(s), "and again, over other global settings");
  render(s, 22050);
  std::string st = get(s, "state");
  bool ref = st.find(" @patches_") != std::string::npos;
  CHECK(ref && st.size() < 400, "an unchanged library patch is saved as a reference: %zu bytes, %s", st.size(),
        st.substr(0, 90).c_str());
  void *t = E->create(dataDir);
  set(t, "state", st.c_str());
  render(t, 1024);
  CHECK(stateDiff(s, t) == 0, "a reference state restores the same sound");
  CHECK(get(s, "fx_bypass") == "2" && get(t, "fx_bypass") == "2",       // Surge keeps it across loads, a file cannot
        "FX bypass kept across the load and in the reference: live %s, restored %s", get(s, "fx_bypass").c_str(),
        get(t, "fx_bypass").c_str());
  CHECK(get(t, "state") == st, "and saves the same text");
  E->destroy(t);
  // each edit: the state must change, and a restored instance must have it
  struct Edit { const char *what; void (*fn)(void *); };
  static const Edit edits[] = {
      {"a parameter", [](void *s) { setf(s, "f1_cutoff", 0.123); }},
      {"an option", [](void *s) { seti(s, "ws_type", 3); }},
      {"a switch", [](void *s) { seti(s, "mute_o2", get(s, "mute_o2") == "1" ? 0 : 1); }},
      {"a step", [](void *s) { setf(s, "seq_3", 0.7); }},
      {"a macro", [](void *s) { setf(s, "macro_2", 0.66); }},
      {"the FX type", [](void *s) { seti(s, "fx_sel", 0); seti(s, "fx_type", 5); }},
      {"an FX parameter", [](void *s) { setf(s, "fx_p1", 0.31); }},
      {"the wavetable", [](void *s) {
         seti(s, "osc_sel", 0); seti(s, "osc_type", 2); render(s, 4410);      // a Wavetable oscillator loads its table
         seti(s, "wt", 20); render(s, 8820); }},
      {"a modulation", [](void *s) {
         seti(s, "mod_slot", 64); seti(s, "mod_src", 16); tap(s, "mod_learn"); setf(s, "f1_cutoff", 0.4);
         setf(s, "mod_depth", 0.35); }},
  };
  for (const Edit &e : edits) {
    std::string before = get(s, "state");
    e.fn(s);
    render(s, 4410);
    std::string after = get(s, "state");
    CHECK(after != before, "the state changed after %s", e.what);
    CHECK(after.find(" @patches_") == std::string::npos, "an edited patch (%s) is not a reference", e.what);
    void *t2 = E->create(dataDir);
    set(t2, "state", after.c_str());
    render(t2, 1024);
    int d = stateDiff(s, t2, false, !strcmp(e.what, "a modulation"));
    CHECK(d == 0, "after %s a restored instance differs in %d values", e.what, d);
    std::string again = get(s, "state");
    CHECK(again == after, "an unchanged edited patch saves the same text again");
    E->destroy(t2);
  }
  // back to a plain library patch, then a time for a repeat call (kept) against a first call (saveRaw)
  CHECK(loadFile(s, "patches_3rdparty/Exquis MPE/Keys/Glass Of Speech.fxp"), "a library patch loads again");
  render(s, 22050);
  setf(s, "f1_cutoff", 0.77);
  double t0 = now();
  std::string first = get(s, "state");
  double t1 = now();
  std::string second = get(s, "state");
  double t2 = now();
  CHECK(first == second, "the kept text is the same text");
  printf("     state: first call %.1f ms, the same state again %.2f ms\n", (t1 - t0) * 1000, (t2 - t1) * 1000);
  // random edits of any key, each followed by a restore into a second instance: a stale state would differ
  uint32_t rng = 12345;
  auto rnd = [&]() { rng = rng * 1664525u + 1013904223u; return (rng >> 8) & 0xffff; };
  void *t3 = E->create(dataDir);
  int bad = 0, ops = 0;
  for (int i = 0; i < 40 && bad == 0; ++i) {
    const KeyDef &k = kKeys[rnd() % P_COUNT];
    if (k.bind == B_ENGINE || !strcmp(k.key, "scene")) continue;      // the pages' own keys are covered above
    if (k.nvals) seti(s, k.key, (int)(rnd() % k.nvals));
    else if (k.bind == B_BOOL) seti(s, k.key, rnd() & 1);
    else if (k.bind == B_INTR) seti(s, k.key, (int)(k.lo + rnd() % (int)(k.hi - k.lo + 1)));
    else setf(s, k.key, (rnd() % 1000) / 1000.0);
    render(s, 2048);
    ++ops;
    set(t3, "state", get(s, "state").c_str());
    render(t3, 512);
    if (stateDiff(s, t3, true)) { bad = 1; stateDiff(s, t3); printf("     (after setting %s)\n", k.key); }
  }
  CHECK(!bad, "random edits: every state restored the live sound (%d edits)", ops);
  E->destroy(t3);
  set(s, "volume", volume.c_str());           // (kept across loads: not for the tests that follow)
  seti(s, "fx_bypass", 0);
  printf("ok   state kept: an unchanged library patch saves as a file reference, every kind of edit saves in full and "
         "restores exactly; %d random edits matched\n", ops);
}

// ---- since 0.4.0 ----

// Projects saved with SurgeXXL 0.3.6 (Surge 1.3.4): an edited patch, whole (test/fixtures, saved by that version's own
// engine, with every value it had), an untouched library patch by its file, and files Surge has renamed since.
void testOldProjects(void *s, const char *dataDir) {
  std::string st, line;
  if (FILE *f = fopen("test/fixtures/state-0.3.6.txt", "r")) {
    static char b[1 << 20];
    b[fread(b, 1, sizeof b - 1, f)] = 0;
    st = b;
    fclose(f);
  }
  CHECK(st.size() > 40000, "test/fixtures/state-0.3.6.txt is there (run the test from the project's folder)");
  void *t = E->create(dataDir);
  set(t, "state", st.c_str());
  render(t, 1024);
  int n = 0;
  if (FILE *f = fopen("test/fixtures/state-0.3.6.values", "r")) {
    char b[512];
    while (fgets(b, sizeof b, f)) {
      char *v = strchr(b, '\t');
      if (!v) continue;
      *v++ = 0;
      v[strcspn(v, "\n")] = 0;
      if (!strncmp(b, "mod_", 4)) continue;     // the routings are numbered anew by a load: looked for below
      if (!strcmp(b, "wt")) continue;          // its place in the list, which begins with the user's own; its name follows
      std::string now = get(t, b);
      CHECK(now == v || (atof(v) != 0 && fabs(atof(now.c_str()) - atof(v)) < 1e-4), "0.3.6 project: %s was %s, now %s", b, v,
            now.c_str());
      ++n;
    }
    fclose(f);
  }
  CHECK(n > 150, "%d values compared", n);
  bool routed = false;
  for (int k = 1; k < 20 && !routed; ++k) {
    seti(t, "mod_slot", k);
    routed = get(t, "mod_src") == "16" && get(t, "mod_target") == "Filter 1 Cutoff" && fabs(atof(get(t, "mod_depth").c_str()) - 0.35) < 1e-3;
  }
  CHECK(routed, "0.3.6 project: LFO 1 to Filter 1 Cutoff by 35 %%");
  // the same patches by their old names
  static const char *renamed[][2] = {
#include "patch_renames.inc"
  };
  int r = 0, byName = 0;
  for (auto &p : renamed) {
    std::string ref = std::string("SXXL1 0 0 0 5 0 17 @") + p[0] + " PRG 0 AL 0 MPE 1 24 GL -4.5 0";
    set(t, "state", ref.c_str());
    render(t, 256);
    std::string id = get(t, (std::string("test_lib:") + p[1]).c_str()), file = p[1];
    file = file.substr(file.rfind('/') + 1);
    CHECK(atoi(id.c_str()) >= 0 && get(t, (std::string("test_lib:") + p[0]).c_str()) == id, "%s is now %s", p[0], p[1]);
    CHECK(get(t, "patch_browse") + ".fxp" == file, "%s opens %s", p[0], get(t, "patch_browse").c_str());
    byName += get(t, "state").find(std::string("@") + p[1] + " PRG") != std::string::npos;
    ++r;
  }
  CHECK(byName >= r - 1, "%d of %d are saved again by their new name", byName, r);
  CHECK(get(t, "mpe") == "1" && get(t, "mpe_bend") == "24" && get(t, "mpe_zone") == "0" && get(t, "mpe_channels") == "15" &&
        get(t, "mpe_press_on") == "1" && get(t, "mpe_slide_on") == "1" && get(t, "mpe_lock") == "0",
        "an old project's MPE: on, 24, and everything 0.3.6 did not have as it then was");
  E->destroy(t);
  printf("ok   0.3.6 projects: %d values of an edited patch and its routing are back; %d renamed library files open\n", n, r);
}

// The MPC's MPE settings (MPC plugin SDK docs/mpe.md), heard as pitch: the Init Sine patch, as testMpe left it
double pitchOn(void *s, int ch, std::vector<Msg> before, std::vector<Msg> extra) {
  for (auto &m : before) E->midi(s, m.b, (m.b[0] & 0xf0) == 0xd0 ? 2 : 3);
  uint8_t on[3] = {(uint8_t)(0x90 | ch), 69, 100}, off[3] = {(uint8_t)(0x80 | ch), 69, 64};
  E->midi(s, on, 3);
  for (auto &m : extra) E->midi(s, m.b, (m.b[0] & 0xf0) == 0xd0 ? 2 : 3);
  render(s, 8820);
  int16_t buf[256], last = 0;
  long crossings = 0, frames = 0;
  for (; frames < 44100; frames += 128) {
    E->render(s, buf, 128);
    for (int i = 0; i < 128; ++i) crossings += last <= 0 && buf[2 * i] > 0, last = buf[2 * i];
  }
  E->midi(s, off, 3);
  render(s, 22050);
  return crossings * 44100.0 / frames;
}
void testMpeSettings(void *s, const char *dataDir) {
  CHECK(loadFile(s, "patches_factory/Templates/Init Sine.fxp"), "Init Sine loads");
  const int C = 8192;
  seti(s, "bend_up", 2);
  seti(s, "bend_dn", 2);
  seti(s, "mpe", 1);
  seti(s, "mpe_lock", 0);
  seti(s, "mpe_perf_lock", 0);
  seti(s, "mpe_zone", 0);
  seti(s, "mpe_channels", 15);
  seti(s, "mpe_bend", 48);
  render(s, 4410);
  double flat = pitchOn(s, 1, {bend(1, C)}, {});
  auto quarter = [&](int noteCh, int bendCh) {         // a quarter of full bend: 12 semitones by a note's own range of 48
    double v = semis(pitchOn(s, noteCh, {}, {bend(bendCh, C + 2048)}), flat);
    Msg c = bend(bendCh, C);
    E->midi(s, c.b, 3);
    return v;
  };
  // the zones: which channel is the master, which carry notes
  CHECK(fabs(quarter(1, 1) - 12) < 0.2 && fabs(quarter(15, 15) - 12) < 0.2, "Lower Zone: channels 2 and 16 carry notes");
  CHECK(fabs(quarter(1, 0) - 0.5) < 0.2, "Lower Zone: channel 1 bends every note by the patch's range");
  seti(s, "mpe_channels", 4);
  render(s, 512);
  CHECK(fabs(quarter(4, 4) - 12) < 0.2, "4 channels: channel 5 carries notes");
  CHECK(fabs(quarter(5, 5) - 0.5) < 0.2, "4 channels: channel 6 is outside the zone, an ordinary channel");
  seti(s, "mpe_channels", 15);
  seti(s, "mpe_zone", 1);
  render(s, 512);
  CHECK(fabs(quarter(14, 14) - 12) < 0.2 && fabs(quarter(0, 0) - 12) < 0.2, "Upper Zone: channels 15 and 1 carry notes");
  CHECK(fabs(quarter(14, 15) - 0.5) < 0.2, "Upper Zone: channel 16 is the master");
  // a controller's own MPE Configuration Message: RPN 6 on a zone's master channel
  auto mcm = [&](int ch, int n) {
    for (auto m : {cc(ch, 101, 0), cc(ch, 100, 6), cc(ch, 6, n)}) E->midi(s, m.b, 3);
    render(s, 256);
  };
  mcm(0, 7);
  CHECK(get(s, "mpe") == "1" && get(s, "mpe_zone") == "0" && get(s, "mpe_channels") == "7", "RPN 6 on channel 1: %s, zone %s, %s channels",
        get(s, "mpe").c_str(), get(s, "mpe_zone").c_str(), get(s, "mpe_channels").c_str());
  mcm(0, 0);
  CHECK(get(s, "mpe") == "0", "RPN 6 with no channels switches MPE off");
  mcm(15, 15);
  CHECK(get(s, "mpe") == "1" && get(s, "mpe_zone") == "1" && get(s, "mpe_channels") == "15", "RPN 6 on channel 16: the Upper Zone");
  seti(s, "mpe_lock", 1);
  mcm(0, 3);
  CHECK(get(s, "mpe_zone") == "1" && get(s, "mpe_channels") == "15", "with Param Lock on, RPN 6 changes nothing");
  seti(s, "mpe_lock", 0);
  seti(s, "mpe_zone", 0);
  // Press and Slide off: not listened to; Slide moves up and down, or up only
  double pressOn, pressOff, slideOn, slideOff, slideUni;
  routeToPitch(s, 3);                                  // Channel Aftertouch
  pressOn = semis(pitchOn(s, 1, {pressure(1, 0)}, {pressure(1, 127)}), pitchOn(s, 1, {pressure(1, 0)}, {}));
  seti(s, "mpe_press_on", 0);
  pressOff = semis(pitchOn(s, 1, {pressure(1, 0)}, {pressure(1, 127)}), pitchOn(s, 1, {pressure(1, 0)}, {}));
  seti(s, "mpe_press_on", 1);
  tap(s, "mod_clear");
  routeToPitch(s, 28);                                 // Timbre
  double rest = pitchOn(s, 1, {cc(1, 74, 64)}, {});
  slideOn = semis(pitchOn(s, 1, {cc(1, 74, 0)}, {}), rest);
  seti(s, "mpe_timbre", 1);
  slideUni = semis(pitchOn(s, 1, {cc(1, 74, 64)}, {}), rest);
  seti(s, "mpe_timbre", 0);
  seti(s, "mpe_slide_on", 0);
  slideOff = semis(pitchOn(s, 1, {cc(1, 74, 0)}, {}), rest);
  seti(s, "mpe_slide_on", 1);
  tap(s, "mod_clear");
  CHECK(pressOn > 0.5 && fabs(pressOff) < 0.1, "Press on %.2f semitones, off %.2f", pressOn, pressOff);
  CHECK(slideOn < -0.5 && fabs(slideOff) < 0.1, "Slide to the bottom %.2f semitones, off %.2f", slideOn, slideOff);
  CHECK(slideUni > 0.5, "Slide up only: the middle is half way up (%.2f semitones)", slideUni);
  // Param Lock: a project or preset load leaves its half as it is, and only its half
  void *t = E->create(dataDir);
  auto mpeOf = [&](void *x) {
    std::string o;
    for (const char *k : {"mpe", "mpe_zone", "mpe_channels", "mpe_bend", "mpe_lock", "mpe_press_on", "mpe_slide_on", "mpe_timbre", "mpe_perf_lock"})
      o += get(x, k) + " ";
    return o;
  };
  std::string fresh = get(t, "state");
  for (auto &kv : std::vector<std::pair<const char *, int>>{{"mpe", 1}, {"mpe_zone", 1}, {"mpe_channels", 8}, {"mpe_bend", 24},
                                                            {"mpe_press_on", 0}, {"mpe_slide_on", 0}, {"mpe_timbre", 1}})
    seti(t, kv.first, kv.second);
  std::string mine = get(t, "state"), all = mpeOf(t);
  CHECK(all == "1 1 8 24 0 0 0 1 0 ", "the settings are taken: %s", all.c_str());
  set(t, "state", fresh.c_str());
  CHECK(mpeOf(t) == "0 0 15 48 0 1 1 0 0 ", "no lock: a load brings its own settings: %s", mpeOf(t).c_str());
  set(t, "state", mine.c_str());
  CHECK(mpeOf(t) == all, "and these come back from their state: %s", mpeOf(t).c_str());
  seti(t, "mpe_lock", 1);
  set(t, "state", fresh.c_str());
  CHECK(mpeOf(t) == "1 1 8 24 1 1 1 0 0 ", "MIDI Settings locked: %s", mpeOf(t).c_str());
  set(t, "state", mine.c_str());                       // (whose lock is off: the lock itself stays, too)
  seti(t, "mpe_lock", 0);
  seti(t, "mpe_perf_lock", 1);
  set(t, "state", fresh.c_str());
  CHECK(mpeOf(t) == "0 0 15 48 0 0 0 1 1 ", "MPE Performance locked: %s", mpeOf(t).c_str());
  E->destroy(t);
  // a patch from an MPE folder switches MPE on, one from another folder leaves it; with Param Lock on both leave it
  seti(s, "mpe_lock", 0);
  seti(s, "mpe", 0);
  CHECK(loadFile(s, "patches_factory/Templates/Init Sine.fxp") && get(s, "mpe") == "0", "another patch leaves MPE off");
  CHECK(loadFile(s, "patches_3rdparty/Exquis MPE/Keys/Glass Of Speech.fxp") && get(s, "mpe") == "1", "an MPE patch switches MPE on");
  CHECK(fabs(quarter(1, 1)) > 3, "and its notes bend on their own");
  CHECK(loadFile(s, "patches_factory/Templates/Init Sine.fxp") && get(s, "mpe") == "1", "another patch leaves MPE on");
  seti(s, "mpe", 0);
  seti(s, "mpe_lock", 1);
  CHECK(loadFile(s, "patches_3rdparty/LinnStrument MPE/Winds/Dark Crystal Flute.fxp") && get(s, "mpe") == "0", "MPE off and locked: an MPE patch leaves it off");
  seti(s, "mpe_lock", 0);
  seti(s, "preset", 2);                                // the menu's first patch, a LinnStrument one
  CHECK(waitLoaded(s) && get(s, "mpe") == "1" && get(s, "mpe_zone") == "0", "a pick in the MPC's menu does the same");
  printf("ok   MPE settings: both zones, 4 and 15 channels, RPN 6 from the controller; Press %+.1f st, off %+.1f; Slide %+.1f, "
         "off %+.1f, up only %+.1f; each Param Lock keeps its half; an MPE patch switches MPE on\n", pressOn, pressOff, slideOn, slideOff, slideUni);
}

// The OPTIONS page over every control that has options: each switch turns on and off, each mode is taken, and the shown
// control and its options are back in a restored instance
void testOptions(void *s, const char *dataDir) {
  seti(s, "autoload", 0);
  int controls = 0, switches = 0, modes = 0;
  std::string seen;
  for (int type = 0; type < 12; ++type) {              // an oscillator type has options of its own
    seti(s, "osc_sel", 0);
    seti(s, "osc_type", type);
    render(s, 4410);
    std::string first;
    for (int k = 0; k < 200; ++k) {
      tap(s, "opt_next");
      std::string name = get(s, "opt_name");
      if (k == 0) first = name;
      else if (name == first) break;
      CHECK(k < 199, "the list of controls with options ends");
      std::string id = std::to_string(type) + name + ";";
      if (seen.find(id) != std::string::npos) continue;
      seen += id;
      ++controls;
      for (const char *o : {"opt_sync", "opt_range", "opt_abs", "opt_on"}) {
        if (get(s, (std::string(o) + "_name").c_str()) == "-") continue;
        int was = atoi(get(s, o).c_str());
        seti(s, o, !was);
        int turned = atoi(get(s, o).c_str());
        CHECK(turned == !was, "%s: %s (%s) turns", name.c_str(), get(s, (std::string(o) + "_name").c_str()).c_str(), o);
        seti(s, o, was);
        CHECK(atoi(get(s, o).c_str()) == was, "%s: %s turns back", name.c_str(), o);
        ++switches;
      }
      std::string of = get(s, "opt_mode_display");
      if (of == "-") continue;
      int count = atoi(of.substr(of.find('/') + 1).c_str()), was = atoi(get(s, "opt_mode").c_str());
      CHECK(count > 1, "%s: %s modes", name.c_str(), of.c_str());
      for (int m = 1; m <= count; ++m) {
        seti(s, "opt_mode", m);
        CHECK(atoi(get(s, "opt_mode").c_str()) == m && get(s, "opt_mode_name") != "-", "%s: mode %d of %d reads %s", name.c_str(), m,
              count, get(s, "opt_mode").c_str());
        ++modes;
      }
      seti(s, "opt_mode", was);
    }
    render(s, 512);
  }
  CHECK(controls > 100 && switches > 100 && modes > 100, "%d controls, %d switches, %d modes", controls, switches, modes);
  // the control moved last is the one shown; its options are saved
  seti(s, "osc_type", 0);
  render(s, 2048);
  setf(s, "lfo_rate", 0.4);
  CHECK(get(s, "opt_name").find("Rate") != std::string::npos, "the last control moved: %s", get(s, "opt_name").c_str());
  seti(s, "opt_sync", 1);
  render(s, 512);
  void *t = E->create(dataDir);
  set(t, "state", get(s, "state").c_str());
  render(t, 512);
  CHECK(get(t, "opt_name") == get(s, "opt_name") && get(t, "opt_sync") == "1" && get(t, "opt_value") == get(s, "opt_value"),
        "restored: %s, Tempo Sync %s, %s (live %s)", get(t, "opt_name").c_str(), get(t, "opt_sync").c_str(), get(t, "opt_value").c_str(),
        get(s, "opt_value").c_str());
  E->destroy(t);
  seti(s, "opt_sync", 0);
  printf("ok   OPTIONS: %d controls, %d switches both ways, %d modes; the control and its options are saved\n", controls, switches, modes);
}

// Every one of Surge's FX presets into a slot, and every LFO preset into LFO 1, with a note playing
void testSurgePresets(void *s) {
  CHECK(loadFile(s, "patches_factory/Templates/Init Saw.fxp"), "Init Saw loads");
  const KeyDef *ft = nullptr;
  for (const KeyDef &k : kKeys)
    if (!strcmp(k.key, "fx_model")) ft = &k;
  int fx = 0, lfo = 0;
  seti(s, "fx_sel", 0);
  double worst = 0;
  for (int o = 1; o < ft->nvals; ++o) {
    seti(s, "fx_model", o);
    render(s, 256);
    int count = atoi(get(s, "fxpre_name").c_str());              // "12 presets"
    std::string last;
    for (int k = 0; k < count; ++k) {
      tap(s, "fxpre_next");
      std::string nm = get(s, "fxpre_name");
      CHECK(!nm.empty() && nm != last && get(s, "fx_model") == std::to_string(o), "FX type %d, preset %d: %s", o, k, nm.c_str());
      last = nm;
      Audio a;
      note(s, 60, 100);
      render(s, 2205, &a);
      note(s, 60, 0);
      worst = std::max(worst, a.peak);
      ++fx;
    }
  }
  seti(s, "fx_model", 0);
  tap(s, "panic");
  render(s, 4410);
  seti(s, "lfo_sel", 0);
  std::string last;
  for (int k = 0; k < 400; ++k) {
    tap(s, "lfopre_next");
    std::string nm = get(s, "lfopre_name");
    if (nm == last) break;                                       // the list's end
    last = nm;
    note(s, 60, 100);
    render(s, 1024);
    note(s, 60, 0);
    render(s, 256);
    ++lfo;
  }
  CHECK(fx > 250, "%d FX presets", fx);
  CHECK(lfo > 100, "%d LFO presets", lfo);
  CHECK(worst < 1.01, "FX presets: peak %.2f", worst);
  printf("ok   Surge's presets: %d for effects, %d for LFOs, stepped through while playing\n", fx, lfo);
}

// Scripted wavetables (Surge 1.4): a Lua script works the table out on a thread; and a sample that fills its table
void testScripted(void *s) {
  CHECK(loadFile(s, "patches_factory/Templates/Init Saw.fxp"), "Init Saw loads");
  seti(s, "osc_sel", 0);
  seti(s, "osc_type", 2);
  render(s, 4410);
  int n = atoi(get(s, "test_num_wt").c_str()), made = 0, scripts = 0;
  std::string missed;
  for (int i = 0; i < n; ++i) {
    seti(s, "wt", i);
    if (get(s, "wt_folder") != "Working out the table ...") {
      render(s, 128);
      continue;
    }
    ++scripts;
    std::string before = get(s, "test_wt_size"), name = get(s, "wt_name");
    for (int b = 0; b < 20000 && get(s, "wt_folder") == "Working out the table ..."; ++b) render(s, 128), usleep(500);
    Audio a;
    note(s, 48, 110);
    render(s, 11025, &a);
    note(s, 48, 0);
    render(s, 4410);
    int tables = atoi(get(s, "test_wt_size").c_str());
    if (tables > 0 && a.peak > 1e-3 && get(s, "wt_folder").find("made no table") == std::string::npos) ++made;
    else missed += name + " (" + get(s, "test_wt_size") + ", peak " + std::to_string(a.peak) + "); ";
  }
  CHECK(scripts == 13 && made == 13, "%d scripted wavetables, %d made and heard; not: %s", scripts, made, missed.c_str());
  CHECK(loadFile(s, "patches_3rdparty/LinnStrument MPE/Strings/Bowed String.fxp"), "Bowed String loads");
  render(s, 4410);
  std::string one = get(s, "test_wt_size");
  CHECK(one.compare(0, 4, "512 ") == 0, "Bowed String's first sample fills its table: %s", one.c_str());
  printf("ok   %d scripted wavetables worked out and heard; Bowed String keeps its samples (%s)\n", made, one.c_str());
}

// Hold Notes On Load: a held note goes on in the next patch, and is let go when its key is, also while it loaded.
// MPE Patches Only: the PATCH page's buttons and knob stop at MPE patches only.
void testHoldAndMpeOnly(void *s) {
  seti(s, "autoload", 0);
  seti(s, "mpe", 0);
  int held[2];
  for (int hold = 0; hold < 2; ++hold) {
    CHECK(loadFile(s, "patches_factory/Templates/Init Saw.fxp"), "Init Saw loads");
    seti(s, "hold_notes", hold);
    note(s, 60, 100);
    render(s, 4410);
    seti(s, "patch", atoi(get(s, "patch").c_str()) + 1);
    tap(s, "patch_load");
    CHECK(waitLoaded(s), "the next patch loads");
    render(s, 4410);
    held[hold] = atoi(get(s, "test_held").substr(get(s, "test_held").find(' ') + 1).c_str());
    note(s, 60, 0);
    render(s, 4410);
    CHECK(get(s, "test_held") == "0 0", "the key is let go: %s", get(s, "test_held").c_str());
  }
  CHECK(held[0] == 0 && held[1] > 0, "voices held across a load: %d with the switch off, %d with it on", held[0], held[1]);
  note(s, 60, 100);
  render(s, 4410);
  tap(s, "patch_load");
  note(s, 60, 0);                                       // let go while the patch loads
  CHECK(waitLoaded(s), "the patch loads again");
  render(s, 4410);
  CHECK(get(s, "test_held") == "0 0", "a key let go during the load does not hang: %s", get(s, "test_held").c_str());
  seti(s, "hold_notes", 0);
  seti(s, "mpe_only", 1);
  int n = atoi(get(s, "test_num_patches").c_str()), steps = 0, wrong = 0;
  seti(s, "patch", 0);
  std::string first = get(s, "patch"), last;
  for (; steps < n && get(s, "patch") != last; ++steps) {
    last = get(s, "patch");
    if (get(s, "patch_cat").find("MPE") == std::string::npos) ++wrong;
    tap(s, "patch_next");
  }
  int cats = 0;
  seti(s, "patch", 0);
  for (last = ""; cats < 200 && get(s, "patch") != last; ++cats) {
    last = get(s, "patch");
    if (get(s, "patch_cat").find("MPE") == std::string::npos) ++wrong;
    tap(s, "cat_next");
  }
  CHECK(wrong == 0, "MPE Patches Only: %d stops at other patches", wrong);
  CHECK(steps > 200 && cats > 20 && cats < 60, "MPE Patches Only: %d patches in %d folders", steps, cats);
  seti(s, "mpe_only", 0);
  tap(s, "patch_next");
  printf("ok   Hold Notes On Load: %d voices go on in the new patch (%d with the switch off), none hang; MPE Patches Only: %d "
         "patches, %d folders\n", held[1], held[0], steps, cats);
}

// The BROWSE page: every patch is found in its collection and folder and in the kinds of sound over all of them; a tap on a
// row chooses or loads, the knobs and page buttons move, and the lists follow a patch chosen elsewhere and a project
struct Browser {
  void *s;
  std::string row(const char *list, int r, const char *more = "") { return get(s, (std::string(list) + "_" + std::to_string(r) + more).c_str()); }
  void tapRow(const char *list, int r) {                      // as the wrapper sends a tap: the row's switch, turned
    set(s, (std::string(list) + "_" + std::to_string(r)).c_str(), row(list, r, "_on") == "1" ? "0" : "1");
  }
  int lit(const char *list, int rows) {
    int at = 0;
    for (int r = 1; r <= rows; ++r)
      if (row(list, r, "_on") == "1") {
        CHECK(!at, "%s: two rows are lit", list);
        at = r;
      }
    return at;
  }
  std::vector<std::string> all(const char *list, int rows) {  // every entry, page by page
    std::vector<std::string> out;
    std::string prev = std::string(list) + "_prev", next = std::string(list) + "_next", page = std::string(list) + "_page", was;
    for (was = ""; get(s, page.c_str()) != was;) was = get(s, page.c_str()), tap(s, prev.c_str());
    for (was = ""; get(s, page.c_str()) != was;) {
      was = get(s, page.c_str());
      for (int r = 1; r <= rows; ++r)
        if (row(list, r) != " ") out.push_back(row(list, r));
      tap(s, next.c_str());
    }
    return out;
  }
  int count() { return atoi(get(s, "br_patch_page").c_str()); }
};
void testBrowse(void *s, const char *dataDir) {
  Browser b{s};
  seti(s, "autoload", 1);
  seti(s, "br_coll", 0);
  const int total = atoi(get(s, "test_num_patches").c_str());
  CHECK(b.count() == total, "All patches has %d of %d", b.count(), total);
  auto colls = b.all("br_coll", 8);
  const std::vector<std::string> first(colls.begin(), colls.begin() + std::min<size_t>(6, colls.size()));
  CHECK(first == (std::vector<std::string>{"All patches", "MPE patches", "Exquis MPE", "LinnStrument MPE", "My patches", "Factory"}),
        "the first collections: %s, %s, %s ...", first[0].c_str(), first[1].c_str(), first[2].c_str());
  CHECK((int)colls.size() == (int)lroundf(kKeys[P_BR_COLL].hi) + 1, "%d collections, the knob has %g", (int)colls.size(), kKeys[P_BR_COLL].hi + 1);
  int inColls = 0, folders = 0;
  for (int c = 0; c < (int)colls.size(); ++c) {               // the folders of a collection hold all its patches, once
    seti(s, "br_coll", c);
    CHECK(get(s, "br_coll_display") == colls[c], "collection %d is %s: %s", c, colls[c].c_str(), get(s, "br_coll_display").c_str());
    int want = b.count(), sum = 0;
    auto cats = b.all("br_cat", 8);
    CHECK(cats.size() <= 64, "%s has %d folders, more than the knob reaches", colls[c].c_str(), (int)cats.size());
    for (int f = 1; f < (int)cats.size(); ++f) {
      seti(s, "br_cat", f);
      CHECK(get(s, "br_cat_display") == cats[f], "folder %d is %s", f, cats[f].c_str());
      CHECK(b.count() > 0, "%s / %s is empty", colls[c].c_str(), cats[f].c_str());
      sum += b.count(), ++folders;
    }
    CHECK(sum == want, "%s: %d patches in its folders, %d in all", colls[c].c_str(), sum, want);
    if (c > 1) inColls += want;
    if (c == 1) CHECK(want == 217, "MPE patches: %d", want);
  }
  CHECK(inColls == total, "%d patches in the collections, %d in the library", inColls, total);
  // tap: LinnStrument MPE, Strings, a patch
  seti(s, "br_coll", 0);
  int linn = (int)(std::find(colls.begin(), colls.end(), "LinnStrument MPE") - colls.begin());
  b.tapRow("br_coll", linn + 1);
  CHECK(b.lit("br_coll", 8) == linn + 1 && b.lit("br_cat", 8) == 1, "LinnStrument MPE is lit, and all of its folders");
  int strings = 0;
  for (int page = 0; page < 3 && !strings; ++page) {
    if (page) tap(s, "br_cat_next");
    for (int r = 1; r <= 8; ++r)
      if (b.row("br_cat", r) == "Strings") strings = r;
  }
  CHECK(strings, "it has Strings");
  b.tapRow("br_cat", strings);
  CHECK(b.lit("br_cat", 8) == strings, "Strings is lit");
  auto list = b.all("br_patch", 16);
  int bowed = (int)(std::find(list.begin(), list.end(), "Bowed String") - list.begin()) + 1;
  CHECK(bowed <= (int)list.size() && list.size() == (size_t)b.count(), "%d patches, Bowed String one of them", (int)list.size());
  std::string was = get(s, "patch_name");
  b.tapRow("br_patch", bowed);
  CHECK(b.lit("br_patch", 16) == bowed && get(s, "patch_browse") == "Bowed String", "the row tapped is lit");
  render(s, 128);
  CHECK(get(s, "patch_name") == "Loading..." || get(s, "patch_name") == "Bowed String", "a tap loads at once (%s, was %s)",
        get(s, "patch_name").c_str(), was.c_str());
  CHECK(b.row("br_patch", bowed) == "Bowed String" && b.lit("br_patch", 16) == bowed, "the lists answer while it loads");
  int other = bowed == 1 ? 2 : 1;
  b.tapRow("br_patch", other);                                // another one before the first is there: the last one counts
  std::string pick = b.row("br_patch", other);
  for (int k = 0; k < 4; ++k) waitLoaded(s), render(s, 512);
  CHECK(get(s, "patch_name") == pick, "the last row tapped is loaded: %s, not %s", pick.c_str(), get(s, "patch_name").c_str());
  // the lit row again: the patch as it was made; the row's own value again: nothing
  std::string cut = get(s, "f1_cutoff");
  setf(s, "f1_cutoff", atof(cut.c_str()) > 0.5 ? 0.1 : 0.9);
  std::string moved = get(s, "f1_cutoff");
  set(s, ("br_patch_" + std::to_string(other)).c_str(), "1");
  render(s, 512), waitLoaded(s);
  CHECK(get(s, "f1_cutoff") == moved, "the row's own value sent again loads nothing");
  b.tapRow("br_patch", other);
  render(s, 512), waitLoaded(s);
  CHECK(get(s, "f1_cutoff") == cut, "the lit row tapped again loads the patch as it was made");
  // a row with nothing on it
  seti(s, "br_coll", (int)(std::find(colls.begin(), colls.end(), "My patches") - colls.begin()));
  bool none = b.count() == 0;
  if (none) CHECK(b.row("br_patch", 1) == "(no patches yet)", "My patches says it is empty: %s", b.row("br_patch", 1).c_str());
  b.tapRow("br_patch", none ? 1 : 16);
  CHECK(!none || get(s, "patch_browse") == pick, "an empty row does nothing");
  // SAVE: My patches shows it
  tap(s, "patch_save");
  std::string saved = get(s, "patch_name");
  CHECK(get(s, "br_coll_display") == "My patches" && get(s, "br_patch_display") == saved, "a saved patch is in My patches: %s, %s",
        get(s, "br_coll_display").c_str(), get(s, "br_patch_display").c_str());
  // the PATCH page steps on: the lists follow
  int wrong = 0;
  seti(s, "autoload", 0);
  for (int k = 0; k < 60; ++k) {
    seti(s, "patch", (k * 977) % total);
    int at = b.lit("br_patch", 16);
    if (!at || b.row("br_patch", at) != get(s, "patch_browse")) ++wrong;
    std::string coll = get(s, "br_coll_display"), cat = get(s, "patch_cat");
    if (coll != "My patches" && coll != "Factory" && cat.find(coll) == std::string::npos) ++wrong;
  }
  CHECK(!wrong, "the lists follow the PATCH page: wrong %d times of 60", wrong);
  // the wheel (the wrapper sends "+" and "-"): one entry a click, over the pages, and no further than the ends
  for (auto &l : std::vector<std::pair<const char *, int>>{{"br_coll", 8}, {"br_cat", 8}, {"br_patch", 16}}) {
    if (!strcmp(l.first, "br_cat")) seti(s, "br_coll", 0);
    if (!strcmp(l.first, "br_patch")) seti(s, "br_coll", linn), seti(s, "br_cat", 0);
    std::string show = std::string(l.first) + "_display";
    auto entries = b.all(l.first, l.second);
    seti(s, l.first, 1), seti(s, l.first, 0);                 // (choosing another one shows its page again)
    int bad = 0, n = (int)entries.size();
    for (int k = 1; k < n + 3; ++k) {
      set(s, l.first, "+");
      int at = b.lit(l.first, l.second);
      if (get(s, show.c_str()) != entries[std::min(k, n - 1)] || !at || b.row(l.first, at) != entries[std::min(k, n - 1)])
        if (++bad < 4) printf("     %d: %s (row %d), not %s\n", k, get(s, show.c_str()).c_str(), at, entries[std::min(k, n - 1)].c_str());
    }
    for (int k = n - 2; k > -3; --k) {
      set(s, l.first, "-");
      if (get(s, show.c_str()) != entries[std::max(k, 0)] && ++bad < 4)
        printf("     %d: %s, not %s\n", k, get(s, show.c_str()).c_str(), entries[std::max(k, 0)].c_str());
    }
    CHECK(!bad, "the wheel through %s: %d of %d clicks land elsewhere", l.first, bad, 2 * n + 4);
    tap(s, (std::string(l.first) + "_next").c_str());         // turned to page 2: the wheel goes on from there
    CHECK(atoi(get(s, l.first).c_str()) == l.second, "%s says where it goes on from: %s", l.first, get(s, l.first).c_str());
    set(s, l.first, "+");
    CHECK(get(s, show.c_str()) == entries[l.second], "after a page turn the wheel takes the page's first row: %s", get(s, show.c_str()).c_str());
  }
  // Auto Load off: a tap only chooses, LOAD loads
  seti(s, "br_coll", linn), seti(s, "br_cat", 0);
  was = get(s, "patch_name");
  b.tapRow("br_patch", 3);
  render(s, 44100);
  CHECK(get(s, "patch_name") == was && get(s, "patch_browse") == b.row("br_patch", 3), "Auto Load off: a tap loads nothing");
  tap(s, "patch_load");
  CHECK(waitLoaded(s) && get(s, "patch_name") == b.row("br_patch", 3), "LOAD does");
  // a project brings the page back as it was
  seti(s, "br_coll", 0), seti(s, "br_cat", 2);
  tap(s, "br_patch_next"), tap(s, "br_cat_next"), tap(s, "br_coll_next");
  static std::vector<char> st(4 << 20);
  E->get_param(s, "state", st.data(), (int)st.size());
  void *t = E->create(dataDir);
  set(t, "state", st.data());
  Browser bt{t};
  for (auto &l : std::vector<std::pair<const char *, int>>{{"br_coll", 8}, {"br_cat", 8}, {"br_patch", 16}})
    for (int r = 1; r <= l.second; ++r)
      CHECK(b.row(l.first, r) == bt.row(l.first, r) && b.row(l.first, r, "_on") == bt.row(l.first, r, "_on"), "%s_%d: %s, in the project %s",
            l.first, r, b.row(l.first, r).c_str(), bt.row(l.first, r).c_str());
  E->destroy(t);
  double t0 = now(), worst = 0;                               // the longest list, chosen under the audio thread's lock
  for (int k = 0; k < 20; ++k) seti(s, "br_coll", 1), t0 = now(), seti(s, "br_coll", 0), worst = std::max(worst, now() - t0);
  t0 = now();
  for (int k = 0; k < 100; ++k) b.lit("br_coll", 8), b.lit("br_cat", 8), b.lit("br_patch", 16);
  double poll = (now() - t0) / 100;
  seti(s, "br_coll", 0);
  printf("ok   BROWSE: %d patches in %d collections and %d folders; opening the longest list %.2f ms, asking all rows if they are "
         "lit %.3f ms\n", total, (int)colls.size(), folders, worst * 1000, poll * 1000);
}

// What the plugin does when the MPC stops and restarts it, and what it remembers about held keys
void testHostEvents(void *s) {
  seti(s, "autoload", 0);
  tap(s, "panic");
  render(s, 22050);
  CHECK(get(s, "test_held").substr(0, 2) == "0 ", "no keys held after a panic: %s", get(s, "test_held").c_str());
  note(s, 60, 100);
  note(s, 64, 100);
  render(s, 4410);
  std::string h = get(s, "test_held");
  CHECK(h.substr(0, 2) == "2 " && h.substr(2) != "0", "two keys held and sounding: %s", h.c_str());
  set(s, "host_mains", "1");                    // a resume with no suspend before it: nothing happens
  render(s, 512);
  CHECK(get(s, "test_held").substr(0, 2) == "2 ", "a resume without a suspend keeps the notes: %s", get(s, "test_held").c_str());
  set(s, "host_mains", "start");
  set(s, "host_mains", "0");                    // suspended, and a note-off sent meanwhile never arrives
  set(s, "host_mains", "1");
  render(s, 512);
  h = get(s, "test_held");
  CHECK(h == "0 0", "a resume after a suspend lets go of the held notes: %s", h.c_str());
  // a note-on for a key whose note-off never came is logged, and the key still plays
  note(s, 67, 100);
  note(s, 67, 100);
  render(s, 4410);
  note(s, 67, 0);
  render(s, 22050);
  CHECK(get(s, "test_held").substr(0, 2) == "0 ", "the retriggered key is released by one note-off: %s", get(s, "test_held").c_str());
  tap(s, "panic");
  printf("ok   host events: a resume after a suspend lets go of held notes, a resume without one does not; a retriggered "
         "key is logged\n");
}

// How often an untouched library patch really saves as a file reference (not a full save): a patch that looks changed
// right after it loads (Surge fills in a wavetable's ids on the first audio block, say) would pay the full save.
void testReferenceRate(void *s) {
  seti(s, "autoload", 0);
  int n = atoi(get(s, "test_num_patches").c_str());
  int tried = 0, refs = 0;
  std::string missed;
  for (int i = 7; i < n; i += std::max(1, n / 45)) {
    seti(s, "patch", i);
    std::string name = get(s, "patch_browse");
    tap(s, "patch_load");
    if (!waitLoaded(s)) continue;
    render(s, 22050);
    std::string a = get(s, "state"), b;
    render(s, 22050);
    b = get(s, "state");
    ++tried;
    bool ref = a.find(" @patches_") != std::string::npos && b.find(" @patches_") != std::string::npos;
    refs += ref;
    if (!ref && missed.size() < 600) missed += (missed.empty() ? "" : "; ") + name;
  }
  CHECK(refs >= tried - tried / 10, "untouched library patches save as references: %d of %d (not: %s)", refs, tried,
        missed.c_str());
  printf("ok   references: %d of %d untouched library patches save as a file reference after one second of audio%s%s\n",
         refs, tried, missed.empty() ? "" : "; not: ", missed.c_str());
}

// A project reload: the state is restored, the audio runs, and the next save should hand the same text back, not pay for
// a full save again (it did on a Live III: 9.5 ms at the first autosave after a reload).
void testReloadSave(void *s, const char *dataDir) {
  seti(s, "autoload", 0);
  int n = atoi(get(s, "test_num_patches").c_str());
  int checked = 0, paid = 0;
  std::string missed;
  for (int i = 11; i < n; i += std::max(1, n / 30)) {
    seti(s, "patch", i);
    std::string name = get(s, "patch_browse");
    tap(s, "patch_load");
    if (!waitLoaded(s)) continue;
    render(s, 4410);
    setf(s, "f1_cutoff", 0.37);                 // an edited patch: its save is a full one
    render(s, 4410);
    std::string st = get(s, "state");
    void *t = E->create(dataDir);
    set(t, "state", st.c_str());
    std::string hashBefore = get(t, "test_hash");
    set(t, "test_snap", "1");
    render(t, 22050);                           // the audio runs: Surge fills in what it loads lazily
    std::string again = get(t, "state");
    ++checked;
    if (get(t, "test_how") != "kept" || again != st) {
      ++paid;
      if (missed.size() < 700)
        missed += (missed.empty() ? "" : "; ") + name + " (" + get(t, "test_how") + ", fingerprint parts " + hashBefore +
                  " -> " + get(t, "test_hash") + ": " + get(t, "test_diff") + ")";
    }
    E->destroy(t);
  }
  CHECK(paid == 0, "after a reload the first save hands the text back: %d of %d paid again: %s", paid, checked,
        missed.c_str());
  printf("ok   reload: %d edited patches restored, played a second, and saved again from the kept text%s%s\n", checked,
         paid ? "; paid again: " : "", missed.c_str());
}

// MPC pads send a note with no pressure; Surge's MPE patches may take their loudness from pressure. For every patch in an
// MPE folder: does it play a LinnStrument's note (its own channel, bend, slide and pressure sent first), and how loud is
// a pad note (channel 1, no pressure) against the same note with pressure sent first?
double padPeak(void *s, int ch, int vel, int pressureFirst) {
  uint8_t on[3] = {(uint8_t)(0x90 | ch), 60, (uint8_t)vel}, off[3] = {(uint8_t)(0x80 | ch), 60, 64};
  if (pressureFirst >= 0) { uint8_t pr[2] = {(uint8_t)(0xd0 | ch), (uint8_t)pressureFirst}; E->midi(s, pr, 2); }
  else E->midi(s, off, 3);     // the pressure 0 that ended the note before was not this one's
  E->midi(s, on, 3);
  Audio a;
  render(s, 8820, &a);
  E->midi(s, off, 3);
  render(s, 13230);
  if (pressureFirst >= 0) { uint8_t pr[2] = {(uint8_t)(0xd0 | ch), 0}; E->midi(s, pr, 2); }
  return a.peak;
}
void testPadLoudness(void *s) {
  seti(s, "autoload", 0);
  seti(s, "mpe", 1);
  seti(s, "fx_bypass", 0);                    // some take their loudness from an effect ("Slapalog")
  int n = atoi(get(s, "test_num_patches").c_str());
  int tried = 0, dependent = 0, silent = 0, found = 0, repeated = 0;
  std::string names, quiet;
  for (int i = 0; i < n; ++i) {
    seti(s, "patch", i);
    if (get(s, "patch_cat").find("MPE") == std::string::npos) continue;
    if (found++ % gParts != gPart) continue;
    tap(s, "patch_load");
    if (!waitLoaded(s)) continue;
    render(s, 4410);
    double noP = padPeak(s, 0, 100, -1), withP = padPeak(s, 0, 100, 100), loudest = 0;
    ++tried;
    for (int key : {36, 48, 60, 72}) {                  // some are for one part of the keyboard
      for (Msg m : {bend(4, 8192), cc(4, 74, 64), pressure(4, 100)}) E->midi(s, m.b, (m.b[0] & 0xf0) == 0xd0 ? 2 : 3);
      uint8_t on[3] = {0x94, (uint8_t)key, 100}, off[3] = {0x84, (uint8_t)key, 64};
      E->midi(s, on, 3);
      Audio a;
      render(s, 44100, &a);
      E->midi(s, off, 3);
      render(s, 4410);
      loudest = std::max(loudest, a.peak);
      if (loudest > 0.01) break;
    }
    if (loudest <= 0.01) ++silent, quiet += get(s, "patch_cat") + "/" + get(s, "patch_browse") + "; ";
    // (the sound of some builds up from note to note, or varies at random: the loudest of a few notes then)
    for (int again = 0; again < 4 && noP < 0.5 * withP; ++again, ++repeated)
      noP = std::max(noP, padPeak(s, 0, 100, -1)), withP = std::max(withP, padPeak(s, 0, 100, 100));
    if (noP < 0.5 * withP) {
      ++dependent;
      char t[96];
      snprintf(t, sizeof t, "%s%s (%.3f vs %.3f)", names.empty() ? "" : "; ", get(s, "patch_browse").c_str(), noP, withP);
      names += t;
    }
  }
  CHECK(found == 217 && tried == (found + gParts - 1 - gPart) / gParts, "%d of %d patches in MPE folders tried", tried, found);
  CHECK(silent == 0, "MPE patches that a controller's note leaves silent: %d: %s", silent, quiet.c_str());
  CHECK(dependent == 0, "with MPE on, a pad note with no pressure is about as loud as with pressure: %d of %d are not: %s",
        dependent, tried, names.c_str());
  // what must not change: a note that comes with its own pressure (a LinnStrument sends 0 before the note-on) keeps it,
  // and with MPE off nothing is added
  int at = -1;
  for (int i = 0; i < n && at < 0; ++i) {
    seti(s, "patch", i);
    if (get(s, "patch_browse") == "Sad Subway Horn" && get(s, "patch_cat").find("LinnStrument MPE") != std::string::npos) at = i;
  }
  CHECK(at >= 0, "Sad Subway Horn is in the library");
  tap(s, "patch_load");
  CHECK(waitLoaded(s), "Sad Subway Horn loads");
  render(s, 4410);
  double pad = padPeak(s, 0, 100, -1), full = padPeak(s, 0, 100, 100), zero = padPeak(s, 1, 100, 0);
  seti(s, "mpe", 0);
  render(s, 2048);
  double off = padPeak(s, 0, 100, -1);
  CHECK(pad > 0.5 * full, "MPE on, pad note: %.3f against %.3f with pressure", pad, full);
  CHECK(zero < 0.3 * full, "a note whose own pressure is 0 stays quiet: %.3f against %.3f", zero, full);
  CHECK(off < 0.3 * full, "MPE off adds nothing: %.3f against %.3f", off, full);
  seti(s, "mpe", 1);
  printf("ok   MPE patches: %d of %d play a controller's note, and a pad note (no pressure) about as loud as with "
         "pressure (%d repeats); Sad Subway Horn: pad %.3f, with pressure %.3f, its own pressure 0 %.3f, MPE off %.3f\n", tried, found,
         repeated, pad, full, zero, off);
}

void testState(void *s, const char *dataDir) {
  timeHousekeeping(s);
  {   // how long the host's "give me your state" call takes: autosave makes it while the audio keeps running
    double worst = 0, sum = 0;
    for (int i = 0; i < 5; ++i) {
      double t0 = now();
      std::string x = get(s, "state");
      double d = (now() - t0) * 1000;
      sum += d;
      if (d > worst) worst = d;
    }
    printf("     state call: %.1f ms on average, %.1f ms at worst (the wrapper holds its engine lock for all of it)\n",
           sum / 5, worst);
  }
  std::string st = get(s, "state");
  CHECK(st.size() > 1000 || st.find(" @patches_") != std::string::npos, "state is %zu bytes", st.size());
  void *t = E->create(dataDir);
  set(t, "state", st.c_str());
  render(t, 1024);
  int diff = stateDiff(s, t);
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
}  // namespace

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: engine_test <stage dir> [--patches all|N] [--fx] [--only name,name...] [--part K/N]\n");
    return 2;
  }
  std::string stage = argv[1];
  int stride = 0;
  bool fx = false;
  for (int i = 2; i < argc; ++i) {
    if (!strcmp(argv[i], "--patches") && i + 1 < argc) stride = !strcmp(argv[++i], "all") ? 1 : atoi(argv[i]);
    if (!strcmp(argv[i], "--fx")) fx = true;
    if (!strcmp(argv[i], "--part") && i + 1 < argc && (sscanf(argv[++i], "%d/%d", &gPart, &gParts) != 2 || gParts < 1)) return 2;
  }
  std::string data = stage + "/Synths/plugin/data";
  E = mpc_engine();
  double t0 = now();
  void *s = E->create(data.c_str());
  CHECK(s, "create");
  if (!s) return 1;
  seti(s, "autoload", 0);                     // the tests load patches themselves; testAutoload turns it on
  if (argc > 2 && !strcmp(argv[2], "--crash")) {   // the crash log's own test: run_tests.sh reads the log after
    render(s, 128);
    set(s, "test_crash", "1");
    return 3;
  }
  printf("ok   created in %.0f ms: %s patches, %s wavetables, user folder %s\n", (now() - t0) * 1000,
         get(s, "test_num_patches").c_str(), get(s, "test_num_wt").c_str(), get(s, "test_user_dir").c_str());
  std::string only;
  for (int i = 2; i + 1 < argc; ++i)
    if (!strcmp(argv[i], "--only")) only = std::string(",") + argv[i + 1] + ",";
  auto run = [&](const char *name) { return only.empty() || only.find(std::string(",") + name + ",") != std::string::npos; };
  if (run("library")) testLibrary(s);
  render(s, 4410);
  if (run("params")) testParams(s);
  if (run("roundtrips")) testRoundTrips(s);
  if (run("hostreads")) testLoadWhileHostReads(s, stride > 1 ? stride * 7 : 97);
  if (stride > 0 && run("patches")) testPatches(s, stride);
  if (fx && run("fx")) testFx(s);
  if (run("wavetables")) testWavetables(s, stage);
  if (run("save")) testSave(s);
  if (run("mod")) testMod(s);
  if (run("mpe")) testMpe(s);
  if (run("mpesettings")) testMpeSettings(s, data.c_str());
  if (run("presets")) testPresets(s, data.c_str());
  if (run("oldprojects")) testOldProjects(s, data.c_str());
  if (run("options")) testOptions(s, data.c_str());
  if (run("surgepresets")) testSurgePresets(s);
  if (run("scripted")) testScripted(s);
  if (run("holdmpe")) testHoldAndMpeOnly(s);
  if (run("browse")) testBrowse(s, data.c_str());
  if (run("autoload")) testAutoload(s);
  if (run("statekept")) testStateKept(s, data.c_str());
  if (run("references")) testReferenceRate(s);
  if (run("reload")) testReloadSave(s, data.c_str());
  if (run("hostevents")) testHostEvents(s);
  if (run("pads")) testPadLoudness(s);
  if (run("state")) testState(s, data.c_str());
  E->destroy(s);
  printf(fails ? "FAILED: %d\n" : "PASSED\n", fails);
  return fails ? 1 : 0;
}
