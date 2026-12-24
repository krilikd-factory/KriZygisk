#!/usr/bin/env bash
# K17: time-boxed libFuzzer runs (ASan + UBSan) of KriZygisk's parsers on the host.
#   fuzz_daemon       config.prop switches, mountinfo, zn_modules.txt targets, modules.status,
#                     control-socket request decoding, launch.status (loader/src/daemon)
#   fuzz_elf          znn::ElfImage and ElfParser::ElfImage (loader/src/common), MiniDebugInfo
#   fuzz_config_prop  config_prop::scan (libzygisk's config.prop reader)
#   fuzz_module_prop  the monitor's module.prop reader and writer (AppMonitor::prepare_environment)
#
#   run.sh                  every target for FUZZ_SECONDS (default 60) each
#   FUZZ_SECONDS=600 run.sh [target...]       KEEP=1 keeps the work dir (corpus, crashes)
#
# Seeds are made here (config lines, this host's mountinfo, small ELF libraries with and
# without MiniDebugInfo). A crash, leak or UBSan report fails the run and leaves the input in
# the work dir (printed). Needs clang with libFuzzer (Ubuntu's clang package has it).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
CC="${CC:-clang}" CXX="${CXX:-clang++}"
SECS="${FUZZ_SECONDS:-60}"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_fuzz.XXXXXX")"
[ -n "${KEEP:-}" ] || trap 'rm -rf "$OUT"' EXIT
SAN=(-g -O1 -fno-omit-frame-pointer -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined)
ZD="$HERE/../zygiskd_host"
EXT="$SRC/external"

# --- build --------------------------------------------------------------------------------
"$CC" "${SAN[@]}" -std=gnu18 -D_GNU_SOURCE -DZD_HOST_TEST -DZKSU_VERSION=\"fuzz\" -w \
    -I"$ZD/shim" -I"$SRC/daemon" "$HERE/fuzz_daemon.c" \
    "$SRC/daemon/settings.c" "$SRC/daemon/util.c" "$SRC/daemon/ipc.c" "$ZD/host_shim.c" \
    -Wl,--wrap=syscall -ldl -pthread -o "$OUT/fuzz_daemon"
objs=()
for x in xz_dec_lzma2 xz_dec_stream xz_dec_bcj; do
    "$CC" -g -O1 -fno-omit-frame-pointer -fsanitize=fuzzer-no-link,address,undefined -c -w \
        -DXZ_DEC_DYNALLOC=1 -DXZ_DEC_ANY_CHECK=1 -DXZ_INTERNAL_CRC32=1 \
        -D"noinline_for_stack=__attribute__((noinline))" -DNOINLINE=noinline_for_stack \
        -I"$EXT/lzma" "$EXT/lzma/$x.c" -o "$OUT/$x.o"
    objs+=("$OUT/$x.o")
done
inc=(-I"$HERE/../zn_hook_host/shim" -I"$SRC/include" -I"$EXT/lzma" -include "$HERE/../elf_sym_host/shim/bionic_elf_compat.h")
# -fno-sanitize=alignment: the ELF readers take section headers and symbols straight from the
# file at the offsets it states, which a crafted file can make misaligned. Those inputs are the
# root-owned system libraries, laid out aligned by their linker, and plain unaligned loads are
# legal on every ABI KriZygisk ships (arm64, armv7 without -mstrict-align, x86_64, riscv64 via
# the kernel). Every other UBSan check stays on.
"$CXX" "${SAN[@]}" -fno-sanitize=alignment -std=c++20 -w "${inc[@]}" "$HERE/fuzz_elf.cpp" "$SRC/common/elf_parser.cpp" \
    "$SRC/common/elf_util.cpp" "${objs[@]}" -ldl -o "$OUT/fuzz_elf"
mkdir -p "$OUT/work"
"$CXX" "${SAN[@]}" -std=c++20 -w -DWORK_DIRECTORY="$OUT/work" -I"$SRC/include" \
    "$HERE/fuzz_config_prop.cpp" -o "$OUT/fuzz_config_prop"
# The monitor, built as ptracer_host builds it (its shims; open()/write() of monitor_impl.cpp go
# to host_support.cpp, so the exec gate is a fake). The binary lives in mod/bin/ so that
# get_module_dir() (from /proc/self/exe) is $OUT/mod.
PH="$HERE/../ptracer_host"
PFL=(-std=c++20 -g -O1 -fno-omit-frame-pointer -fsanitize=fuzzer-no-link,address,undefined
     -fno-sanitize-recover=undefined -w -I"$PH/shim" -I"$SRC/include" -I"$SRC/ptracer"
     -include "$PH/shim/host_prelude.h" -DZKSU_VERSION=\"fuzz\")
mkdir -p "$OUT/mobj" "$OUT/mod/bin"
for f in event_loop main monitor_impl stage zygote_abi utils; do
    extra=()
    [ "$f" = main ] && extra=(-Dmain=kz_real_main)
    [ "$f" = monitor_impl ] && extra=(-Dopen=kzt_open -Dwrite=kzt_write)
    "$CXX" "${PFL[@]}" "${extra[@]}" -c "$SRC/ptracer/$f.cpp" -o "$OUT/mobj/$f.o"
done
for f in daemon files misc socket_utils; do
    "$CC" -std=gnu18 -g -O1 -fsanitize=fuzzer-no-link,address,undefined -w -I"$PH/shim" \
        -I"$SRC/include" -include "$PH/shim/host_prelude.h" -c "$SRC/common/$f.c" -o "$OUT/mobj/$f.o"
done
"$CXX" "${PFL[@]}" -Dmain=kzt_host_main -c "$PH/host_support.cpp" -o "$OUT/mobj/host_support.o"
"$CXX" "${SAN[@]}" -std=c++20 -w -I"$PH/shim" -I"$SRC/include" -I"$SRC/ptracer" \
    -include "$PH/shim/host_prelude.h" "$HERE/fuzz_module_prop.cpp" "$OUT"/mobj/*.o \
    -o "$OUT/mod/bin/fuzz_module_prop"
ln -s mod/bin/fuzz_module_prop "$OUT/fuzz_module_prop"

# --- seeds --------------------------------------------------------------------------------
mkdir -p "$OUT/seed_daemon" "$OUT/seed_elf" "$OUT/seed_config_prop" "$OUT/seed_module_prop"
cp "$HERE/../../../module/src/module.prop" "$OUT/seed_module_prop/installed" 2>/dev/null ||
    printf 'id=krizygisk\nname=KriZygisk\nversion=v1\nversionCode=1\ndescription=x\n' > "$OUT/seed_module_prop/installed"
printf 'id=krizygisk\nversionCode=7\ndescription=[Monitor: x] [\xf0\x9f\x9f\xa2 Monitor ok]== d managedFeatures=kernel_umount\r\nupdateJson=u\nmonitor_mode=ptrace\n' \
    > "$OUT/seed_module_prop/status"
printf '\000denylist_mode=1\nzygisk_only=1\r\ndmesg_log=on\n' > "$OUT/seed_daemon/cfg"
{ printf '\001'; head -c 4000 /proc/self/mountinfo; } > "$OUT/seed_daemon/mountinfo"
printf '\002zygote\nname=surfaceflinger\nhyos_spawner\n/system/bin/app_process64\n' > "$OUT/seed_daemon/zn"
printf '\003modA\000bad\nmod\000' > "$OUT/seed_daemon/status"
printf '\004\000\005\000\000\000\000\000\000\000hello\001\007\000\000\000\000\000\000\000\002\001\002\003\004' > "$OUT/seed_daemon/ipc"
printf '\005\012\000\000\000\001\000\000\000\002\000\000\000' > "$OUT/seed_daemon/launch"
printf 'anonymous_memory=1\ncustom_linker=1 \nplt_engine=lsplt\r\n' > "$OUT/seed_config_prop/cfg"
printf 'int fx_local_func(void){return 1;}\nint main(void){return fx_local_func();}\n' > "$OUT/s.c"
"$CC" -shared -fPIC -O1 -Wl,--hash-style=both "$OUT/s.c" -o "$OUT/seed_elf/both.so"
"$CC" -shared -fPIC -O1 -Wl,--hash-style=gnu -Wl,-z,max-page-size=16384 "$OUT/s.c" -o "$OUT/seed_elf/gnu16k.so"
OBJCOPY="$(command -v llvm-objcopy || command -v objcopy || true)"
if [ -n "$OBJCOPY" ] && command -v xz >/dev/null; then
    # MiniDebugInfo: .symtab moved into an xz-compressed .gnu_debugdata, as Android ships it.
    "$OBJCOPY" --only-keep-debug "$OUT/seed_elf/both.so" "$OUT/dbg" 2>/dev/null &&
    "$OBJCOPY" -S --remove-section .gdb_index --remove-section .comment "$OUT/dbg" "$OUT/mini" 2>/dev/null &&
    xz -k -C crc32 "$OUT/mini" && cp "$OUT/seed_elf/both.so" "$OUT/seed_elf/mini.so" &&
    "$OBJCOPY" --strip-all --add-section .gnu_debugdata="$OUT/mini.xz" "$OUT/seed_elf/mini.so" 2>/dev/null || true
fi

# --- run ----------------------------------------------------------------------------------
targets=("$@")
[ ${#targets[@]} -gt 0 ] || targets=(fuzz_daemon fuzz_elf fuzz_config_prop fuzz_module_prop)
fail=0
export KZ_FUZZ_TMP="$OUT/work"
for t in "${targets[@]}"; do
    s=${t#fuzz_}
    mkdir -p "$OUT/corpus_$s" "$OUT/crash_$s"
    echo "== $t for ${SECS}s"
    if ! "$OUT/$t" -max_total_time="$SECS" -max_len=65536 -timeout=10 -rss_limit_mb=2048 \
            -artifact_prefix="$OUT/crash_$s/" -print_final_stats=1 "$OUT/corpus_$s" "$OUT/seed_$s" \
            > "$OUT/$t.log" 2>&1; then
        fail=1
        tail -n 60 "$OUT/$t.log"
        echo "FAIL $t: input kept in $OUT/crash_$s (run with KEEP=1 to keep it)"
    else
        grep -E '^stat::number_of_executed_units|^stat::peak_rss_mb' "$OUT/$t.log" | tr '\n' ' '; echo
    fi
done
[ "$fail" = 0 ] && echo "fuzz: every target ran ${SECS}s without a finding"
exit "$fail"
