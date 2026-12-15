#!/usr/bin/env bash
# Host test of the KRILIKD caps reader (loader/src/ptracer/krilikd_caps.hpp) over the kernel's
# shared samples: fixtures/ is a copy of KRILIKD-kernel docs/fixtures/krilikd (caps/*.txt and
# index.json, kept byte for byte; refresh both together). Plain and under ASan + UBSan.
#
#   run.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
CXX="${CXX:-clang++}"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_caps_host.XXXXXX")"
trap 'rm -rf "$OUT"' EXIT
FLAGS=(-std=c++20 -g -Wall -Wextra -Werror -I"$SRC/ptracer")
"$CXX" "${FLAGS[@]}" -O2 "$HERE/test_main.cpp" -o "$OUT/t"
"$CXX" "${FLAGS[@]}" -O1 -fsanitize=address,undefined -fno-sanitize-recover=all "$HERE/test_main.cpp" -o "$OUT/t_asan"
for t in t t_asan; do
    echo "== $t"
    (cd "$HERE/fixtures" && "$OUT/$t" caps/*.txt) > "$OUT/$t.out"
    python3 -I - "$HERE/fixtures/index.json" "$OUT/$t.out" <<'PY'
import json, sys
want = {e['file']: e for e in json.load(open(sys.argv[1]))['caps']}
got = {}
for line in open(sys.argv[2]):
    f, valid, contract, gate, sid = line.split()
    got[f] = (valid == '1', int(contract), gate == 'yes', None if sid == '-' else sid)
fail = 0
for f, e in sorted(want.items()):
    exp = (True, e['contract'], 'EXECGATE' in e['tokens'], e['stack_id']) if e['valid'] else (False, 0, False, None)
    ok = got.get(f) == exp
    fail += not ok
    print(('ok:   ' if ok else 'FAIL: ') + f + ('' if ok else ' got %s want %s' % (got.get(f), exp)))
extra = set(got) - set(want)
if extra:
    print('FAIL: samples missing from index.json: %s' % sorted(extra)); fail += 1
print('caps samples: %d passed, %d failed' % (len(want) - fail, fail))
sys.exit(1 if fail else 0)
PY
done
# The monitor reads it only after the gate node turned out missing, and says no_node.
grep -q 'krilikd_caps::load().execgate' "$SRC/ptracer/monitor_impl.cpp"
grep -q 'gate_fallback_ = "no_node"' "$SRC/ptracer/monitor_impl.cpp"
echo "krilikd_caps_host: ok"
