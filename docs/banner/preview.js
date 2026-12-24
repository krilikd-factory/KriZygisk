// Card preview + safe-zone check for banner.png. A PREVIEW of KernelSU Next's module card
// (ui/screen/Module.kt: banner behind the card, ContentScale.Crop, alpha 0.18, a fade to the
// bottom, text column 80 % wide, padding 22/18 dp, switch top right, buttons at the bottom),
// not a device render. It maps the cover's name and icon boxes through the crop of each card
// shape and reports any overlap with the card's text, switch or buttons (STRICT=1: exit 1 on any).
// usage: node preview.js <banner.png> <out-dir>
const { chromium } = require('playwright'); const fs = require('fs'); const path = require('path');
// Name and icon boxes (banner px) and the banner size come from banner.svg next to this file.
const SVG = fs.readFileSync(path.join(__dirname, 'banner.svg'), 'utf8');
const W = +SVG.match(/width="(\d+)"/)[1], H = +SVG.match(/height="(\d+)"/)[1];
const zone = (k) => { const [x, y, w, h] = SVG.match(new RegExp(k + '=(-?\\d+),(-?\\d+),(\\d+),(\\d+)'))[0].split('=')[1].split(',').map(Number); return { x, y, w, h }; };
const NAME = zone('name'), ICON = zone('icon');
const CASES = [];
for (const lang of ['en', 'ru']) for (const width of [340, 360, 412]) for (const scale of [1, 1.3]) for (const dev of [false, true]) CASES.push({ lang, width, scale, dev });
const L = { en: ['Version', 'Author', 'ID', 'Version code', 'Update JSON'], ru: ['Версия', 'Автор', 'ID', 'Код версии', 'JSON обновления'] };
(async () => {
  const b = await chromium.launch(); const p = await b.newPage({ viewport: { width: 460, height: 520 }, deviceScaleFactor: 2 });
  const img = 'data:image/png;base64,' + fs.readFileSync(process.argv[2]).toString('base64');
  const out = process.argv[3]; fs.mkdirSync(out, { recursive: true }); let bad = 0; const rows = [];
  for (const c of CASES) for (const boost of [false, true]) {
    const f = (px) => Math.round(px * c.scale);
    await p.setContent(`<html><body style="margin:0;background:#111;font-family:Roboto,Inter,sans-serif;padding:16px">
      <div id="card" style="position:relative;width:${c.width}px;border-radius:16px;overflow:hidden;background:#222;color:#e8e8e8">
        <div id="ban" style="position:absolute;inset:0;background:url(${img}) center/cover no-repeat;opacity:${boost ? 1 : 0.18}"></div>
        <div style="position:absolute;inset:0;background:linear-gradient(rgba(34,34,34,0),rgba(34,34,34,.8))"></div>
        <div style="position:relative;padding:18px 22px 12px 22px">
          <div style="display:flex;justify-content:space-between">
            <div style="width:80%">
              <div class="t" style="font-size:${f(16)}px;font-weight:600;line-height:${f(16)}px">-𝗞𝗿𝗶𝗭𝘆𝗴𝗶𝘀𝗸</div>
              <div class="t" style="font-size:${f(12)}px;line-height:${f(16)}px">${L[c.lang][0]}: v2.7</div>
              <div class="t" style="font-size:${f(12)}px;line-height:${f(16)}px">${L[c.lang][1]}: 𝗗𝗶𝗺𝗮_𝗞𝗿𝘆𝗹𝗼𝘃 🌙</div>
              ${c.dev ? `<div class="t" style="font-size:${f(12)}px;line-height:${f(16)}px">${L[c.lang][2]}: krizygisk</div>
              <div class="t" style="font-size:${f(12)}px;line-height:${f(16)}px">${L[c.lang][3]}: 444</div>
              <div class="t" style="font-size:${f(12)}px;line-height:${f(16)}px">${L[c.lang][4]}: https://raw.githubusercontent.com/…/update.json</div>` : ''}
            </div>
            <div id="sw" style="width:52px;height:32px;border-radius:16px;background:#4caf87;flex:none"></div>
          </div>
          <div class="t" style="margin-top:6px;font-size:${f(12)}px;line-height:${f(16)}px">[🟢 KriZygisk · 🛰️ Monitor ✅ · 🧬 Zygote ✅]</div>
          <div style="height:1px;background:#444;margin:14px 0 8px"></div>
          <div id="btns" style="display:flex;gap:8px;justify-content:flex-end"><span class="t bt" style="padding:8px 14px;border-radius:18px;background:#333;font-size:${f(13)}px">WebUI</span><span class="t bt" style="padding:8px 14px;border-radius:18px;background:#333;font-size:${f(13)}px">Action</span><span class="t bt" style="padding:8px 14px;border-radius:18px;background:#333;font-size:${f(13)}px">Uninstall</span></div>
        </div></div></body></html>`);
    const r = await p.evaluate(([NAME, ICON, W, H]) => {
      const card = document.getElementById('card').getBoundingClientRect(), cw = card.width, ch = card.height;
      const s = Math.max(cw / W, ch / H), ox = (cw - W * s) / 2, oy = (ch - H * s) / 2;
      const map = (q) => ({ l: card.left + ox + q.x * s, t: card.top + oy + q.y * s, r: card.left + ox + (q.x + q.w) * s, b: card.top + oy + (q.y + q.h) * s });
      const name = map(NAME), icon = map(ICON);
      const boxes = [...document.querySelectorAll('.t')].map((e) => { const rg = document.createRange(); rg.selectNodeContents(e); const q = e.classList.contains('bt') ? e.getBoundingClientRect() : rg.getBoundingClientRect(); return { k: e.textContent.slice(0, 18), l: q.left, t: q.top, r: q.right, b: q.bottom }; });
      const sw = document.getElementById('sw').getBoundingClientRect(); boxes.push({ k: 'switch', l: sw.left, t: sw.top, r: sw.right, b: sw.bottom });
      const hit = (a, z) => a.l < z.r && z.l < a.r && a.t < z.b && z.t < a.b;
      const inCard = (z) => z.l >= card.left - 0.5 && z.r <= card.right + 0.5 && z.t >= card.top - 0.5 && z.b <= card.bottom + 0.5;
      const norm = boxes.map((z) => [(z.l - card.left) / cw, (z.t - card.top) / ch, (z.r - card.left) / cw, (z.b - card.top) / ch]);
      return { norm, cw, ch, aspect: (cw / ch).toFixed(2), nameHits: boxes.filter((z) => hit(name, z)).map((z) => z.k), iconHits: boxes.filter((z) => hit(icon, z)).map((z) => z.k),
        nameWhole: inCard(name), iconWhole: inCard(icon), h: Math.round(ch) };
    }, [NAME, ICON, W, H]);
    if (!boost) { rows.push({ ...c, ...r }); if (r.nameHits.length || r.iconHits.length || !r.nameWhole || !r.iconWhole) bad++; }
    if (!process.env.NOSHOT) { const el = await p.$('#card'); await el.screenshot({ path: path.join(out, `card_${c.lang}_${c.width}_${c.scale}_${c.dev ? 'dev' : 'std'}${boost ? '_boost' : ''}.png`) }); }
  }
  if (process.env.DUMP) fs.writeFileSync(process.env.DUMP, JSON.stringify(rows.map((x) => ({ lang: x.lang, width: x.width, scale: x.scale, dev: x.dev, cw: x.cw, ch: x.ch, boxes: x.norm }))));
  for (const x of rows) console.log(`${x.lang} width ${x.width} font x${x.scale} ${x.dev ? 'dev ' : 'std '} aspect ${x.aspect}: name ${x.nameWhole ? 'whole' : 'CROPPED'} overlaps [${x.nameHits}] icon ${x.iconWhole ? 'whole' : 'CROPPED'} overlaps [${x.iconHits}]`);
  console.log(bad ? `cases with an overlap or crop: ${bad}` : 'all cases clear'); await b.close(); process.exit(bad && process.env.STRICT ? 1 : 0);
})();
