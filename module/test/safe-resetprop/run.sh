#!/bin/sh
# Host tests for module/src/safe-resetprop.sh with a journaling mock resetprop/getprop.
# shellcheck disable=SC2015  # "ok ... || bad ...": ok() and bad() always succeed
# Every read and write the script makes is logged; the assertions are on that journal.
# Usage: sh module/test/safe-resetprop/run.sh [shell]   (default: sh; mksh/dash/bash work)
set -u
HERE=$(CDPATH="" cd -- "$(dirname -- "$0")" && pwd)
SCRIPT="$HERE/../../src/safe-resetprop.sh"
SHELL_UNDER_TEST="${1:-sh}"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
umask 0 # what the root manager starts boot scripts with; case 13 checks the files they leave
PASS=0; FAIL=0
ok() { PASS=$((PASS + 1)); echo "PASS $*"; }
bad() { FAIL=$((FAIL + 1)); echo "FAIL $*"; }

mkdir -p "$T/bin"
# props db: one "key=value" per line. The mock never evaluates a value.
cat > "$T/bin/resetprop" <<'EOF'
#!/bin/sh
DB="$MOCK_DB"; LOG="$MOCK_LOG"
if [ "${1:-}" = -n ]; then
  echo "WRITE $2=$3" >> "$LOG"
  [ -n "${MOCK_FAIL_WRITE:-}" ] && exit 1
  [ -n "${MOCK_WRITE_NOOP:-}" ] && exit 0
  grep -v "^$2=" "$DB" > "$DB.n" 2>/dev/null; printf '%s=%s\n' "$2" "$3" >> "$DB.n"; mv "$DB.n" "$DB"
  exit 0
fi
echo "READ $1" >> "$LOG"
line=$(grep -m1 "^$1=" "$DB") || exit 1
printf '%s\n' "${line#*=}"
EOF
cat > "$T/bin/getprop" <<'EOF'
#!/bin/sh
line=$(grep -m1 "^$1=" "$MOCK_DB") || { echo; exit 0; }
v="${line#*=}"
[ -n "${MOCK_MISMATCH_KEY:-}" ] && [ "$1" = "$MOCK_MISMATCH_KEY" ] && v="x$v"
[ -n "${MOCK_GP_FORCE:-}" ] && [ "$1" = "${MOCK_GP_FORCE%%=*}" ] && v="${MOCK_GP_FORCE#*=}"
[ -n "${MOCK_GP_EMPTY:-}" ] && case "$1" in ro.debuggable|ro.secure|ro.adb.secure|ro.force.debuggable) v="" ;; esac
printf '%s\n' "$v"
EOF
chmod 755 "$T/bin/resetprop" "$T/bin/getprop"

ONEPLUS="ro.product.manufacturer=OnePlus
ro.product.brand=OnePlus
ro.product.vendor.manufacturer=OnePlus
ro.product.vendor.brand=OnePlus
sys.boot_completed=1"

# setup NAME DEVICE_PROPS EXTRA_PROPS CONFIG_TEXT
setup() {
  C="$T/$1"; rm -rf "$C"; mkdir -p "$C/work" "$C/proc/sys/kernel/random"
  echo "11111111-2222-3333-4444-555555555555" > "$C/proc/sys/kernel/random/boot_id"
  printf '%s\n%s\n' "$2" "$3" > "$C/db"
  printf '%s' "$4" > "$C/work/config.prop"
  : > "$C/log"
}
run() {  # ACTION [ARG] - env MOCK_* passed through
  MOCK_DB="$C/db" MOCK_LOG="$C/log" SRP_WORK_DIR="$C/work" SRP_PROC="$C/proc" SRP_SAFE_MARK="$C/safe_mode" \
    PATH="$T/bin:$PATH" "$SHELL_UNDER_TEST" "$SCRIPT" "$@" > "$C/out" 2>&1
}
st() { sed -n "s/^$1=//p" "$C/work/safe-resetprop.status" 2>/dev/null; }
writes() { grep -c '^WRITE' "$C/log"; }
reads() { grep -c '^READ' "$C/log"; }
FORBIDDEN_RE='WRITE (ro\.boot\.|ro\.vendor\.boot\.|vendor\.boot\.|ro\.bootmode|ro\.build\.|ro\.oem_unlock|sys\.oem_unlock|ro\.is_ever_orange|ro\.secureboot|persist\.|ro\.product\.|ro\.serialno|ro\.warranty|ro\.vendor\.warranty)'
DEBUG_PROPS="ro.debuggable=1
ro.secure=0
ro.adb.secure=0
ro.force.debuggable=1"

# 1. Supported OnePlus: only the exact allowlisted pairs are written.
setup t1 "$ONEPLUS" "$DEBUG_PROPS" "safe_resetprop=1
"
run boot
w=$(grep '^WRITE' "$C/log" | sort | tr '\n' ' ')
[ "$w" = "WRITE ro.adb.secure=1 WRITE ro.debuggable=0 WRITE ro.force.debuggable=0 WRITE ro.secure=1 " ] && [ "$(st state)" = applied ] && [ "$(st applied)" = 4 ] \
  && ok "1 OnePlus: exactly the four allowlisted pairs, read back, state=applied" || bad "1 writes=[$w] state=$(st state)"

# 2. Non-OnePlus, unknown and conflicting identities: zero writes.
for case in "samsung|ro.product.manufacturer=samsung
ro.product.brand=samsung
sys.boot_completed=1|unsupported_device" "unknown|sys.boot_completed=1|unknown" \
  "conflict|ro.product.manufacturer=OnePlus
ro.product.brand=OnePlus
ro.product.vendor.manufacturer=Xiaomi
sys.boot_completed=1|conflicting" "one-signal|ro.product.brand=OnePlus
sys.boot_completed=1|unknown" "oppo-only|ro.product.manufacturer=OPPO
ro.product.brand=OPPO
ro.product.vendor.brand=realme
sys.boot_completed=1|unknown"; do
  name=${case%%|*}; rest=${case#*|}; props=${rest%|*}; want=${rest##*|}
  setup "t2$name" "$props" "$DEBUG_PROPS" "safe_resetprop=1
"
  run boot
  [ "$(writes)" = 0 ] && [ "$(st state)" = "$want" ] && ok "2 $name: zero writes, state=$want" || bad "2 $name writes=$(writes) state=$(st state)"
done

# 2b. OnePlus on ColorOS with OPPO vendor fields: same family, not a conflict.
setup t2b "ro.product.manufacturer=OnePlus
ro.product.brand=OnePlus
ro.product.vendor.manufacturer=OPPO
ro.product.vendor.brand=OPPO
sys.boot_completed=1" "$DEBUG_PROPS" ""
run boot
[ "$(st device)" = oneplus ] && [ "$(st state)" = applied ] && [ "$(writes)" = 4 ] \
  && ok "2b OnePlus + OPPO vendor fields: device=oneplus, applied" || bad "2b device=$(st device) state=$(st state) writes=$(writes)"

# 3. Every forbidden class, offered through the legacy spoof.prop and config.prop: zero writes.
setup t3 "$ONEPLUS" "ro.debuggable=0
ro.secure=1
ro.adb.secure=1
ro.boot.verifiedbootstate=orange
ro.boot.vbmeta.device_state=unlocked
ro.boot.flash.locked=0
ro.build.type=userdebug
ro.build.tags=test-keys
ro.is_ever_orange=1
sys.oem_unlock_allowed=1
persist.sys.usb.config=adb
ro.boot.vbmeta.digest=" "safe_resetprop=1
ro.boot.verifiedbootstate=green
ro.build.type=user
persist.sys.x=1
"
cat > "$C/work/spoof.prop" <<'EOF'
ro.boot.vbmeta.device_state=locked
ro.boot.verifiedbootstate=green
ro.boot.flash.locked=1
ro.build.type=user
ro.build.tags=release-keys
ro.is_ever_orange=0
sys.oem_unlock_allowed=0
ro.oem_unlock_supported=0
persist.sys.x=1
ro.product.model=Pixel
EOF
run boot
if grep -Eq "$FORBIDDEN_RE" "$C/log"; then bad "3 a forbidden key was written: $(grep -E "$FORBIDDEN_RE" "$C/log" | head -1)"
elif [ "$(writes)" = 0 ] && [ "$(st state)" = already_ok ] && [ "$(st legacy_spoof_prop)" = present_not_applied ]; then
  ok "3 forbidden classes via legacy spoof.prop/config.prop: zero writes, no vbmeta digest, legacy reported not applied"
else bad "3 writes=$(writes) state=$(st state)"; fi
grep -q 'vbmeta' "$C/log" && bad "3 vbmeta touched" || ok "3 vbmeta never read or written"

# 4. An absent property is never created; a correct one is never rewritten.
setup t4 "$ONEPLUS" "ro.debuggable=0
ro.secure=1
ro.adb.secure=0" "safe_resetprop=1
"
run boot
w=$(grep '^WRITE' "$C/log" | tr '\n' ' ')
[ "$w" = "WRITE ro.adb.secure=1 " ] && [ "$(sed -n 's/^key.ro.force.debuggable=//p' "$C/work/safe-resetprop.status")" = skipped_absent ] \
  && [ "$(st already_ok)" = 2 ] && [ "$(st applied)" = 1 ] && ok "4 absent key not created, correct keys not rewritten" || bad "4 writes=[$w] $(cat "$C/work/safe-resetprop.status")"

# 5. Missing/failing resetprop, read mismatch, write-back mismatch.
setup t5a "$ONEPLUS" "$DEBUG_PROPS" "safe_resetprop=1
"
mkdir -p "$T/bin-norp"; cp "$T/bin/getprop" "$T/bin-norp/getprop"
MOCK_DB="$C/db" MOCK_LOG="$C/log" SRP_WORK_DIR="$C/work" SRP_PROC="$C/proc" SRP_SAFE_MARK="$C/safe_mode" PATH="$T/bin-norp:/usr/bin:/bin" \
  "$SHELL_UNDER_TEST" "$SCRIPT" boot >/dev/null 2>&1 || true
[ "$(st state)" = error_no_resetprop ] && [ "$(writes)" = 0 ] && ok "5a no resetprop: error_no_resetprop, zero writes" || bad "5a state=$(st state)"
setup t5b "$ONEPLUS" "$DEBUG_PROPS" "safe_resetprop=1
"
MOCK_FAIL_WRITE=1 run boot
[ "$(st state)" = error ] && [ "$(st applied)" = 0 ] && [ "$(st errors)" = 4 ] && ok "5b failing write: state=error, applied=0" || bad "5b state=$(st state) applied=$(st applied)"
setup t5c "$ONEPLUS" "$DEBUG_PROPS" "safe_resetprop=1
"
MOCK_MISMATCH_KEY=ro.secure run boot
[ "$(st state)" = partial ] && ! grep -q 'WRITE ro.secure' "$C/log" && grep -q 'key.ro.secure=error_read_mismatch' "$C/work/safe-resetprop.status" \
  && ok "5c read mismatch: that key untouched, state=partial" || bad "5c state=$(st state)"
setup t5d "$ONEPLUS" "$DEBUG_PROPS" "safe_resetprop=1
"
MOCK_WRITE_NOOP=1 run boot
[ "$(st state)" = error ] && [ "$(st applied)" = 0 ] && grep -q 'key.ro.secure=error_readback' "$C/work/safe-resetprop.status" && ok "5d write not read back: error_readback, state=error, applied=0" || bad "5d state=$(st state)"
setup t5e "$ONEPLUS" "$DEBUG_PROPS" ""
MOCK_GP_FORCE=ro.secure=0 run boot
[ "$(st state)" = partial ] && [ "$(st applied)" = 3 ] && grep -q 'key.ro.secure=error_readback' "$C/work/safe-resetprop.status" \
  && ok "5e resetprop reads the target but getprop does not: not counted as applied (independent read-back)" || bad "5e state=$(st state) $(cat "$C/work/safe-resetprop.status")"
setup t5f "$ONEPLUS" "$DEBUG_PROPS" ""
MOCK_GP_EMPTY=1 run boot
[ "$(writes)" = 0 ] && [ "$(st errors)" = 4 ] && [ "$(st state)" = error ] && ok "5f getprop answers nothing: no key is 'not normal', zero writes" || bad "5f writes=$(writes) state=$(st state)"

# 6. Before boot completion: no wait and no poll - waiting_boot at once, nothing read or written,
#    the boot not marked; the boot-completed stage's call then does the pass.
setup t6 "$(printf '%s\n' "$ONEPLUS" | sed 's/sys.boot_completed=1/sys.boot_completed=0/')" "$DEBUG_PROPS" ""
start=$(date +%s); run boot; took=$(( $(date +%s) - start ))
[ "$(writes)" = 0 ] && [ "$(reads)" = 0 ] && [ "$(st state)" = waiting_boot ] && [ "$took" -le 1 ] && [ ! -e "$C/work/safe-resetprop.boot" ] \
  && ok "6 boot not completed: waiting_boot at once (${took}s), zero reads/writes, boot not marked" || bad "6 state=$(st state) took=$took"
sed -i 's/^sys.boot_completed=0$/sys.boot_completed=1/' "$C/db"; run boot
[ "$(writes)" = 4 ] && [ "$(st state)" = applied ] && ok "6 the boot-completed call then does the one pass" || bad "6 after completion writes=$(writes)"
grep -v '^[[:space:]]*#' "$SCRIPT" | grep -Eq '\bsleep\b|while ' && bad "6 the script has a wait loop" || ok "6 no sleep or wait loop in the script"
for a in dry-run apply "apply --confirm" bogus; do
  setup t6u "$ONEPLUS" "$DEBUG_PROPS" ""; run $a
  [ "$(writes)" = 0 ] && grep -q 'usage:' "$C/out" || bad "6 removed action '$a' still does something"
done; ok "6 the removed preview/manual actions are usage errors with zero writes"

# 7. Repeated calls, a late external change and a new boot.
setup t7 "$ONEPLUS" "$DEBUG_PROPS" ""
run boot; run boot; run boot
[ "$(writes)" = 4 ] && ok "7 three calls in one boot: one pass, 4 writes" || bad "7 writes=$(writes)"
sed -i 's/^ro.debuggable=0$/ro.debuggable=1/' "$C/db"; r0=$(reads); run boot
[ "$(writes)" = 4 ] && [ "$(reads)" = "$r0" ] && [ "$(st state)" = applied ] && ok "7 a later external change in the same boot: no fight, nothing read or written" || bad "7 late change writes=$(writes)"
echo "99999999-2222-3333-4444-555555555555" > "$C/proc/sys/kernel/random/boot_id"
run boot
[ "$(writes)" = 5 ] && grep -q '^WRITE ro.debuggable=0$' "$C/log" && [ "$(st applied)" = 1 ] && [ "$(st already_ok)" = 3 ] \
  && ok "7 the next boot checks again: only the changed key is written" || bad "7 new boot writes=$(writes) $(cat "$C/work/safe-resetprop.status")"
setup t7s "$ONEPLUS" "$DEBUG_PROPS" ""; : > "$C/safe_mode"; run boot
[ "$(writes)" = 0 ] && [ "$(reads)" = 0 ] && [ "$(st state)" = safe_mode ] && ok "7 Safe mode boot: zero reads, zero writes, state=safe_mode" || bad "7 safe mode writes=$(writes) state=$(st state)"
setup t7o "$ONEPLUS" "ro.debuggable=0
ro.secure=1
ro.adb.secure=1
ro.force.debuggable=0" ""; run boot
[ "$(writes)" = 0 ] && [ "$(reads)" = 4 ] && [ "$(st state)" = already_ok ] && [ "$(st already_ok)" = 4 ] && ok "7 all normal: 4 reads, zero writes" || bad "7 all normal writes=$(writes) reads=$(reads)"

# 8. config.prop is never read: no line in it switches the pass off or reaches resetprop.
i=0
for cfg in "safe_resetprop=0
" "safe_resetprop=1;touch $T/pwned
" "safe_resetprop=\$(touch $T/pwned)
" "" "ro.boot.verifiedbootstate=green
"; do
  i=$((i + 1)); setup "t8$i" "$ONEPLUS" "$DEBUG_PROPS" "$cfg"
  run boot
  [ "$(writes)" = 4 ] && [ "$(st state)" = applied ] && [ ! -e "$T/pwned" ] && ok "8.$i config content ignored: the 4 allowlisted writes only" || bad "8.$i writes=$(writes) state=$(st state)"
done
setup t8val "$ONEPLUS" "ro.debuggable=\$(touch $T/pwned)
ro.secure=;touch $T/pwned
ro.adb.secure=\`touch $T/pwned\`" "safe_resetprop=1
"
run boot
[ ! -e "$T/pwned" ] && ! grep -Eq "$FORBIDDEN_RE" "$C/log" && ok "8 injection strings in property values and config: nothing executed, allowlist values only" || bad "8 injection"
grep '^WRITE' "$C/log" | grep -qv -E '^WRITE (ro\.debuggable=0|ro\.secure=1|ro\.adb\.secure=1|ro\.force\.debuggable=0)$' && bad "8 a non-allowlisted pair was written" || ok "8 every write is an exact allowlisted pair"

# 9. No vbmeta digest and no fallback writes, in any action.
fail9=0
for d in "$T"/t*/log; do grep -q 'vbmeta' "$d" && fail9=1; done
[ "$fail9" = 0 ] && ok "9 no vbmeta key read or written in any run" || bad "9 vbmeta touched"
grep -v '^[[:space:]]*#' "$SCRIPT" | grep -q 'urandom\|vbmeta\|ro\.boot\.' && bad "9 the script mentions urandom/vbmeta outside comments" || ok "9 no digest generator in the script"

# 10. Automatic: no config at all and a legacy spoof.prop - the list is never read, the pass runs.
setup t10 "$ONEPLUS" "$DEBUG_PROPS" ""
rm -f "$C/work/config.prop"; cp "$T/t3/work/spoof.prop" "$C/work/spoof.prop"
run boot
[ "$(writes)" = 4 ] && [ "$(st state)" = applied ] && [ "$(st legacy_spoof_prop)" = present_not_applied ] && ! grep -Eq "$FORBIDDEN_RE" "$C/log" \
  && ok "10 automatic without a switch; the legacy spoof.prop is reported, never applied" || bad "10 writes=$(writes) state=$(st state)"
# Where it runs: the boot-completed stage (KernelSU/APatch), Magisk's resetprop -w path, and the
# loader's service-stage call, which only says waiting_boot before the boot is complete.
STAGE="$HERE/../../../loader/src/ptracer/stage.cpp"; SRC="$HERE/../../src"
grep -q 'moddir + "/safe-resetprop.sh"' "$STAGE" && grep -q 'run_shell_script(moddir, script, "boot", async)' "$STAGE" \
  && grep -q 'sh "$MODDIR/safe-resetprop.sh" boot' "$SRC/boot-completed.sh" \
  && grep -q 'resetprop -w sys.boot_completed 0 && .*sh "$MODDIR/safe-resetprop.sh" boot' "$SRC/service.sh" \
  && ok "10 one pass per boot from the existing stages" || bad "10 stage wiring"

# 11. The status never says applied when nothing was written.
setup t11 "$ONEPLUS" "ro.debuggable=0
ro.secure=1" "safe_resetprop=1
"
run boot
[ "$(st state)" = already_ok ] && [ "$(st applied)" = 0 ] && [ "$(st skipped_absent)" = 2 ] && ok "11 all already_ok/absent: state=already_ok, applied=0" || bad "11 state=$(st state)"

setup tid "$ONEPLUS" "$DEBUG_PROPS" ""; run boot
grep -E 'serial|imei|model|brand|manufacturer|OnePlus' "$C/work/safe-resetprop.status" && bad "status leaks device identity" || ok "status: no device identity strings"

# 12. spoof-props.sh (the spoof.prop list, inherited): nothing without spoof_props=1, nothing in
#     Safe mode or before boot completion; with the switch the list is applied once per boot, only
#     to keys the ROM already has: an absent key is never created, no vbmeta digest is generated.
SPOOF="$SRC/spoof-props.sh"
srun() { MOCK_DB="$C/db" MOCK_LOG="$C/log" SRP_WORK_DIR="$C/work" SRP_PROC="$C/proc" SRP_SAFE_MARK="$C/safe_mode" \
  PATH="$T/bin:$PATH" "$SHELL_UNDER_TEST" "$SPOOF" "$@" > "$C/out" 2>&1; }
LIST="ro.boot.verifiedbootstate=green
ro.boot.warranty_bit=0
ro.boot.vbmeta.digest=$(printf 'ab%.0s' $(seq 1 32))"
setup t12a "$ONEPLUS" "ro.boot.verifiedbootstate=orange" ""
printf '%s\n' "$LIST" > "$C/work/spoof.prop"; srun boot
[ "$(writes)" = 0 ] && [ "$(reads)" = 0 ] && ok "12 spoof-props: no switch, nothing read or written" || bad "12 no switch writes=$(writes)"
setup t12b "$ONEPLUS" "ro.boot.verifiedbootstate=orange" "spoof_props=1
"
printf '%s\n' "$LIST" > "$C/work/spoof.prop"; touch "$C/safe_mode"; srun boot
[ "$(writes)" = 0 ] && ok "12 spoof-props: Safe mode boot, zero writes" || bad "12 safe writes=$(writes)"
rm -f "$C/safe_mode"; sed -i 's/^sys.boot_completed=1$/sys.boot_completed=0/' "$C/db"; srun boot
[ "$(writes)" = 0 ] && [ ! -e "$C/work/spoof-props.boot" ] && ok "12 spoof-props: before boot completion, zero writes, boot not marked" || bad "12 early writes=$(writes)"
sed -i 's/^sys.boot_completed=0$/sys.boot_completed=1/' "$C/db"; srun boot
grep -q '^WRITE ro.boot.verifiedbootstate=green$' "$C/log" && [ "$(writes)" = 1 ] \
  && ok "12 spoof-props: switch on, existing key rewritten, absent keys (warranty_bit, digest) not created" || bad "12 apply writes=$(writes) $(cat "$C/log")"
: > "$C/log"; srun boot
[ "$(writes)" = 0 ] && ok "12 spoof-props: one pass per boot" || bad "12 repeat writes=$(writes)"
# The OnePlus 15 / ColorOS 17 case: every existing key already holds the listed value, the rest
# of the inherited list is absent. Zero writes: nothing created, nothing rewritten, no digest.
setup t12c "$ONEPLUS" "ro.boot.verifiedbootstate=green
ro.boot.vbmeta.device_state=locked
vendor.boot.vbmeta.device_state=locked
ro.boot.vbmeta.size=65536
ro.boot.vbmeta.avb_version=1.3" "spoof_props=1
"
cp "$SRC/spoof.prop" "$C/work/spoof.prop"; srun boot
[ "$(writes)" = 0 ] && ok "12 spoof-props: shipped list on a ROM that already matches, zero writes (no created keys, no digest)" || bad "12 t12c writes=$(writes) $(grep '^WRITE' "$C/log" | tr '\n' ' ')"
# vbmeta fallbacks: a present ROM value is kept, an existing zero is filled, an absent one stays absent.
setup t12d "$ONEPLUS" "ro.boot.vbmeta.size=0
ro.boot.vbmeta.avb_version=1.3" "spoof_props=1
"
printf 'ro.boot.vbmeta.size=4096\nro.boot.vbmeta.avb_version=1.2\nro.boot.vbmeta.hash_alg=sha256\n' > "$C/work/spoof.prop"; srun boot
[ "$(grep '^WRITE' "$C/log" | tr '\n' ' ')" = "WRITE ro.boot.vbmeta.size=4096 " ] \
  && ok "12 spoof-props: vbmeta fallback fills an existing zero, keeps the ROM's avb_version, creates no hash_alg" || bad "12 t12d $(grep '^WRITE' "$C/log" | tr '\n' ' ')"
grep -q 'sh "$MODDIR/spoof-props.sh" boot' "$SRC/boot-completed.sh" && grep -q 'safe-resetprop.sh" boot && sh "$MODDIR/spoof-props.sh" boot' "$SRC/service.sh" \
  && ok "12 spoof-props: wired into the boot-completed and Magisk stages" || bad "12 stage wiring"

# 13. With umask 0 the once-per-boot marks and the status are still writable by root only.
n=$(find "$T" -path '*/work/*' \( -name 'safe-resetprop.boot' -o -name 'spoof-props.boot' \) | wc -l)
w=$(find "$T" -path '*/work/*' \( -name 'safe-resetprop.*' -o -name 'spoof-props.*' \) -perm /022 | wc -l)
[ "$n" -ge 2 ] && [ "$w" = 0 ] && ok "13 marks and status are not writable by others" || bad "13 marks=$n writable=$w"

echo "safe-resetprop ($SHELL_UNDER_TEST): $PASS passed, $FAIL failed"
[ "$FAIL" = 0 ]
