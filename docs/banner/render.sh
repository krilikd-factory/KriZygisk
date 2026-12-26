#!/bin/sh
# Rebuilds /banner.png from banner.svg: Chromium render, then a 256-colour palette with
# Floyd-Steinberg dithering and no metadata (PIL dithers only towards a palette it is given). usage: sh docs/banner/render.sh
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd); OUT="$HERE/../../banner.png"; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
node "$HERE/render.js" "$HERE/banner.svg" "$T/rgb.png"
python3 -I - "$T/rgb.png" "$OUT" <<'PY'
import sys
from PIL import Image
im = Image.open(sys.argv[1]).convert("RGB")
pal = im.quantize(colors=256, method=Image.Quantize.MEDIANCUT, kmeans=2)
q = im.quantize(palette=pal, dither=Image.Dither.FLOYDSTEINBERG)
q.save(sys.argv[2], optimize=True)
PY
ls -l "$OUT"
