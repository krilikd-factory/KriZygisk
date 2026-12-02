#!/usr/bin/env bash
# Differential host test for the ZN hook chain containers (loader/src/include/zn_chain.hpp):
# ChainMap against std::map and pushFront against vector::insert(begin()), on random
# operation sequences; plain and under ASan + UBSan (with the leak check).
#
#   run.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
CXX="${CXX:-clang++}"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_zn_chain_host.XXXXXX")"
trap 'rm -rf "$OUT"' EXIT
FLAGS=(-std=c++20 -g -Wall -Wextra -Werror -I"$SRC/include")
"$CXX" "${FLAGS[@]}" -O2 "$HERE/test_main.cpp" -o "$OUT/t"
"$CXX" "${FLAGS[@]}" -O1 -fsanitize=address,undefined -fno-sanitize-recover=all "$HERE/test_main.cpp" -o "$OUT/t_asan"
echo "== plain"; "$OUT/t"
echo "== asan+ubsan"; ASAN_OPTIONS=detect_leaks=1 "$OUT/t_asan"
