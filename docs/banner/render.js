// Renders banner.svg to a truecolor PNG with Chromium (the system Inter Display font), at the
// SVG's own width and height. usage: node render.js <banner.svg> <out.png>
const { chromium } = require('playwright'); const fs = require('fs');
(async () => {
  const svg = fs.readFileSync(process.argv[2], 'utf8');
  const width = +svg.match(/width="(\d+)"/)[1], height = +svg.match(/height="(\d+)"/)[1];
  const b = await chromium.launch(); const p = await b.newPage({ viewport: { width, height }, deviceScaleFactor: 1 });
  await p.setContent('<html><body style="margin:0">' + svg + '</body></html>');
  await p.evaluate(() => document.fonts.ready);
  await p.screenshot({ path: process.argv[3], clip: { x: 0, y: 0, width, height } }); await b.close();
})();
