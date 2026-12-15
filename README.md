<p align="center">
  <a href="README.md"><img src="https://img.shields.io/badge/🇬🇧%20English-16a34a?style=flat-square" alt="English"></a>
  <a href="docs/README.ru.md"><img src="https://img.shields.io/badge/🇷🇺%20Русский-1f2937?style=flat-square" alt="Русский"></a>
</p>

<p align="center">
  <img src="docs/assets/readme-cover.svg" alt="KriZygisk — one system with KRILIKD Kernel and AutoSystemBoost" width="100%" align="top"><br><a href="https://github.com/krilikd-factory/KRILIKD-KERNEL"><img src="docs/assets/readme-link-1.svg" alt="KRILIKD Kernel" width="33.33%" align="top"></a><a href="https://github.com/krilikd-factory/KriZygisk"><img src="docs/assets/readme-link-2.svg" alt="KriZygisk" width="33.33%" align="top"></a><a href="https://github.com/krilikd-factory/AutoSystemBoost"><img src="docs/assets/readme-link-3.svg" alt="AutoSystemBoost" width="33.33%" align="top"></a>
</p>

<p align="center"><strong>One Zygisk for both module APIs — quiet when idle, honest about its state.</strong></p>
<p align="center">🍃 <b>About 605 KB on the device</b> — with both module APIs, per-module crash protection and a WebUI inside.</p>
<p align="center">A ptrace-based Zygisk for every root manager: KernelSU and its forks (KernelSU Next, SukiSU Ultra, ReSukiSU, YukiSU, WildKSU, MKSU, RKSU…), APatch and FolkPatch, Magisk, Kitsune Mask and Magisk Alpha.</p>

<p align="center">
  <img src="https://img.shields.io/badge/ZYGISK_API-v5-16a34a?style=for-the-badge" alt="Zygisk API v5">
  <img src="https://img.shields.io/badge/ZYGISK_NEXT_API-v4-0f766e?style=for-the-badge" alt="Zygisk Next API v4">
  <img src="https://img.shields.io/badge/INSTALLED-%E2%89%88605_KB_(arm64)-16a34a?style=for-the-badge" alt="About 605 KB installed on arm64">
  <img src="https://img.shields.io/badge/CONFIG-EVENT--DRIVEN-0ea5e9?style=for-the-badge" alt="Event-driven config">
  <img src="https://img.shields.io/badge/WEBUI-RU_%2F_EN_%2F_AMOLED_%2F_GLASS-f59e0b?style=for-the-badge" alt="WebUI in Russian and English: AMOLED, light, Liquid Glass">
</p>

<p align="center">
  <a href="https://github.com/krilikd-factory/KriZygisk/releases/latest"><img src="https://img.shields.io/github/v/release/krilikd-factory/KriZygisk?style=for-the-badge&logo=github&label=Release&color=16a34a" alt="Latest release"></a>
  <a href="https://github.com/krilikd-factory/KriZygisk/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/krilikd-factory/KriZygisk/ci.yml?branch=main&style=for-the-badge&logo=github&label=CI" alt="CI"></a>
  <a href="https://github.com/krilikd-factory/KriZygisk/stargazers"><img src="https://img.shields.io/github/stars/krilikd-factory/KriZygisk?style=for-the-badge&logo=github&label=Stars" alt="GitHub stars"></a>
</p>

<p align="center">
  <a href="https://github.com/krilikd-factory/KriZygisk/releases/latest"><img src="https://img.shields.io/badge/⬇️_Download-16a34a?style=for-the-badge&logo=github&logoColor=white" alt="Download the latest release"></a>
  <a href="UPSTREAM.md"><img src="https://img.shields.io/badge/📚_Docs-0f766e?style=for-the-badge&logo=github&logoColor=white" alt="Documentation: upstream and every difference"></a>
  <a href="CHANGELOG.md"><img src="https://img.shields.io/badge/📝_Changelog-334155?style=for-the-badge&logo=github&logoColor=white" alt="Changelog"></a>
  <a href="https://t.me/KRILIKD/3425"><img src="https://img.shields.io/badge/Telegram-229ED9?style=for-the-badge&logo=telegram&logoColor=white" alt="Telegram: Zygisk topic"></a>
  <a href="https://github.com/krilikd-factory/KRILIKD-KERNEL"><img src="https://img.shields.io/badge/KRILIKD_Kernel-0b3b30?style=for-the-badge&logo=data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAEAAAABACAMAAACdt4HsAAAAwFBMVEUMl2QGiVkPpGwtl28Fkl0vpXhLqocDVDwERzRSso%2Fv%2BfUENygnimcGWkJmtJiw5tIbimGT5MYOZUvW8ugadVZt27Y7q4Jlp5Egh15Gl3x0x6vC59mO1LtJiHVu4LqNzLVV2K9zvKPL7eEAKh0CLiFVl4MqaFYteWI8sIZknIqT2MCD4b4id1t748EnW0tBo35ZwJ4efmJDbWJCf21eyKdnwJ%2By3s4AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADg6QUAAAAQHRSTlP%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2FAAAAAAAAAAAA4lBS9wAABJ1JREFUeNqVl4liojoUhk9ICFABMUUtVHTUqtXpMnd9%2F0e755wEZJ3b%2FjMlC%2Fk%2FThYShJAVoMwiTZIkqBYywCS9%2FYGJ2ZQGC%2FFCByYJ9CLGumS3NNQ%2BYCfU9iBMyhUl8TKmCv13TtB9lGCSl5JuFWVOt9JfgbUEDmCzptrv16Qypeu%2BtIV2XVqur%2BvrdZ9WpnYhwKLO61QXsisfJUel0%2Bs5TNgINqlS%2BSTEEyumi8hYMaqpw9pGMq3soyEgQqHFUxz3nz7xeFSGCF2gMUEAXiotrJ0vWusoilL8izB7p2AwNqwMC0So6OFAQ2392EAWWqc9ae0AAOh1PciYYFwXCvSyfehmRfqT7NAmCCTIwnbBaODoPzVOVDQu7UOPQDFIDAEuxg2etpogRI4AnRDitzfYlFHbP0XQdQwUBQMAhEg3JWipu4AhyZVlTYCmD1qvcCFxF3w9ppa9FYLrhxQZvlsTgFVXvKxaAFAMAAYkbcC9te%2Ffc%2F4AgN3ICJAYwPf3vnZ7zbtOpdoALmQ4jQX5%2FS5htWHtnD3a7KygL1nFUKYRA6BF0A9WPq0w8F3poVR9QFSWEAucHo9xtV9%2BNgDS3JV2YhhBHONSjj3glp7nuR77LYDaucK%2Fro3XAmQ4C4YAnr1ldQfgOIvI5Q%2B1v02gWTCB9Fpuvn0HCFkPgK%2FuD7FujwA2Am8a8OyykYIRQBYYWJ9W04B8156AThsG4NKDVI8BHlm5tpmHm%2Bj4LYEAaQS5kUOA9R%2B0TR%2FmAsYBscnBJAOAcoDHg02eZT8AJtAY0CxMAQ7PB%2FqPlNvQ79WzYKdxADg8tzR%2FjMQEgGZhMAYeAp7nXQ0j8NwYGNj3Z4EAPf%2FzTo0DaBa09Ae3%2BoD5PFKjgBXucyaJh0t5vrCa7282nY9HUM%2FCFGC%2BM9pm56WanIWk9zYSwAVww61z41grmADgnsgA6AB%2BojYLOkHl4icTNmMrMQsTiC%2F1jtQGLEkbPkH%2BWSy32%2B1y8UsNAfJywT1x5QDQ3PJvLUC2ofx2u%2FBh8DZG%2BxTwVK8BUN%2FytwxY2jNMv3Nhu2wH6SLgPTFrALX85Q8SAvgEsKUf23oxQGtDCehkGgLeMeTl9t3jfVxRkSoWvoJuW97SkoxOme6x80pH3OtrA4yo9Br5g5MJAdQFBrQJyqpX7Laoj7ZTIR1ADQ6eKbnGCuSpgD0Gpui4%2FjqhDkcpuyfGONg8X19EsB1bo432xCAUygHE%2F%2FfDDYb9SMJ%2FIX7mhVkDEMPBmnIzQGQWIBrAnTGgqJ6dTIoASdAFjDGaCtVuRhHgOki17ANaiK66jdCk1xqPN2k%2FGgf6jZffUvTgtzmOgYFhCB3K%2BB1yGRwD%2FPFD2Ux8UxQA2N9MYa5%2BE8KU0KDy%2BlcbiG8T2FL%2F7ONREABfZtimOAI1IMzB1X9RovE7wMzAd7sAZtYChDMMAnjSODhOlH0W2LcdmltUgDy0fgbMrJJC5qi4iG3yhtc3W3ep6ziRReIsDHD52Ut4rV5eZseP68dxNjv%2BWYXH2cus%2Bgsvx%2FB0PmJyPlHdS3Wa3QX3bHiKKfk4GUouBaOr2AZ3puRsH10V4d31H4vWa63OW11LAAAAAElFTkSuQmCC" alt="KRILIKD Kernel — the kernel made for ASB and KriZygisk"></a>
  <a href="https://github.com/krilikd-factory/AutoSystemBoost"><img src="https://img.shields.io/badge/AutoSystemBoost-0b3b30?style=for-the-badge&logo=data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAEAAAABACAMAAACdt4HsAAAAwFBMVEVip52d5%2BEXa1gnnJISlHJo4NdSZGCUqaVg07Uy0bIKExDW3%2BhhhnyMxrfRoPXp2KD9cZcrQz0AVVX%2B12mopdLkiKE%2Fw8CDh28AAAALKiQONCz2%2BPcJKyTk6%2BkKIx3O2dVu18oAVQC4x8IJGRRSysMNMyswuLiouLNMWFSL5NUVQTgnpqgIJB6JlpLT4dzX5%2BQIZkw0WFKu6%2BUqOTN4iYWxwrvHycgzhXBRtK1ndnGx19AzSERWaGNHxLiYp6OS2M8%2B2Tc%2FAAAAQHRSTlP%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F8D%2F%2F%2F%2F%2F%2F8A%2Fv7%2Fu%2F%2F%2B%2F%2F8D%2F%2F%2F%2Fu%2F%2F%2F%2F%2F%2F%2B%2F7v%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2F%2FjDxDrwAABBZJREFUeNrtl%2Bl2ozgQhUusXrCTdJKZBgZBQxKWBGPM4gUM7%2F9WXQLbGBvndM%2FyZ07uObFkVPdTSciSAt%2F%2FoeAL8L8E%2FPj%2B41wX3%2F6LDD7%2B%2Bkyvr6%2Bftn98gNqTdqHhR%2Be6AJyzVEpVLWiLm1HDgKYnqnFA6romEKu07Vv7NUCbKeXIVNdXvu8TRNCh7IcBh4FqQHS9AViWJRJQtRuIW5MI2L0RtX7rxToRtE8B3Uyz%2Fo3Q92vmt%2FyV3xG024DOL5FI1yU4%2BFcoQmJ18E3C0BooVphAyJHGzgawIuKLOLwWYGAJ4QBW%2BtSz%2FNbPtH97s0AdIsDAEoxX%2FlSXofPvx28oMRjKAQaWMBBfN475M%2F%2Be%2BfkXRR0gDAC42ie6cdn%2F2%2FsbDP0m4NIfaBLxV7p%2B5X%2FnxfjXAEAsnEO2ADv%2FO4rfgHY9DXDlD4hv%2BZF%2FBPxxAPA8%2F94HaCfAuT%2FQYt8X69oS9%2FvNpu266Z4JiiAIPgOwRpWtn3rTCphaM4rbxMeojnAOwMpDXMpTEkWRofdkGNHOftqBFAdN3BUAP4oydc2jbwc7VsyAh4UesUxmh5bIrlIpUKnaAXDT0mKwe33yAs%2F8wsjiBZ0I%2FGgvbM6aIzeN1XanQwB9SM1%2BwvpOmAn4DARDN3b6QsB0eP4ixt5qtAWkUTvKTjrwugCMIwhgNoWAkF4IypQoA7i48xh9RYIgCwJGLYAXhMVOwDkQYHEZZeghVSE1TKaFuYjwb8Hqhsxhj1xmgIyZcrMdZ%2BN8LLNTJIY1gabhOVCZefstn5tHrTn84NbmeqkAt7Sz5RqUJWcfm6fzaUuyo60DsSl7SpWZ%2BfT53rQbZWvI7RwU2waOW8umu0Ypbt622tPpfG7mbrX1bFuj4MRZ6kycRL6%2Fv88zZnftqem6bma7rp3neYYFK8kuyxo8%2BufyxJlQ2U1wDlRHU6qwnEjP988PD95WCau7u8c7txXx62NtJZIwVUov8Z7mT0kihZWk0nYdOFoZVmFVeaqDuUwKBig8TypLmRBRlkrJkySsiROUQ5OtLMsVYHS3Hzi4FrdpKIfpViqKu8fHPycOagKiKJZN1cEqJJ6EUVWYSrFG6cWujA%2BSogmQw8zdbkuP5VCLM09ita3iymGIHZRekahHd39bbyhUnSRJgSRFHqFm9YwVgJAiSZI24hB8fS6ccqE4Lfx4PBIJYUMfj8drzaFdtwPb%2BunwPYYt12gTGUEcMQBHD%2BNU%2B%2Bc0vTpY2FtxqBMsOX4%2FarQHnltiBvhYvTofKdDrg0FtXi23XHKNWKk69OL4Ow4X6I37FV6PGjO6A027cdOibCXeInym07vv5uC3CGceNoSzVfF7dmb9Wxn0rzgfrXq329s6v%2BS2%2Bpev%2B%2Be3%2B2%2FfhqpXd%2F6v%2F5m%2BAEw%2FAWtlqKSwIQCZAAAAAElFTkSuQmCC" alt="AutoSystemBoost — the module KriZygisk and KRILIKD Kernel are built for"></a>
</p>

## ⚡ What is KriZygisk?

KriZygisk injects into Zygote with `ptrace`. It loads **Magisk Zygisk API** modules (such as LSPosed) and **Zygisk Next API** modules (`zn_modules.txt`) from one implementation. It can also replace Magisk's built-in Zygisk.

What sets it apart:

> 🛟 **Keeps your phone booting.** If a module crashes Zygote or system_server, KriZygisk turns off only that module until reboot; the rest keep working. Bootloop protection per module.
>
> 🚪 **Works with the KRILIKD kernel.** With the kernel's exec gate, Zygote is caught right as it starts, without tracing init all boot. With SUSFS, unmounting is left to the kernel and not done twice.
>
> 🍃 **Small, with nothing cut out.** About **605 KB installed** on arm64, measured in every build ([docs/SIZE_PLAN.md](docs/SIZE_PLAN.md); v2.8 took ≈780 KB, the first builds ≈915 KB), with both module APIs, crash protection, per-module status, the WebUI and diagnostics. The daemon is plain C, the loader carries no heavy C++ containers, the WebUI is minified. Of the other providers only MeowZygisk v4 was measured the same way (704 808 B on arm64, [below](#-how-it-compares)); no size or speed ranking against the rest is claimed until it is measured ([docs/perf](docs/perf/README.md)).
>
> 💤 **Quiet when idle.** The daemon does not wake up: changes come through inotify, with no polling and no timers. Extra threads leave on their own and the daemon starts no helper tools.
>
> 🔎 **Transparent.** The WebUI shows whether every module loaded. The Action button prints one result, a short status summary and the modules (no log lines), and a crash report takes one tap.
>
> 🧾 **Honest.** A bad config never wipes your exclusion list, and system properties are never changed without your consent.
>
> 🤝 **Built for ASB.** AutoSystemBoost recognises KriZygisk exactly and reads its real state.

## ✨ Highlights

| Area | What you get |
|:---|:---|
| 🧩 **Two module APIs** | Magisk Zygisk API v5 and Zygisk Next API v4 (inline hooks via Dobby, PLT hooks via YukiPLT, ByteHook or LSPlt, companions), plus HyperOS Runtime API v1. |
| 🛟 **Crash protection** | A module that crashes Zygote or system_server is turned off until reboot, found by its library's build id; other modules keep working. On by default. |
| 🔎 **Per-module status** | The WebUI shows Loaded, Failed to load, No entry point, Rejected (with the cause: API version, not registered, incomplete) or Off until reboot. One process reports; ordinary app launches make no extra request. |
| 🚪 **KRILIKD exec gate** | On a KRILIKD kernel with `CONFIG_KRILIKD_EXEC_GATE`, Zygote is caught right after `execve()` and init is not traced. The kernel lets a held task go after 3 s; other kernels work as before. |
| 🧷 **KernelSU + SUSFS** | The kernel unmounts; KriZygisk skips its duplicate Zygote unmount and namespace switch. |
| 🚫 **Exclusion and DenyList** | Chosen user apps load no modules, with optional unmount. For the manager's DenyList: Ignore, No modules or With modules. |
| 🪶 **Small on disk** | About 605 KB installed on arm64 (armeabi-v7a ≈456 KB, x86_64 ≈647 KB, riscv64 ≈468 KB), release ZIP under 1 MB for all four ABIs. Each step is measured and listed in [docs/SIZE_PLAN.md](docs/SIZE_PLAN.md); no feature removed. |
| 🔄 **Updates without a full reboot** | On KernelSU and its forks an update goes live through the manager's hot install; the WebUI offers **Apply** — a userspace restart of about 20 s instead of rebooting the kernel. Elsewhere: reboot as usual. |
| 🍃 **Light when idle** | Config and crash reports are watched through inotify, no timers. Of 16 workers, 1 stays when idle and the rest start under load; the daemon's own threads use 256 KiB stacks, and freed heap goes back to the kernel when the daemon and the monitor go idle. The WebUI shows how much memory KriZygisk itself uses. The daemon starts no tools (`uname`, `chcon`, `chmod` replaced by system calls); on KernelSU one SUSFS version check remains. |
| 🧾 **Transactional config** | The last-known-good list survives a broken or half-written file; a generation guard keeps stale answers out of the cache. |
| 🪝 **Sturdy hooks** | ZN PLT hooks: each library is its own target, reload-aware, original valid at once. An inline hook is written while other threads are held outside the bytes being changed. |
| 🧰 **Diagnostics** | Action button, a report in Downloads on tap (without the exclusion list), the console log of a previous boot that did not complete from pstore, optional logs to dmesg. |
| 🧪 **Safe resetprop for OnePlus** | Automatic on a supported OnePlus, once per boot. Four allowlisted properties, a device gate and a boot gate; nothing on other devices. |
| 🎨 **WebUI** | Dark AMOLED, light and **Liquid Glass** themes, Russian and English, no background refresh. |
| 🤝 **ASB integration** | A documented read-only status interface for AutoSystemBoost's device page and `asbdiag`. |
| 🛡 **Fail-safe install** | One Zygisk at a time: the installer stops, and changes nothing, when another implementation is enabled. |
| 📱 **Root managers** | KernelSU and its forks — KernelSU Next, SukiSU Ultra, ReSukiSU, YukiSU, WildKSU, MKSU, RKSU and others (including LKM late-load and emulated soft reboot) · APatch, FolkPatch · Magisk, Kitsune Mask, Magisk Alpha · `arm64-v8a`, `armeabi-v7a`, `x86_64`, `riscv64` · Android 7.1+ · HyperOS `hyos_spawner`. |

## 🆕 What's inside

| Area | KriZygisk |
|:---|:---|
| 📂 Exclusion changes | **inotify**, blocking `poll()`, no timer |
| 🧾 Broken `config.prop` | **last-known-good kept**, generation-guarded cache |
| 🏷 System properties | four allowlisted debug/ADB properties on a supported OnePlus only; nothing else, nothing on other devices |
| 🪝 ZN PLT hooks | **keyed by the loaded image**; reload-aware; original valid at once; LSPlt `a89012e` |
| 🧹 After the last unhook | **pages restored**, checked by a lifecycle self-test |
| 🛡 Install | **stops** if another Zygisk is enabled, changes nothing |
| 🤝 AutoSystemBoost | **recognised exactly**, documented status interface |
| 🪶 Launch logging | **debug-only** per-process logs; warnings and errors kept |
| 🧷 KernelSU + SUSFS | **the kernel unmounts**; KriZygisk skips its duplicate Zygote unmount and namespace switch |
| 🛟 A module crashes Zygote | **only that module is turned off**, until reboot |
| 🚪 How Zygote is caught | **KRILIKD exec gate**, else tracing init |
| 🧵 Daemon threads when idle | **1** of 16, no timers |
| 💧 Freed memory | **returned to the system** when idle; usage shown in the WebUI |
| 🧰 After a crash | **Action button**, report on tap, previous boot's log |

Sources and tests for every item are in [UPSTREAM.md](UPSTREAM.md).

## 🆚 How it compares

| | Zygisk Next | **KriZygisk** | NeoZygisk | ReZygisk | MeowZygisk | ZNNext |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| License | closed | **GPL-3.0** | GPL-3.0 | AGPL-3.0 | GPL-3.0 / AGPL-3.0¹ | GPL-3.0 |
| Magisk Zygisk API | ✅ | ✅ v5 | ✅ v5 | ✅ v5 | ✅ v5 | ❌ |
| Zygisk Next API | ✅ | ✅ v4 | ❌ | ❌ | ❌ | ✅ v4 |
| HyperOS Runtime API | ✅ | ✅ v1 | ❌ | ❌ | ❌ | ✅ |
| Both APIs in one module | ✅ | ✅ | ❌ | ❌ | ❌ | ❌ |

Android 17: the goal is to be ahead of Zygisk Next on Android 17 support. v3.5 passes every emulator check on Android 17 (API 37.0) and on Android 17 QPR2 with 16 KB pages (API 37.2), including ZN modules built for 4 KB pages, their inline hooks and their companions; the evidence and what is still open (a full run on a phone) are in [docs/A17_EVIDENCE.md](docs/A17_EVIDENCE.md).

Not yet in KriZygisk: Zygisk Next API modules for native services other than Zygote (a `zn_modules.txt` target such as `name=surfaceflinger`), which Zygisk Next and NyaZygisk v2.7 load. KriZygisk loads ZN modules in Zygote, its apps, system_server and HyperOS's spawner, and lists such a module without loading it; see [UPSTREAM.md](UPSTREAM.md).

MeowZygisk, read at its release v4 (2026-11-09; source read, not run on a phone): a ReZygisk fork that keeps the module id `rezygisk`. ¹ Its `LICENSE` file is GPL-3.0, its README and NOTICE say AGPL-3.0. It also injects the 32-bit Zygote and Tango's arm32 translator; KriZygisk installs the primary ABI only and says so where it matters (WebUI and Action: "32-bit apps without modules"). Its built-in Meow Wheel rewrites about 40 system properties after boot unless that is switched off; KriZygisk writes at most four fixed debug properties, on a supported OnePlus only (see [Safe resetprop](#-safe-resetprop-for-oneplus)). Installed on arm64 (64-bit only ABI list): MeowZygisk v4 704 808 B, KriZygisk v3.2 579 562 B.

## 📋 Checked on

Only runs that were recorded; a device is added from a report (`diagnostics.sh export` or the BTI probe), never from a guess. Unknown columns stay "not recorded".

| Device | Firmware | Root | Kernel | Date | Result |
| :--- | :--- | :--- | :--- | :---: | :--- |
| OnePlus 15 | Android 17 (API 37) | not recorded | not recorded | 2026-12-04 | BTI probe only: inline hooks of ZN modules work on BTI-guarded libc pages, no port needed. A full KriZygisk run is not recorded yet |
| Emulator x86_64 (google_apis), CI | Android 9, 11, 13, 14, 15, 16 (API 28, 30, 33, 34, 35, 36) | Magisk 31.1 (live setup, its own Zygisk off) | emulator kernel, ptrace mode | 2026-12-07 | every check of `tools/test_modules/e2e.sh` passes (Zygote injection, Zygisk API, ZN inline and PLT hooks, DenyList, exclusion list); API 28 and 36 are experimental in CI. The checks added in v3.4 (launch time, status.json, SELinux, Zygisk only) have not run yet |
| Emulator x86_64 (google_apis, google_apis_ps16k), CI | Android 17 (API 37.0, 4 KB pages), Android 17 QPR2 (API 37.2, 16 KB pages) | Magisk 31.1 (live setup, its own Zygisk off) | emulator kernel, ptrace mode | 2026-12-08 | every check of `tools/test_modules/e2e.sh`, the v3.4 ones included; on 16 KB pages with ZN modules built for 4 KB pages; experimental in CI |

Not covered yet: arm64 in CI, KernelSU, APatch and SUSFS outside a phone. A report from another phone is welcome in the [KriZygisk issues](https://github.com/krilikd-factory/KriZygisk/issues/new/choose).

## 🚀 Installation

| Step | |
|:---:|:---|
| 0️⃣ | Remove any other Zygisk provider (ReZygisk, MeowZygisk, BreZygisk, YukiZygisk, OnyxZygisk) in your root manager and reboot. Zygisk Next, NeoZygisk and NyaZygisk are replaced in place. |
| 1️⃣ | Download the release ZIP from [Releases](https://github.com/krilikd-factory/KriZygisk/releases/latest) (or a fresh build from [CI artifacts](https://github.com/krilikd-factory/KriZygisk/actions/workflows/ci.yml?query=branch%3Amaster); use `release` for daily use and `debug` only to collect logs). Each ZIP has a `.sha256` file; a release ZIP published after v3.1 also carries a GitHub build attestation: `gh attestation verify <zip> --repo krilikd-factory/KriZygisk` proves it was built by this repository's Release workflow (no key of ours is involved). |
| 2️⃣ | Install it from your root manager: KernelSU or any fork (KernelSU Next, SukiSU Ultra, ReSukiSU, YukiSU…), APatch/FolkPatch or Magisk/Kitsune Mask/Magisk Alpha (on Magisk, built-in Zygisk must be **off**). |
| 3️⃣ | Reboot, then check the card: `🟢 KriZygisk · 🛰️ Monitor ✅ · 🧬 Zygote ✅`. |

| Requirement | Minimum |
|:---|:---|
| Android | 7.1 (API 25) |
| Linux kernel | 3.8 (`PTRACE_O_EXITKILL`); below 4.4 not tested. Without `memfd_create` (before 3.17) modules are served from an unlinked file in the work directory |
| KernelSU and forks (Next, SukiSU, ReSukiSU, YukiSU…) | kernel 10940, ksud 11425; forks on their own version scale are supported |
| APatch, FolkPatch | 10762 |
| Magisk, Kitsune Mask, Magisk Alpha | 26402, built-in Zygisk disabled |

> [!IMPORTANT]
> **One Zygisk implementation at a time.** KriZygisk keeps the family id `zygisksu`, so it replaces an installed Zygisk Next, NeoZygisk or NyaZygisk. ReZygisk, MeowZygisk, BreZygisk, YukiZygisk and OnyxZygisk use their own ids; while one of them is enabled, the installer stops and changes nothing. **Remove it in your root manager and reboot before installing KriZygisk.**

> [!WARNING]
> **MeowZygisk removes KriZygisk.** MeowZygisk (module id `rezygisk`) marks the `zygisksu` module, that is KriZygisk, for removal each time it is installed or updated, without asking; its only message says "ZygiskNext will be removed on next reboot". Installing or updating MeowZygisk on a phone with KriZygisk therefore uninstalls KriZygisk at the next reboot. KriZygisk's installer names MeowZygisk and stops while it is enabled; it never disables or removes another module.

## 🎛 WebUI

- **Overview.** Monitor, Zygote and daemon state; root, ROM, kernel and ABI; active modules labelled `Zygisk` / `ZN` with their targets and companions.
- **ASB module.** On the device card: AutoSystemBoost's version and state (enabled, disabled, pending removal or not installed), and whether its Zygisk part is installed or parked. Read only.
- **Theme.** The switch in the header: dark (AMOLED), light or Liquid Glass. The choice is remembered; until you pick one the page follows the system.
- **Settings.** Anonymous memory, custom linker, PLT hook engine and language; on the Apps page, **Zygisk only** (`zygisk_only=1`, off by default: no Zygisk Next module, hook or companion in any process started afterwards, Zygisk modules keep working). Settings are stored in `/data/system_de/nyazygisk/config.prop` and apply to apps started afterwards.
- **App exclusion.** Search and filter. Apps that share a UID are grouped, and apps that need a restart are marked.
- **config.prop watcher.** Mode (`inotify` / degraded), watch state, reloads and the last error.
- **Safe resetprop for OnePlus.** No card any more: it runs by itself once per boot on a supported OnePlus; the Action button shows its last result.

Status is read when the page opens and when you tap Reload; nothing refreshes in the background. The work directory keeps its inherited name: it is a storage and protocol namespace shared by the daemon, injector, monitor and WebUI.

### ⚗️ Experimental options

A first install turns both on (it writes them to a new `config.prop`); an update keeps your saved settings, and a key missing from `config.prop` means off. Why these defaults stay until a phone measurement says otherwise: [docs/perf](docs/perf/README.md#why-the-defaults-stay-as-they-are-k14).

- **Anonymous memory** (`anonymous_memory=1`) turns module mappings in `/proc/self/maps` into anonymous ones. If the system UI fails to start or the card shows `🛰️ Monitor ❌`, turn it off first.
- **Custom linker** (`custom_linker=1`) loads modules with the built-in ELF loader, so they never enter the system linker's solist. It falls back to the system linker when needed.

## 🧷 Kernel-level hiding (KernelSU + SUSFS)

On a KernelSU kernel with SUSFS (KRILIKD, for example) the kernel already unmounts module traces in every app on the manager's "Umount modules" list, at the moment the app gets its UID. KriZygisk then does not repeat that work:

- the daemon keeps KernelSU's `kernel_umount` **on** instead of turning it off;
- Zygote's mount namespace is not scanned or unmounted;
- apps the kernel unmounts are not switched to KriZygisk's clean mount namespace.

What the kernel does not cover stays on: apps on KriZygisk's own exclusion list with unmounting, `webview_zygote`, modules that ask for `FORCE_DENYLIST_UNMOUNT`, linker/solist cleanup and Zygote memory cleanup.

The daemon decides once per boot and writes `kernel_hiding.status` next to `config.prop`; the WebUI shows it as **Hiding: Kernel · SUSFS v…** or **KriZygisk**. The key in `config.prop`:

| `kernel_hiding=` | Behaviour |
|:---|:---|
| `auto` (default) | hand over to the kernel on KernelSU when `ksu_susfs` / `susfs` in `/data/adb/ksu/bin` reports a version |
| `on` | hand over on any KernelSU kernel |
| `off` | KriZygisk unmounts itself and turns `kernel_umount` off, as before |

APatch and Magisk always keep KriZygisk's own unmounting. The setting applies after a reboot.

## 🛟 Crash protection and diagnostics

- **Crash protection** (on by default, `crash_protection=0` turns it off). When Zygote or system_server crashes inside a module, the daemon reads the tombstone, finds the module by the ELF build id of its library and turns **only that module** off until the next reboot. Every other module keeps working, and the WebUI shows a banner. Strict on purpose: only Zygote and system_server, only the crashing frame (or the first frame past libc for an abort).
- **Module results.** The WebUI marks each module *Loaded*, *Failed to load*, *No entry point*, *Rejected* or *Off until reboot*. Results come from the first process that loads modules after a start or a refresh, so ordinary app launches make no extra request. A rejected module says why: *API version* (a Zygisk API version outside 1–5), *not registered* (its entry returned without registering) or *incomplete* (a NULL module object or callback, typical of a module made only for another Zygisk such as ReZygisk). The WebUI and the Action text then say to update the module or ask its author; there is nothing to switch on in KriZygisk.
- **DenyList apps** (`denylist_mode`): *Ignore*, *No modules* (unmount, load nothing) or *With modules* (unmount, load modules; the default, as before).
- **Action button and report.** The module's Action button prints one result line, a summary with a marker per row (`+` ok, `!` warning, `x` error, `?` unknown, `-` not applicable), and the `system_server` modules, with no log lines (the log goes into the report); the result repeats as the last line because KernelSU Next scrolls to the end. It exits 1 when something is broken. *Save report to Downloads* (Device tab of the WebUI) saves an archive to Downloads only when you tap; it holds the status, the KriZygisk log and the previous boot's Zygote and system_server crashes, without the exclusion list. When a boot does not complete, the next one keeps that boot's console log from pstore (local, root only).
- **Log to dmesg** (`dmesg_log=1`, off by default) copies key daemon events into the kernel log, so they survive a crash.

## 🚪 KRILIKD exec gate

On a KRILIKD kernel built with the opt-in **exec gate** (`CONFIG_KRILIKD_EXEC_GATE`), the monitor no longer traces init for the whole boot. The kernel holds Zygote for a moment right after `execve()` and tells the monitor, which attaches to Zygote directly; from there the hand-off to the injector is the same as before. init is not stopped on every fork, and nothing traces init anymore.

- Used automatically when `/dev/krilikd_exec_gate` exists; `exec_gate=off` in config.prop keeps the old init tracing.
- Once Zygote is injected the monitor disarms the gate and watches that Zygote (pidfd); when it exits, the gate is armed again at once, so the restarted Zygote is caught (one that slips through gets a live attach a few seconds later). While disarmed the kernel holds and counts nothing, so other programs that run `app_process` again cannot push the gate into its safe mode.
- Fail-safe in the kernel: a held task continues after 3 s on its own, closing the device (monitor exit or crash) lets everything go, and more than 5 counted gated execs in a minute switch the gate off for the boot (since KRILIKD 2026.12.07 only Zygote starts by init and execs not released in time count). The monitor then falls back to tracing init.
- **Stock GKI kernel** (android13-5.15 to android16-6.12): the same gate as a kernel module, built by KRILIKD-kernel's *Exec gate LKM* workflow. It is never in this ZIP and never downloaded: you copy `krilikd_exec_gate-<kmi>.ko` for your kernel to `/data/adb/krizygisk/exec_gate/`. Without that folder nothing changes. KriZygisk loads it in post-fs-data, only in a boot that starts Zygisk and only when no gate is there yet; after a boot that loaded it and did not complete it is not loaded again until you delete `exec_gate/blocked`. Any failure means init tracing as before. Not yet tested on a phone; see KRILIKD-kernel `docs/EXEC_GATE_LKM.md`.
- The Action button shows `exec_gate` or `ptrace_init` in its *Zygote caught by* row (with the module, `LKM:` and its result follow). Every other kernel keeps working as before.

## 🪝 PLT hooks for ZN modules

ZN modules hook imports through `pltHook`. KriZygisk keeps YukiPLT as the default engine, with ByteHook and LSPlt selectable in the WebUI, and makes the chain manager around them stricter:

| Case | Before | KriZygisk |
|:---|:---|:---|
| Two libraries in one APK | the second hook joined the first one's chain and its own GOT stayed unpatched | each load has its own chain |
| Library unloaded and loaded again | a new hook attached to the stale chain and never ran | the stale chain is dropped without writing; the hook is installed |
| Thread already inside a handler | could jump to a null original | the trampoline is filled before `*original` is published |
| Image LSPlt cannot match | request stayed queued with a dead pointer | matched in the same call or refused |
| Packed `DT_ANDROID_RELA` import | not found by LSPlt | found (LSPlt `a89012e`) |
| Anonymous / custom-linker image | opaque failure | explicit "unsupported" |

`loader/test/zn_hook_host` builds the real `zn_hook.cpp` with the real LSPlt and YukiPLT and runs 38 cases, plain and under ASan/UBSan. These are host tests, not a phone run. LSPlt's own two-`mremap` window during a first patch is a known upstream limit; YukiPLT, the default, has no such window.

## 🧪 Safe resetprop for OnePlus

KriZygisk does **not** apply `spoof.prop`, a file that rewrote bootloader, verified-boot, vbmeta, warranty, OEM-unlock and build properties at boot. An old `spoof.prop` stays on disk but is not read.

The only property writer is this fixed profile. It runs automatically, once per boot, on a supported OnePlus only (there is no switch any more):

| Key | Value | Written only if |
|:---|:---:|:---|
| `ro.debuggable` | `0` | it exists and differs |
| `ro.secure` | `1` | it exists and differs |
| `ro.adb.secure` | `1` | it exists and differs |
| `ro.force.debuggable` | `0` | it exists and differs |

- ✅ It runs once per boot from the boot-completed stage (Magisk: after `resetprop -w sys.boot_completed`), never before the boot is complete, never in KriZygisk's Safe mode, and never again in the same boot - a later change by another component is left alone; the next boot checks again. No waiting loop and no background process.
- ✅ At least two read-only system properties must agree that the device is a OnePlus; otherwise it writes nothing. Every model is marked *untested* until confirmed.
- ✅ It never creates a property, never rewrites a correct one, writes only when `resetprop` and `getprop` agree on the current value, and counts a write only when both read the target back.
- ❌ It never touches `ro.boot.*`, vbmeta, verified-boot, warranty, OEM-unlock, build identity or `persist.*`.
- ❌ It is **not** a way to hide root, Zygisk or an unlocked bootloader, or to pass attestation, banking or anti-cheat checks.

## 🤝 ASB + KriZygisk

KriZygisk is the Zygisk provider that [AutoSystemBoost](https://github.com/krilikd-factory/AutoSystemBoost) recognises by name:

- **Recognised exactly.** ASB's provider registry knows `zygisksu` + `KriZygisk`, so its Zygisk libraries are unparked for it without guessing.
- **Real runtime state.** ASB's device page and `asbdiag` read KriZygisk's documented status files and show running / partial / not running, the config watcher and safe resetprop. A file from a previous boot is reported as stale, not as current.
- **Less logging on every app launch.** Per-process hook and ZN-plan logs are debug-only in release builds; warnings and errors are kept.

Status contract 1 (read-only, fixed codes only), in the work directory `/data/system_de/nyazygisk/`. Every `*.status` file starts with `schema=1`; each is written atomically by the component that owns it, so a reader never sees half a file:

| File | Writer | Fields |
|:---|:---|:---|
| `module.prop` | monitor | `name=KriZygisk`, `monitor_status`, `monitor_stop_reason`, `zygote_<abi>_status`, `daemon_<abi>_status`, `daemon_<abi>_error`; `monitor_gate_fallback` when `/dev/krilikd_exec_gate` exists but is not used and init is traced instead: `open` (cannot be opened, e.g. SELinux), `protocol` (the gate does not speak protocol 1: `version 1` failed with something other than `EINVAL`), `refused` (`watch`/`arm` failed, e.g. kernel safe mode), or `no_node` when there is no gate node although the KRILIKD caps file (`/sys/kernel/krilikd/caps`, contract 1) lists `EXECGATE`; `zygote_32_status=unsupported` when a 32-bit Zygote started next to the 64-bit one (its apps run without modules; seen in ptrace mode, not with the exec gate) |
| `boot_guard.status` | boot guard | `state` (`armed` / `safe` / `rival`), `failed_boots`, `limit`, `rival` |
| `exec_gate_lkm` | boot guard | one line, no `schema`, only with `/data/adb/krizygisk/exec_gate`: `loaded <kmi>`, `builtin`, `off`, `blocked`, `unknown_kmi`, `missing <kmi>`, `failed <kmi>: <insmod error>`, `no_device <kmi>` |
| `kernel_hiding.status` | daemon | `mode`, `susfs`, `susfs_version`, `unmount_owner` (`kernel` / `krizygisk`) |
| `crash_protection.status` | daemon | `enabled`, `boot_id`, `suspended=` (one line per module) |
| `modules.status` | daemon | `reporter`, `module=<name>\|<result>` (one line per module); `dormant.<id>=1` for a module that created `/data/adb/modules/<id>/zygisk/dormant`: not loaded into apps from the next app launch, sleeping at its own request (not a failure; deleting the file wakes it) |
| `watcher.status` | daemon | `watcher_mode`, `watcher_watch_state`, `app_list_watch`, `magisk_db_watch` (Magisk only), `last_result`, `last_error`, counters, among them `wakeups` and `ignored` (config watcher thread wakeups and ignored events since the daemon started) |
| `safe-resetprop.status` | safe resetprop | `state`, `applied`, `already_ok`, `skipped_absent`, `errors` |
| `launch.status` | daemon | time KriZygisk spends per app start before the app is specialized, in µs, over the last `window` (at most 64) sampled starts (one start in sixteen reports): `samples` (total this boot), `window`, `median_us`, `p90_us`, `max_us`, `ipc_total` (requests the daemon served since it started), `status_writes` (status files it wrote since it started), `skipped_samples` (sampled starts that loaded no module without asking the daemon: no module is scoped to that app), `skip_publish_total` (times the daemon published that map again after a scope or module change); written for the first 4 samples, then once per 4, so it can lag by up to 3 samples |
| `monitor_mode` | monitor | one line, no `schema`: how Zygote is caught this boot. `exec_gate` (the KRILIKD kernel reports Zygote execs; init is not traced, though `monitor_status` still says `tracing`), `ptrace_init`, `ptrace_init_detached`, `ptrace_init_after_gate_safemode` |

Rules for readers: a missing file means that component did not run (not an error); unknown keys are ignored; a file older than this boot is stale. A new key is added without changing `schema`; removing a key or changing its meaning raises `schema`, and readers accept the current and the previous value. `status.json` is made on request only: `diagnostics.sh json` prints every file above as one JSON document (`schema` 1, `boot_id`, `boot_time`, then `files` with each file's keys and its `_mtime`, the one-line `monitor_mode` as `mode` and `exec_gate_lkm` as `state`; an `_mtime` older than `boot_time` is stale) and keeps the copy in the work directory. The `*.status` files stay the source; nothing updates `status.json` in the background.

Recommended on OnePlus: **KernelSU Next** + KriZygisk + ASB. APatch, Magisk and other KernelSU builds remain supported.

## 🕶 The DenyList explained

Systemless root mounts overlays instead of modifying partitions. The DenyList hides them by controlling each app's mount namespace.

| App state | Sees | Typical use |
|:---|:---|:---|
| **Granted root** | root + module mounts | apps that need root |
| **On the DenyList** | a clean namespace | apps that detect root |

KriZygisk unmounts root traces from **Zygote itself**, after a safety check that aborts if a module provides critical resources such as an overlay in `/product`. Otherwise it **switches** the forked app into a cached clean namespace with `setns`.

- **APatch / KernelSU:** enable **Umount modules** for the app.
- **Magisk:** use **Configure DenyList**.

> [!IMPORTANT]
> Keep Magisk's **Enforce DenyList** off. It is Magisk's own mechanism, separate from KriZygisk, and may conflict with it.

**Known limitation:** ZN modules can target any init-spawned process in Zygisk Next and ZNNext. KriZygisk intercepts only Zygote and `hyos_spawner`.

## 🛠 Building

Requires JDK 21, Android SDK 37 with NDK `27.2.12479018` and CMake 4.1.2.

```sh
./gradlew zipRelease zipDebug                  # -> module/build/outputs/release/KriZygisk-*.zip (+ .sha256)
loader/test/zygiskd_host/run.sh               # daemon contract + end-to-end protocol (host, plain + ASan/UBSan)
sh module/test/safe-resetprop/run.sh           # safe resetprop with a mock resetprop
node module/test/webui/run.js                  # WebUI in Chromium (Playwright)
loader/test/zn_hook_host/run.sh                # ZN pltHook with real LSPlt + YukiPLT (host, plain + ASan/UBSan)
```

## 💬 Support

| | Where to go |
|:---|:---|
| ❓ **Question** | Mention [@KRILIKD_AI](https://t.me/KRILIKD_AI) in the [KRILIKD FACTORY group](https://t.me/KRILIKD) or write to it in a private chat. |
| 🐞 **Bug** | Collect the log in the ASB WebUI (**Logs → Send logs**), or attach it in the bot's private chat or the [Bugs topic](https://t.me/KRILIKD/3); the bot answers with a log number. Then describe the bug in the GitHub Issues of the right project ([ASB](https://github.com/krilikd-factory/AutoSystemBoost/issues/new/choose) · [KriZygisk](https://github.com/krilikd-factory/KriZygisk/issues/new/choose) · [KRILIKD Kernel](https://github.com/krilikd-factory/KRILIKD-KERNEL/issues/new/choose)) and give that number. Never attach logs to a public issue. |
| 💡 **Idea** | The [Offers topic](https://t.me/KRILIKD/51) of the group. |
| 🔒 **Vulnerability** | Privately: **Report a vulnerability** on the Security tab of the affected repository ([ASB](https://github.com/krilikd-factory/AutoSystemBoost/security) · [KriZygisk](https://github.com/krilikd-factory/KriZygisk/security) · [KRILIKD Kernel](https://github.com/krilikd-factory/KRILIKD-KERNEL/security)), as [SECURITY.md](.github/SECURITY.md) says. Never in public. |

What a log contains, who can read it and how to delete it sooner: [log privacy](https://github.com/krilikd-factory/AutoSystemBoost/blob/main/docs/LOG_PRIVACY.md). The bot answers members of the group.

## ⭐ Support the project

KriZygisk is built and tested in my free time. If it is useful to you, you can support its development:

<p align="center">
  <a href="https://paypal.me/lugaru46"><img src="https://img.shields.io/badge/PayPal-Support-00457C?style=for-the-badge&logo=paypal&logoColor=white" alt="PayPal"></a>
  <a href="https://revolut.me/dmytroa6f7"><img src="https://img.shields.io/badge/Revolut-Support-191C1F?style=for-the-badge&logo=revolut&logoColor=white" alt="Revolut"></a>
</p>

<details>
<summary><b>🪙 Crypto</b> — BTC · ETH · USDT · USDC · SOL · GRAM</summary>

| Asset | Network | Address |
|:--|:--|:--|
| <img src="https://img.shields.io/badge/BTC-F7931A?style=flat-square&logo=bitcoin&logoColor=white" alt="BTC"> | Bitcoin | `3FFogzCGvtJJN4dpxE9QVh1LXJmfFW76ij` |
| <img src="https://img.shields.io/badge/ETH-627EEA?style=flat-square&logo=ethereum&logoColor=white" alt="ETH"> | Ethereum | `0x7ecB66B9F29919D05f602Ba849AB7fAacbe8787e` |
| <img src="https://img.shields.io/badge/USDT-26A17B?style=flat-square&logo=tether&logoColor=white" alt="USDT"> | TRON · TRC-20 | `TWfAxWvU5MRjm87Qsy8uXep7Z3AFAiATuo` |
| <img src="https://img.shields.io/badge/USDC-2775CA?style=flat-square&logo=circle&logoColor=white" alt="USDC"> | Solana | `Epvu3PZR3AVqKYpJeHzQm1WUnn22uM2bEkgmqePMX6tN` |
| <img src="https://img.shields.io/badge/SOL-9945FF?style=flat-square&logo=solana&logoColor=white" alt="SOL"> | Solana | `Epvu3PZR3AVqKYpJeHzQm1WUnn22uM2bEkgmqePMX6tN` |
| <img src="https://img.shields.io/badge/GRAM-0098EA?style=flat-square&logo=ton&logoColor=white" alt="GRAM"> | TON | `UQBj9WmZLqZA7kVU3prBM9gxrbr8d569RrrFD7qLe6FblONc` |

<sub>Send only the listed asset on the listed network — a transfer on another network will not arrive.</sub>
</details>

## 🙏 Credits

- [NeoZygisk](https://github.com/JingMatrix/NeoZygisk) by JingMatrix and [NyaZygisk](https://github.com/HSSkyBoy/NyaZygisk) by NkBe — the code KriZygisk builds on (Zygisk core, Zygisk Next API, trace cleanup).
- [Magisk](https://github.com/topjohnwu/Magisk) and [Zygisk Next](https://github.com/Dr-TSNG/ZygiskNext) — Zygisk and the ZN API.
- [ZNNext](https://github.com/VeryBaaad/ZNNext), [Dobby](https://github.com/LSPosed/Dobby), [rv64hook](https://github.com/eirv/riscv64-inline-hook), [YukiPLT](https://github.com/Rouyashiki/YukiPLT), [LSPlt](https://github.com/LSPosed/LSPlt), [xz-embedded](https://github.com/tukaani-project/xz-embedded).

KriZygisk is developed by [krilikd](https://github.com/krilikd). It grew from NyaZygisk, itself a fork of NeoZygisk; every original copyright notice is kept and their full commit history is on the branch [`history-2026-12-15`](https://github.com/krilikd-factory/KriZygisk/tree/history-2026-12-15), see [NOTICE](NOTICE). KriZygisk is not an upstream release and is not endorsed by the upstream authors. The base, upstream links and every intentional difference are in [UPSTREAM.md](UPSTREAM.md).

## ⚖️ License

[GNU General Public License v3.0](LICENSE), like NeoZygisk and NyaZygisk. The rules for the project's names and logos are in [NOTICE](NOTICE).
