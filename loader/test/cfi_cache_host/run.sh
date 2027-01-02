#!/usr/bin/env bash
# Host test of the CFI shadow range that libzygisk remembers (loader/src/injector/clean.cpp):
# found once in the Zygote before its first fork, a child's module registration reads no
# /proc/self/maps, and a range the remembered shadow does not cover still scans again.
# clean.cpp as a whole needs Android headers, so its CFI part is cut out and built alone.
#
#   run.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
CXX="${CXX:-clang++}"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_cfi_cache_host.XXXXXX")"
trap 'rm -rf "$OUT"' EXIT
CLEAN="$SRC/injector/clean.cpp"
# From the page helpers up to clear_cfi_shadow_for_unmap, which needs lsplt.
sed -n '/^static size_t page_size() {$/,/^void clear_cfi_shadow_for_unmap/p' "$CLEAN" | sed '$d' > "$OUT/cfi_part.inc"
grep -q 'void prime_cfi_shadow()' "$OUT/cfi_part.inc"
grep -q 'uint64_t register_cfi_unchecked' "$OUT/cfi_part.inc"
FLAGS=(-std=c++23 -D_GNU_SOURCE -g -Wall -Wextra -Wno-unused-function -I"$SRC/include" -I"$SRC/linker"
    -I"$HERE/../zygiskd_host/shim" -include "$HERE/../elf_sym_host/shim/bionic_elf_compat.h" -I"$OUT")
"$CXX" "${FLAGS[@]}" -O1 "$HERE/test_main.cpp" "$SRC/linker/cfi.cpp" -Wl,--wrap=open -o "$OUT/t"
"$CXX" "${FLAGS[@]}" -O1 -fsanitize=address,undefined -fno-sanitize-recover=all "$HERE/test_main.cpp" \
    "$SRC/linker/cfi.cpp" -Wl,--wrap=open -o "$OUT/t_asan"
for t in t t_asan; do
    "$OUT/$t" primed "$OUT/maps.$t"
    "$OUT/$t" unprimed "$OUT/maps.$t"
done
# The Zygote primes it in fork_pre, right before its own fork.
MOD="$SRC/injector/module.cpp"
prime=$(grep -n '^    prime_cfi_shadow();$' "$MOD" | cut -d: -f1)
fork=$(grep -n '^    pid = old_fork();$' "$MOD" | cut -d: -f1)
[ -n "$prime" ] && [ -n "$fork" ] && [ "$prime" -lt "$fork" ]
echo "cfi_cache_host: ok (plain, asan+ubsan; fork_pre wiring)"
