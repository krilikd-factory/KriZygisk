# KriZygisk upstream and provenance

KriZygisk is an independent fork. It is not an upstream release and is not endorsed by the
upstream authors.

| | |
|---|---|
| Fork repository | https://github.com/krilikd-factory/KriZygisk |
| Fork base (default branch `master`) | `8612bc4599278de89cc093b51d42c1c864bec9c4` (tree `0140ef3a34fb349d853d9b1a5c81817c8923c262`) |
| Direct parent | NyaZygisk by NkBe — https://github.com/HSSkyBoy/NyaZygisk (also published as Nk-Be/NyaZygisk) |
| Original project | NeoZygisk by JingMatrix — https://github.com/JingMatrix/NeoZygisk |
| Base version | NyaZygisk v2.6; KriZygisk versions: `v2.6-kri.1`, then its own line from `v2.7` |
| License | GNU GPL v3.0 (unchanged; see `LICENSE`). Copyright stays with the original authors for their code. |

## Upstream authors

KriZygisk started from NyaZygisk at `8612bc4` (2026-11-24, nine commits after v2.6). These people
wrote the 410 commits up to that point (name as in the commit, number of commits):
Nullptr (109), JingMatrix (98), 5ec1cff (82), NkBe (73), Neko Beillc (33), HSSkyBoy (6), baaad (2), Stone (1), nafh4x (1), 小潼 (1), JingaMatrix (1), Ylarod (1), LoveSy (1), Howard Wu (1).

Their original commits are on the branch `history-2026-12-15`, with KriZygisk's own commits before
that date. `main` starts from one commit of krilikd that holds the whole tree (`e039506`), so
`git blame` and GitHub's contributor list on `main` show krilikd for the lines that came with it.
That is not a claim of authorship: the author of an inherited line is in
`git blame 8612bc4 -- <file>`.

Changes ported later are listed below by the hash of the original commit. For NyaZygisk the author
is NkBe unless the original commit names someone else. From 2026-12-31 the commit message of a
ported change names the original commit and its author too.

## Intentional differences

1. **Identity.** Name, version suffix, ZIP names (`KriZygisk-…-release.zip` / `-debug.zip`
   with `.sha256` sidecars), CI display names and log greetings say KriZygisk.
   - The module id is `krizygisk`. Up to v4.8 it was `zygisksu`, the id Zygisk Next, NeoZygisk and
     NyaZygisk share; see "Own module id" below for who reads it, what the change costs and how an
     earlier install is moved over.
   - The work directory stays `/data/system_de/kzd`. That is an inherited storage and
     protocol namespace, not branding: the daemon, injector, monitor and WebUI share it, and
     existing `config.prop` files live there.
   - Internal compatibility names stay as they are: `libzygisk.so`, `zygisk-ptrace*`, the
     Zygisk API exports, the `NeoZygiskWebUi` bridge, the ZN socket/protocol and the companion
     credentials and ACK.
2. **Own update channel and banner, none of upstream's.** The upstream `updateJson` and remote
   banner are removed. From v2.7 `module.prop` points at this repository's `update.json`
   (rewritten by the Release workflow for each published release) and `banner.png`.
3. **`config.prop` watcher.** The one-second `stat()` loop is replaced by an inotify watcher
   with a blocking `poll()` and no timeout.
   - The watcher coalesces bursts and recovers from directory delete/recreate and from
     `IN_Q_OVERFLOW`.
   - Reloads are transactional: last-known-good is kept on any read or parse error.
   - A generation guard keeps a stale answer out of the process-flag cache.
   - If inotify is unavailable, the daemon falls back to per-request reads instead of a timer.
   - Status is written to `watcher.status`.
   - Source: `loader/src/daemon/config_watch.c` and `exclude.c` (was `zygiskd/src/config_watch.rs`,
     `exclude.rs`, `cache_guard.rs`). Host tests: `loader/test/zygiskd_host`.
4. **No automatic property spoofing.** The inherited `spoof.prop` path (applying every
   `key=value`, including bootloader, verified-boot, vbmeta, warranty, OEM-unlock and build
   identity overrides, plus a random vbmeta digest fallback) is no longer run.
   - An existing `spoof.prop` is kept on disk but not read.
   - The only property writer is the opt-in, OFF-by-default "Safe resetprop for OnePlus"
     (`module/src/safe-resetprop.sh`). It uses a fixed allowlist, a device gate and a boot
     gate, never creates a property, and reads back every write.
   - Mock tests: `module/test/safe-resetprop/run.sh`.
   - It is not a root, Zygisk, bootloader or attestation hiding feature.
5. **Installer conflict check.** Another enabled Zygisk implementation under its own id
   (Zygisk Next and its forks, ReZygisk/MeowZygisk/BreZygisk, YukiZygisk, OnyxZygisk, ZNNext), or
   one built into the root manager, stops the install with instructions. No other project's
   module is disabled or removed. MeowZygisk is named as such (it keeps the id `rezygisk`).
6. **WebUI.** Full Russian translation; Russian is the default when nothing was chosen. Three
   themes in the header: AMOLED dark, light and Liquid Glass (translucent blurred surfaces over
   a still backdrop, dark text palette; no canvas). Small motion marks what is live: the status
   lamps breathe, cards arrive in turn, and a lamp blinks faster when something is wrong. It is
   CSS only (opacity and transform), runs only while the page is open, and is off with the
   system's "remove animations". The page draws edge to edge
   (it requests KernelSU's `insets.css` and pads by `--window-inset-*` / `env()`), so the
   manager no longer paints a grey strip above it. The WebUI shows watcher and safe-resetprop
   status (refreshed only on open and on manual refresh).
   - Styled after AutoSystemBoost's WebUI: capsule switches, mint-to-cyan accents, washed cards
     and ASB's floating navigation dock.
   - 15 languages. Russian (default) and English are inside `script.js`; the other 13 are one file
     each (`module/i18n/<code>.json`, built into `webroot/locales/<code>.js` by
     `module/test/webui/locales.js`), and only the chosen one is loaded. Arabic (right to left)
     was dropped earlier at the owner's request.
   - The device card shows AutoSystemBoost (version, enabled/disabled/pending removal, and
     whether its Zygisk part is installed or parked), read from its `module.prop` and marker
     files only.

7. **ASB integration and lighter launches.**
   - The status files in the work directory are a documented read-only interface:
     - `module.prop`: `monitor_status`, `zygote_<abi>_status`, `daemon_<abi>_status`;
     - `watcher.status`;
     - `safe-resetprop.status`.
   - AutoSystemBoost reads them for its device page and `asbdiag`.
   - Per-process hook and ZN-plan logs are debug-only in release builds (LOGD / `debug!`). Warnings and errors are unchanged.
8. **Module card.** The status reads `[🟢 KriZygisk · 🛰️ Monitor ✅ · 🧬 Zygote 64-bit ✅]`. The parser strips both this form and the old `[Monitor: ...]` form. The static description is empty, so the card shows only that status block.

9. **ZN `pltHook` (`loader/src/injector/zn_hook.cpp`).** Host tests:
   `loader/test/zn_hook_host/run.sh` builds the real `zn_hook.cpp` with the pinned LSPlt and
   YukiPLT sources for x86_64 Linux (plain and ASan/UBSan). ByteHook and Dobby are not
   exercised there. Each change below has a test that failed before it:
   - **Image identity.** A chain is keyed by the load, not only by (dev, inode): the ELF
     header's address and file offset, found by checking the header's PT_LOAD layout
     against the mappings. Two libraries stored uncompressed in one APK no longer share a
     chain (before: the second hook "succeeded" without patching its own GOT).
   - **Reload.** A chain whose slot no longer routes to it (library dlclosed and reloaded at
     the same address) is dropped without writing, and the new hook is installed. Chains of
     unmapped images are reaped. On the LSPlt path such an address is refused afterwards,
     because LSPlt keeps per-address backup state for the old load.
   - **Original published valid.** Before a first hook the trampoline slot is pre-filled with
     the value the GOT holds, so `*original` is callable as soon as it is published (before:
     a thread still inside a handler from an earlier chain could jump to null; LSPlt path:
     the GOT switched before `*original` was filled).
   - **LSPlt requests.** Requests carry the header's file offset and are committed against
     the load's own mappings, so LSPlt matches and dequeues them in the same call (before: an
     unmatched request stayed queued with a pointer to a dead stack slot and later patched
     another load). A failed commit rolls back slots that already hold the replacement.
     LSPlt now reads `/proc/self/maps` once per hook instead of twice.
   - **Lifecycle.** A no-execmem chain handed from YukiPLT to LSPlt is unwound through LSPlt
     to the value LSPlt recorded, then restored by YukiPLT, so no private GOT copy or moved
     page stays mapped after the last unhook.
   - Anonymous and custom-linker images get an explicit "unsupported" error.
10. **LSPlt** is pinned to upstream `a89012e` (was `2cfb537`): `DT_ANDROID_REL(A)` is decoded as
   packed relocations (before: GLOB_DAT imports in APS2 tables were not found), plus the
   anonymous-continuation fix `9df80d4`. ByteHook is unchanged; YukiPLT was later moved from
   `289d10b` to `192e931` (see "YukiPLT 192e931" below).

11. **Kernel-level hiding (`loader/src/daemon/kernel_hiding.c`).** On KernelSU with SUSFS the kernel
   unmounts module traces per app at setuid. The daemon detects SUSFS once per boot (`ksu_susfs`
   or `susfs` in `/data/adb/ksu/bin`, `show version`, 2 s timeout), keeps `kernel_umount` on instead
   of turning it off, and sets two private process flags: `PROCESS_KERNEL_HIDING` (bit 25, Zygote is
   not scanned or unmounted) and `PROCESS_KERNEL_UNMOUNTS` (bit 24, this uid is on the manager's
   umount list, so no clean-namespace switch). Both are in `PRIVATE_MASK`; modules never see them.
   KriZygisk's own exclusion list, `webview_zygote` and `FORCE_DENYLIST_UNMOUNT` keep the switch.
   `kernel_hiding=auto|on|off` in `config.prop`; status in `kernel_hiding.status`; WebUI tile.
   Host tests: `loader/test/zygiskd_host/test_kh.c`.

12. **C port, stage 1: `loader/src/common` (`*.c`).** The daemon client, socket and descriptor
   I/O, the line reader, `kernel_keeps_ptrace_message`, `DlopenMem` and the `__cxa_demangle` stub
   are C (C API in `zkd_daemon.h`, `zkd_socket.h`, `zkd_misc.h`). `daemon.hpp`, `files.hpp`,
   `dl.hpp` and `misc.hpp` are thin inline C++ wrappers, so the injector and the ptracer are
   unchanged for now; they move to C in later stages. The unused `parse_int` and the internal-only
   `socket_utils.hpp` are gone. `loader/test/common_host/run.sh` runs 73 scenarios against a fake
   daemon (every request byte, passed descriptor, timeout and log line) with the C sources and with
   the C++ sources of `36da78a`, and requires identical transcripts; the C build also runs under
   ASan + UBSan.

13. **Lighter build and launches.**
   - `zygiskd` uses `anyhow` without its `std` feature: errors and their context are unchanged,
     but std's backtrace symbolizer (gimli, addr2line, rustc_demangle, libunwind) is no longer
     linked; panics already abort without unwinding. arm64 `zygiskd` 359,968 -> 231,880 bytes.
   - Release builds ship the WebUI without indentation, blank lines and comments (line by
     line, so every line break stays); the WebUI test suite runs against that output too.
   - Zygote reads `config.prop` once right before a fork or specialize; the new process answers
     the custom-linker and anonymous-memory questions for every module it loads from that copy
     instead of opening the file again per module (`take_config_snapshot`, `clean.cpp`).
   - Installed on arm64 (binaries, scripts, WebUI): 1,017,399 -> 871,909 bytes.

14. **Crash protection, module results, diagnostics** (ideas from YukiZygisk, Apache-2.0;
   the code here is our own). `loader/src/daemon/crash_guard.c`: inotify on /data/tombstones, strict
   attribution (Zygote or system_server; frame `#00`, or the first non-libc frame of an abort)
   by ELF build id, suspension per boot id in `crash_protection.status`. Module results arrive
   once per start/refresh through `PROCESS_WANT_MODULE_REPORT` (bit 23) and `ReportModuleLoads`;
   `modules.status` feeds the WebUI. `denylist_mode` (`loader/src/daemon/settings.c`), `dmesg_log`.
   `module/src/diagnostics.sh` (+ `action.sh`, `boot-completed.sh`): previous-boot evidence,
   Action output, report export on request. Tests: `loader/test/zygiskd_host` (crash guard, settings),
   `module/test/diagnostics/run.sh` (ash and mksh), WebUI suite.

15. **Thread quiesce for inline hooks, public atexit fallback.** `loader/src/injector/quiesce.cpp`:
   Dobby's only write to live code (`DobbyCodePatch`, wrapped with `-Wl,--wrap`) runs for a hooked
   function while every other thread is held in a real-time signal handler outside the patched
   bytes; a thread found inside makes it retry (5 attempts). Nothing is allocated while threads
   are held (getdents64 on a stack buffer), held threads free themselves after 1 s, and a thread
   that does not answer in 50 ms (it blocks the signal) means the patch is written as before.
   Single-threaded processes skip it. Chained hooks never patch code (atomic slot stores) and need
   none of this. `clean_libc_trace` falls back to libc's public `__cxa_atexit`/`__cxa_finalize`
   compaction when the private table or its lock cannot be used. Tests:
   `loader/test/quiesce_host/run.sh` (plain and ASan/UBSan).

16. **KRILIKD exec gate client** (`loader/src/ptracer/monitor_impl.cpp`, `ExecGateHandler`). With
   `/dev/krilikd_exec_gate` (KRILIKD kernel, `CONFIG_KRILIKD_EXEC_GATE`, protocol in the kernel
   repo's `docs/krilikd-exec-gate.md`) the monitor watches the Zygote binary (and hyos_spawner on
   64-bit), arms the gate and does not seize init. For each `exec <pid>` it seizes the held task,
   requests a stop, releases it, and runs the unchanged identification and injector hand-off
   from the `PTRACE_EVENT_STOP` (the same point `PTRACE_EVENT_EXEC` used to be). Start/stop map
   to arm/disarm; the kernel's safe mode makes the monitor fall back to tracing init.
   Before arming it sends `version 1`: a gate that answers `EPROTONOSUPPORT` is not used (init
   tracing instead); a gate from before that command answers `EINVAL` and speaks protocol 1.
   `exec_gate=off` disables it. `monitor_mode` records the mode.

17. **Lighter daemon, round two.** No float parsing (`/proc/uptime` read as whole seconds), no
   `serde_json` (the one `modules_list` array is written by hand, same bytes; host-tested), no
   helper processes at start (`uname()`, `lsetxattr()` and `chmod()` instead of running `uname`,
   `chcon` and `chmod`), `-Zlocation-detail=none` for release (panics abort anyway). arm64
   `zygiskd` 272,776 -> 246,392 bytes. The connection workers are an elastic pool
   (`loader/src/daemon/pool.c`): two block with no timeout when idle, up to sixteen under a burst,
   extras leave after 30 s idle (host tests: growth, bound, shrink, full queue).

18. **v2.7: short version, lighter at rest, ordered WebUI.**
   - `module.prop` carries `version=v2.7` (debug: `v2.7-debug`); the build number and commit stay
     in the ZIP name, `versionCode` and the logs. The WebUI also shortens older long versions.
   - The daemon parks one worker instead of two (every request is short; a second one starts
     a worker at once). Its own threads (workers, config watcher, crash guard) get 256 KiB
     stacks instead of std's 2 MiB; threads that run module code keep the default.
   - Freed heap goes back to the kernel at idle points (bionic `mallopt` M_PURGE_ALL/M_PURGE,
     looked up at run time because it is API 26+): the daemon after start, after a module
     rescan and when a burst's extra workers leave; the monitor after each Zygote hand-off and
     after it stops tracing init. Host test: small stacks run jobs, the retire hook fires once
     per extra worker.
   - WebUI overview: component states side by side, then modules, then device facts as one
     list; the safe-resetprop result and the config watcher fold under a summary that keeps
     their state visible. A memory line shows the PSS of KriZygisk's own processes (monitor,
     daemon, companions), read once per open/refresh.
   - From a field report (v2.6-kri.1, exec gate, SUSFS, both experimental switches on): the
     monitor reads "Exec gate" instead of "Tracing" when `monitor_mode=exec_gate`
     (`module.prop` keeps `tracing` for compatibility); the hints of "Anonymous memory" and
     "Custom linker" say what they cost (a private copy of module code in every app; the
     library staying loaded in apps); the report says why its log section is empty (the log
     buffer turned over since boot) and keeps the `krizygisk:` kernel-log lines (`dmesg.txt`).

19. **Boot guard (safe mode).** A field report: a bootloop on v2.6-kri.1 until the root manager
   disabled the whole module after four reboots (the tester later found the ROM/kernel combination
   bootloops on its own). `diagnostics.sh` now counts boots in a row that ran KriZygisk and never
   reached boot-completed; after two, `post-fs-data.sh` (`guard`) starts the next boot without
   Zygisk, and the later stages (`safe-now`) stay out too. The evidence of the failed boots is kept
   (`prev_boot`), the card and the runtime status say "Safe mode", the WebUI shows it with a "Try
   again" button (`guard-clear`), and a reinstall clears it. Boots in safe mode do not count;
   `boot_guard=0` turns the guard off. Crash protection (item 14) still handles a single module
   that crashes Zygote; the guard covers what it cannot attribute. Tests:
   `module/test/diagnostics/run.sh` (ash and mksh), WebUI suite.

20. **Smaller install, folded WebUI cards (v2.7).** The release WebUI is minified with esbuild
   (pinned, UTF-8 kept; the line-based squeeze is the fallback without node), the KernelSU bridge
   is merged into `script.js`, the favicon is inlined, installed shell scripts ship without
   whole-line comments, and the `spoof-props.sh` shim is gone (the loader runs
   `safe-resetprop.sh boot` itself). The WebUI's modules and device cards are folded buttons with
   a one-line digest (a suspended module opens its card); settings come before the device card.
   Later: the two are buttons in one row under the settings, each opening its panel below the
   row; the PLT hook engine heads the settings; the language is a header menu next to the theme
   switch; the tab bar says "Apps".
21. **module.prop lines after an empty description.** The monitor joined the first line after an
   empty `description=` onto it, so `managedFeatures=kernel_umount` showed inside the card text
   and the manager did not see it (from v2.7 also `updateJson` and `banner`). Every following line
   now keeps its own line, and a description that is only `key=value` (left by the old monitor)
   is split back out.
22. **No `procfs` / `proc-maps` crates.** The daemon read one file through `procfs`
   (`/proc/<pid>/mountinfo`, four fields) and did not use `proc-maps` at all.
   `mountinfo` (now in `loader/src/daemon/settings.c`) parses it with procfs's rules (fields as written, "none"/"" is no
   source, one malformed line fails the read), host-tested and compared with procfs on real
   mountinfo. arm64 `zygiskd` 246,280 -> 231,000 bytes; the arm64 install is 877 KiB in bytes.

23. **C port, stage 2: the daemon (`loader/src/daemon`).** `zygiskd` is C now, built by the
   loader's CMake with its flags; the Rust crate, its `cargo-ndk` build and the Rust CI steps
   are gone (the last Rust daemon is `ac79dd9`). One C file per former Rust module, same
   protocol (all 16 actions, peer checks, replies, the shared-memory cache with its generation
   guard), same files (`watcher.status`, `modules.status`, `crash_protection.status`,
   `kernel_hiding.status`, `zn_modules_state`), same paths, argv conventions, log tags and
   levels (Info in release, everything in debug). It ships as `bin/<abi>/zygiskd` stripped, with
   a gnu-debuglink to `module/build/symbols/<variant>/<abi>/zygiskd.debug` and now a build id.
   `loader/test/zygiskd_host/run.sh` runs the 72 cases of the former `zygiskd/hosttest`
   translated one to one, plus 13 end-to-end cases (the whole daemon on the host, driven by the
   loader's own client, with real companions), plain and under ASan + UBSan. arm64 `zygiskd`
   229,976 -> 81,792 bytes.

24. **ELF symbol resolvers without libc++ hash tables (size stage 3).** `ElfParser::ElfImage`
   (`common/elf_parser.cpp`, inherited) answers its `.symtab` lookups by scanning `.symtab`
   (defined FUNC/OBJECT with a size, first match) instead of building an `unordered_map`, and
   `znn::ElfImage` (`common/elf_util.cpp`) de-duplicates names with `qsort` instead of an
   `unordered_set`: same answers, no allocation per lookup image. Difference: when several
   `.symtab` symbols share a prefix, `findSymbolNameByPrefix` returns the first in `.symtab`
   order (before: hash order). No submodule changed. `loader/test/elf_sym_host/run.sh` compares
   both resolvers with the b2c6b9c sources on fixtures and system libraries, 64- and 32-bit.
   Release `libzygisk.so` and the monitor ship without `.comment`. arm64 `libzygisk.so`
   320,272 -> 313,768 bytes.
25. **Size stage 4.** The ZN hook chain tables (`zn_hook.cpp`) are a sorted linked list
   (`include/zn_chain.hpp`, same key order and lookups as the `std::map` they replace; checked by
   `loader/test/zn_chain_host`), chains grow at the front without `vector::insert`, and the
   zygiskd client's module and ZN plan lists are sized up front. The release `index.html` is
   minified tag by tag in the packaging (unquoted attributes, no whitespace between block tags;
   `module/test/webui/html_min.js`). No submodule changed. arm64 `libzygisk.so` 313,768 ->
   310,584 bytes, `index.html` 15,756 -> 14,798.

26. **Hiding from detectors is in scope (changed in v4.3).** Upstream changes whose purpose is to keep an app from seeing the injection are ported like functional fixes: maps anonymization and scrubbing of module mappings (memfd and the unlinked fallback files of old kernels), reads that leave the app's procfs inode ctimes untouched, Clean-namespace switches that leave no mount-ID gap. They follow the existing switches (`anonymous_memory`, DenyList and exclusion unmount) and are left out only when they would cost function, stability or the device's own security: no wildcard SELinux rule, no default property rewriting, nothing that writes ART method pages KriZygisk never hooks. Until v4.3 the rule read "no code whose only job is hiding from detectors"; the NyaZygisk parts it kept out are in [Ported in v4.3](#nyazygisk-features-ported-in-v43-2026-12-17).

## Credits

NeoZygisk — JingMatrix and contributors. NyaZygisk — NkBe and contributors. KriZygisk adds the
changes above on top of their work. Crash protection, per-module results, the DenyList mode,
the diagnostics bundle, the dmesg mirror and the module-callback exception boundary (v3.9) follow
ideas of YukiZygisk (Rouyashiki developers, Apache-2.0, https://github.com/Rouyashiki/YukiZygisk);
no YukiZygisk code is included. The daemon's fallback for kernels without `memfd_create` (v4.0)
follows an idea of ZNNext (https://github.com/VeryBaaad/ZNNext, `65fbc29`); no ZNNext code is
included.

## YukiPLT 192e931 (from `289d10b`)

The `loader/src/external/yukiplt` submodule (Apache-2.0, Rouyashiki, authorship and notices
unchanged) moved from `289d10b40254e43546400ab80f5ec84b23d71134` to
`192e93119f14a52a7d28065834c8cddd6af01217`, the same pin as NyaZygisk `b376c83` ("bump YukiPLT to
192e931", a gitlink-only change). The range holds three upstream commits:

- `a811e6c` riscv64 support for NDK r30+ / API 37+ (explicit `R_RISCV_64` function-address
  references). Not active here: NDK stays 27.2.12479018 and riscv64 does not link YukiPLT
  (rv64hook / LSPlt fallback unchanged); the riscv64 `libzygisk.so` is byte-identical.
- `bb32ba7` anchored negative load bias, safe ELF virtual-address resolution, narrowed
  version tags, stricter PT_LOAD / PT_DYNAMIC / RELRO / relocation-table checks.
- `192e931` zero-extends 32-bit `Elf32_Dyn::d_un.d_val` (signed in Bionic) before widening, so a
  value with the high bit set is no longer a false integer overflow (ARM32 only; arm64's
  `Elf64_Dyn` value is unsigned).

`YUKIPLT_C_ABI_VERSION` stays 1; `YUKIPLT_C_FUNCTION_SELECTOR` now names
`YUKIPLT_C_TYPE_NATIVE_FUNCTIONS`, which is `JUMP_SLOT | GLOB_DAT` on arm64, arm32 and x86_64
(checked at compile time with the NDK), so the effective mask of KriZygisk's callers is the
same. No KriZygisk source changed. Checks: `loader/test/zn_hook_host/run.sh all` gives the same
74 PASS / 2 XFAIL (LSPlt mremap window) per case before and after, with no sanitizer finding;
YukiPLT's own regressions pass 73/73 at `289d10b` and 76/76 at `192e931`. Release
`libzygisk.so`: arm64-v8a +48 bytes, armeabi-v7a +512, x86_64 +288, riscv64 unchanged.
This is a correctness update; no speed or memory change is claimed, and no device run of the
new ELF cases was made.


## Action output, automatic OnePlus resetprop, cover (after `da63dff`)

KriZygisk-only changes, no upstream code involved:

- Action (`diagnostics.sh status`): written for KernelSU Next's Action screen, which shows stdout
  as one wrapped monospace text, drops stderr and renders no ANSI. A summary comes first (one row
  per check with a plain `+ ! x ? -` marker), then notes, then the log tail apart, and the overall
  result again as the last line; Russian follows the system locale. All rows go through one awk
  process at the end. Exit status 1 only when something is broken.
- Safe resetprop for OnePlus runs by itself once per boot after `sys.boot_completed`
  (boot-completed.sh, or the Magisk `resetprop -w` chain): lock, one pass, no wait loop, no
  config switch, skipped in Safe mode, read back with both resetprop and getprop. The WebUI card
  and its strings are gone; the Action shows the last pass.
- `banner.png`: the name and the KriZygisk mark (square and compasses with the double helix), placed
  clear of the module card's text, with a clearer helix, drawn from `docs/banner/build_svg.py`;
  `docs/banner/preview.js` lists overlaps over the card's shapes. It is served from `main` via the
  `banner=` URL and is not in the module ZIP.
- `docs/perf/`: an owner-run, read-only measurement pass for comparing providers on the phone.

## Release init after boot (from NyaZygisk 166423e, reworked)

NyaZygisk `166423e` (PR #85) added an opt-in `detach_init_after_boot`: once Zygote is injected
and system_server is up (and hyos_spawner on HyperOS), the monitor stops tracing PID 1, so init's
`TracerPid` is 0 for the rest of the uptime. Its stop path also interrupts and releases stub
parents and pre-exec candidates instead of only init. KriZygisk takes both, with two changes:

- **A Zygote restart is still caught.** Before releasing init the monitor opens a `pidfd` on the
  single injected Zygote of its ABI and waits on it in the event loop (no polling). When that
  Zygote exits, init is traced again at once and a live attach (`rearm`) covers a Zygote init
  forked before the seize, now and 3 s later. Without a `pidfd`, or with more than one Zygote,
  init is not released. NyaZygisk loses Zygote restarts after the detach.
- **Not used with the KRILIKD exec gate**, which never traces init in the first place.
- `monitor_status=detached` (`monitor_stop_reason=detached after boot`, `monitor_mode` file
  `ptrace_init_detached`) reads as a running monitor in the card, the WebUI, the Action screen
  and AutoSystemBoost. `zygisk-ptrace ctl detach` asks for the same checks by hand.

## Logcat and heap hygiene (2026-12; heap part from ReZygisk bfa54ef)

A detector (Duck Detector, "Logcat leaks") read `V/zygisk-core64: modules unloaded: 4/4` from
its own process. After specialization an app process writes to logcat under the app's uid, and
an app may read its own entries back.

- **Release builds write nothing to logcat once an app process is specialized.** `logging.hpp`
  wraps LOGI/LOGW/LOGE/LOGF (and PLOGE) in a check of the weak `kz_log_quiet`, which
  `hygiene.cpp` defines and `run_modules_post()` sets for APP_SPECIALIZE. LOGV/LOGD were already
  compiled out of release. Zygote, system_server, the monitor and the daemon log as before; debug
  builds (`ZYGISK_DEBUG`) keep every line, so a debug build will still show this hit.
- **Freed heap is wiped** (ReZygisk `bfa54ef`, "zero all heap allocation on realloc and free"):
  libzygisk links with `-Wl,--wrap=free -Wl,--wrap=realloc`; `hygiene.cpp` clears
  `malloc_usable_size()` bytes before the real `free()`, and `realloc()` either keeps the block
  or moves it and wipes the old one. Only libzygisk's own calls (and its static libraries) are
  wrapped. Module paths, names and config strings no longer stay readable in freed heap.
- Not taken: ReZygisk `4aff785` (get_loaded_libraries EACCES) and `2c1d0df` (high-address VMAs
  in the CSOLoader library collect) are about ReZygisk's own loader. NyaZygisk after `166423e`:
  WebUI redesign (`7adc3d7`) and docs (`9150d9c`) only. BreZygisk: no public source.

## Module ABI: is_top_app and the optional fields (2026-12)

`AppSpecializeArgs_v3` carried a loader-private `fds_to_close` before `fds_to_ignore`, and API
v3-v5 modules receive the struct as is, so every optional field a module read was one slot off:
`is_top_app` read `is_child_zygote` (never true for an app), `pkg_data_info_list` read
`is_top_app`, the `mount_*` flags read their neighbours. Field evidence: an AutoSystemBoost
module saw 732 spawns and not one top app. `fds_to_close` now sits after every public field
(in `AppSpecializeArgs_v5`), and `module.hpp` asserts at compile time that each public field is
where `zygisk::AppSpecializeArgs` puts it.

## More logcat hygiene (2026-12)

- The hook libraries (LSPlt, bytehook, YukiPLT, Dobby, rv64hook) log under their own tags,
  outside `logging.hpp`; their `__android_log_*` calls now go through `kz_ext_log_*` in
  `hygiene.cpp`, silent once `kz_log_quiet` is set (bytehook's lazy init prints a line even with
  debug off). `elf_util.cpp` logs through `logging.hpp` instead of its own `ZNNloader` tag.
- The report's `logcat.txt` comes with `logcat.meta` (exit code, buffer size and first line,
  log.tag props), and reads the whole buffer, so an empty capture says why.

## NyaZygisk 32d89ac, a0f25b0, 6372f53, 34d188f (2026-12)

- **Neutral memfd names (`32d89ac`), taken.** Module memfds are `runtime-ext` (Zygisk) and
  `native-ext` (ZN) instead of `zygisk-module` / `zn-module`, the shared flag cache is
  `gfxstats-cache` instead of `zygisk-shm`, the `DlopenMem` fallback name is
  `/memfd:runtime-ext` instead of `/jit-cache-zygisk`, and the ZN stub slab memfd is
  `data-code-cache` instead of ART's own `jit-cache`. Our `dl.c` is C, so the names live once
  in `zkd_misc.h` (with the C++ aliases of upstream's `dl.hpp`) and as macros in `loader/src/daemon/zygiskd.c`.
  (The three memfd names were renamed in the fingerprint-divergence pass; see below.)
  `spoof_module_maps()` matches the full `/memfd:<name>` prefixes; the old needles are dropped,
  since daemon and loader always ship and start together. `spoof_rwx_test` gains upstream's
  check that a real `/memfd:jit-cache` RWX mapping is left alone.
- **hyos_spawner scrub (`a0f25b0`), taken.** `entry()` drops our solist record, scrubs libc's
  atexit table and anonymizes `libzygisk.so` in the spawner; the forked child repeats the maps
  pass (plus the module memfds) before `onAppSpecialized` (after it until `5ae11b5`, below). Ours also holds the custom linker's
  image lock across `fork()` in the HYOS `pthread_atfork` handlers, because the child pass takes
  that lock and must not inherit it held by a thread that is not there.
- **TracerPid PLT hooks (`6372f53`), removed as upstream.** The open/openat/close/read hooks on
  five runtime libraries were restored in every app child before app code runs (same
  `restore_plt_hook()` as upstream), apps read `/proc/self/status` through their own PLTs or
  syscalls, and KriZygisk never ptraces Zygote or apps (init only; not at all with the exec gate
  or after `detach_init_after_boot`). Nothing in the config, WebUI or diagnostics used them.
- **inotify for config.prop and packages.list (`34d188f`), packages.list part only.** The
  config.prop half is covered by our watcher (section 3 above), which has no timed fallback;
  upstream's 2 s fallback poll, `exclude::init(work_dir)` and stat-skipping in `lookup()` are not
  taken. New: `config_watch` also watches `packages.list` (its directory while it is missing), on a second inotify
  descriptor, so a PMS rewrite reconciles at once instead of on the next cache miss (an app id
  handed to another package kept its cached answer until then). Best effort: if that watch is
  unavailable the lazy check covers it as before; `watcher.status` shows `app_list_watch`.
  Upstream's `magisk.rs` `MetadataExt` change is only for its in-crate host tests and is not
  needed by our host tests.

## NyaZygisk after 32d89ac (2026-12)

| Upstream commit | Taken | Left out, and why |
|---|---|---|
| `aeac50d` fix(hyos): restore spawner specialization hooks in forked app children | The forked app child takes the two spawner hooks (`selinux_android_setcontext`, `pthread_setname_np`) out before `onAppSpecialized`, the way each went in: LSPlt back to the original value (LSPlt then returns the image's own GOT pages), or `inlineUnhook`. Dobby's code write is replaced by ours (`quiesce::patch_code`, still under the thread freeze): a refused `mprotect` writes nothing and fails the hook instead of faulting, `inlineHook` rolls a half-made hook back, `inlineUnhook` reports a refused restore and leaves the target routed to the relocated original. After the last unhook the chain's two stubs point at the function itself. | The `MADV_DONTNEED` restore of the patched page. It drops the whole private page, so anything else written to that page (another hooker's patch, a relocation) would be lost with it, and telling that apart needs a compare against the file from inside the patch path. A refused restore is reported as failed instead. riscv64 (rv64hook, no Dobby) keeps its own patching. |
| `cb3a741` perf(zn): defer PLT stub slab allocation until multi-module chaining | A PLT hook that is alone on its slot is written straight into the GOT and its module gets the real function as the original: no stub pair, no slab (YukiPLT and LSPlt chains). The second module on the slot brings the stubs; the first keeps the real function as its unhook token, and any unhook order works from then on. `stubSlabCount()` for the tests. | The upgrade through LSPlt: upstream hands a slot YukiPLT owns to LSPlt (corrected in `5ae11b5`). Here YukiPLT gives the slot up and takes it again in one compare-and-swap (`yukiRetarget`), so the slot never holds the real function or a foreign handler on the way, and LSPlt's `mremap` window is not opened. ByteHook chains keep the stub pair from the first hook: ByteHook can only move a slot by unhooking it first. `read_config_value()`: `config.prop` already has one reader here (first line wins, as before; upstream's takes the last). |
| `b047cab` test(loader): document unmap residency invariants and add PLT/W^X tests | The cases, as `zn_hook_host` tests on the real YukiPLT and LSPlt and a ByteHook stand-in: zero slabs for a single hook and after its unhook, the lazy upgrade, no writable+executable mapping, every unhook order of three modules, a second unhook by the real function refused. | `zn_hook_test.cpp` and its chroot runner (our host harness covers the same code with the engines pinned), and the comments, which describe upstream's residency rules. |
| `5ae11b5` fix(zn,hyos,zygiskd): keep PLT backend ownership on multi-hook upgrade, harden COW discard, and fix hyos/inotify races | The HyperOS app child anonymizes its maps before the `onAppSpecialized` callbacks instead of after them, so a thread a module starts there cannot be writing to pages that are being moved. PLT: YukiPLT keeps a slot it owns in all three places upstream names (the upgrade to stubs, a chain kept in the GOT when there is no executable memory for stubs, and the head unhook of such a chain), by the same give-up-and-retake as above instead of upstream's unhook and re-hook, which leaves the real function in the slot in between. LSPlt takes over only when YukiPLT cannot retake the slot, and then the chain stays in the GOT. | ByteHook without stubs (engine `bytehook`, no executable memory, two modules on one slot) still hands the slot to LSPlt as before: staying in ByteHook means unhook and re-hook with the real function in the slot in between, and the real engine cannot run in the host tests. LSPlt's copy of that GOT page stays mapped afterwards (`bytehook_direct_chain/standin` prints it). The `memcmp` after `MADV_DONTNEED`: we do not have that restore (see `aeac50d`). `zygiskd.rs` flushing the flag cache on the watcher's first pass: our C daemon caches no answer before the watcher has delivered its first batch (`g_cache_allowed`). `g_direct_inline_targets` in `hasActiveHooks()`: an inline hook can only be made by a loaded ZN module, and loading one already keeps `libzygisk.so` resident (`g_zn_resident`), so nothing here depends on it. |
| `a4c3e23` build(bhook): switch to HSSkyBoy/bhook main, pin static no-ShadowHook options, ignore own library | After `bytehook_init` succeeds, `libzygisk.so` asks ByteHook to leave its own ELF alone (`bytehook_add_ignore` with the path `dladdr` gives), so ByteHook's dlopen monitor does not rewrite our own GOT; the host shim has the function. The three `BYTEHOOK_*` CMake options are set explicitly, with `-Oz` after bhook's flags, so a later bhook bump keeps the static, ShadowHook-free, size-optimized build. +224 bytes in arm64 `libzygisk.so` (+192 armv7, +288 x86_64), inside the size budget, no 4 KiB block more. | The bhook move from `Nk-Be/bhook` `025976e` to `HSSkyBoy/bhook` `4e0559b`. Measured here: +1520 bytes arm64 and +880 armv7 in `libzygisk.so`, one 4 KiB block more on arm64, over the size budget, and bhook's own -Os/-Oz and recorder switches pay none of it back (LTO already folds the recorder and the logs away). What it changes for us: without ShadowHook, arm64 now also hooks `dlclose` in every loaded library (one more GOT entry per library while the ByteHook engine is in use), the CFI/bytesig constructors still run at load (they only become `pthread_once`), and the page size is read lazily. ByteHook is an engine chosen by hand (`plt_engine=bytehook`), its hooks are single-caller on libraries already loaded, so the extra `dlclose` monitor buys little here. Revisit if a bhook fix that matters for single hooks lands on that branch. |

Paid for in the same binaries: `config.prop` has one reader (`config_prop.hpp`) instead of three,
Dobby's own `DobbyCodePatch` is no longer linked, riscv64 does not read the engine choice it
cannot follow, and the two places where YukiPLT writes a value over a handler share one helper.

## NyaZygisk 12-05 (`0840a99`, `f1e7add`, `ee71991`)

| Upstream commit | Taken | Left out, and why |
|---|---|---|
| `0840a99` fix(loader,zygiskd): isolate cached mount namespaces and sync CacheMountNamespace | The daemon's helper child makes its whole copy a slave (`MS_SLAVE \| MS_REC` on `/`, raw `mount` syscall, so no new import) right after `unshare(CLONE_NEWNS)`, for Root and Clean: an unshared copy of a shared mount is a peer of the original, so the Clean copy's unmounts reached the requester's namespace (and init's, where they are peers); a slave still receives what init mounts later. `CacheMountNamespace` answers one byte once Root, then Clean, are cached (0 when refused or failed), and `zkd_cache_mount_namespace` waits for it and returns whether it came, so system_server's first app fork cannot race the snapshots. Zygote keeps its mounts (per-process Clean setns instead) when a trace is shared without a master; that rule and the two older ones (font overlay, `/product`) moved to the header `injector/zygote_unmount.hpp`. Host tests: `e2e::clean_namespace_unmount_stays_inside` (a shared parent with a module mount below; fails without the slave step), `e2e::module_dir_and_namespaces` and the Root child need the answer byte, `common_host` `cache_ns_ack` / `cache_ns_refused` / `cache_ns_no_answer`, `loader/test/zygote_unmount_host` (new, in CI). | The check that Zygote shares init's mount namespace (`stat` of `/proc/self/ns/mnt` and `/proc/1/ns/mnt`): opening init's `ns` entry needs a ptrace-read check on init (`init:file read` for Zygote), which neither stock policy nor our `sepolicy.rule` grants, so on an enforcing phone the `stat` fails and the check never fires; granting it would widen Zygote's access to init for a case the shared-trace rule already covers where the traces are shared. The client's own warning on a 0 answer: the daemon logs the refusal or failure. |
| `f1e7add` fix(zygiskd): cache Magisk DB and packages.list to prevent boot IPC timeouts | Under Magisk, `GetProcessFlags` no longer starts `magisk --sqlite` up to three times and `pm list packages --uid` (a Java VM) per uid. `magisk.c` keeps one snapshot: the requester package, the uids granted root and the DenyList packages (three queries, each needing the one before it, so a fork without a `denylist` table still answers), read again only when the stat fingerprint of `magisk.db` or `magisk.db-wal` changed. The DenyList's app ids come from `packages.list` through the exclusion list's resolver (one listed package of a shared uid puts the uid on it, in every user), recomputed when `packages.list` changes. `zd_run_capture` returns nothing for a tool that did not exit with 0 (APatch's `apd -V` goes through it too), so a failed query keeps the last good snapshot; before the first one, Magisk answers go into no shared cache. The cache is flushed when an answer may have changed (`zd_root_generation` joins the exclusion generation), and under Magisk it is used only while `/data/adb` is watched: the packages.list descriptor also watches `magisk.db*` there (`IN_MODIFY`, as magiskd keeps the file open), `magisk_db_watch` in `watcher.status`. Manager: the requester while installed, else the detected variant's package, else any known manager package (official, alpha, kitsune). Host tests: `magisk::*` (a fake `magisk` that counts its calls: no spawn when nothing changed, a reinstalled DenyList app without a query, a failed query keeps the answers and blocks the first cache, the variant fallback), `e2e::magisk_db_change_clears_cached_flags`, `e2e::unread_magisk_db_is_not_cached`, `tests::magisk_db_watch_batches_on_change`, `tests::classify_list_magisk_db_prefix`. | The 32-thread, 512 KB worker pool (ours grows on demand). The `/data/data` and `packages.list` fallbacks for the manager's uid: from SDK 25, our minimum, `/data/user_de/0` exists. The `-journal` fingerprint: a rollback journal ends in a write of `magisk.db` itself (a journal still wakes the watcher, which then finds no change). Upstream's `magisk` path search (`PATH` as before). |
| `ee71991` fix(webui): track live app process start ticks for exclusion pending-restart badges | In v4.3, see [Ported in v4.3](#nyazygisk-features-ported-in-v43-2026-12-17). | Until v4.3, all of it. Our "Restart app" badge marks a toggle that differs from what `config.prop` held when the page opened. Upstream's version reads `/proc/<pid>/stat` of the user apps and checks again on an active-tab timer (a timed poll, kept out of KriZygisk), with ~300 more lines of WebUI script installed for every ABI. What it fixes (a stopped app also gets the badge, and the badge stays until the page is reopened) is cosmetic: an app reads the list at its next start either way. |

Size, installed (release, against `origin/master`): arm64-v8a 579,729 -> 579,641 bytes, armeabi-v7a
432,613 -> 432,117, x86_64 628,681 -> 628,345, riscv64 524,817 -> 524,393; the 4 KiB blocks stay
157/121/169/143. `zygiskd` -152 / -544 / -416 / -456 bytes, `libzygisk.so` +64 / +48 / +80 / +32.
Paid for in the daemon: one gate table says who may send each request and what a refused peer
reads, with one log line, instead of 13 checks in the handlers (the text is the same, except that
`CacheMountNamespace` no longer prints the pid and `GetProcessFlags` prints the peer instead of the
uid); the two companion loops share one `serve()`; the DenyList reuses the exclusion list's
resolver; fingerprints compare with `memcmp`.

## NyaZygisk v2.7 and after (`2ad3aba`..`75d111d`, 2026-12-06/07)

NyaZygisk is GPL-3.0 like KriZygisk, so code may be taken with attribution; what is taken below
is ported into our C/C++ code and says where it came from.

| Upstream commit | Taken | Left out, and why |
|---|---|---|
| `2ad3aba` fix(webui): honor `[hidden]` on pending-restart badges | - | Not affected: our `.badge` sets no `display`, so the `hidden` attribute already hides the "Restart app" badge. |
| `0712cae` feat(init_bridge): 4-ABI PLT/GOT init lifecycle bridge (`libsys_bridge.so`) | In v4.3, opt-in (`init_agent=1`), see below. | Until v4.3: A resident library in init (PID 1) that rewrites init's `exec*`/`wait*` GOT slots and reports over an abstract socket, so init need not be traced. KriZygisk already lets init go: the KRILIKD exec gate (kernel, no tracing at all) and `detach_init_after_boot` (init released once Zygote is injected, Zygote watched by pidfd, init traced again when it dies). A fault in code inside init reboots the phone, the bridge is a fifth library on every ABI (size budget), and it needs an extra SELinux rule for init. |
| `b0e1477` ZN native service injection (`TraceMode::ZN_OTHER`, `GetZnFilePlan`, FD bootstrap) | Part 3: `hook_entry` fails cleanly. `HookContext::hook_plt()` reports a missing `libandroid_runtime.so` or a slot LSPlt did not take; `hook_entry` then restores what was hooked and `entry()` skips the ZN modules and the late Zygote trigger, instead of a Zygote that forks apps with only some of the four hooks. | Parts 1-2 until v4.3 (now taken, opt-in `zn_services=1`, see below): ZN modules in native services other than Zygote (`name=`/`path=` targets other than `zygote` in `zn_modules.txt`, APEX path canonicalisation for them). This is the one real gap against NyaZygisk v2.7 and Zygisk Next: KriZygisk loads ZN modules only where libzygisk runs (Zygote, its apps, system_server, HyperOS's spawner), and a module asking for, say, `surfaceflinger` is listed but not loaded. Doing it needs injection into services init starts (only seen while init is traced; the exec gate watches `app_process` only), the bootstrap Bionic of early services (`75d111d`), and module files every service domain can read. Upstream's ~3,000 lines (Rust and C++) do not fit the installed-size budget as they are, and an injection fault in a boot service can stop the boot. Planned as its own stage, behind a switch, with emulator e2e. |
| `039786d` monitor lifecycle, `zn_modules` services, stage/rearm races | The rearm race, found here independently from e2e (`bd4d843`): rearm leaves a Zygote that is stopped or traced, and a failed live attach sends no `SIGCONT`. Module scripts we fan out (`service.sh`/`post-fs-data.sh` of modules the manager does not run) now go through the root manager's busybox (KernelSU, APatch, Magisk) with `ASH_STANDALONE=1`, then `/system/bin/sh`, as the managers run them. `late-load` no longer rearms twice. | The init bridge backend and `ZygoteRecovery` (our pidfd watch and timed restart check do this), `zn_modules` services (above). The service-stage rearm on KernelSU/APatch is kept: it is the safety net for `persist.sys.zygote.early`, and rearm is idempotent even during an injection now. |
| `b1be5ad` packaging of `libsys_bridge`, `init_agent` switch | In v4.3. | Follows `0712cae`. |
| `3ef92be`, `449a26b`, `1bb0d70` | - | Upstream's version, branch name and domain. |
| `187ed36`, `8da7777`, `49fc083`, `5eb4c6b` monitor, ctl, status and stages in Rust; `zygisk-ptrace` trace-only | - | A rewrite of the parts KriZygisk keeps in C++ (monitor) and C (daemon), with its own host tests (`ptracer_host`, `gate_idle_host`, `zygiskd_host`); a Rust runtime would grow every ABI. Behaviour changes inside them are the ones listed above. |
| `75d111d` resolve the remote Bionic symbols from the target's ELF; init bridge fallback | In v4.3, with native service injection. | Needed when the target uses another Bionic than the injector (init and early services use `/system/lib*/bootstrap`). KriZygisk injects Zygote and system_server only, which use the same APEX Bionic as `zygisk-ptrace`; it becomes needed with native service injection. |

Size: the hook rollback costs libzygisk.so +16 B (arm64), the busybox shell a few bytes of the
monitor; both are paid in the same binaries by shorter log and usage texts (SIZE_PLAN.md).

## NyaZygisk init bridge rewrite (`af20397`..`38cb3b7`, 2026-12-09)

| Upstream commit | Taken | Left out, and why |
|---|---|---|
| `af20397` credits, unused `ElfImage` helpers removed | - | Our `ElfImage` never had the executable-region and symbol-size helpers it removes. The credit concerns the init bridge, which KriZygisk does not ship. |
| `ccc99dc` init bridge rewrite: APS2 relocations, ABS64/ABS32 slots, `pidfd` Zygote exit tracking, `exec*` family coverage, `MissedZygoteWatch` ptrace fallback | - | All of it is inside the resident init library (`libsys_bridge.so`) and the Rust monitor's bridge backend, which KriZygisk leaves out (see `0712cae` above). The ideas are already ours in other form: init is not traced with the KRILIKD exec gate or after `detach_init_after_boot`, the injected Zygote is watched by `pidfd` and init is traced again (or the gate armed again) the moment it exits, and the timed restart check covers a missed start. Without a `pidfd` KriZygisk keeps init traced instead of polling with `kill(pid, 0)`. |
| `38cb3b7` exact Zygote `argv[0]` names; recovery and fallback scope | Exact names: a running process counts as a Zygote by its `argv[0]` only for `zygote`, `zygote64`, `zygote32` and `zygote_secondary` (`ptracer/zygote_name.hpp`, used by `is_zygote_cmdline`); before, any name starting with `zygote` did, for example `zygote_next`. Every caller also requires the `app_process` executable, so this narrows a match that was already unlikely to go wrong. Host test: `gate_idle_host` (names, and the monitor uses them). | The recovery and fallback scope changes concern the init bridge only. |

Also in this release, not from NyaZygisk: GrapheneOS 17 QPR2 moved Zygote's JNI declarations
again (`extraLongArgs` first, as in GrapheneOS 17, plus AOSP 17 QPR2's `cgroupUid`). The table has
the variant `grapheneos_17_qpr2` for `nativeForkAndSpecialize` and `nativeSpecializeAppProcess`,
checked by `jni_sigs_host` against `Zygote.java` of the `17-qpr2` branch (platform watch issue #3).

Paid for in size, so that no ABI grows: the Zygote JNI table keeps its signatures packed (`*` for
`Ljava/lang/String;`, `injector/jni_sig_pack.hpp`), unpacked on the stack only while the table is
hooked or restored; `jni_sigs_host` checks that each unpacks to its declared signature. On riscv64,
rv64hook's trampoline template is built from the same source aligned to 16 bytes instead of 64 KiB
(`external/CMakeLists.txt`; the submodule is unchanged): rv64hook copies the template before use,
and the alignment had put about 64 KiB of zeros and a 64 KiB segment gap into libzygisk. The
template's code and data are byte for byte the same in the linked library.

## Updates without a full reboot (KernelSU family, 2026-12)

An in-place update on a KernelSU-family manager with ksud hot install (KernelSU Next and forks)
now asks for it (`MODULE_HOT_INSTALL_REQUEST`): ksud makes the new files live at once, and
`hotinstall.sh` deliberately keeps the running monitor, daemon and Zygote injector (no version
mixing) and leaves `.apply_pending`. The WebUI then shows "Apply": a userspace restart through
`ksud soft-reboot` (~20 s, no kernel reboot), which runs `emulated-soft-reboot.sh` (old monitor
stopped) and the boot stages (new one started; `post-fs-data.sh` clears the mark). Without
`ksud soft-reboot` the card says to reboot. Managers without hot install install as before.

## YukiZygisk, and other Zygisk implementations on the same phone (2026-12)

YukiZygisk is now a standalone module with its own LKM for KernelSU, YukiSU and APatch, so it can
meet KriZygisk on the same phone. It is watched weekly with YukiSU, NyaZygisk, ReZygisk and
NeoZygisk, and the releases of the closed Zygisk Next (`.github/workflows/upstream-watch.yml`,
`.github/upstream-watch.json`: one issue labelled `upstream-watch` with the commits, or for Zygisk
Next the releases, after the last reviewed ones; for the open upstreams the issue also lists the
releases published after the day of the review, so a ReZygisk or NeoZygisk release is seen too). NeoZygisk `666140e` (#178: after a hot install,
zygote is restarted only on a debug build) was compared with KriZygisk's own hot install (above)
in v3.9: `stage hotinstall` never restarts zygote, in release or debug builds, so there is nothing
to take.

Where KriZygisk stands against YukiZygisk (commits 23.11-04.12, KriZygisk at `3323466`):

| YukiZygisk | KriZygisk | Next step |
|---|---|---|
| Inline engine with W^X pools, BTI-safe islands, FEAT_CMPBR (28.11) | Dobby with our quiesce and code writes; stubs carry `bti jc`, the return from a Dobby trampoline into the middle of a BTI-guarded function is not verified | K1: `tools/bti_probe` on the OnePlus 15 answered "no port needed" (04.12, below); recheck on a Dobby update |
| ZN inline chains, duplicate guard, unhook of an unloaded library | chains and duplicate guard; no unhook of an already unloaded library | review with the watch |
| Clean mount namespace before `unshare` (04.12) | same in the `unshare` hook; under `kernel_hiding` the kernel unmounts after setuid | K3: mount-ID gap self-check for a DenyList app |
| Pure Zygisk switch (01.12) | none | K4: "Zygisk only" without the ZN loader and IPC, after a reboot |
| Safe mode told apart from a failed injection (27.11-03.12) | crash guard and safe mode; the WebUI now also tells "another Zygisk is on" apart | K5: "injection did not complete" as its own state |
| Kernel injection without ptrace | ptrace; KRILIKD's exec gate keeps init untraced | K6: after the exec gate is proven on the phone |

MeowZygisk, a ReZygisk fork that keeps the id `rezygisk` (read at release v4, 2026-11-09, and its
main branch up to 2026-11-20; nothing of it was run). Taken, without growing the installed size:

- One command, one run in the WebUI bridge. MeowZygisk ends a command after 10 s; KriZygisk's
  bridge used to send a command again as `exec(cmd)` when the manager's callback had not come
  after 1.2 s, and read the string that call returns as empty output. Now every command is sent
  once, and no answer within 30 s resolves as code 124 (`module/src/webroot/kernelsu.js`, tests
  with a callback, a string and a timeout in `module/test/webui/run.js`).
- An honest 32-bit line. MeowZygisk injects `app_process32` and `/system_ext/bin/tango_translator`
  as well. KriZygisk installs the primary ABI only (the 32-bit payload would add 329 620 B on
  such phones: the owner's decision); its monitor now writes `zygote_32_status=unsupported` when
  it sees a 32-bit Zygote start, and the WebUI and the Action say "32-bit apps without modules"
  where `ro.product.cpu.abilist32` is set.
- "Copy information" on the Device page: the Action text (`diagnostics.sh status`, which prints
  no exclusion list and reads no device identifier) to the clipboard.
- The installer names MeowZygisk (by its name or update URL). Its own installer marks `zygisksu`
  for removal each time it is installed or updated, which meant KriZygisk until KriZygisk had an
  id of its own; the installer's warning about that went with it.

Not taken: Meow Wheel (hiding in the injected library, about 40 properties rewritten after boot
by default, a wildcard `allow * zygote unix_stream_socket` SELinux rule), `-O1` without unwind
tables (rejected by measurement in [docs/SIZE_PLAN.md](docs/SIZE_PLAN.md)), one PLT engine
instead of three, and verbose logging in release builds.

### K1: inline hooks on BTI-guarded pages

Reading the pinned Dobby (`c1da031`) shows two places where a hook breaks if the linker mapped
`libc.so` with `PROT_BTI` on a CPU with FEAT_BTI:

- **Entry.** Dobby writes its branch over the first instruction of the function. When that is the
  landing pad (`bti c`, or `paciasp`, which also acts as one), every *indirect* call into the
  hooked function - through the PLT (`br x17`) or a function pointer (`blr`) - lands on Dobby's
  `adrp`/`b` instead of a landing pad and raises a Branch Target exception (SIGILL).
- **Return.** The trampoline goes back into the middle of the function with
  `ldr x17, =target+n; br x17`; the instruction there is not a landing pad either.

The ZN stubs already start with `bti jc`, so a hook landing in a stub is fine; the two places
above are inside Dobby. YukiZygisk keeps a landing pad at the entry (the original `bti`, or `bti
jc` in place of `paciasp`, whose copy runs first in the trampoline), patches the second
instruction with a direct `b`, and returns with a direct `b` from an island near the function:
direct branches are not checked.

Whether the OnePlus 15 maps libc that way is a fact of the phone, not of the code, so the plan
is measure first: `tools/bti_probe` builds a one-time module (CI artifact `KriZygisk-bti-probe`,
not part of the KriZygisk ZIP). Its Action prints the CPU's BTI/PAC bits, whether the libc text
is BTI-guarded (`bt` in `VmFlags`), and per function (`strlen`, `strdup`, `fstat`, `atoi`,
`fopen`, `setenv`, each in a forked child) the result of a stock Dobby hook and of the fix
KriZygisk would ship: keep the landing pad, hook the next instruction, run a moved `paciasp` in a
thunk, and return with `ret x17` (`RET` sets no branch type, so BTI does not check it; it would
conflict only with a shadow stack, which the probe also reports). The verdict line says whether
to port. Any fix costs code in `libzygisk.so`, so it lands only on a "stock hooks crash" verdict
and with bytes saved elsewhere to keep the installed size.

**Result (OnePlus 15, Android API 37, 04.12):** CPU BTI and PAC yes, no shadow stack, libc text
BTI-guarded for all six functions (`bti c` and `paciasp` entries); stock and fixed hooks both
`ok`; verdict "no port needed". The reason is in Dobby's code patcher
(`code-patch-tool-posix.cc`): it makes the page RWX for the write and restores it with
`PROT_READ | PROT_EXEC`, without `PROT_BTI`, so the 4 KiB page holding a hooked function is no
longer guarded in that process and the two branches above are not checked. The cost is BTI on
that one page of libc in processes a ZN module hooks, nothing else; libzygisk stays as it is.
Recheck with the probe if Dobby is updated or its patcher starts keeping `PROT_BTI`.

Another implementation next to KriZygisk is handled in three places, none of which disables,
removes or edits another module:

- **Install** (`customize.sh`, not part of the installed size): stops when another implementation
  would run after the reboot (enabled, or installed and waiting for a reboot, or Magisk's own
  Zygisk on, or the one built into SukiSU Ultra or FolkPatch). A provider is a known id
  (`rezygisk`, `yukizygisk`, `onyxzygisk`, `zygisknextsu` (ZNNext), `zygisksu` unless it is an
  earlier KriZygisk) or a module shipping a Zygisk daemon, ptrace injector or `libzygisk.so`;
  Zygisk modules (`zygisk/*.so`) are not. A disabled one warns. YukiSU with its built-in
  YukiZygisk staged warns, since its ksud then disables other Zygisk modules. Leftovers - names
  with "zygisk" under `/data/adb`, its boot-script directories and `/data/system_de` that no
  installed module owns by directory or id, and YukiSU's staged payload under a ksud that is not
  YukiSU's - are removed without a question; what cannot be removed stays listed in `leftovers`.
- **Boot** (`diagnostics.sh guard`, post-fs-data): with another implementation enabled, the boot
  runs without KriZygisk (`boot_guard.status` `state=rival`, `rival=<names>`), not counted as a
  failed boot; the card, Action and WebUI name it.
- **ASB** reads `state`, `rival` and the kept leftovers (count and names, never paths) for its
  device page and asbdiag.

Host tests: `module/test/providers/run.sh` (installer) and `module/test/diagnostics/run.sh`
(boot), under busybox ash, mksh and dash.

## Upstream review for v3.9 (2026-12-14)

YukiZygisk `435e59f`..`d80f608` (Apache-2.0: ideas, and code only with attribution), ZNNext
`d17958a`..`c23132d` (GPL-3.0 with the permissive DCLPL-2.0, so code could be reused; dependabot
bumps skipped), NeoZygisk #178, and one idea again from NyaZygisk `d09fb45`.

| Upstream commit | Taken | Left out, and why |
|---|---|---|
| YukiZygisk `8e8ad33` contain module exceptions at the callback boundary | The idea, written anew. A C++ exception escaping a module callback ended in `std::terminate`: libzygisk is built without exceptions and, in release, without unwind tables, and it has left the linker's list by the time modules run, so the module's unwinder found no handler and Zygote or the app aborted. Now every call into a module goes through `kz_call_module` (`injector/module_boundary.cpp`, the only file built with `-fexceptions`): Zygisk `zygisk_module_entry`, `pre/post` app and server specialize, ZN `onModuleLoaded` and HyperOS `onAppSpecialized`. A caught exception is logged; the module gets no more callbacks in that process, is never unloaded (hooks it set may point into it) and an entry that threw is reported as rejected (code 4). Our runtime's uncaught count, which wraps below zero when another copy of the runtime threw, is reset. For the module's unwinder to find the catching frame, the interposed `dl_iterate_phdr` reports libzygisk.so unnamed and with only its `PT_LOAD` and unwind headers (no `PT_DYNAMIC`, so a module walking the list to PLT-hook libraries skips it), and `dl_unwind_find_exidx` answers for it on arm32. Host test `module_boundary_host` (a module sharing the C++ runtime and one with its own static copy; ASan + UBSan). | Not on riscv64, where nothing else links the C++ exception runtime (it would add about 18 KB): the boundary is a plain call there. Only modules loaded by KriZygisk's own linker are covered; one that fell back to the system loader binds the system `dl_iterate_phdr`, which cannot see libzygisk.so, and still aborts (crash protection then suspends it, as before). The "external bridge" for a core built without exception support and the HyperOS-specific retirement are YukiZygisk's own structure. Not tried on a phone. |
| YukiZygisk `2267fcd` YukiIhook for ZN symbol lookup and XZ decoding | - | Moves YukiZygisk to its own YukiConnector/YukiIhook library and drops its vendored xz decoder. KriZygisk's ZN resolver (`common/elf_util.cpp`) keeps its own xz-embedded and reads `.gnu_debugdata` from its own mapping of the file. |
| YukiZygisk `0e30f32` allocation failures without internal C++ exceptions | - | A checked-storage rewrite of YukiZygisk's core. KriZygisk is built with `-fno-exceptions`, so an allocation failure aborts, as the platform's own Zygote code does; no exception can be thrown inside libzygisk to begin with. |
| YukiZygisk `4f9dfea` stop child initialization on JNI descriptor errors | - | In YukiZygisk a child with a pending Java exception could return into the parent's fork-failure path. KriZygisk always calls the original Zygote native after its pre-callbacks, and a pending exception there stops the child in the platform's own specialize code (`fail_fn` after the post-fork hooks), so that path does not exist here. The fd-array merge (`ZygiskContext::sanitize_fds`) only fails on an out-of-memory error, which ends the child the same way. |
| YukiZygisk `f9514cf` collect ZN symbols within the image lifetime | - | YukiZygisk's resolver kept program headers borrowed from the loader past `dl_iterate_phdr`. KriZygisk's resolver reads symbols from its own mapping of the library file, owned until `freeSymbolResolver`; only the fallback for names missing from the file reads the loaded image, at the base the module passed, and ZN modules resolve system libraries (libart, libc, the linker) that are never unloaded. |
| YukiZygisk `623f8ff` remap clean text VMAs during child hook retirement | - | Needs YukiZygisk's kernel module (a new `prctl` that checks the whole VMA under page-table locks and replaces it in place). From user space the check cannot be made atomic and `mmap` would drop `PROT_BTI` and madvise flags; KriZygisk ships no kernel part. |
| YukiZygisk `0eb26c9` control session bootstrap on `sys_reboot` | - | Kernel side of YukiZygisk. |
| YukiZygisk `d80f608` v0.7.0 | - | Version bump. |
| ZNNext `3d3ea73` custom linker with CSOLoader and YukiLinker | - | KriZygisk has had its own module linker since v2.x (`loader/src/linker`), with the image lock held across `fork()` (the `prepareFork`/`childFork` pair this adds), unwinding through the interposed `dl_iterate_phdr`, and the system loader as fallback. A choice of linker backends would add two libraries for no gap. |
| ZNNext `1e87d8a` plugin install command, `3f420d5` v3.1.0 | - | ZNNext's own plugin system; version bump. |
| NeoZygisk `666140e` (#178) zygote restart after a hot install only on debug builds | - | Already so, and stricter: KriZygisk's hot install never restarts zygote (see above). |

NyaZygisk `d09fb45`, bootstrap deadline, checked again for KriZygisk's ptracer: not needed. KriZygisk
never runs code inside init: the monitor traces it only for fork and exec events, and the exec
gate can take init off the trace altogether. A Zygote handed to the ptracer is already parked in
`SIGSTOP`, so the first stop is immediate. What remains between attach and detach is the remote
`dlopen` and `entry()` running inside Zygote, whose daemon calls are bounded (connect retries, 3 s
socket timeouts). A deadline could only cut such a call short in the middle of code that may hold
the linker's or the allocator's lock; putting the registers back then would leave that lock held
in Zygote and in every app it forks. The registers (and, for a running Zygote, the signal mask)
are already restored on every failed call before the detach.

Also in this release, not from an upstream: the ptracer no longer reads `/proc/<pid>/maps` of a
Zygote stopped at its entry point once more than it needs (the first read was never used): one
parse less on every Zygote start, 0.13-0.7 ms on the build host for 190-940 lines of maps.

## Upstream review for v4.0 (2026-12-14)

ZNNext `c23132d`..`65fbc29` (GPL-3.0 with the permissive DCLPL-2.0), YukiZygisk `d80f608` checked
again, and ReZygisk `e7a66f5` (AGPL-3.0: ideas only; inside the range reviewed for v3.8, its decision
recorded here). Nothing new in ReZygisk, NeoZygisk or NyaZygisk.

| Upstream commit | Taken | Left out, and why |
|---|---|---|
| ZNNext `65fbc29` support Linux 3.4 and above | The idea, written anew in C (no ZNNext code). When `memfd_create` fails with `ENOSYS` or `EINVAL` (kernels before 3.17, or with a partial backport), `create_library_fd` serves the module from a file made with `mkostemp(O_CLOEXEC)` in the daemon's own work directory and unlinked at once. ZNNext uses `/data/local/tmp`; the work directory carries the label Zygote may map executable. Seals cannot be set on such a file (the existing warning); the shared flag cache stays off on these kernels, as since v3.8. Host test `e2e::read_modules_no_memfd_fallback` (`__wrap_syscall` answers `ENOSYS`). | `EOPNOTSUPP`/`ENOTSUP` are not taken as "no memfd": they mean a flag was refused, not a missing syscall. ZNNext's other 3.4 changes concern its own loader. Not tried on a 3.10 phone; whether sepolicy or seccomp blocks anything else there is unchecked. |
| YukiZygisk `4f9dfea` stop child initialization on JNI descriptor errors | Partly: only the `NULL` check in `ZygiskContext::sanitize_fds`. `GetIntArrayElements` returns `NULL` on out-of-memory with an exception pending; the copy was used unchecked, a SIGSEGV inside libzygisk. Now it returns and the platform's own code fails the fork. | The rest of the commit guards YukiZygisk's own fork-failure path, which KriZygisk does not have (see v3.9). |
| YukiZygisk `623f8ff`, `2267fcd`, `0e30f32`, `f9514cf`, `0eb26c9`, `d80f608`; ZNNext `3d3ea73`, `1e87d8a`, `3f420d5` | - | As in the v3.9 review: no writes to library text here and their fix needs their kernel `prctl`; a new dependency that fixes nothing; KriZygisk is `-fno-exceptions`; KriZygisk's ELF image owns its mapping; their LKM; own linker already; their plugin system; version bumps. ZNNext's dependabot bumps: KriZygisk has no npm or Cargo dependencies. |
| ReZygisk `e7a66f5` move ART method pages aside while hooking | - | Nothing to move: KriZygisk's Zygote hooks are PLT and JNI table hooks and never write ART method pages, so there is no page for a detector to find. (Until v4.3 this row also cited rule 26, since changed.) |

Considered for v4.0 and not done: config.prop flags through shared memory (a daemon/loader
protocol change for 10-40 us per fork, the file is read anyway); scope files held in memory (two
quick `ENOENT` while there are none, useful only with the next item); starting apps outside every
module's scope without asking the daemon (needs a scope watcher, cache invalidation by scope and
ZN modules, and a stale cache would keep a module from loading; done in v4.2, see below); two daemon threads
instead of four (EMFILE back-off, pool rules and config reload order at risk for about 32 KB of
kernel memory); a RELRO shared between processes (weakens module ASLR, trusts RELRO pages across
processes, incompatible with `anonymous_memory`).

Also in this release, not from an upstream:
- Zygote's maps cache keeps only what the hook unloader needs once both scans (hook unloader
  and the ZygoteInit rescan) are done: the libraries with PLT hooks, their anonymous rw
  continuations and the main thread's stack line. LSPlt copies the vector by value in every
  `CommitHook`, including `restore_plt_hook` in each child. Host tests `maps_trim_*` in
  `zn_hook_host`.
- The Zygote JNI table is looked up as static methods first (all of Zygote's natives are static),
  so ART throws no `NoSuchMethodError` per method; the restore in each child registers the saved
  natives directly instead of going through reflection, and a failed restore keeps libzygisk
  mapped (`should_unmap=false`) instead of unloading code still referenced.
- post-fs-data (diagnostics.sh boot) reads its files with the shell's own `read`/`case` and hashes a
  Zygisk module again only when its versionCode, ctime or size changed (one `stat -c '%z %s %n'`):
  16 external commands instead of 102 on the second boot of a 20-module test set.
- Boot timeline (boot_timeline.status, monitor_zygote_injected_ms/monitor_system_server_ms) and a
  per-module memory estimate (mem.<id> in modules.status, from the module's writable PT_LOAD
  segments, or all of them with `anonymous_memory=1`).

## Upstream review for v4.2 (2026-12-15)

YukiSU `8beb0f7`..`32518ba` (56 commits). Nothing new in YukiZygisk, NeoZygisk, NyaZygisk, ReZygisk
or ZNNext.

| Upstream commit | Taken | Left out, and why |
|---|---|---|
| `13612e3` detect Zygisk implementations by markers and runtime env | - | ksud now finds a Zygisk implementation by its binaries (`bin/zygiskd64`, `bin/zygisk-ptrace64`, ...) instead of a list of ids, so KriZygisk is recognised as one and switched off at the next boot while YukiSU's built-in YukiZygisk is on. The installer already says so (customize.sh, "switch its built-in YukiZygisk off"). KriZygisk keeps the standard binary names: managers read them to show the Zygisk state. |
| `userspace/zygisk` engine commits (`693eb57`, `afab2be`, `43828bd`, `8eae5d0`, `5879f09`, `175443f`, `4935bf9`, `1deaca2`, `98b485d`, `c430dfa`, `77fc9d0`, `507042c`, `b678366`, `5b09134`, `522f355`, `6dd01cf`, `41c22f9` and the YukiConnector bumps) | - | YukiSU's copy of YukiZygisk. The same changes reached standalone YukiZygisk, reviewed up to `d80f608` for v3.9 and v4.0 (the JNI descriptor `NULL` check is in since v4.0); the rest needs YukiZygisk's LKM (`prctl` text remap, clean mount namespace from the kernel, child policy without IPC), its inline hook chains or C++ exceptions, which KriZygisk does not use. |
| Kernel commits (`4b5f230`, `2c1cb73`, `a8618d7`, `ec087f4`, `1ca974a`, `24b3669`, `32518ba`) | - | YukiSU's kernel side (supercalls, avc_spoof, UID policy snapshots, fastbootd rescue, YukiZygisk prctl hardening and VMA remap). KriZygisk has no kernel part. |
| ksud and manager commits (`93a9d2d`, `52db64a`, `db70662`, `cf9d71b`, `1a7baef`, `80211d5`, `5bbfbb9`, `7a9022a`, `85d22a9`, `a653ccc`, `0760679`, `17b12c6`, `b1584b0`, the manager UI and dependency bumps) | - | The root manager's own install, bootloop and UI code. KriZygisk's boot guard covers its own modules; it has no repository installs and no Kotlin app. |

Also in v4.2, not from an upstream:
- App starts that no module is scoped to skip ReadModulesUid. With each ReadModulesUid the daemon
  publishes, in the shared memory it already gives Zygote, one bit per app id (0-99999) meaning "no
  module in the current set would load here" (all modules, `off` and dormant ones included), with
  the stat keys (dev, inode, size, mtime and ctime in ns) of `scope.prop` and `scope.auto` it was
  computed from, under its own seqlock. The child skips the request only when the bit is set, the
  seqlock is even and unchanged, both keys match a fresh `stat` and the daemon socket is the one
  the map came from; anything else asks the daemon as before. A module refresh, Zygote restart or
  crash guard suspension clears the map. DenyList, unmount and exclusion still come from the flag
  cache and are decided before the skip. Ids named in the scope files are computed exactly; a file
  too big to evaluate (work cap) publishes no map. A scope file changed less than 50 ms before the
  daemon read it publishes no map either (git's racy timestamp rule: within one coarse clock tick a
  second edit could keep inode, size and ctime). The map is computed outside the lock the flag cache
  uses. The sampled launch report also re-checks `zygisk/dormant`, which skipped starts never look at.
- Daemon identity is a full stat key of its socket, not the inode alone the design proposed: the
  daemon unlinks and binds the socket anew, and a freed inode number can come back on /data.
  Zygote checks it before each fork, a USAP pool process before it specializes, and maps the new
  daemon's memory after a restart; a failed fetch is retried at the next fork. Before, it
  kept reading the dead daemon's flag cache until Zygote itself restarted (host test
  `e2e::daemon_restart_remaps` fails on the old code with the dead daemon's flags).
- launch.status counts `skipped_samples` and `skip_publish_total`; Action and the WebUI (Device,
  config.prop watcher) show the median and the skipped share.

## Upstream review after v4.2 (2026-12-15)

YukiZygisk `d80f608`..`2646a0b`, ZNNext `65fbc29`..`2a3ab86`. Nothing taken; no code change.

| Upstream commit | Taken | Left out, and why |
|---|---|---|
| YukiZygisk `b1f26d1` harden child task_prctl hook against probing | - | The kernel part (random prctl option and cookie, merged auth fast path, endpoint VMA proof, LSM teardown order) is their LKM; KriZygisk has no kernel part, so there is no kernel hook to keep from being probed. The userspace part follows that ABI or adds an acquire fence before the seqlock re-check. KriZygisk's two seqlock readers (`shm_lookup`, `zkd_skip_lookup` in `loader/src/common/daemon.c`) already fence before the re-check, and their early exits fall back to the daemon instead of retrying. |
| YukiZygisk `2646a0b` keep VMA padding flags, mm_users contention in text remap | - | Their LKM's clean text VMA remap (declined with `623f8ff` in the v3.9 review). KriZygisk does not remap library text. |
| ZNNext `2a3ab86` match loader mappings exactly | - | Their Rust daemon's `is_loader_map_path`; KriZygisk's daemon does not read maps. The ptracer's `libzygisk.so` lookup (`ptracer.cpp`) uses the range only in modes where no other copy can be mapped (a fresh `app_process` at entry; standalone re-arm stops if any copy is mapped), and then collects by dev+inode. `has_library_mapped` must keep matching a `(deleted)` copy, and another Zygisk's `libzygisk.so` would pass an exact name test too. |

## Upstream review after v4.2, part 2 (2026-12-17)

NyaZygisk `c624e58`..`ca09bcd`.

| Upstream commit | Taken | Left out, and why |
|---|---|---|
| `c1f805e` emit system phdrs before custom images, pass the real ZN module path | yes | `linker::MyIteratePhdr` now calls the system `dl_iterate_phdr` first, then the custom images, then libzygisk's unwind-only entry (KriZygisk's own addition, kept last). A ZN module that takes the first entry whose `dlpi_addr != AT_BASE` as the host binary no longer gets its own base. `modloader::Dlopen` takes the real ZN path for the custom linker's `dladdr` / `dl_iterate_phdr` names; the memfd label stays for the system-linker fallback. Null guards on both interposers. Linker self-test assertions taken (compiled for arm64 and x86_64; the bionic chroot run was not available here). |
| `ca09bcd` ZN_OTHER FD payload and dlopen namespace | guard; all of it in v4.3 | Until v4.3 KriZygisk had no ZN_OTHER mode. v4.3 has it (see below) with all four parts: the module and broker descriptors on the bootstrap stream carry a 4-byte payload, as `zkd_recv_fd` reads them (`send_plan_fd`; a host check with the 1-byte payload loses the descriptor), the return address of the remote `android_dlopen_ext` lies inside the target executable, and the staged copy is written under a private name and renamed. Before v4.3: the daemon passes module FDs as memfds. Every `zkd_send_fd` (1-byte payload) is read by `zd_recv_fd_cloexec` (1 byte), so the 1-vs-4 byte mismatch does not occur. Taken: `api_connectCompanion` fails closed when the process has no daemon tmp path instead of connecting to `/cp64.sock`. |
| `3d1ac5f` solist on Android 16 without vDSO, 32-bit layout, guarded unmap | yes | `findHeuristicOffsets` accepts `somain->next == solinker`, skips 32-bit `old_name_`, checks page alignment and scan bounds, verifies `link_map_head.l_addr` against the linker's load bias (`ElfImage::getLoadBias`, the `dlpi_addr` KriZygisk already reads); `Linker::initialize` is transactional; `dropSoPath` / `clean_linker_trace` return the real unlink status and `hook.cpp` keeps libzygisk mapped if it is still in solist. `findSymbolNameByPrefix` prefers the exact name, then a `prefix.` ThinLTO suffix, then the first prefix match (KriZygisk's linear `.symtab` scan kept, no symbol cache); `elf_sym_host` expects that order now. KriZygisk keeps its `qsort`. |
| `655c838`, `78b0c10` GrapheneOS 17 QPR2 Zygote JNI variants | already | In KriZygisk since the Android 17 QPR3 / 18 work. |
| `c624e58` Linux 3.4 and pre-3.17 kernels (no memfd, EXITKILL, process_vm) | yes | The memfd fallback and the non-fatal SHM setup were already in the daemon. Now also: `PTRACE_SEIZE` failing with EIO or EINVAL (no `PTRACE_O_EXITKILL` before 3.8) falls back to the classic attach in `trace_target`; `read_proc` / `write_proc` fall back to `pread64` / `pwrite64` on `/proc/PID/mem` when `process_vm_*` returns ENOSYS (before 3.2). `/proc/PID/ns/mnt` missing before 3.8 is already covered by the shared-trace-without-master rule. The maps scrub of the fallback files is in [Ported in v4.3](#nyazygisk-features-ported-in-v43-2026-12-17). |
| `8a8e7bc` refresh the Clean namespace on demand, no app mountinfo reads | yes (concealment parts in v4.3) | Daemon: before it hands out Clean it polls a persistent fd of init's mountinfo (POLLPRI = table changed); only then it compares init's root-mount signatures (`mnt_id` + path hash), and on a new one a short-lived thread enters Clean (`unshare(CLONE_FS)` + `setns`) and detaches the late module mounts there (`zd_ns_clean_refresh` in `mount.c`, no permanent worker; a failure is retried on the next request). Injector: with unmount needed it always switches to Clean before `unshare` and scans its own copy only if that switch fails; `MOUNT_NS_UPDATED` stops a second switch; isolated processes of an app get the revert-unmount flag; the system server and a late-injected Zygote cache the namespaces. Both parsers decode `\ooo` escapes in mountinfo, mark overlays whose lower/upper/work dirs are under `/data/adb`, and know KernelSU/APatch loop sources and the `kpatch` source. The parts first left out under the old rule 26 (the injector fallback reading `/proc/self/task/<tid>/mountinfo`, a USAP caching the namespaces from its parent Zygote) are in [Ported in v4.3](#nyazygisk-features-ported-in-v43-2026-12-17). |

## NyaZygisk features ported in v4.3 (2026-12-17)

v4.3 is KriZygisk v4.2 plus everything NyaZygisk v2.7 could do that KriZygisk had left out, so
that a KriZygisk install loses nothing against NyaZygisk. Each new path is off by default and
turns off again without a reinstall; with default settings v4.3 behaves like v4.2. Ported into
KriZygisk's own C/C++ (the Rust monitor and daemon stay replaced by the C++ monitor and the C
daemon, same protocol), with attribution in the code.

| From NyaZygisk | In KriZygisk | Switch |
|---|---|---|
| `b0e1477` parts 1-2, `75d111d`, `ca09bcd` ZN in native services (`TraceMode::ZN_OTHER`, `GetZnFilePlan`, FD bootstrap, remote ELF symbol resolution) | The monitor matches each exec against the `name=`/`path=` rules of enabled modules' `zn_modules.txt` (`ptracer/zn_targets.hpp`; Zygote, app_process, hyos_spawner and init are reserved; paths canonicalised; a 32-bit target is left to the 32-bit tracer) and execs `trace <pid> --zn-other`. The tracer resolves `socket`/`bind`/`recvmsg`/`android_dlopen_ext`/`dlsym` from the target's own Bionic (`find_func_addr(pid, ...)`, bootstrap Bionic of early services included), passes the module and boot descriptors over an abstract socket (plan descriptors with a 4-byte payload, as the injector's `zkd_recv_fd` reads them: upstream `ca09bcd`), loads with `ANDROID_DLEXT_USE_LIBRARY_FD` (return address inside the target executable, so the default namespace is used), writes the module plan (anonymous memory, custom linker, PLT engine; per module path, companion flag, descriptor, companion broker) before `entry` runs, and reports each module's result to the daemon. The daemon hands out `system_file` copies (`<work>/zn_libs`, private name then rename) only while the switch is on; SET_INFO names the skip reason. With the exec gate the service paths are watched too. Host tests: `zn_services_off_by_default`, `zn_file_plan_needs_zn_services` (e2e), describe texts. | `zn_services=1` |
| `0712cae`, `ccc99dc`, `b1be5ad` init bridge (`libsys_bridge.so`, `init_agent`) | Sources taken as they are (`loader/src/init_bridge`, `include/init_bridge_protocol.hpp`), built as `libsys_bridge.so` for the four ABIs. The monitor writes `init_targets`, binds the event socket in `u:r:init:s0` with `SO_PASSCRED`, checks each event's credentials (sender a child of init) and seizes only that child with `PTRACE_O_TRACEEXEC`, then acknowledges. Placing the bridge: `trace 1 --init-agent` (init is never PTRACE_ATTACHed; `SIGINT`/`SIGTERM` ignored meanwhile), an already resident bridge reused through `RTLD_NOLOAD`, `entry` called with init's other threads quiesced, and a bridge that reports nothing is unloaded again; then the monitor falls back to tracing init. Bootstrap deadline (upstream #91): after 4 s the monitor sends the injector one SIGTERM, never SIGKILL; the handler only sets a flag, honoured at safe checkpoints (waiting for init's stop, before injecting, before init's registers or signal mask change, before the remote dlopen), and once remote calls began (`RemoteMutationGuard`) the injection finishes and restores init first. No seccomp event is armed on init. A Zygote that init started while the bridge was being placed is attached live once (`rearm`), the bounded recovery upstream does for that window. Not used with the KRILIKD exec gate; `detach_init_after_boot` is not applied in this mode. One SELinux rule more (`allow init init unix_dgram_socket sendto`). | `init_agent=1` (from the next boot) |
| `spoof.prop` and its apply script | `spoof-props.sh`: the list in `<work>/spoof.prop` (template placed on install, an existing one kept), once per boot after boot completion (boot-completed stage, Magisk's `resetprop -w` path), never in Safe mode; every key existing-only (an absent key is never created, no vbmeta digest is generated: created, the inherited list is a set no stock build carries; on a OnePlus 15 / ColorOS 17 this makes `spoof_props=1` write nothing at all. The "Nyazygisk Detected" verdict of Chunqiu Native Check, which once went away with `spoof_props=0`, came back with this version and `spoof_props=1`: it is not caused by the property list, the detector reports a memory-mapping finding), vbmeta size/avb_version filled only where the ROM's key reads empty or zero. `safe-resetprop.sh` (fixed OnePlus profile) unchanged. WebUI: **spoof.prop properties** in Apps → Experimental writes `spoof_props`. Host tests in `module/test/safe-resetprop` (12). | `spoof_props=1` |
| `ee71991` live pending-restart badges | WebUI: the write of `exclude_apps`/`exclude_unmount` also reads the kernel tick and every user-app process's start tick; the badge stays while a process older than the change runs, an undone change clears it, unmount changes mark the running excluded apps, kept per boot (`btime`) in localStorage. Polled every 2.5 s with a timeout chain (no `setInterval`) only while a badge shows on the open Apps page; without /proc data it falls back to the earlier "changed since the page opened". WebUI test `live restart badges`. | always (WebUI) |
| `c624e58`, `8a8e7bc` concealment parts, kept out until rule 26 changed | `spoof_module_maps` also scrubs the unlinked work-directory files the daemon hands out on kernels without `memfd_create` (`/.runtime-ext.`, `/.native-ext.`; `ZKD_*_MODULE_FALLBACK_MAPS_PREFIX` in `zkd_misc.h`, the same name `library_tmpfile` gives them), with the write bit cleared only on those ranges (`loader/src/linker/test/spoof_rwx_test.cpp` checks a fallback mapping, an unrelated RWX mapping and `/memfd:jit-cache`). The fallback cleanup after `unshare` (no Clean namespace from the daemon) reads `/proc/self/task/<tid>/mountinfo`, so the process's `/proc/self/mountinfo` inode is never created and its ctime stays as it was; the path exists before Linux 3.17, unlike `/proc/thread-self`. A USAP or app-zygote child whose Zygote never cached the mount namespaces asks the daemon for them from its parent Zygote, so the daemon never reads the app's own mountinfo. With the Clean switch before `unshare` (ported earlier from `8a8e7bc`) the app's table gets fresh, contiguous mount IDs. | `anonymous_memory=1` (maps scrub); the rest always, where it applies |

Size, installed (local NDK r27c release build of the native parts): `libzygisk_ptrace.so`
+21.4-34.7 KB (ZN in services about 7 KB, the remote ELF resolver about 3.5 KB, the init bridge
monitor side, the service rules), `libsys_bridge.so` new (15.5-21.1 KB), `libzygisk.so`
+1.9-3.4 KB, `zygiskd` +1.3-1.9 KB, scripts and WebUI a few KB. None of it runs while the
switches are off, except the WebUI's tick read on an exclusion write. The baseline was refreshed
on purpose (`KZ_SIZE_ALLOW_GROWTH=1`). Then lightened: the monitor's two pid sets (`process_`, `stub_processes_`) are a flat vector instead of `std::set`, `libzygisk_ptrace.so` -0.9 to -1.4 KB per ABI, net -619 to -1,111 B installed with the spoof.prop WebUI switch.

## Upstream review for v4.4 (2026-12-18)

NyaZygisk `f719d85` (v2.7-456).

| Part of `f719d85` | Taken | Left out, and why |
|---|---|---|
| Unmount coverage: every mount whose target is `/data/adb` or under it, every bind whose root is `/adb`, `/adb/...`, `/data/adb` or `/data/adb/...`, and every `/dev/block/loop*` source mounted under `/data/adb` (a metamodule image as well as a module image), for every root implementation | yes | Injector (`unmount.cpp`: `is_adb_root`, a list of `/data/adb` loop sources instead of the single `/data/adb/modules` one for KernelSU/APatch) and daemon (`mount.c`: `is_root_mount`, `find_loop_sources` as a NUL-separated list, used for the Clean namespace, its on-demand refresh and init's signatures). Host test `mountinfo_tests::unmount_covers_every_adb_path_and_loop_image`. |
| KernelSU `kernel_umount`: read with `GET_FEATURE` before `SET_FEATURE`, skip when unsupported, forced or already as wanted; re-assert at the namespace cache, a Zygote restart and system_server start | yes | `root_impl.c` reads first (`KSU_IOCTL_GET_FEATURE`, `SUPPORTED`/`FORCED` flags as in KernelSU-Next `uapi/supercall.h`) and remembers the owner chosen at start-up: with SUSFS the kernel keeps unmounting (`zd_root_hand_umount_to_kernel`), otherwise KriZygisk does; `zd_root_reassert_umount` re-applies that choice at `CACHE_MOUNT_NAMESPACE`, `ZYGOTE_RESTART` and `SYSTEM_SERVER_STARTED_ACTION`, so a manager that flipped it back is corrected without undoing the SUSFS choice. |
| `hook.cpp`: a second `unshare(CLONE_NEWNS)` after cleanup so the app's mount IDs come out contiguous | yes | Taken at the owner's explicit request, under rule 26 as amended in v4.3 (hiding from detectors is in scope when it costs no function, stability or device security). Only the fallback path is affected: when the daemon has no Clean namespace to hand out, `clean_module_mount_traces()` reports the mounts it removed and the cleaned table is cloned once more, so `copy_mnt_ns()` allocates fresh contiguous mount IDs without the holes the fallback `umount2()` cleanup left. Where the Clean switch before `unshare` (from `8a8e7bc`) succeeds, the table already comes from the daemon and this path does not run. |

Branding: the tracer's abstract control socket is named `krizygisk_ctl_<pid>_<n>` (was `nyazygisk_ctl_...`). The work directory `/data/system_de/kzd` keeps its name: saved settings and AutoSystemBoost's status reader depend on it, and moving it needs a migration in both modules.

## Fingerprint divergence from NyaZygisk (2026-12-18)

Owner request after a 春秋 Native Check-Eros report flagged "memory mapping characteristics
consistent with NyaZygisk" on his device. KriZygisk had ported NyaZygisk's concealment set
verbatim, the `32d89ac` names included, so its maps carried upstream's exact fingerprint. The
mechanisms stay; what a fork-specific scan can key on changes. The check methods cited below
follow the detector's own public problem-solution document (v4.6.6: fork-specific scans over
anonymous segment names, symbol remnants and injection traces, plus mount-ID gap and ctime
checks). The detector is closed-source, so none of this is verified against it.

| Change | Detail |
|---|---|
| Module memfd names | `runtime-ext` → `app-code-cache`, `native-ext` → `native-code-cache` (`zkd_misc.h`, `zygiskd.c`; the `/.<name>.` fallback prefixes follow). The new set keeps the ART `<x>-code-cache` family style and matches no stock mapping, so the maps scrub prefixes stay exact and cannot touch a real ART cache. Old needles are not kept (same trade as upstream's `32d89ac`): after a hot install and soft reboot the running Zygote keeps the previous libzygisk, whose scrub set does not know the new names, so module mappings of apps forked in that window are not anonymized until Zygote restarts or the phone reboots. |
| Shared flag cache memfd | `gfxstats-cache` → `gfxstats-shm` (daemon-side only; the loader never matches it). |
| Tracer reply socket | `zygisk-ptrace ctl`'s abstract reply socket `krizygisk_ctl_<pid>_<n>` → `kzctl_<pid>_<n>`. It lives only while a manual ctl command waits for its answer, but it carried the substring "zygisk" into `/proc/net/unix`. The monitor answers the sender's address, so the name is cosmetic. |
| ZN stub slab memfd | Kept as `data-code-cache`: that is ART's own name for its JIT data cache, not a NyaZygisk fingerprint; renaming it would make the mapping more visible, not less. |
| Mount-ID and ctime checks | Covered by ported upstream behaviour: the re-`unshare` after fallback cleanup (the v4.4 row above) keeps mount IDs contiguous in the fallback path, the Clean switch covers the rest, and the fallback mountinfo read goes through `/proc/self/task/<tid>/mountinfo`, leaving the tgid inode's ctime untouched. |

Considered and not done:

- Obfuscating the compiled-in work-directory string (`/data/system_de/kzd`) and
  `libzygisk.so`: both must exist decoded in memory at run time, so obfuscation hides them from
  a static scan of the file, not from a runtime memory scan. The directory keeps its inherited
  name by owner decision (see Identity).
- Renaming exported Zygisk API symbols: it would break every module.
- Replacing the anonymous spoof mappings with file-backed lookalikes: no evidence the current
  form is what the detector keys on, and the change is structural and risky for no proven gain.
  The shape of those mappings was addressed instead; see the next section.
- Per-boot randomized memfd names: needs the maps scrub to match by descriptor or dev:inode
  instead of compiled prefixes; deferred as its own change.
- The repository is public: any static name chosen here is visible to detector authors, so the
  renames break equality with NyaZygisk's documented set and nothing more. A KriZygisk-specific
  scan can learn them tomorrow.
- The detector's "Third-party kernel" row is about `uname`/SUSFS on the KRILIKD kernel, outside
  this module's scope.

Verified here: the host-test expectations that name the old strings were updated with them
(`zygiskd_host` `test_cg.c`, `e2e.c`; `spoof_rwx_test.cpp` comments). Not done here: the build,
the host-test runs and any device validation — CI runs the first two; the phone check is the
owner's.

## The exclusion list and `denylist_mode` (2026-12-18)

A user who moved from Zygisk Next reported that `zygisk-detach` stopped working. The module runs
in `com.android.vending` and installs a PLT hook on `IPCThreadState::transact`; anyone who hides
root from the Play Store puts it on a list, and on Zygisk Next that list only reverted mounts.
KriZygisk's own exclusion list meant two things at once:

```c
if (lk.unmount >= 0) {
    flags |= PROCESS_EXCLUDED;                       /* load no module */
    if (lk.unmount) flags |= PROCESS_ON_DENYLIST;    /* and revert the mounts */
}
```

So excluding an app to hide root from it also disabled every Zygisk module in it, silently. From
v4.5 the module half follows `denylist_mode`, the control that already answers the same question
for the root manager's DenyList:

```c
if (lk.unmount) flags |= PROCESS_ON_DENYLIST;
if (!lk.unmount || mode == DENYLIST_UNMOUNT_SKIP) flags |= PROCESS_EXCLUDED;
```

`exclude_unmount=0` still lists an app for no reason other than loading no module in it, so that
case skips modules whatever the mode says. One control now answers for both lists, which is why
no new config key and no new WebUI toggle were added: an earlier attempt at a second Apps-page
toggle failed `module/test/webui/run.js`'s one-screen layout check at 412x830 and was dropped.

Evidence. The emulator e2e asserted the old behaviour (`excluded app still ran module code`), so
run `50334649403` failed that one check on all eight images while every other check passed. Its
logs are the device-side proof of the fix: in an excluded app the test module logged
`flags ok 0x2 denylist` (`PROCESS_ON_DENYLIST` alone, no `PROCESS_EXCLUDED`) and then
`plt ok getGidForName=4242 commit=1` on API 28, 30, 33, 34, 35, 36, 37.0 and 37.2. The case now
covers all three states: `denylist_mode=2` expects the flag and a live PLT hook, `denylist_mode=1`
and `exclude_unmount=0` expect no module lines at all. Run `50340553914` passed all four on API 28,
30, 33, 34, 35, 36, 37.0 and 37.2, and its API 34 boot log also carries `kzc-kz_test_zygisk:
Companion process started with fd=22`, so the companion rename holds on a device too.

Two timing faults in the harness itself came out of the same two runs, both of them the test's and
neither the module's. K21 wrote `zygisk_only=1` and restarted Zygote with nothing in between, so
the restart could beat the daemon's read of `config.prop` and a ZN module load in a Zygote that
should have had none (API 35 on `976386f`); it now waits for the rewrite like every other config
change here. And the boot capture read the ZN module's two lines out of logcat's default main
buffer, which on API 34 held only the last nineteen seconds before the capture, by which time
Zygote's own lines were evicted and the run failed for the log rather than the hook (API 34 on
`2af0e8d`); `logcat -G 16M` before the setups keeps a whole boot, and the capture now names all
three buffers.

## memfd cover for anonymized mappings (2026-12-18)

The maps scrub replaced a mapping with anonymous memory and, from v4.4, gave the result a cover
name. The premise of that naming does not hold on a modern device. ART creates its JIT code
cache as `memfd_create("jit-cache")` and maps both views with `MemMap::MapFile`
(`runtime/jit/jit_memory_region.cc:85,110-199`); the anonymous path it falls back to only runs
when `memfd_create` fails and RWX memory is allowed, and that single anonymous region is named
`data-code-cache` (same file, 105-106 and 217-219), with the `dalvik-` prefix
`libartbase/base/mem_map.cc:284` adds. So on Android 10 and later a clean app process owns no
executable anonymous mapping at all: ours was the anomaly whatever it was called, and the cover
name claimed to be a thing that is never anonymous there.

From v4.6 the replacement is cut from a memfd of that same name instead.

v4.7 corrected the shape against a real device. `/proc/<pid>/maps` of a clean app on a OnePlus
phone running Android 16, for its own JIT region (inode 78610):

```
  48363000-4a363000 r--s 00000000 00:01 78610  /memfd:jit-cache (deleted)
  4a363000-4c363000 r-xs 02000000 00:01 78610  [anon_shmem:dalvik-jit-code-cache]
70d0e4b000-70d2e4b000 rw-s 00000000 00:01 78610  /memfd:jit-cache (deleted)
70d7ff4000-70d9ff4000 rw-s 02000000 00:01 78610  /memfd:jit-cache (deleted)
```

Three things v4.6 had wrong, each visible in those four lines:

- **One inode per process, not one per run.** v4.6 opened a memfd per contiguous run, so a
  process could carry several inodes under this name; ART carries one. v4.7 holds one memfd for
  the process's life and hands out offsets from it, so what a scan that counts inodes sees is
  one more than a clean process has, whatever gets covered.
- **`MAP_SHARED`, not `MAP_PRIVATE`.** Every view ART has of that inode is `s`. A private view
  of a memfd is a combination it never produces, and v4.6 published `p`.
- **The executable view carries a VMA name.** `[anon_shmem:dalvik-jit-code-cache]` is a
  `PR_SET_VMA_ANON_NAME` on a shmem mapping, which a kernel that supports naming shmem renders
  with that prefix. v4.6 left the `prctl` out on the belief that it would be refused on a
  file-backed mapping; the line above is the proof it is not. The read-only and writable views
  carry no name, as ART's do not, so v4.7 names the executable view only.

Data offsets start at 0 and executable ones at 32 MiB, because ART's executable view sits in the
upper half of the capacity it reserved (`02000000` above) and never at 0. The file is sparse:
the pages in between are never touched.

The cost, stated plainly: the descriptor stays open and the mapping is shared, so the bytes keep
a writable alias. That is exactly what the two `rw-s` lines above are for ART's own code cache,
and it is reachable only through a descriptor private to this process.

The one permission this needs that the anonymous path does not is mapping the descriptor
executable, which SELinux decides at `mmap`. `CoverImage::open` probes for it with one page
before anything is published, so a policy that refuses it costs one failed `mmap` and every
range falls back to the anonymous replacement unchanged. The ZN stub slab
(`zn_hook.cpp:249`) already relies on the same rule, which is the rule ART's JIT needs.

No WebUI switch: wherever an executable memfd mapping is allowed the cover is the better of the
two shapes, and where it is not the fallback is automatic, so there is nothing for a user to
decide. `memfd_cover=0` in `config.prop` forces the anonymous path for a device where the
fallback itself misbehaves.

Not verified here. No device was available to this session. What this session checked is that
all four ABIs build, that both device test programs still compile and link against the reworked
`clean.cpp` for arm64 and x86_64, that the host suites still pass, and that the fallback is
reached by the same code path as before. Whether a detector's verdict moves has to be read off a
phone - and on the one device this was measured on, turning `anonymous_memory` off entirely did
not move either Zygisk Detector 1.3.7 or Native Check-Eros 4.6.7, so neither verdict is keyed on
the shape this section changes. v4.7 corrects it because the shape was wrong against a measured
device, not because it is the fix for either verdict.

## Decoupling from NyaZygisk (2026-12-18)

Two detectors name the upstream project by name on a KriZygisk device: "Nyazygisk Detected" from
Zygisk Detector 1.3.7 and from 春秋 Native Check-Eros 4.6.7, the latter wording it as "memory
mapping characteristics consistent with NyaZygisk". The name itself was still on the device, so
there was something to match.

| Was | Is | Why |
|---|---|---|
| Work directory `/data/system_de/nyazygisk` | `/data/system_de/kzd` | The one place the inherited name was spelled out. It was on disk, in the daemon's and the monitor's `TMP_PATH` argument (so in their `/proc/<pid>/cmdline`), in the abstract socket names derived from it, and in the `.rodata` of `libzygisk.so` — which an anonymized mapping still carries byte for byte, so a scan of an injected app's own memory finds it. `strings` on the built `zygiskd` now returns no match for it. |
| Companion `argv[0]` = `zygiskd64-<module>` | `kzc-<module>` | A companion's command line is one of the few strings of ours another process can reach, and `zygiskd-<module>` is the shape every ptrace-based provider prints. The module's own name stays, so the logs still say whose companion it is. |
| ZN companion `argv[0]` = `zygiskd-zn-companion` | `kzc-zn` | Same reason. |

An install moves the old directory's contents across and removes it, so the name does not survive
an update; `uninstall.sh` removes it too in case an install never ran. The rival-provider sweep in
`customize.sh` would otherwise take the old directory before the migration, so it is skipped there
by name.

What this does not change. The module id (`zygisksu` then, see "Own module id"), the module
directory and the daemon's file name `bin/<abi>/zygiskd` stay, for the reason
rule 1 gives: a root manager reads them to show the Zygisk state, and renaming them breaks that
integration for no detector gain (those paths are root-only). `zygisk-ptrace32/64` keeps its name
for the same reason. A detector can of course learn `kzd` and `kzc-`; what this removes is the
match against NyaZygisk's and Zygisk Next's published names, which is what the two reports above
were keyed on.

Verified how far CI reaches. The eight emulator images of run `50334649403` installed v4.5 over
v4.4, migrated the work directory, booted, injected Zygote and ran the module checks, so the
rename itself holds on a device from API 28 to 37; `strings` on each built `zygiskd`,
`libzygisk.so` and `libzygisk_ptrace.so` returns no match for the old name. What no emulator can
answer is whether either detector's verdict changes - those run on the phone, and neither is open
source. That has to be read off the device.

## Anonymous-mapping shape (2026-12-18)

Second pass after the rename pass above: the 春秋 Native Check-Eros finding says "memory
mapping characteristics", and the names were already changed, so what is left is the shape of
what the scrub produces. `anonymize_ranges` copied each segment verbatim and cleared the VMA
name, which is what upstream does, so the result was a group of adjacent *unnamed* anonymous
ranges whose first bytes are still `\x7fELF` and whose permissions reproduce the image's
PT_LOAD layout. Two properties of that result are cheap for any detector to read and neither
needs to know anything about KriZygisk.

| Change | Detail |
|---|---|
| ELF identity erased from the copy | `scrub_elf_identity` zeroes the `ElfW(Ehdr)` in the scratch copy before the `mremap` publishes it, so the magic never exists at the target address. Listing the unnamed anonymous ranges in `/proc/self/maps` and reading four bytes from each is the cheapest way to find a library that was loaded from memory and anonymized. |
| Program headers erased for our own image | `spoof_virtual_maps(..., scrub_phdrs=true)` also zeroes the phdr table, and only the three `libzygisk.so` call sites pass it (`entry.cpp` x2, `hook.cpp`, `zn_api.cpp`). The PT_LOAD `p_offset`/`p_vaddr`/`p_flags` triples reconstruct the segment layout, which is what ties a group of anonymous ranges together as one image. A module's headers stay readable: `clean_linker_trace` has dropped libzygisk from the solist by then, but a module's soinfo can still be live and `dl_iterate_phdr` would hand a walker the zeroed table. |
| Cover names instead of no name | `cover_name` gives an executable range `[anon:dalvik-jit-code-cache]` and a writable one `[anon:.bss]`; a read-only range stays unnamed. In an ART process every executable anonymous region the runtime owns is named through `PR_SET_VMA_ANON_NAME`, so an unnamed executable anonymous mapping is the entry that does not belong; the JIT code cache is the one executable anonymous mapping an app legitimately has. `.bss` is what bionic calls a library's bss, which is what sits next to code in a normal image. A read-only anonymous range is unremarkable, and naming it would make it conspicuous again. Still never `dalvik-DEX data` on executable pages: DEX data is never executable and the pairing is a finding by itself. |

What this does not change: the ranges stay adjacent and keep their permission sequence,
because the code is executing at those addresses and cannot be moved. The `.dynstr` of a
module still holds its SONAME in readable memory; scrubbing it would break a later `dlsym`
on the module handle, so it is left for a pass that can prove nothing reads it.

Verified here: `loader/src/linker/test/spoof_rwx_test.cpp` builds for Android x86_64 and
passes — magic gone from both the memfd and the unlinked-fallback mapping, a module's phdrs
kept, libzygisk's phdrs and magic erased, the write-bit scoping unchanged, and an unrelated
RWX mapping and `/memfd:jit-cache` untouched. The cover-name assertions are skipped on a
kernel built without `CONFIG_ANON_VMA_NAME` (this container; every Android kernel has it), so
the naming is built and shipped but not observed. `zygiskd_host` (133), `common_host` (65),
`module_boundary_host`, `linker_guard_host` pass; `zipRelease` builds for all four ABIs,
+208..256 bytes per ABI, same 4 KiB block count. No device check.

## Process and binary names (2026-12-18)

Third pass after the two above, and the first one a measurement pointed at rather than away
from. Zygisk Detector 1.3.7 prints, under its "Nyazygisk Detected" headline:

```
Zygisk Next 候选进程 PID: 5191（归属未确认）
ReZygisk 候选进程 PID: 5191（归属未确认）
```

One PID, named as a candidate for two projects at once, ownership unconfirmed. `ps -A -o
PID,PPID,NAME` from the same device says what PID 5191 is:

```
 3282     1 zygisk-ptrace64
 5191  3282 zygiskd64
 7725  5191 kzc-oh_my_keymint
12784  5191 kzc-AutoSystemBoost
24140  5191 kzc-playintegrityfork
```

`zygiskd` and `zygisk-ptrace` are Zygisk Next's own binary names, and ReZygisk kept them when it
forked it, which is why one process matches both and why neither can be confirmed. Rule 1 of
this file had been holding those two names for compatibility; a tree search found that nothing
outside this repository reads them - every reader is one of our own scripts (`service.sh`,
`post-fs-data.sh`, `late-load.sh`, `post-mount.sh`, `hotinstall.sh`, `emulated-soft-reboot.sh`,
`diagnostics.sh`, `customize.sh`) or our own code (`zygote_abi.cpp`, `stage.cpp`). A root
manager needs the module id and the module directory, not the name of the monitor.

From v4.7 the installed names are `bin/kzd64`/`kzd32` and `bin/kzmon64`/`kzmon32`, and the name
inside the ZIP is `bin/<abi>/kzd`, because `--add-gnu-debuglink` writes that name into the
shipped binary where `strings` reads it. Everything downstream of a name follows:

| What | Before | After |
|---|---|---|
| Daemon, installed | `bin/zygiskd64` | `bin/kzd64` |
| Monitor, installed | `bin/zygisk-ptrace64` | `bin/kzmon64` |
| Daemon log tag (basename of `argv[0]`) | `zygiskd64` | `kzd64` |
| Injector and monitor log tag | `zygisk-core64` | `kzcore64` |
| Daemon thread names (`/proc/<pid>/task/*/comm`) | `zygiskd-worker`, `zygiskd-crash-guard`, `zygiskd-cfgwatc` | `kzd-worker`, `kzd-crash-guard`, `kzd-cfgwatch` |
| Debuglink in the daemon binary | `zygiskd.debug` | `kzd.debug` |

After the pass, `strings` over every binary in the ZIP matches none of `zygiskd`,
`zygisk-ptrace`, `zygisk-core`, `nyazygisk` or `rezygisk`. Two deliberate exceptions remain in
the scripts, which are not the point of the exercise: the rival-provider globs in
`customize.sh` and `diagnostics.sh` still match `bin/zygiskd*` and `bin/zygisk-ptrace*`, because
that is how a *foreign* provider is spotted, and they now match `bin/kzd[0-9]*` and
`bin/kzmon[0-9]*` as well.

Compatibility. A hot install over v4.6 or earlier has to find and stop a monitor still running
under the old name. `stop_monitor` tries the control socket first, which is unaffected; the
`/proc` scan behind it matches a basename starting with `kzmon` or containing `ptrace`. The
substring is deliberate: the whole old name as a literal would come straight back into the
monitor binary, and `ptrace` is in every build already as the libc symbol the monitor imports.
The WebUI memory card accepts both generations of names for the same reason, which also fixed a
real bug - it had been counting no companions at all since v4.5 renamed them to `kzc-<module>`
while the card still looked for `zygiskd<abi>-<module>`.

What was left alone. The companion `argv[0]` stays `kzc-<module>`, module name included. It does
leak the installed module list to a scan that can read the process list, but only a scan with
root can read it at all, and root can read `/data/adb/modules` directly, so the name tells it
nothing new - while the logs and the WebUI lose whose companion a line belongs to if it goes.
The module id and directory stayed `zygisksu` then; they changed later (see "Own module id").

Not verified here. Whether the two candidate lines disappear has to be read off a phone. What
is verified is that the names are gone from the binaries, that nothing outside this repository
read them, and that the suites below pass.

## Upstream review after v4.4 (2026-12-20)

NyaZygisk `f719d85`..`ecf139e` (2026-12-19) and NeoZygisk through `cc0bbba` (the commits after
`666140e`/#178). Nothing new in ReZygisk.

| Upstream change | Taken | Left out, and why |
|---|---|---|
| NyaZygisk `ecf139e` `obfuscated_string.hpp` + `kSelfLibraryName`: compile-time XOR of `"libzygisk.so"`, decoded into a wiped stack buffer | The idea, already ours, plus a finish pass (below). `OBF()` in `obfstr.hpp` does the same with a `consteval` constructor, a position-dependent keystream and a `Decoded` RAII buffer wiped behind an `asm` barrier against dead-store elimination. | The helper itself duplicates existing infrastructure; shipping it would be a second obfuscator in the same binary. |
| NyaZygisk `ecf139e` config.prop read from `GetTmpPath()` instead of a compile-time `WORK_DIRECTORY` constant, buffer wiped; PLT engine forwarded as an int in the `entry()` config word (`trace.hpp` bits) | - | Already ours: the root ptracer reads config.prop and forwards the result (`7e2459c`), so the injected library never opens the work directory; the work-dir path is kept out of resident memory (`0c3b3fe`) and obfuscated (`config_prop.hpp`); the forwarded config word already carries the engine choice. |
| NyaZygisk `ecf139e` `module.cpp`: `child_zygote_has_conflicting_fd`, shared-propagation tokenising, broadened `/product` + overlay protection | - | Already ours and broader: `zygote_keeps_mount` / `zku_fd_under_trace` (`zygote_unmount.hpp`, host-tested in `zygote_unmount_host`) keep any `shared:` peer, `/product` (bar `/product/bin`), `/my_product`, any `/overlay` path component (not a fixed partition list) and font overlays, and skip Clean for a child zygote whose inherited fd is under a detached trace. Ported earlier from NyaZygisk `463d62b`, `0840a99`, `6db1ec7`, which predate `f719d85`. |
| NeoZygisk `cc0bbba` `module.cpp` fd-target allowlist in `sanitize_fds()` | - | Already ours: `kAllowedFdTargets` / `is_allowed_fd_target` keep framework fds opened after the snapshot (`/dev/null`, trace markers, `framework-res.apk`, aconfig maps). |
| NyaZygisk `zygiskd/*.rs` (monitor, ctl, stage, init bridge, abi) | - | KriZygisk's monitor is C/C++; the behaviour is covered as recorded in the v4.3/v4.4 reviews. A Rust runtime would grow every ABI. |
| NyaZygisk `cleanup.sh` (removes old `nyazygisk` runtime dirs), `uninstall.sh`, `customize.sh`, `sepolicy.rule`, version/branch/README | - | NyaZygisk-namespace housekeeping; KriZygisk's install already migrates `/data/system_de/nyazygisk` to `/data/system_de/kzd` and removes the old directory. |
| NeoZygisk `cc0bbba` `module/build.gradle.kts`, `customize.sh` | - | Upstream version and branding. |

Self-name obfuscation, finish pass. `entry.cpp` already wrapped `clean_linker_trace` /
`spoof_virtual_maps` in `OBF("libzygisk.so")`, but two live anonymize calls still passed the
plain literal — the resident-unmap path in `hook.cpp` and the HyperOS spawner in `zn_api.cpp` —
and three release-level log lines in `hook.cpp` carried the name as a substring. A single
plaintext use is enough to plant `libzygisk.so` in the injected library's `.rodata`, where an
in-process memory or `strings` scan of the library finds it, undoing the obfuscation `entry.cpp`
intended (only `LOGD`/`LOGV` are compiled out in release; `LOGW`/`LOGE` and the runtime
`kz_log_quiet` leave the format strings in the binary). The two calls now use
`OBF("libzygisk.so").c_str()`; the log lines say `self`. Source-level only so far: confirm with
`strings` on the built release `libzygisk.so`. The monitor binary (`kzmon`) keeps the name where
it legitimately resolves and injects the library — an app without root cannot read the monitor's
memory, and the monitor needs the name to find the mapping.

## Unnamed executable anonymous mappings from the hook engines (2026-12-20)

Device evidence (OnePlus 15, CPH2745, Android 17, KriZygisk at `verCode` 774, `anonymous_memory`
on). A scan of the 春秋 Native-Check detector's processes for non-system executable mappings:

    === com.chunqiunativecheck (hosts modules) ===
    4a363000-4c363000 r-xs 02000000 00:01 92928  [anon_shmem:dalvik-jit-code-cache]  ← cover, ART-shaped
    73b8d9e000-73b9007000 r-xp 00000000 00:00 0                                       ← ~2.46 MiB, no name
    73b9023000-73b9024000 r-xp 00000000 00:00 0                                       ← 4 KiB, no name
    75334a6000-75334ca000 r-xp 00000000 00:00 0                                       ← 144 KiB, no name
    === com.chunqiunativecheck_zygote (loads no modules) === clean, none of the above

The memfd cover is a byte-for-byte ART JIT replica (the `[anon_shmem:...]` line matches a clean
OnePlus app), and the app_zygote that loads no modules is clean. What leaks is `r-xp 00:00 0` -
executable anonymous memory with no VMA name, which `Anonymous-mapping shape` already names as the
one two-field test a scanner needs. The cover enumerates loaded images and libzygisk.so; it does
not see the hook engines' own code memory, which is where these come from:

- **ZN stub slab** (`zn_hook.cpp` `allocateSlabLocked`). The RX dispatch page is anonymous and, in
  the common app case where execmem is allowed, stayed nameless; only the restricted-domain memfd
  fallback carried a name. Page size on this device is 4 KiB (the 4 KiB region above is 4 K-aligned
  but not 16 K-aligned), so the 4 KiB leak is exactly this page. Fixed: the anon path now names the
  RX page `dalvik-jit-code-cache` and the adjacent RW slot page `dalvik-jit-data-cache`.
- **Dobby code arenas** (inline-hook trampolines: HyperOS `selinux_android_setcontext` /
  `pthread_setname_np` inline fallback, and ZN-module inline hooks). Dobby's `OSMemory::Allocate`
  maps `MAP_ANONYMOUS` and never names. Fixed in our own code, not the submodule: after a
  successful `DobbyHook`, `*orig` points into the arena, so `name_dobby_trampoline` names that page
  `dalvik-jit-code-cache`. (Dobby is a submodule the build takes from its pinned commit, so a change
  inside it would not ship and the `Hook engines update` workflow would drop it.)

Names reuse `linker_vma` (`NameFor` / `kCodeName` / `kDataName`) - ART's own JIT region names, which
a clean process shows as `[anon:dalvik-*]`. Always on, not gated by `anonymous_memory`: a VMA name
is free and an unnamed executable region is a finding whatever the cover setting.

Not done here:
- **ByteHook** names its trampoline/stack pages `bytehook-plt-trampolines` / `bytehook-stack` -
  `[anon:...]` lines that name the framework outright. ByteHook is the `Nk-Be/bhook` submodule (the
  NyaZygisk author's fork), so the fix is both a fingerprint and a decoupling step: fork bhook into
  `krilikd-factory`, rename the two constants to the `linker_vma` names, repoint `.gitmodules` and
  `hook_deps.py`. Not triggered in the capture above (no ByteHook PLT trampolines present), so
  deferred. Alternative: prefer LSPlt (GOT rewrite, no exec trampolines) over ByteHook for ZN
  `pltHook`.
- The larger nameless regions (144 KiB, 2.46 MiB) are not yet attributed. A Dobby arena is small, so
  2.46 MiB is more likely the detector's own instrumentation than ours. To confirm which of the
  three belong to KriZygisk, run the same non-system-exec scan on an ordinary injected app and on
  one KriZygisk does not inject; a region present only where we inject is ours.
- ByteHook trampolines are RWX and stay RWX; ART is strictly W^X, so RWX anonymous executable memory
  is itself a finding regardless of name. Separate from the naming fix.

Source-level only so far: confirm on device by re-running the scan after flashing a build with this
change and checking the 4 KiB RX stub page now reads `[anon:dalvik-jit-code-cache]`.

## Per-boot module memfd names (2026-12-21)

The deferred item from "Fingerprint divergence" ("Per-boot randomized memfd names: needs the
maps scrub to match by descriptor or dev:inode instead of compiled prefixes"). The module
memfd names were fixed strings compiled into the daemon (`app-code-cache`, `native-code-cache`
in `zkd_misc.h` / `zygiskd.c`). The repository is public, so those strings are themselves a
fork-specific needle a detector reads off the source and scans for in an injected app's
`/proc/<pid>/maps` — the 春秋 Native Check-Eros method (fork-specific scans over anonymous
segment names). With `anonymous_memory` off (the default) the module's `/memfd:app-code-cache
(deleted)` mapping is visible and not scrubbed at all, so the fixed name was exposed as-is.

| Change | Detail |
|---|---|
| Daemon names the module memfds per boot | `set_module_memfd_names` (`zygiskd.c`) builds `"<token>-code-cache"` once at start, token eight base32 chars from `/dev/urandom` (clock+pid mix on failure). The ART `<x>-code-cache` family shape is kept and the two names differ (Zygisk vs ZN), as before. `ZYGISK_MODULE_MEMFD_NAME`/`ZN_MODULE_MEMFD_NAME` are now those globals. The cover memfd stays the literal `jit-cache` (it must match ART's own JIT cache) and `gfxstats-shm` stays (daemon-only, never in an app's maps). |
| Loader scrubs module maps by dev:inode, not name | `spoof_module_maps` takes the `MapIdentity{dev,ino}` list captured in `run_modules_pre` when each module is loaded (the mapping keeps that identity after the descriptor closes and the name turns `(deleted)`), instead of the `/memfd:<name>` / `/.<name>.` path scan. One path now covers both the memfd and the no-`memfd_create` unlinked-file fallback (their fd is the same), so the fallback prefix is no longer a separate needle. The write-bit clear stays scoped to exactly the matched identities (the `spoof_rwx_test` regression). The ZN loader already matched by fd (`spoof_fd_maps`), unchanged. |

Why this is also more correct, not only quieter: identity matching survives a hot install that
leaves an older Zygote's injector resident over a newer daemon (the name mismatch that the
`32d89ac`-style rename trade called out no longer applies to the scrub), and a daemon restart
may pick a new name with no effect on any injector. Nothing matches the name now: the daemon
never tells the loader what it chose, and the crash guard attributes by ELF build id, not path.

Scope and the rule-26 line: tied to the existing `anonymous_memory` scrub and the module load
path; no new switch, no SELinux change, no property writes. The dlopen soname the loader passes
(`kZygiskModuleMemfdName`) and `clean_linker_trace`'s solist name are unchanged — they are the
linker's internal bookkeeping, dropped from the solist for system-loaded modules, and never a
`/proc/maps` string. The compiled-in name is only reachable by `strings` on the binary, which
needs root and is out of this pass (same position Identity takes for the work-directory name).

Verified here: `loader/test/zygiskd_host` (133 cases, incl. the end-to-end daemon with real
companions) builds and passes with the per-boot names; the `e2e` memfd-name assertions check
the `-code-cache` shape instead of a literal. Not verified here (no NDK, no device in this
session): the four-ABI `zipRelease` build, `spoof_rwx_test` (rewritten for the identity list,
NDK-static only), the emulator e2e, the installed-size budget (this adds a little to `zygiskd`
and `libzygisk.so`; refresh `baseline.json` with `KZ_SIZE_ALLOW_GROWTH=1` after the build, the
owner's standing call for hiding), and whether a detector's verdict moves — that is a device
read. HyperOS note: `zn_api.cpp`'s app-specialize scrub now uses the same (Zygote-path) identity
list, which is empty in the hyos_spawner; its ZN modules are already anonymized by fd at load in
the ZN loader, so this is a no-op there, not a regression.

## Updating the hook engines (manual workflow)

Actions → **Hook engines update** compares each submodule (YukiPLT, ByteHook, LSPlt, Dobby,
riscv64-inline-hook) with its upstream branch against the latest GitHub release. With news it moves
the submodule to upstream head, runs the host hook tests, sets the next patch version, writes the
release notes and changelog, builds both ZIPs, pushes to main and starts **Release**. A rewritten
upstream history is reported and not taken. `check_only` shows the table and changes nothing.
Logic: `.github/scripts/hook_deps.py`.

## Bisection switches for the "Nyazygisk Detected" verdict (2026-12-21)

Device state before this change (OnePlus 15, CPH2745, Android 17, v4.8-884). Both 春秋 detectors
still say "Nyazygisk Detected" with each of these taken away in turn: modules (both detectors on
the exclusion list), the ZN layer (`zygisk_only=1`), KernelSU's unmount, `spoof_props`,
`anonymous_memory`, and time since boot. With the KriZygisk module disabled the verdict goes
away. A comparison of the detector's own `/proc/<pid>/smaps` with KriZygisk on and off found no
structural difference: the same set of regions, the same permissions, sizes, `VmFlags` and segment
adjacency for every `.so`, and the same `Anonymous` in `libart`, `libandroid_runtime`, `libc` and
`linker64`. Two count differences (`Private_Clean` on library pages, `FDSize`) were followed up on
the device and turned out to be the detector's own behaviour. What is left is what an excluded app
child still goes through. `debug_bisect=<letters>` in config.prop takes one of those steps away.
The root ptracer reads it at injection and forwards it (`fwd_config.hpp`, bits 5..7), so a reboot
applies it. There is no WebUI switch: this is for diagnosis only.

| Letter | Step taken away | Why it is a candidate |
|---|---|---|
| `F` | `fork_pre` and `sanitize_fds` walk the main thread's `/proc/self/task/<tid>/fd` instead of `/proc/self/fd` (the same table). | The first open of `/proc/self/fd` creates that procfs inode in the child before the app runs any code, so its times date from the fork. NyaZygisk already moved its mountinfo read to the thread entry for this reason. |
| `J` | A leaf app child does not call `RegisterNatives` to put the Zygote natives back (a child zygote always does). | The only write into ART method state in an excluded app. The entries left behind point into the unmapped library and are never reached: a leaf app never calls them. |
| `C` | The linker's `g_module_load_counter`/`g_module_unload_counter` are left as they are. | `dl_iterate_phdr` reports them as `dlpi_adds`/`dlpi_subs`, readable by any app. |
| `N` | Null injection: Zygote gets libzygisk, which drops itself from the linker, hooks only `pthread_attr_setstacksize` in libart and unmaps itself at the first VM thread Zygote's main thread starts. No Zygote, fork or JNI hook, no module: Zygisk is off for the whole boot. | Splits "the injection and its cleanup" from "everything the hooks do". If the verdict stays with `N`, no hook and no app-child step is the cause. |
| ~~`N`~~ | Removed (2026-12-21): on the device it left libzygisk file-mapped in Zygote, so its result did not count, and `P` answers the same question. Bit 8 stays unused; the letter is ignored. | |

`memfd_cover=0` (already in config.prop) is the fourth step in the same test plan. Built here and
checked to compile, with `static_assert`s on the letter parsing.

The monitor also writes what it forwarded to `<work>/fwd_config.status` (`word=0x... bisect=0x...
time=...`, root-only, rewritten at every injection). On the OnePlus 15 neither a logcat dump nor a
`logcat -f` started from `service.d` at boot held a single `kzcore64` line, so the forwarded word
could not be read back from logcat there; the file is the check that does not depend on the ROM's
log policy. The first device run (`debug_bisect=FJC`, `memfd_cover=0`) still showed the verdict in
both detectors, but a procfs-ctime check on a fresh Settings process did not show `F` taking
effect, so that run is not counted until the status file confirms the switches reached Zygote.

Device results (v4.8-887). After a reboot with `debug_bisect=FJC` and `memfd_cover=0` the status
file read `word=0x4b5a00e3 bisect=0xe0`: sentinel, anonymous memory, custom linker, YukiPLT, cover
off, `F`+`J`+`C`. The forwarding code is the same in 886, so the earlier run counts: the verdict
stayed in both detectors with all four steps taken away. With `debug_bisect=N` the status read
`word=0x4b5a0107 bisect=0x100` and the verdict still stayed in both detectors. No hook, no module
and no app-child step is the cause. Other entries showed up in Native Check-Eros with `N` only
(suspicious library injection, LSPHook framework, abnormal process, risk apps). A likely reason:
`N` also leaves system_server without Zygisk, so LSPosed and the app-list hiding in it do not run
for that boot. This was not checked separately.

| Letter | Step taken away | Why it is a candidate |
|---|---|---|
| `P` | Ptrace only: the monitor stops Zygote as usual, loads nothing into it and lets it go. Zygote, system_server and every app run without libzygisk; the daemon, the monitor, init's trace and the module files stay. | Splits what is left after `N`. Verdict stays: the cause is outside Zygote's memory (processes, files, properties, the ptrace itself). Verdict goes: it is in what loading libzygisk leaves in Zygote, which the existing `custom_linker`, `anonymous_memory` and `memfd_cover` switches split further. |

`P` is handled in the root ptracer only (`perform_injection`, Zygote modes `SPAWN` and
`STANDALONE`); the status file is written there, since `entry()` is never called. Built here and
checked to compile.

Device results (v4.8-889). `debug_bisect=P` (status `word=0x4b5a0207 bisect=0x200`): the verdict
went away in both detectors, along with Native Check-Eros' "suspicious library injection" and
"LSPHook" entries. The `N` result above does not count, though. Snapshots of zygote64's
`/proc/<pid>/maps` taken under `P` and under `N` differ in one place: under `N`, Zygote still
had `/data/system_de/kzd/lib64/libzygisk.so` mapped from the file, under its path (r-x 312 KiB,
r-- 8 KiB, rw- 4 KiB, its `[anon:.bss]`, and two 12 KiB gaps), long after its threads had
started. The unloader kept the library mapped instead of unmapping it. `hook_entry_null` never
set `anonymous_memory_enabled`, so nothing anonymized the mapping either, and every app
inherited it. That matches the extra "suspicious library injection" entry seen under `N`, so
the `N` verdict may come from this leftover alone. Which check kept the library mapped (solist
drop vs resident hook state) was not traced. The two snapshots match elsewhere: `Seccomp_filters`
0 in both, the same count of CFI shadow pages, the same thread count and signal masks.

Normal mode again (v4.8-889, no `debug_bisect`, fresh boot). Zygisk Detector gave the verdict in
2 of 3 runs. The run without it read "PID 观测不可用" (PID observation unavailable), the same
line the `P` run showed. Native Check-Eros gave no Nyazygisk entry in either of 2 runs. So the
verdict is intermittent, and in Zygisk Detector it shows up only when its PID observation is
available. The single `P` run is therefore not evidence for Zygisk Detector, and its Native
Check result has to be repeated before it counts. Process snapshots taken while the detectors
ran show that both use an app zygote (`com.chunqiunativecheck_zygote`,
`com.chunqiuzygiskdetector_zygote`; Zygisk Detector also runs `:seal`, `:restart` and
`:activityregular`). The Native Check app zygote's maps, compared with a clean zygote64 (`P`),
differ only by its own libraries, properties and threads: no libzygisk, memfd or anonymous
executable mapping. The Zygisk Detector app zygote has two anonymous r-x mappings (1.6 MiB and
4 KiB) next to its own `base.apk` code; with no `P` snapshot of it there is no telling yet
whether they are its own.

Repeated runs (v4.8-889; each run = both detectors force-stopped, then one check each).
Normal mode, two boots: Zygisk Detector N N 0 0 0 N 0 0, Native Check 0 0 0 N N N 0, so the
verdict came in 7 of 15 checks. `P`, two boots: 0 in all 5 Zygisk Detector and 5 Native Check
runs. One of the `P` Zygisk Detector runs had its PID observation available and still no
verdict. One normal-mode Zygisk Detector run gave the verdict with "PID 观测不可用" shown, so the
verdict does not depend on that observation. With roughly even odds per check in normal mode,
10 clean checks in a row come up by chance about once in a thousand: what the detectors see
comes from libzygisk's own work in Zygote and its children, not from the daemon, the monitor,
the module files, properties or the ptrace stop. Neither detector produced a false positive
under `P`, so every earlier run that still showed the verdict rules out what it switched off,
even as a single run: modules, ZN, KernelSU's unmount, `spoof_props`, anonymous memory, `F`,
`J`, `C`, `memfd_cover`. A run without the verdict proves nothing until it is repeated.
`plt_engine` is not a useful switch for this: the Zygisk hooks in `hook.cpp` (fork, unshare,
strdup, property_get, pthread_attr_setstacksize) go through LSPlt directly, and the engine
setting only reaches ZN and module PLT hooks.

Same-procedure dumps (2026-12-21, v4.8-889). Both detectors started by `monkey` from a fresh boot,
25 s each, then one dump of zygote64 and every detector process: once under `P`, twice in normal
mode. The anonymous r-x mappings in the detector processes (Native Check 2.4 MiB + 144 KiB, Zygisk
Detector 1.6 MiB + 4 KiB, each after a `---p` guard) are there under `P` too, with the same sizes:
they are the detectors' own code, not ours. What does differ, in Zygote and in every detector
process alike: one page fewer of `[anon:bionic_alloc_small_objects]` and no
`property_service_version_prop` property area with libzygisk (libc maps that area only on the
first `__system_property_set`, which reads `ro.property_service.version`, and children inherit the
answer). Nothing in `loader/src` touches either one directly; the cause is not found yet and is not
shown to be what the detectors read. Zygote itself keeps libzygisk mapped under its path and the
`/memfd:gfxstats-shm` view; no app process has either.

## NyaZygisk v2.7.0 and v2.7.1 (`79a5ab4`..`81ffbab`, 2026-12-19/21)

37 commits after `6db1ec7`. Ported now:

| Upstream | KriZygisk |
|---|---|
| `cfaa6a0`, CFI shadow cleared before the self-unmap | Taken. Bionic marks libzygisk's 256 KiB granules unchecked when it loads it, and `clean_linker_trace` restores them after `soinfo_unload` because the hooks still run there; after the final `munmap` they stayed unchecked over address space where nothing is mapped, readable in every app's `[anon:cfi shadow]`. `clear_cfi_shadow_for_unmap` (clean.cpp) now puts each such slot back to invalid right before the `munmap`, skipping a granule another executable mapping shares (fresh `/proc/self/maps` scan) and any slot a real library owns. The slot logic is `linker::CfiClearUnchecked`, unit-tested in `linker/test/runner.cpp`. Paid for in the size budget by dropping `debug_bisect` `N`. |
| `79e96f0`, harmless seccomp trigger | Taken. The signature syscall is `prctl()` with an option no kernel defines (`0x4E5Axxxx`) instead of `exit_group()`, so a syscall the tracer fails to skip returns -EINVAL instead of ending Zygote, and `tracee_skip_syscall` now reports a refused `NT_ARM_SYSTEM_CALL`/`PTRACE_SET_SYSCALL`. Only kernels that keep the ptrace message (before 5.3) run this path. |
| `dc95dae`, fdsan across the fork | Taken: fdsan is quiet in the app child from the fork until `sanitize_fds` is done (`android_fdsan_set_error_level`, weak), so closing a stray descriptor a FILE or `unique_fd` owned can no longer abort the child; the fd directory is opened `O_CLOEXEC`. Not taken: unmapping the gfxstats SHM view right after the exclusion decision. App code never sees it (unmapped in `_post`); only modules' pre hooks do. |
| `2c329fd`, custom linker | Taken: no implicit addend for `GLOB_DAT` on REL ABIs (ARM32), the 40-byte `__ifunc_arg_t` on AArch64, `__riscv_hwprobe` for RISC-V resolvers. |
| `a5b3a5e`, late remote calls | Taken: `inject_after_start` (init bridge, system_server, a rearmed Zygote: processes stopped wherever they were) saves the FP/SIMD register set (`NT_PRFPREG`, `NT_ARM_VFP` on ARM32) and puts it back on every way out, since dlopen and the entry clobber caller-saved vector registers that may be live there; the ARM32 call clears `CPSR.IT` so a thread stopped inside a Thumb IT block does not start the call conditional. The spawn path stops at the entry point and is unchanged. Not taken yet: forwarding unrelated signals while waiting for SIGSTOP/SIGCONT in the seize/attach paths, failing on a refused `PTRACE_DETACH`, dropping the `inode=0` disk fallback. Paid for by shortening five ptracer/socket log lines. |
| `17486b4`, KernelSU driver | Taken in `daemon/root_impl.c`: the `[ksu_driver]` fd, found in `/proc/self/fd` or got through the `reboot` knock, is made `FD_CLOEXEC`, so companions and whatever else kzd execs no longer inherit it (it showed in their `/proc/<pid>/fd`); a failed probe closes the fd only when the knock opened it. `GET_INFO` tries the 16-byte variant code (`0x80104B02`, SukiSU) before the upstream one. The KernelSU and APatch manager checks (kernel answer, prctl, `user_de/0` owner) match the app id, so the manager in another user counts too. Not taken: the same for Magisk's `packages.list` lookup (about 110 bytes in every ABI's kzd; Magisk users with the manager in a second user are rare). Paid for by shortening eight daemon log lines. |

Looked at and left for now:

- `71b2320`: Android 17 `zygote_next` starts native isolated services that never go through
  app_process; upstream keeps KernelSU's `kernel_umount` on when `/system/bin/zygote_next` exists.
  KriZygisk turns it off only when it owns unmounting itself. When kernel-level hiding owns it
  (the OnePlus 15 with SUSFS) `kernel_umount` is on already, so nothing changes there; when
  KriZygisk owns it, KernelSU's own unmount at `setresuid` would run after the Clean-namespace
  re-clone and bring the mount-ID gaps back to every app. Needs its own design.
- `a74c768`/`cfaa6a0`: a `setresgid` hook so isolated and `MOUNT_EXTERNAL_NONE` children (which
  never call `unshare`) get a clean namespace too. Upstream `setns`es into its persistent
  nsdaemon; KriZygisk cleans in place after `unshare`, and doing that from `setresgid` would give
  webview_zygote and app zygotes namespaces of their own, a topology change for all their
  children. Moot while kernel-level hiding owns unmounting.
- `be2bc67` (IFUNC order, I-cache flush), `2763211` (bounded waits), `1ae0869`, `c674720`, the
  rest of `a5b3a5e` (above), and `2afadcf` (system_server late injection only: `getgroups`
  count, libnativehelper fallback, pending exceptions around module callbacks):
  correctness, next in line; each needs room in the size budget (about 30 bytes left on x86_64
  after the ports above).
- `1e1c684`: keeps the inline or PLT chain when its restore is refused, so `hasActiveHooks()`
  stays true and the same unhook can be retried. KriZygisk forgets the chain on purpose
  (`inline_unhook_refused` in `zn_hook_host`): the detour that remains goes through a stub in its
  own mmap'd slab to the relocated original, nothing in libzygisk, so libzygisk can still unmap;
  keeping the chain would keep it mapped in every app for the rest of the process. The retarget
  half (`retargetPltBackendLocked`) has no counterpart here.
- `71b2320`/`64f2b44` hardened LSPlt fork, `700111a` per-boot abstract sockets: larger, recorded
  for a decision (they conflict with the hook-engine update workflow and the socket security
  model respectively).

Second pass (2026-12-22, through `c30d9e3`; bionic and KernelSU-Next read in source), taken for v4.8:

- `33b4ef1`, thread-local destructors only: `__cxa_thread_atexit_impl` in `linker/interpose.cpp`
  passes a null handle (bionic aborts on one it cannot find in its list) and pins the image. The
  `__cxa_atexit`/`__cxa_finalize` half is not needed: crtbegin's `__on_dlclose` runs them.
- `c674720`: cached KernelSU/APatch answers. Upstream stops caching them, which costs a request per
  app start; KriZygisk watches `/data/adb/ksu/.allowlist` and `/data/adb/ap/package_config` instead.
- `22195dc`: a companion that fails its handshake is killed. Not the broker's POLLHUP exit: a
  `SOCK_DGRAM` pair raises none when its peer closes.
- `f2bedbc`: `FD_CLOEXEC` on the companion's control socket. `2d3c961`: longer rearm answer wait.
  `ea1bfdb`: a dead daemon that is not reaped yet. `2afadcf`: pending exceptions around the module
  callbacks of a late system_server start. `3ee3b6e`: the LKM pending mark is flushed first.
- `3e01af9` (through `d647123`, v2.7.2): the daemon answers ZygoteRestart when it is done and
  rescans run one at a time. The `zn_modules_state` write was already under its lock.
- `2951eb8`: RequestCompanionSocket from root and system only; 7 s for a companion's answer. Not
  the ZN `conn_id` tokens: no app domain can connect to the socket (`sepolicy.rule`), and a native
  service that dropped its uid would need them handed over.
- `d84c4e6`: both names of ZN libraries leave the solist. Its `sockcreate` around the HyperOS
  broker is left: no such device here to check it on. `5e05daf`: this tree never had the bug.
- `43d3c01` (`ksu` memfd_file rules): not needed, KernelSU-Next grants them itself (`selinux/rules.c`).
- Left: `a5b3a5e`'s on-disk ELF with another inode (overlayfs reports other inodes than maps; the
  dynamic-symbol fallback would lose `.symtab`-only linker symbols), `2763211`/`d382eca` (before
  `init_agent` stops being experimental), `71b2320` second GOT slot in LSPlt (taken in V6, see the end).

Not applicable: Rust monitor, zn-config and companion internals (`3ee3b6e`, `ea1bfdb`, `2d3c961`,
`9c4c698`, `dbce6fa`, `9046618`, `f2bedbc`), `hide_cmdline` (`a65a04a`), CI and release
(`32ca121`, `2261fd0`, `f7e1f4d`), upstream scripts and WebUI (`43d3c01`, `81ffbab`), `4edd9bd`
(KriZygisk uses an inotify watcher).

## Upstream review of 2026-12-24

NyaZygisk through `f574b75`, YukiZygisk through `bc3c142`, YukiSU through `0b9331e`, ZNNext through
`8165b5e`; NeoZygisk and ReZygisk have nothing new.

- NyaZygisk `81c4b9b`, taken as an idea: no `thread_local` in libzygisk. Below API 29 it is emulated,
  and the pthread key it creates keeps a destructor inside libzygisk after libzygisk has unmapped
  itself. KriZygisk had two such variables, both in `injector/quiesce.cpp`; the target of a patch is
  now a plain variable with its owner thread (`own_target`), under zn_hook's inline lock as before.
  `loader/test/quiesce_host/run.sh` fails when one comes back.
- NyaZygisk `02bd02a` (WebUI) and its README commits: not applicable, KriZygisk has its own WebUI.
- YukiZygisk: `4421b6b` (`/proc/self/io` counters) and `bc3c142` (`QuiescePeers`) live in its own
  kernel module and native resolver; `99f5385`, `add110a`, `a8c1cf1`, `2a2b59a` are its kernel side.
  `e2fd187`: fdsan across the fork is in since v4.8; the GrapheneOS layouts are followed by
  `framework-sigs.yml`. `829dac9`: 16 KB pages are checked by `module/test/elf_pages`; Android 18's
  four Zygotes wait for a device or a published image.
- YukiSU: its manager, ksud and kernel, and the same YukiZygisk commits. ZNNext: dependency bumps.

Second pass (2026-12-24, through `d1ecf28`; ZNNext through `c6d4fcf`: dependency bumps only):

- `d1ecf28`: a left-over `/data/adb/apd` is not taken for a second root solution. KriZygisk only ever
  asked the `apd` on PATH; the fixed path is now asked as well, but only when APatch started the
  chain, and several root solutions at once are named in the log.
- `2a8bf8a` (13 WebUI languages): the idea, with files and texts of its own. The page keeps Russian and
  English inside, so nothing waits for a request; one other language is one local script. CI checks
  every key, placeholder and length, and the page is laid out in all 15 at two widths.
- `9439b25` (hook dependencies): rv64hook `aabeea0` (no change in the binaries) and YukiPLT `8cec3e9`
  (built without C++ exceptions, libzygisk.so 3.7 KB smaller on arm64). LSPlt stays at JingMatrix
  `a89012e`: the fork's rewrite is two days old and has no field time.

### Own module id

Up to v4.8 the module id was `zygisksu`, on the assumption that managers and modules need it. Reading
the public sources (24.12.2026) shows who really looks at it:

- Nobody needs it. KernelSU, KernelSU-Next, APatch and Magisk treat all ids alike; no code reference in
  PlayIntegrityFork, HMA-OSS, Vector, TEESimulator, Tricky Addon, Zygisk Assistant, zygisk-detach,
  NoMount, TrickyStore, susfs4ksu-module or MMRL. ReSukiSU uses it for a label on its home screen.
- It misleads. BRENE lists installed modules by id and marks `zygisksu` as "Zygisk Next, NeoZygisk,
  NyaZygisk"; it reads neither name nor author. Integrity-Box says "ZygiskNext is installed", and the
  installers of MeowZygisk and BreZygisk remove or switch off `zygisksu`.
- Two managers rely on a list of ids that has `zygisksu` and not `krizygisk`: the Zygisk built into
  SukiSU Ultra (`/data/adb/ksu/.builtin_zygisk`) and into FolkPatch (`/data/adb/ap/zygisk.json`) step
  aside only for ids on it. The installer stops while either is on, and the boot guard sits the boot
  out if one is switched on later.

- FinaSU has such a list too (`userspace/ksud/src/zygisk.rs`, `is_provider`; read at `b044a462`,
  2026-12-29), and there it also decides whether Zygisk modules get their WebUI and action. It compares
  directory names only, so KriZygisk puts an empty directory with a listed name next to itself
  (`finasu_mark` in `bootlib.sh`): no `module.prop`, `disable` and `remove` linked to KriZygisk's own.
  It exists only under FinaSU and only in a boot that runs KriZygisk. When FinaSU lists `krizygisk`
  itself, the mark can go.

What the change costs: another `zygisksu` module is no longer replaced in place but has to be removed
first, like any other Zygisk. An earlier KriZygisk is moved over by the installer. Its settings live
in the work directory and stay; its `uninstall.sh`, which would wipe them, is taken out; the module is
marked `remove` and `disable`, and the root manager deletes it at the next boot before any module
script runs. If the removal is cancelled by hand, the old version stands down next to the new one and
is switched off; the verdict it writes into the shared `boot.state` is not taken for the new one's
(`owner=krizygisk`, `bootlib.sh`). A userspace restart instead of a reboot leaves the old monitor alive
with its files gone, or moved to ksud's trash by an earlier hot update: the first post-fs-data stage
under the new id ends whatever monitor holds the control socket and is not its own (`stage.cpp`,
`stop_monitor_of_other_files`). An install repeated before the reboot first takes the marks of the one
before it back, so a stop leaves the earlier version running. `uninstall.sh` keeps the settings while an
earlier KriZygisk stays installed. Tests: `module/test/providers/run.sh`,
`module/test/diagnostics/run.sh`, scenarios `old-id` and `old-id-trash` of
`loader/test/ptracer_host/run.sh`, and on Android in the emulator an update from the last release
under the old id (`tools/test_modules/e2e.sh`, `KZ_PREV_ZIP`).

## Upstream review of 2026-12-26

Two commits on the direct parent (the provenance table above) since the 2026-12-24 pass,
`d1ecf28..2c369a0`; both are covered here. The other forks are not re-checked in this pass.

- `e4198c0` "restore system_server access on late load" (#115), the bridge half taken for
  v4.9.2. Upstream staged its whole work directory and every library root-only (directory
  `0700`, libraries `0600 root:root`), which broke a late-injected `system_server`: it
  dlopens `libzygisk.so` by path in its own `uid 1000` context, a DAC read no SELinux rule
  relaxes. The commit opens the directory for traversal (`0710 root:system`) and
  `libzygisk.so` to `0640 root:system`, and keeps the init bridge and the config root-only.
  KriZygisk already had that readable half and more: the work directory is `0550 system:system`
  and `libzygisk.so` `0644 system:system`, so `system_server` has always been able to open it
  (`create_sys_perm` and `install_lib` in `loader/src/ptracer/stage.cpp`). The half KriZygisk
  had not done was keeping the bridge root-only — `libsys_bridge.so` was staged
  `0644 system:system`, the same as `libzygisk.so`. It is now `0600 root:root`: `install_lib`
  takes the mode and owner, `libzygisk.so` keeps the `system:system` default, and the bridge
  is dlopened only inside init (PID 1, root) on the opt-in `init_agent` path, so no system or
  app context has any reason to read it. DAC only — the `system_file` SELinux label is
  unchanged — and `init_agent` is off by default, so the library is never loaded on a default
  build and only its on-disk permissions tighten.
- `2c369a0` "support isolated vendor HAL injection via `system_lib_file` and shared
  namespace", left out. It widens the opt-in ZN_OTHER path to inject isolated vendor-HAL
  processes: it relabels the staged `libzygisk.so`, `zn_libs/*.so` and the memfd fallbacks to
  `u:object_r:system_lib_file:s0` (with a `system_file` fallback) so vendor-HAL SELinux domains
  accept the library FD, and retries `android_dlopen_ext` in a shared non-isolated namespace
  cloned through `__loader_android_create_namespace` when the target's default namespace is
  isolated (`ptracer.cpp` +115, `stage.rs` +84, `zygiskd.rs`, `constants.rs`). KriZygisk keeps
  ZN_OTHER narrow and does not broaden the SELinux surface of the work directory (rule 26:
  nothing that costs the device's own security, no blanket relabel to a type vendor domains can
  map). The DAC-only bridge hardening above is the part that is a clear win without the
  vendor-HAL reach or the relabel.

## Upstream follow-up of 2026-12-26 (loader inode fix)

Further commits on the direct parent after `2c369a0`, build tags #338 and #339: `87a53ec`,
`0b23c50` (#338) and `5db2aef` (#339). One is taken.

- `0b23c50` "parse /proc/maps inodes as 64-bit unsigned integers" (#338), **ported** for v4.9.3.
  Both maps parsers read the inode field into a plain `unsigned long` with `%lu`, which is 32-bit
  on the 32-bit ABIs (armeabi-v7a, x86): a large inode was truncated or mis-parsed there. The
  field is now read into a fixed-width `uint64_t` with `%" SCNu64 "` and cast to `ino_t` at use.
  Applied to both parsers — `parseMapsPath` in `loader/src/common/elf_util.cpp` and
  `MapInfo::Scan` in `loader/src/ptracer/utils.cpp`; in `utils.cpp` the address/offset fields
  also move from the printf macro `PRIxPTR` to the scanf macro `SCNxPTR` (the correct family for
  `sscanf`), matching the parent. No behaviour change on the 64-bit ABIs, where the field was
  already wide enough. Verified: `loader/test/elf_pages_host/run.sh` (plain build passes) and
  `loader/test/ptracer_host/run.sh` (122 checks pass).
- `5db2aef` "fix expected unmount sort order in bind-mount preservation test" (#339), and its
  parent `87a53ec` "preserve zygote-mapped bind mounts in Clean namespace", left out. Both live
  in the parent's Rust daemon (`zygiskd/src/mount.rs`); KriZygisk has no Rust and no such
  preservation unit test — its unmount path is C++ (`loader/src/injector/unmount.cpp`,
  `clean.cpp`) and sorts collected traces by mount id descending, not by a lexicographic path
  order, so the parent's test-ordering fix has no counterpart here.

## Upstream follow-up of 2026-12-30 (heap residue, teardown, timed grants)

Commits on the direct parent after `5db2aef`, up to `522fa82` (its CI build #345). Taken for v4.9.7:

- `522fa82` "eliminate cross-fork CFI COW pages, heap leaks, and ART boot-image writes" (#117), in part.
  - Heap residue, **ported** in another form. `hygiene.cpp` wipes only the blocks that libzygisk's own
    objects free; the buffer `fopen` allocates and the blocks `getline` outgrows are freed inside libc.
    The parent gives stdio a stack buffer through `setvbuf`. Here `line_reader.hpp` reads without
    stdio, into a wiped stack buffer and a line block of our own. Used by `parseMapsPath` (every maps
    scan in Zygote), both mountinfo parsers, the CFI shadow, module and self scans in `clean.cpp`, and
    `config_prop::scan`. LSPlt's `MapInfo::Scan` is no longer called from the injector.
  - Teardown apart from "munmap is safe", **ported**: `HookContext::teardown`. A failed
    `RegisterNatives` on the way back cleared `should_unmap`, and with it skipped the PLT restore and
    the maps cleanup. Leaf apps and system_server now run it and stay mapped, with `g_hook` kept because
    the natives still point here. A child zygote still forks through those natives and is left alone.
  - CFI shadow pages: nothing to take. The slots are already cleared right before the `munmap`, only
    where bionic made the page readable, and module slots are undone per image.
  - The `.text` detour of `libandroid_runtime.so` instead of `RegisterNatives` (arm64), **left out**. It
    replaces executable pages of Zygote with an anonymous copy; a mistake there is a boot loop, and it
    is hours old. `debug_bisect` J (no `RegisterNatives` in the child) changed no detector verdict in
    our device runs, and stock Zygote writes the same ArtMethod entries at startup.
  - Self-unmap of non-resident ZN_OTHER processes, left out: the path is opt-in here (`zn_services`),
    and processes with no planned module are never injected.
- `53db836`, Magisk's timed policies, **ported**: `policies.until` is read and compared with the clock
  on every request, and an answer that rests on a timed grant is not put into the shared cache, so no
  timer is needed. The rest of the commit (multiuser modes) is left out.
- The inode in `anonymize_by_identity` was the one `0b23c50` missed here: it is 64-bit now too.

Left out: `230a745` (`exclude_unmount=0` overriding the root manager's list; here the switch only
adds), `091bb65` (KernelSU UAPI v7 snapshot; forks may use those ioctl numbers for something else, and
the daemon asks the kernel live), `38a9b5c` (companion hash check; the installer verifies hashes, and an
update applies at reboot), `98da38d` and `b9e6b8b` (its Rust daemon's build).

`154b8e2` (CI build #346, the follow-up to #117): nothing to take. It moves the failed-`munmap` check of
the ZN_OTHER self-unmap to the branch that runs, and keeps `g_hook` while `libandroid_runtime.so`'s
`.text` is still detoured into it; KriZygisk has neither the self-unmap nor the detour, and keeps
`g_hook` for its own case (`natives_stuck`). The rest renames variables and wipes the detour's fields.

## Upstream follow-up of 2026-12-31 (V5: hook engines, fdsan)

- **YukiPLT** `8cec3e9` -> `a6930d1`, "add permissive multi-slot symbol hook and atomic rebind APIs"
  (Original commit: Rouyashiki/YukiPLT@a6930d1 by Anan). `zn_hook.cpp` uses both: `yukiplt_c_hook_symbol` takes the
  JUMP_SLOT, GLOB_DAT and ABSOLUTE slots of a symbol at once, with LSPlt as the fallback (the strict
  one-slot calls are gone: kept beside the new one they cost about 30 KB), `yukiplt_c_rebind` moves a live hook and keeps the handle's real original.
- **ByteHook** (Nk-Be/bhook) `025976e` -> `82387ec`: dlclose is watched in builds without ShadowHook,
  the order of static constructors is guarded.
- **fdsan**, the idea of ReZygisk `bd3bb77` (AGPL-3.0: no code taken): bionic's `fork()` switches fdsan off in
  the child. The level was read after our fork, so "off" was what got restored. It is read before it now.
- ZNNext `57798b6` (descriptor leaks in its module host): nothing to take, it is about its own host code.

Read up to the same day, nothing more to take:

- YukiZygisk `6e2772f` and YukiSU `3b01487`: the kernel commits concern their own LKM. `6a19584` (multi-slot
  PLT hooks, chaining, atomic rebind) is what YukiPLT `a6930d1` brings here; chains were in already.
- ReZygisk `9c6b5cf`: GrapheneOS 17 QPR2 layouts (`cd78630`) are in; the status buffer (`cafb72f`), the status
  update on STOPPING (`75d27a7`) and the module index on removal (`9c6b5cf`) are faults of its own code, not here.
- ZNNext `cbcc64c`: it has a Zygisk of its own now (`7ac6680`). The installer already names `zygisknextsu`
  among the modules that must not run next to KriZygisk.
- NyaZygisk `154b8e2`, NeoZygisk `cc0bbba`: no newer commits.

## The KRILIKD stack row (2027-01-02, after V5)

The Action status names the enabled neighbours of the stack (KRILIKD-KERNEL, KriSUSFS, KRINTEGRITY, ASB) and
known conflicts. `module/src/krilikd_stack.sh` is a copy of KRILIKD-KERNEL `docs/stack`; without neighbours
there is no row. The installed module is 3,596 bytes larger per ABI (one 4 KiB block), accepted by the owner.

## V6: hook engines (2027-01-02)

Checked against their upstreams: YukiPLT `a6930d1`, LSPlt `a89012e`, Dobby `c1da031` and rv64hook
`aabeea0` are the newest commits. ByteHook stays at `82387ec`: the newer code of its main branch
wants ShadowHook and a shared library by default, and KriZygisk links it statically without either.

- **LSPlt, every slot is restored.** `RestoreFunction()` stopped after the first slot of a mapping and
  dropped the request. `loader/src/external/lsplt_restore.cmake` changes that loop at configure time;
  the submodule stays as it is, and a changed upstream stops the build. Test: `restore_every_slot/lsplt`.
  Original commit: HSSkyBoy/LSPlt@4086933 by NkBe
- **ByteHook without a match.** It returns a stub even when it found nothing, so `installPltBackend` reads
  the slots and falls back to LSPlt. NyaZygisk `e732d05` (NkBe) solves the same with a callback context.
  Test: `bytehook_nomatch/standin`.
- Looked at and not taken: HSSkyBoy/Dobby `a4b512b` (on ARM its gain is the switched-off error log only).
- Dobby is built with `LOGGING_DISABLE` in release builds: libzygisk is 1.4 to 2.5 KB smaller on the
  ABIs that have it. The installed module still grows by 3.3 to 5.7 KB per ABI (the LSPosed rows, the
  KRILIKD kernel rows and the system_server report), accepted by the owner.

## V6: fewer counted reads in app processes (2027-01-02)

Own work, no upstream commit. Every `read()`, `pread()` and every read of a `/proc` file raises
`syscr`/`rchar` in `/proc/self/io`; `recv()`, `send()`, `recvmsg()` and page faults of a mapping do not
(measured on a 6.18 host kernel, not on the phone's). Three places made such reads in each app:

- **`zkd_xread`** read daemon replies with `read()`: 1 + 3N reads for the module list of N modules,
  13 with four, plus one per companion answer. It uses `recv()` now, like `zkd_xwrite` uses `send()`,
  and falls back to `read()` on `ENOTSOCK` (pipes, files). `count == 0` returns 0 at once: `recv()`
  with length 0 waits on an empty socket where `read()` returned. Tests: `common_host`
  `xread_not_counted` (syscr +13 before, +0 now) and `xread_zero_len`.
- **`Image::Load`** read the ELF header and the program headers with two `pread()` calls. One `pread()`
  of up to 4 KiB now covers both when the table lies there; otherwise, and for a short file, the
  reads stay as before. No `mmap` of the headers, so nothing can touch a page past the end of the file.
  The `anonymous_memory` path still `pread`s the segments. Test: `linker_tls_host` (2 reads before,
  1 now; a file shorter than the ELF header and one whose table lies past its end are refused).
- **CFI shadow.** `cfi_rewrite` remembered the shadow range only in the child, so each app read the
  whole `/proc/self/maps` once more to find it when it registered a module. `fork_pre` calls
  `prime_cfi_shadow()` in Zygote before its fork, once; a child inherits the range. A range it does not cover still scans again, and a Zygote
  without a shadow at that point leaves the child to find it as before. Test: `cfi_cache_host`
  (the CFI part of `clean.cpp` against a maps file, plus the `fork_pre` wiring).

Ordinary and isolated apps lose these reads alike, so this lowers the count for every app but does
not by itself clear a detector that compares ordinary with isolated processes. Not tried on a phone.
The other scans for the shadow stay: `backup_cfi_shadow`/`restore_cfi_shadow` around an unloaded
`soinfo`, and the two of `clear_cfi_shadow_for_unmap` when libzygisk unmaps itself. Left out: a
`PROCMAP_QUERY` version of those (it needs the same result as the scan on every case and a fallback;
not now), and `mmap` of the ELF headers.
