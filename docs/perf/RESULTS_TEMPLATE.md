# KriZygisk on the phone: results (template)

Copy this file, fill it from `python3 kz_compare.py kz_measure_*.txt`, and keep the result files
next to it. Every value below is **not measured** until a run fills it; do not put a number here
that no result file holds. "spread" is max - min between the boots of one row; a difference
between rows smaller than the larger spread is no difference.

Device: _model, Android version, kernel, root manager (no serial, no IMEI, no account)_
KriZygisk version: _vX.Y (versionCode)_ · Other modules: _same set for every row_
Date: _YYYY-MM-DD_ · Boots per row: _≥3_ · Settings starts per boot: _10_

| provider | anonymous_memory | custom_linker | boots | Settings cold start ms | spread | Zygote64 PSS kB | spread | provider PSS kB | spread | enable_screen ms | spread | launch median µs | spread | launch p90 µs | spread |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| krizygisk | 1 | 1 | not measured | not measured | - | not measured | - | not measured | - | not measured | - | not measured | - | not measured | - |
| krizygisk | 0 | 0 | not measured | not measured | - | not measured | - | not measured | - | not measured | - | not measured | - | not measured | - |
| brezygisk | unset | unset | not measured | not measured | - | not measured | - | not measured | - | not measured | - | - | - | - | - |
| meowzygisk | unset | unset | not measured | not measured | - | not measured | - | not measured | - | not measured | - | - | - | - | - |

`launch median/p90` is KriZygisk's own time per sampled app start (from `launch.status`, K13);
other providers have no such file, so their cells stay "-".

Conclusion: _"within spread" or "<row> is faster/smaller beyond the spread", as kz_compare.py
prints it; nothing else._
