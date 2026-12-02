// The release build minifies index.html (module/build.gradle.kts, minifyHtml): quotes and
// whitespace between block-level tags go. This checks that against the source page in Chromium:
// - the same DOM: elements, attributes and non-whitespace text in the same order (scripts
//   enabled or not);
// - the same pixels: the source page and the minified page, both running the same script.js and
//   style.css, render identically in several states, languages and themes;
// - the release page as shipped (its own minified script.js and style.css) runs without page
//   errors in Russian and English.
// Usage: node module/test/webui/html_min.js <release webroot> [screenshot prefix]
const { chromium } = require('playwright');
const fs = require('fs');
const os = require('os');
const path = require('path');

const SRC = path.join(__dirname, '../../src/webroot');
const REL = path.resolve(process.argv[2] || '');
const SHOTS = process.argv[3] || '';
if (!process.argv[2] || !fs.existsSync(path.join(REL, 'index.html'))) {
  console.log('usage: html_min.js <release webroot> [screenshot prefix]');
  process.exit(2);
}
let pass = 0, fail = 0;
const ok = (c, m) => { if (c) pass++; else { fail++; console.log('FAIL ' + m); } };

const b64 = (s) => Buffer.from(s, 'utf8').toString('base64');
const PROP = 'version=v2.8\nmonitor_status=running\nzygote_64_status=injected\ndaemon_64_status=running\nroot_implementation=KernelSU\ndevice_kernel=6.6.66-android15-8-gabcdef\ndevice_sdk=36\ndevice_abi=arm64-v8a\nmodules_list=[{"name":"lsposed","type":"zygisk","companion":true}]\n';
const MODULES = '@@NZMOD@@ lsposed\nname=LSPosed\nversion=v1.10\nauthor=LSPosed Developers\ndescription=A Riru/Zygisk module\n';
const STATUS = ['PROP', 'ROOT', 'ROM', 'ASB', 'CONFIG', 'MODULES', 'WATCH', 'KH', 'CP', 'MS', 'BG', 'MM', 'MEM'].map((k) => {
  const v = { PROP, ROOT: 'root=KernelSU\nversion_text=ksud 1.0.0\n', CONFIG: 'exclude_apps=com.example.app\n', MODULES }[k];
  return `---${k}---\n${v ? b64(v) : ''}`;
}).join('\n') + '\n';
const APPS = 'package:com.example.app\npackage:org.example.two\n---UIDS---\ncom.example.app 10123\norg.example.two 10124\n';

// Two pages that differ only in index.html: the source page (kernelsu.js folded into script.js,
// as the packaging does) and the release page, both with the source script.js and style.css.
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'kz-htmlmin-'));
const script = fs.readFileSync(path.join(SRC, 'kernelsu.js'), 'utf8').trimEnd() + '\n' + fs.readFileSync(path.join(SRC, 'script.js'), 'utf8');
const srcHtml = fs.readFileSync(path.join(SRC, 'index.html'), 'utf8').replace('  <script src="kernelsu.js"></script>\n', '');
const relHtml = fs.readFileSync(path.join(REL, 'index.html'), 'utf8');
for (const [dir, html] of [['src', srcHtml], ['min', relHtml]]) {
  fs.mkdirSync(path.join(tmp, dir));
  fs.writeFileSync(path.join(tmp, dir, 'index.html'), html);
  fs.writeFileSync(path.join(tmp, dir, 'script.js'), script);
  fs.copyFileSync(path.join(SRC, 'style.css'), path.join(tmp, dir, 'style.css'));
}

async function open(browser, dir, opt) {
  opt = opt || {};
  const ctx = await browser.newContext({ viewport: { width: 360, height: 780 }, deviceScaleFactor: 1, colorScheme: opt.scheme || 'dark',
    reducedMotion: 'reduce', locale: 'en-US', javaScriptEnabled: opt.js !== false });
  const p = await ctx.newPage();
  const errs = []; p.on('pageerror', (e) => errs.push(String(e)));
  // The insets stylesheet lives on the manager's host; answer it locally and empty.
  await p.route('https://mui.kernelsu.org/**', (r) => r.fulfill({ status: 200, contentType: 'text/css', body: '' }));
  if (opt.js !== false) {
    await p.addInitScript((o) => {
      if (o.storage) Object.keys(o.storage).forEach((k) => localStorage.setItem(k, o.storage[k]));
      window.ksu = { exec(cmd) {
        if (/pm list packages/.test(cmd)) return Promise.resolve({ code: 0, stdout: o.apps });
        if (/---PROP---/.test(cmd)) return Promise.resolve({ code: 0, stdout: o.status });
        return Promise.resolve({ code: 0, stdout: '' });
      } };
    }, { storage: opt.storage, apps: APPS, status: STATUS });
  }
  await p.goto('file://' + path.join(dir, 'index.html'));
  await p.waitForTimeout(opt.js === false ? 50 : 400);
  return { p, ctx, errs };
}

// Elements in document order: tag, attributes (sorted), and the text of each child text node
// that is not whitespace only. Inline scripts are compared by their attributes: the release
// page's head script went through esbuild.
function domList() {
  const out = [];
  const walk = (el) => {
    const attrs = [...el.attributes].map((a) => a.name + '=' + a.value).sort().join(' ');
    const text = el.tagName === 'SCRIPT' ? '' : [...el.childNodes].filter((n) => n.nodeType === 3 && n.data.trim()).map((n) => n.data.replace(/\s+/g, ' ')).join('|');
    out.push(el.namespaceURI.split('/').pop() + ':' + el.tagName + ' [' + attrs + '] ' + text);
    for (const c of el.children) walk(c);
  };
  walk(document.documentElement);
  return out;
}

(async () => {
  const browser = await chromium.launch();
  const S = path.join(tmp, 'src'), M = path.join(tmp, 'min');

  ok(relHtml.length < srcHtml.length, `minified page is smaller (${relHtml.length} < ${srcHtml.length})`);
  ok(!/<!--/.test(relHtml), 'no HTML comments in the release page');
  ok(!/\n\s+</.test(relHtml), 'no indentation left in the release page');

  // Same DOM, without scripts (what the parser builds) and with them (after the page ran).
  for (const js of [false, true]) {
    const a = await open(browser, S, { js }), b = await open(browser, M, { js });
    const da = await a.p.evaluate(domList), db = await b.p.evaluate(domList);
    const firstDiff = da.findIndex((x, i) => x !== db[i]);
    ok(da.length > 200 && da.length === db.length && firstDiff < 0,
      `same DOM (js ${js}): ${da.length} vs ${db.length} elements` + (firstDiff >= 0 ? `; first difference:\n  ${da[firstDiff]}\n  ${db[firstDiff]}` : ''));
    const ids = (d) => d.map((x) => (x.match(/ id=([^ \]]+)/) || x.match(/\[id=([^ \]]+)/) || [])[1]).filter(Boolean).sort().join();
    ok(ids(da) === ids(db) && ids(da).split(',').length > 50, `same id set (js ${js})`);
    ok(!a.errs.length && !b.errs.length, `no page errors (js ${js}): ${a.errs.concat(b.errs)}`);
    await a.ctx.close(); await b.ctx.close();
  }

  // Same pixels in a set of states.
  const states = [
    ['ru-dark', { storage: {} }, null],
    ['en-dark', { storage: { 'krizygisk.lang': 'en' } }, null],
    ['ru-light', { scheme: 'light', storage: { 'krizygisk.theme': 'light' } }, null],
    ['en-glass', { storage: { 'krizygisk.lang': 'en', 'krizygisk.theme': 'glass' } }, null],
    ['ru-langmenu', {}, async (p) => { await p.click('#btn-lang'); }],
    // Each fold on its own (opening one closes the others), details open.
    ...['env', 'diag', 'modules'].flatMap((fold) => ['ru', 'en'].map((lang) => [`${lang}-${fold}`, { storage: { 'krizygisk.lang': lang } }, async (p) => {
      await p.click('#btn-fold-' + fold);
      await p.evaluate(() => document.querySelectorAll('details').forEach((d) => { d.open = true; }));
    }])),
    ['ru-apps', {}, async (p) => { await p.click('[data-tab="apps"]'); }],
  ];
  for (const [name, opt, act] of states) {
    const shots = [];
    for (const dir of [S, M]) {
      const c = await open(browser, dir, opt);
      if (act) { await act(c.p); await c.p.waitForTimeout(300); }
      shots.push(await c.p.screenshot({ fullPage: true, animations: 'disabled' }));
      ok(!c.errs.length, `${name}: no page errors ${c.errs}`);
      await c.ctx.close();
    }
    ok(Buffer.compare(shots[0], shots[1]) === 0, `${name}: source and minified page render the same pixels`);
  }

  // The release webroot as shipped, in both languages.
  for (const lang of ['ru', 'en']) {
    const c = await open(browser, REL, { storage: { 'krizygisk.lang': lang } });
    const r = await c.p.evaluate(() => ({ lang: document.documentElement.lang, title: document.getElementById('hero-title').textContent,
      cards: document.querySelectorAll('.card, section').length }));
    ok(!c.errs.length, `release ${lang}: no page errors ${c.errs}`);
    ok(r.lang === lang && r.title && r.title !== '-' && r.cards > 3, `release ${lang} renders: ${JSON.stringify(r)}`);
    if (SHOTS) await c.p.screenshot({ path: `${SHOTS}${lang}.png`, fullPage: true });
    await c.ctx.close();
  }

  await browser.close();
  fs.rmSync(tmp, { recursive: true, force: true });
  console.log(`html_min: ${pass} passed, ${fail} failed`);
  process.exit(fail ? 1 : 0);
})().catch((e) => { console.error(e); process.exit(1); });
