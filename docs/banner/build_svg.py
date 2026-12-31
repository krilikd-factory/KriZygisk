#!/usr/bin/env python3
"""Writes banner.svg (the source of /banner.png, the module card cover). SukiSU Nova draws it behind the
whole card, cropped around its centre, so the name and the icon stand where the card has no text: the
icon in the top between the author line and the switch, the name in the row between the buttons.
preview.js checks that on both looks of the card. The manager lays a veil of 92% to 45% over the picture
and only broad, light shapes are left of it, so on the card the letters are wide and near white, a lit aura and rays stand behind the icon,
and the helix is heavier than on the GitHub banner. The double helix is generated here: two strands half a turn apart, rungs between
them, the strand in front drawn brighter.
usage: python3 docs/banner/build_svg.py > docs/banner/banner.svg

--github writes the GitHub README banner instead (docs/banner/github.svg, rendered to
docs/assets/banner-github.png): not the module card, so nothing has to clear card text. It is
laid out like the ASB and KRILIKD banners: the name centred at the top with a subtitle under it,
the icon in the middle of the helix, on a crossing of the strands.
usage: python3 docs/banner/build_svg.py --github > docs/banner/github.svg"""
import math, os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))     # python3 -I leaves it out
from build_icon import HEXAGON, place
GITHUB = "--github" in sys.argv or "--post" in sys.argv
POST = "--post" in sys.argv     # Telegram release banner: the GitHub layout, helix and icon raised for the pills
W, H = 1672, 941
NAME_STRETCH = 1.3                                        # vertical only, around the baseline
NAME_X, NAME_SIZE, NAME_SPACING = 571, 129, -3
NAME_BASE, SUB_BASE, SUB_SIZE = 642, 708, 38               # baselines of the name and of the line under it
NAME_W, NAME_TOP, NAME_H = 586, 520, 198                   # the box of both lines, for preview.js
ICON_CX, ICON_CY, ICON_H = 864, 315, 194                   # the mark, on the axis of the name: centre and height of its hexagon
ICON_W = round(ICON_H * HEXAGON[0] / HEXAGON[1])
ICON_X, ICON_Y = ICON_CX - ICON_W // 2, ICON_CY - ICON_H // 2    # its box, for preview.js
HY, AMP, PERIOD = (585 if POST else 690 if GITHUB else 704), 92, 420   # helix centre line (the card: under the description), amplitude, length of one turn

RUNG, GLOW, BACK, FRONT = (5, 14, 8, 9) if GITHUB else (8, 22, 13, 15)        # line widths of the helix
BACK_COLOUR = "#17A57A" if GITHUB else "#2BC796"

PAIRS = (("#FFD166", "#FF658D"), ("#63CFFF", "#C38AFF"))   # base pairs, in the colours of the lights of ASB's saucer

def pairs():
    """Coloured base pairs where the strands are far apart: the only colour of the card besides the emerald."""
    out = []
    for i in range(0 if GITHUB else 2 * W // PERIOD + 1):
        for k, dx in ((0, -21), (1, 21)):
            x = (i + .5) * PERIOD / 2 + dx
            y = AMP * math.sin(2 * math.pi * x / PERIOD)
            up, down = PAIRS[(i + k) % 2]
            y = abs(y) - 14
            out.append(f'<path d="M{x:.0f} {HY - y:.1f} V{HY - 5}" stroke="{up}"/><path d="M{x:.0f} {HY + 5} V{HY + y:.1f}" stroke="{down}"/>')
    return f'\n  <g stroke-width="13" stroke-linecap="round">{"".join(out)}</g>' if out else ''

def rays():
    """Light from the icon over the whole card."""
    if GITHUB:
        return ''
    cx, cy = ICON_CX, ICON_CY
    lines = ''.join(f'<path d="M{cx:.0f} {cy:.0f} L{cx + math.cos(a) * 1900:.0f} {cy + math.sin(a) * 1900:.0f}" stroke-opacity="{.07 + .06 * math.sin(i * 1.7):.3f}"/>'
                    for i, a in ((i, 2 * math.pi * i / 64) for i in range(64)))
    return f'\n  <g stroke="#00F0B4" stroke-width="2.5">{lines}</g>'

def strand(phase, x0=-40, x1=W + 40, step=6):
    pts = []
    x = x0
    while x <= x1:
        pts.append((x, HY + AMP * math.sin(2 * math.pi * x / PERIOD + phase)))
        x += step
    return 'M' + ' L'.join(f'{x:.0f} {y:.1f}' for x, y in pts)

def rungs(spacing=21):
    out = []
    x = -spacing / 2
    while x < W + spacing:
        a = 2 * math.pi * x / PERIOD
        y1, y2 = HY + AMP * math.sin(a), HY + AMP * math.sin(a + math.pi)
        depth = abs(math.cos(a))            # 1 where the strands are furthest apart
        out.append(f'<line x1="{x:.0f}" y1="{y1:.1f}" x2="{x:.0f}" y2="{y2:.1f}" opacity="{0.25 + 0.6 * depth:.2f}"/>')
        x += spacing
    return '\n    '.join(out)

# The helix steps back behind the name.
ASIDE = '' if GITHUB else f'''<linearGradient id="gap" x1="0" y1="0" x2="1" y2="0"><stop offset=".28" stop-color="#fff"/><stop offset=".36" stop-color="#222"/><stop offset=".7" stop-color="#222"/><stop offset=".78" stop-color="#fff"/></linearGradient>
    <mask id="aside" maskUnits="userSpaceOnUse" x="0" y="0" width="{W}" height="{H}"><rect width="{W}" height="{H}" fill="url(#gap)"/></mask>
    '''

svg = f'''<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}">
  <!-- KriZygisk module card cover; generated by build_svg.py, rendered to /banner.png by render.sh. SukiSU Nova
       draws it behind the whole card (cropped around the centre, under a veil); the name and
       the icon stand clear of the card's text.
       zones (read by preview.js): name={NAME_X},{NAME_TOP},{NAME_W},{NAME_H} icon={ICON_X},{ICON_Y},{ICON_W},{ICON_H} -->
  <defs>
    <linearGradient id="bg" x1="0" y1="0" x2="1" y2="1">
      <stop offset="0" stop-color="#020B08"/><stop offset=".55" stop-color="#05170F"/><stop offset="1" stop-color="#03100C"/>
    </linearGradient>
    <radialGradient id="glow" cx=".5" cy=".73" r=".55"><stop offset="0" stop-color="#0C5A41" stop-opacity=".45"/><stop offset="1" stop-color="#0C5A41" stop-opacity="0"/></radialGradient>
    <linearGradient id="title" x1="0" y1="0" x2="1" y2="0">
      <stop offset="0" stop-color="#F2FFF9"/><stop offset=".6" stop-color="#C9FBE8"/><stop offset="1" stop-color="#4FE8B8"/>
    </linearGradient>
    <linearGradient id="strandA" x1="0" y1="0" x2="1" y2="0">
      <stop offset="0" stop-color="#1FC995" stop-opacity=".55"/><stop offset=".5" stop-color="#5FF0C2"/><stop offset="1" stop-color="#1FC995" stop-opacity=".55"/>
    </linearGradient>
    {ASIDE}<filter id="soft" x="-5%" y="-30%" width="110%" height="160%"><feGaussianBlur stdDeviation="7"/></filter>
    <!-- Liquid Glass lettering, shared with the ASB and KRILIKD covers: a translucent body that
         lets the helix through, a light rim, a top highlight, a soft shadow and an emerald glow. -->
    <linearGradient id="glassBody" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0" stop-color="#FFFFFF" stop-opacity=".97"/><stop offset=".42" stop-color="#ECFFF8" stop-opacity=".86"/>
      <stop offset=".72" stop-color="#A8FFE0" stop-opacity=".64"/><stop offset="1" stop-color="#3EE6B0" stop-opacity=".55"/>
    </linearGradient>
    <linearGradient id="glassHi" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0" stop-color="#FFFFFF" stop-opacity=".9"/><stop offset=".4" stop-color="#FFFFFF" stop-opacity="0"/>
    </linearGradient>
    <filter id="glassShade" x="-10%" y="-30%" width="120%" height="160%">
      <feDropShadow dx="0" dy="8" stdDeviation="14" flood-color="#000" flood-opacity=".6"/>
      <feDropShadow dx="0" dy="0" stdDeviation="22" flood-color="#3EE6B0" flood-opacity=".3"/>
    </filter>
  </defs>
  <rect width="{W}" height="{H}" fill="url(#bg)"/>
  <rect width="{W}" height="{H}" fill="url(#glow)"/>{rays()}
  {'' if GITHUB else '<g mask="url(#aside)">'}<!-- Double helix: rungs, a soft glow under the strands, then the strands. -->
  <g stroke="#3FDDAA" stroke-width="{RUNG}" stroke-linecap="round">
    {rungs()}
  </g>
  <g fill="none" stroke-linecap="round" filter="url(#soft)" opacity=".55">
    <path d="{strand(0)}" stroke="#2BD9A4" stroke-width="{GLOW}"/>
    <path d="{strand(math.pi)}" stroke="#2BD9A4" stroke-width="{GLOW}"/>
  </g>
  <g fill="none" stroke-linecap="round">
    <path d="{strand(math.pi)}" stroke="{BACK_COLOUR}" stroke-width="{BACK}"/>
    <path d="{strand(0)}" stroke="url(#strandA)" stroke-width="{FRONT}"/>
  </g>{pairs()}{'' if GITHUB else '</g>'}
  {{PARTS}}
</svg>
'''
def card_line(text, base, size, spacing, stretch=1.0, length=''):
    a = f'x="{NAME_X + NAME_W / 2:.0f}" y="{base}" font-size="{size}" letter-spacing="{spacing}"{length}'
    return f'''<g transform="translate(0 {base}) scale(1 {stretch}) translate(0 -{base})">
    <text {a} fill="#0A2A1F" fill-opacity=".35" filter="url(#glassShade)">{text}</text>
    <text {a} fill="url(#cardGlass)" stroke="#FFFFFF" stroke-opacity=".75" stroke-width="1.6">{text}</text></g>'''

CARD_PARTS = f'''<defs>
    <linearGradient id="cardGlass" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#FFFFFF"/><stop offset=".6" stop-color="#FFFFFF"/><stop offset="1" stop-color="#8DFFDC"/></linearGradient>
    <!-- the veil of the manager leaves about a fifth of the light: the mark is lit up to stay readable under it -->
    <filter id="bright" x="-10%" y="-10%" width="120%" height="120%" color-interpolation-filters="sRGB"><feComponentTransfer><feFuncR type="linear" slope="1.3"/><feFuncG type="linear" slope="1.3"/><feFuncB type="linear" slope="1.3"/></feComponentTransfer></filter>
    <radialGradient id="shade"><stop offset="0" stop-color="#010604" stop-opacity=".9"/><stop offset=".6" stop-color="#010604" stop-opacity=".7"/><stop offset="1" stop-color="#010604" stop-opacity="0"/></radialGradient>
    <radialGradient id="aura"><stop offset="0" stop-color="#19E6A8" stop-opacity=".1"/><stop offset=".42" stop-color="#19E6A8" stop-opacity=".42"/><stop offset="1" stop-color="#19E6A8" stop-opacity="0"/></radialGradient>
  </defs>
  <ellipse cx="{ICON_CX}" cy="{NAME_BASE - 45}" rx="430" ry="170" fill="url(#shade)"/>
  <circle cx="{ICON_CX}" cy="{ICON_CY}" r="235" fill="url(#aura)"/>
  <g font-family="Inter Display, Inter, sans-serif" font-weight="900" text-anchor="middle">
    {card_line('KriZygisk', NAME_BASE, NAME_SIZE, NAME_SPACING, NAME_STRETCH)}
    {card_line('for every root', SUB_BASE, SUB_SIZE, 3)}
  </g>
  <g id="icon" filter="url(#bright)">{place(ICON_CX, ICON_CY, ICON_H)}</g>'''

# GitHub banner: name and subtitle centred on the vertical axis, icon on the helix crossing at x 840.
GI, GX, GY = (268 if POST else 288), 840, HY      # height and centre of the hexagon
TY1, TY2, TFS, SFS = (215, 290, 170, 40) if POST else (262, 352, 200, 46)
GITHUB_PARTS = f'''<defs>
    <radialGradient id="halo"><stop offset="0" stop-color="#0E6B4D" stop-opacity=".75"/><stop offset=".6" stop-color="#05170F" stop-opacity=".85"/>
      <stop offset="1" stop-color="#05170F" stop-opacity="0"/></radialGradient>
    <filter id="iconGlow" x="-40%" y="-40%" width="180%" height="180%"><feGaussianBlur stdDeviation="22"/></filter>
  </defs>
  <g font-family="Inter Display, Inter, sans-serif" font-weight="900" text-anchor="middle">
    <g font-size="{TFS}" letter-spacing="-5">
      <text x="{W / 2}" y="{TY1}" fill="#0A2A1F" fill-opacity=".35" filter="url(#glassShade)">KriZygisk</text>
      <text x="{W / 2}" y="{TY1}" fill="url(#glassBody)" stroke="#FFFFFF" stroke-opacity=".6" stroke-width="1.8">KriZygisk</text>
      <text x="{W / 2}" y="{TY1}" fill="url(#glassHi)">KriZygisk</text>
    </g>
    <text x="{W / 2}" y="{TY2}" font-size="{SFS}" font-weight="800" letter-spacing="6" fill="#D9FBEF" fill-opacity=".92">ZYGISK · for every root</text>
  </g>
  <circle cx="{GX}" cy="{GY}" r="{GI * .95:.0f}" fill="url(#halo)"/>
  <circle cx="{GX}" cy="{GY}" r="{GI * .78:.0f}" fill="none" stroke="#3EE6B0" stroke-opacity=".28" stroke-width="2"/>
  <circle cx="{GX}" cy="{GY}" r="{GI * .9:.0f}" fill="none" stroke="#3EE6B0" stroke-opacity=".14" stroke-width="2" stroke-dasharray="4 10"/>
  <circle cx="{GX}" cy="{GY}" r="{GI * .5:.0f}" fill="#3EE6B0" opacity=".4" filter="url(#iconGlow)"/>
  <g>{place(GX, GY, GI)}</g>'''
sys.stdout.write(svg.replace("{PARTS}", GITHUB_PARTS if GITHUB else CARD_PARTS))
