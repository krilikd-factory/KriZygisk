#!/usr/bin/env python3
"""Names the Zygote JNI table row for signatures read on a device.

Input: zygote-sigs.txt from a diagnostics report (diagnostics.sh sigs), one line per method:
    <method> <JNI signature> <known|none>
Output, per line: the method, the table variant(s) in loader/src/injector/jni_sigs.hpp with that
exact name and signature (or "none"), and the platforms in platforms.txt that declare it.
Two variants for one line means the signature is shared (AOSP "c" and OneUI "samsung_b");
jni_variants.hpp decides on the device which one is registered.

    python3 match.py report-*/zygote-sigs.txt
"""
import pathlib
import re
import sys

HERE = pathlib.Path(__file__).resolve().parent
SIGS = HERE.parent.parent / "src" / "injector" / "jni_sigs.hpp"
ROW = re.compile(r'\{"(\w+)", "([^"]+)", "(\w+)", "[^"]*"\}')


def table():
    rows = {}
    for name, sig, variant in ROW.findall(SIGS.read_text()):
        rows.setdefault((name, sig), []).append(variant)
    return rows


def platforms():
    out = {}
    for line in (HERE / "platforms.txt").read_text().splitlines():
        if line and not line.startswith("#"):
            plat, _, name, sig, _ = line.split("|")
            out.setdefault((name, sig), []).append(plat)
    return out


def main(paths):
    rows, plats = table(), platforms()
    bad = 0
    for path in paths or ["-"]:
        text = sys.stdin.read() if path == "-" else pathlib.Path(path).read_text()
        for line in text.splitlines():
            parts = line.split()
            if len(parts) < 2 or not parts[0].startswith("native"):
                continue
            key = (parts[0], parts[1])
            variants = rows.get(key)
            bad += variants is None
            print(f"{parts[0]} row={','.join(variants) if variants else 'none'} "
                  f"platforms={','.join(plats.get(key, [])) or '-'}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
