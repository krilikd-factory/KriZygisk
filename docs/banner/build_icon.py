#!/usr/bin/env python3
"""The KriZygisk mark: square and compasses with a double helix where the letter G stands.

usage: python3 docs/banner/build_icon.py            (from anywhere; needs Pillow and node with playwright)

Writes module/src/webroot/icon.svg (the drawing; not in the module ZIP, the release notes and the brand kit
of AutoSystemBoost read it) and icon.png next to it (what the managers and the WebUI header show). icon.png is
a WebP under a .png name: decoders go by the content, and it is a third of the size of a PNG.

The frame - dark square, halo, emerald hexagon with a gold rim - is the one of the marks of KRINTEGRITY and
KriSUSFS, so the three read as one family. The helix is computed, not drawn by hand: two round strands half a
turn apart, a gold and a pearl one, seen a little from above. Each strand is a row of short pieces, every piece
shaded by its depth and by how it faces the light from the upper left; the far halves are painted first, then
the base pairs, then the near halves.
"""
import io
import math
import pathlib
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
WEBROOT = HERE.parents[1] / "module" / "src" / "webroot"
PNG_SIZE, PNG_QUALITY, PNG_ZOOM = 144, 54, 1.2  # the mark is drawn larger than in the SVG: lists show it at 40-50 dp

FRAME = """<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 256">
  <defs>
    <radialGradient id="bg" cx="50%" cy="42%" r="72%">
      <stop offset="0" stop-color="#0f4a38"/><stop offset=".6" stop-color="#072a20"/><stop offset="1" stop-color="#03130e"/>
    </radialGradient>
    <linearGradient id="badge" x1="60" y1="46" x2="196" y2="212" gradientUnits="userSpaceOnUse">
      <stop offset="0" stop-color="#4af0bf"/><stop offset=".5" stop-color="#17c796"/><stop offset="1" stop-color="#0a7f60"/>
    </linearGradient>
    <linearGradient id="gold" x1="0" y1="0" x2="1" y2="1">
      <stop offset="0" stop-color="#ffefb8"/><stop offset=".5" stop-color="#e7bf6a"/><stop offset="1" stop-color="#b9862f"/>
    </linearGradient>
    <linearGradient id="gloss" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0" stop-color="#fff" stop-opacity=".5"/><stop offset="1" stop-color="#fff" stop-opacity="0"/>
    </linearGradient>
    <radialGradient id="halo" cx="50%" cy="50%" r="50%">
      <stop offset="0" stop-color="#19e6a8" stop-opacity=".55"/><stop offset="1" stop-color="#19e6a8" stop-opacity="0"/>
    </radialGradient>
    <filter id="soft" x="-60%" y="-60%" width="220%" height="220%"><feGaussianBlur stdDeviation="8"/></filter>
    <filter id="drop" x="-40%" y="-40%" width="180%" height="180%">
      <feDropShadow dx="0" dy="3" stdDeviation="4" flood-color="#021a12" flood-opacity=".55"/>
    </filter>
  </defs>

  <rect width="256" height="256" fill="url(#bg)"/>
  <g stroke="#1fe6ab" stroke-opacity=".14" stroke-width="2" fill="none">
    <path d="M0 64 C60 64 60 104 128 104 S196 64 256 64"/>
    <path d="M0 192 C60 192 60 152 128 152 S196 192 256 192"/>
  </g>
  <circle cx="128" cy="128" r="94" fill="url(#halo)" filter="url(#soft)"/>

  <!-- hexagon badge (emerald, gold rim, top gloss) -->
  <g filter="url(#drop)">
    <path d="M128 44 L202 86 L202 170 L128 212 L54 170 L54 86 Z" fill="url(#badge)"/>
  </g>
  <path d="M128 44 L202 86 L202 170 L128 212 L54 170 L54 86 Z" fill="none" stroke="url(#gold)" stroke-width="5" stroke-linejoin="round"/>
  <path d="M128 50 L196 89 L196 118 L60 118 L60 89 Z" fill="url(#gloss)"/>"""

INK = "#02160f"
RAMP = {  # shadow -> body -> light -> glint
    "gold": ("#4a2f0a", "#9a6a22", "#e0b45c", "#ffe9a8", "#fffbea"),
    "pearl": ("#0c3a2d", "#4fae92", "#c4f5e5", "#ffffff", "#ffffff"),
    "jade": ("#033527", "#0c8f6a", "#3ee6b0", "#c9ffec", "#ffffff"),
}


def ramp(name, v):
    """The colour of a material at brightness v (0..1)."""
    stops = RAMP[name]
    v = max(0, min(.999, v)) * (len(stops) - 1)
    a, b, t = stops[int(v)], stops[int(v) + 1], v - int(v)
    return "#" + "".join(f"{round(int(a[i:i + 2], 16) * (1 - t) + int(b[i:i + 2], 16) * t):02x}" for i in (1, 3, 5))


def helix(cx, cy, radius, height, width, turns=1.0, pitch=7, start=90, pairs=9, rod=4.4, steps=22):
    tilt = math.radians(pitch)

    def angle(t, phase):
        return math.radians(start + phase) + 2 * math.pi * turns * t

    def point(t, phase, r=radius):
        a = angle(t, phase)
        y, z = -height / 2 + height * t, r * math.sin(a)
        return cx + r * math.cos(a), cy + y * math.cos(tilt) + z * math.sin(tilt)

    def depth(t, phase):                       # -1 far .. 1 near
        return math.sin(angle(t, phase))

    far, near = [], []
    ts = [i / int(steps * turns * 2) for i in range(int(steps * turns * 2) + 1)]
    for phase, name in ((0, "gold"), (180, "pearl")):
        runs, run, side = [], [], None          # the strand cut where it passes from the near side to the far one
        for t in ts:
            s = depth(t, phase) >= -1e-6
            if side is None or s == side:
                run.append(t)
            else:
                runs.append((side, run))
                run = [run[-1], t]
            side = s
        runs.append((side, run))
        for side, run in runs:
            if len(run) < 2:
                continue
            ps = [point(t, phase) for t in run]
            outline = "M" + "L".join(f"{x:.1f} {y:.1f}" for x, y in ps)
            layers = [[], [], []]              # body, lit side, glint
            for i in range(len(run) - 1):
                (x0, y0), (x1, y1) = ps[i], ps[i + 1]
                z = depth((run[i] + run[i + 1]) / 2, phase)
                long = math.hypot(x1 - x0, y1 - y0) or 1
                nx, ny = (y1 - y0) / long, -(x1 - x0) / long
                if nx * -.6 + ny * -.8 < 0:     # the side turned to the light
                    nx, ny = -nx, -ny
                facing = max(0, nx * -.6 + ny * -.8)
                v, w = .34 + .20 * z + .10 * facing, width * (1 + .2 * z)
                for layer, off, sw, tone, op in ((layers[0], 0, w, v - .14, 1), (layers[1], w * .10, w * .66, v + .10, 1),
                                                 (layers[2], w * .20, w * .22, min(.99, v + .38),
                                                  .35 + .65 * max(0, (z + 1) / 2) * (.4 + .6 * facing))):
                    layer.append(f'<path d="M{x0 + nx * off:.1f} {y0 + ny * off:.1f}L{x1 + nx * off:.1f} {y1 + ny * off:.1f}" '
                                 f'stroke="{ramp(name, tone)}" stroke-width="{sw:.1f}"' + (f' stroke-opacity="{op:.2f}"' if op < 1 else "") + "/>")
            (near if side else far).append(
                f'<path d="{outline}" stroke="{INK}" stroke-opacity="{.85 if side else .6}" '
                f'stroke-width="{width * (1.3 if side else 1.02):.1f}" stroke-linejoin="round" stroke-linecap="butt"/>'
                + "".join("".join(layer) for layer in layers))
    middle = []
    for k in range(pairs):
        t = (k + .5) / pairs
        a, b = point(t, 0, radius * .98), point(t, 180, radius * .98)
        if math.hypot(a[0] - b[0], a[1] - b[1]) < width * 1.5:
            continue                            # edge on: the strands hide the pair
        m = ((a[0] + b[0]) / 2, (a[1] + b[1]) / 2)
        for p, q, name in ((a, m, ("gold", "jade")[k % 2]), (m, b, ("jade", "gold")[k % 2])):
            for sw, colour, off in ((rod + 2, INK, 0), (rod, ramp(name, .40), 0), (rod * .36, ramp(name, .80), -rod * .2)):
                middle.append(f'<path d="M{p[0]:.1f} {p[1] + off:.1f}L{q[0]:.1f} {q[1] + off:.1f}" stroke="{colour}" stroke-width="{sw:.1f}"/>')
        middle.append(f'<circle cx="{m[0]:.1f}" cy="{m[1]:.1f}" r="{rod * .62:.1f}" fill="#fff3cf"/>')
    return '<g fill="none" stroke-linecap="round">' + "".join(far + middle + near) + "</g>"


def bar(d, w):
    """A gold rod with a dark edge and a light line along it."""
    return (f'<path d="{d}" stroke="#042a1f" stroke-width="{w + 4.5}" stroke-opacity=".55"/>'
            f'<path d="{d}" stroke="url(#gold)" stroke-width="{w}"/>'
            f'<path d="{d}" stroke="#fff3cf" stroke-width="{w * .24:.1f}" stroke-opacity=".6"/>')


def icon():
    return f"""{FRAME}
  <!-- dark backing for contrast -->
  <ellipse cx="128" cy="130" rx="46" ry="64" fill="#032018" opacity=".5" filter="url(#soft)"/>
  <!-- the square, the compasses -->
  <g fill="none" stroke-linecap="round" stroke-linejoin="round" filter="url(#drop)">{bar("M66 134 L128 193 L190 134", 6)}{bar("M128 58 L80 176 M128 58 L176 176", 5.5)}</g>
  <!-- the double helix, where the G stands -->
  <g filter="url(#drop)">{helix(128, 134, 21, 88, 10.5)}</g>
  <!-- the hinge -->
  <g filter="url(#drop)"><circle cx="128" cy="60" r="9.5" fill="url(#gold)" stroke="#042a1f" stroke-opacity=".55" stroke-width="1.5"/><circle cx="128" cy="60" r="3.6" fill="#06271c"/></g>
</svg>
"""


# ---- the mark on a bigger picture (build_svg.py)
def mark(prefix="mk-"):
    """The inside of the mark's <svg> (256 x 256) without its dark square and the two lines on it."""
    import re
    body = icon()
    body = body[body.index("<defs>"):body.rindex("</svg>")]
    body, n = re.subn(r'<rect width="256" height="256" fill="url\(#bg\)"/>\s*<g stroke="#1fe6ab".*?</g>', "", body, flags=re.S)
    assert n == 1, "the background of the mark was not found"
    body = re.sub(r'id="([^"]+)"', lambda m: f'id="{prefix}{m.group(1)}"', body)
    return re.sub(r"url\(#([^)]+)\)", lambda m: f"url(#{prefix}{m.group(1)})", body)


HEXAGON = (153, 173)           # width and height of the hexagon with its rim, centred at 128, 128


def place(cx, cy, height):
    """The mark with its hexagon `height` px high, centred at (cx, cy)."""
    return f'<g transform="translate({cx:g} {cy:g}) scale({height / HEXAGON[1]:.4f}) translate(-128 -128)">{mark()}</g>'


SHOT = r"""
const { chromium } = require('playwright'); const fs = require('fs');
(async () => {
  const [svg, out, size, zoom] = process.argv.slice(1); const b = await chromium.launch();
  const p = await b.newPage({ viewport: { width: +size, height: +size }, deviceScaleFactor: 1 });
  await p.setContent(`<body style="margin:0;background:#03130e;overflow:hidden"><img src="data:image/svg+xml;base64,${fs.readFileSync(svg).toString('base64')}" style="display:block;width:${size}px;height:${size}px;transform:scale(${zoom})"></body>`);
  await p.waitForTimeout(200); await p.screenshot({ path: out }); await b.close();
})();"""


def main():
    from PIL import Image
    svg, png = WEBROOT / "icon.svg", WEBROOT / "icon.png"
    svg.write_text(icon(), encoding="utf-8")
    with tempfile.TemporaryDirectory() as tmp:
        shot = pathlib.Path(tmp) / "icon.png"
        subprocess.run(["node", "-e", SHOT, str(svg), str(shot), str(PNG_SIZE), str(PNG_ZOOM)], check=True)
        out = io.BytesIO()
        Image.open(shot).convert("RGB").save(out, "WEBP", quality=PNG_QUALITY, method=6)
    png.write_bytes(out.getvalue())
    print(svg.name, svg.stat().st_size, "bytes;", png.name, f"{PNG_SIZE}x{PNG_SIZE}", png.stat().st_size, "bytes")


if __name__ == "__main__":
    sys.exit(main())
