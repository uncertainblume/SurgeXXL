# Vendored source

## Surge XT (`third_party/surge`)

- Upstream: https://github.com/surge-synthesizer/surge, tag `v1.4.1`, commit
  `0e34802f99ecba745c374294f853ed0a860a510c` (2026-12-25), with the submodules at the commits that tag pins (below).
- Licence: GPL-3.0-or-later (`third_party/surge/LICENSE`). The libraries keep their own licences in their folders.
- What is here: Surge's top-level CMake files, `cmake/`, `src/CMakeLists.txt`, `src/cmake/`, `src/common/` (the engine),
  `src/lua/`, `src/platform/`, `resources/CMakeLists.txt`, `resources/surge-shared/`, `resources/data/` (every factory and
  third-party patch, wavetable, FX and modulator preset and tuning; not Surge's GUI skins, nor the impulse responses of
  the Convolution effect), and the libraries the engine needs. Most test, doc and example folders of the libraries are left out.
- Added: `VERSION_GIT_INFO` (Surge's version files without git: version, branch, commit) and `libs/luajitlib/LuaJIT/.relver`
  (LuaJIT's release number, which it otherwise takes from git).

| Library | Commit | | Library | Commit |
|---|---|---|---|---|
| `PEGTL` | 64af78c | | `sst/sst-basic-blocks` | 3680738 |
| `eurorack/eurorack` | 888298b | | `sst/sst-cmake` | 49008aa |
| `fmt` | e424e3f | | `sst/sst-cpputils` | 52c4b74 |
| `luajitlib/LuaJIT` | 18b087c | | `sst/sst-effects` | 987b39d |
| `pffft` | d027f2a | | `sst/sst-filters` | 36cd4d2 |
| `r8brain-free-src` | b3f0753 | | `sst/sst-plugininfra` | df0a1d0 |
| `simde` | 71fd833 | | `sst/sst-waveshapers` | dd12f31 |
| `tuning-library` | 5a18353 | | `zstd` | 92505de |

`airwindows`, `binn`, `lua` and `sqlite-3.23.3` are in Surge's own repository. Surge 1.3.4's `JUCE`, `libsamplerate` and
`oddsound-mts` are gone: the headless engine of 1.4 does not need them.

### Local changes (in `tools/surge-local.patch`, each marked "SurgeXXL" in the file)

1. **Two effects are not built**: Spring Reverb (Surge's top-level CMake names it as the part that fails on 32-bit Linux) and
   Convolution (its work comes in bursts longer than an MPC's audio block). `src/common/CMakeLists.txt` drops their sources
   and `src/common/dsp/Effect.cpp` makes no effect for those types; their folders are not vendored. A slot of either type is
   off; the engine sets it to Off when a patch loads.
2. `src/common/SurgeStorage.cpp` / `.h`: `surgeXXLUserDataPath()`, a folder the plugin sets before it makes a synth;
   on Linux it replaces `~/Documents/Surge XT` as Surge's user folder (Patches, Wavetables, ...).
3. `src/common/dsp/Wavetable.cpp`: a sample that fills a wavetable to its last frame loads without the silent frames 1.4.1
   wants to add, instead of being refused ("Bowed String" of the LinnStrument patches; 1.3.4 loaded it).
4. `libs/luajitlib/CMakeLists.txt`, `build-linux-luajit.sh`: LuaJIT is built with the compilers of this project's toolchain
   files (the 32-bit and 64-bit ARM libraries are cross-built) and with `LUAJIT_DISABLE_JIT` as a real option.

Done by `tools/vendor_surge.sh` itself:

5. `libs/airwindows/src`: `long double` is `double`. On 64-bit ARM Linux `long double` is a 128-bit format that the processor
   lacks, and every operation is a call to a software routine. On Windows, Apple silicon and 32-bit ARM it is `double` anyway.

### Build settings (CMakeLists.txt, tools/armv7-zig.cmake, tools/aarch64-zig.cmake)

Surge's own options: `SURGE_SKIP_JUCE_FOR_RACK` (the headless engine, as Surge's VCV Rack modules),
`SURGE_SKIP_ODDSOUND_MTS`, `SURGE_BUILD_32BIT_LINUX` for the 32-bit build (Surge's own escape hatch for 32-bit Linux; with the
Spring Reverb gone and NEON on, the rest, Airwindows included, builds and passes the offline tests), `SURGE_SKIP_WERROR`,
`SURGE_BUILD_CLAP` off, `SURGE_LUA_IMPL=luajit`, `ENABLE_LTO` off; and `LUAJIT_DISABLE_JIT` (formula modulators and wavetable
scripts run in LuaJIT's interpreter: no JIT code pages inside MPC). The 32-bit build targets the Force's Cortex-A17 with NEON
and 64-bit file offsets, the 64-bit one the Cortex-A55.

The 32-bit build also sets `SST_PLUGININFRA_FILESYSTEM_FORCE_GHC` (`tools/armv7-zig.cmake`): `ghc::filesystem`, which is what 1.3.4
used everywhere. The `std::filesystem` in Zig's own C++ library is compiled without 64-bit file offsets for 32-bit ARM, and then
reading a folder fails with "Value too large for defined data type" on a drive whose file numbers need more than 32 bits.

### To move to a newer Surge

1. Check out its tag and the submodules listed at the top of `tools/vendor_surge.sh`, and run that script on the checkout.
2. `git apply tools/surge-local.patch`. Where a change no longer applies, make it by hand and renew the patch file.
   (`.gitignore` has `build/`, which hides `third_party/surge/libs/zstd/build/cmake`: add it with `git add -f`.)
3. Build `test/dump_facts` and run it to renew `tools/surge_facts.json`. `python3 tools/presets.py` reports the entries of the
   preset list (`tools/presets.lock`) whose file has gone: give those a line in `tools/patch_renames.tsv`. With `--add` it
   appends the new patches of the MPE and factory folders. Then `python3 tools/gen_params.py`. Its `params.lock` and `presets.lock` only ever grow: a
   list that an earlier version shipped keeps its entries and its length.
4. `test/run_tests.sh all`, and `test/run_tests.sh arm64`.

## The MIDI port (`src/alsa_seq.h`)

- From https://github.com/uncertainblume/mpc-mpe, `shared/mpe/alsa_seq.h`, commit `0e9fe58` (2026-11-12), unchanged.
- Licence: MIT, Copyright (c) 2026 the mpc-mpe contributors (SPDX line in the file; MIT is compatible with this
  project's GPL-3.0-or-later).
- A plugin's own ALSA sequencer port, opened through `dlopen("libasound.so.2")`: no ALSA headers or link flags, and
  without ALSA the plugin simply has no port.
