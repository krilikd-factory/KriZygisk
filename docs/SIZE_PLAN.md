# KriZygisk: plan to ~600 → ~500 KB installed (arm64)

Today (v2.8, arm64, installed bytes): libzygisk.so 333 K · zygiskd 228 K · zygisk-ptrace 88 K ·
webroot 103 K · scripts + module.prop + sepolicy 27 K = **≈780 K**. Rule for every step: no feature
removed, behaviour identical, measured before/after, host tests green, then a device check.

## Stage 1 — low risk (target ≈ 670 K, −110 K)
| Step | Where | Est. | Risk / note |
|---|---|---|---|
| Frame pointers instead of `.eh_frame` unwind tables (`-fno-omit-frame-pointer`, `-fno-asynchronous-unwind-tables`), crash identity stays the BuildId | libzygisk, ptrace | −30…35 K | Android's unwinder falls back to frame pointers on arm64; verify a tombstone still shows our frames |
| One binary for monitor + daemon roles (argv[0] dispatch), shared runtime | ptrace + zygiskd | −30…45 K | after the daemon is C (stage 2) the gain grows |
| Trim libc++ in libzygisk: deque/map/unordered_map/sort → fixed arrays and small vectors | libzygisk | −15…20 K | mechanical, host-tested (zn_hook_host, common_host) |
| WebUI: drop dead CSS/JS paths, shorter class names in the release squeeze, 4 languages kept | webroot | −15…25 K | covered by the 433 WebUI tests |
| diagnostics.sh: move the heavy report formatting into the monitor (`zygisk-ptrace report`) | scripts | −8…10 K | same output, tested by the diagnostics suite |

## Stage 1 results (measured, arm64 release, installed bytes)
| File | Before | After | Δ |
|---|---:|---:|---:|
| libzygisk.so | 331,216 | 320,272 | −10,944 |
| zygisk-ptrace64 (libzygisk_ptrace.so) | 88,472 | 87,272 | −1,200 |
| zygiskd64 | 229,976 | 229,976 | 0 |
| webroot (index.html, script.js, style.css) | 105,528 | 105,251 | −277 |
| scripts + module.prop + sepolicy.rule | 27,839 | 26,565 | −1,274 |
| **Total** | **783,031** | **769,336** | **−13,695** |

Baseline = b085624 built here (same toolchain), so the numbers differ by a few bytes from the
plan's table above. Build-ids, `--icf=safe`, 16 KB PT_LOAD alignment, log tags and the release
`kz_log_quiet` gate are unchanged; every function of ours keeps its unwind entry.

Done, one commit each:
- `std::sort` → libc `qsort` in `dropSoPath` (distinct pointers) and `check_zygote_traces`
  (unique mount IDs; sorts pointers, mount_info holds strings): same order, −4,808.
- ZN hook chains: `std::deque` → `std::vector` (a few nodes, no pointer kept into it): −4,320.
- `std::call_once` → `pthread_once` for the ByteHook init: −592.
- `FnRef` (two-word non-owning callable) instead of `std::function` for call-only callbacks
  (`ElfImage::forEach`, APS2/RELR walkers, `file_readline`): −1,224 libzygisk, −1,200 ptrace.
- WebUI: one dead CSS rule (`.card-title-row`), inline head script through the same esbuild: −277.
- Installed scripts lose leading indentation except inside quoted strings, kept only if bash
  parses the result to the same program (`declare -f`), else the file stays indented: −1,274.

Not done, and why:
- **Frame pointers instead of `.eh_frame`: rejected.** The premise does not hold: Android's
  unwinder (libunwindstack, used by debuggerd for tombstones) has no frame-pointer walk on any
  ABI. When a frame has no unwind info it tries once to continue from LR
  (`Unwinder::Unwind` → `Regs*::SetPcFromReturnAddress`) and otherwise stops. Measured: our code
  built without unwind tables is −21.5 KB (libzygisk), with frame pointers −14.8 KB, and in both
  cases a tombstone stops at the first libzygisk frame (callers such as ART or a module are
  lost). Crash attribution itself (frame #00, or the first non-libc frame after abort) would still
  work, but the backtraces are the evidence users send, so the tables stay. Why `.eh_frame` covers
  our functions at all: YukiPLT is built with `-g` (and, when this was measured, `-fexceptions`;
  it is exception-free since the pin of 2026-12-24), and in the single LTO module that
  makes every function's debug CFI go to `.eh_frame`; `-g0` on our objects alone changes nothing,
  explicit `-funwind-tables` instead of that side effect measures the same (±64 B). No unwind
  table changes for the ptracer either (its `.eh_frame` + hdr is 7.2 KB). armeabi-v7a: our
  functions are already `EXIDX_CANTUNWIND` there (built with `-fno-unwind-tables`); unchanged.
- **One binary for monitor + daemon: not now.** Today the two share no code (C++ monitor, Rust
  daemon), so a merged binary saves only the duplicated ELF/dynamic-linking metadata: 48 of the
  monitor's 114 libc imports are also the daemon's (≈4 KB of dynsym/dynstr/PLT/GOT/relocations)
  plus ≈2 KB of headers, notes and `.dynamic` — about 6 KB, for a Rust + C++ mixed link, a new
  process identity (`zygisk-ptrace64` is matched by scripts, WebUI and sepolicy) and no host tests.
  Worth revisiting after stage 2, when the daemon is C and can share `common/`.
- libc++, smaller or riskier items left: `std::map` chains in zn_hook (<1 KB of their own code,
  the tree helpers stay for LSPlt; a flat container needs a reference-stability audit), `ElfParser` `unordered_map` (its iteration order decides
  `findSymbolNameByPrefix`), `unordered_set` dedupe in `elf_util` (measured −352 B, not
  host-tested), ptracer `std::set<pid_t>` (no ptracer host tests). `std::system_error` and the
  `__tree`/hash helpers stay anyway: YukiPLT (built with `-fexceptions` at the time) instantiates its own copies
  (abi tag `ne` vs our `nn`), and `std::mutex` brings `system_error` for both.
- diagnostics.sh report formatting in native code: out of scope for stage 1 (see the scripts
  item above for what was done there).

## Stage 2 — medium risk (target ≈ 550 K, −120 K more)
| Step | Where | Est. | Note |
|---|---|---|---|
| zygiskd ported from Rust to C, like `common/` already was (std::fmt, channels, HashMap, anyhow, panic machinery go) | zygiskd | −120…150 K | done: −148 K (see Stage 2 results) |

## Stage 2 results (measured, arm64 release, installed bytes)
| File | Before | After | Δ |
|---|---:|---:|---:|
| libzygisk.so | 320,272 | 320,272 | 0 |
| zygisk-ptrace64 (libzygisk_ptrace.so) | 87,272 | 87,272 | 0 |
| zygiskd64 | 229,976 | 81,784 | −148,192 |
| webroot (index.html, script.js, style.css) | 105,251 | 105,251 | 0 |
| scripts + module.prop + sepolicy.rule | 26,565 | 26,565 | 0 |
| **Total** | **769,336** | **621,144** | **−148,192** |

Other ABIs, zygiskd: armeabi-v7a 179,216 → 64,560, x86_64 245,824 → 82,952,
riscv64 194,024 → 70,864. Release ZIP 1,338,292 → 1,002,447 bytes.

The daemon is C (`loader/src/daemon`, one file per former Rust module) and built by the
loader's CMake with the same flags; the Rust crate, `cargo-ndk` and the Rust CI steps are
gone (last Rust daemon: `ac79dd9`). Protocol, files, paths, argv, log tags and levels are
unchanged; the binary now carries a build id next to its gnu-debuglink (symbols in
`module/build/symbols/<variant>/<abi>/zygiskd.debug`, uploaded by CI as before). Contract:
`loader/test/zygiskd_host/run.sh`, the 72 cases of `zygiskd/hosttest` translated one to one
plus 13 end-to-end cases (the host-built daemon driven by the loader's own client, real
companions), plain and under ASan + UBSan. Done in four commits: portable modules + contract,
the daemon proper + e2e, the CMake target, the packaging switch. Not verified on a device
in this change: every on-device path (setns, KernelSU ioctls, SELinux socket labels, real
Zygote injection) needs the usual device check before a release.

## Stage 3 — towards 500 K (−40…60 K more)
| Step | Where | Est. | Note |
|---|---|---|---|
| One ELF parser shared by LSPlt, YukiPLT, bytehook, elf_util and the loader (today five) | libzygisk | −20…40 K | needs care per engine; the PLT host harness covers it |
| lzma (MiniDebugInfo symbols) from the system `liblzma.so` when present, built-in fallback kept in a lazily mapped piece | libzygisk | −10…20 K | only where the system library exists; otherwise unchanged |

## Stage 3 results (measured, arm64 release, installed bytes)
| File | Before (b2c6b9c) | After | Δ |
|---|---:|---:|---:|
| libzygisk.so | 320,272 | 313,768 | −6,504 |
| zygisk-ptrace64 (libzygisk_ptrace.so) | 87,272 | 86,992 | −280 |
| zygiskd64 | 81,896 | 81,896 | 0 |
| webroot (index.html, script.js, style.css) | 105,251 | 105,251 | 0 |
| scripts + module.prop + sepolicy.rule | 26,565 | 26,565 | 0 |
| **Total** | **621,256** | **614,472** | **−6,784** |

Before = b2c6b9c built here; its zygiskd is 112 bytes larger than the stage 2 table (the
accept() back-off), hence 621,256 instead of 621,144. Other ABIs, total installed:
armeabi-v7a 468,708 → 463,796, x86_64 670,928 → 662,136, riscv64 560,320 → 555,960. Release
ZIP 1,002,707 → 989,205 bytes. 16 KB PT_LOAD check passes for all four ABIs.

Done, one commit each:
- **No libc++ hash tables in libzygisk** (−6,232 arm64). The two in-tree symbol resolvers were
  their only users: `ElfParser::ElfImage` (linker/libc private symbols) kept an
  `unordered_map` of `.symtab` and now scans `.symtab` with the same filter (first match, as
  the map kept the first); `znn::ElfImage` (ZN resolver) de-duplicated through an
  `unordered_set<std::string>` and now sorts pointers with libc's `qsort` (same list, same
  order). `__next_prime`, the prime tables, the string hash and the table code go. One
  observable difference, only when several `.symtab` symbols share a prefix:
  `findSymbolNameByPrefix` now returns the first in `.symtab` order instead of whichever the
  hash order gave. New host test `loader/test/elf_sym_host` (see UPSTREAM.md).
- **No `.comment` in release libzygisk.so and the monitor** (−272 and −280 arm64), as
  zygiskd's strip already did; build ids unchanged.

Not done, and why (sizes are text bytes of the b2c6b9c arm64 build with symbols):
- **One shared ELF parser: rejected.** Inventory: YukiPLT `elf.cpp` ≈3.6 K, ByteHook
  `bh_elf.c` ≈3.7 K, LSPlt `elf_util.cc` ≈2.4 K, `common/elf_util.cpp` (ZN resolver, maps
  helpers) ≈3.7 K, `common/elf_parser.cpp` ≈2.0 K; the loader (`linker/`) maps and relocates
  modules and is not a lookup parser. The engines' parsers together are ≈10 K, so −20…40 K
  was never available; a shared parser plus an adapter per engine would leave a few K at
  best (not measured), for patches to three submodules. And it costs coverage: LSPlt is the
  fallback when YukiPLT or ByteHook fails, so a parser shared with the first engine would make
  a parser-caused failure fail the fallback too. The two in-tree resolvers stay separate as
  well: they differ in what they find (`ElfParser`: hash tables, then sized FUNC/OBJECT in
  `.symtab`; ZN: every symbol, `.gnu_debugdata` included) and routing libc/linker lookups
  through the ZN resolver would decompress libc's MiniDebugInfo in Zygote. Only their
  libc++ hash tables went (above).
- **lzma from the system `liblzma.so`: skipped, zero gain.** The built-in decoder is ≈6.5 K
  (`xz_dec_lzma2.c` 4.3 K, `xz_dec_stream.c` 2.2 K). The fallback has to stay for devices or
  namespaces without a usable `liblzma.so` (it is not an NDK library), so it stays in the
  file; a separate lazily mapped piece would be one more ELF file (headers, dynamic section,
  its own segments) and install more bytes, not fewer.
- **One binary for monitor + daemon: rejected after a prototype.** argv[0]-dispatched
  multi-call binary linked from the same LTO objects (arm64): 168,512 bytes against 169,168
  for the two files, i.e. −0.7 K (−0.8 K with the release strip of `.comment`). Dynamic-linking metadata shrinks by 5.1 K (dynsym, dynstr,
  PLT, GOT, relocations), but `.eh_frame` grows by 5.9 K (in one LTO module with the monitor's
  unwind tables, the daemon's `-g` CFI is emitted to `.eh_frame`) and text by 2.2 K (the
  monitor's link turns the machine outliner off; with it on, the file is 172,000, larger). For
  that the daemon's `/proc/<pid>/exe` would become the monitor's file, which `stage.cpp`
  matches (`zygisk-ptrace` in the exe path) to find old monitors, plus new paths in
  customize.sh and the scripts.
- Left as is: libc++abi/libunwind (≈25 K) were there for YukiPLT's exceptions (it rolled back
  on `bad_alloc`; the YukiPLT pinned since 2026-12-24 is exception-free, so whether the C++
  runtime can now leave libzygisk.so is an open measurement); its `std::sort` instantiations (≈4 K) are vendored code. zygiskd could lose
  ≈2 K on arm64 only (compiler-rt's CPU-feature constructor and outline-atomics helpers) with
  `-mno-outline-atomics` and no `__thread` error buffer (emutls uses those helpers): a
  refactor of the error path for 2 K, not done.

## Stage 4 results (measured, arm64 release, installed bytes)
WebUI squeezed further, heavy libc++ containers out of our own loader code (`injector`,
`common`, `linker`; vendored engines untouched).

| File | Before (a26aba3) | After | Δ |
|---|---:|---:|---:|
| libzygisk.so | 313,768 | 310,584 | −3,184 |
| zygisk-ptrace64 (libzygisk_ptrace.so) | 86,992 | 86,992 | 0 |
| zygiskd64 | 81,896 | 81,896 | 0 |
| webroot/index.html | 15,756 | 14,798 | −958 |
| webroot/script.js | 48,392 | 48,317 | −75 |
| webroot/style.css | 25,762 | 25,762 | 0 |
| scripts + module.prop + sepolicy.rule | 26,565 | 26,565 | 0 |
| **Total** | **599,131** | **594,914** | **−4,217** |

Before = a26aba3 built here (Russian and English only, so the webroot is already 89,910 instead
of stage 3's 105,251). Other ABIs, total installed: armeabi-v7a 448,455 → 445,598 (libzygisk
204,576 → 202,752), x86_64 646,795 → 641,970 (351,992 → 348,200), riscv64 540,619 → 537,330
(275,560 → 273,304). Release ZIP 983,877 → 977,197 bytes. 16 KB PT_LOAD check passes for all
four ABIs, release and debug.

Done, one commit each (arm64 libzygisk.so unless noted):
- **Release index.html minified tag by tag** (−958): after the line squeeze, attribute values
  lose their quotes where HTML allows it and whitespace-only text goes between two block-level
  tags or inside `<svg>`; text and script/style contents are copied unchanged, the build fails if
  the tag sequence changes. A small pass in `module/build.gradle.kts`, no new tool. New
  `module/test/webui/html_min.js`: same DOM (with and without scripts), pixel-identical renders in
  13 states, release page in ru/en without page errors.
- **CI sets up Node** for the release minification (+ a `::warning::` when the line-squeeze
  fallback is used, now also for style.css). Without esbuild the WebUI would ship 14.3 KB larger
  (script.js 58,627, style.css 29,796); the runner image's Node was used until now.
- **Two unused WebUI strings** (`abi`, `watch_state`) dropped (−75). No dead CSS found: every
  class/id is referenced, and the rules that match nothing in a static render are state rules.
- **ZN hook chains push to the front without `vector::insert`** (−1,024): push_back + one memmove
  (trivially copyable nodes, same order).
- **zygiskd client lists sized up front** (`ReadModules`, `GetZnPlan`: `vector(n)` filled in
  place instead of reserve + emplace_back of move-only entries) (−1,328): no split-buffer code.
- **ZN chain tables: sorted singly linked list instead of `std::map`** (−560): same key order
  and lookups, entries never move, destructor frees the rest. New `loader/test/zn_chain_host`
  (random sequences against `std::map` and `vector::insert`, plain and ASan+UBSan).
- **module.cpp**: report name list sized up front, `starts_with` instead of `rfind(p, 0) == 0`
  (−272).

Measured and not done:
- **WebUI script as an IIFE** (lets esbuild rename top-level names): script.js 48,317 → 43,779
  (−4,538). Not done: the WebUI tests read the page's globals (`I18N`, `t`, `setTab`,
  `currentLang`, ...) from the shipped script, so the release page could no longer be tested
  as shipped; the earlier decision to keep top-level names stands. Worth it if the owner accepts
  testing the release script only through the DOM.
- **`std::shared_ptr<Image>` → intrusive count** in the custom linker: −120 B. Not worth changing
  the linker's lifetime model (concurrent dlclose vs dladdr/dlsym) without its chroot test.
- **std::string → `snprintf` char buffer** for the one fixed path built with std::string
  (`/proc/<pid>/mountinfo`): +128 B, reverted; string code stays for the other users.
- Not attempted: `std::list<ZygiskModule>` (modules keep `this`, its code is inline: 12 B out of
  line); `vector<mount_info>` (≈580 B of split-buffer code shared by the parse, whose count is
  unknown, and the traces copy); `std::mutex` → pthread (YukiPLT and LSPlt keep
  `system_error`); `clean.cpp`'s `std::sort` (dead code, not in the binary); `atexit.hpp`'s
  `std::stringstream` (only in debug `LOGV`). The libc++ pieces of the baseline profile that
  remain (`algorithm.cpp` sorts, `sort.h`, `__tree`, `string.cpp`, `system_error.cpp`) belong
  to YukiPLT and LSPlt.

## Not to do (cost a feature or safety)
`--icf=all` (hook code compares function pointers), dropping build-ids (crash protection uses
them), removing a hook engine, `--pack-dyn-relocs=relr` while API 25 is supported, shell-script
minification without a quote-aware parser.

**Verdict:** ~600 K is realistic with stage 1 + part of stage 2; ~500 K needs all three stages,
i.e. the daemon in C and a shared ELF parser — months of careful slices, each tested on device.
After stage 3 (614 K): the shared parser and the merged binary measured far below their
estimates (see Stage 3 results), so ~500 K is not reachable this way without cutting a feature.
After stage 4 (595 K, with the WebUI in two languages): what is left of libc++ in libzygisk
belongs to the vendored engines; the largest measured option still open is the IIFE-wrapped
WebUI script (−4.5 K, see Stage 4 results).

### Stage 4b (owner's decision): release script.js wrapped in one function scope
esbuild `--format=iife` for `script.js` only, so its top-level names are shortened too
(no inline handlers in the page, the head script is self-contained, kernelsu.js is dropped
from release). script.js 48,317 → 43,779 bytes (−4,538). The WebUI tests switch tabs by
clicking like a user; the checks that read internals (I18N tables, key coverage,
shortVersion) run on the source webroot and are skipped, with a note, on the wrapped
release (346/346 there, 352/352 on the source).

## Stage 5 results (measured, installed bytes, all ABIs) and the size budget
Baseline: 55040f6 as CI built it (the release artifact of its CI run). The local build of the
same tree matched it byte for byte for every unchanged file.

| ABI | 55040f6 | After | Δ | 4 KiB blocks |
|---|---:|---:|---:|---|
| arm64-v8a | 583,365 | 580,573 | −2,792 | 157 → 157 |
| armeabi-v7a | 434,049 | 433,481 | −568 | 121 → 121 |
| x86_64 | 630,421 | 629,629 | −792 | 170 → 170 |
| riscv64 | 525,781 | 525,765 | −16 | 143 → 143 |

Only zygiskd changed:
- **Thread error text without `__thread` below API 29**: emutls (`__emutls_get_address`, its
  key and mutex) is replaced by one pthread key with a calloc'd buffer per thread, freed at
  thread exit. riscv64 (API 35, native ELF TLS) keeps `__thread`: there the key cost +456 B.
- **arm64 `-mno-outline-atomics` for the daemon**: inline LL/SC atomics; the `__aarch64_*`
  helpers and compiler-rt's CPU-feature constructor (run at each start) are gone. Verified with
  llvm-nm on the release symbols: no emutls, `__aarch64_*` or `__init_cpu_features` left.
- **Crash protection fix** paid for inside the same budget: a Build ID that two modules share
  is ambiguous and names nobody (+64 B on its own; one `strv_find` now serves `strv_has`, the
  Build ID map and the lookup).

**Budget:** `module/test/size_budget/check.py` reads customize.sh's own extraction rules,
counts what stays in the module directory for each ABI (bytes, and 4 KiB blocks as ext4/f2fs
allocate), and fails CI when any ABI grows against `baseline.json`. Lower the baseline after a
saving with `--update` (it refuses growth unless `KZ_SIZE_ALLOW_GROWTH=1`, the owner's call).


## Stage 6 results (measured, installed bytes, all ABIs; 2026-12-07)
Baseline: 68aaa14 built here, which was already above `baseline.json` (+1,087 arm64, +175
armeabi-v7a, +959 x86_64, +423 riscv64 and one 4 KiB block on riscv64: the exec gate idle
work and the 32-bit status had grown the monitor and diagnostics.sh), so CI's size budget was
red at that commit. After: the version handshake with the exec gate, `monitor_gate_fallback`,
`diagnostics.sh sigs` and the fallback in its status (+749 B of script on every ABI) and the
saving below.

| ABI | 68aaa14 | After | Δ | 4 KiB blocks (68aaa14 → after) |
|---|---:|---:|---:|---|
| arm64-v8a | 580,921 | 578,470 | −2,451 | 157 → 156 |
| armeabi-v7a | 432,917 | 430,706 | −2,211 | 121 → 120 |
| x86_64 | 629,849 | 625,382 | −4,467 | 169 → 168 |
| riscv64 | 525,449 | 523,574 | −1,875 | 144 → 143 |

Release ZIP: 989,517 → 983,860 bytes (−5,657).

- **No log gate in the monitor** (`KZ_LOG_ALWAYS`, logging.hpp): every LOGI/LOGW/LOGE tested
  `&kz_log_quiet == 0 || kz_log_quiet == 0`, the switch libzygisk uses to stay silent in app
  processes. The monitor never has libzygisk in its process, so the weak symbol is always
  absent and the test always true; it is now the constant it already was. Each log site of
  ptracer/*.cpp loses a GOT load, a compare and a branch: libzygisk_ptrace.so −3,296 arm64,
  −3,040 armeabi-v7a, −5,296 x86_64, −2,704 riscv64 (the handshake itself costs +80…96 B).
  Same log lines, same tags; libzygisk and `common` keep the gate.
- `baseline.json` lowered with `--update` (every ABI smaller, no growth allowed).
- Not shipped and not counted: `tools/test_modules` (CI checks that no test module is in the
  release ZIP).
- Later in Stage 6: the shorter Russian WebUI button label (−19 B of script.js on every ABI),
  then the rearm race fix (`rearm` leaves a Zygote that is stopped or traced, i.e. one the spawn
  path is injecting; a STANDALONE injector re-checks for libzygisk.so under its own stop; a
  failed live attach no longer sends SIGCONT). Paid for in the same library: get_ppid,
  get_tracer_pid and the new check share one /proc status scanner, and six long log strings of
  the injector were shortened (same events, same tags). libzygisk_ptrace.so −80 arm64, −96
  armeabi-v7a, −80 x86_64, −64 riscv64; installed now 578,371 / 430,591 / 625,283 / 523,491
  bytes, the same 4 KiB block counts. `baseline.json` lowered again.
- NyaZygisk v2.7 parity (UPSTREAM.md): `hook_entry` rolls a partial hook set back, fanned-out
  module scripts run under the root manager's busybox, late-load rearms once. Paid in the same
  binaries by shorter log and CLI error texts (the usage line keeps every command): installed
  578,363 / 430,435 / 625,283 / 523,403 bytes (arm64 / armeabi-v7a / x86_64 / riscv64), −8 /
  −156 / ±0 / −88 against the line above; `baseline.json` lowered. Against the v3.3 release ZIP
  (579,465 / 431,829 / 628,169 / 524,201): −1,102 / −1,394 / −2,886 / −798 bytes, 4 KiB blocks
  157/121/169/143 → 156/120/168/143; release ZIP 986,311 → 984,410 bytes.

## Stage 7 results (measured, installed bytes, all ABIs; 2026-12-07)
Baseline: a7ae59d (`baseline.json` as committed there, which the local build of that tree
matched). After: the v3.4 work of this stage (Zygisk only, launch.status, `diagnostics.sh json`,
narrowed sepolicy) merged with the exec gate kernel module loader (K6),
all paid for inside the same budget. Measured on the release build of the merge.

| ABI | a7ae59d | After | Δ | 4 KiB blocks |
|---|---:|---:|---:|---|
| arm64-v8a | 578,363 | 577,910 | −453 | 156 → 156 |
| armeabi-v7a | 430,435 | 430,298 | −137 | 120 → 120 |
| x86_64 | 625,283 | 624,838 | −445 | 168 → 168 |
| riscv64 | 523,403 | 522,862 | −541 | 143 → 143 |

Release ZIP: 984,387 → 985,341 bytes (+954): the larger diagnostics.sh and README, less
customize.sh and verify.sh shipped without whole-line comments and blank lines (−2 KB
compressed; they are never installed). The installer stays Russian and English.
`.github/`, `tools/`, `loader/test/`, `docs/` and exec gate `.ko` files are not in the ZIP.

What grew (arm64): diagnostics.sh 18,354 → 19,737 (+1,383: `lkm`, which loads the exec gate
module from `guard` and writes `exec_gate_lkm`, about +1,058 on its own; `json` and the
status.json snapshot, about +776; less the savings below), zygiskd +24 (launch.status, the
`zygisk_only` plan, the new action), libzygisk.so +16 (one app start in four reports its time).

What paid for it (same behaviour; the host tests run on the new files):
- **String tables instead of pointer arrays in zygiskd** (`zd_nth`): action names, config keys,
  root sources, exclusion and kernel-hiding texts are one NUL-separated string each; on 64-bit
  every entry saves its pointer and its relocation (less on armeabi-v7a, whose pointers are 4 B:
  zygiskd is +292 B there, the reason armeabi-v7a saves least). The injector's allowed-fd list
  likewise.
- **WebUI**: the settings rows are built from one table in script.js (`TOGGLES`) instead of a
  copy per row in index.html; SVG paths of each icon merged into one `d`; custom-property values
  written without the spaces esbuild keeps (in the source, and `tightenCustomProps` in the
  release build for what is left, with short hex colours). index.html −999, script.js −25,
  style.css −187.
- **Stage scripts** (post-fs-data, service, post-mount, late-load, hotinstall,
  emulated-soft-reboot): the `ptrace64`/`ptrace32` if/elif pair is one `for b in 64 32` loop,
  −86…−91 B each; `entry_safe` checks every stage name, its arguments and the 32-bit fallback.
- **diagnostics.sh**: `guard` runs `lkm` itself; `value` reads every one-key file; the status
  file list is one glob (`module.prop monitor_mode exec_gate_lkm *.status`), shared by the
  report and `json`; the work directory variable is `WD`.
- **safe-resetprop.sh**: `rp_get`/`rp_set` pass the unquoted `$RP_SUB` instead of an if/else
  each: −132 B.
- **sepolicy.rule**: one rule with a target set for `proc` and `nsfs` (K16 narrowed the
  permissions to `getattr open read`; same bytes as the two rules it replaces).

`baseline.json` set to these figures with `--update` (every ABI smaller than a7ae59d).

## Stage 8 results (measured, installed bytes, all ABIs; 2026-12-08)
Baseline: the v3.4 release ZIP (`KriZygisk-v3.4-613-96a0fc9-release.zip`, which the local build
of de1c978 matched byte for byte). After: v3.5, the reject causes (`rejected_api`,
`rejected_unregistered`, `rejected_incomplete` in the loader, daemon, `diagnostics.sh` and the
WebUI) paid for by one PLOGE helper. Measured on the release build.

| ABI | v3.4 | After | Δ | 4 KiB blocks |
|---|---:|---:|---:|---|
| arm64-v8a | 577,898 | 572,100 | −5,798 | 156 → 155 |
| armeabi-v7a | 430,286 | 425,552 | −4,734 | 120 → 118 |
| x86_64 | 624,826 | 618,764 | −6,062 | 168 → 166 |
| riscv64 | 522,850 | 519,052 | −3,798 | 143 → 142 |

What grew: script.js +957 (three badges and one banner line in both languages, the state set),
diagnostics.sh +448 (the note for a rejected module, RU and EN), style.css +21 (`pre-line` for a
two-line banner), zygiskd −16…+48 (three result names; the switch is a `zd_nth` table now),
libzygisk.so's verdict +16…+48 before the saving below.

What paid for it (same log lines):
- **PLOGE through one function** (`kz_ploge`, common/misc.c): lsplt's macro put
  `" failed with %d: %s"` into every format string and an errno read plus `strerror` call at
  every one of the ~130 call sites of libzygisk and the monitor. Now the message is formatted
  once into a 1024-byte buffer (`__android_log_print`'s own size) and logged as
  `"%s failed with %d: %s"`, same priority, tag and quiet-app gate; errno is read first and
  restored. libzygisk.so −1,456…−2,928, libzygisk_ptrace.so −3,752…−4,608 (with the verdict).
  `common_host` still matches the C++ reference line for line.

`baseline.json` set to these figures with `--update` (every ABI smaller).

### Stage 8 addendum: the 16 KB page fix (measured, 2026-12-08)
`write_code` (quiesce.cpp) gives each patched page back its own r/w/x from `/proc/self/maps`
(a stack buffer, no allocation) instead of resetting it to r-x, and `ScopedTarget` gives the
target page its r/w/x back after DobbyHook made it r-x: a 4 KiB-aligned ZN module on a 16 KiB
page kernel shares a page between code and .data/.bss. libzygisk.so +384…+768 on the Dobby ABIs
(riscv64 has no Dobby and is unchanged). The companion's dlopen turns on bionic's 16 KB app
compat (`zd_16kb_appcompat`, util.c) on a 16 KiB page kernel only, so a module built for 4 KiB
pages loads in its companion too: zygiskd +144…+168. Both growths approved by the owner
(`KZ_SIZE_ALLOW_GROWTH=1`). Still smaller than v3.4 on every ABI:

| ABI | v3.4 | v3.5 | Δ | 4 KiB blocks |
|---|---:|---:|---:|---|
| arm64-v8a | 577,898 | 573,036 | −4,862 | 156 → 155 |
| armeabi-v7a | 430,286 | 426,084 | −4,202 | 120 → 119 |
| x86_64 | 624,826 | 619,676 | −5,150 | 168 → 167 |
| riscv64 | 522,850 | 519,204 | −3,646 | 143 → 142 |

`baseline.json` set to these figures with `--update`.

### v4.8 addendum: names for the linker's mappings and the ident scrub (measured, 2026-12-18)
`vma_name.hpp` (PR_SET_VMA_ANON_NAME on the reservation and on every executable run) and
`hide_ident.hpp` (the sixteen `e_ident` bytes cleared in the mapping) are in `libzygisk.so` alone:

| ABI | v4.7 | v4.8 | Δ bytes | 4 KiB blocks |
|---|---:|---:|---:|---|
| arm64-v8a | 678,449 | 678,641 | +192 | 183 → 183 |
| armeabi-v7a | 511,597 | 511,645 | +48 | 141 → 141 |
| x86_64 | 725,649 | 725,905 | +256 | 193 → 193 |
| riscv64 | 530,857 | 531,033 | +176 | 147 → 147 |

Not one ABI needs another 4 KiB block, so the installed footprint is the same as v4.7's to the
block. Approved by the owner, who put hiding first and said plainly that growth is acceptable for
it. `baseline.json` carries these figures.

### v4.9 addendum

Measured from the release ZIP built at this commit, installed bytes per ABI:

| ABI | v4.8 | v4.9 | Δ | 4K blocks |
|---|---:|---:|---:|---|
| arm64-v8a | 678641 | 680729 | +2088 | 183 → 183 |
| armeabi-v7a | 511645 | 513393 | +1748 | 141 → 142 |
| x86_64 | 725905 | 728305 | +2400 | 193 → 194 |
| riscv64 | 531033 | 532993 | +1960 | 147 → 147 |

All of it lands in `libzygisk_ptrace.so`: the early daemon start, the pid-cursor guard, the
immediate replacement of a dead daemon and the per-injection timing. The owner's standing
decision covers growth that buys hiding ("если увеличится при этом размер KriZygisk то ничего
страшного"); two ABIs cross a 4K block, two do not.

### WebUI row sorting (2026-12-22, after release v4.7)

Measured from the release ZIP built at this commit, installed bytes per ABI against the v4.7
baseline:

| ABI | v4.7 baseline | now | Δ | 4K blocks |
|---|---:|---:|---:|---|
| arm64-v8a | 686103 | 686407 | +304 | 186 → 186 |
| armeabi-v7a | 518079 | 518055 | −24 | 144 → 144 |
| x86_64 | 733215 | 733463 | +248 | 196 → 196 |
| riscv64 | 537599 | 537671 | +72 | 149 → 149 |

`webroot/script.js` grows by 246 bytes (minified) for the owner's request to list switched-on
switches first in each settings group; the native libraries already differed from the baseline
by small amounts in both directions. Not one ABI needs another 4 KiB block. `baseline.json`
carries these figures (`KZ_SIZE_ALLOW_GROWTH=1`, a feature the owner asked for).

### 15 WebUI languages, motion, own module id (2026-12-24, after release v4.8)

Measured from the release ZIP built at this commit, installed bytes per ABI against the baseline
above:

| ABI | before | now | Δ | of it `webroot/locales` |
|---|---:|---:|---:|---:|
| arm64-v8a | 686407 | 768964 | +82557 | 80620 |
| armeabi-v7a | 518055 | 601288 | +83233 | 80620 |
| x86_64 | 733463 | 818012 | +84549 | 80620 |
| riscv64 | 537671 | 623780 | +86109 | 80620 |

The 13 language files are 98% of the arm64 growth. They cost storage only: the page loads the one
that is chosen, Russian and English load none, and no process outside the open WebUI reads them. The
rest is the page's motion (`style.css`), the language menu (`index.html`), the old-id and built-in
Zygisk checks (`diagnostics.sh`, `libzygisk_ptrace.so`), set against YukiPLT built without C++
exceptions (`libzygisk.so`). The release ZIP grows from 1154990 to 1191311 bytes. `baseline.json`
carries these figures (`KZ_SIZE_ALLOW_GROWTH=1`, features the owner asked for).
