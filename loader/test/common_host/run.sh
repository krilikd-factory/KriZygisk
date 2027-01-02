#!/usr/bin/env bash
# Differential host test for loader/src/common (socket I/O, the zygiskd client, the line
# reader, misc helpers): builds the same scenarios against the current C sources and against
# the C++ sources of a reference revision (BASE, default 36da78a, the last C++ version), runs
# both, and requires byte-identical transcripts. The C build also runs under ASan + UBSan.
#
#   run.sh            BASE=<git rev> run.sh            KEEP=1 run.sh (keep the build dir)
#
# Needs: clang, clang++, git (the reference sources come from `git archive`).
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
ROOT="$(git -C "$HERE" rev-parse --show-toplevel)"
BASE="${BASE:-36da78a}"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_common_host.XXXXXX")"
CC="${CC:-clang}"
CXX="${CXX:-clang++}"
[ -n "${KEEP:-}" ] || trap 'rm -rf "$OUT"' EXIT

FLAGS=(-g -O1 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -DNDEBUG -pthread)

# ---- reference (C++) ------------------------------------------------------------------------
mkdir -p "$OUT/old"
git -C "$ROOT" archive "$BASE" loader/src/common loader/src/include | tar -x -C "$OUT/old"
ln -s "$SRC/external" "$OUT/old/loader/src/external"
# Bionic headers pull these in transitively; glibc's do not.
OI=(-I"$OUT/old/loader/src/include" -I"$HERE/shim" -include cstring -include cstdint -include memory)
for f in socket_utils daemon files misc; do
    "$CXX" "${FLAGS[@]}" -std=c++20 -w "${OI[@]}" -c "$OUT/old/loader/src/common/$f.cpp" -o "$OUT/old/$f.o"
done
"$CXX" "${FLAGS[@]}" -std=c++20 -DOLD_IMPL "${OI[@]}" "$HERE/test_main.cpp" "$OUT"/old/*.o -o "$OUT/t_old"

# ---- current (C) ----------------------------------------------------------------------------
NI=(-I"$SRC/include" -I"$HERE/shim")
build_new() { # out-name extra-flags...
    local name=$1
    shift
    local objs=()
    for f in socket_utils daemon files misc; do
        "$CC" "${FLAGS[@]}" "$@" -std=gnu18 -Werror "${NI[@]}" -c "$SRC/common/$f.c" -o "$OUT/$name.$f.o"
        objs+=("$OUT/$name.$f.o")
    done
    "$CXX" "${FLAGS[@]}" "$@" -std=c++20 "${NI[@]}" "$HERE/test_main.cpp" "${objs[@]}" -o "$OUT/$name"
}
build_new t_new
build_new t_asan -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer

# ---- run ------------------------------------------------------------------------------------
# The fake daemon's socket path must fit sun_path (108 bytes), so the work dirs live under a
# short directory. All three runs use the same path, so the transcripts can be compared.
SOCK="$(mktemp -d /tmp/kzc.XXXXXX)"
[ -n "${KEEP:-}" ] || trap 'rm -rf "$OUT" "$SOCK"' EXIT
run() { rm -rf "$SOCK/w" && mkdir "$SOCK/w" && "$@" "$SOCK/w"; }
run "$OUT/t_old" > "$OUT/old.txt"
run "$OUT/t_new" > "$OUT/new.txt"
ASAN_OPTIONS=detect_leaks=1 run "$OUT/t_asan" > "$OUT/asan.txt"

run "$OUT/t_new" extra > "$OUT/extra.txt" 2>&1 || true
fail=0
scenarios=$(grep -c '^== ' "$OUT/new.txt")
# report_module_loads: action 15, reporter "app", 2 entries (modA loaded, mod_b no entry), ack.
want_req="0f0300000000000000617070020000000000000004000000000000006d6f64410105000000000000006d6f645f6203|"
if ! grep -q "daemon: \[conn\]$want_req" "$OUT/extra.txt" || ! grep -A1 '^== report_module_loads$' "$OUT/extra.txt" | grep -q 'result: 1$' \
    || ! grep -A1 '^== report_module_loads_refused$' "$OUT/extra.txt" | grep -q 'result: 0$' || grep -q 'leaked fds: [^0]' "$OUT/extra.txt"; then
    echo "FAIL: ReportModuleLoads request/ack"
    cat "$OUT/extra.txt"
    fail=1
fi
# GetZnPlan: an implausible count yields nothing at once; a short fd payload stops the parse.
if ! grep -A3 '^== zn_plan_implausible_count$' "$OUT/extra.txt" | grep -q 'result: 0:$' \
    || [ "$(sed -n '/^== zn_plan_desync$/,/^== /p' "$OUT/extra.txt" | grep -c 'failed to receive FD')" != 1 ] \
    || ! sed -n '/^== zn_plan_desync$/,/^== /p' "$OUT/extra.txt" | grep -q 'result: 1: \[/m/one.so\]=file(one)'; then
    echo "FAIL: GetZnPlan bounds / desync"
    sed -n '/^== zn_plan_/,$p' "$OUT/extra.txt" | head -40
    fail=1
fi
# CacheMountNamespace: the 5-byte request, then true only on an answer byte of 1.
if ! grep -q 'daemon: \[conn\]0292100000|' "$OUT/extra.txt" || ! grep -A2 '^== cache_ns_ack$' "$OUT/extra.txt" | grep -q 'result: 1$' \
    || ! grep -A3 '^== cache_ns_refused$' "$OUT/extra.txt" | grep -q 'result: 0$' \
    || ! grep -A3 '^== cache_ns_no_answer$' "$OUT/extra.txt" | grep -q 'result: 0$'; then
    echo "FAIL: CacheMountNamespace answer"
    sed -n '/^== cache_ns/,/^== zn_plan/p' "$OUT/extra.txt"
    fail=1
fi
# ReadModulesUid: action 17 + uid 10123; a disallowed entry stays listed with no fd; cost after the code.
mods() { sed -n "/^== $1\$/,/^== /p" "$OUT/extra.txt" | grep -q "$2"; }
if ! mods modules_two 'daemon: \[conn\]118b270000|' || ! mods modules_two 'result: 2: \[alpha\]=file(A)+cloexec \[beta\]=file(B)' \
    || ! mods modules_scoped 'result: 3: \[a\]=file(A)+cloexec \[off\]=-1 \[c\]=file(C)' || ! mods modules_too_many 'result: 0:' \
    || ! mods modules_second_fd_missing 'result: 1: \[a\]=file(A)+cloexec' \
    || ! mods report_module_loads2 'daemon: \[conn\]120300000000000000617070010000000000000004000000000000006d6f644101d2040000|'; then
    echo "FAIL: ReadModulesUid / ReportModuleLoads2"
    sed -n '/^== modules_/,/^== cache_ns/p' "$OUT/extra.txt"
    fail=1
fi
# zkd_xread: socket replies through recv(), not counted in the app's syscr; length 0 does not wait.
if ! grep -A1 '^== xread_not_counted$' "$OUT/extra.txt" | grep -q 'result: m11m21m31m41 syscr+0$' \
    || ! grep -A1 '^== xread_zero_len$' "$OUT/extra.txt" | grep -q 'result: 0 at once$'; then
    echo "FAIL: zkd_xread counted reads / zero length"
    sed -n '/^== xread_/,/^== [^x]/p' "$OUT/extra.txt"
    fail=1
fi
if ! diff -u "$OUT/old.txt" "$OUT/new.txt" > "$OUT/diff.txt"; then
    echo "FAIL: C transcript differs from the C++ reference ($BASE):"
    cat "$OUT/diff.txt"
    fail=1
fi
if ! diff -q "$OUT/new.txt" "$OUT/asan.txt" > /dev/null; then
    echo "FAIL: ASan/UBSan build behaves differently:"
    diff -u "$OUT/new.txt" "$OUT/asan.txt" || true
    fail=1
fi
if grep -q 'CHILD FAILED' "$OUT/new.txt" "$OUT/asan.txt"; then
    echo "FAIL: a scenario crashed"
    grep -B3 'CHILD FAILED' "$OUT/new.txt" "$OUT/asan.txt"
    fail=1
fi
if grep 'leaked fds:' "$OUT/new.txt" | grep -vq 'leaked fds: 0$'; then
    echo "FAIL: descriptor leak"
    grep -B4 'leaked fds: [^0]' "$OUT/new.txt"
    fail=1
fi
[ "$fail" -eq 0 ] && echo "common_host: $scenarios scenarios, C == C++ ($BASE), ASan/UBSan clean; 7 new-request checks, socket reads uncounted"
exit "$fail"
