# Measuring KriZygisk against another provider on the phone

Nothing here is measured yet: host tests and the build ledger cannot say how KriZygisk compares
with BreZygisk (or any other provider) on a real OnePlus/ColorOS/KernelSU device. Until the pass
below has been run on the phone, every comparison is **not measured**.

Owner-run protocol (read-only; the owner installs, switches and reboots, nothing here does):

1. Install KriZygisk as the only Zygisk provider, reboot, wait 3 minutes after the lock screen.
2. `su -c sh /sdcard/Download/kz_measure.sh krizygisk 10`
3. Repeat step 1-2 two more times (three boots), keeping the result files.
4. Switch to the other provider (e.g. BreZygisk) as the only provider, same modules otherwise,
   reboot, and run steps 1-3 with the label `brezygisk`.
5. Compare medians: `boot_progress_enable_screen`, Zygote PSS, the provider's process PSS/RSS and
   Settings cold start. A difference smaller than the spread between the three boots of one
   provider is not a difference.
6. MeowZygisk works the same way with the label `meowzygisk`: its processes are named
   `zygiskd64` / `zygisk-ptrace64`, which the script already counts. Its installer marks
   KriZygisk for removal, and KriZygisk's installer stops while MeowZygisk is enabled, so switch
   by removing one and rebooting before installing the other. Then
   `python3 kz_compare.py kz_measure_krizygisk*.txt kz_measure_meowzygisk*.txt`: MeowZygisk has no
   KriZygisk settings, so its boots form the `unset / unset` row. No numbers exist yet.

What the script reads: boot event times, `/proc/<pid>/smaps_rollup` and `status` of Zygote and
of processes whose command line names zygiskd / zygisk-ptrace / zygisk-monitor, and
`am start -S -W` TotalTime of the system Settings app. What it does not read: serial, IMEI,
accounts, network identifiers, the package list.

## Choosing the v3.2 defaults: anonymous memory and the custom linker

The first install starts with `anonymous_memory=0` (since v4.8) and `custom_linker=1`. Whether that is the
right default is decided by numbers from the phone, not by expectation. The script records the
two settings and the boot it ran in, so every result file says what it measured.

1. In the KriZygisk WebUI set *Anonymous memory* and *Custom linker* to the combination under
   test (start with both on, then both off; one change per round), reboot, wait 3 minutes.
2. `su -c sh /sdcard/Download/kz_measure.sh <label> 10` with a label per boot
   (e.g. `krizygisk_on1`, `krizygisk_on2`, `krizygisk_off1`, ...: the part before the first `_`
   names the provider, the settings come from the file itself). Reboot between passes: settings apply only to
   apps started afterwards, and each boot is one sample.
3. Three boots per combination, then on a computer:
   `python3 kz_compare.py kz_measure_*.txt`
   It groups the files by provider and recorded settings, counts a boot once, and prints per
   group the median over the boots, each with its spread (max - min between boots): Settings cold
   start, Zygote64 PSS, the provider's own PSS, `boot_progress_enable_screen`, and KriZygisk's own
   injection time per app start (median and p90 from `launch.status`). A gap smaller than the
   spread is reported as "within spread": the default then stays as it is. It names a faster
   group only when every group has at least three boots.

Results go into a copy of [RESULTS_TEMPLATE.md](RESULTS_TEMPLATE.md) (same columns as the
script's table). A short instruction in Russian for the owner: [OWNER_RU.md](OWNER_RU.md).

## Why the defaults stay as they are (K14)

`custom_linker=1` stays the default of a first install: modules never enter the system linker's
solist (README, Settings). The reason is not speed, which has not been measured on a phone.

`anonymous_memory` is off on a first install since v4.8 (owner's decision, 22.12.2026). The reason
is not a measured speed gap either; it follows from what the switch does since v4.7:

- An app on the exclusion list never loads a module and libzygisk unmaps itself from it, so there
  is nothing for anonymous memory to hide there. That is where apps go that must not see the
  injection (on the owner's OnePlus 15 both Chunqiu detectors are there, and with anonymous memory
  off neither shows a Zygisk verdict).
- In an app that does run modules, anonymous memory copies every module into memory private to
  that process, where off maps the daemon's one memfd per module, shared by every process.
  `mem.<id>` in `modules.status` is the daemon's estimate of the per-process cost and includes the
  whole image when the switch is on.
- What off costs: in an app that runs modules, `/proc/self/maps` lists each module as a
  `/memfd:<per-boot name>-code-cache (deleted)` mapping.

Only a first install changes: an update or a reinstall over saved settings keeps `config.prop`,
whatever it says. Both stay user choices in the WebUI (README says what to turn off first if the
system UI fails to start). The emulator e2e job installs fresh, so it now runs with anonymous memory
off. A speed or memory figure for either default still needs the table above, with at least three
boots per combination on the same phone.

## What README may claim

Nothing in README says "fastest", "lightest" or "best" without a row of this table behind it.
The only measured comparison so far is the installed size against MeowZygisk v4 (README, "How it
compares"); start time and memory are **not measured**.
