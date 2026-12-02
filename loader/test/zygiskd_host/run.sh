#!/usr/bin/env bash
# Host contract of the C daemon (loader/src/daemon): the translated cases of the Rust suite
# (zygiskd/hosttest), built twice (plain, and with ASan + UBSan) and run in parallel, one forked
# process per case.
#
#   run.sh [-j N] [name-substring...]      FAST=1 run.sh (skip the sanitizer build)
#
# Needs: clang (or CC), readelf (optional cross-check), /bin/sh. Linux only (inotify, memfd).
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
CC="${CC:-clang}"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_zygiskd_host.XXXXXX")"
[ -n "${KEEP:-}" ] || trap 'rm -rf "$OUT"' EXIT

PORTABLE=(util ipc settings exclude config_watch crash_guard kernel_hiding pool)
DEFS=(-D_GNU_SOURCE -DZD_HOST_TEST -DZYGISK_DEBUG)
FLAGS=(-g -O1 -std=gnu18 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-missing-field-initializers
       "${DEFS[@]}" -pthread -I"$HERE/shim" -I"$SRC/daemon" -I"$HERE")
TESTS=(test_main test_watch test_cg test_kh test_misc host_paths)

build() { # name extra-flags...
    local name=$1
    shift
    local objs=()
    for f in "${PORTABLE[@]}"; do
        "$CC" "${FLAGS[@]}" "$@" -c "$SRC/daemon/$f.c" -o "$OUT/$name.$f.o"
        objs+=("$OUT/$name.$f.o")
    done
    for f in "${TESTS[@]}"; do
        "$CC" "${FLAGS[@]}" "$@" -c "$HERE/$f.c" -o "$OUT/$name.$f.o"
        objs+=("$OUT/$name.$f.o")
    done
    "$CC" "${FLAGS[@]}" "$@" -Wl,--build-id=sha1 "${objs[@]}" -o "$OUT/$name" -ldl
}

build t
export ZD_SRC="$SRC/daemon"
fail=0
"$OUT/t" "$@" || fail=1
if [ -z "${FAST:-}" ]; then
    build t_asan -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer
    echo "--- ASan + UBSan build"
    ASAN_OPTIONS=detect_leaks=1 "$OUT/t_asan" "$@" || fail=1
fi
exit "$fail"
