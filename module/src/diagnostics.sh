#!/system/bin/sh
# KriZygisk diagnostics.
#
#   diagnostics.sh boot            post-fs-data: capture, then guard, in one process; exits as
#                                  guard does
#   diagnostics.sh capture         keep evidence of the previous boot when it ended badly (did
#                                  not complete, or Zygote/system_server crashed)
#   diagnostics.sh boot-completed  mark this boot as completed
#   diagnostics.sh guard           post-fs-data, after capture: exit 0 when this boot must run
#                                  without Zygisk (boot guard / safe mode)
#                                  or without KriZygisk (another Zygisk is enabled), 1 otherwise;
#                                  before 1 it loads the exec gate kernel module the user put
#                                  into /data/adb/krizygisk/exec_gate, if any (lkm below)
#   diagnostics.sh safe-now        exit 0 when this boot runs in safe mode (later boot stages)
#   diagnostics.sh service         service.sh: the boot timeline, then safe-now
#   diagnostics.sh guard-clear     leave safe mode; KriZygisk starts again after a reboot
#   diagnostics.sh status          human-readable status (the Action button)
#   diagnostics.sh export          build a report archive in /sdcard/Download (on request only)
#   diagnostics.sh sigs            Zygote's three native signatures on this device (dexdump of
#                                  framework.jar) and whether KriZygisk's table has each
#   diagnostics.sh json            every status file as one JSON document (also kept as
#                                  <work dir>/status.json)
#   diagnostics.sh scope F ID add|del|set T  merge per-app tokens into scope.prop/scope.auto
#   diagnostics.sh allow ID        lift an integrity block or a held trial run of module ID
#   diagnostics.sh selftest [lang] verdict=ok|warn|fail and reason= from the status checks
#   diagnostics.sh ev TEXT         append a line to events.log
#
# Everything stays under /data/adb/krizygisk/diag (root only, 0700). Nothing runs in the
# background and nothing is sent anywhere. Previous-boot evidence keeps only tombstones of
# Zygote and system_server, never those of other apps. config.prop is exported without the
# exclusion list (package names).

# The KZ_* overrides exist for the host tests (module/test/diagnostics/run.sh) only.
# WD, DIAG_ROOT, DIAG, STATE, BID and the boot-state helpers: bootlib.sh (the late boot stages
# source it alone).
. "${0%/*}/bootlib.sh"
# The root manager starts boot scripts with umask 0: without this every file here would be 0666.
umask 022
TOMBSTONES="${KZ_TOMBSTONES:-/data/tombstones}"
PSTORE="${KZ_PSTORE:-/sys/fs/pstore}"
MODULES_DIR="${KZ_MODULES_DIR:-/data/adb/modules}"
ADB_DIR="${MODULES_DIR%/*}"
DOWNLOAD_DIR="${KZ_DOWNLOAD_DIR:-/sdcard/Download}"
PREV="$DIAG/prev_boot"
MAX_PSTORE_BYTES=2097152
# Boot guard: after this many boots in a row that ran KriZygisk and never completed, the next
# boot starts without Zygisk (safe mode) and stays so until the user tries again or reinstalls.
# It acts before the root manager's own bootloop protection disables the whole module, keeps
# the evidence of the failed boots and says why. boot_guard=0 in config.prop turns it off.
SAFE="$DIAG_ROOT/safe_mode"
GUARD_LIMIT=2
MODULE_PROP="${KZ_MODULE_PROP:-${0%/*}/module.prop}"
CAPS="${KZ_CAPS:-/sys/kernel/krilikd/caps}"

# post-fs-data blocks the boot: the boot path reads files with the shell's own read and case,
# and leaves external commands to what has to change something.
nl='
'
boot_id() { printf '%s\n' "$BID"; }
# The system awk of Android 9 fails on these programs ("illegal jump type"): the root manager's
# busybox awk when there is one (Magisk runs module scripts with it anyway), else plain awk.
# Only the commands that print something need it (set in the dispatch at the end).
awk_init() { AWK="$(ls -d /data/adb/*/busybox /data/adb/*/bin/busybox 2>/dev/null | head -1) awk"; }
# The config.prop switches the boot path reads (whole lines, as grep -x matched them).
load_cfg() {
  C_guard_off= C_canary= C_gate_off=
  [ -f "$WD/config.prop" ] || return 0
  while IFS= read -r l || [ "$l" ]; do
    case "$l" in boot_guard=0) C_guard_off=1 ;; canary=1) C_canary=1 ;; exec_gate=off|exec_gate=0) C_gate_off=1 ;; esac
  done < "$WD/config.prop"
}
# The first KEY=value of FILE into $V, without a process.
prop() {
  V=
  [ -f "$1" ] || return 0
  while IFS= read -r l || [ "$l" ]; do case "$l" in "$2="*) V=${l#*=}; return 0 ;; esac; done < "$1"
}
# The KRILIKD kernel's capability file (KRILIKD-kernel docs/krilikd-caps.md) as one line; false
# when the kernel has none (stock or older kernel).
kcaps() {
  [ -f "$CAPS" ] || return 1
  prop "$CAPS" contract; c=$V; prop "$CAPS" tokens
  case "$c" in ''|*[!0-9]*) c='?' ;; esac
  case " $V " in *" EXECGATE "*) g=yes ;; *) g=no ;; esac
  echo "KRILIKD caps contract $c, EXECGATE $g"
}
# The enabled neighbours of the KRILIKD FACTORY stack in one line; false when there are none
# (krilikd_stack.sh, KRILIKD-kernel docs/stack/STACK.md).
stack() {
  KS_ADB="$ADB_DIR" sh "${0%/*}/krilikd_stack.sh" 2>/dev/null | $AWK -F= '
    $1 == "contract" { c = $2 } { v[$1] = $2 }
    END { if (c != 1) exit 1
      n = split("krisusfs KriSUSFS krintegrity KRINTEGRITY asb ASB", p, " ")
      for (i = 1; i < n; i += 2) if (v[p[i] ".state"] == "enabled") o = o (o ? ", " : "") p[i + 1] " " v[p[i] ".version"]
      if (!o) exit 1
      print o (v["notes"] ? " (" v["notes"] ")" : "") }'
}
# FILE's lines into $F (each ends with a newline).
slurp() {
  F=
  [ -f "$1" ] || return 0
  while IFS= read -r l || [ "$l" ]; do F="$F$l$nl"; done < "$1"
}

# Tombstones of Zygote / system_server written after the previous boot started.
zygote_tombstones() {
  [ -f "$STATE" ] || return 0
  # One find and one grep for all of them (find -newer, not [ -nt ]: mksh compares seconds).
  l=$(find "$TOMBSTONES" -maxdepth 1 -type f -name 'tombstone_[0-9]*' ! -name '*.pb' -newer "$STATE" 2>/dev/null)
  [ "$l" ] && grep -lE '>>> (zygote|zygote64|system_server) <<<' $l 2>/dev/null
}

capture() {
  prepare || return 0
  load_state
  now_id=$BID
  prev_id=$S_boot_id
  failed=$S_failed
  case "$failed" in ''|*[!0-9]*) failed=0 ;; esac
  if [ "$prev_id" = "$now_id" ]; then
    return 0
  fi
  # A new boot: the module status of the last one does not describe it (lkm writes it again).
  [ -e "$WD/exec_gate_lkm" ] && rm -f "$WD/exec_gate_lkm"
  if [ "$prev_id" ]; then
    completed=$S_completed
    # Only boots that ran KriZygisk count against it; a safe-mode boot that also failed is
    # not its doing.
    if [ "$completed" = "1" ]; then
      failed=0
    elif [ "$S_active" != "0" ]; then
      failed=$((failed + 1))
    fi
    tombs=$(zygote_tombstones)
    if [ "$completed" != "1" ] || [ "$tombs" ]; then
      rm -rf "$PREV.new" && mkdir -p "$PREV.new"
      printf 'boot_id=%s\ncompleted=%s\ncaptured_at=%s\n' "$prev_id" "${completed:-0}" "$(date +%s)" > "$PREV.new/summary.txt"
      [ "$tombs" ] && cp $tombs "$PREV.new/" 2>/dev/null
      if [ "$completed" != "1" ]; then
        for p in "$PSTORE"/console-ramoops* "$PSTORE"/pmsg-ramoops*; do
          [ -f "$p" ] && head -c "$MAX_PSTORE_BYTES" "$p" > "$PREV.new/${p##*/}" 2>/dev/null
        done
      fi
      rm -rf "$PREV" && mv "$PREV.new" "$PREV"
      chmod -R go-rwx "$PREV" 2>/dev/null
    fi
  fi
  write_state "$now_id" 0 "$failed" 1
}

guard_status() {
  printf 'schema=1\nstate=%s\nfailed_boots=%s\nlimit=%s\nrival=%s\n' "$1" "$2" "$GUARD_LIMIT" "$3" > "$WD/boot_guard.status.tmp" 2>/dev/null \
    && mv "$WD/boot_guard.status.tmp" "$WD/boot_guard.status" 2>/dev/null
}

# The card and the runtime status say why Zygisk is off until the monitor writes them again.
# The block names Monitor so the monitor's parser strips it on the next normal start.
mark_safe() {
  card="[🟠 KriZygisk · 🛰️ Monitor ⏸ · $1]"
  if [ -f "$MODULE_PROP" ]; then
    sed "s/^description=.*/description=$card/" "$MODULE_PROP" > "$MODULE_PROP.tmp" 2>/dev/null \
      && cat "$MODULE_PROP.tmp" > "$MODULE_PROP"
    rm -f "$MODULE_PROP.tmp"
  fi
  rp="$WD/module.prop"
  if [ -f "$rp" ]; then
    sed -e "s/^description=.*/description=$card/" -e 's/^monitor_status=.*/monitor_status=stopped/' \
        -e 's/^\(zygote_[a-z0-9_]*_status\)=.*/\1=not_injected/' -e 's/^\(daemon_[a-z0-9_]*_status\)=.*/\1=stopped/' \
        "$rp" > "$rp.tmp" 2>/dev/null && mv "$rp.tmp" "$rp"
  fi
}

# Another Zygisk implementation enabled next to this one (installed after KriZygisk, or one
# that was off switched on again), or Magisk's own Zygisk: the same markers as customize.sh.
# KriZygisk then sits this boot out and the other one runs alone; it is never touched.
mine() {  # module.prop of KriZygisk itself (as krz_mine in customize.sh)
  while IFS= read -r l || [ "$l" ]; do
    case "$l" in name=KriZygisk*|name=-𝗞𝗿𝗶𝗭𝘆𝗴𝗶𝘀𝗸*|updateJson=*/KriZygisk/*) return 0 ;; esac
  done < "$1"
  return 1
}
rivals() {
  for d in "$MODULES_DIR"/*; do
    [ "$d" -ef "${0%/*}" ] || [ -e "$d/disable" ] || [ -e "$d/remove" ] && continue
    prop "$d/module.prop" id
    # As customize.sh reads it: CRLF and case do not hide a provider id (a process only then).
    case "$V" in *[!a-z0-9._-]*) V=$(printf '%s' "$V" | tr -d '\r' | tr '[:upper:]' '[:lower:]') ;; esac
    # KriZygisk up to v4.8 had the id zygisksu. Left on next to this one (its removal cancelled
    # in the manager) it stands down by itself, so it is no rival; it is switched off for good.
    [ "$V" = zygisksu ] && mine "$d/module.prop" && { : > "$d/disable"; continue; }
    case "$V" in rezygisk|yukizygisk|onyxzygisk|zygisksu|zygisknextsu) ;; *)
      for f in "$d"/bin/zygiskd* "$d"/bin/*/zygiskd "$d"/bin/*/kzd "$d"/bin/zygisk-ptrace* "$d"/bin/kzd[0-9]* "$d"/bin/kzmon[0-9]* "$d"/lib*/libzygisk.so "$d"/lib*/*/libzygisk.so; do
        [ -e "$f" ] && break
      done
      [ -e "$f" ] || continue ;;
    esac
    printf '%s ' "${d##*/}"
  done
  # The built-in Zygisk of SukiSU Ultra and of FolkPatch (see customize.sh): a switch file, and
  # the manager's own binary that would act on it.
  if [ -e "$ADB_DIR/ksu/.builtin_zygisk" ]; then
    for f in "$ADB_DIR/ksud" "$ADB_DIR/ksu/bin/ksud"; do
      [ -f "$f" ] && { grep -qa -m 1 builtin_zygisk "$f" && printf 'sukisu-builtin '; break; }
    done
  fi
  [ -f "$ADB_DIR/ap/zygisk.json" ] && grep -qE '"enabled" *: *true' "$ADB_DIR/ap/zygisk.json" \
    && grep -qa -m 1 folkzygisk "$ADB_DIR/apd" 2>/dev/null && printf 'folkpatch-builtin '
  # Only where there is a magisk binary (KernelSU and APatch have none).
  command -v magisk >/dev/null 2>&1 || return 0
  case "$(magisk --sqlite "SELECT value FROM settings WHERE key='zygisk'" 2>/dev/null)" in *value=1*) printf magisk ;; esac
}

guard() {
  prepare || return 1
  load_state; load_cfg
  [ "$S_boot_id" = "$BID" ] || return 1
  failed=$S_failed
  case "$failed" in ''|*[!0-9]*) failed=0 ;; esac
  set -- $(rivals); r="$*"
  if [ "$r" ]; then
    guard_status rival "$failed" "$r"
    mark_safe "⛔ Not started: another Zygisk ($r)"
  else
    if [ ! -f "$SAFE" ]; then
      if [ "$C_guard_off" ] || [ "$failed" -lt "$GUARD_LIMIT" ]; then
        guard_status armed "$failed"
        # A userspace restart after safe mode was cleared: this boot runs KriZygisk after all.
        [ "$S_active" = 0 ] && write_state "$BID" "$S_completed" "$failed" 1
        finasu_mark on
        lkm
        modscan
        return 1
      fi
      printf 'failed_boots=%s\nsince=%s\n' "$failed" "$(date +%s)" > "$SAFE"
    fi
    prop "$SAFE" failed_boots; n=$V
    guard_status safe "${n:-$failed}"
    mark_safe "🛟 Safe mode: ${n:-$failed} boots did not complete"
  fi
  # The daemon and the monitor write these every boot and do not start in this one: what is
  # there describes an earlier boot. crash_protection.status stays: modscan's canary check at
  # the next KriZygisk boot reads the suspensions of the last boot that ran it.
  rm -f "$WD/modules.status" "$WD/monitor_mode" "$WD/kernel_hiding.status" "$WD/watcher.status" "$WD/launch.status" 2>/dev/null
  finasu_mark off
  # This boot runs without KriZygisk; active=0 keeps it out of the boot guard's count.
  write_state "$BID" 0 "$failed" 0
  return 0
}

guard_clear() {
  prepare || return 1
  rm -f "$SAFE"
  load_state
  [ -f "$STATE" ] && write_state "$S_boot_id" "$S_completed" 0 "$S_active"
  guard_status armed 0
  echo "Safe mode cleared: KriZygisk starts again after the next reboot."
}

# KRILIKD exec gate as a kernel module (KRILIKD-kernel docs/EXEC_GATE_LKM.md), run by guard
# only in a boot that starts KriZygisk, before the monitor. Nothing happens unless the user put
# krilikd_exec_gate-<kmi>.ko into $DIAG_ROOT/exec_gate (it is never in the ZIP and never
# downloaded). Loaded at most once per boot, never next to a gate that is already there, never
# again after a boot that loaded it and did not complete: "pending" left by another boot becomes
# "blocked" (delete it to retry). One line in $WD/exec_gate_lkm: off, loaded <kmi>,
# builtin, blocked, unknown_kmi, missing <kmi>, failed <kmi>: <insmod error>, no_device <kmi>.
# On every outcome but loaded the monitor finds no gate (or refuses it after "version 1") and
# traces init.
lkm() {
  d=$DIAG_ROOT/exec_gate
  [ -d "$d" ] || return 0
  p=$d/pending g=${KZ_GATE_DEV:-/dev/krilikd_exec_gate}
  # 6.1.99-android14-11-g... -> android14-6.1 (the KMI generation the module is built for).
  k=$(uname -r | sed -n 's/^\([0-9]*\.[0-9]*\)\.[0-9]*-\(android[0-9]*\)-.*/\2-\1/p')
  if [ "$C_gate_off" ]; then r=off
  elif [ -d "${KZ_SYS_MODULE:-/sys/module}/krilikd_exec_gate" ]; then r="loaded $k"
  elif [ -e "$g" ]; then r=builtin
  elif [ -f "$p" ] && { pb=; read -r pb < "$p"; [ "$pb" != "$BID" ]; } && mv -f "$p" "$d/blocked" || [ -f "$d/blocked" ]; then r=blocked
  elif [ -z "$k" ]; then r=unknown_kmi
  elif [ ! -f "$d/krilikd_exec_gate-$k.ko" ]; then r="missing $k"
  # On disk before the insmod: a panic in it would lose the mark and repeat on every boot.
  elif boot_id > "$p"; fsync "$p" 2>/dev/null || sync; e=$(insmod "$d/krilikd_exec_gate-$k.ko" 2>&1); then
    # misc_register runs in the module's init; give udev/ueventd a second to create the node.
    for i in 1 2 3 4 5 6 7 8 9 10; do [ -e "$g" ] && break; sleep 0.1; done
    [ -e "$g" ] && r="loaded $k" || r="no_device $k"
  else rm -f "$p"; r="failed $k: $(printf %s "$e" | tr '\n' ' ' | head -c 160)"
  fi
  echo "$r" > "$WD/exec_gate_lkm"
}

value() { sed -n "/^$2=/{s/^$2=//p;q;}" "$1" 2>/dev/null; }

# ---- Action output (V2.7+) -------------------------------------------------------------------
# KernelSU Next shows an Action's stdout as one monospace text that wraps long lines and scrolls
# to the end after every line; stderr is not shown at all, and ANSI colours are not rendered.
# So: plain text, short lines wrapped at word boundaries, a marker column that reads without
# colour or emoji (+ ok, ! warning, x error, ? unknown, - not applicable), the summary first, the log tail after it
# and the overall result once more as the last line. Every value comes from a check made now;
# nothing is assumed. Exit status: 1 when something is broken, 0 otherwise.
W=44
lang_ru() {
  case "${KZ_LANG:-$(getprop persist.sys.locale 2>/dev/null)}" in ru*|uk*|be*|kk*) return 0 ;; '') ;; *) return 1 ;; esac
  case "$(getprop ro.product.locale 2>/dev/null)" in ru*|uk*|be*|kk*) return 0 ;; esac
  return 1
}
L() { [ "$LRU" = 1 ] && printf %s "$1" || printf %s "$2"; }
# UTF-8 aware helpers for a byte-oriented awk (LC_ALL=C everywhere, so busybox/toybox awk on
# the phone and gawk/mawk on a host count the same way): a character is a lead byte plus its
# continuation bytes (0x80-0xBF); widths and cuts count characters and never split one.
AWKLIB='
function iscont(c){return c>="\200"&&c<"\300"}
function clen(s,i,n){n=0;for(i=1;i<=length(s);i++)if(!iscont(substr(s,i,1)))n++;return n}
function cbytes(s,k,i,n){n=0;for(i=1;i<=length(s);i++)if(!iscont(substr(s,i,1))){n++;if(n>k)return i-1}return length(s)}
function cut1(s,w,i,n,c,brk){
n=0;brk=0
for(i=1;i<=length(s);i++){
c=substr(s,i,1);if(iscont(c))continue
n++;if(n>w)break
if(n>w/2&&(c==" "||c=="/"||c==";"||c==","||c=="_"||c=="."||c=="-"))brk=(c==" ")?i-1:i
}
if(n<=w)return length(s)
return brk?brk:cbytes(s,w)
}
function emit(s,w,ind,k){
while(clen(s)>w){k=cut1(s,w);print substr(s,1,k);s=substr(s,k+1);sub(/^ +/,"",s);s=ind s}
print s
}'
# The output is rendered by one awk at the end (one process instead of one per row): row and
# wrap only tag their lines, plain lines pass through.
# R<TAB>marker<TAB>label<TAB>value: label padded to 16 characters, value wrapped under itself.
# W<TAB>indent<TAB>text: free text wrapped at spaces (or / ; , _ . - inside long tokens),
# continuation lines indented.
row() { printf 'R\t%s\t%s\t%s\n' "$1" "$2" "$3"; }
wrap() {  # indent
  while IFS= read -r l || [ "$l" ]; do printf 'W\t%s\t%s\n' "${1:-}" "$l"; done
}
render() {
  LC_ALL=C $AWK -v w="$W" "$AWKLIB"'
function rest(s,n,i){for(i=0;i<n;i++)s=substr(s,index(s,"\t")+1);return s}
{gsub(/\r/,"")}
/^R\t/{split($0,f,"\t");pad=f[3];while(clen(pad)<16)pad=pad" "
head=f[2]" "pad" ";ind=sprintf("%"clen(head)"s","");emit(head rest($0,3),w,ind);next}
/^W\t/{split($0,f,"\t");emit(rest($0,2),w,f[2]);next}
{print}'
}
rule() { printf '%s\n' '--------------------------------------------'; }

status() {
  LRU=0; lang_ru && LRU=1
  ERR=0; WARN=0; UNK=0; NOTES=''; ND=$(L 'нет данных' 'no data'); UV=$(L 'неизвестно' 'unknown')
  note() { NOTES="$NOTES
- $1"; }
  ver=$(value "$MODULE_PROP" version)
  rp="$WD/module.prop"
  # --- what is known now -------------------------------------------------------------------------
  if [ -f "$SAFE" ]; then
    n=$(value "$SAFE" failed_boots)
    ERR=1; note "$(L "Безопасный режим: Zygisk выключен после ${n:-$GUARD_LIMIT} незавершённых загрузок подряд. Повторить: WebUI > «Попробовать снова» или переустановка, затем перезагрузка." "Safe mode: Zygisk is off after ${n:-$GUARD_LIMIT} boots in a row did not complete. To try again: WebUI > Try again, or reinstall, then reboot.")"
  fi
  # Another Zygisk enabled (guard): this boot runs without KriZygisk.
  rv=$(value "$WD/boot_guard.status" rival)
  [ "$rv" ] && { ERR=1; note "$(L "Не запущен: включён и $rv. Оставьте один Zygisk." "Not started: $rv is on too. Keep one Zygisk.")"; }
  ms=$(value "$rp" monitor_status)
  case "$ms" in
    tracing) mon_m='+'; mon_v=$(L 'работает' 'running') ;;
    detached) mon_m='+'; mon_v=$(L 'работает, init отпущен' 'running, init released') ;;
    stopped|exited) mon_m='x'; ERR=1; why=$(value "$rp" monitor_stop_reason)
      mon_v="$(L 'остановлен' 'stopped')${why:+ ($why)}"; note "$(L 'Monitor не работает: Zygisk-модули в новых процессах не загружаются.' 'The monitor is not running: Zygisk modules do not load in new processes.')" ;;
    *) mon_m='?'; UNK=1; mon_v=$ND; note "$(L 'Состояние Monitor не опубликовано (ещё идёт загрузка или файл состояния недоступен).' 'The monitor has published no state (still booting, or the status file is unavailable).')" ;;
  esac
  zrows=''
  for b in 64 32; do
    zs=$(value "$rp" "zygote_${b}_status")
    case "$zs" in ''|unsupported) continue ;; esac
    case "$zs" in
      injected) zm='+'; zv=$(L 'внедрён' 'injected') ;;
      not_injected) zm='x'; ERR=1; zv=$(L 'не внедрён' 'not injected'); note "$(L "Zygote ${b}-bit не внедрён." "Zygote ${b}-bit is not injected.")" ;;
      *) zm='?'; UNK=1; zv=$UV ;;
    esac
    ds=$(value "$rp" "daemon_${b}_status")
    case "$ds" in
      running) : ;;
      crashed) zm='x'; ERR=1; zv="$zv, $(L 'демон упал' 'daemon crashed')"; de=$(value "$rp" "daemon_${b}_error"); note "$(L "Демон ${b}-bit упал" "The ${b}-bit daemon crashed")${de:+: $de}" ;;
      '') ;;
      *) [ "$zm" = '+' ] && zm='!'; [ "$zm" = x ] || WARN=1
        case "$ds" in stopped) ds=$(L 'остановлен' stopped) ;; exited) ds=$(L 'завершён' exited) ;; esac
        zv="$zv, $(L 'демон' 'daemon'): $ds" ;;
    esac
    zrows="$zrows$zm|Zygote ${b}-bit|$zv
"
  done
  if [ -z "$zrows" ]; then UNK=1; zrows="?|Zygote|$ND
"; fi
  # A 32-bit Zygote next to the 64-bit one runs its apps without modules: KriZygisk installs the
  # primary ABI only (the monitor reports zygote_32_status=unsupported when it sees one start;
  # with the exec gate it does not see it, so the device's ABI list decides).
  [ "$(getprop ro.product.cpu.abilist32)" ] && [ "$(value "$rp" zygote_64_status)" ] && zrows="$zrows-|32-bit $(L приложения apps)|$(L 'без модулей' 'without modules')
"
  mm=$(head -n1 "$WD/monitor_mode" 2>/dev/null)
  if [ "$mm" ]; then cm='+'; cv="$mm"
    # Russian: the mode in words; English keeps the code (ASB and the report read the file itself).
    [ "$LRU" = 1 ] && case "$mm" in exec_gate) cv='шлюз exec ядра' ;; ptrace_init) cv='ptrace (init)' ;;
      ptrace_init_detached) cv='ptrace, init отпущен' ;; init_agent) cv='мост в init' ;; ptrace_init_after_gate_safemode) cv='ptrace (шлюз выключен ядром)' ;; esac
  else cm='?'; UNK=1; cv=$(L 'не определено' 'not determined'); fi
  # A KRILIKD exec gate is there but was not taken (open / protocol / refused): still works, by ptrace.
  gf=$(value "$rp" monitor_gate_fallback)
  [ "$gf" = no_node ] && gf="no_node ($(L 'ядро со шлюзом, но нет узла устройства' 'kernel built with the gate, no device node'))"
  [ "$gf" ] && cv="$cv, exec gate: $gf"
  lm=$(cat "$WD/exec_gate_lkm" 2>/dev/null) && cv="$cv, LKM: $lm"
  kh="$WD/kernel_hiding.status"
  if [ -f "$kh" ]; then
    owner=$(value "$kh" unmount_owner); sv=$(value "$kh" susfs_version)
    case "$owner" in
      kernel) um='+'; uv="$(L 'ядро' 'kernel')" ;;
      krizygisk|zygisk|module) um='+'; uv='KriZygisk' ;;
      '') um='?'; UNK=1; uv=$UV ;;
      *) um='+'; uv="$owner" ;;
    esac
    [ "$sv" ] && uv="$uv (SUSFS $sv)"
    [ "$(value "$kh" susfs)" = unknown ] && { [ "$um" = '+' ] && um='?'; UNK=1; uv="$uv, SUSFS: $UV"; }
  else um='?'; UNK=1; uv=$ND; fi
  cp="$WD/crash_protection.status"
  sus=$(sed -n 's/^suspended=//p' "$cp" 2>/dev/null | tr '\n' ' ' | sed 's/ $//')
  if [ ! -f "$cp" ]; then pm='?'; UNK=1; pv=$ND
  else case "$(value "$cp" enabled)" in
    0) pm='!'; WARN=1; pv=$(L 'выключена' 'off'); note "$(L 'Защита от сбоев выключена: модуль, роняющий Zygote, не будет приостановлен.' 'Crash protection is off: a module that crashes Zygote is not suspended.')" ;;
    1) pm='+'; pv=$(L 'включена' 'on') ;;
    *) pm='x'; ERR=1; pv=$(L 'ошибка состояния' 'state error'); note "$(L 'Файл состояния защиты от сбоев повреждён.' 'The crash protection state file is malformed.')" ;;
  esac; fi
  if [ "$sus" ]; then [ "$pm" = '+' ] && pm='!'; WARN=1; pv="$pv; $(L 'приостановлены до перезагрузки' 'suspended until reboot'): $sus"
    note "$(L 'Приостановленные модули роняли Zygote в этой загрузке; после перезагрузки они попробуют снова.' 'Suspended modules crashed Zygote in this boot; they try again after a reboot.')"; fi
  # --- boot timeline: how long post-fs-data blocked the boot, when Zygote was injected -----------
  tv=$(LC_ALL=C $AWK -F= -v z="$(value "$rp" monitor_zygote_injected_ms)" -v ru="$LRU" '
{t[$1]=$2}
END{if(("pfd_start" in t)&&("pfd_end" in t))s=sprintf("post-fs-data %d %s",(t["pfd_end"]-t["pfd_start"])*1000+.5,ru?"мс":"ms")
if(z!="")s=s (s?", ":"") sprintf("Zygote %.1f %s",z/1000,ru?"с":"s")
if("boot_completed" in t)s=s (s?", ":"") sprintf("%s %.1f %s",ru?"загружено":"completed",t["boot_completed"],ru?"с":"s")
print s}' "$WD/boot_timeline.status" 2>/dev/null)
  # --- app starts (launch.status): median cost, and how many sampled starts loaded no module ----
  # without asking the daemon (no module scoped to that app; v4.2 skip map)
  lf="$WD/launch.status"; lmed=$(value "$lf" median_us); lsam=$(value "$lf" samples); lsk=$(value "$lf" skipped_samples)
  lv=''; [ "$lmed" ] && lv=$(L "медиана $lmed мкс, ${lsk:-0} из $lsam замеров без запроса к демону" "median $lmed µs, ${lsk:-0} of $lsam samples without a daemon request")
  # --- safe resetprop (OnePlus): the last boot pass, as its status file says ---------------------
  srf="$WD/safe-resetprop.status"; sst=$(value "$srf" state)
  sa=$(value "$srf" applied); so=$(value "$srf" already_ok); sk=$(value "$srf" skipped_absent); se=$(value "$srf" errors)
  scounts=''
  # ":" separates count and word (mksh reads a bare "|" in a ${var%%pattern} as an alternative).
  for pair in "${sa:-0}:$(L 'изменено' 'changed')" "${so:-0}:$(L 'в норме' 'ok')" "${sk:-0}:$(L 'нет' 'absent')" "${se:-0}:$(L 'ошибок' 'errors')"; do
    n=${pair%%:*}; case "$n" in ''|0|*[!0-9]*) continue ;; esac
    if [ "$LRU" = 1 ]; then w="$n ${pair#*:}"; else w="${pair#*:} $n"; fi
    scounts="${scounts:+$scounts, }$w"
  done
  [ "$scounts" ] || scounts=$(L 'ничего не проверено' 'nothing checked')
  case "$sst" in
    applied|already_ok) srm='+'; srv="$scounts" ;;
    partial|error) srm='!'; WARN=1; srv="$scounts"
      note "$(L 'Безопасный resetprop: часть свойств не удалось записать или прочитать обратно; остальное не тронуто.' 'Safe resetprop: some properties could not be written or read back; nothing else was touched.')" ;;
    error_no_resetprop) srm='!'; WARN=1; srv=$(L 'resetprop не найден' 'resetprop not found') ;;
    unsupported_device|unknown|conflicting) srm='-'; srv=$(L 'неприменимо: не OnePlus' 'n/a: not a OnePlus') ;;
    safe_mode) srm='-'; srv=$(L 'пропущено: Safe mode' 'skipped: Safe mode') ;;
    waiting_boot) srm='?'; UNK=1; srv=$(L 'загрузка ещё не завершена' 'boot not completed yet') ;;
    *) srm='?'; UNK=1; srv=$ND ;;
  esac
  # --- modules -----------------------------------------------------------------------------------
  msf="$WD/modules.status"; mrows=''; mcount=0
  if [ -f "$msf" ]; then
    reporter=$(value "$msf" reporter)
    # dormant.<id>=1: the module asked (zygisk/dormant) not to be loaded into apps; its last verdict is not shown.
    dz=" $(sed -n 's/^dormant\.\(.*\)=1$/\1/p' "$msf" | tr '\n' ' ')"
    # State words padded inside the strings (printf pads bytes, not characters): one column.
    if [ "$LRU" = 1 ]; then w1='загружен    ' w2='спит        ' w3='пропущен    ' w4='не загружен ' w5='ошибка      ' w6='неизвестно  ' wi='              '
    else w1='loaded     ' w2='sleeping   ' w3='skipped    ' w4='not loaded ' w5='error      ' w6='unknown    ' wi='             '; fi
    mrows=$({ sed -n 's/^module=\(.*\)|\(.*\)$/\1|\2/p' "$msf"; for z in $dz; do echo "$z|dormant"; done; } | while IFS='|' read -r id st; do
      case "$dz" in *" $id "*) [ "$st" = dormant ] || continue ;; esac
      case "$st" in
        loaded) echo "+|$w1|$id" ;;
        dormant) echo "-|$w2|$id" ;;
        skipped) echo "-|$w3|$id" ;;
        suspended|rejected*) echo "!|$w4|$id ($st)" ;;
        dlopen_failed|no_entry) echo "x|$w5|$id ($st)" ;;
        *) echo "?|$w6|$id" ;;
      esac; done)
    mcount=$(printf '%s' "$mrows" | grep -c . 2>/dev/null)
    printf '%s\n' "$mrows" | grep -q '^x|' && { WARN=1; note "$(L 'Модуль не загрузился (ошибка загрузки): проблема самого модуля, KriZygisk при этом работает.' 'A module failed to load: a problem of that module; KriZygisk itself keeps working.')"; }
    # rejected_api / _unregistered / _incomplete (bare "rejected" from loaders before v3.5): refused
    # after its entry ran. Module ids have no "(", so this only matches the state.
    [ "$dz" = ' ' ] || note "$(L 'Модуль спит по своей просьбе (zygisk/dormant): в приложения не загружается, это не ошибка.' 'A module is sleeping at its own request (zygisk/dormant): not loaded into apps; not an error.')"
    printf '%s\n' "$mrows" | grep -q '(rejected' && { WARN=1; note "$(L 'Модуль не зарегистрировался в Zygisk API как надо: вероятно, он для другого Zygisk (например, только ReZygisk) или другой версии API. Обновите его или спросите автора.' 'A module did not register with the Zygisk API correctly: probably made for another Zygisk (e.g. ReZygisk only) or another API version. Update it or ask its author.')"; }
  fi
  # --- LSPosed / Vector: its manager says "not installed" when its own service does not run or the
  # module has no part in system_server; an app's report above shows neither.
  lrows=''; lsbad=''
  for pair in zygisk_lsposed:lspd:LSPosed zygisk_vector:vectord:Vector; do
    id=${pair%%:*}; ln=${pair##*:}; ld=${pair#*:}; ld=${ld%:*}
    [ -d "$MODULES_DIR/$id" ] && [ ! -e "$MODULES_DIR/$id/disable" ] && [ ! -e "$MODULES_DIR/$id/remove" ] || continue
    sv=$(value "$msf" "server.$id")
    case "$sv" in
      loaded) m='+'; v=$(L 'загружен' 'loaded') ;;
      '') m='?'; v=$ND ;;
      skipped) m='!'; WARN=1; lsbad=1; v=$(L 'пропущен: выбор приложений' 'skipped: app choice') ;;
      *) m='x'; WARN=1; lsbad=1; v="$(L 'ошибка' 'error') ($sv)" ;;
    esac
    lrows="$lrows$m|$ln|system_server: $v
"
    lp=$(${KZ_PIDOF:-pidof} "$ld" 2>/dev/null)
    if [ "$lp" ]; then m='+'; v=$(L 'работает' 'running')
    elif [ "$(getprop sys.boot_completed 2>/dev/null)" = 1 ]; then m='x'; WARN=1; lsbad=1; v=$(L 'не запущена' 'not running')
    else m='?'; v=$(L 'загрузка ещё не завершена' 'boot not completed yet'); fi
    lrows="$lrows$m|$ln|$(L 'служба' 'service') $ld: $v
"
  done
  [ "$lsbad" ] && note "$(L 'LSPosed или Vector может написать «Не установлен»: его служба не запущена или модуль не попал в system_server (строки выше).' 'LSPosed or Vector may say "Not installed": its service is not running, or the module is not in system_server (rows above).')"
  # --- result ------------------------------------------------------------------------------------
  if [ "$ERR" = 1 ]; then RES=$(L 'ошибка' 'error')
  elif [ "$WARN" = 1 ]; then RES=$(L 'работает, есть предупреждения' 'working, with warnings')
  elif [ "$UNK" = 1 ]; then RES=$(L 'частично неизвестно' 'partly unknown')
  else RES=$(L 'работает' 'working'); fi
  # --- output --------------------------------------------------------------------------------------
  {
    echo "KriZygisk ${ver:-?}"
    echo "$(L 'Итог' 'Result'): $RES"
    rule
    row "$mon_m" Monitor "$mon_v"
    printf '%s' "$zrows" | while IFS='|' read -r m l v; do [ "$m" ] && row "$m" "$l" "$v"; done
    row "$cm" "$(L 'Перехват Zygote' 'Zygote caught by')" "$cv"
    row "$um" "$(L 'Размонтирование' 'Unmounting')" "$uv"
    row "$pm" "$(L 'Защита от сбоев' 'Crash protection')" "$pv"
    row "$srm" "$(L 'Свойства OnePlus' 'OnePlus props')" "$srv"
    [ "$tv" ] && row - "$(L 'Загрузка' 'Boot')" "$tv"
    [ "$lv" ] && row - "$(L 'Запуски' 'App starts')" "$lv"
    kc=$(kcaps) && row - "$(L 'Ядро' 'Kernel')" "$kc"
    sk=$(stack) && row - "$(L 'Стек KRILIKD' 'KRILIKD stack')" "$sk"
    echo
    if [ -f "$msf" ]; then
      echo "$(L 'Модули' 'Modules') ${reporter:-system_server}: $mcount"
      if [ "$mcount" -gt 0 ] 2>/dev/null; then
        printf '%s\n' "$mrows" | while IFS='|' read -r m st id; do [ "$m" ] && printf '%s %s%s\n' "$m" "$st" "$id" | wrap "$wi"; done
      else echo "  $(L 'нет загруженных Zygisk-модулей' 'no Zygisk modules loaded')"; fi
    else
      echo "$(L 'Модули system_server: нет данных (ещё не сообщены)' 'Modules system_server: no data (not reported yet)')"
    fi
    printf '%s' "$lrows" | while IFS='|' read -r m l v; do [ "$m" ] && row "$m" "$l" "$v"; done
    if [ -f "$PREV/summary.txt" ]; then
      n=0; for f in "$PREV"/*; do [ -f "$f" ] && [ "${f##*/}" != summary.txt ] && n=$((n + 1)); done
      c=$(value "$PREV/summary.txt" completed)
      echo; echo "$(L "Сохранены данные прошлой загрузки: файлов $n, загрузка завершилась: $([ "$c" = 1 ] && echo да || echo нет)" "Previous boot evidence kept: $n file(s), completed=$c")" | wrap '  '
    fi
    if [ "$NOTES" ]; then
      echo; echo "$(L 'Пояснение' 'Notes'):"
      printf '%s\n' "$NOTES" | grep . | wrap '  '
    fi
    echo
    rule
    echo "$(L 'Итог' 'Result'): $RES"
  } | render
  [ "$ERR" != 1 ]
}

# One line per Zygote entry point, "<name> <JNI signature> <in table: known|none>", as this
# device's framework declares it (read only, nothing else from the device). libzygisk.so carries
# the signature table as strings; loader/test/jni_sigs_host/match.py names the row on a PC.
sigs() {
  dd=$(command -v dexdump) || dd=/apex/com.android.art/bin/dexdump
  lib=${0%/*}/lib64/libzygisk.so; [ -f "$lib" ] || lib=${0%/*}/lib/libzygisk.so
  [ -x "$dd" ] || { echo 'dexdump: none'; return 1; }
  "$dd" "${KZ_FRAMEWORK:-/system/framework/framework.jar}" 2>/dev/null | $AWK -F"'" '
/: \(in /{z=index($0,"internal/os/Zygote;)");n="";next}
z&&/^ *name *:/&&$2~/^native(ForkAndSpecialize|SpecializeAppProcess|ForkSystemServer)$/{n=$2;next}
n!=""&&/^ *type *:/{print n,$2;n="";if(++c==3)exit}' | while read -r n t; do
    # The library keeps '*' for each String (jni_sig_pack.hpp).
    grep -qF "$(echo "$t" | sed 's/Ljava\/lang\/String;/*/g')" "$lib" 2>/dev/null && m=known || m=none
    echo "$n $t $m"
  done
}

# K22: the status files of the work directory as one JSON document (schema 1), printed and kept
# as status.json; the *.status files stay the source (ASB reads them). Values are strings without
# quotes, backslashes or control characters; `module`, `suspended` and `seen` are arrays; `_mtime` older
# than boot_time means stale, unless below 1000000000 (written before the clock was set). monitor_mode and exec_gate_lkm (no dot) hold one bare value.
# The "@" line at the end closes the last file. No bracket regex: Magisk's busybox awk can crash
# on one when the line has UTF-8 (module.prop), so tr drops those characters, each written out:
# Android's tr (toybox) knows no range between two escapes; up to V5 it dropped every "-" instead.
# relative to the work directory
SF='module.prop monitor_mode exec_gate_lkm *.status'
status_json() {
  (cd "$WD" && for f in $SF; do [ -f $f ] && echo "@$f $(stat -c %Y $f)" && cat $f && echo; done; echo @) 2>/dev/null |
  tr -d '"\\\001\002\003\004\005\006\007\010\011\013\014\015\016\017\020\021\022\023\024\025\026\027\030\031\032\033\034\035\036\037' |
  $AWK -v b="$(boot_id)" -v t="$(sed -n 's/^btime //p' /proc/stat)" '
BEGIN{printf "{\"schema\":1,\"boot_id\":\"%s\",\"boot_time\":%d,\"files\":{",b,t}
{if(/^@/){if(n){printf "%s\"%s\":{%s",c,n,o;for(a in L)printf ",\"%s\":[%s]",a,L[a];printf "}";c=","}delete L;delete S;n=substr($1,2);o="\"_mtime\":"$2+0}
else if(!index(n,".")){if(NF)o=o",\""(n~/^m/?"mode":"state")"\":\""$0"\""}
else if(i=index($0,"=")){k=substr($0,1,i-1);v="\""substr($0,i+1)"\"";if(k~/^(module|suspended|seen)$/){L[k]=L[k]S[k]v;S[k]=","}else o=o",\""k"\":"v}}
END{print "}}"}' | tee "$WD/status.json.tmp" && mv "$WD/status.json.tmp" "$WD/status.json"
}

export_report() {
  prepare || exit 1
  stamp=$(date +%Y%m%d-%H%M%S)
  dest_dir="$DOWNLOAD_DIR"
  [ -d "$dest_dir" ] || dest_dir=/data/media/0/Download
  out="$dest_dir/KriZygisk-report-$stamp.tar.gz"
  tmp="$DIAG/report-$stamp"
  rm -rf "$tmp" && mkdir -p "$tmp" || exit 1
  status > "$tmp/status.txt" 2>&1
  (cd "$WD" && cp $SF zn_modules_state "$tmp/") 2>/dev/null
  grep -v '^exclude_apps=' "$WD/config.prop" > "$tmp/config.prop" 2>/dev/null
  for d in "$MODULES_DIR"/*; do
    [ -d "$d/zygisk" ] || [ -f "$d/zn_modules.txt" ] || continue
    st=enabled
    [ -f "$d/disable" ] && st=disabled
    echo "${d##*/} $st"
  done > "$tmp/zygisk-modules.txt"
  {
    echo "android=$(getprop ro.build.version.release) sdk=$(getprop ro.build.version.sdk)"
    # ColorOS/OxygenOS triage: the vendor skin and build tell apart the same OnePlus/OPPO/realme
    echo "rom=$(getprop ro.build.version.oplusrom.display) build=$(getprop ro.build.display.id) device=$(getprop ro.product.brand)/$(getprop ro.product.model)"
    echo "kernel=$(uname -r)"
    echo "abi=$(getprop ro.product.cpu.abi)"
    kc=$(kcaps) && echo "kernel: $kc"
  } > "$tmp/system.txt"
  # Which KRILIKD build (stack_id, tokens) and which neighbours: the line above names neither.
  { cat "$CAPS"; KS_ADB="$ADB_DIR" sh "${0%/*}/krilikd_stack.sh"; } > "$tmp/krilikd.txt" 2>/dev/null
  sigs > "$tmp/zygote-sigs.txt" 2>&1
  status_json > "$tmp/status.json" 2>/dev/null
  # The whole buffer, with what it says about itself: an empty logcat.txt can then be told apart
  # (logcat failed, the buffer starts after the event, or the lines were never written).
  logcat -d -v threadtime 2>"$tmp/logcat.err" > "$tmp/logcat.all"; lrc=$?
  # kzd/kzmon/kzcore are this module's own tags since v4.7 (the daemon's is the basename of
  # argv[0]); kzc- is a companion's. "zygisk" stays for the lines of modules and others.
  grep -iE 'zygisk|kzd[0-9]|kzmon[0-9]|kzcore[0-9]|kzc-|lsplt|bytehook|dobby|lspd|vectord' "$tmp/logcat.all" | tail -n 1000 > "$tmp/logcat.txt"
  {
    echo "rc=$lrc"
    echo "lines=$(wc -l < "$tmp/logcat.all" 2>/dev/null | tr -d ' ')"
    echo "first=$(grep -m1 -E '^[0-9]{2}-[0-9]{2} ' "$tmp/logcat.all" | cut -c1-18)"
    echo "err=$(head -n 1 "$tmp/logcat.err" 2>/dev/null)"
    echo "log_tag=$(getprop log.tag) persist_log_tag=$(getprop persist.log.tag)"
    logcat -g 2>/dev/null | head -n 4
  } > "$tmp/logcat.meta"
  rm -f "$tmp/logcat.all" "$tmp/logcat.err"
  # Key events mirrored with 'Log to dmesg' outlive the log buffer; only KriZygisk's own lines.
  dmesg 2>/dev/null | grep 'krizygisk: ' | tail -n 200 > "$tmp/dmesg.txt"
  [ -s "$tmp/dmesg.txt" ] || rm -f "$tmp/dmesg.txt"
  [ -d "$PREV" ] && cp -r "$PREV" "$tmp/prev_boot" 2>/dev/null
  tar -czf "$out" -C "$DIAG" "report-$stamp" 2>/dev/null; r=$?
  rm -rf "$tmp"
  [ $r = 0 ] || exit 1
  echo "$out"
}

# ---- Per-app scope, trial runs, integrity (read by the daemon at each app launch) ----------
# scope FILE ID add|del|set TOKENS: one line "ID=t1,t2" per module, merged, replaced atomically.
scope() {
  case "$1" in scope.prop|scope.auto) ;; *) return 2 ;; esac
  case "$2" in ''|*[!A-Za-z0-9._-]*) return 2 ;; esac
  case "$4" in *[!0-9,+-]*) return 2 ;; esac
  f=$WD/$1 l=$4
  [ "$3" = set ] || { l=$(awk -F= -v k="$2" '$1==k{print substr($0,length(k)+2)}' "$f" 2>/dev/null | tr , '\n' | grep -vx -e "$4" -e '' | tr '\n' ,); [ "$3" = add ] && l=$l$4; l=${l%,}; }
  { awk -F= -v k="$2" '$1!=k' "$f" 2>/dev/null; [ -z "$l" ] || echo "$2=$l"; } > "$f.tmp.$$" && mv "$f.tmp.$$" "$f"
}
# events.log: "<unix seconds> <text>", over 32 KB it keeps the last 16 KB.
ev() {
  e=$WD/events.log; echo "$(date +%s) $*" >> "$e"
  [ "$(wc -c < "$e")" -le 32768 ] || { tail -c 16384 "$e" | sed 1d > "$e.tmp.$$" && mv "$e.tmp.$$" "$e"; }
}
# post-fs-data, before the daemon. A module trial-run last boot (canary) is promoted unless
# crash protection suspended it (then it stays system_server-free until "allow"). A new Zygisk
# module is trial-run without system_server when canary=1. The device ABI's .so is hashed: the
# same versionCode with another hash blocks the module (+0) until "allow".
# module_hashes: "id versionCode sha256 ctime size", ctime as stat %z prints it (nanoseconds).
# One stat call covers every .so; sha256sum runs only for a module that is new, changed its
# versionCode, or whose .so has another ctime or size (user code cannot set ctime: a copy with
# its mtime set back still gets a new one). A line from before v4.0 (no ctime) is hashed once
# more; without a working stat every module is hashed, as before.
modscan() {
  [ -d "$WD" ] || return
  a=$(getprop ro.product.cpu.abi) K=$WD/known_modules H=$WD/module_hashes C=$WD/canary
  if [ -f "$C" ]; then
    while read -r i; do
      [ "$i" ] || continue
      if grep -qx "suspended=$i" "$WD/crash_protection.status" 2>/dev/null; then ev canary_hold "$i"
      else scope scope.auto "$i" del -1000; ev canary_pass "$i"; fi
    done < "$C"
    rm -f "$C"
  fi
  [ -f "$K" ] && n=1 || n=; [ "$C_canary" ] && c=1 || c=0
  slurp "$K"; KN=$nl$F; slurp "$H"; HS=$nl$F
  set --
  for s in "$MODULES_DIR"/*/zygisk/"$a".so; do [ -f "$s" ] && set -- "$@" "$s"; done
  ST=; [ $# -gt 0 ] && ST=$nl$(stat -c '%z %s %n' "$@" 2>/dev/null)$nl
  for s in "$@"; do
    d=${s%/zygisk/*}; i=${d##*/}
    prop "$d/module.prop" versionCode; v=${V:-0}
    cs=; case "$ST" in *" $s$nl"*) cs=${ST%%" $s$nl"*}; cs=${cs##*"$nl"} ;; esac
    o=; case "$HS" in *"$nl$i "*) o=${HS#*"$nl$i "}; o=${o%%"$nl"*} ;; esac
    ov=${o%% *} r=${o#* }; oh=${r%% *}
    case "$r" in *" "*) oc=${r#* } ;; *) oc= ;; esac
    if [ "$o" ] && [ "$ov" = "$v" ] && [ "$cs" ] && [ "$oc" = "$cs" ]; then h=$oh
    else h=$(sha256sum "$s"); h=${h%% *}; fi
    if [ "$o" ] && [ "$ov" = "$v" ] && [ "$oh" != "$h" ]; then
      grep -q "^$i=.*+0" "$WD/scope.auto" 2>/dev/null || { scope scope.auto "$i" add +0; ev integrity_block "$i"; }
      echo "$i $ov $oh"
    else
      [ "$o" ] && [ "$ov" != "$v" ] && scope scope.auto "$i" del +0
      echo "$i $v $h${cs:+ $cs}"
    fi
    case "$KN" in *"$nl$i$nl"*) ;; *) [ "$n$c" = 11 ] && scope scope.auto "$i" add -1000 && echo "$i" >> "$C" && ev canary_start "$i" ;; esac
    echo "$i" >&3
  done > "$H.tmp" 3> "$K.tmp"
  mv "$H.tmp" "$H"; mv "$K.tmp" "$K"
}
allow() {
  scope scope.auto "$1" del +0 && scope scope.auto "$1" del -1000 || return 1
  awk -v k="$1" '$1!=k' "$WD/module_hashes" > "$WD/h.tmp" 2>/dev/null; mv "$WD/h.tmp" "$WD/module_hashes"
  ev allow "$1"
}
selftest() {
  KZ_LANG=$1; status >/dev/null
  [ "$ERR" = 1 ] && v=fail || { [ "$WARN$UNK" = 00 ] && v=ok || v=warn; }
  echo "verdict=$v"; echo "reason=$(printf '%s\n' "$NOTES" | sed -n '2s/^- //p')"
}

case "$1" in status|export|sigs|json|selftest) awk_init ;; esac
case "$1" in
  boot) tl pfd_start reset; capture >/dev/null 2>&1; guard; r=$?; tl pfd_end; exit $r ;;
  capture) capture ;;
  boot-completed) boot_completed ;;
  status) status; exit $? ;;
  export) export_report ;;
  sigs) sigs ;;
  json) status_json ;;
  guard) guard ;;
  safe-now) safe_now ;;
  service) tl service_start; safe_now ;;
  guard-clear) guard_clear ;;
  scope|ev) c=$1; shift; $c "$@" ;;
  allow) allow "$2" ;;
  selftest) selftest "$2" ;;
  *) echo "usage: diagnostics.sh boot|capture|boot-completed|guard|safe-now|service|guard-clear|status|export" >&2; exit 2 ;;
esac
