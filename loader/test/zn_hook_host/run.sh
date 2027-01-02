#!/usr/bin/env bash
# Host test harness for the ZN pltHook chain manager (loader/src/injector/zn_hook.cpp).
#
# Builds the real zn_hook.cpp together with the real (pinned) LSPlt and YukiPLT
# sources for the host (x86_64 Linux/glibc), plus ELF fixtures, and runs the tests.
# ByteHook and Dobby are stand-ins (test_main.cpp, shim/dobby_impl.cpp): the real ByteHook
# is NOT exercised here.
#
#   run.sh [plain|asan|all] [test-filter]     default: all
#
# Env: OUT (build dir, default: a fresh dir under ${TMPDIR:-/tmp}), CC/CXX (clang).
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
EXT="$SRC/external"
ZN_HOOK_SRC="${ZN_HOOK_SRC:-$SRC/injector/zn_hook.cpp}"   # override: compare another revision
LSPLT_DIR="${LSPLT_DIR:-$EXT/lsplt}"                      # override: another LSPlt checkout
OUT="${OUT:-$(mktemp -d "${TMPDIR:-/tmp}/zn_hook_host.XXXXXX")}"
CC="${CC:-clang}"
CXX="${CXX:-clang++}"
MODE="${1:-all}"
FILTER="${2:-}"
mkdir -p "$OUT/fx"

# ---- fixtures -------------------------------------------------------------
# -z rodynamic: glibc then leaves .dynamic untouched (bionic never rewrites it; glibc
# otherwise relocates d_ptr in place, which LSPlt does not expect).
FXF=(-shared -fPIC -O1 -fuse-ld=lld -Wl,-z,now -Wl,-z,max-page-size=4096 -Wl,-z,rodynamic)
"$CC" "${FXF[@]}" "$HERE/fixtures/fx_target.c" -o "$OUT/fx/libfx_target.so"
user() { # name tag [extra flags...]
    local name=$1 tag=$2
    shift 2
    "$CC" "${FXF[@]}" -DFX_TAG="$tag" "$@" "$HERE/fixtures/fx_user.c" \
        -L"$OUT/fx" -lfx_target -Wl,-rpath,'$ORIGIN' -o "$OUT/fx/$name"
}
user libfx_user_a.so 1
user libfx_user_b.so 2
user libfx_reload.so 3
user libfx_noplt.so 6 -fno-plt
user libfx_pointer.so 8 -DFX_POINTER
user libfx_c1.so 4
user libfx_c2.so 5
# APS2 (DT_ANDROID_RELA) importer: not loadable by glibc; parsed from memory only.
user libfx_aps2.so 7 -fno-plt -Wl,--pack-dyn-relocs=android
llvm-readelf -r "$OUT/fx/libfx_aps2.so" | awk '/R_X86_64_GLOB_DAT/ && / fx_target/ {print $1}' \
    > "$OUT/fx/aps2_fx_target.off"
test -s "$OUT/fx/aps2_fx_target.off"
# container.bin: two libraries inside one file, like uncompressed libs in an APK.
python3 - "$OUT/fx" <<'PY'
import sys, os
d = sys.argv[1]
a = open(os.path.join(d, "libfx_c1.so"), "rb").read()
b = open(os.path.join(d, "libfx_c2.so"), "rb").read()
assert len(a) <= 0x40000
open(os.path.join(d, "container.bin"), "wb").write(a + b"\0" * (0x40000 - len(a)) + b)
PY

# ---- harness --------------------------------------------------------------
YUKI_SRCS=$(sed -n 's|.*"${CMAKE_CURRENT_LIST_DIR}/../\(src/[a-z_]*\.cpp\)".*|\1|p' \
    "$EXT/yukiplt/cmake/YukiPLTSources.cmake")
WRAPS=(-Wl,--wrap=mprotect -Wl,--wrap=syscall -Wl,--wrap=fopen -Wl,--wrap=open
       -Wl,--wrap=openat -Wl,--wrap=pthread_mutex_unlock)

build() { # variant extra-flags...
    local v=$1
    shift
    local o="$OUT/$v"
    mkdir -p "$o"
    local common=(-g -O1 -fno-omit-frame-pointer "$@")
    local objs=()
    for f in xz_dec_lzma2.c xz_dec_stream.c xz_dec_bcj.c; do
        "$CC" "${common[@]}" -c -w -DXZ_DEC_DYNALLOC=1 -DXZ_DEC_ANY_CHECK=1 -DXZ_INTERNAL_CRC32=1 \
            -D"noinline_for_stack=__attribute__((noinline))" -DNOINLINE=noinline_for_stack -I"$EXT/lzma" \
            "$EXT/lzma/$f" -o "$o/${f%.c}.o"
        objs+=("$o/${f%.c}.o")
    done
    for f in $YUKI_SRCS; do
        local n
        n=$(basename "$f" .cpp)
        "$CXX" "${common[@]}" -std=c++20 -c -DYUKIPLT_STATIC=1 -fno-exceptions -fvisibility=hidden \
            -Wno-unused-parameter -I"$EXT/yukiplt/include" -I"$EXT/yukiplt/src" \
            "$EXT/yukiplt/$f" -o "$o/yuki_$n.o"
        objs+=("$o/yuki_$n.o")
    done
    local LS="$LSPLT_DIR/lsplt/src/main/jni" src
    cmake -DIN="$LS/lsplt.cc" -DOUT="$o/lsplt.cc" -P "$EXT/lsplt_restore.cmake"
    for f in lsplt.cc elf_util.cc; do
        src="$LS/$f"; [ "$f" = lsplt.cc ] && src="$o/lsplt.cc"
        "$CXX" "${common[@]}" -std=c++20 -c -w -include cstdint -include memory -include cstdio -include "$HERE/shim/android_elf.h" -I"$HERE/shim" -I"$LS/include" -I"$LS" "$src" \
            -o "$o/lsplt_${f%.cc}.o"
        objs+=("$o/lsplt_${f%.cc}.o")
    done
    local inc=(-I"$HERE/shim" -I"$SRC/include" -I"$SRC/injector" -I"$LS/include"
               -I"$EXT/yukiplt/include" -I"$EXT/lzma" -DYUKIPLT_STATIC=1)
    "$CXX" "${common[@]}" -std=c++23 -c -Wall -Wextra -Wno-unused-parameter "${inc[@]}" \
        "$ZN_HOOK_SRC" -o "$o/zn_hook.o"
    "$CXX" "${common[@]}" -std=c++23 -c -w "${inc[@]}" "$SRC/common/elf_util.cpp" -o "$o/elf_util.o"
    # Dobby is shimmed here, so the DobbyCodePatch wrapper is left out; quiesce has its own test.
    "$CXX" "${common[@]}" -std=c++23 -c -Wall -Wextra -DQUIESCE_NO_DOBBY_WRAP "${inc[@]}" \
        "$SRC/injector/quiesce.cpp" -o "$o/quiesce.o"
    "$CXX" "${common[@]}" -std=c++23 -c -Wall "${inc[@]}" "$HERE/shim/shim_impl.cpp" -o "$o/shim.o"
    "$CXX" "${common[@]}" -std=c++23 -c -Wall "${inc[@]}" "$HERE/shim/dobby_impl.cpp" -o "$o/dobby.o"
    "$CXX" "${common[@]}" -std=c++23 -c -Wall "${inc[@]}" "$HERE/test_main.cpp" -o "$o/test_main.o"
    "$CXX" "${common[@]}" "${WRAPS[@]}" "$o/test_main.o" "$o/zn_hook.o" "$o/quiesce.o" "$o/elf_util.o" \
        "$o/shim.o" "$o/dobby.o" "${objs[@]}" -ldl -lpthread -o "$o/zn_hook_host_test"
}

rc=0
run() { # variant
    echo "######## $1 ########"
    "$OUT/$1/zn_hook_host_test" "$OUT/fx" $FILTER || rc=1
}
case "$MODE" in
plain | all)
    build plain
    run plain
    ;;&
asan | all)
    # -fno-sanitize=function: that check reads 8 bytes before every indirect-call target
    # for a type signature; the RX stubs zn_hook hands out start at a page boundary.
    build asan -fsanitize=address,undefined -fno-sanitize=function -fno-sanitize-recover=undefined
    ASAN_OPTIONS=detect_stack_use_after_return=1:detect_leaks=0 run asan
    ;;
esac
echo "OUT=$OUT"
exit $rc
