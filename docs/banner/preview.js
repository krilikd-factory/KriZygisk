// Card preview + safe-zone check for a module card cover. A PREVIEW of KernelSU Next's module card, not a
// device render: ui/screen/Module.kt (banner behind the whole card, ContentScale.Crop, alpha 0.18, a fade to
// the bottom, padding 22/18/22/12 dp, text column 80 % wide, description of up to 3 lines, label row, the
// buttons only on an expanded card), sized to the owner's screenshot of 26.12.2026 (card 405 dp wide, font
// x0.93, developer lines on: ID, version code, update JSON).
// The name and icon boxes come from the "zones" comment of the cover's source; every overlap of them with text,
// the switch, the labels or the buttons, and every cut by the crop, is listed (STRICT=1: exit 1 on any on the
// owner's card).
// usage: node preview.js <banner.png> <out-dir> [zones-file [module.json]]
//   zones-file   a file with "name=x,y,w,h icon=x,y,w,h" in cover px (default: banner.svg next to this script)
//   module.json  { "name", "author", "version", "id", "code", "repo", "size", "desc": [short, ..., long] }
const { chromium } = require('playwright'); const fs = require('fs'); const path = require('path');
const [png, out, zonesFile, modFile] = process.argv.slice(2);
const src = fs.readFileSync(zonesFile || path.join(__dirname, 'banner.svg'), 'utf8');
const zone = (k) => { const [x, y, w, h] = src.match(new RegExp('\\b' + k + '=(-?\\d+),(-?\\d+),(\\d+),(\\d+)')).slice(1).map(Number); return { x, y, w, h }; };
const NAME = zone('name'), ICON = zone('icon'), W = 1672, H = 941;
const M = modFile ? JSON.parse(fs.readFileSync(modFile, 'utf8')) : { name: '-<b>KriZygisk</b>', author: '<b>Dima_Krylov</b> 🌙', version: 'v4.9.1', id: 'krizygisk', code: '954', repo: 'KriZygisk', size: '766,33 KB',
  desc: ['[🟢 KriZygisk · 🛰 Monitor ✅ · 🧬 Zygote 64-bit ✅]'] };
const CASES = [];
for (const [width, scale] of [[405, 0.93], [360, 1], [412, 1.15]]) for (const dev of [true, false]) for (const open of [true, false]) M.desc.forEach((desc, d) => CASES.push({ width, scale, dev, open, desc, d }));
(async () => {
  const b = await chromium.launch(); const p = await b.newPage({ viewport: { width: 460, height: 420 }, deviceScaleFactor: 2.9 });
  const img = 'data:image/png;base64,' + fs.readFileSync(png).toString('base64');
  fs.mkdirSync(out, { recursive: true }); let bad = 0;
  await p.setContent('<body></body>');
  for (const c of CASES) {
    const f = (px) => (px * c.scale).toFixed(2), line = (t) => `<div class="t" style="font-size:${f(12)}px">${t}</div>`;
    const btn = (r) => `<span class="k" style="width:53px;height:37px;border-radius:19px;background:#016b50;margin:5.5px 0;${r}"></span>`;
    await p.evaluate((h) => { document.body.innerHTML = h; }, `<style>body{margin:0;background:#000;padding:14px;font-family:Roboto,"Inter",sans-serif}.t{line-height:${f(16)}px;overflow-wrap:anywhere}
      .l{font-size:${f(10)}px;font-weight:600;line-height:15px;padding:0 4px;border-radius:3px;background:#016b50;color:#d8fff0;white-space:nowrap}.k{flex:none;display:block}</style>
      <div id="card" style="position:relative;width:${c.width}px;border-radius:12px;overflow:hidden;background:#02140d;color:#84b5a0">
        <div id="ban" style="position:absolute;inset:0;background:url(${img}) center/cover no-repeat;opacity:.18"></div>
        <div style="position:absolute;inset:0;background:linear-gradient(rgba(1,8,5,0),rgba(1,8,5,.8))"></div>
        <div style="position:relative;padding:18px 22px 12px">
          <div style="display:flex;justify-content:space-between"><div style="width:80%">
            <div class="t" style="font-size:${f(16)}px;font-weight:600;padding:3px 0 1px">${M.name}</div>${line('Версия: ' + M.version)}${line('Автор: ' + M.author)}
            ${c.dev ? line('ID: ' + M.id) + line('Код версии: ' + M.code) + line(`Обновить Json: <br>https://raw.githubusercontent.com/krilikd-factory<br>/${M.repo}/main/update.json`) : ''}</div>
            <span class="k" id="sw" style="width:53px;height:32px;margin-top:8px;border-radius:16px;background:#2fff9b"></span></div>
          <div class="t" id="desc" style="margin-top:12px;font-size:${f(12)}px;display:-webkit-box;-webkit-line-clamp:3;-webkit-box-orient:vertical;overflow:hidden">${c.desc}</div>
          <div style="display:flex;gap:6px;margin-top:8px"><span class="l" style="background:#2fff9b;color:#02140d">${M.size}</span><span class="l">WEB ИНТЕРФЕЙС</span><span class="l">ДЕЙСТВИЕ</span></div>
          <div style="height:${c.open ? 12 : 2}px"></div>${c.open ? `<div style="display:flex">${btn('')}${btn('margin-left:17px')}${btn('margin-left:auto')}</div>` : ''}
        </div></div>`);
    await p.evaluate(() => document.fonts.ready);
    const r = await p.evaluate(([zones, W, H]) => {
      const card = document.getElementById('card').getBoundingClientRect(), s = Math.max(card.width / W, card.height / H);
      const ox = card.left + (card.width - W * s) / 2, oy = card.top + (card.height - H * s) / 2, boxes = [];
      for (const e of document.querySelectorAll('.t')) { const g = document.createRange(); g.selectNodeContents(e); const lim = e.getBoundingClientRect();
        for (const q of g.getClientRects()) if (q.width > 1 && q.top < lim.bottom - 2) boxes.push([e.textContent.trim().slice(0, 14), q]); }
      for (const e of document.querySelectorAll('.k,.l')) boxes.push([e.id || (e.className === 'l' ? 'label' : 'button'), e.getBoundingClientRect()]);
      return { h: Math.round(card.height), res: zones.map((z) => { const l = ox + z.x * s, t = oy + z.y * s, r = l + z.w * s, b = t + z.h * s;
        return { cut: l < card.left || r > card.right || t < card.top || b > card.bottom,
          hits: [...new Set(boxes.filter(([, q]) => l < q.right && q.left < r && t < q.bottom && q.top < b).map(([k]) => k))] }; }) };
    }, [[NAME, ICON], W, H]);
    const own = c.width === 405 && c.dev, dirty = r.res.some((x) => x.cut || x.hits.length);
    if (dirty && own) bad++;
    console.log(`${c.width}dp font x${c.scale} ${c.dev ? 'dev' : 'std'} ${c.open ? 'open  ' : 'folded'} text ${c.d + 1} h ${r.h}: ` + ['name', 'icon'].map((k, i) => `${k}${r.res[i].cut ? ' CUT' : ''} [${r.res[i].hits.join('; ')}]`).join(' ') + (own ? '  <- owner' : ''));
    if (c.width === 405) await (await p.$('#card')).screenshot({ path: path.join(out, `card_${c.dev ? 'dev' : 'std'}_${c.open ? 'open' : 'folded'}_${c.d + 1}.png`) });
  }
  console.log(bad ? `owner's card: ${bad} shapes with an overlap or a cut` : "owner's card: clear in every shape"); await b.close(); process.exit(bad && process.env.STRICT ? 1 : 0);
})();
