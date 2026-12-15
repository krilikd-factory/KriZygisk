#!/usr/bin/env bash
# Host test for the module-callback boundary (loader/src/injector/module_boundary.cpp): a C++
# exception thrown by a module callback comes back as `false` instead of std::terminate, whether
# the module shares the C++ runtime or carries its own static copy (as an Android module does),
# with the caller built like libzygisk (no exceptions, no unwind tables). Also the program
# headers libzygisk reports to a module's unwinder (UnwindOnlyPhdrs). Plain and ASan + UBSan.
#
#   run.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
CXX="${CXX:-clang++}"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_module_boundary_host.XXXXXX")"
trap 'rm -rf "$OUT"' EXIT
"$CXX" -std=c++20 -O1 -shared -fPIC "$HERE/thrower.cpp" -o "$OUT/thrower_shared.so"
"$CXX" -std=c++20 -O1 -shared -fPIC -static-libstdc++ -static-libgcc -Wl,--exclude-libs,ALL \
    "$HERE/thrower.cpp" -o "$OUT/thrower_static.so"
build() { # <out> <flags...>
    local o=$1
    shift
    "$CXX" -std=c++20 -g -Wall -Wextra -Werror "$@" -fexceptions -funwind-tables -c \
        "$SRC/injector/module_boundary.cpp" -o "$o.boundary.o"
    "$CXX" -std=c++20 -g -Wall -Wextra -Werror "$@" -fno-exceptions -fno-unwind-tables \
        -fno-asynchronous-unwind-tables -c "$HERE/test_main.cpp" -o "$o.main.o"
    "$CXX" "$@" "$o.main.o" "$o.boundary.o" -ldl -o "$o"
}
build "$OUT/t" -O2
build "$OUT/t_asan" -O1 -fsanitize=address,undefined -fno-sanitize-recover=all
# Shared first: the host's libgcc personality fills its register table only once its own unwinder
# has run, and aborts on a context from the static copy before that. Android's libunwind calls
# through the thrower's own cursor, so there the order does not matter.
echo "== plain"; "$OUT/t" "$OUT/thrower_shared.so" "$OUT/thrower_static.so"
echo "== asan+ubsan"
ASAN_OPTIONS=detect_leaks=1 "$OUT/t_asan" "$OUT/thrower_shared.so" "$OUT/thrower_static.so"
