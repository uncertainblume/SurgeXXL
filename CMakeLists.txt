# SurgeXXL: the plugin library (and, on a desktop host, its offline tests).
# build.sh drives this: it generates build/gen (params.h, vst2_wrap.c) first, then configures with the armv7 toolchain
# (tools/armv7-zig.cmake) for the Force, or natively for the x86 tests (test/run_tests.sh).
cmake_minimum_required(VERSION 3.21)
project(SurgeXXL VERSION 0.5.1 LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(SXXL_GEN "${CMAKE_SOURCE_DIR}/build/gen" CACHE PATH "params.h and vst2_wrap.c from build.sh")
set(MPC_VST "${CMAKE_SOURCE_DIR}/third_party/mpc-vst-plugins" CACHE PATH "mpc-vst-plugins checkout")
option(SXXL_TESTS "Build the offline tests (desktop host only)" OFF)

# Surge XT's engine, headless (as Surge's VCV Rack modules build it); see src/VENDORED.md
set(SURGE_SKIP_JUCE_FOR_RACK ON CACHE BOOL "" FORCE)
set(SURGE_SKIP_ODDSOUND_MTS ON CACHE BOOL "" FORCE)
if(CMAKE_SIZEOF_VOID_P EQUAL 4)   # the 32-bit MPCs and the Force; the 64-bit MPCs (aarch64) build Surge as it is
  set(SURGE_BUILD_32BIT_LINUX ON CACHE BOOL "" FORCE)
endif()
set(SURGE_BUILD_TESTRUNNER OFF CACHE BOOL "" FORCE)
set(SURGE_SKIP_WERROR ON CACHE BOOL "" FORCE)
set(SURGE_BUILD_XT OFF CACHE BOOL "" FORCE)
set(SURGE_BUILD_FX OFF CACHE BOOL "" FORCE)
set(SURGE_BUILD_CLAP OFF CACHE BOOL "" FORCE)   # no plugin formats of Surge's own: the headless engine only
set(SURGE_LUA_IMPL luajit CACHE STRING "" FORCE)
set(ENABLE_LTO OFF CACHE BOOL "" FORCE)
foreach(part PROGRAMS TESTS CONTRIB)   # zstd: the library only
  set(ZSTD_BUILD_${part} OFF CACHE BOOL "" FORCE)
endforeach()
set(ZSTD_LEGACY_SUPPORT OFF CACHE BOOL "" FORCE)
set(LUAJIT_DISABLE_JIT ON CACHE BOOL "" FORCE)   # Lua (formula modulators) interpreted: no JIT code pages on MPC OS
add_subdirectory(third_party/surge EXCLUDE_FROM_ALL)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|i.86")   # Surge's headers need it on x86 (the offline tests only)
  add_compile_options(-msse4.1)
endif()

add_library(surgexxl SHARED src/engine.cpp ${SXXL_GEN}/vst2_wrap.c)
target_include_directories(surgexxl PRIVATE src ${SXXL_GEN} ${MPC_VST}/wrapper)
target_link_libraries(surgexxl PRIVATE surge-common pthread dl m)
set_target_properties(surgexxl PROPERTIES PREFIX "" OUTPUT_NAME surgexxl
                      C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
set_source_files_properties(${SXXL_GEN}/vst2_wrap.c PROPERTIES COMPILE_OPTIONS "-std=gnu11")
if(CMAKE_CROSSCOMPILING)
  file(WRITE ${CMAKE_BINARY_DIR}/exports.map "{\n  global: VSTPluginMain;\n  local: *;\n};\n")
  target_link_options(surgexxl PRIVATE -Wl,--no-undefined -Wl,--version-script=${CMAKE_BINARY_DIR}/exports.map
                      -Wl,--gc-sections)
  # never unmapped: a host that dlclose()s the plugin would leave Surge's exit-time destructors and the crash log's
  # signal handlers (src/diag.h) pointing at code that is gone (zig links no crtbegin, so dlclose runs no __cxa_finalize)
  target_link_options(surgexxl PRIVATE -Wl,-z,nodelete)
  # debug sections dropped, the symbol table kept: the crash log (src/diag.h) names functions by offset
  add_custom_command(TARGET surgexxl POST_BUILD COMMAND ${CMAKE_SOURCE_DIR}/tools/zig/zstrip $<TARGET_FILE:surgexxl>)
  target_compile_options(surgexxl PRIVATE -ffunction-sections -fdata-sections)
endif()

if(SXXL_TESTS)
  # the engine on its own (no VST wrapper), for the offline tests
  add_library(surgexxl_engine STATIC src/engine.cpp)
  target_include_directories(surgexxl_engine PUBLIC src ${SXXL_GEN} ${MPC_VST}/wrapper)
  target_link_libraries(surgexxl_engine PUBLIC surge-common pthread dl m)
  add_executable(engine_test test/engine_test.cpp)
  target_link_libraries(engine_test PRIVATE surgexxl_engine)
  # the framework's VST-level host test (tools/host_test.c) on the whole plugin: wrapper + engine
  add_executable(host_test ${MPC_VST}/tools/host_test.c ${SXXL_GEN}/vst2_wrap.c)
  set_source_files_properties(${MPC_VST}/tools/host_test.c PROPERTIES COMPILE_OPTIONS "-std=gnu11")
  target_include_directories(host_test PRIVATE ${SXXL_GEN} ${MPC_VST}/wrapper)
  target_link_libraries(host_test PRIVATE surgexxl_engine)
  add_executable(echo_test test/echo_test.c ${SXXL_GEN}/vst2_wrap.c)   # the same, with a host that sends values back as the MPC does
  target_include_directories(echo_test PRIVATE ${SXXL_GEN} ${MPC_VST}/wrapper)
  target_link_libraries(echo_test PRIVATE surgexxl_engine)
  add_executable(dump_facts test/dump_facts.cpp)
  target_link_libraries(dump_facts PRIVATE surge-common)
endif()
