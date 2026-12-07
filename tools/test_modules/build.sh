#!/usr/bin/env bash
# Test modules for KriZygisk (not shipped: the release ZIP is built from module/ only).
#   build.sh [out-dir] [abi...]   -> <out-dir>/kz_test_zygisk.zip, kz_test_unload.zip, kz_test_zn.zip
# ABIs: arm64-v8a and x86_64 by default (KriZygisk has no 32-bit payload). Needs
# ANDROID_NDK_HOME (r27+), cmake and ninja. What each module checks: src/*.cpp.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$(mkdir -p "${1:-$HERE/out}" && cd "${1:-$HERE/out}" && pwd)"; shift || true
ABIS=("$@"); [ "${#ABIS[@]}" -gt 0 ] || ABIS=(arm64-v8a x86_64)
NDK="${ANDROID_NDK_HOME:-${ANDROID_NDK:?set ANDROID_NDK_HOME}}"
STRIP=$(echo "$NDK"/toolchains/llvm/prebuilt/*/bin/llvm-strip)
for d in zygisk unload zn; do rm -rf "${OUT:?}/$d"; cp -r "$HERE/$d" "$OUT/$d"; done
mkdir -p "$OUT/zygisk/zygisk" "$OUT/unload/zygisk" "$OUT/zn/zn"
for abi in "${ABIS[@]}"; do
  B="$OUT/build-$abi"
  cmake -S "$HERE" -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
      -DANDROID_ABI="$abi" -DANDROID_PLATFORM=android-28 -DANDROID_STL=none >/dev/null
  cmake --build "$B" >/dev/null
  "$STRIP" -o "$OUT/zygisk/zygisk/$abi.so" "$B/libzygisk_test.so"
  "$STRIP" -o "$OUT/unload/zygisk/$abi.so" "$B/libunload_test.so"
  # The ZN hook check calls a function of its own library by symbol: keep .dynsym (strip keeps it).
  "$STRIP" -o "$OUT/zn/zn/$abi.so" "$B/libzn_test.so"
done
for d in zygisk unload zn; do
  z="$OUT/kz_test_$d.zip"; rm -f "$z"
  (cd "$OUT/$d" && zip -q -r -9 -X "$z" .)
  echo "$z"
done
