// Card preview + safe-zone check for a module card cover. A PREVIEW of SukiSU Nova's module card, not a device
// render: ui/screen/module/ModuleBanner.kt (cropped around the centre to the card's shape, a horizontal veil of
// the card's colour, 92% / 78% / 45%), both looks of the manager, sized to the owner's screenshots of 30.12.2026
// (1 unit = 1 px of a 918 px wide screen).
// The name and icon boxes come from the "zones" comment of the cover's source; every overlap of them with text,
// the switch, the handle, the badge or the buttons, and every cut by the crop, is listed (STRICT=1: exit 1).
// usage: node preview.js <banner.png> <out-dir> [zones-file [module.json]]
//   zones-file   a file with "name=x,y,w,h icon=x,y,w,h" in cover px (default: banner.svg next to this script)
//   module.json  { "name", "author", "version", "desc": [short, ..., long], "meta": true for a metamodule }
const { chromium } = require('playwright'); const fs = require('fs'); const path = require('path');
const [png, out, zonesFile, modFile] = process.argv.slice(2);
const src = fs.readFileSync(zonesFile || path.join(__dirname, 'banner.svg'), 'utf8');
const zone = (k) => { const [x, y, w, h] = src.match(new RegExp('\\b' + k + '=(-?\\d+),(-?\\d+),(\\d+),(\\d+)')).slice(1).map(Number); return { x, y, w, h }; };
const ZONES = [zone('name'), zone('icon')], W = 1672, H = 941;
const M = modFile ? JSON.parse(fs.readFileSync(modFile, 'utf8')) : { name: '-<b>KriZygisk</b>', author: '<b>Dima_Krylov</b> 🌙', version: 'v4.9.7',
  desc: ['[🟢 KriZygisk · 🛰 Monitor ✅ · 🧬 Zygote 64-bit ✅]'] };
// width, padding, top of the name, sizes of the three texts, gaps, buttons
const LOOKS = {
  miuix: { w: 871, pad: 31, top: 36, name: 30, line: 21, desc: 25, dl: 28, g1: 2, g2: 2, g3: 31, btn: 68, bw: 68, bg: 15, del: 193, end: 30, r: 30, veil: '28,40,34', sw: [653, 42, 95, 54], bar: [787, 63, 30, 14] },
  miuix_large: { w: 865, pad: 35, top: 40, name: 34, line: 25, desc: 29, dl: 32, g1: 2, g2: 4, g3: 50, btn: 75, bw: 75, bg: 17, del: 217, end: 34, r: 36, veil: '0,28,14', sw: [622, 48, 105, 60], bar: [772, 72, 34, 14] },
  // Material at the page scale 0.9 of the owner's theme, measured on the screenshot of 31.12.2026
  material_90: { w: 855, pad: 35, top: 42, name: 30, line: 22, desc: 26, dl: 35, g1: 5, g2: 21, g3: 28, btn: 69, bw: 100, bg: 24, del: 183, end: 33, r: 42, veil: '22,49,39', sw: [646, 47, 101, 62], bar: [770, 71, 32, 14] },
  material: { w: 848, pad: 39, top: 47, name: 34, line: 25, desc: 29, dl: 39, g1: 12, g2: 28, g3: 30, btn: 78, bw: 112, bg: 26, del: 204, end: 38, r: 40, veil: '0,46,24', sw: [616, 52, 111, 68], bar: [754, 78, 34, 16] },
};
(async () => {
  const b = await chromium.launch(); const p = await b.newPage({ viewport: { width: 900, height: 700 }, deviceScaleFactor: 1 });
  const img = 'data:image/png;base64,' + fs.readFileSync(png).toString('base64');
  fs.mkdirSync(out, { recursive: true }); let bad = 0;
  for (const [look, L] of Object.entries(LOOKS)) for (const [d, desc] of M.desc.entries()) {
    const badge = '<span class="k" style="display:inline-block;padding:3px 10px;border-radius:9px;background:#0a8a80;font-size:24px">META</span>';
    const abs = ([x, y, w, h], c) => `<span class="k" style="position:absolute;left:${x}px;top:${y}px;width:${w}px;height:${h}px;border-radius:${h / 2}px;background:${c}"></span>`;
    const btn = (w, m) => `<span class="k" style="width:${w}px;height:${L.btn}px;border-radius:${L.btn / 2}px;background:#036b3a;margin-left:${m}"></span>`;
    await p.setContent(`<style>body{margin:0;padding:14px;background:#222;font-family:"Inter Display",Roboto,sans-serif;color:#c4f5cc}.t{white-space:nowrap}</style>
      <div id="card" style="position:relative;width:${L.w}px;border-radius:${L.r}px;overflow:hidden;background:rgb(${L.veil})">
      <div style="position:absolute;inset:0;background:url(${img}) center/cover no-repeat"></div>
      <div style="position:absolute;inset:0;background:linear-gradient(90deg,rgba(${L.veil},.92),rgba(${L.veil},.78),rgba(${L.veil},.45))"></div>
      ${abs(L.sw, '#7cff7c')}${abs(L.bar, '#8fbf98')}
      <div style="position:relative;padding:${L.top}px ${L.pad}px ${L.end}px"><div class="t" style="font-size:${L.name}px;line-height:38px"><span>${M.name}</span> ${M.meta && !look.startsWith('material') ? badge : ''}</div>
      <div class="t" style="font-size:${L.line}px;line-height:32px;margin-top:${L.g1}px"><span>${M.version}, ${M.author}</span></div>
      <div class="t" style="font-size:${L.desc}px;line-height:${L.dl}px;margin-top:${L.g2}px;white-space:normal;display:-webkit-box;-webkit-line-clamp:4;-webkit-box-orient:vertical;overflow:hidden">${desc}</div>
      ${M.meta && look.startsWith('material') ? badge : ''}
      <div style="display:flex;margin-top:${L.g3}px">${btn(L.bw, 0)}${btn(L.bw, L.bg + 'px')}${btn(L.del, 'auto')}</div></div></div>`);
    await p.evaluate(() => document.fonts.ready);
    const r = await p.evaluate(([zones, W, H]) => {
      const card = document.getElementById('card').getBoundingClientRect(), s = Math.max(card.width / W, card.height / H);
      const ox = card.left + (card.width - W * s) / 2, oy = card.top + (card.height - H * s) / 2, boxes = [];
      for (const e of document.querySelectorAll('.t')) { const g = document.createRange(); g.selectNodeContents(e);
        for (const q of g.getClientRects()) if (q.width > 1 && q.width < card.width - 90) boxes.push([e.textContent.trim().slice(0, 14), q]); }
      for (const e of document.querySelectorAll('.k')) boxes.push(['control', e.getBoundingClientRect()]);
      return { h: Math.round(card.height), res: zones.map((z) => { const l = ox + z.x * s, t = oy + z.y * s, r = l + z.w * s, b = t + z.h * s;
        return { cut: l < card.left || r > card.right || t < card.top || b > card.bottom,
          hits: [...new Set(boxes.filter(([, q]) => l < q.right && q.left < r && t < q.bottom && q.top < b).map(([k]) => k))] }; }) };
    }, [ZONES, W, H]);
    if (r.res.some((x) => x.cut || x.hits.length)) bad++;
    console.log(`${look} text ${d + 1} h ${r.h}: ` + ['name', 'icon'].map((k, i) => `${k}${r.res[i].cut ? ' CUT' : ''} [${r.res[i].hits.join('; ')}]`).join(' '));
    await (await p.$('#card')).screenshot({ path: path.join(out, `card_${look}_${d + 1}.png`) });
  }
  console.log(bad ? `${bad} shapes with an overlap or a cut` : 'clear in every shape'); await b.close(); process.exit(bad && process.env.STRICT ? 1 : 0);
})();
