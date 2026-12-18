#!/usr/bin/env bash
# Host test for the names the custom linker gives its mappings (loader/src/linker/vma_name.hpp)
# and for clearing an image's ELF ident bytes (loader/src/linker/hide_ident.hpp),
# plain and under ASan + UBSan, and for the two places in the linker that use them.
#
#   run.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
CXX="${CXX:-clang++}"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_vma_name_host.XXXXXX")"
trap 'rm -rf "$OUT"' EXIT
FLAGS=(-std=c++20 -g -Wall -Wextra -Werror -I"$SRC/linker")
"$CXX" "${FLAGS[@]}" -O2 "$HERE/test_main.cpp" -o "$OUT/t"
"$CXX" "${FLAGS[@]}" -O1 -fsanitize=address,undefined -fno-sanitize-recover=all "$HERE/test_main.cpp" -o "$OUT/t_asan"
echo "== plain"; "$OUT/t"
echo "== asan+ubsan"; "$OUT/t_asan"
# The linker names the whole reservation as soon as it has one, and every executable run once its
# protections are final. Without both, an image is nameless in maps again.
LNK="$SRC/linker/linker.cpp"
grep -q 'linker_vma::SetName(reinterpret_cast<void \*>(map_start_), map_size_, linker_vma::kDataName);' "$LNK"
grep -q 'linker_vma::SetName(reinterpret_cast<void \*>(start), len, linker_vma::NameFor(prot));' "$LNK"
# And it clears the ident bytes while the segments are still writable - before the protections.
grep -q 'HideElfIdent(reinterpret_cast<void \*>(img->map_start_))' "$LNK"
[ "$(grep -n 'HideElfIdent(reinterpret_cast' "$LNK" | cut -d: -f1)" -lt "$(grep -n 'img->SetSegmentProtections()' "$LNK" | cut -d: -f1)" ]
echo "linker wiring: ok"
