#!/usr/bin/env python3
"""Sum up kz_measure_<label>.txt files into one table per setting combination.

    python3 kz_compare.py kz_measure_*.txt

Each file is one boot. Rows are grouped by the label's provider part (the label up to the
first "_" or "-": krizygisk_1 and krizygisk_2 are one provider) and the KriZygisk settings the
pass recorded (anonymous_memory, custom_linker); a boot measured twice (same boot_id) counts
once. For each group: boots, then for Settings cold start, Zygote64 PSS, the provider's own
PSS, boot_progress_enable_screen and KriZygisk's launch.status median and p90 (K13) the median
over the boots with the spread (max - min between boots) next to it. A difference smaller than
the spread inside one group is printed as "within spread", not as a win. The table has the
columns of docs/perf/RESULTS_TEMPLATE.md.
"""
import re
import statistics
import sys


def parse(text):
    d = {"cold": [], "zy64": [], "prov": 0, "cfg": {}}
    for line in text.splitlines():
        m = re.match(r"config (\w+)=(\S+)", line)
        if m:
            d["cfg"][m.group(1)] = m.group(2)
        elif line.startswith("boot_id="):
            d["boot"] = line[8:].strip()
        elif line.startswith("boot_progress_enable_screen="):
            d["enable_screen"] = int(line.split("=")[1] or 0)
        elif m := re.match(r"settings_cold_start_ms run\d+=(\d+)$", line):
            d["cold"].append(int(m.group(1)))
        elif m := re.match(r"label=(\S+)", line):
            d["label"] = m.group(1)
        elif m := re.match(r"launch (median_us|p90_us)=(\d+)", line):
            d[m.group(1)] = int(m.group(2))
        elif m := re.match(r"zygote64 pid_pss_kb=(\d+)", line):
            d["zy64"].append(int(m.group(1)))
        elif m := re.match(r"proc '.*' pss_kb=(\d+)", line):
            d["prov"] += int(m.group(1))
    return d


COLS = (("cold_ms", "Settings cold start ms"), ("zygote64_pss_kb", "Zygote64 PSS kB"),
        ("provider_pss_kb", "provider PSS kB"), ("enable_screen_ms", "enable_screen ms"),
        ("launch_median_us", "launch median µs"), ("launch_p90_us", "launch p90 µs"))


def spread(values):
    """(median, max - min) of the per-boot values present, (None, None) without any."""
    v = [x for x in values if x is not None]
    if not v:
        return None, None
    return statistics.median(v), (max(v) - min(v)) if len(v) > 1 else None


def summarize(files):
    boots = {}
    for name, text in files:
        d = parse(text)
        provider = re.split(r"[_-]", d.get("label", ""), maxsplit=1)[0] or "?"
        key = (provider, d["cfg"].get("anonymous_memory", "?"), d["cfg"].get("custom_linker", "?"))
        boots.setdefault(key, {})[d.get("boot") or name] = d
    out = []
    for key, bs in sorted(boots.items()):
        per = list(bs.values())
        r = {"provider": key[0], "anonymous_memory": key[1], "custom_linker": key[2], "boots": len(per)}
        vals = {
            "cold_ms": [statistics.median(b["cold"]) if b["cold"] else None for b in per],
            "zygote64_pss_kb": [b["zy64"][0] if b["zy64"] else None for b in per],
            "provider_pss_kb": [b["prov"] or None for b in per],
            "enable_screen_ms": [b.get("enable_screen") for b in per],
            "launch_median_us": [b.get("median_us") for b in per],
            "launch_p90_us": [b.get("p90_us") for b in per],
        }
        for k, v in vals.items():
            r[k], r[k + "_spread"] = spread(v)
        out.append(r)
    return out


def table(rows):
    f = lambda v: "-" if v is None else f"{v:g}"
    head = "| provider | anonymous_memory | custom_linker | boots | " + " | ".join(
        f"{t} | spread" for _, t in COLS) + " |"
    lines = [head, "|" + "---|" * (4 + 2 * len(COLS))]
    for r in rows:
        lines.append(f"| {r['provider']} | {r['anonymous_memory']} | {r['custom_linker']} | {r['boots']} | "
                     + " | ".join(f"{f(r[k])} | {f(r[k + '_spread'])}" for k, _ in COLS) + " |")
    few = [r for r in rows if r["boots"] < 3]
    if few:
        lines.append("\nFewer than 3 boots in: " + ", ".join(
            f"{r['provider']} {r['anonymous_memory']}/{r['custom_linker']}" for r in few)
            + " - not enough to choose a default or to compare.")
    if len(rows) > 1 and all(r["cold_ms"] is not None and r["boots"] >= 3 for r in rows):
        best, worst = min(rows, key=lambda r: r["cold_ms"]), max(rows, key=lambda r: r["cold_ms"])
        sp = max((r["cold_ms_spread"] or 0) for r in rows)
        gap = worst["cold_ms"] - best["cold_ms"]
        lines.append(f"\nCold start gap {gap:g} ms vs largest in-group spread {sp:g} ms: "
                     + ("within spread - no winner on start time." if gap <= sp else
                        f"{best['provider']} {best['anonymous_memory']}/{best['custom_linker']} is faster beyond the spread."))
    return "\n".join(lines)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    print(table(summarize([(p, open(p, encoding="utf-8", errors="replace").read()) for p in sys.argv[1:]])))
