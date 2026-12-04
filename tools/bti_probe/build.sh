#!/usr/bin/env bash
# Builds the BTI probe module ZIP (arm64-v8a). Needs ANDROID_NDK_HOME (r28+) and cmake/ninja.
#   build.sh [out-dir]        -> <out-dir>/KriZygisk-bti-probe.zip
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="${1:-$HERE/out}"
NDK="${ANDROID_NDK_HOME:-${ANDROID_NDK:?set ANDROID_NDK_HOME}}"
B="$OUT/build"
cmake -S "$HERE" -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 >/dev/null
cmake --build "$B" --target kz_bti_probe >/dev/null
"$NDK"/toolchains/llvm/prebuilt/*/bin/llvm-strip "$B/kz_bti_probe"
Z="$OUT/zip"
rm -rf "$Z" && mkdir -p "$Z"
cp "$HERE"/module/* "$Z/"
cp "$B/kz_bti_probe" "$Z/"
(cd "$Z" && rm -f ../KriZygisk-bti-probe.zip && zip -q -9 -X ../KriZygisk-bti-probe.zip ./*)
echo "$OUT/KriZygisk-bti-probe.zip"
