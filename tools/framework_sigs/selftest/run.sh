#!/usr/bin/env bash
# Self-test of sysimg_sigs.py's dex path: compiles a Zygote stub with the android16 natives
# (javac + d8 from build-tools), reads it back with --dex and expects the aosp-16.0.0_r1 rows of
# loader/test/jni_sigs_host/platforms.txt, then the "NEW" exit against a table without them.
# Needs a JDK and $ANDROID_HOME/build-tools; nothing is downloaded. stream_test.py first: the
# image ZIP reader over a streamed ZIP; ota_test.py: the Pixel OTA payload reader, native checks.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"; ROOT="$(cd "$HERE/../../.." && pwd)"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/sysimg_sigs_selftest.XXXXXX")"; trap 'rm -rf "$OUT"' EXIT
python3 -I "$HERE/stream_test.py"
python3 -I "$HERE/ota_test.py"
BT="$(ls -d "$ANDROID_HOME"/build-tools/* | sort -V | tail -1)"
javac -source 8 -target 8 -nowarn -d "$OUT/classes" "$HERE/com/android/internal/os/Zygote.java" 2>/dev/null
"$BT/d8" --output "$OUT" "$OUT/classes/com/android/internal/os/Zygote.class"
TABLE="$ROOT/loader/test/jni_sigs_host/platforms.txt"
got="$(python3 -I "$HERE/../sysimg_sigs.py" --dex "$OUT/classes.dex" --known "$TABLE" | cut -d'|' -f3,4)"
want="$(grep '^aosp-16.0.0_r1|' "$TABLE" | cut -d'|' -f3,4)"
[ "$got" = "$want" ] || { printf 'FAIL sysimg_sigs --dex:\n%s\nexpected:\n%s\n' "$got" "$want"; exit 1; }
grep -v '|nativeForkSystemServer|' "$TABLE" > "$OUT/table.txt"
rc=0; python3 -I "$HERE/../sysimg_sigs.py" --dex "$OUT/classes.dex" --known "$OUT/table.txt" >/dev/null 2>&1 || rc=$?
[ "$rc" = 3 ] || { echo "FAIL --known: exit $rc for a missing signature, expected 3"; exit 1; }
echo "sysimg_sigs self-test: ok"
