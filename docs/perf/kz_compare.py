#!/usr/bin/env python3
"""Sum up kz_measure_<label>.txt files into one table per setting combination.

    python3 kz_compare.py kz_measure_*.txt

Each file is one boot. Rows are grouped by the KriZygisk settings the pass recorded
(anonymous_memory, custom_linker); a boot measured twice (same boot_id) counts once. For each
group: boots, median of the per-boot medians of Settings cold start, Zygote64 PSS, the
provider's own PSS and boot_progress_enable_screen. A difference smaller than the spread
inside one group is printed as "within spread", not as a win.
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
        elif m := re.match(r"zygote64 pid_pss_kb=(\d+)", line):
            d["zy64"].append(int(m.group(1)))
        elif m := re.match(r"proc '.*' pss_kb=(\d+)", line):
            d["prov"] += int(m.group(1))
    return d


def summarize(files):
    boots = {}
    for name, text in files:
        d = parse(text)
        key = (d["cfg"].get("anonymous_memory", "?"), d["cfg"].get("custom_linker", "?"))
        boots.setdefault(key, {})[d.get("boot") or name] = d
    out = []
    for key, bs in sorted(boots.items()):
        per = list(bs.values())
        cold = [statistics.median(b["cold"]) for b in per if b["cold"]]
        out.append({"anonymous_memory": key[0], "custom_linker": key[1], "boots": len(per),
                    "cold_ms": statistics.median(cold) if cold else None,
                    "cold_spread": (max(cold) - min(cold)) if len(cold) > 1 else None,
                    "zygote64_pss_kb": statistics.median([b["zy64"][0] for b in per if b["zy64"]] or [0]) or None,
                    "provider_pss_kb": statistics.median([b["prov"] for b in per]) or None,
                    "enable_screen_ms": statistics.median([b["enable_screen"] for b in per if "enable_screen" in b] or [0]) or None})
    return out


def table(rows):
    f = lambda v: "-" if v is None else f"{v:g}"
    lines = ["| anonymous_memory | custom_linker | boots | Settings cold start ms (spread) | Zygote64 PSS kB | provider PSS kB | enable_screen ms |",
             "|---|---|---|---|---|---|---|"]
    for r in rows:
        lines.append(f"| {r['anonymous_memory']} | {r['custom_linker']} | {r['boots']} | {f(r['cold_ms'])} ({f(r['cold_spread'])}) | "
                     f"{f(r['zygote64_pss_kb'])} | {f(r['provider_pss_kb'])} | {f(r['enable_screen_ms'])} |")
    few = [r for r in rows if r["boots"] < 3]
    if few:
        lines.append("\nFewer than 3 boots in: " + ", ".join(f"{r['anonymous_memory']}/{r['custom_linker']}" for r in few)
                     + " - not enough to choose a default.")
    if len(rows) > 1 and all(r["cold_ms"] is not None for r in rows):
        best, worst = min(rows, key=lambda r: r["cold_ms"]), max(rows, key=lambda r: r["cold_ms"])
        spread = max((r["cold_spread"] or 0) for r in rows)
        gap = worst["cold_ms"] - best["cold_ms"]
        lines.append(f"\nCold start gap {gap:g} ms vs largest in-group spread {spread:g} ms: "
                     + ("within spread - no winner on start time." if gap <= spread else
                        f"{best['anonymous_memory']}/{best['custom_linker']} is faster beyond the spread."))
    return "\n".join(lines)


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    print(table(summarize([(p, open(p, encoding="utf-8", errors="replace").read()) for p in sys.argv[1:]])))
