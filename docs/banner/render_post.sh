#!/bin/sh
# Rebuilds docs/assets/banner-post.png (the Telegram release banner) from build_post.py:
# Chromium render, then a 256-colour palette with Floyd-Steinberg dithering (PIL), no metadata.
# usage: sh docs/banner/render_post.sh
set -eu
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd); OUT="$HERE/../assets/banner-post.png"; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
python3 -I "$HERE/build_post.py" > "$T/p.html"
node -e '
const { chromium } = require("playwright"); const fs = require("fs");
(async () => {
  const b = await chromium.launch(); const p = await b.newPage({ viewport: { width: 1672, height: 941 }, deviceScaleFactor: 1 });
  await p.setContent(fs.readFileSync(process.argv[1], "utf8")); await p.evaluate(() => document.fonts.ready); await p.waitForTimeout(200);
  await p.screenshot({ path: process.argv[2] }); await b.close();
})();' "$T/p.html" "$T/rgb.png"
python3 -I - "$T/rgb.png" "$OUT" <<'PY'
import sys
from PIL import Image
Image.open(sys.argv[1]).convert("RGB").quantize(colors=256, method=Image.Quantize.FASTOCTREE, dither=Image.Dither.FLOYDSTEINBERG).save(sys.argv[2], optimize=True)
PY
ls -l "$OUT"
