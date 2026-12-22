#!/usr/bin/env bash
# Host test of the module linker's __cxa_thread_atexit_impl (loader/src/linker/interpose.cpp): a
# module's thread_local destructor registers without the handle bionic would abort on, runs at
# thread exit, and keeps the image mapped.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
CC="${CC:-clang}"
CXX="${CXX:-clang++}"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_linker_tls.XXXXXX")"
trap 'rm -rf "$OUT"' EXIT
# -nostdlib: the import must resolve to the stand-in in test_main.cpp, not to glibc.
"$CC" -shared -fPIC -O1 -nostdlib "$HERE/lib.c" -o "$OUT/lib.so"
"$CXX" -std=c++23 -fno-rtti -g -O1 -w -D_GNU_SOURCE -DELF_ST_BIND=ELF64_ST_BIND -I"$SRC/include" -I"$SRC/linker" \
    -I"$HERE/../zygiskd_host/shim" -include "$HERE/../elf_sym_host/shim/bionic_elf_compat.h" -rdynamic \
    "$HERE/test_main.cpp" "$SRC"/linker/{linker,relocate,interpose,cfi}.cpp -ldl -pthread -o "$OUT/t"
"$OUT/t" "$OUT/lib.so"
