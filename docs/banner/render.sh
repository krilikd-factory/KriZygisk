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
# the coloured base pairs are small: they are counted again when the palette is picked, or they turn grey
sheet = Image.new("RGB", (im.width, im.height + 200)); sheet.paste(im, (0, 0))
for i, c in enumerate(("#FFD166", "#FF658D", "#63CFFF", "#C38AFF")):
    sheet.paste(c, (i * 418, im.height, (i + 1) * 418, im.height + 200))
pal = sheet.quantize(colors=256, method=Image.Quantize.MEDIANCUT, kmeans=2)
q = im.quantize(palette=pal, dither=Image.Dither.FLOYDSTEINBERG)
q.save(sys.argv[2], optimize=True)
PY
ls -l "$OUT"
