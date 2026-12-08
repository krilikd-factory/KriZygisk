#!/usr/bin/env bash
# Host test for zkd_module_verdict (loader/src/include/zkd_module_verdict.h): which load result
# a Zygisk module gets once its zygisk_module_entry returned. Built as C++ (as the injector
# uses it) and as C, plain and under ASan + UBSan.
#
#   run.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
CC="${CC:-clang}"
CXX="${CXX:-clang++}"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_module_verdict_host.XXXXXX")"
trap 'rm -rf "$OUT"' EXIT
W=(-g -Wall -Wextra -Werror -I"$SRC/include")
SAN=(-O1 -fsanitize=address,undefined -fno-sanitize-recover=all)
"$CXX" -std=c++20 "${W[@]}" -O2 -x c++ "$HERE/test_main.c" -o "$OUT/t_cxx"
"$CC" -std=gnu18 "${W[@]}" -O2 "$HERE/test_main.c" -o "$OUT/t_c"
"$CXX" -std=c++20 "${W[@]}" "${SAN[@]}" -x c++ "$HERE/test_main.c" -o "$OUT/t_asan"
echo "== C++"; "$OUT/t_cxx"
echo "== C"; "$OUT/t_c"
echo "== asan+ubsan"; "$OUT/t_asan"
