#!/usr/bin/env bash
# Host test for the traces Zygote keeps mounted (loader/src/injector/zygote_unmount.hpp);
# plain and under ASan + UBSan.
#
#   run.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
CXX="${CXX:-clang++}"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_zygote_unmount_host.XXXXXX")"
trap 'rm -rf "$OUT"' EXIT
FLAGS=(-std=c++20 -g -Wall -Wextra -Werror -I"$SRC/injector")
"$CXX" "${FLAGS[@]}" -O2 "$HERE/test_main.cpp" -o "$OUT/t"
"$CXX" "${FLAGS[@]}" -O1 -fsanitize=address,undefined -fno-sanitize-recover=all "$HERE/test_main.cpp" -o "$OUT/t_asan"
echo "== plain"; "$OUT/t"
echo "== asan+ubsan"; "$OUT/t_asan"
