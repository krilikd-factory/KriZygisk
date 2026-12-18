#!/system/bin/sh
# kz_anon_exec.sh - find out whose code sits in the nameless executable mappings of one process.
#
# Run as root on the phone, while the target app is open:
#   su -c sh /sdcard/Download/kz_anon_exec.sh com.chunqiuzygiskdetector
#   su -c sh /sdcard/Download/kz_anon_exec.sh 12345            (a pid works too)
# Offline (no root, no phone): list the groups in a saved maps dump only:
#   MAPS_FILE=maps.txt sh kz_anon_exec.sh
#
# What it reports, per executable mapping that has no file and no VMA name (and per "[anon:..."
# mapping that claims to be a JIT cache, which in a real ART process is "[anon_shmem:...", never
# "[anon:..."):
#   1. the group of adjacent mappings around it (the PT_LOAD layout of a loaded image);
#   2. library names and other markers found by `strings` in that group (.dynstr keeps a SONAME);
#   3. which *.so on disk has byte-identical code pages (module libs, KriZygisk libs, the app's
#      own libs), by sha256 of 4 KiB pages.
# Nothing is written outside $OUT. Android's /system/bin/sh (mksh) has 32-bit arithmetic, so every
# address computation is done in awk (doubles, exact up to 2^53).

TARGET="$1"
OUT="${OUT:-/data/local/tmp/kz_anon_exec}"
PG=4096
MAX_PAGES=8192   # 32 MiB cap per group dump

if [ -n "$MAPS_FILE" ]; then
    MAPS="$MAPS_FILE"
    PID=""
else
    [ -n "$TARGET" ] || { echo "usage: $0 <pid|package>"; exit 2; }
    case "$TARGET" in
        *[!0-9]*) PID=$(pidof "$TARGET" | awk '{print $1}') ;;
        *) PID="$TARGET" ;;
    esac
    [ -n "$PID" ] && [ -r "/proc/$PID/maps" ] || { echo "no readable process for '$TARGET' (root? app open?)"; exit 1; }
    MAPS="/proc/$PID/maps"
    rm -rf "$OUT" && mkdir -p "$OUT" || exit 1
    cp "$MAPS" "$OUT/maps.txt"
    MAPS="$OUT/maps.txt"   # one consistent snapshot for parsing and dumping
    echo "pid=$PID cmdline=$(tr '\0' ' ' < /proc/$PID/cmdline) kernel=$(uname -r)"
fi

# One line per suspicious group:
#   <first_page> <page_count> <exec_start_hex> <exec_end_hex> <reason> <layout>
GROUPS=$(awk -v PG=$PG -v MAXP=$MAX_PAGES '
function hex(s,   i, c, v) { v = 0; s = tolower(s)
    for (i = 1; i <= length(s); i++) { c = index("0123456789abcdef", substr(s, i, 1)) - 1; v = v * 16 + c }
    return v }
{
    split($1, r, "-"); s[NR] = hex(r[1]); e[NR] = hex(r[2]); p[NR] = $2; ino[NR] = $5
    nm = ""; for (i = 6; i <= NF; i++) nm = nm (i > 6 ? " " : "") $i; name[NR] = nm
}
END {
    for (i = 1; i <= NR; i++) {
        why = ""
        if (substr(p[i], 3, 1) == "x" && ino[i] == 0 && name[i] == "") why = "nameless-exec"
        else if (substr(p[i], 3, 1) == "x" && name[i] ~ /^\[anon:dalvik-jit/) why = "anon-jit-cover"
        if (why == "") continue
        # widen to adjacent nameless/cover anonymous mappings (guard pages included)
        a = i; while (a > 1 && e[a-1] == s[a] && ino[a-1] == 0 && (name[a-1] == "" || name[a-1] ~ /^\[anon:(dalvik-jit|\.bss)/)) a--
        b = i; while (b < NR && s[b+1] == e[b] && ino[b+1] == 0 && (name[b+1] == "" || name[b+1] ~ /^\[anon:(dalvik-jit|\.bss)/)) b++
        lay = ""
        for (k = a; k <= b; k++) lay = lay sprintf("%s:%dK%s ", p[k], (e[k]-s[k])/1024, name[k] == "" ? "" : "(" name[k] ")")
        n = (e[b] - s[a]) / PG; if (n > MAXP) n = MAXP
        printf "%.0f %.0f %s %s %s %s\n", s[a] / PG, n, sprintf("%x", s[i]), sprintf("%x", e[i]), why, lay
    }
}' "$MAPS" | sort -u)

if [ -z "$GROUPS" ]; then
    echo "RESULT: no nameless executable mapping and no [anon:dalvik-jit*] cover in this process"
    exit 0
fi

echo "$GROUPS" | while read -r FIRST COUNT XS XE WHY LAYOUT; do
    echo "== $WHY exec $XS-$XE"
    echo "   layout: $LAYOUT"
done
[ -n "$PID" ] || exit 0

# Candidate libraries: every module and KriZygisk library, plus the target app's own.
CAND="$OUT/candidates.txt"
{
    find /data/adb/modules /data/adb/modules_update -name '*.so' -type f 2>/dev/null
    PKG=$(tr '\0' '\n' < /proc/$PID/cmdline | head -n1 | cut -d: -f1)
    [ -n "$PKG" ] && find /data/app -path "*$PKG*" -name '*.so' -type f 2>/dev/null
} | sort -u > "$CAND"
echo "candidates: $(wc -l < "$CAND") libraries"

# sha256 of every 4 KiB page of every candidate, computed once.
IDX="$OUT/page_index.txt"; : > "$IDX"
while read -r LIB; do
    D="$OUT/split"; rm -rf "$D"; mkdir -p "$D"
    split -a 5 -b $PG "$LIB" "$D/p" 2>/dev/null || { echo "split failed: $LIB"; continue; }
    sha256sum "$D"/p* 2>/dev/null | awk -v lib="$LIB" '{print $1, lib}' >> "$IDX"
done < "$CAND"
rm -rf "$OUT/split"

N=0
echo "$GROUPS" | while read -r FIRST COUNT XS XE WHY LAYOUT; do
    N=$((N + 1))
    BIN="$OUT/group$N.bin"
    dd if="/proc/$PID/mem" of="$BIN" bs=$PG skip="$FIRST" count="$COUNT" 2>/dev/null
    echo "== group $N ($WHY, exec $XS-$XE): dumped $(wc -c < "$BIN") bytes"
    echo "-- strings (names, markers):"
    strings -n 6 "$BIN" 2>/dev/null | grep -E '\.so$|zygisk|kzd|kzmon|lspd|lsposed|vector|keymint|tricky|integrity|riru|magisk|ksu|apatch|dobby|lsplt|bytehook|yuki' \
        | sort | uniq -c | sort -rn | head -n 25
    D="$OUT/gsplit$N"; rm -rf "$D"; mkdir -p "$D"
    split -a 5 -b $PG "$BIN" "$D/p"
    echo "-- byte-identical pages on disk:"
    sha256sum "$D"/p* | awk '$1 != "ad7facb2586fc6e966c004d7d1d16b024f5805ff7cb47c7a85dabd8b48892ca7" {print $1}' \
        | while read -r H; do grep "^$H " "$IDX"; done | awk '{print $2}' | sort | uniq -c | sort -rn | head -n 10
    rm -rf "$D"
    if [ "$(wc -c < "$BIN")" -le 65536 ]; then
        echo "-- bytes (od, repeated lines collapsed to *):"
        od -A x -t x1 "$BIN"
    fi
done
echo "raw dumps and the maps snapshot are in $OUT (delete when done: rm -rf $OUT)"
