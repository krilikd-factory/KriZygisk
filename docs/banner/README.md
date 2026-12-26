# banner.png (module card cover)

`build_svg.py` writes `banner.svg`; `sh docs/banner/render.sh` rebuilds `/banner.png` from it
(Chromium render, 192-colour palette, Floyd-Steinberg dithering, no metadata). The module card
fetches it through the `banner=` URL in module.prop (raw GitHub, `main`), so it is not part of
the module ZIP and a change shows up on cards only after it reaches `main`.

The icon keeps the size and horizontal place of the first cover (1672x941; 250 px at x 1272)
and is lowered by `DY` = 140 px. The name keeps the first cover's width (x 538-1218) and its
bottom edge just above the update URL on the owner's card (developer lines on, RU; measured
from a screenshot, cover scale 0.824). On the owner's request it is twice as tall, not wider:
the letters are stretched vertically (`NAME_STRETCH` = 2, around the bottom edge), so the top
moved up from y 251 to y 105. The double helix is drawn brighter and with rungs. The name is lettered in Liquid Glass (a translucent body that lets the helix through, a light rim, a top highlight, a soft shadow and an emerald glow), the style shared with the ASB and KRILIKD covers.

| | first cover | now |
|---|---|---|
| size | 1672x941 | 1672x941 |
| bytes | 318452 | 292833 |

Safe zones: KernelSU Next draws the banner behind the whole card (`ContentScale.Crop`, alpha 0.18,
fade to the bottom); the text column takes the left 80 %, the switch sits top right, buttons at the
bottom. `node docs/banner/preview.js banner.png <dir>` maps the name and icon boxes (read from
`banner.svg`) through the crop of 24 card shapes (EN/RU, widths 340/360/412 dp, font x1/x1.3,
developer lines off/on; aspect 1.20 to 2.66) and lists every overlap with card text, switch or
buttons (`STRICT=1` makes any overlap an error).

At this size the name spans about a third of the card width inside the text column, so it cannot
clear every line in every shape. Counted over the 24 shapes:

| | first place (DY 0) | DY 140, name 1x | DY 140, name 2x tall (now) |
|---|---|---|---|
| icon under the switch | 24 | 8 | 8 |
| name over the author line | 20 | 12 | 24 |
| name over the card name / version line | 6 / 4 | 0 / 0 | 18 / 8 |
| name over the update URL | - | - | 0 |
| icon cut by the crop | 6 | 4 | 4 (only developer lines + font x1.3 at 340-360 dp) |

The taller name reaches up behind the card name and the first lines by design (the owner asked
for the top edge to go up); the card draws the cover at alpha 0.18, so the text stays readable.

`preview/PREVIEW_card_ru_360.png` is a **preview** (HTML mock of the card in Chromium: the real
0.18 opacity, then full opacity, then full opacity with developer lines and font x1.3), not a
device screenshot. Fonts and spacing on a phone differ.

## GitHub banner (README)

The README does not show the module card cover. `python3 docs/banner/build_svg.py --github >
docs/banner/github.svg` writes a separate, symmetric banner in the layout of the ASB and KRILIKD
banners (name and subtitle centred at the top, the icon in the middle of the helix);
`node docs/banner/render.js docs/banner/github.svg docs/assets/banner-github.png` renders it (then the
same 192-colour step as `render.sh`). Since 07.12.2026 the README cover is the Telegram release banner
below, so GitHub and the group show the same picture: the animated `docs/assets/readme-cover.svg` (with
the strip `readme-stack-1..5.svg`) is built from `docs/assets/banner-post.png` by AutoSystemBoost
`docs/assets/brand/build_covers.py`, with the "one system" strip shared by the five projects: KRILIKD
Kernel, KriSUFS, KriZygisk, KRINTEGRITY and AutoSystemBoost, in the order of the layers on the phone,
each card a link to its repository (five tiles, 20% wide each, in `README.md` and `docs/README.ru.md`).
Rebuild the cover after every change of `banner-post.png`, or it keeps showing the old picture. The
new file name keeps GitHub's image proxy from serving the old cover; the three-card strip was
`readme-link-1..3.svg`. `banner.png` (the card cover) is not changed by either.

The KriSUFS and KRINTEGRITY badges of the README carry the modules' own marks (AutoSystemBoost
`docs/assets/brand/icon_krisufs.svg`, `icon_krintegrity.svg`) cropped to the hexagon, 64x64 with 64
colours, as a URL-encoded data URI in the badge's `logo=` - the form of the two older badges.

## Telegram release banner

`sh docs/banner/render_post.sh` writes `docs/assets/banner-post.png`: the GitHub layout (`build_svg.py
--post`, helix and icon raised) with six Liquid Glass feature pills a side (`build_post.py`, facts
from the README feature table), like the ASB and KRILIKD post banners. The group release post
(AutoSystemBoost `build-test.yml`, `krizygisk_group`), the README cover and the top of every GitHub
release (`release.yml`, "Tag and notes") use it; `/banner.png` is the module card
cover and stays only as the fallback for older refs.
