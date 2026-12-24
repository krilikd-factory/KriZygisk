#!/usr/bin/env bash
# Host test for the thread quiesce used around Dobby's code patch and for the checked patch
# itself (loader/src/injector/quiesce.cpp). mprotect is wrapped so the test can refuse it.
#   run.sh   builds plain and ASan+UBSan variants and runs both.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_quiesce.XXXXXX")"
trap 'rm -rf "$OUT"' EXIT
CXX="${CXX:-clang++}"
CC="${CC:-clang}"
inc=(-I"$HERE/shim" -I"$SRC/include" -I"$SRC/injector")
rc=0
# No thread_local in what is linked into libzygisk: emulated TLS (below API 29) leaves a pthread
# key whose destructor points into the unmapped library.
if grep -rnE '^[^/*]*\b(thread_local|__thread)\b' --include='*.c' --include='*.cpp' --include='*.h' --include='*.hpp' \
    "$SRC/injector" "$SRC/linker" "$SRC/common" "$SRC/include"; then
    echo "FAIL thread_local in a libzygisk source"
    rc=1
fi
for v in plain asan; do
    flags=(-g -O1 -pthread -DQUIESCE_NO_DOBBY_WRAP -DNDEBUG)
    [ "$v" = asan ] && flags+=(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    "$CC" "${flags[@]}" -c "$HERE/shim/log_impl.c" -o "$OUT/log_$v.o"
    "$CXX" "${flags[@]}" -std=c++20 -Wall -Wextra "${inc[@]}" -Wl,--wrap=mprotect "$SRC/injector/quiesce.cpp" "$HERE/test_main.cpp" "$OUT/log_$v.o" -o "$OUT/t_$v"
    echo "######## $v ########"
    "$OUT/t_$v" 2>"$OUT/stderr_$v.txt" || rc=1
done
exit $rc
