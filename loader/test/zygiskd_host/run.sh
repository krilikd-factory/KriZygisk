#!/usr/bin/env bash
# Host contract of the C daemon (loader/src/daemon): the translated cases of the former Rust
# suite (zygiskd/hosttest) plus the end-to-end protocol cases, built twice (plain, and with
# ASan + UBSan) and run in parallel, one forked process per case.
#
#   run.sh [-j N] [name-substring...]      FAST=1 run.sh (skip the sanitizer build)
#
# Needs: clang (or CC), readelf (optional cross-check), /bin/sh, the lsplt submodule (the
# loader client includes its logging header, as in common_host). Linux only (inotify, memfd).
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
CC="${CC:-clang}"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_zygiskd_host.XXXXXX")"
[ -n "${KEEP:-}" ] || trap 'rm -rf "$OUT"' EXIT

PORTABLE=(util ipc settings exclude config_watch crash_guard kernel_hiding pool magisk)
ALL=(main zygiskd companion mount root_impl "${PORTABLE[@]}")
DEFS=(-D_GNU_SOURCE -DZD_HOST_TEST -DZYGISK_DEBUG -DZKSU_VERSION=\"host-test\"
      -DMIN_APATCH_VERSION=10762 -DMIN_KSU_VERSION=11575 -DMAX_KSU_VERSION=20000 -DMIN_MAGISK_VERSION=26402)
FLAGS=(-g -O1 -std=gnu18 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-missing-field-initializers
       "${DEFS[@]}" -pthread -I"$HERE/shim" -I"$SRC/daemon" -I"$HERE")
TESTS=(test_main test_watch test_cg test_kh test_misc test_magisk e2e host_paths)
CLIENT=(daemon socket_utils) # the loader's own client side of the protocol (loader/src/common)

build() { # name extra-flags...
    local name=$1
    shift
    local objs=() dobjs=()
    for f in "${ALL[@]}"; do
        "$CC" "${FLAGS[@]}" "$@" -c "$SRC/daemon/$f.c" -o "$OUT/$name.$f.o"
        dobjs+=("$OUT/$name.$f.o")
    done
    for f in "${PORTABLE[@]}" mount; do objs+=("$OUT/$name.$f.o"); done
    for f in "${TESTS[@]}" host_shim; do
        "$CC" "${FLAGS[@]}" "$@" -I"$SRC/include" -c "$HERE/$f.c" -o "$OUT/$name.$f.o"
    done
    for f in "${CLIENT[@]}"; do
        "$CC" "${FLAGS[@]}" "$@" -Wno-error -I"$SRC/include" -c "$SRC/common/$f.c" -o "$OUT/$name.client.$f.o"
        objs+=("$OUT/$name.client.$f.o")
    done
    for f in "${TESTS[@]}"; do objs+=("$OUT/$name.$f.o"); done
    "$CC" "${FLAGS[@]}" "$@" -Wl,--build-id=sha1 "${objs[@]}" -o "$OUT/$name" -ldl
    # The whole daemon for the e2e cases; named as installed, so arg0 and log tags match.
    mkdir -p "$OUT/$name.bin"
    "$CC" "${FLAGS[@]}" "$@" -Wl,--build-id=sha1 "${dobjs[@]}" "$OUT/$name.host_shim.o" "$OUT/$name.host_paths.o" \
        -Wl,--wrap=syscall -o "$OUT/$name.bin/zygiskd64" -ldl
}

# Test modules: one build id each.
for m in testmod:modA testmodb:modB testzn:zn; do
    "$CC" -shared -fPIC -O1 -DTAG=\"${m#*:}\" -Wl,--build-id=sha1 "$HERE/testmod.c" -o "$OUT/lib${m%%:*}.so"
done
"$CC" -shared -fPIC -O1 "$HERE/linker16k.c" -o "$OUT/liblinker16k.so"
export ZD_TESTMOD="$OUT/libtestmod.so" ZD_TESTMODB="$OUT/libtestmodb.so" ZD_TESTZN="$OUT/libtestzn.so"
export ZD_LINKER16K="$OUT/liblinker16k.so"

build t
export ZD_SRC="$SRC/daemon"
fail=0
ZD_DAEMON="$OUT/t.bin/zygiskd64" "$OUT/t" "$@" || fail=1
if [ -z "${FAST:-}" ]; then
    build t_asan -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer
    echo "--- ASan + UBSan build"
    ZD_DAEMON="$OUT/t_asan.bin/zygiskd64" ASAN_OPTIONS=detect_leaks=1 "$OUT/t_asan" "$@" || fail=1
fi
exit "$fail"
