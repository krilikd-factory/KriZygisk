# banner.png (module card cover)

`build_svg.py` writes `banner.svg`; `sh docs/banner/render.sh` rebuilds `/banner.png` from it
(Chromium render, 256-colour palette, Floyd-Steinberg dithering, no metadata). The module card
fetches it through the `banner=` URL in module.prop (raw GitHub, `main`), so it is not part of
the module ZIP and a change shows up on cards only after it reaches `main`.

KernelSU Next draws the cover behind the whole card (`ui/screen/Module.kt`: `ContentScale.Crop`, alpha
0.18, a fade to the bottom), so the name and the icon stand where the card has no text. The owner asked
for that on 26.12.2026, with a screenshot of the card (405 dp wide, developer lines on):

| | place on the 1672x941 cover | what is around it on the card |
|---|---|---|
| name and "for every root" | x 676-1236, y 108-348 | the author line on the left, the switch on the right, the update URL below |
| icon | 208 px at x 1290, y 316 | the switch above, the update URL on the left, the description below |
| double helix | centre line y 775 | under the description, behind the labels and the buttons |

At alpha 0.18 only broad, light shapes are left of the picture. So the letters are half again as tall as
wide (`NAME_STRETCH`) and near white, the icon's tile is bright with a lit aura and rays behind it, and the
helix is heavier than on the GitHub banner, with coloured base pairs in the colours of the lights of ASB's
saucer. KRINTEGRITY, KriSUFS and AutoSystemBoost place their name and emblem in the same two spots.

`node docs/banner/preview.js banner.png <dir>` draws a mock of the card in every shape (folded and open
with its buttons, developer lines on and off, three widths and font sizes) and lists each overlap of the
name and the icon with the text, the switch, the labels and the buttons, and each cut by the crop;
`STRICT=1` makes one on the owner's card an error. On the owner's card nothing overlaps. In other shapes
it can: without developer lines the card is so low that the icon touches the switch, and on a narrower
phone with a larger font the name reaches the author line. `preview/PREVIEW_card_ru_405.png` is such a
mock (folded, then open), not a device screenshot.

## GitHub banner (README)

The README does not show the module card cover. `python3 docs/banner/build_svg.py --github >
docs/banner/github.svg` writes a separate, symmetric banner in the layout of the ASB and KRILIKD
banners (name and subtitle centred at the top, the icon in the middle of the helix);
`node docs/banner/render.js docs/banner/github.svg docs/assets/banner-github.png` renders it (then one
Pillow step, `quantize(colors=192, method=MEDIANCUT, dither=FLOYDSTEINBERG)`). Since 07.12.2026 the README cover is the Telegram release banner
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
