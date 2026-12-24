# Android 17, FD contract and runtime cost: evidence ledger

Status words used here: **host_tested** (runs in a host test against the real source),
**static** (checked from the built ELF/ZIP or source), **emulator_tested** (passed in CI on an
Android emulator, not a phone), **device_unverified** (needs a phone and
was not run), **not_measured**, **unsupported_with_reason**. Nothing below claims a physical
OnePlus / ColorOS 17 / KernelSU run. `targetSdk/compileSdk 37` is build configuration, not
evidence of runtime support.

## 1. Android 17 support matrix

Goal: KriZygisk aims to be ahead of Zygisk Next on Android 17 support. The rows below say what
is proven and how; nothing here compares against a measured Zygisk Next run.

| Platform / variant | Process class | ABI | Backend / path | Result | Evidence |
|---|---|---|---|---|---|
| AOSP 16, 16 QPR1 | app, system_server | all | JNI entries `u`, `l` | signature + argument order match | host_tested (`loader/test/jni_sigs_host`, Zygote.java at android-16.0.0_r1 / android16-qpr1-release) |
| AOSP 16 QPR2, 17.0.0_r1, 17 | app (forkAndSpecialize) | all | JNI entry `c` (was shadowed by `samsung_b`) | fixed: `is_top_app` is isTopApp, not useFifoUi | host_tested (fails before, passes after) |
| AOSP 17 QPR2 | app, specialize | all | `c_qpr2` (cgroupUid) | match | host_tested |
| GrapheneOS 17 | app, specialize | all | `grapheneos_17` (extraLongArgs) | match | host_tested |
| OneUI 8.5 | app | all | `samsung_b`, chosen by `ro.build.version.oneui` | unchanged behaviour; Samsung source not available | static (no platform source) |
| ColorOS / OxygenOS 17 (OnePlus 15) | all | arm64 | AOSP entries | presumed AOSP signatures | device_unverified |
| Any 16 KB page kernel | all | arm64-v8a, x86_64 | libzygisk.so, zygisk-ptrace now 16 KB aligned (zygiskd already was) | loadable by ELF layout | static (`module/test/elf_pages/check.py`, in CI); device_unverified |
| 16 KB page kernel | loader | all | load-base lookup (`findLibraryBaseInMaps`) | page-size aware | host_tested with 4 KB / 16 KB page size (`loader/test/elf_pages_host`) |
| BTI (Pixel 8+ class) | ZN inline hooks (Dobby) | arm64 | Dobby's entry patch and its relocated stub both jump with `br x17`; neither target begins with a BTI landing pad | works because `write_code` (`loader/src/injector/quiesce.cpp`) gives the patched pages back their r/w/x from `/proc/self/maps`, which carries no `PROT_BTI`, so they are no longer guarded (the stubs live in Dobby's own unguarded mapping). Residual edge: when the patch ends exactly on a page boundary, the jump back (`origin + size`) lands on the next, still guarded page and an instruction there that is not a landing pad faults (SIGILL); about 1 in 1024 hooks on 4 KB pages, 1 in 4096 on 16 KB, and only in BTI-built code. ZN's own tail-jump stubs start with `bti jc` | static (source: Dobby `trampoline_arm64.cc`, `codegen-arm64.cc`, `InstructionRelocationARM64.cc`; ZN `zn_hook.cpp`); device_unverified (`tools/bti_probe`); trampolines not changed |
| Emulator, Android 9/11/13/14/15/16 (API 28, 30, 33, 34, 35, 36; 28 and 36 experimental) | app, Zygote | x86_64 | ptrace monitor (init traced), Magisk 31.1 live root with its own Zygisk off; Zygote injection returned cleanly; Zygisk API (flags, companion, exemptFd, JNI, PLT, unload) and ZN API (inline, PLT) via `tools/test_modules`; Magisk DenyList flag; `exclude_apps` | all 17 checks pass on every API | emulator_tested: CI run 47881530366 at `bd4d843` (2026-12-07), job "Emulator e2e (API n)" (`tools/test_modules/e2e.sh`); script logic also host_tested against a fake adb. Earlier runs found and fixed: Magisk's Zygisk on by default on emulators, the rearm double injection (`bd4d843`). Android 9 logs "no matching signature for nativeSpecializeAppProcess" (app-zygote/USAP specialize path left unhooked, fail-closed); the forkAndSpecialize path the checks use is hooked |
| Emulator, Android 17 (API 37.0, google_apis, 4 KB pages) | app, Zygote | x86_64 | JNI row `c`, Magisk 31.1 live root (its avd_setup.sh says "24 - 36" in a comment but does not check), all e2e checks incl. "every Zygote JNI entry point matched a table row" | all 25 checks pass | emulator_tested: CI run 48078187706 at `e4a5ad4`, job "Emulator e2e (API 37.0)" (experimental) |
| Emulator, Android 17 QPR2 (API 37.2, google_apis_ps16k, 16 KB pages) | app, Zygote | x86_64 | JNI row `c_qpr2`; ZN test module is 4 KB-aligned, loaded in the linker's page-size compat mode | found a bootloop: DobbyHook (it makes the target page r-x first) and the code patch (`quiesce.cpp` `write_code`) left the module's shared code+data page r-x, the next `pltHook` backup store faulted (SIGSEGV in the injector entry), the ZN memfd stayed open and Zygote aborted at the system_server fork ("Not allowlisted (5): /memfd:native-ext"). Fixed: `write_code` and `ScopedTarget` give each page its own r/w/x back | host_tested (`loader/test/quiesce_host`: shared rwx page, patch across rwx and r-x, Dobby's r-x step inside the scope; fail before, pass after); emulator before the fix: CI runs 48078187706 and 48084532137 (write_code alone was not enough) |
| Emulator, Android 17 QPR2 (API 37.2, 16 KB pages) | ZN companion (zygiskd child) | x86_64 | the companion's `android_dlopen_ext` of the 4 KB-aligned ZN test module | bionic refused it ("program alignment (4096) cannot be smaller than system page size (16384)") because only ART turns the linker's 16 KB app compat on, for apps. Fixed: `ns_dlopen` (`loader/src/daemon/companion.c`) calls `zd_16kb_appcompat(sysconf(_SC_PAGESIZE))`, which calls the linker's exported `__loader_android_set_16kb_appcompat_mode(true)` (looked up with dlsym; in `linker.generic.map` since android16-release) only when the page size is 16 KB; the linker uses it only for a library aligned below the page size. 4 KB pages: no call | host_tested (`loader/test/zygiskd_host` `companion_tests::appcompat_16kb_…`: linker without the call, 4 KB, 64 KB, sysconf failure, 16 KB; fails when the page-size check is dropped); emulator before the fix: CI run 48088669905 (every other check passed); emulator after: the CI run of the commit that adds it |
| Emulator images 37.1, 37.2 (16 KB only) | Zygote natives | x86_64 | framework.jar of `x86_64-ps16k-37.1_r09.zip`, `x86_64-ps16k-37.2_r07.zip` | 37.1 = row `c`, 37.2 = row `c_qpr2`; rows `emu-37.1-…`, `emu-37.2-…` added to platforms.txt | static: Framework signatures run 48079031168 (the reader's Python 3.14 fix and the ps16k directory fix made it read every image) |

Unknown signature: every Zygote entry point that resolves no table variant is logged
(`hook.cpp`, "no matching signature"), that process class is left unhooked (no partial patch).
The solist/linker fallbacks (`solist_head` rename in 16 QPR2+, `.llvm` suffix reuse, Android
17 list order) are documented risks; a miss leaves libzygisk.so in the linker list (fail-closed
for function, detectable trace). Not changed in this iteration.

## 2. FD ownership (KriZygisk's own descriptors)

| FD | Creator | Owner | Passed | Closed | CLOEXEC |
|---|---|---|---|---|---|
| request socket (loader) | `zkd_connect` | calling `zkd_*` | - | end of call | atomic |
| daemon listener `cp*.sock` | `unix_listener_from_path` | daemon lifetime | - | never | **atomic (was none)** |
| controller datagram socket | `unix_datagram_sendto` | call | - | end of call | **atomic (was none)** |
| mount-ns helper pipe | `MountNamespaceManager` | parent / forked child | - | after sync | **atomic (was none)** |
| module memfd | `create_library_fd` (MFD_CLOEXEC) | module snapshot | to clients, companions | last snapshot drop | atomic |
| ZN plan memfd | per request | daemon, then loader `UniqueFd` | daemon to loader | end of load | atomic |
| ZN broker DGRAM pair | loader `socketpair(...CLOEXEC)` | broker thread | loader to daemon | supersede / error | atomic; fork-inherited by design |
| fds received by the daemon (`recv_fd_cloexec`) | kernel | caller | - | returned or closed on **every** path (zero-byte datagram leaked before) | atomic (MSG_CMSG_CLOEXEC) |
| inotify, eventfd, cancel pipe | daemon | threads | - | thread exit | atomic |
| mount-ns fd, shared memory | daemon | cache / static | to zygote | cache reset / never | atomic |

Fixed and tested (`zygiskd/hosttest` fdpass_tests, `loader/test/common_host`): zero-byte
datagram leak, CLOEXEC on daemon-created sockets and pipes, unbounded ZN plan count and
parsing after a short fd payload. Open (device_unverified): KSU driver fd found by scan is
non-CLOEXEC; `sanitize_fds` may close liblog's logd socket without `__android_log_close()`;
passfd in companions sets CLOEXEC non-atomically; a ZN broker thread whose peers are gone is
not woken until the same library registers again.

## 3. ZN API v4 targets

Supported: Zygote (`name=zygote*`, `name=app_process*`, `path=/system/bin/app_process*`) and
HyperOS `hyos_spawner`. **unsupported_with_reason**: native services, init daemons and
`name=system_server`. They are now marked unsupported in the module description and logged.
Reasons from the code: `sepolicy.rule` grants the socket/memfd rules only to zygote and
system_server; the crash guard and crash-loop breaker attribute only those; the exec gate
watches only app_process and hyos_spawner. A narrow opt-in (ptrace-init mode, `path=` only,
non-critical services, own breaker) is possible later but not attempted.

## 4. Idle and event storms

- Config watcher: one `config.prop` save cost 1882 wakeups (debounce timeout truncated to 0 ms
  and spinning); now 3 to 4. Coalescing unchanged (one reconcile per burst, 1 s cap).
  host_tested (`debounce_wait_does_not_spin`).
- No periodic wakeup in the daemon or the gate-mode monitor (audit of every loop, sleep and
  poll). ptrace-init mode (no exec gate) traces init for the whole uptime: about 3 monitor
  wakeups per service start, event driven.
- Crash guard has no debounce: 32 tombstones written back to back caused 18 directory scans
  (each new tombstone is read once). Next step, not changed.

## 5. Per-process cost (static ledger, arm64-v8a release libzygisk.so)

| | before (f462c48) | after |
|---|---|---|
| file bytes | 399352 | 399912 (+560: variant choice code and two 25-entry bool arrays) |
| written writable sections (.data.rel.ro, .data, .got, .got.plt, .init/.fini_array, .dynamic) | 5096 | 5096 |
| .bss | 13120 | 13120 |
| .relro_padding (NOBITS, never written; pads RELRO to the page boundary) | 504 | 4040 |
| relocations (relative / symbolic / PLT) | 369 / 7 / 144 | unchanged |
| .init_array | 72 bytes (9 constructors) | unchanged |
| PT_LOAD p_align | 0x1000 | 0x4000 |

The signature table (jni_sigs.hpp) is evaluated at compile time only; a first version that
kept it in libzygisk.so cost +6 KB and about 100 extra pointers per ABI and was replaced.
zygiskd (one process): +1.6 to +1.9 KB per ABI (fd receive fix, CLOEXEC, ZN target report).

Dirty pages, PSS/USS per app, launch latency P50/P95/P99: **not_measured** (needs the phone,
protocol below). No per-process optimisation was accepted without such a measurement.

## 6. Owner-run protocol (Android 17 / OnePlus 15)

Keep the previous module ZIP to roll back. Nothing here installs, reboots or switches providers
by itself; the owner does each step.

1. Identity: `getprop ro.build.version.release`, `ro.build.version.sdk`, `ro.build.version.incremental`
   (class only), `getconf PAGE_SIZE`, `getprop ro.product.cpu.abi`, `cat /data/adb/modules/krizygisk/module.prop | grep version`.
   Do not share serial, IMEI, accounts or network identifiers.
2. After install and reboot: Action shows Monitor running, Zygote 64/32 injected. Open one
   regular app, one excluded app, an isolated-process app (e.g. a browser renderer); check
   `modules.status` and the WebUI.
3. Three cold boots: record `boot_progress_enable_screen` (`logcat -b events -d`), Safe mode not
   entered, `diagnostics.sh status` result line.
4. Memory: `cat /proc/$(pidof zygiskd64)/smaps_rollup` and, for a test app,
   `/proc/<pid>/smaps_rollup` before/after enabling KriZygisk (Pss, Private_Dirty, Shared_Dirty
   kept separate).
5. Launch latency: 30 to 50 runs of `am start -S -W -n <test app activity>`, keep the raw
   TotalTime values; report median, P95, P99 and spread, not the best run. `docs/perf/kz_measure.sh` covers Settings.
6. Idle: `ls /proc/$(pidof zygiskd64)/fd | wc -l` and `/proc/<pid>/status` Threads before and
   after a burst of 30 launches, and again after 10 minutes idle (must return to the same).
7. Stop and roll back on: a bootloop (the boot guard enters Safe mode after repeated
   incomplete boots), repeated Zygote crashes, missing modules, or an app with the wrong
   namespace. Flash the previous ZIP from the root manager or remove the module directory from
   recovery.

## 7. Competitor matrices

Functional and runtime comparisons with YukiZygisk, NyaZygisk, ReZygisk, NeoZygisk, OnyxZygisk,
BreZygisk and Zygisk Next were **not audited in this iteration** (no pinned competitor SHA was
fetched); every competitor cell is `unknown`, runtime cells `not_measured`. Zygisk Next's core is
closed: `not_auditable`. No claim of superiority is made.
