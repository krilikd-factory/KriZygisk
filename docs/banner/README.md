# The mark

`python3 docs/banner/build_icon.py` writes `module/src/webroot/icon.svg` and `icon.png`: square and compasses
with a double helix where the letter G stands, in the emerald hexagon with a gold rim that KRINTEGRITY and
KriSUSFS carry too. Every other picture takes the mark from there: the covers below (`build_svg.py`), the WebUI
header (`icon.png`, slightly enlarged so the hexagon fills the tile), and AutoSystemBoost's brand kit
(`docs/assets/brand/build_icons.py` copies `icon.svg`). `icon.png` is in the module ZIP (2.5 KB, one 4K block, as
before); `icon.svg` is not. The WebUI pictures of the README (`docs/assets/webui-*.jpg`) show the mark as well.

`palette.py` turns each render into a 256-colour PNG and counts the mark again when it picks the colours:
picked by area alone, the gold turns grey.

# banner.png (module card cover)

`build_svg.py` writes `banner.svg`; `sh docs/banner/render.sh` rebuilds `/banner.png` from it
(Chromium render, then `palette.py`). The module card
fetches it through the `banner=` URL in module.prop (raw GitHub, `main`), so it is not part of
the module ZIP and a change shows up on cards only after it reaches `main`.

KernelSU Next draws the cover behind the whole card (`ui/screen/Module.kt`: `ContentScale.Crop`, alpha
0.18, a fade to the bottom), so the name and the icon stand where the card has no text. The owner asked
for that on 26.12.2026, with a screenshot of the card (405 dp wide, developer lines on):

| | place on the 1672x941 cover | what is around it on the card |
|---|---|---|
| name and "for every root" | x 676-1236, y 108-358; baselines at y 254 and 346 | the author line on the left, the switch on the right, the update URL below |
| mark | hexagon 190x214 px, centred at x 1378, y 411 | the switch above, the update URL on the left, the description below |
| double helix | centre line y 780 | under the description, behind the labels and the buttons |

At alpha 0.18 only broad, light shapes are left of the picture. So the letters are half again as tall as
wide (`NAME_STRETCH`) and near white, the mark stands in a lit aura with rays behind it, and the
helix is heavier than on the GitHub banner, with coloured base pairs in the colours of the lights of ASB's
saucer. The cards of KRINTEGRITY, KriSUSFS and AutoSystemBoost follow the same grid: the two baselines, the
size of the line under the name, the centre and height of the mark, the line of the drawing. It is set twice, here
in `build_svg.py` and in AutoSystemBoost `docs/assets/brand/build_module_covers.py` (`CARD_*`): change both.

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
`node docs/banner/render.js docs/banner/github.svg docs/assets/banner-github.png` renders it, then
`python3 -I docs/banner/palette.py docs/assets/banner-github.png docs/assets/banner-github.png 712,546,256,288`. Since 07.12.2026 the README cover is the Telegram release banner
below, so GitHub and the group show the same picture: the animated `docs/assets/readme-cover.svg` (with
the strip `readme-stack-1..5.svg`) is built from `docs/assets/banner-post.png` by AutoSystemBoost
`docs/assets/brand/build_covers.py`, with the "one system" strip shared by the five projects: KRILIKD
Kernel, KriSUSFS, KriZygisk, KRINTEGRITY and AutoSystemBoost, in the order of the layers on the phone,
each card a link to its repository (five tiles, 20% wide each, in `README.md` and `docs/README.ru.md`).
Rebuild the cover after every change of `banner-post.png`, or it keeps showing the old picture. The
new file name keeps GitHub's image proxy from serving the old cover; the three-card strip was
`readme-link-1..3.svg`. `banner.png` (the card cover) is not changed by either.

The badges of the other projects in the README carry their marks, cropped to the hexagon, as a URL-encoded
64x64 PNG in the badge's `logo=`; AutoSystemBoost `docs/assets/brand/build_badges.py` writes them.

## Telegram release banner

`sh docs/banner/render_post.sh` writes `docs/assets/banner-post.png`: the GitHub layout (`build_svg.py
--post`, helix and icon raised) with six Liquid Glass feature pills a side (`build_post.py`, facts
from the README feature table), like the ASB and KRILIKD post banners. The group release post
(AutoSystemBoost `build-test.yml`, `krizygisk_group`), the README cover and the top of every GitHub
release (`release.yml`, "Tag and notes") use it; `/banner.png` is the module card
cover and stays only as the fallback for older refs.
