#!/usr/bin/env bash
# Host test of Linker::ProtectedDataGuard (loader/src/include/solist.hpp) on 17 QPR2-style and
# 17 QPR3 / 18-style linkers (destructor exported or inlined away), with the real
# ElfParser::ElfImage resolving the symbols. Also under ASan + UBSan.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
CC="${CC:-clang}"
CXX="${CXX:-clang++}"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_linker_guard.XXXXXX")"
trap 'rm -rf "$OUT"' EXIT
inc=(-I"$SRC/include" -include "$HERE/../elf_sym_host/shim/bionic_elf_compat.h")
for v in "dtor -DWITH_DTOR" "inlined" "noref -DNO_REF"; do
    set -- $v
    "$CC" -shared -fPIC -O2 "${@:2}" -Wl,-soname,libfake_linker_$1.so "$HERE/fake_linker.c" -o "$OUT/libfake_linker_$1.so"
done
for mode in plain asan; do
    f=(-g -O1 -std=c++20)
    [ "$mode" = asan ] && f+=(-fsanitize=address,undefined -fno-sanitize-recover=all)
    "$CXX" "${f[@]}" -c -w "${inc[@]}" "$SRC/common/elf_parser.cpp" -o "$OUT/elf_parser.o"
    "$CXX" "${f[@]}" -Wall -Wextra -Wno-unused-parameter -Wno-invalid-offsetof -Wno-unused-private-field "${inc[@]}" "$HERE/test_main.cpp" "$OUT/elf_parser.o" -ldl -o "$OUT/t"
    "$OUT/t" "$OUT"
done
