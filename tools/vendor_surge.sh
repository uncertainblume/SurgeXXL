#!/usr/bin/env bash
# Copy a Surge XT checkout into third_party/surge: only what the headless engine needs (src/VENDORED.md has the list).
#   git clone https://github.com/surge-synthesizer/surge && cd surge && git checkout v1.4.1
#   git submodule update --init libs/{PEGTL,eurorack/eurorack,fmt,luajitlib/LuaJIT,pffft,r8brain-free-src,simde,tuning-library,zstd} libs/sst/*
#   tools/vendor_surge.sh <that checkout>
# It replaces third_party/surge's files, so the local changes must be put back afterwards: they are in
# tools/surge-local.patch (git apply), each marked "SurgeXXL" in the source.
set -euo pipefail
SRC="${1:?usage: tools/vendor_surge.sh <surge checkout>}"
DST="$(cd "$(dirname "$0")/.." && pwd)/third_party/surge"
[ -f "$SRC/src/common/SurgeSynthesizer.h" ] || { echo "$SRC is not a Surge XT checkout"; exit 1; }
RS=(rsync -a --delete --delete-excluded --exclude=.git --exclude=.github --exclude=.gitignore --exclude=.gitattributes
    --exclude=.gitmodules --exclude=__pycache__)
top() { "${RS[@]}" "$SRC/$1" "$DST/$1"; }                                      # one file
dir() { local d=$1; shift; mkdir -p "$DST/$d"; "${RS[@]}" "$@" "$SRC/$d/" "$DST/$d/"; }   # one folder

mkdir -p "$DST/libs" "$DST/resources" "$DST/src"
for f in CMakeLists.txt LICENSE README.md; do top $f; done
dir cmake
top src/CMakeLists.txt
for d in cmake lua platform; do dir src/$d; done
dir src/common --exclude=/dsp/effects/ConvolutionEffect.* --exclude=/dsp/effects/chowdsp/SpringReverbEffect.* \
  --exclude=/dsp/effects/chowdsp/spring_reverb                        # two effects not built here (src/VENDORED.md)
# the convolution reverb is not built here (src/VENDORED.md), so its impulse responses (42 MB) stay out too, like the
# desktop plugin's skins
top resources/CMakeLists.txt
dir resources/surge-shared
dir resources/data --exclude=/skins --exclude=/impulses_factory --exclude=/impulses_3rdparty

dir libs/PEGTL --exclude=/doc --exclude=/src
dir libs/airwindows
# Airwindows calculates in "long double". That is the 64-bit format on Windows, on Macs with Apple's chips and on 32-bit
# ARM, but on 64-bit ARM Linux (MPC Live III, MPC XL) it is a 128-bit one that the processor does not have: every
# operation would be a call to a software routine. So: double, as most of Surge's players hear it anyway.
grep -rlE '\blong double\b|\b(5\.5e-36|1\.1e-44)l\b' "$DST/libs/airwindows/src" \
  | xargs sed -i -E -e 's/\blong double\b/double/g' -e 's/\b(5\.5e-36|1\.1e-44)l\b/\1/g'
dir libs/binn
dir libs/eurorack
dir libs/fmt --exclude=/doc --exclude=/test
dir libs/lua --exclude=/lua-5.2.4 --exclude=/luabitop-1.0.4          # LuaJIT is the backend here
dir libs/luajitlib --exclude=/LuaJIT/doc --exclude=/build-macos-luajit.sh --exclude='/*msvc*' --exclude=/build-mingw-luajit.sh
dir libs/pffft --exclude=/src-test
dir libs/r8brain-free-src --exclude=/DLL --exclude=/bench --exclude=/other --exclude=/pffft_double --exclude=/example.cpp
dir libs/simde --exclude=/test --exclude=/docker --exclude='/.*'
dir libs/sqlite-3.23.3
dir libs/tuning-library --exclude=/tests --exclude=/libs --exclude=/commands
dir libs/zstd --include=/build/cmake --exclude='/build/*' --exclude=/contrib --exclude=/doc --exclude=/examples \
  --exclude=/programs --exclude=/tests --exclude=/zlibWrapper --exclude=/build/cmake/contrib --exclude=/build/cmake/programs \
  --exclude=/build/cmake/tests --exclude=/lib/dll --exclude=/lib/legacy --exclude=/lib/deprecated
for m in sst-basic-blocks sst-cpputils sst-effects sst-filters sst-plugininfra sst-waveshapers sst-cmake; do
  dir libs/sst/$m --exclude=/tests --exclude=/libs/catch2 --exclude=/examples --exclude=/doc --exclude=/libs/asiosdk
done
# libraries an older Surge used and this one does not
for old in libs/JUCE libs/LuaJitLib libs/libsamplerate libs/oddsound-mts; do [ -e "$DST/$old" ] && rm -rf "${DST:?}/$old"; done

# version files without git: version, branch, commit
v=$(sed -n 's/^project(Surge VERSION \([0-9.]*\).*/\1/p' "$SRC/CMakeLists.txt")
tag=$(git -C "$SRC" describe --tags --exact-match --match 'v[0-9]*' --match 'release_*' 2>/dev/null || git -C "$SRC" rev-parse --abbrev-ref HEAD)
printf '%s\n%s\n%s\n' "$v" "$tag" "$(git -C "$SRC" rev-parse HEAD | cut -c1-8)" > "$DST/VERSION_GIT_INFO"
# LuaJIT takes its release number from its commit time; there is no git here, so it is written down
git -C "$SRC/libs/luajitlib/LuaJIT" show -s --format=%ct > "$DST/libs/luajitlib/LuaJIT/.relver"
echo "vendored Surge XT $v ($tag); now: git apply tools/surge-local.patch"
