#!/usr/bin/env bash
# SurgeXXL's offline tests (no device): the engine test and mpc-vst-plugins' host test, on x86 and, under qemu-arm,
# as the Force build itself.
#   test/run_tests.sh [arm|arm64|x86|all] [--patches all|N]      (default: arm, the Force binary under qemu)
# x86 needs cmake, ninja and a host compiler; arm needs build.sh's toolchain (zig) plus qemu-user and an armhf glibc
# (Debian/Ubuntu: apt install qemu-user libc6-armhf-cross). The stage (test/stage.sh) is a card with the plugin's data
# folder; the user folder (SurgeXXL/) is emptied before each run.
set -euo pipefail
cd "$(dirname "$0")/.."
# MPC's service on a Force runs with no HOME: every run below does too (0.1.0-0.1.3 could not make an instance
# without it: "create: exception The environment variable HOME is unset or empty", a Force's surgexxl.log)
NOHOME="env -u HOME -u XDG_CONFIG_HOME -u XDG_DATA_HOME -u XDG_DOCUMENTS_DIR"
WHICH="${1:-arm}"; shift || true   # the Force binary by default; x86 only when asked (it is never what ships)
PATCHES=(--patches 10)
[ "${1:-}" = --patches ] && PATCHES=(--patches "$2")
MPC_VST="${MPC_VST:-$PWD/third_party/mpc-vst-plugins}"
python3 tools/gen_params.py >/dev/null
python3 "$MPC_VST/tools/gen_vst.py" vst.json --params-h >/dev/null
mkdir -p build/gen && cp build/params.h build/gen/params.h
python3 tools/wrap_chunk.py "$MPC_VST" build/gen/vst2_wrap.c
STAGE=build/stage
mkdir -p "$STAGE/Synths/plugin"
[ -e "$STAGE/Synths/plugin/data/configuration.xml" ] || tools/stage_data.sh "$STAGE/Synths/plugin" --link

# the crash log (src/diag.h): a deliberate fault must leave a signal line, the PC and a backtrace in surgexxl.log
crash_log() {
  local tag=$1; shift
  rm -rf "$STAGE/SurgeXXL"
  SXXL_TEST_CRASH=1 "$@" "$STAGE" --crash >/dev/null 2>&1 || true
  if grep -q "^\*\*\* signal" "$STAGE/SurgeXXL/surgexxl.log"; then
    echo "ok   crash log ($tag):"; grep -A4 "^\*\*\* signal" "$STAGE/SurgeXXL/surgexxl.log" | sed 's/^/     /'
  else
    echo "FAIL crash log ($tag): no signal line"; exit 1
  fi
}
if [ "$WHICH" = x86 ] || [ "$WHICH" = all ]; then
  cmake -S . -B build/x86 -G Ninja -DCMAKE_BUILD_TYPE=Release -DSXXL_TESTS=ON >/dev/null
  ninja -C build/x86 engine_test host_test link_test
  build/x86/link_test | tail -1
  rm -rf "$STAGE/SurgeXXL"
  $NOHOME build/x86/engine_test "$STAGE" "${PATCHES[@]}" --fx
  grep -q "LOAD .*done in" "$STAGE/SurgeXXL/surgexxl.log" && echo "ok   the log has the loads"
  crash_log x86 $NOHOME build/x86/engine_test
  cp build/x86/host_test "$STAGE/Synths/plugin/host_test"
  (cd "$STAGE/Synths/plugin" && $NOHOME ./host_test)
fi
if [ "$WHICH" = arm ] || [ "$WHICH" = all ]; then
  cmake -S . -B build/arm -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$PWD/tools/armv7-zig.cmake" \
    -DSXXL_TESTS=ON >/dev/null
  ninja -C build/arm engine_test host_test link_test
  rm -rf "$STAGE/SurgeXXL"
  QEMU="qemu-arm -cpu cortex-a15 -L /usr/arm-linux-gnueabihf"
  $QEMU build/arm/link_test | tail -1
  $NOHOME $QEMU build/arm/engine_test "$STAGE" "${PATCHES[@]}" --fx
  crash_log arm $NOHOME $QEMU build/arm/engine_test
  cp build/arm/host_test "$STAGE/Synths/plugin/host_test_arm"
  (cd "$STAGE/Synths/plugin" && $NOHOME $QEMU ./host_test_arm)
fi
# the 64-bit MPCs' build (MPC Live III, XL, One G2, Key G2): natively on an aarch64 machine, else under qemu-aarch64
# (apt install qemu-user libc6-arm64-cross). The x86 build doesn't stand in for it: a stale LuaJIT VM in build/arm64
# crashed every Formula LFO on a Live III while the x86 tests passed (2026-12-05).
if [ "$WHICH" = arm64 ] || [ "$WHICH" = all ]; then
  cmake -S . -B build/arm64 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$PWD/tools/aarch64-zig.cmake" \
    -DMPC_VST="$MPC_VST" -DSXXL_TESTS=ON >/dev/null
  ninja -C build/arm64 engine_test host_test link_test
  rm -rf "$STAGE/SurgeXXL"
  QEMU64=""
  [ "$(uname -m)" = aarch64 ] || QEMU64="qemu-aarch64 -L /usr/aarch64-linux-gnu"
  $QEMU64 build/arm64/link_test | tail -1
  $NOHOME $QEMU64 build/arm64/engine_test "$STAGE" "${PATCHES[@]}" --fx
  crash_log arm64 $NOHOME $QEMU64 build/arm64/engine_test
  cp build/arm64/host_test "$STAGE/Synths/plugin/host_test_arm64"
  (cd "$STAGE/Synths/plugin" && $NOHOME $QEMU64 ./host_test_arm64)
fi
