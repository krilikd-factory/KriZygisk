#!/usr/bin/env bash
# Host test: load-base lookup on 4 KB and 16 KB page kernels (real elf_util.cpp).
#   run.sh [plain|asan|all]       default: all.  Env: OUT, CC, CXX.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
EXT="$SRC/external"
SHIM="$HERE/../zn_hook_host/shim"
OUT="${OUT:-$(mktemp -d "${TMPDIR:-/tmp}/elf_pages_host.XXXXXX")}"
CC="${CC:-clang}"; CXX="${CXX:-clang++}"; MODE="${1:-all}"
ELF_UTIL_SRC="${ELF_UTIL_SRC:-$SRC/common/elf_util.cpp}"   # override: test another revision
build() { # variant flags...
    local v=$1; shift; local o="$OUT/$v"; mkdir -p "$o"
    local common=(-g -O1 -fno-omit-frame-pointer "$@") objs=()
    for f in xz_dec_lzma2.c xz_dec_stream.c xz_dec_bcj.c; do
        "$CC" "${common[@]}" -c -w -DXZ_DEC_DYNALLOC=1 -DXZ_DEC_ANY_CHECK=1 -DXZ_INTERNAL_CRC32=1 \
            -D"noinline_for_stack=__attribute__((noinline))" -DNOINLINE=noinline_for_stack -I"$EXT/lzma" \
            "$EXT/lzma/$f" -o "$o/${f%.c}.o"
        objs+=("$o/${f%.c}.o")
    done
    local inc=(-I"$SHIM" -I"$SRC/include" -I"$EXT/lzma")
    "$CXX" "${common[@]}" -std=c++23 -c -w "${inc[@]}" "$ELF_UTIL_SRC" -o "$o/elf_util.o"
    "$CXX" "${common[@]}" -std=c++23 -c -w "${inc[@]}" "$SHIM/shim_impl.cpp" -o "$o/shim.o" 2>/dev/null || : > "$o/shim.o.skip"
    "$CXX" "${common[@]}" -std=c++23 -c -Wall "${inc[@]}" "$HERE/test_main.cpp" -o "$o/test_main.o"
    local extra=(); [ -f "$o/shim.o" ] && extra=("$o/shim.o")
    "$CXX" "${common[@]}" -Wl,--wrap=sysconf "$o/test_main.o" "$o/elf_util.o" "${extra[@]}" "${objs[@]}" -ldl -lpthread -o "$o/t"
}
rc=0
case "$MODE" in plain|all) build plain; echo "## plain"; "$OUT/plain/t" || rc=1 ;; esac
case "$MODE" in asan|all) build asan -fsanitize=address,undefined -fno-sanitize-recover=undefined; echo "## asan"; ASAN_OPTIONS=detect_leaks=0 "$OUT/asan/t" || rc=1 ;; esac
exit $rc
