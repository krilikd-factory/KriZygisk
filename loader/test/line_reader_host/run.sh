#!/usr/bin/env bash
# Host test for loader/src/include/line_reader.hpp and the parsers on it: same lines as getline(),
# and no text of the file left in the heap, with hygiene.cpp linked in as libzygisk links it.
#
#   run.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
CXX="${CXX:-clang++}"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_line_reader_host.XXXXXX")"
trap 'rm -rf "$OUT"' EXIT
FLAGS=(-std=c++23 -D_GNU_SOURCE -g -Wall -Wextra -I"$SRC/include" -I"$HERE/shim")
"$CXX" "${FLAGS[@]}" -Werror -O2 "$HERE/test_main.cpp" "$SRC/injector/hygiene.cpp" \
    -Wl,--wrap=free -Wl,--wrap=realloc -o "$OUT/t"
"$CXX" "${FLAGS[@]}" -Werror -DNO_HEAP_SCAN -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
    "$HERE/test_main.cpp" -o "$OUT/t_asan"
echo "== plain"; "$OUT/t" "$OUT/f"
echo "== asan+ubsan"; "$OUT/t_asan" "$OUT/f"
