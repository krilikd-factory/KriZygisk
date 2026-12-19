#!/usr/bin/env python3
"""Installed-size budget of the KriZygisk release ZIP.

Counts what stays in the module directory after customize.sh has run, per ABI, not the
ZIP size: the files customize.sh extracts into $MODPATH (read from customize.sh itself, so
the check follows the installer), the WebUI (webroot/* without *.sha256) and sepolicy.rule.
Each total is compared with the pinned baseline.json next to this script.

    check.py RELEASE.zip|DIR        fail if any ABI's installed bytes or 4 KiB blocks grew
    check.py RELEASE.zip --update   rewrite baseline.json (refused if a total grows,
                                    unless KZ_SIZE_ALLOW_GROWTH=1 is set on purpose)

Bytes are the file sizes; blocks are each file rounded up to 4 KiB, which is what ext4 and
f2fs on a phone usually allocate (the space a manager reports can differ by filesystem).
Per-file growth that is paid for elsewhere in the same ABI is reported, not refused.
"""
import hashlib
import json
import os
import re
import sys
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
BASELINE = os.path.join(HERE, 'baseline.json')
CUSTOMIZE = os.path.join(HERE, '..', '..', 'src', 'customize.sh')
BLOCK = 4096
# Extracted only when DEBUG=true (customize.sh): never in the release ZIP this budget measures.
DEBUG_ONLY = {'autodiag.sh'}

# ABI directory in the ZIP -> the name customize.sh's $ARCH branch uses (for the report only).
ABIS = ('arm64-v8a', 'armeabi-v7a', 'x86_64', 'riscv64')


def installer_rules(text):
    """(common files, {abi: [files]}) that customize.sh puts into $MODPATH."""
    common, per_abi = [], {a: [] for a in ABIS}
    for m in re.finditer(r'''extract\s+"\$ZIPFILE"\s+'([^']+)'\s+"(\$[A-Z_]+)''', text):
        name, dest = m.group(1), m.group(2)
        abi = next((a for a in ABIS if '/%s/' % a in name), None)
        if abi:
            if dest != '$MODPATH':
                raise SystemExit('customize.sh: %s goes to %s, expected $MODPATH' % (name, dest))
            per_abi[abi].append(name)
        elif name in DEBUG_ONLY:
            continue
        elif dest == '$MODPATH':
            common.append(name)
    # sepolicy.rule is extracted to $TMPDIR for ksud's check, then moved into the module.
    if re.search(r'mv\s+"\$TMPDIR/sepolicy\.rule"\s+"\$MODPATH"', text):
        common.append('sepolicy.rule')
    if not re.search(r'''unzip\s+-o\s+"\$ZIPFILE"\s+"webroot/\*"\s+-x\s+"\*\.sha256"\s+-d\s+"\$MODPATH"''', text):
        raise SystemExit('customize.sh: the webroot extraction changed; update size_budget/check.py')
    # Anything else unpacked into the module would be missed: refuse rather than undercount.
    for m in re.finditer(r'''unzip[^\n]*-d\s+"\$MODPATH''', text):
        if 'webroot/*' not in m.group(0):
            raise SystemExit('customize.sh: unknown unzip into $MODPATH: ' + m.group(0))
    for a in ABIS:
        # kzd (the daemon), libzygisk.so, libzygisk_ptrace.so and libsys_bridge.so (the init bridge).
        if len(per_abi[a]) != 4:
            raise SystemExit('customize.sh: expected 4 binaries for %s, found %s' % (a, per_abi[a]))
    if len(common) < 10:
        raise SystemExit('customize.sh: only %d common files found; the parser is out of date' % len(common))
    return common, per_abi


def installed(zip_path, rules):
    common, per_abi = rules
    if os.path.isdir(zip_path):  # an unpacked ZIP, as CI uploads it
        sizes = {}
        for root, _, names in os.walk(zip_path):
            for n in names:
                full = os.path.join(root, n)
                sizes[os.path.relpath(full, zip_path).replace(os.sep, '/')] = os.path.getsize(full)
    else:
        with zipfile.ZipFile(zip_path) as z:
            sizes = {i.filename: i.file_size for i in z.infolist() if not i.is_dir()}
    missing = [f for f in common + sum(per_abi.values(), []) if f not in sizes]
    if missing:
        raise SystemExit('the ZIP lacks files customize.sh installs: %s' % missing)
    web = {f: s for f, s in sizes.items() if f.startswith('webroot/') and not f.endswith('.sha256')}
    if not web:
        raise SystemExit('the ZIP has no webroot/')
    out = {}
    for abi in ABIS:
        files = {f: sizes[f] for f in common}
        files.update(web)
        for f in per_abi[abi]:
            files[f] = sizes[f]
        out[abi] = files
    return out


IMAGE_EXT = ('.png', '.jpg', '.jpeg', '.webp')


def image_mismatches(zip_path):
    """Images under src/ that the ZIP does not carry byte for byte (a text filter in the
    build once turned webroot/icon.png into undecodable bytes)."""
    src = os.path.normpath(os.path.join(HERE, '..', '..', 'src'))
    bad = []
    for root, _, names in os.walk(src):
        for n in names:
            if not n.lower().endswith(IMAGE_EXT):
                continue
            rel = os.path.relpath(os.path.join(root, n), src).replace(os.sep, '/')
            with open(os.path.join(root, n), 'rb') as f:
                want = hashlib.sha256(f.read()).hexdigest()
            if os.path.isdir(zip_path):
                full = os.path.join(zip_path, rel)
                got = hashlib.sha256(open(full, 'rb').read()).hexdigest() if os.path.isfile(full) else None
            else:
                with zipfile.ZipFile(zip_path) as z:
                    got = hashlib.sha256(z.read(rel)).hexdigest() if rel in z.namelist() else None
            if got != want:
                bad.append(rel + (' missing' if got is None else ' differs from its source'))
    return bad


def totals(files):
    return sum(files.values()), sum((s + BLOCK - 1) // BLOCK for s in files.values())


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    zip_path, update = argv[1], '--update' in argv[2:]
    with open(CUSTOMIZE, encoding='utf-8') as f:
        rules = installer_rules(f.read())
    now = installed(zip_path, rules)
    broken = image_mismatches(zip_path)
    if broken:
        print('::error::images not shipped as they are: ' + ', '.join(broken))
        return 1
    base = {}
    if os.path.exists(BASELINE):
        with open(BASELINE, encoding='utf-8') as f:
            base = json.load(f)

    lines, grew = [], []
    lines.append('| ABI | baseline bytes | now bytes | Δ bytes | baseline 4K blocks | now 4K blocks |')
    lines.append('|---|---:|---:|---:|---:|---:|')
    notes = []
    for abi in ABIS:
        nb, nk = totals(now[abi])
        b = base.get(abi, {})
        bb, bk = totals(b) if b else (None, None)
        if b and (nb > bb or nk > bk):
            grew.append(abi)
        d = '' if bb is None else '%+d' % (nb - bb)
        lines.append('| %s | %s | %d | %s | %s | %d |' % (abi, bb if bb is not None else '-', nb, d,
                                                       bk if bk is not None else '-', nk))
        for f in sorted(set(b) | set(now[abi])):
            o, n = b.get(f), now[abi].get(f)
            if o != n and b:
                notes.append('%s %s: %s -> %s' % (abi, f, o if o is not None else 'new',
                                                   n if n is not None else 'removed'))
    report = '\n'.join(['### KriZygisk installed size (release)', ''] + lines)
    if notes:
        report += '\n\nChanged files:\n' + '\n'.join('- ' + x for x in notes[:80])
    print(report)
    summary = os.environ.get('GITHUB_STEP_SUMMARY')
    if summary:
        with open(summary, 'a', encoding='utf-8') as f:
            f.write(report + '\n')

    if update:
        if grew and os.environ.get('KZ_SIZE_ALLOW_GROWTH') != '1':
            print('refused: the installed size grew for %s (set KZ_SIZE_ALLOW_GROWTH=1 only on the '
                  "owner's decision)" % ', '.join(grew))
            return 1
        with open(BASELINE, 'w', encoding='utf-8') as f:
            json.dump(now, f, indent=1, sort_keys=True)
            f.write('\n')
        print('baseline.json updated')
        return 0
    if not base:
        print('no baseline.json: run with --update once')
        return 1
    if grew:
        print('::error::KriZygisk installed size grew for %s; pay for it elsewhere or get the '
              "owner's decision" % ', '.join(grew))
        return 1
    print('installed size: not larger than the baseline for any ABI')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
