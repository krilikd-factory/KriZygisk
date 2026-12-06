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

The first install starts with `anonymous_memory=1` and `custom_linker=1`. Whether that is the
right default is decided by numbers from the phone, not by expectation. The script records the
two settings and the boot it ran in, so every result file says what it measured.

1. In the KriZygisk WebUI set *Anonymous memory* and *Custom linker* to the combination under
   test (start with both on, then both off; one change per round), reboot, wait 3 minutes.
2. `su -c sh /sdcard/Download/kz_measure.sh <label> 10` with a label per boot
   (e.g. `on_1`, `on_2`, `on_3`, `off_1`, ...). Reboot between passes: settings apply only to
   apps started afterwards, and each boot is one sample.
3. Three boots per combination, then on a computer:
   `python3 kz_compare.py kz_measure_*.txt`
   It groups the files by the recorded settings, counts a boot once, and prints the median Settings
   cold start (with the spread between boots), Zygote64 PSS, the provider's own PSS and
   `boot_progress_enable_screen` per combination. A gap smaller than the spread is reported as
   "within spread": the default then stays as it is.
