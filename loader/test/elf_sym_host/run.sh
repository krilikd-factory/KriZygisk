#!/usr/bin/env bash
# Differential host test for libzygisk's two ELF symbol resolvers, ElfParser::ElfImage
# (common/elf_parser.cpp) and znn::ElfImage (common/elf_util.cpp, with .gnu_debugdata).
#
# Builds ELF fixtures (GNU hash, SYSV hash, both; 4 KB and 16 KB PT_LOAD alignment; .symtab
# stripped; MiniDebugInfo with CRC32 and CRC64 xz checks; no section headers; damaged copies),
# runs the same queries with the current sources and with those of a reference revision (BASE,
# default b2c6b9c), on 64-bit and, when the compiler can target it, 32-bit x86, plus real system
# libraries (libc, libstdc++, the dynamic loader), and requires identical transcripts. The
# current sources also run under ASan + UBSan.
#
# One documented difference: ElfParser's findSymbolNameByPrefix with more than one match
# (lines tagged AMBIG). The reference answered in unordered_map order (any of the matches); the
# current sources answer with the first match in .symtab order. run.sh checks exactly that.
#
#   run.sh            BASE=<rev> run.sh            KEEP=1 run.sh
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
ROOT="$(git -C "$HERE" rev-parse --show-toplevel)"
BASE="${BASE:-b2c6b9c}"
CC="${CC:-clang}"
CXX="${CXX:-clang++}"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_elf_sym_host.XXXXXX")"
[ -n "${KEEP:-}" ] || trap 'rm -rf "$OUT"' EXIT
OBJCOPY="$(command -v llvm-objcopy || command -v objcopy)"
SHIM="$HERE/../zn_hook_host/shim"
EXT="$SRC/external"

git -C "$ROOT" archive "$BASE" loader/src/common/elf_parser.cpp loader/src/common/elf_util.cpp \
    loader/src/include | tar -x -C "$OUT"
mv "$OUT/loader/src" "$OUT/old" && rm -rf "$OUT/loader"
ln -s "$SRC/external" "$OUT/old/external"

# ---- fixtures -------------------------------------------------------------------------------
# fixtures <dir> <cc-flags...>: one library per variant, each with its own soname (glibc would
# hand back an already loaded library of the same soname).
fixtures() {
    local d=$1
    shift
    mkdir -p "$d"
    local base=(-shared -fPIC -O1 -fuse-ld=lld "$@" "$HERE/fixtures/sym_a.c" "$HERE/fixtures/sym_b.c")
    lib() { "$CC" "${base[@]}" -Wl,-soname,"$1" "${@:2}" -o "$d/$1"; }
    lib libsym_both.so -Wl,--hash-style=both
    lib libsym_gnu.so -Wl,--hash-style=gnu
    lib libsym_sysv.so -Wl,--hash-style=sysv
    lib libsym_16k.so -Wl,--hash-style=gnu -Wl,-z,max-page-size=16384 -Wl,-z,separate-loadable-segments
    lib libsym_stripped.so
    "$OBJCOPY" --strip-all "$d/libsym_stripped.so"
    for check in crc32 crc64; do
        local so="libsym_mini_$check.so"
        lib "$so"
        # MiniDebugInfo as Android builds it: .symtab of a symbols-only copy, xz-compressed into
        # .gnu_debugdata of the stripped library.
        "$OBJCOPY" --only-keep-debug "$d/$so" "$d/$so.mini"
        "$OBJCOPY" --strip-debug -R .comment "$d/$so.mini"
        xz -q --check="$check" -c "$d/$so.mini" > "$d/$so.mini.xz"
        "$OBJCOPY" --strip-all "$d/$so"
        "$OBJCOPY" --add-section .gnu_debugdata="$d/$so.mini.xz" "$d/$so"
    done
    lib libsym_noshdr.so
    python3 - "$d" <<'PY'
import os, struct, sys
d = sys.argv[1]
def patch(src, dst, fn):
    b = bytearray(open(os.path.join(d, src), "rb").read())
    fn(b)
    open(os.path.join(d, dst), "wb").write(b)
def layout(b):
    is64 = b[4] == 2
    return is64, (0x28, 0x3c, 0x3e, 0x30) if is64 else (0x20, 0x30, 0x32, 0x2e)
def no_shdr(b):  # e_shoff = e_shnum = e_shstrndx = 0
    is64, (shoff, shnum, shstrndx, _) = layout(b)
    struct.pack_into("<Q" if is64 else "<I", b, shoff, 0)
    struct.pack_into("<H", b, shnum, 0)
    struct.pack_into("<H", b, shstrndx, 0)
patch("libsym_noshdr.so", "libsym_noshdr.so", no_shdr)
# Damaged copies of libsym_both.so, parsed by znn::ElfImage against the loaded original.
def shdr_past_eof(b):
    is64, (shoff, *_rest) = layout(b)
    struct.pack_into("<Q" if is64 else "<I", b, shoff, len(b) + 64)
patch("libsym_both.so", "copy_shdr_past_eof.so", shdr_past_eof)
def symtab_past_eof(b):
    is64, (shoff, shnum, _s, shentsize) = layout(b)
    off = struct.unpack_from("<Q" if is64 else "<I", b, shoff)[0]
    n = struct.unpack_from("<H", b, shnum)[0]
    es = struct.unpack_from("<H", b, shentsize)[0]
    for i in range(n):
        h = off + i * es
        if struct.unpack_from("<I", b, h + 4)[0] == 2:  # SHT_SYMTAB: sh_offset beyond the file
            struct.pack_into("<Q" if is64 else "<I", b, h + (0x18 if is64 else 0x10), len(b) + 4096)
patch("libsym_both.so", "copy_symtab_past_eof.so", symtab_past_eof)
open(os.path.join(d, "copy_truncated.so"), "wb").write(
    open(os.path.join(d, "libsym_both.so"), "rb").read()[:64])
PY
}

# ---- harness --------------------------------------------------------------------------------
build() { # <out> <src-root> <flags...>
    local o=$1 s=$2
    shift 2
    mkdir -p "$o"
    local f=(-g -O1 -fno-omit-frame-pointer "$@")
    local inc=(-I"$SHIM" -I"$s/include" -I"$EXT/lzma" -include "$HERE/shim/bionic_elf_compat.h")
    local objs=()
    for x in xz_dec_lzma2 xz_dec_stream xz_dec_bcj; do
        "$CC" "${f[@]}" -c -w -DXZ_DEC_DYNALLOC=1 -DXZ_DEC_ANY_CHECK=1 -DXZ_INTERNAL_CRC32=1 \
            -D"noinline_for_stack=__attribute__((noinline))" -DNOINLINE=noinline_for_stack \
            -I"$EXT/lzma" "$EXT/lzma/$x.c" -o "$o/$x.o"
        objs+=("$o/$x.o")
    done
    for x in elf_parser elf_util; do
        "$CXX" "${f[@]}" -std=c++20 -c -w "${inc[@]}" "$s/common/$x.cpp" -o "$o/$x.o"
        objs+=("$o/$x.o")
    done
    "$CXX" "${f[@]}" -std=c++20 -Wall -Wextra -Wno-unused-parameter -c "${inc[@]}" \
        "$HERE/test_main.cpp" -o "$o/test_main.o"
    "$CXX" "${f[@]}" "$o/test_main.o" "${objs[@]}" -ldl -o "$o/t"
}

LIBS=(libsym_both.so libsym_gnu.so libsym_sysv.so libsym_16k.so libsym_stripped.so
      libsym_mini_crc32.so libsym_mini_crc64.so libsym_noshdr.so
      libsym_both.so@copy_shdr_past_eof.so libsym_both.so@copy_symtab_past_eof.so
      libsym_both.so@copy_truncated.so sys:libc.so.6 sys:libstdc++.so.6)

fail=0
# compare <name> <old.txt> <new.txt>
compare() {
    local n=$1 a=$2 b=$3
    if ! grep -q '^RESULT bad=0$' "$b"; then
        echo "FAIL $n: the current sources report failures"; grep -E '^FAIL|dlopen failed' "$b" | head; fail=1
    fi
    if ! diff <(grep -v '^AMBIG ' "$a") <(grep -v '^AMBIG ' "$b") > "$OUT/$n.diff"; then
        echo "FAIL $n: transcripts differ from $BASE"; head -20 "$OUT/$n.diff"; fail=1
    fi
    # AMBIG: the reference gave one of the matches (hash order), the current sources the exact
    # name, else the first "prefix." (ThinLTO suffix), else the first prefix match - each among
    # defined FUNC/OBJECT symbols with a size in .symtab order, read here with llvm-readelf.
    if ! python3 - "$a" "$b" "$OUT/$n/fx" > "$OUT/$n.ambig" <<'PY'; then
import subprocess, sys
old_t, new_t, fx = sys.argv[1:]
def lines(p):
    return {(l.split()[1], l.split()[4]): l.split(" -> ", 1)[1].strip() for l in open(p) if l.startswith("AMBIG ")}
old, new = lines(old_t), lines(new_t)
def matches(lib, prefix):
    out = subprocess.run(["llvm-readelf", "-s", "--wide", f"{fx}/{lib}"], capture_output=True, text=True).stdout
    found, in_symtab = [], False
    for l in out.splitlines():
        if l.startswith("Symbol table"):
            in_symtab = "'.symtab'" in l
            continue
        f = l.split()
        if not in_symtab or len(f) < 8 or not f[0].endswith(":"):
            continue
        if f[6] != "UND" and f[3] in ("FUNC", "OBJECT") and int(f[2], 0) > 0 and f[7].startswith(prefix):
            found.append(f[7])
    pref = [n for n in found if n == prefix] + [n for n in found if n.startswith(prefix + ".")] + found
    return [f"'{n}'" for n in dict.fromkeys(pref)] or ["''"]
bad = 0
for key, got in sorted(new.items()):
    m = matches(*key)
    if got != m[0]:
        print(f"FAIL {key[0]} prefix {key[1]}: {got}, want {m[0]} (exact, then a '.' suffix, then the first .symtab match)"); bad = 1
    if old.get(key) not in m:
        print(f"FAIL {key[0]} prefix {key[1]}: reference gave {old.get(key)}, not one of {m}"); bad = 1
    print(f"ok {key[0]} {key[1]}: {got} (reference {old.get(key)}, matches {len(m)})")
sys.exit(bad)
PY
        grep FAIL "$OUT/$n.ambig"; fail=1
    fi
    echo "$n: $(grep -vc '^AMBIG ' "$b") lines identical to $BASE, $(grep -c '^AMBIG ' "$b") AMBIG checked"
}

run_arch() { # <name> <flags...>
    local n=$1
    shift
    fixtures "$OUT/$n/fx" "$@"
    build "$OUT/$n/old" "$OUT/old" "$@"
    build "$OUT/$n/new" "$SRC" "$@"
    local sys=("${LIBS[@]}")
    if [ "$n" = x86_64 ]; then sys+=(sys:ld-linux-x86-64.so.2); else sys+=(sys:ld-linux.so.2); fi
    (cd / && "$OUT/$n/old/t" "$OUT/$n/fx" "${sys[@]}") > "$OUT/$n.old.txt" || true
    (cd / && "$OUT/$n/new/t" "$OUT/$n/fx" "${sys[@]}") > "$OUT/$n.new.txt" || true
    compare "$n" "$OUT/$n.old.txt" "$OUT/$n.new.txt"
    if [ "$n" = x86_64 ]; then
        build "$OUT/$n/asan" "$SRC" "$@" -fsanitize=address,undefined -fno-sanitize-recover=all
        (cd / && ASAN_OPTIONS=detect_leaks=1 "$OUT/$n/asan/t" "$OUT/$n/fx" "${sys[@]}") \
            > "$OUT/$n.asan.txt" 2>&1 || true
        # ASan interposes malloc, free and fopen, so dlsym answers differ for libc there.
        local skip='^RESULT|^sys:.* ElfParser find '
        if ! cmp -s <(grep -Ev "$skip" "$OUT/$n.new.txt") <(grep -Ev "$skip" "$OUT/$n.asan.txt") ||
            ! grep -q '^RESULT bad=0$' "$OUT/$n.asan.txt"; then
            echo "FAIL $n asan"; grep -m5 -E 'ERROR|runtime error|FAIL' "$OUT/$n.asan.txt"; fail=1
        else
            echo "$n asan: clean, same transcript"
        fi
    fi
}

run_arch x86_64
if echo 'int main(void){return 0;}' | "$CXX" -m32 -x c++ - -o "$OUT/m32" 2>/dev/null && "$OUT/m32"; then
    run_arch i386 -m32
else
    echo "SKIP i386: $CXX cannot build and run -m32 programs here (install gcc-multilib g++-multilib)"
fi
[ "$fail" = 0 ] && echo "PASS elf_sym_host" || { echo "FAIL elf_sym_host (OUT=$OUT)"; KEEP=1; trap - EXIT; }
exit "$fail"
