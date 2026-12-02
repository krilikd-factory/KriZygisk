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
  our functions at all: YukiPLT is built with `-fexceptions -g`, and in the single LTO module that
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
  `__tree`/hash helpers stay anyway: YukiPLT (`-fexceptions`) instantiates its own copies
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

## Not to do (cost a feature or safety)
`--icf=all` (hook code compares function pointers), dropping build-ids (crash protection uses
them), removing a hook engine, `--pack-dyn-relocs=relr` while API 25 is supported, shell-script
minification without a quote-aware parser.

**Verdict:** ~600 K is realistic with stage 1 + part of stage 2; ~500 K needs all three stages,
i.e. the daemon in C and a shared ELF parser — months of careful slices, each tested on device.
