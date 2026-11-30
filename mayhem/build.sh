#!/usr/bin/env bash
# mayhem/build.sh — Panda3DS (AlberCore) fuzz targets + the upstream AlberTests suite.
#
#  1. build/mayhem-fuzz : AlberCore + every bundled third_party library compiled with
#     $SANITIZER_FLAGS + SanCov (-fsanitize=fuzzer-no-link + trace-pc-guard) + DWARF 3, and the file-input harnesses in
#     mayhem/harnesses/ (added through CMAKE_PROJECT_Alber_INCLUDE, so no upstream file is edited).
#     harnesses.cmake links mayhem/lsan_off.cc (LeakSanitizer off, built with the same flags) into each.
#  2. build/mayhem-tests: upstream's own AlberTests (tests/shader.cpp, Catch2) with NORMAL flags.
# Both trees live under build/, which upstream's .gitignore already ignores. All dependencies are git
# submodules checked out with the repo, so the build never touches the network.
set -euo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH

: "${SANITIZER_FLAGS=-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer}"
: "${DEBUG_FLAGS:=-g -gdwarf-3}"
: "${CC:=clang}" ; : "${CXX:=clang++}"
: "${MAYHEM_JOBS:=$(nproc)}"
: "${COVERAGE_FLAGS=}"
export CC CXX

cd "${SRC:-/mayhem}"
SRC="$(pwd)"

# Features that need a GPU/window system, a network service or a JIT scripting runtime are off;
# fastmem is off because its SIGSEGV-driven arena fights ASan.
COMMON_OPTS=(
  -G Ninja -DCMAKE_BUILD_TYPE=Release
  -DENABLE_OPENGL=OFF -DENABLE_VULKAN=OFF -DENABLE_METAL=OFF -DENABLE_LUAJIT=OFF
  -DENABLE_DISCORD_RPC=OFF -DENABLE_RENDERDOC_API=OFF -DENABLE_WAYLAND=OFF
  -DENABLE_GIT_VERSIONING=OFF -DENABLE_QT_GUI=OFF -DENABLE_HTTP_SERVER=OFF -DENABLE_FASTMEM=OFF
)

# 1) sanitized + coverage-instrumented fuzz build
# UBSan nonnull-attribute is relaxed: Memory::copyToVaddr()/loadELF memcpy 0 bytes to an unmapped
# (null) page for every zero-sized ELF segment such as PT_GNU_STACK, i.e. for every real ELF. A
# non-empty copy there still faults and is still caught.
# trace-pc-guard is added next to the libFuzzer-style SanCov so the four rom_* targets and cheats can be AFL
# targets: they link AFL++'s runtime (afl-compiler-rt.o, harnesses.cmake), which implements the guard
# callbacks and the fork server. The compiler stays plain clang by name (cache-safe, SPEC 6.2 item 17).
FUZZ_FLAGS="$SANITIZER_FLAGS -fsanitize=fuzzer-no-link -fsanitize-coverage=trace-pc-guard $DEBUG_FLAGS"
[ -z "$SANITIZER_FLAGS" ] || FUZZ_FLAGS="$FUZZ_FLAGS -fno-sanitize=nonnull-attribute"
cmake -S . -B build/mayhem-fuzz "${COMMON_OPTS[@]}" \
  -DCMAKE_PROJECT_Alber_INCLUDE="$SRC/mayhem/harnesses/harnesses.cmake" \
  -DCMAKE_C_FLAGS="$FUZZ_FLAGS" -DCMAKE_CXX_FLAGS="$FUZZ_FLAGS" \
  -DCMAKE_EXE_LINKER_FLAGS="$FUZZ_FLAGS"
cmake --build build/mayhem-fuzz -j"$MAYHEM_JOBS" --target rom_elf rom_3dsx rom_cxi rom_3ds pica_shader cheats
for t in rom_elf rom_3dsx rom_cxi rom_3ds pica_shader cheats; do
  install -m 0755 "build/mayhem-fuzz/$t" "$SRC/$t"
done

# 2) upstream unit tests, normal flags
cmake -S . -B build/mayhem-tests "${COMMON_OPTS[@]}" -DENABLE_TESTS=ON \
  -DCMAKE_C_FLAGS="$COVERAGE_FLAGS" -DCMAKE_CXX_FLAGS="$COVERAGE_FLAGS"
cmake --build build/mayhem-tests -j"$MAYHEM_JOBS" --target AlberTests
