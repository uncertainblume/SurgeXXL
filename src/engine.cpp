// SPDX-License-Identifier: GPL-3.0-or-later
// SurgeXXL: Surge XT (the Surge Synth Team's open-source hybrid synthesizer) as an MPC OS VST2 instrument for the
// Akai Force and MPCs. The sound engine is Surge XT 1.4.1's own, vendored and built headless (third_party/surge, see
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
// Wavetables folder); wt_pic tells the skin which picture to show (factory and third-party tables have one). A scripted
// one (.wtscript, Surge 1.4) is generated on Surge's own generator thread and swapped in when it is ready.
// The user folder is "SurgeXXL" next to the "Synths" folder the plugin is installed in (/sdcard/SurgeXXL on a Force):
// Patches/ and Wavetables/ there, as Surge's own user folder.
//
// FX: Spring Reverb and Convolution are not built (tools/gen_params.py REMOVED_FX); a patch that uses one loads with that
// slot off.
// MPE: Surge's own, with the MPC's standard settings (MPC plugin SDK 1.2, docs/mpe.md): the MPC sets them itself through
// its MPE extension (tools/wrap_chunk.py), and the MPE page shows them.
// OPTIONS: Surge's desktop editor keeps many settings in a control's right-click menu; the OPTIONS page has them for the
// control moved last.
// Output: Surge's stereo out, through RMXXXL's brickwall limiter (-0.3 dBFS), to MPC's int16.
// State: the whole Surge patch (Surge's own saveRaw: parameters, modulation, wavetables, step sequences, MSEGs) as
// base64 text in the plugin chunk, with the page selections in front.
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <pthread.h>
#include <chrono>
#include <unordered_map>
#include <vector>

#include "SurgeSynthesizer.h"
#include "SurgeStorage.h"
#include "FxPresetAndClipboardManager.h"
#include "ModulatorPresetManager.h"
#include "dsp/Effect.h"
#include "dsp/WavetableScriptEvaluator.h"
#include "dsp/WtGenService.h"
#include "dsp/modulators/FormulaModulationHelper.h"
#include "dsp/oscillators/ModernOscillator.h"
#include "dsp/oscillators/OscillatorCommonFunctions.h"
#include "dsp/oscillators/StringOscillator.h"

#include "alsa_seq.h"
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

// MPC's PRESET menu, in its fixed order (tools/presets.lock): the patch file ("": a heading) and the name shown
struct PresetDef {
  const char *file, *name;
};
const PresetDef kPresets[] = {
#include "preset_table.inc"
};
// library patches Surge has moved or renamed since a project may have been saved (tools/patch_renames.tsv): old, new
const char *const kPatchRenames[][2] = {
#include "patch_renames.inc"
};

const float kSampleRate = 44100.0f;
const char *const kVersion = "0.5.1";
const uint64_t kGestureFrames = 15435;   // 0.35 s: trigger sets closer than this are one Q-Link turn
const int kRemovedFx[] = {27, 31};       // Spring Reverb, Convolution (Surge's fx type numbers)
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
  // Surge's MPE mode and per-note bend range (semitones): the instance's, kept across patch loads, in the state
  bool mpe = false;
  int mpeBend = 48;
  // The rest of the MPC's standard MPE settings (MPC plugin SDK docs/mpe.md). While a Param Lock is on, a restored state
  // leaves its section, the lock included, as it is. (A patch load changes none of them but one: loadBrowsed().)
  bool mpeLock = false, mpePerfLock = false;
  int mpeZone = 0;                      // 0: Lower Zone (master channel 1, notes from 2 up); 1: Upper Zone (16, from 15 down)
  int mpeChannels = 15;                 // the zone's note channels
  bool mpePress = true, mpeSlide = true;  // off: the notes' pressure / CC 74 is not listened to
  bool mpeUni = false;                  // Slide (Surge's Timbre modulator) from 0 up, instead of around its middle
  void applyMpe() {
    synth->mpeEnabled = mpe;
    synth->storage.mpePitchBendRange = (float)mpeBend;
    synth->mpeTimbreIsUnipolar = mpeUni;
  }
  // Surge plays the Lower Zone: channel 0 is the zone's master channel, the others carry a note each. The Upper Zone is
  // the same, mirrored. A channel outside the zone is an ordinary one, without expression of its own: Surge's channel 0.
  int zoneChannel(int ch) {
    if (!mpe) return ch;
    int c = mpeZone ? 15 - ch : ch;
    return c > mpeChannels ? 0 : c;
  }
  void restSlide() {                    // Slide back to its resting place on every channel
    for (auto &c : synth->channelState) c.timbre = 0.f;
  }
  // The MPE settings may be set at any time, also while a patch loads (the synth is then the loader's: they reach it
  // when the load is done, afterPatchLoad()).
  void setMpe(bool on, int zone, int channels) {
    if (on == mpe && zone == mpeZone && channels == mpeChannels) return;
    if (!loading) synth->allNotesOff(), clearHeld();     // voices started before would keep the wrong channel handling
    mpe = on;
    mpeZone = zone;
    mpeChannels = channels;
    if (!loading) {
      for (auto &c : synth->channelState) c.pitchBend = 0, c.pressure = 0.f;
      restSlide();
      applyMpe();
    }
    bump();
  }
  // The controller's own MPE Configuration Message: RPN 6 on channel 1 (Lower Zone) or 16 (Upper Zone) says how many note
  // channels it uses, 0 for none (MPE off). The page then shows what it asked for; with MPE Parameter Lock on, the
  // settings stay. (The MPC sends none: it sets the parameters.) Left to itself, Surge would only switch MPE on or off.
  bool mpeConfig(int raw, int ch, int n) {
    auto &c = synth->channelState[ch];
    if (c.nrpn_last || c.rpn[0] != 6 || c.rpn[1] != 0) return false;      // some other data entry
    if (!mpeLock && (raw == 0 || raw == 15)) setMpe(n > 0, raw == 15, n > 0 ? clampi(n, 1, 15) : mpeChannels);
    return true;
  }
  // a controller that announces its bend range (RPN 0, as the LinnStrument does) sets Surge's: show that one
  int mpeRange() {
    if (loading) return mpeBend;
    float r = synth->storage.mpePitchBendRange;
    if (r >= 1.f) mpeBend = clampi((int)lroundf(r), 1, 96);
    return mpeBend;
  }
  // The plugin's own MIDI port, "SurgeXXL MIDI In" (src/alsa_seq.h, from the mpc-mpe project), for MPC software that gives
  // a plugin every note-on on channel 1 (a track with MPE output, the newer way, gives each note its channel and needs
  // no port): a MIDI track whose output port is this one keeps each event's channel. Once the port has delivered
  // anything, the track's own MIDI is ignored (no doubled notes) until PANIC.
  // Auto Load (0.3.2): a patch chosen on the PATCH page (the buttons, CAT, or the PATCH knob) loads once the choice has
  // stopped changing for 0.3 s, so there is no LOAD press; stepping through the list does not load every stop.
  bool autoload = true;
  uint64_t autoloadAt = 0;              // the frame at which to load the browsed patch (0: none pending)
  void browsed() { if (autoload) autoloadAt = frames + 13230; }
  // MPE Patches Only: the PATCH page's buttons and knob then stop at the patches of the MPE folders only
  bool mpeOnly = false;
  // Hold Notes On Load (Surge 1.4): the notes held while a patch loads go on in the new patch
  bool holdNotes = false;
  std::vector<std::pair<int, int>> lateOffs;   // (channel, key) let go while it loaded
  mpe::AlsaMidiPort port;
  bool portSeen = false;
  unsigned portMask = 0, trackMask = 0;     // the channels note-ons have arrived on, by each route
  static std::string channels(unsigned mask) {
    if (!(mask & 0xffff)) return "none";
    std::string o;
    for (int c = 0; c < 16;) {
      if (!(mask & 1u << c)) { ++c; continue; }
      int e = c;
      while (e + 1 < 16 && (mask & 1u << (e + 1))) ++e;
      char t[16];
      if (e > c) snprintf(t, sizeof t, "%s%d-%d", o.empty() ? "" : ",", c + 1, e + 1);
      else snprintf(t, sizeof t, "%s%d", o.empty() ? "" : ",", c + 1);
      o += t;
      c = e + 1;
    }
    return o;
  }
  void noteSeen(unsigned &mask, const uint8_t *m, int n) {
    if (n > 2 && (m[0] & 0xf0) == 0x90 && m[2]) {
      unsigned bit = 1u << (m[0] & 15);
      if (!(mask & bit)) mask |= bit, bump();     // the status line changes
    }
  }
  void readPort() {
    uint8_t m[3];
    for (int k = 0, len; k < 1024 && (len = port.read(m)) > 0; ++k) {
      noteSeen(portMask, m, len);
      if (!portSeen) {
        portSeen = true;
        if (!loading) synth->allNotesOff();       // hand over from the track cleanly
        bump();
      }
      play(m, len);
    }
  }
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
    {   // the MPC plugin SDK layout gives "<plugin>/VST/../Content": make it a plain path
      char real[PATH_MAX];
      if (!data.empty() && realpath(data.c_str(), real)) data = real;
    }
    // the user folder: "SurgeXXL" at the root of the drive. MPC plugin SDK layout: <drive>/VST2 Plugins/<plugin>/Content
    // (outside the plugin's folder, which an update replaces); the community layout: <card>/Synths/<plugin>/data
    std::string up = data;
    size_t vp = data.rfind("/VST2 Plugins/");
    if (vp != std::string::npos) {
      up = data.substr(0, vp);
    } else {
      for (int i = 0; i < 3 && !up.empty(); ++i) {
        size_t sl = up.find_last_of('/');
        up = sl == std::string::npos ? "" : up.substr(0, sl);
      }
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
    lim.Init();
    for (int i = 0; i < P_COUNT; ++i) trigLast[i] = 0, trigAt[i] = 0;
    for (int &k : fxPre) k = -1;
    for (auto &sc : lfoPre)
      for (int &k : sc) k = -1;
    sxxl::Diag::get().log("ready: %d patches, %d wavetables", numPatches(), (int)wtOrder.size());
    if (!getenv("SXXL_NO_MIDI_PORT")) port.open("SurgeXXL", true, false);
    sxxl::Diag::get().log("MIDI port: %s", port.isOpen() ? port.clientName() : "none (no ALSA sequencer here)");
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
    if (synth) {
      joinLoader();                             // a load in flight finishes first
      delete synth;
    }
  }

  void bump() { ++rev; revAgain = 3; }

  // ---- patches ----
  void makeOrders() {
    auto &st = synth->storage;
    // The patches folder by folder, by name within one, as Surge's menus have them: the user's folders, then the
    // factory's, then the third parties'. (Surge's patchOrdering is one alphabet over the whole library, in which the next
    // folder was nearly always the next patch: CAT did nothing until 0.4.0.)
    const int cats = (int)st.patch_category.size();
    std::vector<int> rank(cats);
    for (int i = 0; i < cats; ++i) {
      int c = st.patchCategoryOrdering[i];
      rank[c] = c >= st.firstUserCategory ? i - cats : i;
    }
    patchOrder = st.patchOrdering;
    std::stable_sort(patchOrder.begin(), patchOrder.end(),
                     [&](int a, int b) { return rank[st.patch_list[a].category] < rank[st.patch_list[b].category]; });
    wtOrder.clear();
    for (int id : st.wtOrdering)
      if (st.wt_list[id].category >= st.firstUserWTCategory) wtOrder.push_back(id);
    for (int id : st.wtOrdering)
      if (st.wt_list[id].category < st.firstUserWTCategory) wtOrder.push_back(id);
    libIds.clear();
    patchMpe.assign(st.patch_list.size(), 0);
    for (int id = 0; id < (int)st.patch_list.size(); ++id) {
      std::string rel = libRel(id);
      if (!rel.empty()) libIds[rel] = id;
      patchMpe[id] = mpeFolder(st.patch_category[st.patch_list[id].category].name);
    }
    makePresets();
    makeBrowser();
  }
  int numPatches() { return (int)patchOrder.size(); }
  // The shipped library by file ("patches_factory/Leads/X.fxp"), which is what a project keeps of an untouched patch
  std::unordered_map<std::string, int> libIds;
  int libFind(const std::string &rel) {       // -1: not here, not under a newer name either
    auto it = libIds.find(rel);
    if (it != libIds.end()) return it->second;
    for (auto &r : kPatchRenames)
      if (rel == r[0] && (it = libIds.find(r[1])) != libIds.end()) return it->second;
    return -1;
  }
  // MPC's PRESET menu (VST programs, the "preset" parameter): entry 0 is the PATCH page's own sound; then groups, each a
  // heading (id -1) followed by its patches. A project keeps the entry's number, so the entries and their order are
  // fixed, whatever Surge's own list does (tools/presets.lock).
  struct Preset {
    int id;
    const char *name;
  };
  std::vector<Preset> presets;
  int prog = 0;                         // the entry the sound was loaded from (0: the PATCH page or a restored state)
  void makePresets() {
    presets.clear();
    for (auto &d : kPresets) presets.push_back({d.file[0] ? libFind(d.file) : -1, d.name});
  }
  int presetOf(int id) {
    for (size_t i = 1; i < presets.size(); ++i)
      if (presets[i].id == id) return (int)i;
    return 0;
  }
  int posOf(int id) {                         // the patch's place in the browse list; -1: none
    for (int pos = 0; pos < numPatches(); ++pos)
      if (patchOrder[pos] == id) return pos;
    return -1;
  }
  void selectPreset(int k) {
    if (k < 1 || k >= (int)presets.size() || presets[k].id < 0 || loading) return;   // 0 and the headings do nothing
    int pos = posOf(presets[k].id);
    if (pos < 0) return;
    browse = pos;
    loadBrowsed();
  }
  // MPE Patches Only: the folders called MPE ("LinnStrument MPE/Strings", "Exquis MPE/Keys", "Luna/MPE", "MPE", or one
  // of the user's own)
  std::vector<char> patchMpe;                 // by patch id
  static bool mpeFolder(const std::string &n) {
    for (size_t k = n.find("MPE"); k != std::string::npos; k = n.find("MPE", k + 3)) {
      bool left = k == 0 || !isalnum((unsigned char)n[k - 1]);
      bool right = k + 3 >= n.size() || !isalnum((unsigned char)n[k + 3]);
      if (left && right) return true;
    }
    return false;
  }
  int seekPatch(int pos, int dir) {           // the first patch to show from pos on, in that direction; -1: none
    for (; pos >= 0 && pos < numPatches(); pos += dir)
      if (!mpeOnly || patchMpe[patchOrder[pos]]) return pos;
    return -1;
  }
  void browseTo(int pos) {                    // -1: stay
    if (pos < 0 || pos == browse) return;
    browse = pos;
    browsed();
    bump();
  }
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
  // ---- the BROWSE page ----
  // Three lists: the collections (all patches, the MPE ones, the MPE controllers' own, the user's, the factory's, then the
  // third-party authors), the folders of the chosen one, and the patches in the chosen folder by name. In "All" and "MPE"
  // the folders are the kinds of sound (Basses, Pads ...) over all authors. What is slow is done here, once: choosing a
  // list then only goes over the patches' numbers, as it happens under the audio thread's lock.
  enum { BR_COLL, BR_CAT, BR_PATCH, BR_LISTS };
  enum { COLL_ALL, COLL_MPE };
  struct Collection {
    std::string name;
    std::vector<std::string> cats;            // its folders, in the order shown (entry 0: all of them)
  };
  std::vector<Collection> colls;
  struct Place {                              // where a patch is: its own collection and folder; the folders of its kind
    short coll, cat, all, mpe;
  };
  std::vector<Place> places;                  // by patch id
  std::vector<int> nameOrder;                    // every patch id, by name
  std::vector<int> shown;                     // the third list: patch ids
  int brColl = 0, brCat = 0;
  int brTop[BR_LISTS] = {};                   // each list's first row
  int brSeen = 0;                             // the browse position the lists were last brought to
  static std::string kindOf(const std::string &folder) {      // "Luna/Bass" -> "Basses"
    static const char *const same[][2] = {{"Bass", "Basses"}, {"Ambiances", "Ambiance"}, {"Vox", "Voices"}, {"Vocals", "Voices"}};
    std::string k = folder.substr(folder.rfind('/') + 1);
    for (auto &a : same)
      if (k == a[0]) return a[1];
    return k;
  }
  static bool nameLess(const std::string &a, const std::string &b) {
    int c = strcasecmp(a.c_str(), b.c_str());
    return c ? c < 0 : a < b;
  }
  void makeBrowser() {
    auto &st = synth->storage;
    const int n = (int)st.patch_list.size();
    std::vector<std::string> own(n), folder(n);
    std::vector<std::string> authors;
    for (int id = 0; id < n; ++id) {
      int c = st.patch_list[id].category;
      const std::string &path = st.patch_category[c].name;
      if (c >= st.firstUserCategory) own[id] = "My patches", folder[id] = path;
      else if (c < st.firstThirdPartyCategory) own[id] = "Factory", folder[id] = path;
      else {
        size_t s = path.find('/');
        own[id] = path.substr(0, s);
        folder[id] = s == std::string::npos ? path : path.substr(s + 1);
        if (std::find(authors.begin(), authors.end(), own[id]) == authors.end()) authors.push_back(own[id]);
      }
    }
    std::sort(authors.begin(), authors.end(), nameLess);
    std::stable_partition(authors.begin(), authors.end(), [](const std::string &a) { return mpeFolder(a); });
    colls.clear();
    colls.push_back({"All patches", {}});
    colls.push_back({"MPE patches", {}});
    size_t k = 0;
    for (; k < authors.size() && mpeFolder(authors[k]); ++k) colls.push_back({authors[k], {}});
    colls.push_back({"My patches", {}});
    colls.push_back({"Factory", {}});
    for (; k < authors.size(); ++k) colls.push_back({authors[k], {}});
    std::unordered_map<std::string, int> collOf;
    for (int c = COLL_MPE + 1; c < (int)colls.size(); ++c) collOf[colls[c].name] = c;
    auto put = [&](int c, const std::string &f) { colls[c].cats.push_back(f); };
    for (int id = 0; id < n; ++id) {
      put(collOf[own[id]], folder[id]);
      put(COLL_ALL, kindOf(folder[id]));
      if (patchMpe[id]) put(COLL_MPE, kindOf(folder[id]));
    }
    for (auto &c : colls) {
      std::sort(c.cats.begin(), c.cats.end(), nameLess);
      c.cats.erase(std::unique(c.cats.begin(), c.cats.end()), c.cats.end());
      c.cats.insert(c.cats.begin(), "All folders");
    }
    colls[COLL_ALL].cats[0] = colls[COLL_MPE].cats[0] = "All kinds";
    auto at = [&](int c, const std::string &f) {
      auto &v = colls[c].cats;
      return (short)(std::lower_bound(v.begin() + 1, v.end(), f, nameLess) - v.begin());
    };
    places.resize(n);
    for (int id = 0; id < n; ++id) {
      int c = collOf[own[id]];
      std::string kind = kindOf(folder[id]);
      places[id] = {(short)c, at(c, folder[id]), at(COLL_ALL, kind), patchMpe[id] ? at(COLL_MPE, kind) : (short)-1};
    }
    nameOrder.resize(n);
    for (int id = 0; id < n; ++id) nameOrder[id] = id;
    std::stable_sort(nameOrder.begin(), nameOrder.end(),
                     [&](int a, int b) { return nameLess(st.patch_list[a].name, st.patch_list[b].name); });
    posById.assign(n, -1);
    for (int pos = 0; pos < numPatches(); ++pos) posById[patchOrder[pos]] = pos;
    shown.reserve(n);
    brOpen(clampi(brColl, 0, (int)colls.size() - 1), 0);
  }
  std::vector<int> posById;                   // patch id -> place in the browse list (patchOrder)
  static constexpr int kBr[BR_LISTS] = {8, 8, 16};            // rows (tools/gen_params.py BROWSE_ROWS)
  int brCount(int list) {
    return list == BR_COLL ? (int)colls.size() : list == BR_CAT ? (int)colls[brColl].cats.size() : (int)shown.size();
  }
  bool brHas(int id) {                        // is this patch in the third list?
    const Place &p = places[id];
    int cat = brColl == COLL_ALL ? p.all : brColl == COLL_MPE ? p.mpe : p.coll == brColl ? p.cat : -1;
    return cat >= 0 && (!brCat || cat == brCat);
  }
  void brOpen(int coll, int cat) {            // a collection and a folder of it: the patches in it, from the top
    brColl = coll;
    brCat = clampi(cat, 0, (int)colls[coll].cats.size() - 1);
    shown.clear();
    for (int id : nameOrder)
      if (brHas(id)) shown.push_back(id);
    brTop[BR_PATCH] = 0;
    brTop[BR_CAT] = brCat / kBr[BR_CAT] * kBr[BR_CAT];
    brTop[BR_COLL] = brColl / kBr[BR_COLL] * kBr[BR_COLL];
  }
  int brChosen(int list) {                    // the lit entry; -1: none
    if (list == BR_COLL) return brColl;
    if (list == BR_CAT) return brCat;
    int id = patchAt(browse);
    if (id < 0 || !brHas(id)) return -1;
    return (int)(std::find(shown.begin(), shown.end(), id) - shown.begin());
  }
  bool brLit(int list, int at) {              // the same for one entry, quickly: asked for every row 100 times a second
    if (list != BR_PATCH) return at == brChosen(list);
    return at < (int)shown.size() && shown[at] == patchAt(browse);
  }
  void brFollow() {                           // another patch was chosen elsewhere (PATCH page, a project): show it
    if (brSeen == browse) return;
    brSeen = browse;
    int id = patchAt(browse);
    if (id < 0) return;
    if (!brHas(id)) brOpen(places[id].coll, places[id].cat);
    brTop[BR_PATCH] = brChosen(BR_PATCH) / kBr[BR_PATCH] * kBr[BR_PATCH];
  }
  void brChoose(int list, int at, bool tapped) {
    if (at < 0 || at >= brCount(list)) return;
    if (list == BR_COLL) {
      if (at != brColl) {
        int top = brTop[BR_COLL];
        brOpen(at, 0);
        if (tapped) brTop[BR_COLL] = top;     // the page under the finger stays
      }
    } else if (list == BR_CAT) {
      if (at != brCat) {
        int c = brTop[BR_COLL], top = brTop[BR_CAT];
        brOpen(brColl, at);
        brTop[BR_COLL] = c;
        if (tapped) brTop[BR_CAT] = top;
      }
    } else {
      browse = brSeen = posById[shown[at]];
      brTop[BR_PATCH] = at / kBr[BR_PATCH] * kBr[BR_PATCH];
      browsed();
      if (tapped && autoload) autoloadAt = std::max<uint64_t>(1, frames);        // a tap is a choice made: no waiting for it to settle
    }
    bump();
  }
  // a BROWSE key: which list, and which row (0 on), or one of these
  enum { BR_KNOB = -1, BR_PREV = -2, BR_NEXT = -3, BR_PAGE = -4 };
  static int brKey(int i, int &row) {
    static const int first[BR_LISTS] = {P_BR_COLL_PREV, P_BR_CAT_PREV, P_BR_PATCH_PREV};
    if (i >= P_BR_COLL && i <= P_BR_PATCH) return row = BR_KNOB, i - P_BR_COLL;
    for (int l = 0; l < BR_LISTS; ++l) {
      int k = i - first[l];
      if (k < 0 || k >= 3 + kBr[l]) continue;
      row = k == 0 ? (int)BR_PREV : k == 1 ? (int)BR_NEXT : k == 2 ? (int)BR_PAGE : k - 3;
      return l;
    }
    return -1;
  }
  // One click of the MPC's wheel, or of a Q-Link: the next entry, or the one before. When the list has been turned to
  // another page than the chosen entry's (or has none chosen), it goes on from the page in view.
  void brStep(int list, int dir) {
    brFollow();
    const int n = brCount(list), top = brTop[list], end = std::min(top + kBr[list], n) - 1, was = brChosen(list);
    if (end < top) return;                    // an empty list
    int at = was >= top && was <= end ? clampi(was + dir, 0, n - 1) : dir > 0 ? top : end;
    if (at != was) brChoose(list, at, false);
  }
  void brSet(int list, int row, float v) {
    brFollow();
    if (row == BR_KNOB) {
      brChoose(list, clampi((int)lroundf(v), 0, std::max(0, brCount(list) - 1)), false);
    } else if (row >= 0) {
      // a tap turns the row's switch: on, or off on the row that is lit, which the wrapper lights again. On a patch that is
      // a way to load it (again). A host that repeats a value sends what the row has.
      int at = brTop[list] + row;
      bool lit = brLit(list, at);
      if ((v >= 0.5f) != lit) brChoose(list, at, true);
    }
  }
  void brTurn(int list, int dir) {            // a page on or back
    brFollow();
    int to = brTop[list] + dir * kBr[list];
    if (to < 0 || to >= brCount(list)) return;
    brTop[list] = to;
    bump();
  }
  int brGet(int list, int row, bool on, bool disp, char *buf, int len) {
    brFollow();
    const int n = brCount(list);
    if (on) return snprintf(buf, len, "%d", brLit(list, brTop[list] + row) ? 1 : 0);
    const int at = row >= 0 ? brTop[list] + row : row == BR_KNOB ? brChosen(list) : 0;
    if (row == BR_PAGE) {
      int pages = std::max(1, (n + kBr[list] - 1) / kBr[list]), page = brTop[list] / kBr[list] + 1;
      if (list != BR_PATCH) return snprintf(buf, len, "%d / %d", page, pages);
      return snprintf(buf, len, "%d patch%s    page %d / %d", n, n == 1 ? "" : "es", page, pages);
    }
    if (row == BR_PREV || row == BR_NEXT) return snprintf(buf, len, "0");
    if (row == BR_KNOB && !disp) {              // the chosen entry, or where a step goes on from (brStep)
      int top = brTop[list];
      return snprintf(buf, len, "%d", at >= top && at < top + kBr[list] ? at : top);
    }
    if (at < 0 || at >= n) return put(buf, len, row == BR_KNOB ? "-" : row == 0 ? "(no patches yet)" : " ");
    return put(buf, len, list == BR_COLL ? colls[at].name : list == BR_CAT ? colls[brColl].cats[at]
                                                                          : synth->storage.patch_list[shown[at]].name);
  }

  void loadBrowsed() {
    int id = patchAt(browse);
    if (id < 0 || loading) return;
    prog = presetOf(id);
    touched();
    lateOffs.clear();
    if (!holdNotes) clearHeld();                // the load stops every voice
    // a patch made for MPE switches MPE on, as a preset of the MPC's own MPE synths brings its setting: unless locked
    if (patchMpe[id] && !mpeLock) setMpe(true, mpeZone, mpeChannels);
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
      if (holdNotes) {                          // Surge's own way to load a patch at once, held notes included
        synth->storage.retriggerHeldNotesOnPatchChange = true;
        synth->patchid_queue = loadId;
        synth->processAudioThreadOpsWhenAudioEngineUnavailable(true);
      } else {
        synth->stopSound();
        synth->loadPatch(loadId);
      }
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
    for (auto &o : lateOffs) track(0x80, o.first, o.second, 0), synth->releaseNote(o.first, o.second, 0);
    lateOffs.clear();
    libId = libRel(loadId).empty() ? -1 : loadId;      // a library patch, as loaded: a save can refer to its file
    libHash = paramHash();
  }
  void stepCategory(int dir) {
    int n = numPatches();
    if (n <= 0) return;
    auto cat = [&](int pos) { return synth->storage.patch_list[patchAt(pos)].category; };
    int cur = cat(browse), pos = browse;
    if (dir > 0) {
      while (pos < n - 1 && cat(pos) == cur) ++pos;
      pos = seekPatch(pos, 1);
    } else {
      while (pos > 0 && cat(pos) == cur) --pos;                  // into the category before
      pos = seekPatch(pos, -1);
      while (pos > 0 && cat(pos - 1) == cat(pos)) --pos;         // its first patch
    }
    browseTo(pos);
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
    brSeen = -1;                               // the BROWSE page's lists are new: show the patch in them
    bump();
  }

  int removedFx = 0;                    // FX slots the last load turned off (removed types; the offline test counts them)

  void afterPatchLoad() {
    loading = false;
    // removed FX types: their slots off
    removedFx = 0;
    touched();
    for (int s = 0; s < n_fx_slots; ++s) {
      int t = patch().fx[s].type.val.i;
      for (int r : kRemovedFx)
        if (t == r) setInt(&patch().fx[s].type, fxt_off), ++removedFx;
    }
    modSlot = 0;
    learn = false;
    for (int &k : fxPre) k = -1;        // which of Surge's FX and LFO presets a patch started from is not known
    for (auto &sc : lfoPre)
      for (int &k : sc) k = -1;
    applyMpe();                         // the MPE settings are the instance's, not the patch's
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
    int id = o[clampi(pos, 0, (int)o.size() - 1)];
    wtError.clear();
    for (auto it = wtJobs.begin(); it != wtJobs.end();)          // a script still being worked out is out of date now
      it = it->scene == scene() && it->osc == osc ? wtJobs.erase(it) : it + 1;
    if (synth->storage.wt_list[id].path.extension() == ".wtscript") wtScript(id);
    else oscData().wt.queue_id = id;
    bump();
  }
  // Scripted wavetables (.wtscript, Surge 1.4): a Lua script that computes the table, which takes a while. Surge leaves
  // them to its desktop editor, which hands them to a generator thread of the engine; so does this. The generator builds
  // a table of its own (written straight into the oscillator, as the editor has it, it could free what the audio is
  // reading), and render() copies it into the oscillator between two blocks.
  struct WtJob {
    std::future<Surge::WavetableScript::WtGenJobResponse> done;
    int scene, osc, id;
    uint64_t token;                       // Surge's: changes when something else replaces the oscillator's table
  };
  std::vector<WtJob> wtJobs;
  std::string wtError;                    // why the last script made no table
  // The generator's thread starts with its first job, and a thread takes over its starter's priority, which may be the
  // audio's. So the job is handed over from a thread of ordinary priority.
  static void ordinaryPriority(std::function<void()> f) {
    pthread_attr_t at;
    pthread_attr_init(&at);
    sched_param sp{};
    pthread_attr_setinheritsched(&at, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&at, SCHED_OTHER);
    pthread_attr_setschedparam(&at, &sp);
    pthread_t t;
    auto body = [](void *a) -> void * {
      (*(std::function<void()> *)a)();
      return nullptr;
    };
    if (pthread_create(&t, &at, body, &f) == 0) pthread_join(t, nullptr);
    else f();
    pthread_attr_destroy(&at);
  }
  void wtScript(int id) {
    namespace WS = Surge::WavetableScript;
    auto &st = synth->storage;
    auto &od = oscData();
    if (!WS::LuaWTEvaluator::loadWtscriptMetadata(st.wt_list[id].path, &st, &od, &wtError)) {
      sxxl::Diag::get().log("wavetable script %s: %s", st.wt_list[id].name.c_str(), wtError.c_str());
      return;
    }
    {   // another table still on its way to this oscillator is out of date too
      std::lock_guard<std::mutex> g(st.waveTableDataMutex);
      st.wtGenPublishToken[scene() * n_oscs + osc]++;
    }
    od.wt.queue_id = -1;
    od.wt.queue_filename = "";
    auto req = WS::makeLiveGenerateRequest(&st, scene(), osc);
    WtJob job{{}, scene(), osc, id, req.publishToken};
    req.generateTarget = nullptr;                                // a table of its own (above)
    req.supersedable = true;
    ordinaryPriority([&] { job.done = st.wtGenService->submit(std::move(req)); });
    od.wt.current_id = id;
    od.wavetable_display_name = st.wt_list[id].name;
    wtJobs.push_back(std::move(job));
  }
  bool wtBusy() {
    for (auto &j : wtJobs)
      if (j.scene == scene() && j.osc == osc) return true;
    return false;
  }
  void pollWtJobs() {                      // the audio thread, between two blocks
    for (auto it = wtJobs.begin(); it != wtJobs.end();) {
      if (it->done.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        ++it;
        continue;
      }
      auto r = it->done.get();
      auto &st = synth->storage;
      auto &od = patch().scene[it->scene].osc[it->osc];
      std::lock_guard<std::mutex> g(st.waveTableDataMutex);
      if (st.wtGenPublishToken[it->scene * n_oscs + it->osc] == it->token) {
        if (r.ok && r.exportOut) {
          od.wt.Copy(r.exportOut.get());
          od.wt.current_id = it->id;
          od.wt.refresh_display = true;
          touched();
        } else {
          wtError = r.error;
          sxxl::Diag::get().log("wavetable script: %s", r.error.c_str());
        }
        bump();
      }
      it = wtJobs.erase(it);
    }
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

  // ---- OPTIONS: a control's right-click menu in Surge's desktop editor (SurgeGUIEditorValueCallbacks.cpp) ----
  // for one control at a time, optParam: the last one moved, or the next with < >. Up to four switches, whose names
  // depend on the control's type, and a list of modes (Surge's "deform type").
  enum { OPT_SYNC, OPT_RANGE, OPT_ABS, OPT_ON, OPT_KINDS };
  Parameter *optParam = nullptr;
  std::vector<int> selfChanged;           // parameters for the wrapper to read again (mpc_engine_changed)

  // The switch's name and state for this control; set 0 / 1 changes it. False: the control has no such option.
  bool optSwitch(Parameter *p, int kind, std::string *name = nullptr, bool *on = nullptr, int set = -1) {
    if (!p || p->ctrltype == ct_none) return false;
    const bool porta = p->has_portaoptions();
    bool *flag = nullptr;
    bool inverted = false;                // "Enabled" shows what Surge keeps as "deactivated"
    std::string t;
    switch (kind) {
      case OPT_SYNC:
        if (!p->can_temposync()) return false;
        flag = &p->temposync, t = "Tempo Sync";
        break;
      case OPT_RANGE:
        if (porta) {
          flag = &p->porta_constrate, t = "Constant Rate";
          break;
        }
        if (!p->can_extend_range() || (p->ctrltype == ct_fmratio && p->absolute)) return false;
        flag = &p->extend_range, t = "Extend Range";
        switch (p->ctrltype) {
          case ct_reson_res_extendable: t = "Modulation Into Self-Oscillation"; break;
          case ct_freq_audible_with_tunability:
          case ct_freq_audible_very_low_minval:
            if (synth->storage.tuningApplicationMode != SurgeStorage::RETUNE_ALL) return false;
            t = "Apply Tuning To Cutoff";
            break;
          case ct_pitch_extendable_very_low_minval: t = "Absolute"; break;
          case ct_percent_oscdrift: t = "Random Initial Drift Phase"; break;
          case ct_twist_aux_mix: t = "Pan Main And Aux"; break;
          case ct_countedset_percent_extendable:
          case ct_countedset_percent_extendable_wtdeform: t = "Continuous Morph"; break;
          case ct_lfophaseshuffle: {
            int l = p->ctrlgroup_entry - ms_lfo1;
            if (p->scene < 1 || l < 0 || l >= n_lfos || patch().scene[p->scene - 1].lfo[l].shape.val.i != lt_stepseq)
              return false;
            break;
          }
          default: break;
        }
        break;
      case OPT_ABS:
        if (porta) {
          flag = &p->porta_gliss, t = "Glissando";
          break;
        }
        if (!p->can_be_absolute()) return false;
        flag = &p->absolute, t = "Absolute";
        break;
      case OPT_ON: {
        if (porta) {
          flag = &p->porta_retrigger, t = "Retrigger At Scale Degrees";
          break;
        }
        Parameter *q = p->get_primary_deactivation_driver();       // some controls share another one's switch
        if (!q && !p->can_deactivate()) return false;
        if (!q) q = p;
        flag = &q->deactivated;
        if (q->ctrltype == ct_envtime_linkable_delay) t = "Link To Left Channel";
        else if (q->ctrltype == ct_amplitude_clipper) t = std::string("Mute Scene ") + (char)('A' + clampi(p->scene - 1, 0, 1));
        else t = "Enabled", inverted = true;
        break;
      }
      default: return false;
    }
    if (set >= 0) {
      bool v = (set != 0) != inverted;
      if (flag == &p->extend_range) p->set_extend_range(v);
      else *flag = v;
      if (kind == OPT_SYNC && v) p->bound_value();                 // onto the nearest note value
      if (kind == OPT_ABS && p->ctrltype == ct_fmratio) {          // the control is called after what it means
        std::string nm = p->get_name();
        if (nm.size() > 1) p->set_name((std::string("M") + nm[1] + (v ? " Frequency" : " Ratio")).c_str());
      }
      patch().isDirty = true;
    }
    if (name) *name = t;
    if (on) *on = *flag != inverted;
    return true;
  }

  struct Modes {
    const char *title = "";
    std::vector<std::pair<int, std::string>> list;                 // the bits, and what Surge calls them
    int mask = ~0;                                                 // the bits this list is about
  };
  bool optModes(Parameter *p, Modes &m) {
    if (!p || p->ctrltype == ct_none) return false;
    auto &L = m.list;
    if (p->has_portaoptions()) {
      m.title = "CURVE";
      L = {{-1, "Logarithmic"}, {0, "Linear"}, {1, "Exponential"}};
      return true;
    }
    if (!p->has_deformoptions()) return false;
    switch (p->ctrltype) {
      case ct_syncpitch_deformable: m.title = "MODE", L = {{0, "Normal"}, {1, "Economy Mode"}}; break;
      case ct_freq_hpf:
        m.title = "SLOPE";
        for (int i = 0; i < SurgeSynthesizer::n_hpBQ; ++i) L.push_back({i, std::to_string(12 * (i + 1)) + " dB/oct"});
        break;
      case ct_lfodeform: {
        int l = p->ctrlgroup_entry - ms_lfo1;
        if (p->scene < 1 || l < 0 || l >= n_lfos) return false;
        int shape = clampi(patch().scene[p->scene - 1].lfo[l].shape.val.i, 0, n_lfo_types - 1);
        m.title = "DEFORM";
        for (int i = 0; i < lt_num_deforms[shape]; ++i) L.push_back({i, "Type " + std::to_string(i + 1)});
        break;
      }
      case ct_lfotrigmode:                                         // voice LFOs start with every note anyway
        if (p->ctrlgroup_entry < ms_slfo1 || p->ctrlgroup_entry > ms_slfo6) return false;
        m.title = "SCENE LFO", L = {{lrm_first_note_only, "First Note Only"}, {lrm_every_new_note, "Retrigger On New Note"}};
        break;
      case ct_alias_mask: m.title = "RAMP", L = {{0, "Masked Above Threshold"}, {1, "Not Masked Above Threshold"}}; break;
      case ct_tape_drive: m.title = "PRECISION", L = {{0, "Normal"}, {1, "Medium"}, {2, "High"}, {3, "Very High"}}; break;
      case ct_envtime_delay_line_mode:
      case ct_envtime_linkable_delay: m.title = "DELAY LINE", L = {{1, "Clean"}, {0, "Tape"}}; break;
      case ct_dly_fb_clippingmodes:
        m.title = "LIMITING";
        L = {{0, "Disabled (DANGER!)"}, {1, "Soft Clip (cubic)"}, {2, "Soft Clip (tanh)"}, {3, "Hard Clip at 0 dBFS"},
             {4, "Hard Clip at +18 dBFS"}};
        break;
      case ct_percent_with_string_deform_hook: {
        typedef StringOscillator S;
        m.title = "OVERSAMPLING, INTERPOLATION";
        m.mask = S::os_all | S::interp_all;
        const std::pair<int, const char *> over[] = {{S::os_onex, "1x, "}, {S::os_twox, "2x, "}},
                                           inter[] = {{S::interp_zoh, "Zero Order Hold"}, {S::interp_lin, "Linear"},
                                                      {S::interp_sinc, "Sinc"}};
        for (auto &o : over)
          for (auto &q : inter) L.push_back({o.first | q.first, std::string(o.second) + q.second});
        break;
      }
      case ct_percent_bipolar_with_string_filter_hook: {
        typedef StringOscillator S;
        m.title = "STIFFNESS FILTER";
        m.mask = S::filter_all;
        L = {{S::filter_fixed, "Static"}, {S::filter_keytrack, "Keytracked"},
             {S::filter_compensate, "Keytracked, Pitch Compensated"}};
        break;
      }
      case ct_noise_color: {                                       // bit 0: channels (heard in the Wide config only), bit 1: type
        m.title = "NOISE GENERATOR";
        bool wide = p->scene > 0 && patch().scene[p->scene - 1].filterblock_configuration.val.i == fc_wide;
        const int tilt = TILT << 1;
        if (wide) L = {{STEREO, "Stereo, Legacy"}, {MONO, "Mono, Legacy"}, {STEREO | tilt, "Stereo, Tilt Filter"},
                       {MONO | tilt, "Mono, Tilt Filter"}};
        else m.mask = tilt, L = {{0, "Legacy (before 1.4)"}, {tilt, "Tilt Filter"}};
        break;
      }
      case ct_amplitude_ringmod:
        m.title = "COMBINATOR MODE";
        for (int i = 0; i < n_cxm_modes; ++i)
          L.push_back({i, (i <= cxm_cxor43_0 ? "" : i < cxm_cxor93_0 ? "4 Gradients: " : "9 Gradients: ") +
                              std::string(combinator_mode_names[i])});
        break;
      case ct_bonsai_bass_boost: m.title = "ROUTING", L = {{1, "Mono"}, {0, "Stereo"}}; break;
      case ct_osccount_or_playcount:
        if (!Surge::Oscillator::wavetableIsSample(p)) return false;
        m.title = "MODE", L = {{0, "Unison Voices"}, {1, "Sample Loop Count"}};
        break;
      case ct_osc_feedback_negative: m.title = "FEEDBACK TYPE", L = {{0, "Surge"}, {1, "Vintage FM"}}; break;
      case ct_envtime_deformable: m.title = "RELEASE", L = {{0, "Normal"}, {1, "Freeze At Sustain Level"}}; break;
      case ct_countedset_percent_extendable_wtdeform: m.title = "MORPH", L = {{0, "Legacy (before 1.4)"}, {1, "Surge 1.4"}}; break;
      case ct_modern_trimix: {                                     // the Modern oscillator's third wave, and its sub-oscillator
        typedef ModernOscillator M;
        m.title = "WAVE, SUB-OSCILLATOR";
        const int sub = M::mo_subone, noSync = M::mo_subskipsync, two = M::mo_subdowntwo;
        const std::pair<int, const char *> wave[] = {{M::momt_triangle, "Triangle"}, {M::momt_square, "Square"},
                                                     {M::momt_sine, "Sine"}},
                                           subs[] = {{0, ""}, {sub, ", Sub"}, {sub | two, ", Sub -2 Oct"},
                                                     {sub | noSync, ", Sub No Sync"},
                                                     {sub | two | noSync, ", Sub -2 Oct No Sync"}};
        for (auto &w : wave)
          for (auto &q : subs) L.push_back({w.first | q.first, std::string(w.second) + q.second});
        break;
      }
      default: return false;
    }
    return L.size() > 1;
  }
  // a delay's two times are linked by the right one's switch: they then share the left one's mode
  void delayPair(Parameter *p, Parameter *&owner, Parameter *&mirror) {
    owner = p, mirror = nullptr;
    auto &all = patch().param_ptr;
    if (p->ctrltype == ct_envtime_linkable_delay && p->deactivated && p->id > 0 &&
        all[p->id - 1]->ctrltype == ct_envtime_delay_line_mode)
      owner = all[p->id - 1], mirror = p;
    else if (p->ctrltype == ct_envtime_delay_line_mode && p->id + 1 < (int)all.size() &&
             all[p->id + 1]->ctrltype == ct_envtime_linkable_delay && all[p->id + 1]->deactivated)
      mirror = all[p->id + 1];
  }
  int optModeAt(Parameter *p, const Modes &m) {                    // the mode it has, as a place in the list
    Parameter *owner, *mirror;
    delayPair(p, owner, mirror);
    int v = p->has_portaoptions() ? p->porta_curve : (owner->deform_type & m.mask);
    for (size_t i = 0; i < m.list.size(); ++i)
      if (m.list[i].first == v) return (int)i;
    return 0;
  }
  void optSetMode(int at) {
    Modes m;
    if (!optModes(optParam, m)) return;
    int v = m.list[clampi(at, 0, (int)m.list.size() - 1)].first;
    if (optParam->has_portaoptions()) {
      optParam->porta_curve = v;
    } else {
      Parameter *owner, *mirror;
      delayPair(optParam, owner, mirror);
      for (Parameter *p : {owner, mirror})
        if (p) p->deform_type = m.mask == ~0 ? v : ((p->deform_type & ~m.mask) | v);
    }
    patch().isDirty = true;
    bump();
  }
  bool hasOptions(Parameter *p) {
    for (int k = 0; k < OPT_KINDS; ++k)
      if (optSwitch(p, k)) return true;
    Modes m;
    return optModes(p, m);
  }
  void optPick(Parameter *p) {
    if (p == optParam) return;
    optParam = p;
    for (int i : {P_OPT_SYNC, P_OPT_RANGE, P_OPT_ABS, P_OPT_ON, P_OPT_MODE}) selfChanged.push_back(i);
  }
  void optStep(int dir) {                                          // among the controls the pages show now
    std::vector<Parameter *> all;
    for (auto &k : kKeys) {
      if (k.bind == B_ENGINE) continue;
      Parameter *p = resolve(k);
      if (p && std::find(all.begin(), all.end(), p) == all.end() && hasOptions(p)) all.push_back(p);
    }
    if (all.empty()) return;
    auto it = std::find(all.begin(), all.end(), optParam);
    int n = (int)all.size(), at = it == all.end() ? (dir > 0 ? -1 : 0) : (int)(it - all.begin());
    optPick(all[((at + dir) % n + n) % n]);
    bump();
  }

  // ---- Surge's own presets for an FX slot and for an LFO ----
  int fxPre[n_fx_slots];                  // the last one taken, a place in the list for the slot's FX type (-1: none)
  int fxPreType[n_fx_slots] = {};         // which type that was: another type starts its own list from the top
  int fxPreAt(int s) { return fxPreType[s] == patch().fx[s].type.val.i ? fxPre[s] : -1; }
  int lfoPre[n_scenes][n_lfos];           // the same, a place in lfoPresets
  struct LfoPreset {
    std::string folder, name;
    fs::path path;
  };
  std::vector<LfoPreset> lfoPresets;      // read when first asked for: Surge's, then the user's

  void fxPresetStep(int dir) {
    int s = fxSlot();
    auto list = synth->storage.fxUserPreset->getPresetsForSingleType(patch().fx[s].type.val.i);
    if (list.empty()) return;
    int at = fxPreAt(s), k = at < 0 ? (dir > 0 ? 0 : (int)list.size() - 1) : clampi(at + dir, 0, (int)list.size() - 1);
    if (k == at) return;
    fxPre[s] = k;
    fxPreType[s] = patch().fx[s].type.val.i;
    synth->storage.fxUserPreset->loadPresetOnto(list[k], &synth->storage, &synth->fxsync[s]);
    synth->fx_reload[s] = true;           // Surge takes it from fxsync with the next block
    synth->load_fx_needed = true;
    patch().isDirty = true;
    bump();
  }
  std::string fxPresetName() {
    int s = fxSlot(), type = patch().fx[s].type.val.i;
    if (type == fxt_off) return "-";
    auto list = synth->storage.fxUserPreset->getPresetsForSingleType(type);
    int at = fxPreAt(s);
    if (at >= 0 && at < (int)list.size()) return list[at].name;
    return list.empty() ? "No presets" : std::to_string(list.size()) + " presets";
  }
  void lfoPresetStep(int dir, bool folder) {
    namespace SS = Surge::Storage;
    auto &st = synth->storage;
    if (lfoPresets.empty())
      for (auto mode : {SS::ModulatorPreset::PresetScanMode::FactoryOnly, SS::ModulatorPreset::PresetScanMode::UserOnly})
        for (auto &c : st.modulatorPreset->getPresets(&st, mode))
          for (auto &q : c.presets) lfoPresets.push_back({c.path, q.name, q.path});
    int n = (int)lfoPresets.size(), &at = lfoPre[scene()][lfoIndex()];
    if (!n) return;
    int k = at < 0 ? (dir > 0 ? 0 : n - 1) : clampi(at + dir, 0, n - 1);
    if (folder && at >= 0) {
      auto dirOf = [&](int i) -> const std::string & { return lfoPresets[i].folder; };
      k = at;
      if (dir > 0) {
        while (k < n - 1 && dirOf(k) == dirOf(at)) ++k;
      } else {
        while (k > 0 && dirOf(k) == dirOf(at)) --k;
        while (k > 0 && dirOf(k - 1) == dirOf(k)) --k;
      }
    }
    if (k == at) return;
    at = k;
    st.modulatorPreset->loadPresetFrom(lfoPresets[k].path, &st, scene(), lfoIndex());
    // as Surge's editor: a formula finds none of what the one before kept (its "Euclidean Rhythm" fails on it). The one
    // before may then fail in a note that still sounds, and Surge never runs a script again that failed: so forget that
    if (patch().scene[scene()].lfo[lfoIndex()].shape.val.i == lt_formula) {
      Surge::Formula::requestSharedDataWipe(&st);
      st.formulaGlobalData->knownBadFunctions.clear();
    }
    patch().isDirty = true;
    bump();
  }
  std::string lfoPresetName() {
    int at = lfoPre[scene()][lfoIndex()];
    if (at < 0 || at >= (int)lfoPresets.size()) return "-";
    return lfoPresets[at].folder + ": " + lfoPresets[at].name;
  }

  // ---- triggers ----
  static bool isTrigger(int i) {
    switch (i) {
      case P_WT_PREV: case P_WT_NEXT: case P_WT_CAT_PREV: case P_WT_CAT_NEXT: case P_WT_RESCAN:
      case P_PATCH_PREV: case P_PATCH_NEXT: case P_CAT_PREV: case P_CAT_NEXT: case P_PATCH_LOAD: case P_PATCH_SAVE:
      case P_PANIC: case P_MOD_LEARN: case P_MOD_CLEAR:
      case P_FXPRE_PREV: case P_FXPRE_NEXT: case P_LFOPRE_PREV: case P_LFOPRE_NEXT: case P_LFOPRE_CAT_PREV:
      case P_LFOPRE_CAT_NEXT: case P_OPT_PREV: case P_OPT_NEXT: case P_OPT_MODE_PREV: case P_OPT_MODE_NEXT:
      case P_BR_COLL_PREV: case P_BR_COLL_NEXT: case P_BR_CAT_PREV: case P_BR_CAT_NEXT: case P_BR_PATCH_PREV:
      case P_BR_PATCH_NEXT:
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
      case P_PATCH_PREV: browseTo(seekPatch(browse - 1, -1)); break;
      case P_PATCH_NEXT: browseTo(seekPatch(browse + 1, 1)); break;
      case P_CAT_PREV: stepCategory(-1); break;
      case P_CAT_NEXT: stepCategory(1); break;
      case P_PATCH_LOAD: loadBrowsed(); break;
      case P_PATCH_SAVE: savePatch(); break;
      case P_PANIC:                    // every note off; and the track's own MIDI counts again (the port has to earn it back)
        synth->allNotesOff();
        clearHeld();
        portSeen = false;
        portMask = trackMask = 0;
        bump();
        break;
      case P_FXPRE_PREV: fxPresetStep(-1); break;
      case P_FXPRE_NEXT: fxPresetStep(1); break;
      case P_LFOPRE_PREV: lfoPresetStep(-1, false); break;
      case P_LFOPRE_NEXT: lfoPresetStep(1, false); break;
      case P_LFOPRE_CAT_PREV: lfoPresetStep(-1, true); break;
      case P_LFOPRE_CAT_NEXT: lfoPresetStep(1, true); break;
      case P_OPT_PREV: optStep(-1); break;
      case P_OPT_NEXT: optStep(1); break;
      case P_OPT_MODE_PREV:
      case P_OPT_MODE_NEXT: {
        Modes m;
        if (optModes(optParam, m)) optSetMode(optModeAt(optParam, m) + (i == P_OPT_MODE_NEXT ? 1 : -1));
        break;
      }
      case P_BR_COLL_PREV: brTurn(BR_COLL, -1); break;
      case P_BR_COLL_NEXT: brTurn(BR_COLL, 1); break;
      case P_BR_CAT_PREV: brTurn(BR_CAT, -1); break;
      case P_BR_CAT_NEXT: brTurn(BR_CAT, 1); break;
      case P_BR_PATCH_PREV: brTurn(BR_PATCH, -1); break;
      case P_BR_PATCH_NEXT: brTurn(BR_PATCH, 1); break;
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

  static int optionOf(const KeyDef &k, Parameter *p, bool &listed) {     // the option that stands for Surge's value
    for (int j = k.nvals - 1; j >= 0; --j)
      if (k.vals[j] == p->val.i) return listed = true, j;
    return listed = false, 0;
  }
  static int rangeOf(const KeyDef &k, Parameter *p) { return clampi(p->val.i, (int)k.lo, (int)k.hi); }

  // ---- set ----
  void set(const char *key, const char *val) {
    if (!strcmp(key, "state")) {
      finishLoad(true);
      sxxl::Diag::get().log("state: restoring %d bytes", (int)strlen(val));
      setState(val);
      sxxl::Diag::get().log("state: restored (%s)", loadedName.c_str());
      return;
    }
    if (!strcmp(key, "test_snap")) {             // the offline test only: remember every parameter value
      dbgSnap.clear();
      for (auto *p : patch().param_ptr) {
        uint32_t u;
        memcpy(&u, &p->val, sizeof u);
        dbgSnap.push_back(u);
        dbgSnap.push_back((uint32_t)p->temposync | (uint32_t)p->absolute << 1 | (uint32_t)p->deactivated << 2 |
                          (uint32_t)p->extend_range << 3 | (uint32_t)p->deform_type << 8);
      }
      return;
    }
    if (!strcmp(key, "host_mains")) {           // the wrapper: effMainsChanged / effStartProcess / effStopProcess
      hostMains(val);
      return;
    }
    if (!strcmp(key, "test_crash") && getenv("SXXL_TEST_CRASH")) {   // the offline test of the crash log only
      volatile int *z = nullptr;
      *z = 1;
    }
    const bool mpeKey = !strncmp(key, "mpe", 3), brKeys = !strncmp(key, "br_", 3);
    finishLoad(false);
    if (loading && !mpeKey && !brKeys) return;            // the load owns the synth (a Q-Link moved meanwhile is dropped)
    {   // everything but these can change the patch (the state's patch part must then be built again)
      static const char *const kUiOnly[] = {"osc_sel", "lfo_sel", "fx_sel", "mod_slot", "patch", "patch_prev",
                                            "patch_next", "cat_prev", "cat_next", "autoload", "hold_notes", "opt_prev",
                                            "opt_next", "preset", "panic", "display_rev"};
      bool ui = mpeKey || brKeys;                // (the BROWSE page only chooses; the load that follows says so itself)
      for (const char *u : kUiOnly) ui = ui || !strcmp(key, u);
      if (!ui) touched();
    }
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
      if (p != optParam && hasOptions(p)) optPick(p);
      // The lists of 0.1.0 (f1_type, f1_subtype, fx_type ...) cannot show what Surge 1.4 added, and then read as some
      // other value; the host sending that same value back must not change the sound.
      switch (k.bind) {
        case B_CONT: synth->setParameter01(synth->idForParameter(p), clampf(v, 0.f, 1.f), false, false); break;
        case B_INT: {
          int idx = clampi((int)lroundf(v), 0, k.nvals - 1);
          bool listed;
          if (optionOf(k, p, listed) == idx && !listed) break;
          setInt(p, k.vals[idx]);
          break;
        }
        case B_BOOL: setInt(p, v >= 0.5f); break;
        case B_INTR:
          if ((int)lroundf(v) != rangeOf(k, p)) setInt(p, (int)lroundf(v));
          break;
        default: break;
      }
      if (k.bind != B_CONT) bump();     // types, modes and the scene change what the pages show
      return;
    }
    int row, list = brKey(i, row);
    if (list >= 0 && row == BR_KNOB && (!strcmp(val, "+") || !strcmp(val, "-"))) return brStep(list, *val == '+' ? 1 : -1);
    if (list >= 0 && row != BR_PREV && row != BR_NEXT) return brSet(list, row, v);
    switch (i) {
      case P_OSC_SEL: osc = clampi((int)lroundf(v), 0, n_oscs - 1); bump(); break;
      case P_LFO_SEL: lfo = clampi((int)lroundf(v), 0, 5); bump(); break;
      case P_FX_SEL: fxPos = clampi((int)lroundf(v), 0, n_fx_slots - 1); bump(); break;
      case P_WT: wtSelectPos((int)lroundf(v)); break;
      case P_PATCH: {
        int to = clampi((int)lroundf(v), 0, std::max(0, numPatches() - 1)), dir = to < browse ? -1 : 1;
        int pos = seekPatch(to, dir);                    // (MPE Patches Only: on to the next one that way, else back)
        browseTo(pos >= 0 ? pos : seekPatch(to, -dir));
        break;
      }
      case P_AUTOLOAD: autoload = v >= 0.5f; if (!autoload) autoloadAt = 0; bump(); break;
      case P_MPE: setMpe(v >= 0.5f, mpeZone, mpeChannels); break;
      case P_MPE_BEND:
        mpeBend = clampi((int)lroundf(v), 1, 96);
        if (!loading) applyMpe();
        break;
      case P_MPE_ZONE: setMpe(mpe, v >= 0.5f, mpeChannels); break;
      case P_MPE_CHANNELS: setMpe(mpe, mpeZone, clampi((int)lroundf(v), 1, 15)); break;
      case P_MPE_LOCK: mpeLock = v >= 0.5f; bump(); break;
      case P_MPE_PERF_LOCK: mpePerfLock = v >= 0.5f; bump(); break;
      case P_MPE_PRESS_ON: mpePress = v >= 0.5f; bump(); break;
      case P_MPE_SLIDE_ON:
        mpeSlide = v >= 0.5f;
        if (!mpeSlide && !loading) restSlide();
        bump();
        break;
      case P_MPE_TIMBRE:
        mpeUni = v >= 0.5f;
        if (!loading) restSlide(), applyMpe();
        bump();
        break;
      case P_MPE_ONLY: mpeOnly = v >= 0.5f; bump(); break;
      case P_HOLD_NOTES: holdNotes = v >= 0.5f; bump(); break;
      case P_OPT_SYNC: optSwitch(optParam, OPT_SYNC, nullptr, nullptr, v >= 0.5f); bump(); break;
      case P_OPT_RANGE: optSwitch(optParam, OPT_RANGE, nullptr, nullptr, v >= 0.5f); bump(); break;
      case P_OPT_ABS: optSwitch(optParam, OPT_ABS, nullptr, nullptr, v >= 0.5f); bump(); break;
      case P_OPT_ON: optSwitch(optParam, OPT_ON, nullptr, nullptr, v >= 0.5f); bump(); break;
      case P_OPT_MODE: optSetMode((int)lroundf(v) - 1); break;
      case P_PRESET: selectPreset((int)lroundf(v)); break;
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
        } else if (isTrigger(i) && fires(i, v)) {
          action(i);
        }
        break;
    }
  }

  // ---- get ----
  // Tri-pole's subtypes, "High -> Low -> High, Second", as "H-L-H 2nd", to fit beside the knob
  static std::string shortSubtype(std::string t) {
    if (t.find(" -> ") == std::string::npos) return t;
    const char *words[][2] = {{" -> ", "-"}, {"High", "H"}, {"Low", "L"}, {", First", " 1st"}, {", Second", " 2nd"}, {", Third", " 3rd"}};
    for (auto &w : words)
      for (size_t k; (k = t.find(w[0])) != std::string::npos;) t.replace(k, strlen(w[0]), w[1]);
    return t;
  }
  int put(char *buf, int len, const std::string &s) { return snprintf(buf, len, "%s", s.c_str()) > 0 ? (int)strlen(buf) : 1; }

  int get(const char *key, char *buf, int len) {
    if (len <= 0) return 0;
    buf[0] = 0;
    if (!strcmp(key, "display_rev")) return snprintf(buf, len, "%u", rev);
    if (!strcmp(key, "state")) return getState(buf, len);
    if (!strncmp(key, "preset", 6)) {           // MPC's PRESET menu: answered at once, also while a patch loads
      if (!key[6]) return snprintf(buf, len, "%d", prog);
      if (key[6] == ':') {
        int k = atoi(key + 7);
        return k >= 0 && k < (int)presets.size() ? put(buf, len, presets[k].name) : 0;
      }
    }
    finishLoad(false);
    if (!strncmp(key, "br_", 3)) {              // the BROWSE page: also while a patch loads (the lists are not the synth's)
      char k[32];
      snprintf(k, sizeof k, "%s", key);
      size_t n = strlen(k);
      bool on = n > 3 && !strcmp(k + n - 3, "_on"), disp = n > 8 && !strcmp(k + n - 8, "_display");
      if (on) k[n - 3] = 0;
      if (disp) k[n - 8] = 0;
      auto it = keyIndex().find(k);
      int row, list = it == keyIndex().end() ? -1 : brKey(it->second, row);
      if (list < 0 || (on && row < 0)) return 0;                // only a row is a switch
      return brGet(list, row, on, disp, buf, len);
    }
    if (loading) {                             // the last answers, until the load is done
      if (!strncmp(key, "patch_name", 10)) return put(buf, len, "Loading...");
      if (!strncmp(key, "mpe", 3) && strncmp(key, "mpe_status", 10)) return getNow(key, buf, len);   // the plugin's own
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
    if (!strcmp(key, "test_user_dir")) return put(buf, len, userDir);
    if (!strcmp(key, "test_how")) return put(buf, len, lastHow);
    if (!strcmp(key, "test_diff")) {            // which parameters moved since test_snap
      std::string o;
      auto &pp = patch().param_ptr;
      for (size_t i = 0; i < pp.size() && 2 * i + 1 < dbgSnap.size(); ++i) {
        uint32_t u, f = (uint32_t)pp[i]->temposync | (uint32_t)pp[i]->absolute << 1 | (uint32_t)pp[i]->deactivated << 2 |
                        (uint32_t)pp[i]->extend_range << 3 | (uint32_t)pp[i]->deform_type << 8;
        memcpy(&u, &pp[i]->val, sizeof u);
        if ((u != dbgSnap[2 * i] || f != dbgSnap[2 * i + 1]) && o.size() < 300) {
          char t[128];
          snprintf(t, sizeof t, "%s val %08x->%08x flags %x->%x ", pp[i]->get_storage_name(), dbgSnap[2 * i], u,
                   dbgSnap[2 * i + 1], f);
          o += t;
        }
      }
      return put(buf, len, o);
    }
    if (!strcmp(key, "test_hash")) {
      uint64_t h[3];
      hashParts(h);
      return snprintf(buf, len, "%08x %08x %08x", (unsigned)h[0], (unsigned)h[1], (unsigned)h[2]);
    }
    if (!strcmp(key, "test_held")) return snprintf(buf, len, "%d %d", heldCount(), synth->getNonReleasedVoices(0) + synth->getNonReleasedVoices(1));
    if (!strcmp(key, "test_num_patches")) return snprintf(buf, len, "%d", numPatches());
    if (!strcmp(key, "test_num_wt")) return snprintf(buf, len, "%d", (int)wtOrder.size());
    if (!strcmp(key, "test_wt_size")) return snprintf(buf, len, "%d x %d", oscData().wt.n_tables, oscData().wt.size);
    if (!strncmp(key, "test_lib:", 9)) return snprintf(buf, len, "%d", libFind(key + 9));
    if (!strcmp(key, "test_presets_missing") || !strcmp(key, "test_mpe_unlisted")) {   // the drop-down against the library
      std::string o;
      if (key[5] == 'p') {
        for (auto &d : kPresets)
          if (d.file[0] && libFind(d.file) < 0) o += std::string(d.file) + "; ";
      } else {
        for (int id = 0; id < (int)patchMpe.size(); ++id)
          if (patchMpe[id] && !libRel(id).empty() && !presetOf(id)) o += libRel(id) + "; ";
      }
      return put(buf, len, o);
    }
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
        std::string o = i == P_F1_SUB || i == P_F2_SUB ? shortSubtype(t) : std::string(t);
        if ((i >= P_OSC_P1 && i <= P_OSC_P7) || i == P_F1_ENV || i == P_F2_ENV) {   // narrow sliders: "12.00 st"
          size_t k = o.find(" semitones");
          if (k != std::string::npos) o.replace(k, 10, " st");
        }
        return put(buf, len, o);
      }
      switch (kd.bind) {
        case B_CONT: return snprintf(buf, len, "%.6f", p->get_value_f01());
        case B_INT: {
          bool listed;
          return snprintf(buf, len, "%d", optionOf(kd, p, listed));
        }
        case B_BOOL: return snprintf(buf, len, "%d", p->val.b ? 1 : 0);
        case B_INTR: return snprintf(buf, len, "%d", rangeOf(kd, p));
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
      case P_WT_FOLDER:
        if (wtBusy()) return put(buf, len, "Working out the table ...");
        if (!wtError.empty()) return put(buf, len, "The script made no table (see surgexxl.log)");
        return put(buf, len, wtFolder() + (oscUsesWt() ? "" : "   (osc type: no wavetable)"));
      case P_WT_PIC: {
        int id = wtCurrent();
        int pic = id >= 0 && id < (int)wtPicOf.size() ? wtPicOf[id] : 0;
        if (disp) return snprintf(buf, len, "%d", pic);
        return snprintf(buf, len, "%d", pic);
      }
      case P_FX_ON: return snprintf(buf, len, "%d", (patch().fx_disable.val.i >> fxSlot() & 1) ? 0 : 1);
      case P_MPE: return snprintf(buf, len, "%d", mpe ? 1 : 0);
      case P_AUTOLOAD: return snprintf(buf, len, "%d", autoload ? 1 : 0);
      case P_MPE_LOCK: return snprintf(buf, len, "%d", mpeLock ? 1 : 0);
      case P_MPE_ZONE: return snprintf(buf, len, "%d", mpeZone);
      case P_MPE_CHANNELS: return snprintf(buf, len, "%d", mpeChannels);
      case P_MPE_PERF_LOCK: return snprintf(buf, len, "%d", mpePerfLock ? 1 : 0);
      case P_MPE_PRESS_ON: return snprintf(buf, len, "%d", mpePress ? 1 : 0);
      case P_MPE_SLIDE_ON: return snprintf(buf, len, "%d", mpeSlide ? 1 : 0);
      case P_MPE_TIMBRE: return snprintf(buf, len, "%d", mpeUni ? 1 : 0);
      case P_MPE_ONLY: return snprintf(buf, len, "%d", mpeOnly ? 1 : 0);
      case P_HOLD_NOTES: return snprintf(buf, len, "%d", holdNotes ? 1 : 0);
      case P_FXPRE_NAME: return put(buf, len, fxPresetName());
      case P_LFOPRE_NAME: return put(buf, len, lfoPresetName());
      case P_OPT_NAME: return put(buf, len, optParam ? std::string(optParam->get_full_name()) : "Move a control, or step with < >");
      case P_OPT_VALUE: {
        if (!optParam || optParam->ctrltype == ct_none) return put(buf, len, " ");
        char t[256];
        synth->getParameterDisplay(synth->idForParameter(optParam), t);
        return put(buf, len, t[0] ? t : " ");
      }
      case P_OPT_SYNC: case P_OPT_RANGE: case P_OPT_ABS: case P_OPT_ON: {
        bool on = false;
        optSwitch(optParam, i - P_OPT_SYNC, nullptr, &on);
        return snprintf(buf, len, "%d", on ? 1 : 0);
      }
      case P_OPT_SYNC_NAME: case P_OPT_RANGE_NAME: case P_OPT_ABS_NAME: case P_OPT_ON_NAME: {
        std::string t;
        return put(buf, len, optSwitch(optParam, i - P_OPT_SYNC_NAME, &t) ? t : std::string("-"));
      }
      case P_OPT_MODE: case P_OPT_MODE_NAME: case P_OPT_MODE_TITLE: {
        Modes m;
        const bool any = optModes(optParam, m);
        const int at = any ? optModeAt(optParam, m) : 0;
        if (i == P_OPT_MODE_TITLE) return put(buf, len, any ? m.title : " ");
        if (i == P_OPT_MODE_NAME) return put(buf, len, any ? m.list[at].second : std::string("-"));
        if (disp) return any ? snprintf(buf, len, "%d / %d", at + 1, (int)m.list.size()) : put(buf, len, "-");
        return snprintf(buf, len, "%d", at + 1);
      }
      case P_MPE_BEND: return snprintf(buf, len, "%d", mpeRange());
      case P_MPE_STATUS: {
        std::string t = "Notes from the track: ch " + channels(trackMask);
        if (portSeen) t += " (ignored)";
        if (portSeen || !port.isOpen())   // the plugin's own port: only worth a word when notes come in there, or can't
          t += "   |   " + (port.isOpen() ? std::string(port.clientName()) + ": ch " + channels(portMask) : std::string("no MIDI port"));
        return put(buf, len, t);
      }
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
        if (i >= P_MACRO_1_NAME && i <= P_MACRO_8_NAME) {
          const char *n = patch().CustomControllerLabel[i - P_MACRO_1_NAME];
          if (!n[0] || !strcmp(n, "-")) {
            char t[16];
            snprintf(t, sizeof t, "MACRO %d", i - P_MACRO_1_NAME + 1);
            return put(buf, len, t);
          }
          return put(buf, len, n);
        }
        return snprintf(buf, len, "0");     // triggers rest at 0
    }
  }

  int idByName() {                      // the patch in the list that calls itself what the present sound does; -1: none
    auto &st = synth->storage;
    for (int id = 0; id < (int)st.patch_list.size(); ++id)
      if (st.patch_list[id].name == patch().name && st.patch_category[st.patch_list[id].category].name == patch().category)
        return id;
    return -1;
  }

  // ---- state ----
  static double nowSec() {
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
  }
  // The state's patch part. Autosave asks for it every few minutes with the wrapper's lock held, so the audio waits, and
  // building it is Surge's saveRaw (the bulk of the time). Two ways to skip that work:
  //  - a library patch nobody has touched is saved as a reference to its file, "@patches_factory/Leads/X.fxp": a few
  //    dozen bytes, no saveRaw; restoring it loads the file as LOAD does;
  //  - the patch part of the last state is kept, and handed out again while nothing has changed.
  // "Nothing has changed" is: no set() of a key that can change the patch (touched()), no load, and the same hash of
  // every parameter value (paramHash(): what MIDI or Surge itself can change without a set()).
  std::string stateBody;                // base64 of saveRaw + " STEPS ...", or "@<library file>"
  bool bodyValid = false;
  uint64_t bodyHash = 0;                // paramHash() when stateBody was made
  int libId = -1;                       // the library patch the sound was loaded from, while it is unchanged
  uint64_t libHash = 0;
  std::vector<uint32_t> dbgSnap;
  const char *lastHow = "";             // how the last getState made its patch part (the offline test reads it)
  void touched() { bodyValid = false; libId = -1; }
  std::string libRel(int id) {          // "patches_factory/Leads/X.fxp": a file of Surge's shipped library, else ""
    auto &st = synth->storage;
    if (id < 0 || id >= (int)st.patch_list.size() || st.patch_list[id].category >= st.firstUserCategory) return "";
    std::string p = st.patch_list[id].path.generic_string();
    for (const char *m : {"/patches_factory/", "/patches_3rdparty/"}) {
      size_t k = p.find(m);
      if (k != std::string::npos) return p.substr(k + 1);
    }
    return "";
  }
  // The fingerprint of what a patch holds that MIDI or Surge itself can change without a set(): three parts, so that the
  // offline test can say which one moved.
  void hashParts(uint64_t h[3]) {
    for (int k = 0; k < 3; ++k) h[k] = 1469598103934665603ull;
    auto mix = [&h](int k, uint64_t v) { h[k] = (h[k] ^ v) * 1099511628211ull; };
    auto &P = patch();
    for (auto *p : P.param_ptr) {
      uint32_t u;
      memcpy(&u, &p->val, sizeof u);
      mix(0, u);
      // not "deactivated": Surge works that out again for the FX parameters on the first audio block after a load, with
      // nobody touching anything (found on the offline reload test), and nothing here can change it
      mix(0, (uint64_t)p->temposync | (uint64_t)p->absolute << 1 | (uint64_t)p->extend_range << 3 |
                 (uint64_t)(uint32_t)p->deform_type << 8);
    }
    for (int sc = 0; sc < n_scenes; ++sc)
      for (int o = 0; o < n_oscs; ++o) {   // a wavetable Surge has queued but not loaded yet
        mix(1, (uint32_t)P.scene[sc].osc[o].wt.queue_id);
        mix(1, (uint32_t)P.scene[sc].osc[o].wt.current_id);
      }
    for (int m = 0; m < 8; ++m) {
      float f = synth->getMacroParameterTarget01(m);
      uint32_t u;
      memcpy(&u, &f, sizeof u);
      mix(2, u);
    }
    mix(2, (uint32_t)P.fx_disable.val.i);
  }
  uint64_t paramHash() {
    uint64_t h[3];
    hashParts(h);
    return (h[0] * 31 + h[1]) * 31 + h[2];
  }
  std::string fullBody() {              // saveRaw as base64, then the step sequences (see below), all of it
    void *data = nullptr;
    unsigned n = synth->saveRaw(&data);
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
    return b64enc((const unsigned char *)data, n) + " " + steps;
  }
  int getState(char *buf, int len) {
    finishLoad(true);      // a project saved while a patch loads waits for it (the output is silent meanwhile) rather
    if (loading) return 0; // than save no state at all
    double tA = nowSec();
    uint64_t h = paramHash();
    const char *how = "kept";
    lastHow = how;
    if (!(bodyValid && h == bodyHash)) {
      auto &stg = synth->storage;       // a tuning kept from an earlier patch is not in the file
      bool tuningOk = stg.isStandardTuning || patch().patchTuning.tuningStoredInPatch;
      std::string rel = libId >= 0 && h == libHash && tuningOk ? libRel(libId) : "";
      if (!rel.empty()) stateBody = "@" + rel, how = "library file";
      else stateBody = fullBody(), how = "saveRaw";
      bodyValid = true;
      bodyHash = h;
    }
    char head[96], tail[320];
    snprintf(head, sizeof head, "SXXL1 %d %d %d %d %d %d ", osc, lfo, fxPos, browse, modSlot, modNewSrc);
    lastHow = how;
    // after the patch part, so that older versions stop reading before it: the PRESET menu's entry (MPC re-selects it
    // when the project loads), Auto Load, MPE
    // GL: the three settings Surge keeps across patch loads (volume, FX bypass; the poly limit comes with the patch), which
    // a reference to a patch file cannot carry
    // SET (0.4.0): the MPE lock, zone, channels, performance lock, press, slide and slide range; MPE Patches Only; Hold
    // Notes On Load; and how many patches the browse list had, as its positions only mean something in the same list
    // OPT: the control the OPTIONS page shows, by Surge's name for it
    snprintf(tail, sizeof tail, " PRG %d AL %d MPE %d %d GL %.9g %d SET %d %d %d %d %d %d %d %d %d %d", prog,
             autoload ? 1 : 0, mpe ? 1 : 0, mpeRange(), patch().volume.val.f, patch().fx_bypass.val.i, mpeLock, mpeZone,
             mpeChannels, mpePerfLock, mpePress, mpeSlide, mpeUni, mpeOnly, holdNotes, numPatches());
    // BR (0.5.0): what the BROWSE page shows: collection, folder, each list's first row
    brFollow();
    size_t tn = strlen(tail);
    snprintf(tail + tn, sizeof tail - tn, " BR %d %d %d %d %d", brColl, brCat, brTop[0], brTop[1], brTop[2]);
    std::string s = std::string(head) + stateBody + tail;
    if (optParam) s += std::string(" OPT ") + optParam->get_storage_name();
    // the device's own numbers, in surgexxl.log, for what a save costs the audio
    sxxl::Diag::get().log("state: %d bytes of text (%s) in %.2f ms (%d keys held)", (int)s.size(), how,
                          (nowSec() - tA) * 1000, heldCount());
    if ((int)s.size() + 1 > len) return 0;     // never a cut state: the host keeps the last good one
    memcpy(buf, s.c_str(), s.size() + 1);
    return (int)s.size();
  }
  void setState(const char *s) {
    int o, l, f, b, ms, mn, used = 0;
    if (sscanf(s, "SXXL1 %d %d %d %d %d %d %n", &o, &l, &f, &b, &ms, &mn, &used) != 6 || !used) return;
    std::string rest(s + used);
    // the tail (0.3.1 on: PRG, AL, MPE; 0.3.0: MPE; before that none) comes after the patch part
    size_t tp = rest.rfind(" PRG ");
    if (tp == std::string::npos) tp = rest.rfind(" MPE ");
    std::string tail = tp == std::string::npos ? std::string() : rest.substr(tp);
    std::string main = tp == std::string::npos ? rest : rest.substr(0, tp);
    std::vector<unsigned char> raw;
    std::string body, steps;
    int refId = -1;
    if (!main.empty() && main[0] == '@') {           // a library patch, unchanged when it was saved
      std::string rel = main.substr(1);
      refId = libFind(rel);                          // also a file Surge has renamed since
      if (refId < 0) {
        sxxl::Diag::get().log("state: the library patch %s is not here; the sound is left as it is", rel.c_str());
        return;
      }
    } else {
      body = main;
      size_t sp = body.find(" STEPS");
      if (sp != std::string::npos) steps = body.substr(sp + 6), body.resize(sp);
      if (!b64dec(body.c_str(), raw) || raw.empty()) return;
    }
    int listSize = 0;                                // the browse list's size when it was saved (0: before 0.4.0)
    {   // a state from before the MPE switch has no MPE section: MPE off, Surge's default range; one from before 0.4.0
        // no SET section: the Lower Zone with all its channels, everything listened to
      int on = 0, range = 48;
      size_t mp = tail.rfind(" MPE ");
      if (mp != std::string::npos) sscanf(tail.c_str() + mp, " MPE %d %d", &on, &range);
      int lock = 0, zone = 0, chans = 15, plock = 0, press = 1, slide = 1, uni = 0, only = mpeOnly, hold = holdNotes;
      size_t xp = tail.rfind(" SET ");
      if (xp != std::string::npos)
        sscanf(tail.c_str() + xp, " SET %d %d %d %d %d %d %d %d %d %d", &lock, &zone, &chans, &plock, &press, &slide, &uni,
               &only, &hold, &listSize);
      mpeOnly = only != 0;
      holdNotes = hold != 0;
      if (!mpeLock) {                                // locked: the settings here stay as they are
        setMpe(on != 0, zone != 0, clampi(chans, 1, 15));
        mpeBend = clampi(range, 1, 96);
        mpeLock = lock != 0;
      }
      if (!mpePerfLock) {
        mpePress = press != 0;
        mpeSlide = slide != 0;
        mpeUni = uni != 0;
        mpePerfLock = plock != 0;
        restSlide();
      }
      int pr = 0;
      size_t pp = tail.rfind(" PRG ");
      if (pp != std::string::npos) sscanf(tail.c_str() + pp, " PRG %d", &pr);
      prog = pr >= 0 && pr < (int)presets.size() ? pr : 0;
      int al = autoload ? 1 : 0;                // a state from before 0.3.2 has none: the instance keeps its setting
      size_t ap = tail.rfind(" AL ");
      if (ap != std::string::npos) sscanf(tail.c_str() + ap, " AL %d", &al);
      autoload = al != 0;
      autoloadAt = 0;
    }
    float glVol = 0;
    int glByp = 0;
    size_t gp = tail.rfind(" GL ");
    bool haveGl = gp != std::string::npos && sscanf(tail.c_str() + gp, " GL %f %d", &glVol, &glByp) == 2;
    touched();
    if (refId >= 0) {
      synth->stopSound();
      synth->loadPatch(refId);
      synth->patchChanged = false;
      patch().isDirty = false;
    } else {
      synth->loadRaw(raw.data(), (int)raw.size(), false);
    }
    osc = clampi(o, 0, n_oscs - 1);
    lfo = clampi(l, 0, 5);
    fxPos = clampi(f, 0, n_fx_slots - 1);
    loadedName = patch().name;
    // the browse position: as saved in the same list; else (the library has grown, or the user's folder) the patch itself
    browse = listSize == numPatches() ? clampi(b, 0, std::max(0, numPatches() - 1)) : std::max(0, posOf(refId >= 0 ? refId : idByName()));
    brSeen = -1;                                     // the BROWSE page: as saved in the same list, else where the patch is
    size_t bp = tail.rfind(" BR ");
    int bv[5];
    if (listSize == numPatches() && bp != std::string::npos &&
        sscanf(tail.c_str() + bp, " BR %d %d %d %d %d", &bv[0], &bv[1], &bv[2], &bv[3], &bv[4]) == 5 && bv[0] >= 0 &&
        bv[0] < (int)colls.size()) {
      brOpen(bv[0], bv[1]);
      for (int l = 0; l < BR_LISTS; ++l) brTop[l] = clampi(bv[2 + l], 0, std::max(0, brCount(l) - 1)) / kBr[l] * kBr[l];
      brSeen = browse;
    }
    if (haveGl) {
      patch().volume.val.f = clampf(glVol, patch().volume.val_min.f, patch().volume.val_max.f);
      patch().fx_bypass.val.i = clampi(glByp, 0, 3);
    }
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
    optParam = nullptr;
    char opt[64];
    size_t op = tail.rfind(" OPT ");
    if (op != std::string::npos && sscanf(tail.c_str() + op, " OPT %63s", opt) == 1)
      for (auto *p : patch().param_ptr)
        if (!strcmp(p->get_storage_name(), opt)) optParam = p;
    // what was restored is what a save would give back: keep it, so a project that is only played is not rebuilt
    stateBody = refId >= 0 ? "@" + libRel(refId) : main;     // (by its present name, if Surge has renamed the file)
    bodyHash = paramHash();
    bodyValid = true;
    if (refId >= 0) libId = refId, libHash = bodyHash;
  }

  // ---- MIDI ----
  // Which keys the plugin believes are held, so that what a stuck note leaves behind can be seen in surgexxl.log: a
  // note-on for a key that is still held means its note-off never came. Also the gaps between audio blocks.
  bool held[16][128] = {};
  uint64_t heldAt[16][128] = {};
  int anomalies = 0, gapLogs = 0;
  double lastRenderAt = 0;
  bool suspended = false;
  int heldCount() {
    int c = 0;
    for (auto &r : held) for (bool b : r) c += b;
    return c;
  }
  int heldOn(int ch) {
    int c = 0;
    for (bool b : held[ch]) c += b;
    return c;
  }
  void clearHeld() {
    memset(held, 0, sizeof held);
    memset(pressSeen, 0, sizeof pressSeen);
    dropPadPressure();
  }
  void track(int st, int ch, int d1, int d2) {
    if (st == 0x90 && d2) {
      if (held[ch][d1] && anomalies < 40) {
        ++anomalies;
        sxxl::Diag::get().log("midi: note-on for key %d on channel %d, still held since %.1f s: its note-off never "
                              "came (%d keys held)", d1, ch + 1, (frames - heldAt[ch][d1]) / (double)kSampleRate,
                              heldCount());
      }
      held[ch][d1] = true;
      heldAt[ch][d1] = frames;
    } else if (st == 0x80 || st == 0x90) {
      held[ch][d1] = false;
    } else if (st == 0xb0 && (d1 == 120 || d1 == 123)) {
      clearHeld();
    }
  }
  // What the host did to the plugin (the wrapper passes effMainsChanged, effStartProcess and effStopProcess here). A
  // resume that follows a suspend lets go of every held note, as a plugin framework does on resume: a note-off sent
  // while the plugin was stopped is not coming. A resume with no suspend before it (the first at load) does nothing.
  void hostMains(const char *v) {
    bool resume = !strcmp(v, "1"), suspend = !strcmp(v, "0");
    sxxl::Diag::get().log("host: %s (%d keys held%s)", suspend ? "suspend" : resume ? "resume" : v, heldCount(),
                          resume && suspended ? ", letting them go" : "");
    if (suspend) suspended = true;
    if (resume) {
      if (suspended && !loading) {
        synth->allNotesOff();
        clearHeld();
      }
      suspended = false;
    }
  }
  void midi(const uint8_t *m, int n) {         // from the track (the plugin interface)
    if (n < 1) return;
    noteSeen(trackMask, m, n);
    if (portSeen) return;                      // the port has taken over
    play(m, n);
  }
  // MPE: Surge's MPE patches take their loudness from each note's pressure (34 of the 63 LinnStrument patches are less than
  // half as loud without it, some near silent), and a note that arrives with none (an MPC pad, a recorded take that lost
  // it, a controller with Z switched off) would start at pressure 0. A LinnStrument sends its note's pressure just before
  // the note-on, so for it nothing changes. Without one, the note's pressure starts from its velocity, as a channel
  // pressure message on the note's channel would set it (on channel 1, MPE's global channel, that is also Surge's global
  // aftertouch, which some patches read: found on Sad Subway Horn). Only with MPE on: otherwise pressure is a global
  // aftertouch that every note shares.
  bool pressSeen[16] = {};
  void startPressure(int ch, int vel) {
    int cur = (int)lroundf(synth->channelState[ch].pressure * 127.f);
    if (heldOn(ch) > 1 && vel <= cur) return;                             // notes already sounding keep the louder
    synth->channelAftertouch(ch, vel);
    if (!ch) padPressure = true;
  }
  // Channel 1's pressure is added to every note on every channel, and a controller on channels 2 and up never sends one
  // that would end it. So what a pad's velocity lent it goes when the pad is let go and something else plays (until then
  // it is the pad's own fading note that needs it), and with everything that lets go of all notes.
  bool padPressure = false;
  void dropPadPressure() {
    if (!padPressure || loading) return;
    padPressure = false;
    synth->channelAftertouch(0, 0);
  }
  void play(const uint8_t *m, int n) {
    if (n < 1) return;
    int st = m[0] & 0xf0, raw = m[0] & 0x0f, ch = zoneChannel(raw);
    int d1 = n > 1 ? m[1] & 0x7f : 0, d2 = n > 2 ? m[2] & 0x7f : 0;
    if (loading) {                             // the load stops every voice; a held note it brings back may be let go by then
      if (holdNotes && (st == 0x80 || (st == 0x90 && !d2))) lateOffs.push_back({ch, d1});
      return;
    }
    if (mpe && !mpePress && (st == 0xd0 || st == 0xa0)) return;
    if (mpe && !mpeSlide && st == 0xb0 && d1 == 74) return;
    track(st, ch, d1, d2);
    if (st == 0xd0) {
      pressSeen[ch] = true;
      if (!ch) padPressure = false;            // a controller's own global pressure
    } else if (st == 0x80 || (st == 0x90 && !d2)) {
      pressSeen[ch] = false;
      if (!ch && !heldOn(0) && heldCount()) dropPadPressure();
    } else if (st == 0x90) {
      if (ch && !heldOn(0)) dropPadPressure();
      if (mpe && !pressSeen[ch]) startPressure(ch, d2);
      pressSeen[ch] = false;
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
        else if (d1 != 6 || !mpeConfig(raw, ch, d2)) synth->channelController(ch, d1, d2);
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
    synth->time_data.isPlaying = play != 0;    // Surge 1.4: a Formula modulator can read it (is_playing)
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
    {   // the audio thread was not called for a while: the MPC stopped the audio (a project save does)
      double t = nowSec();
      if (lastRenderAt > 0 && t - lastRenderAt > 0.05 && gapLogs < 60) {
        ++gapLogs;
        sxxl::Diag::get().log("audio: %.0f ms since the last block (%d keys held)", (t - lastRenderAt) * 1000,
                              heldCount());
      }
      lastRenderAt = t;
    }
    readPort();                                // block resolution: about 3 ms at 128 frames
    if (autoloadAt && frames >= autoloadAt && !loading) {    // the browsed patch, once the choice has settled
      autoloadAt = 0;
      loadBrowsed();
    }
    if (!loading && !wtJobs.empty()) pollWtJobs();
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

// The parameters that changed without the host setting them (wrapper/engine.h): the OPTIONS page's switches, when another
// control is moved.
extern "C" int mpc_engine_changed(void *p, char *key, int len) {
  auto &q = ((Inst *)p)->selfChanged;
  if (q.empty()) return 0;
  int n = snprintf(key, len, "%s", kKeys[q.back()].key);
  q.pop_back();
  return n;
}
