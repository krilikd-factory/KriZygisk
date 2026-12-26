#!/bin/sh
# Rebuilds /banner.png from banner.svg: Chromium render, then palette.py (256 colours; the mark and the
# coloured base pairs are small, so they are counted again). usage: sh docs/banner/render.sh
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd); OUT="$HERE/../../banner.png"; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
node "$HERE/render.js" "$HERE/banner.svg" "$T/rgb.png"
python3 -I "$HERE/palette.py" "$T/rgb.png" "$OUT" 1294,307,200,226 "#FFD166" "#FF658D" "#63CFFF" "#C38AFF"
ls -l "$OUT"
