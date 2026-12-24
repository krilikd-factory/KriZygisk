#!/usr/bin/env bash
# Host check of e2e.sh against a fake adb (selftest/adb): a device where everything works must
# pass, and the same device with KZ_E2E_BREAK=1 (libzygisk.so emptied, nothing injected) must
# fail. It proves the script's reading of logcat and status, not the emulator.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
W="$(mktemp -d "${TMPDIR:-/tmp}/kz_e2e_self.XXXXXX")"; trap 'rm -rf "$W"' EXIT
mkdir -p "$W/bin" "$W/mods" "$W/st"
cp "$HERE/adb" "$W/bin/adb"; chmod +x "$W/bin/adb"
printf '#!/bin/sh\nexit 0\n' > "$W/bin/sleep"; chmod +x "$W/bin/sleep"  # the fake device is never late
python3 - "$W" <<'PY'
import sys, zipfile
w = sys.argv[1]
zipfile.ZipFile(w + '/kz.zip', 'w').writestr('module.prop', 'id=krizygisk\n')
for m in ('zygisk', 'unload', 'zn'):
    zipfile.ZipFile('%s/mods/kz_test_%s.zip' % (w, m), 'w').writestr('module.prop', 'id=kz_test_%s\n' % m)
z = zipfile.ZipFile(w + '/m.apk', 'w')
for a in ('x86_64', 'x86'):
    for b in ('busybox', 'magisk', 'magiskpolicy', 'magiskboot', 'magiskinit'):
        z.writestr('lib/%s/lib%s.so' % (a, b), 'x')
PY
printf '# Boot up\n' > "$W/setup.sh"  # the line e2e.sh adds KriZygisk's SELinux rules before
cd "$W"
run() { PATH="$W/bin:$PATH" FAKE_ST="$W/st" bash "$HERE/../e2e.sh" kz.zip mods m.apk setup.sh "$1" > "$1.log" 2>&1; }
run good || { cat good.log; echo "FAIL e2e.sh fails on a working device"; exit 1; }
[ "$(grep -c '^ok ' good/result.txt)" = 27 ] || { cat good/result.txt; echo "FAIL expected 27 checks"; exit 1; }
# The same device updated from the previous release: four more checks, and the old version's
# monitor still running next to the new one fails the run.
cp kz.zip prev.zip; rm -f st/*
KZ_PREV_ZIP=prev.zip run update || { cat update.log; echo "FAIL the update run fails on a working device"; exit 1; }
[ "$(grep -c '^ok ' update/result.txt)" = 31 ] || { cat update/result.txt; echo "FAIL expected 31 checks with an update"; exit 1; }
rm -f st/*
if FAKE_OLDMON=1 KZ_PREV_ZIP=prev.zip run oldmon; then echo "FAIL two monitors after an update went unnoticed"; exit 1; fi
grep -q '^FAIL update: monitors running: ' oldmon/result.txt || { cat oldmon/result.txt; echo "FAIL oldmon run fails for the wrong reason"; exit 1; }
rm -f st/*
# A slow launch (median over the budget) and a Zygote denial on proc each fail the run.
rm -f st/*
if FAKE_MEDIAN=400000 run slow; then echo "FAIL a launch median over the budget went unnoticed"; exit 1; fi
grep -q '^FAIL launch median 400000 us is over the budget' slow/result.txt || { cat slow/result.txt; echo "FAIL slow run fails for the wrong reason"; exit 1; }
# A Zygote entry point with no table row fails the run; Android 9's missing
# nativeSpecializeAppProcess (no such method before SDK 29) does not.
rm -f st/*
FAKE_SDK=28 FAKE_NOSIG=nativeSpecializeAppProcess run sdk28 || { cat sdk28/result.txt; echo "FAIL Android 9's absent nativeSpecializeAppProcess failed the run"; exit 1; }
rm -f st/*
if FAKE_NOSIG=nativeSpecializeAppProcess run nosig; then echo "FAIL a missing JNI signature went unnoticed"; exit 1; fi
grep -q '^FAIL Zygote JNI signature not in the table: nativeSpecializeAppProcess;' nosig/result.txt || { cat nosig/result.txt; echo "FAIL nosig run fails for the wrong reason"; exit 1; }
rm -f st/*; touch st/avc
if run denied; then echo "FAIL a Zygote denial on proc went unnoticed"; exit 1; fi
grep -q '^FAIL Zygote was denied on a proc or nsfs file' denied/result.txt || { cat denied/result.txt; echo "FAIL denial run fails for the wrong reason"; exit 1; }

rm -f st/*
if KZ_E2E_BREAK=1 run broken; then cat broken.log; echo "FAIL e2e.sh passes with injection broken"; exit 1; fi
grep -q '^FAIL zygote_64_status is not injected' broken/result.txt && grep -q '^FAIL JNI hook' broken/result.txt \
  || { cat broken/result.txt; echo "FAIL the broken run fails for the wrong reason"; exit 1; }
# A module that reports FAIL is caught even when every expected line is there.
rm -f st/*; sed -i 's/log "jni ok getUidForName=4243"/log "jni ok getUidForName=4243"; log "fd FAIL exempt=0"/' bin/adb
if run failing; then echo "FAIL a FAIL line went unnoticed"; exit 1; fi
echo "e2e.sh self-test: ok (working device passes; broken injection, a missing JNI signature, a slow launch, a proc denial and a FAIL line fail)"
