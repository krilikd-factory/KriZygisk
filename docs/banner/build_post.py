#!/usr/bin/env python3
"""Telegram release banner for KriZygisk (docs/assets/banner-post.png), the counterpart of the
ASB and KRILIKD post banners: the name and subtitle at the top, the icon on the helix in the
middle, six Liquid Glass feature pills a side. The scene is build_svg.py --post; the pills are
HTML on top of it (backdrop blur over the helix). Not the module card cover (/banner.png).
usage: sh docs/banner/render_post.sh"""
import os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
svg = subprocess.run([sys.executable, "-I", os.path.join(HERE, "build_svg.py"), "--post"],
                     check=True, capture_output=True, text=True).stdout
W, H = 1672, 941
# Facts from the README feature table only.
LEFT = ("🧩 <b>Zygisk API</b> v5 · ZN API v4", "👻 <b>Hiding</b> · mounts · maps · sockets",
        "🛟 <b>Crash + boot guard</b>", "🎯 <b>Modules by app</b>", "🍃 <b>≈690 KB</b> on device",
        "💤 <b>inotify</b> · quiet when idle")
RIGHT = ("📱 <b>KernelSU</b> · APatch · Magisk", "🚪 <b>Exec gate</b> KRILIKD", "⚡ <b>Root settings</b> at once",
         "🔄 <b>Apply</b> · no full reboot", "🔎 <b>Status</b> of every module", "🤝 <b>ASB</b> · one system")
YS = (318, 412, 506, 600, 694, 788)
chips = "".join(f'<div class="chip" style="{side}:64px;top:{y}px">{t}</div>'
                for side, col in (("left", LEFT), ("right", RIGHT)) for y, t in zip(YS, col))
sys.stdout.write(f'''<!doctype html><html><head><meta charset="utf-8"><style>
html,body{{margin:0;width:{W}px;height:{H}px;overflow:hidden;background:#020B08}}
svg{{position:absolute;inset:0}}
.chip{{position:absolute;padding:14px 26px;border-radius:26px;font:600 26px "Inter Display";letter-spacing:1px;color:#eafff8;white-space:nowrap;
  backdrop-filter:blur(14px) saturate(160%);background:linear-gradient(180deg,rgba(255,255,255,.14),rgba(255,255,255,.04)),rgba(2,16,11,.55);
  box-shadow:inset 0 2px 0 rgba(255,255,255,.45),inset 0 0 0 1.5px rgba(255,255,255,.2),0 16px 40px rgba(0,0,0,.45)}}
.chip b{{color:#3EE6B0;font-weight:800}}
</style></head><body>{svg}{chips}</body></html>
''')
