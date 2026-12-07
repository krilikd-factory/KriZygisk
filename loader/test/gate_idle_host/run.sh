#!/usr/bin/env bash
# Host test for when the monitor disarms the KRILIKD exec gate and arms it again
# (loader/src/ptracer/gate_idle.hpp); plain and under ASan + UBSan.
#
#   run.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../src" && pwd)"
CXX="${CXX:-clang++}"
OUT="$(mktemp -d "${TMPDIR:-/tmp}/kz_gate_idle_host.XXXXXX")"
trap 'rm -rf "$OUT"' EXIT
FLAGS=(-std=c++20 -g -Wall -Wextra -Werror -I"$SRC/ptracer")
"$CXX" "${FLAGS[@]}" -O2 "$HERE/test_main.cpp" -o "$OUT/t"
"$CXX" "${FLAGS[@]}" -O1 -fsanitize=address,undefined -fno-sanitize-recover=all "$HERE/test_main.cpp" -o "$OUT/t_asan"
echo "== plain"; "$OUT/t"
echo "== asan+ubsan"; "$OUT/t_asan"
# The monitor uses the policy where it disarms and re-arms the gate (static check).
MON="$SRC/ptracer/monitor_impl.cpp"
grep -q 'gate_idle::decide(s)' "$MON"
grep -q 'gate_idle::on_zygote_exit(gate_mode_, gate_idle_, tracing_state_ == TRACING)' "$MON"
grep -q 'gate_handler_.command("disarm")' "$MON"
grep -q 'gate_handler_.command("arm")' "$MON"
echo "monitor wiring: ok"
