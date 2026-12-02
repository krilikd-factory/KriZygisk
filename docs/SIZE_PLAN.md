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

## Stage 2 — medium risk (target ≈ 550 K, −120 K more)
| Step | Where | Est. | Note |
|---|---|---|---|
| zygiskd ported from Rust to C, like `common/` already was (std::fmt, channels, HashMap, anyhow, panic machinery go) | zygiskd | −120…150 K | the biggest single win; done in slices behind the existing hosttest contract (72 tests) |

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
