#!/system/bin/sh
umask 022
# KriZygisk autodiag: automatic detector diagnostics. Debug builds only (a release ZIP does
# not carry this file, and diagnostics.sh ignores the B flag without it).
#
#   autodiag.sh boot     post-fs-data.sh: exit 0 when this is a B boot (then no Zygisk at all)
#   autodiag.sh daemon   service.sh starts it in the background, once per boot
#   autodiag.sh action   the Action button: status; a second press within 30 s switches A/B
#   autodiag.sh status   the same status, nothing switched
#   autodiag.sh bundle   pack the collected sessions again (parts of at most 25 MB)
#
# After boot it snapshots the zygotes once. Then it watches for detector apps. When one starts,
# it records the memory maps of all its processes (main, app zygote, isolated), its mounts, fds
# and threads, the zygote64 maps, its logcat lines, KriZygisk's own state and a few screenshots
# while the app is on screen. When the app has been closed or left in the background, the session
# becomes one .tar.gz in /sdcard/Download/KriZygisk_autodiag. All sessions are packed into
# /sdcard/Download/KriZygisk_autodiag_N.tar, each part under 25 MB (a chat upload limit).
# Nothing is sent anywhere. Screenshots are taken only while the detector itself is on screen.
#
# A/B: mode A is a normal boot with KriZygisk. Mode B (flag $ST/noinject) boots without Zygisk:
# "boot" below keeps the monitor out of that boot, the way the boot guard's Safe mode does, while
# this collector still runs. Comparing the same detector in A and B shows what KriZygisk adds.

MODDIR=${0%/*}
if [ -z "$KZ_BB" ]; then
  for BB in /data/adb/ksu/bin/busybox /data/adb/ap/bin/busybox /data/adb/magisk/busybox; do
    [ -x "$BB" ] && exec env KZ_BB="$BB" "$BB" sh "$0" "$@"
  done
fi
# WD (the daemon's work directory) and DIAG_ROOT.
. "$MODDIR/bootlib.sh" >/dev/null 2>&1
DIAG_ROOT="${DIAG_ROOT:-/data/adb/krizygisk}"
ST="${KZ_AUTODIAG_STATE:-$DIAG_ROOT/autodiag}"
DL="${KZ_AUTODIAG_DL:-/sdcard/Download}"
OUTD="$DL/KriZygisk_autodiag"
PART_MAX=${KZ_AUTODIAG_PART_MAX:-$((25 * 1024 * 1024))}
MAX_SESSIONS=40
MAX_SHOTS=3
PS=/system/bin/ps; [ -x "$PS" ] || PS=ps

# Detectors known by package; anything else is matched by the words in is_target.
KNOWN=" com.chunqiunativecheck com.reveny.nativecheck icu.nullptr.nativetest io.github.vvb2060.mahoshojo
 io.github.vvb2060.keyattestation com.zhenxi.hunter me.garfieldhan.holmes luna.safe.luna com.byxiaorun.detector
 io.github.huskydg.memorydetector com.tsng.applistdetector gr.nikolasspyr.integritycheck krypton.tbsafetychecker
 com.android.nativetest io.github.rabehx.securify com.studio.duckdetector com.eltavine.duckdetector "

upt() { read -r u _ < /proc/uptime; echo "${u%.*}"; }
log() { echo "$(date '+%m-%d %H:%M:%S') $*" >> "$ST/autodiag.log"; }

# Package of an app process name: com.x.y, com.x.y:svc and com.x.y_zygote are all com.x.y.
pkg_of() { p=${1%%:*}; echo "${p%_zygote}"; }

is_target() {
  case "$KNOWN" in *" $1 "*) return 0 ;; esac
  [ -f "$OUTD/targets.txt" ] && grep -qx -e "$1" -e '\*' "$OUTD/targets.txt" 2>/dev/null && return 0
  case "$1" in
    com.android.*|android.*|com.google.*|com.oplus.*|com.coloros.*|com.heytap.*|com.oneplus.*|com.qualcomm.*|\
    com.qti.*|org.codeaurora.*|vendor.*|com.nearme.*|com.finshell.*|me.weishu.*|com.rifsxd.*|com.sukisu.*|\
    me.bmax.*|org.lsposed.*|io.github.lsposed.*|com.topjohnwu.*|io.github.huskydg.magisk|bin.mt.*|org.telegram.*) return 1 ;;
  esac
  case "$1" in
    *detect*|*check*|*native*|*hunter*|*holmes*|*ruru*|*momo*|*attest*|*integrity*|*safety*|*luna*|*duck*|\
    *mahoshojo*|*nullptr*|*reveny*|*applist*|*rootbeer*|*envcheck*|*risk*) return 0 ;;
  esac
  return 1
}

notify() {
  cmd notification post -S bigtext -t 'KriZygisk autodiag' kzautodiag "$1" >/dev/null 2>&1 && return
  su 2000 -c "cmd notification post -S bigtext -t 'KriZygisk autodiag' kzautodiag '$1'" >/dev/null 2>&1
}

# dump_proc PID DIR TAG LABEL SMAPS(0|1): first call writes the one-off files, every call a maps copy.
dump_proc() {
  p=$1 f="$2/$3_$1"
  [ -r "/proc/$p/maps" ] || return 1
  if [ ! -f "$f.status" ]; then
    { echo "# cmdline=$(tr '\0' ' ' < "/proc/$p/cmdline" 2>/dev/null | cut -c1-200)"
      echo "# seen_at=$4 selinux=$(cat "/proc/$p/attr/current" 2>/dev/null) oom_score_adj=$(cat "/proc/$p/oom_score_adj" 2>/dev/null)"
      cat "/proc/$p/status"; } > "$f.status" 2>&1
    cat "/proc/$p/mountinfo" > "$f.mountinfo" 2>/dev/null
    ls -l "/proc/$p/fd" > "$f.fd" 2>&1
    for tk in /proc/"$p"/task/*; do printf '%s %s\n' "${tk##*/}" "$(cat "$tk/comm" 2>/dev/null)"; done > "$f.threads" 2>/dev/null
    tr '\0' '\n' < "/proc/$p/environ" 2>/dev/null | grep -E '^(LD_|CLASSPATH|BOOTCLASSPATH|ANDROID_)' > "$f.env"
  fi
  cat "/proc/$p/maps" > "$f.maps.$4" 2>/dev/null
  [ "$5" = 1 ] && cat "/proc/$p/smaps" > "$f.smaps.$4" 2>/dev/null
  return 0
}

zygotes() { for z in zygote64 zygote webview_zygote; do for p in $(pidof "$z" 2>/dev/null); do echo "$z $p"; done; done; }

kz_state() { # DIR
  mkdir -p "$1/kz"
  cp "$MODDIR/module.prop" "$1/kz/module.prop.installed" 2>/dev/null
  for f in "$WD"/*.status "$WD"/module.prop "$WD"/config.prop "$WD"/monitor_mode "$WD"/exec_gate_lkm; do
    [ -f "$f" ] && cp "$f" "$1/kz/" 2>/dev/null
  done
  [ -f "$WD/events.log" ] && tail -n 400 "$WD/events.log" > "$1/kz/events.log" 2>/dev/null
  cp "$DIAG/boot.state" "$1/kz/" 2>/dev/null
}

device_info() { # to stdout
  { echo "mode_this_boot=$(cat "$ST/boot_mode" 2>/dev/null)"
    echo "date=$(date)"; echo "kernel=$(uname -r)"
    for k in ro.product.model ro.build.fingerprint ro.build.version.sdk ro.build.display.id; do echo "$k=$(getprop "$k")"; done
    echo "== modules"
    for m in /data/adb/modules/*/; do
      id="${m%/}"; id="${id##*/}"; s=on; [ -f "${m}disable" ] && s=off; [ -f "${m}remove" ] && s=remove
      echo "   $id [$s] $(grep -m1 '^version=' "${m}module.prop" 2>/dev/null | cut -d= -f2-)"
    done; } 2>&1
}

pack() { # NAME (a directory in OUTD) -> NAME.tar.gz
  ( cd "$OUTD" && tar czf "$1.tar.gz.tmp" "$1" && mv "$1.tar.gz.tmp" "$1.tar.gz" && rm -rf "$1" )
}

# Parts of at most PART_MAX, whole session archives only, oldest first.
bundle() {
  rm -f "$DL"/KriZygisk_autodiag_[0-9]*.tar
  n=1 sz=0 files=
  for a in $(ls -tr "$OUTD" 2>/dev/null | grep '\.tar\.gz$'); do
    s=$(stat -c %s "$OUTD/$a" 2>/dev/null || echo 0)
    if [ -n "$files" ] && [ $((sz + s)) -gt "$PART_MAX" ]; then
      ( cd "$OUTD" && tar cf "$DL/KriZygisk_autodiag_$n.tar" $files ); n=$((n + 1)) sz=0 files=
    fi
    files="$files $a" sz=$((sz + s))
  done
  [ -n "$files" ] && ( cd "$OUTD" && tar cf "$DL/KriZygisk_autodiag_$n.tar" $files )
}

prune() {
  c=$(ls "$OUTD" 2>/dev/null | grep -c '\.tar\.gz$')
  while [ "$c" -gt "$MAX_SESSIONS" ]; do
    o=$(ls -tr "$OUTD" | grep '\.tar\.gz$' | head -n 1); rm -f "$OUTD/$o"; c=$((c - 1))
  done
}

baseline() {
  name="boot_$(date +%m%d_%H%M%S)_$MODE" d="$OUTD/$name"
  mkdir -p "$d"
  device_info > "$d/info.txt"
  zygotes | while read -r z p; do dump_proc "$p" "$d" "$z" boot "$([ "$z" = zygote64 ] && echo 1 || echo 0)"; done
  for p in $(pidof system_server 2>/dev/null); do dump_proc "$p" "$d" system_server boot 0; done
  kz_state "$d"
  logcat -d -b main,system,crash -v threadtime 2>/dev/null | grep -iE 'kz|zygisk|nomount|susfs|krilikd' | tail -n 3000 > "$d/logcat_kz.txt"
  dmesg 2>/dev/null | grep -iE 'krilikd|zygisk|kzd|kzmon|susfs|nomount|ptrace' | tail -n 500 > "$d/dmesg.txt"
  pack "$name"; log "baseline $name"
}

# --- the session (one at a time) ----------------------------------------------------------------
S_PKG=
session_start() { # PKG
  S_PKG=$1 S_T0=$(upt) S_SEEN=' ' S_LASTFG=$(upt) S_LASTSHOT=0 S_SHOTS=0 S_LASTHASH= S_FG=0 S_SHOTFAIL=0 S_SCHED='3 10 25 50 90 150' S_GONE=0
  S_NAME="$(date +%m%d_%H%M%S)_${MODE}_$1" S_DIR="$OUTD/$S_NAME"
  mkdir -p "$S_DIR"
  zygotes | while read -r z p; do dump_proc "$p" "$S_DIR" "$z" start 0; done
  logcat -v threadtime -b main,system,crash -T 3000 > "$S_DIR/.logcat.raw" 2>/dev/null &
  S_LOGPID=$!
  log "session start $S_NAME"
}

tag_of() { # NAME UID
  case "$1" in
    "$S_PKG") echo main ;;
    "$S_PKG"_zygote) echo appzygote ;;
    "$S_PKG":*) echo "sub-$(echo "${1#*:}" | tr -c 'A-Za-z0-9_\n' '_' | cut -c1-24)" ;;
    *) echo "iso-$(echo "$1" | tr -c 'A-Za-z0-9_.\n' '_' | cut -c1-40)" ;;
  esac
}

session_tick() { # LIST (pid uid name lines)
  now=$(upt) e=$(( $(upt) - S_T0 )) alive=0 main=
  # New processes of the detector (and isolated processes started meanwhile): dumped at once.
  while read -r p u n; do
    case "$n" in
      "$S_PKG"|"$S_PKG"_zygote|"$S_PKG":*) ;;
      *sandboxed_process*|*privileged_process*|*webview*|crash_dump*) continue ;;
      # Another app's isolated process (com.x.y:...) is not this detector's.
      *.*.*) continue ;;
      *) [ "$u" -ge 90000 ] 2>/dev/null || continue ;;
    esac
    case "$n" in "$S_PKG"|"$S_PKG"_zygote) alive=1 ;; esac
    [ "$n" = "$S_PKG" ] && main=$p
    case "$S_SEEN" in *" $p "*) continue ;; esac
    dump_proc "$p" "$S_DIR" "$(tag_of "$n" "$u")" "t$e" 0 && S_SEEN="$S_SEEN$p "
  done <<EOF
$1
EOF
  # Scheduled snapshots of every process still alive; smaps at 10 s.
  set -- $S_SCHED
  if [ -n "$1" ] && [ "$e" -ge "$1" ]; then
    sm=0; [ "$1" = 10 ] && sm=1
    for p in $S_SEEN; do
      [ -r "/proc/$p/maps" ] || continue
      for f in "$S_DIR"/*_"$p".status; do t=${f##*/}; t=${t%_"$p".status}; dump_proc "$p" "$S_DIR" "$t" "t$1" "$sm"; done
    done
    shift; S_SCHED="$*"
  fi
  # On screen: oom_score_adj 0 is the top app. Screenshots only then, unchanged ones dropped.
  if [ -n "$main" ] && [ "$(cat "${KZ_AUTODIAG_OOM_DIR:-/proc}/$main/oom_score_adj" 2>/dev/null)" = 0 ]; then
    S_LASTFG=$now S_FG=$((S_FG + 1))
    # The first few distinct screens, then one rolling screen_last.png: the verdict the user saw
    # last before leaving the detector.
    if [ $((now - S_LASTSHOT)) -ge 7 ] && [ "$e" -ge 4 ]; then
      S_LASTSHOT=$now
      if [ "$S_SHOTS" -lt "$MAX_SHOTS" ]; then sh_f="$S_DIR/screen_t$e.png"; else sh_f="$S_DIR/.screen_new.png"; fi
      if screencap -p "$sh_f" 2>/dev/null && [ -s "$sh_f" ]; then
        h=$(md5sum "$sh_f" | cut -d' ' -f1)
        if [ "$h" = "$S_LASTHASH" ]; then rm -f "$sh_f"
        elif [ "$S_SHOTS" -lt "$MAX_SHOTS" ]; then S_LASTHASH=$h S_SHOTS=$((S_SHOTS + 1))
        else S_LASTHASH=$h; mv -f "$sh_f" "$S_DIR/screen_last.png"; fi
      else rm -f "$sh_f"; S_SHOTFAIL=$((S_SHOTFAIL + 1)); fi
    fi
  fi
  # The end: the app is gone, or it has been off screen for 15 s (after 30 s), or 4 minutes passed.
  [ "$alive" = 1 ] && S_GONE=0 || S_GONE=$((S_GONE + 1))
  if [ "$S_GONE" -ge 3 ] || { [ "$e" -ge 30 ] && [ $((now - S_LASTFG)) -ge 15 ]; } || [ "$e" -ge 240 ]; then
    session_end
  fi
}

session_end() {
  e=$(( $(upt) - S_T0 ))
  for p in $S_SEEN; do
    [ -r "/proc/$p/maps" ] || continue
    for f in "$S_DIR"/*_"$p".status; do t=${f##*/}; t=${t%_"$p".status}; dump_proc "$p" "$S_DIR" "$t" final 1; done
  done
  zygotes | while read -r z p; do dump_proc "$p" "$S_DIR" "$z" end 0; done
  sleep 1; kill "$S_LOGPID" 2>/dev/null; wait "$S_LOGPID" 2>/dev/null
  # Only the detector's own lines, the zygotes' and KriZygisk's: not the rest of the phone.
  pids="$S_SEEN $(zygotes | while read -r z p; do printf '%s ' "$p"; done)"
  awk -v pids="$pids" -v pkg="$S_PKG" 'BEGIN{n=split(pids,a," ");for(i=1;i<=n;i++)k[a[i]]=1}
    ($3 in k) || tolower($0) ~ /kzcore|kzd|kzmon|zygisk|krilikd/ || index($0,pkg) {print}' "$S_DIR/.logcat.raw" > "$S_DIR/logcat.txt" 2>/dev/null
  rm -f "$S_DIR/.logcat.raw"
  kz_state "$S_DIR"
  { device_info
    echo "== session"; echo "package=$S_PKG"; echo "seconds=$e"; echo "pids=$S_SEEN"; echo "screenshots=$S_SHOTS last=$([ -f "$S_DIR/screen_last.png" ] && echo yes || echo no)"
    echo "on_screen_ticks=$S_FG screencap_failed=$S_SHOTFAIL"
    dumpsys package "$S_PKG" 2>/dev/null | grep -m2 -E 'versionName|versionCode'; } > "$S_DIR/info.txt" 2>&1
  pack "$S_NAME"; prune; bundle
  done_l="$done_l${S_SEEN# }"
  log "session end $S_NAME ${e}s shots=$S_SHOTS"
  parts=$(ls "$DL"/KriZygisk_autodiag_[0-9]*.tar 2>/dev/null | wc -l)
  notify "Лог собран: $S_PKG ($e с, режим $MODE). Отправь файлы KriZygisk_autodiag_*.tar из Download (частей: $parts)."
  S_PKG=
}

daemon() {
  mkdir -p "$ST" && chmod 0700 "$ST"
  if [ -f "$ST/pid" ]; then
    read -r op < "$ST/pid"
    case "$(tr '\0' ' ' 2>/dev/null < "/proc/$op/cmdline")" in *autodiag.sh*daemon*) exit 0 ;; esac
  fi
  echo $$ > "$ST/pid"
  MODE=A; [ -f "$ST/noinject" ] && MODE=B
  echo "$MODE" > "$ST/boot_mode"; rm -f "$ST/done"; done_l=' '; : > "$ST/skipped"
  : > "$ST/autodiag.log"; log "daemon $$ mode $MODE"
  until [ "$(getprop sys.boot_completed)" = 1 ]; do sleep 2; done
  # The shared storage exists once the user has unlocked the phone.
  until mkdir -p "$OUTD" 2>/dev/null && : > "$OUTD/.w" 2>/dev/null; do sleep 3; done
  rm -f "$OUTD/.w"
  sleep "${KZ_AUTODIAG_SETTLE:-8}"
  baseline; bundle
  notify "Режим $MODE: автосбор включён. Открывай детекторы по очереди и жди их результата; лог соберётся сам, когда закроешь детектор или уйдёшь с него."
  while :; do
    list=$($PS -A -o PID,UID,NAME 2>/dev/null | awk 'NR>1 && $2>=10000')
    if [ -n "$S_PKG" ]; then
      session_tick "$list"; sleep 0.5 2>/dev/null || sleep 1
      continue
    fi
    live=' '
    while read -r p u n; do
      [ -n "$p" ] || continue
      case "$n" in *:*) continue ;; esac
      case "$done_l" in *" $p "*) live="$live$p "; continue ;; esac
      k=$(pkg_of "$n")
      if is_target "$k"; then session_start "$k"; live=; break; fi
      grep -qx "$k" "$ST/skipped" 2>/dev/null || echo "$k" >> "$ST/skipped"
      done_l="$done_l$p "; live="$live$p "
    done <<EOF
$list
EOF
    # Forget the pids that are gone: the list stays short, and a pid that comes back belongs to
    # another app. A pid that one listing misses while its process lives is kept.
    if [ -n "$live" ] && [ -n "$list" ] && [ ${#live} -ne ${#done_l} ]; then
      for q in $done_l; do case "$live" in *" $q "*) ;; *) [ -d "/proc/$q" ] && live="$live$q " ;; esac; done
      done_l=$live
    fi
    [ -n "$S_PKG" ] && session_tick "$list"
    sleep 1
  done
}

status() {
  mode=$(cat "$ST/boot_mode" 2>/dev/null); next=A; [ -f "$ST/noinject" ] && next=B
  alive=no
  if [ -f "$ST/pid" ]; then read -r op < "$ST/pid"
    case "$(tr '\0' ' ' 2>/dev/null < "/proc/$op/cmdline")" in *autodiag.sh*daemon*) alive=yes ;; esac; fi
  echo "=== KriZygisk autodiag (debug) ==="
  echo "Сборщик: $([ $alive = yes ] && echo работает || echo 'не запущен')"
  echo "Режим этой загрузки: ${mode:-?} $([ "$mode" = B ] && echo '(без Zygisk)' || echo '(с KriZygisk)')"
  echo "Режим после перезагрузки: $next"
  echo "Сессии:"
  ls -tr "$OUTD" 2>/dev/null | grep '\.tar\.gz$' | sed 's/^/  /; s/\.tar\.gz$//'
  echo "Отправить мне:"
  for f in "$DL"/KriZygisk_autodiag_[0-9]*.tar; do [ -f "$f" ] && echo "  $f ($(( $(stat -c %s "$f") / 1024 )) КБ)"; done
  [ -s "$ST/skipped" ] && echo "Не детекторы (пропущены): $(sort -u "$ST/skipped" | head -n 30 | tr '\n' ' ')"
}

action() {
  now=$(date +%s) last=0
  [ -f "$ST/action_stamp" ] && read -r last < "$ST/action_stamp"
  status; echo
  if [ "$last" -gt 0 ] 2>/dev/null && [ $((now - last)) -le 30 ]; then
    rm -f "$ST/action_stamp"
    if [ -f "$ST/noinject" ]; then rm -f "$ST/noinject"; echo ">>> После перезагрузки: режим A (с KriZygisk). Перезагрузись."
    else mkdir -p "$ST" && : > "$ST/noinject"; echo ">>> После перезагрузки: режим B (без Zygisk). Перезагрузись."; fi
  else
    mkdir -p "$ST" && echo "$now" > "$ST/action_stamp"
    echo "Сравнение A/B: нажми Action ещё раз в течение 30 с, чтобы переключить режим следующей загрузки."
  fi
}

# post-fs-data of a B boot: what diagnostics.sh boot does (evidence of the previous boot), then
# this boot is marked as one without Zygisk: active=0, so the later stages skip it (safe_now)
# and the boot guard counts no failure for it.
boot() {
  [ -f "$ST/noinject" ] || return 1
  sh "$MODDIR/diagnostics.sh" capture >/dev/null 2>&1
  load_state; f=$S_failed; case "$f" in ''|*[!0-9]*) f=0 ;; esac
  write_state "$BID" 0 "$f" 0
  printf 'schema=1\nstate=autodiag_b\nfailed_boots=%s\nlimit=2\nrival=\n' "$f" > "$WD/boot_guard.status" 2>/dev/null
  # The card says why; it names Monitor, so the monitor's parser replaces it at the next A boot.
  mp="${KZ_MODULE_PROP:-$MODDIR/module.prop}"
  sed 's/^description=.*/description=[🟠 KriZygisk · 🛰️ Monitor ⏸ · 🧪 Autodiag B: Zygisk off]/' "$mp" > "$mp.tmp" 2>/dev/null \
    && cat "$mp.tmp" > "$mp"; rm -f "$mp.tmp"
  rm -f "$WD/modules.status" "$WD/monitor_mode" "$WD/kernel_hiding.status" "$WD/watcher.status" "$WD/launch.status" 2>/dev/null
  return 0
}

case "$1" in
  boot) boot ;;
  daemon) daemon ;;
  action) action ;;
  status) status ;;
  bundle) bundle ;;
  *) echo "usage: autodiag.sh boot|daemon|action|status|bundle" >&2; exit 2 ;;
esac
