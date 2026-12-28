#!/usr/bin/env python3
"""A render to a 256-colour PNG with Floyd-Steinberg dithering and no metadata.

usage: python3 -I docs/banner/palette.py IN.png OUT.png X,Y,W,H [COLOUR ...]

The box is the mark: small on the picture, so its gold would turn grey in a palette picked by area. It is
counted several times when the palette is picked, and so is every COLOUR named after it.
PIL dithers only towards a palette it is given, hence the two steps.
"""
import sys

from PIL import Image

src, out, box, *swatches = sys.argv[1:]
im = Image.open(src).convert("RGB")
x, y, w, h = (int(v) for v in box.split(","))
mark = im.crop((x, y, x + w, y + h))
rows = 2 * h + (200 if swatches else 0)
sheet = Image.new("RGB", (im.width, im.height + rows))
sheet.paste(im, (0, 0))
for row in range(2):
    for left in range(0, im.width, w):
        sheet.paste(mark, (left, im.height + row * h))
for i, colour in enumerate(swatches):
    step = im.width // len(swatches)
    sheet.paste(colour, (i * step, im.height + 2 * h, (i + 1) * step, im.height + rows))
pal = sheet.quantize(colors=256, method=Image.Quantize.MEDIANCUT, kmeans=2)
im.quantize(palette=pal, dither=Image.Dither.FLOYDSTEINBERG).save(out, optimize=True)
