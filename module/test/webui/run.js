// KriZygisk WebUI tests in Chromium (Playwright) with a mocked root bridge.
// Browser checks, not a physical KernelSU/ColorOS WebView run.
// Usage: node module/test/webui/run.js [webroot] [screenshot-dir]
const { chromium } = require('playwright');
const fs = require('fs');
const path = require('path');
const WEB = path.resolve(process.argv[2] || path.join(__dirname, '../../src/webroot'));
const SHOTS = process.argv[3] || '';
// A release script.js is wrapped in one function scope (esbuild --format=iife): its internals
// (I18N, shortVersion) are not globals there and are checked on the source run; everything the
// page shows is checked on both.
const WRAPPED = !/\bconst I18N\b|\bI18N *=/.test(fs.readFileSync(path.join(WEB, 'script.js'), 'utf8'));
// The languages that live in files of their own (LOCALE_FILES in script.js) and their texts as
// they are edited (module/i18n); the page must show exactly these.
const LOCALES = ['uk', 'de', 'es', 'fr', 'it', 'pt', 'tr', 'id', 'vi', 'ja', 'ko', 'zh-Hans', 'zh-Hant'];
const NAMES = 'ru:Русский,en:English,uk:Українська,de:Deutsch,es:Español,fr:Français,it:Italiano,pt:Português,tr:Türkçe,id:Indonesia,vi:Tiếng Việt,ja:日本語,ko:한국어,zh-Hans:简体中文,zh-Hant:繁體中文';
const SHORT = { ja: '日本', ko: '한', 'zh-Hans': '简', 'zh-Hant': '繁' };
const dictOf = (code) => JSON.parse(fs.readFileSync(path.join(__dirname, '../../i18n', code + '.json'), 'utf8'));
let pass = 0, fail = 0;
const ok = (c, m) => { if (c) { pass++; } else { fail++; console.log('FAIL ' + m); } };

const b64 = (s) => Buffer.from(s, 'utf8').toString('base64');
const PROP = 'version=v2.7\nmonitor_status=running\nzygote_64_status=injected\ndaemon_64_status=running\nroot_implementation=KernelSU\ndevice_kernel=6.6.66-android15-8-gabcdef\ndevice_sdk=36\ndevice_abi=arm64-v8a\nmodules_list=[{"name":"lsposed","type":"zygisk","companion":true},{"name":"znmod","type":"next","target":"surfaceflinger"}]\n';
const MODULES = '@@NZMOD@@ lsposed\nname=LSPosed\nversion=v1.10\nauthor=LSPosed Developers\ndescription=A Riru/Zygisk module\n\nkzabi=arm64-v8a.so armeabi-v7a.so README.md\n@@NZMOD@@ znmod\nname=ZN Module\nversion=1\nauthor=someone\n';
const WATCH_OK = 'schema=1\nwatcher_mode=inotify\nwatcher_watch_state=active\nreload_total=3\nreload_success=2\nreload_unchanged=1\nreload_error=0\ncoalesced_events_total=7\noverflow_total=0\nrewatch_total=0\nlast_result=applied\nlast_error=none\nlast_reload_monotonic_ms=123456\ngeneration=2\n';
// v4.7 names, a v4.5-v4.6 companion ("kzc-<module>", which this card used to miss), a legacy
// pair from v4.6 and earlier, a foreign process and a non-numeric reading.
const MEM = 'kzmon64 1180\nkzd64 1720\nkzc-lsposed 650\nnot-ours 99999\nkzd64 x\n';
const MEM_LEGACY = 'zygisk-ptrace64 1180\nzygiskd64 1720\nzygiskd64-lsposed 650\nnot-ours 99999\n';
const APPS = 'package:com.example.app\npackage:org.very.long.package.name.that.keeps.going.and.going.forever.app\npackage:com.shared.one\n---UIDS---\ncom.example.app 10123\norg.very.long.package.name.that.keeps.going.and.going.forever.app 10124\ncom.shared.one 10200\ncom.shared.two 10200\nandroid 1000\n';

function statusOut(o) {
  o = Object.assign({ prop: PROP, root: 'root=KernelSU\nversion_text=ksud 1.0.0\n', rom: 'ro.build.version.oplusrom.display=ColorOS 16.0\n', config: 'exclude_apps=com.example.app\n', modules: MODULES, watch: WATCH_OK, ls: '', asb: '', kh: '', krk: '', cp: '', ms: '', bg: '', mm: '', sc: '', mem: MEM }, o || {});
  return ['PROP', 'ROOT', 'ROM', 'ASB', 'CONFIG', 'MODULES', 'WATCH', 'KH', 'KRK', 'CP', 'MS', 'BG', 'SC', 'LS', 'MM', 'MEM'].map((k) => `---${k}---\n${o[k.toLowerCase()] ? b64(o[k.toLowerCase()]) : ''}`).join('\n') + '\n';
}

async function open(browser, opt) {
  opt = opt || {};
  const ctx = await browser.newContext({ viewport: { width: opt.width || 360, height: opt.height || 780 }, colorScheme: opt.scheme || 'dark', reducedMotion: opt.motion || 'no-preference', locale: opt.locale || 'en-US', deviceScaleFactor: opt.scale || 1 });
  const p = await ctx.newPage();
  const errs = []; p.on('pageerror', (e) => errs.push(String(e)));
  if (opt.clock) await p.clock.install({ time: new Date('2026-12-06T12:00:00Z') });
  await p.addInitScript((o) => {
    window.__cmds = []; window.__timers = 0;
    const st = window.setTimeout; window.setTimeout = function () { window.__timers++; return st.apply(this, arguments); };
    window.setInterval = function () { window.__interval = true; throw new Error('setInterval is not allowed'); };
    if (o.storage) Object.keys(o.storage).forEach((k) => localStorage.setItem(k, o.storage[k]));
    if (o.navLang) Object.defineProperty(navigator, 'language', { get: () => o.navLang });
    // clipboard: 'ok' records the text, 'fail' rejects (permission refused), 'none' has no API.
    if (o.clip) Object.defineProperty(navigator, 'clipboard', { configurable: true, value: o.clip === 'none' ? undefined
      : { writeText: (text) => { window.__clip = (window.__clip || []).concat([text]); return o.clip === 'fail' ? Promise.reject(new Error('denied')) : Promise.resolve(); } } });
    if (o.noBridge) return;
    const reply = (cmd) => {
      if (/pm list packages/.test(cmd)) return { code: 0, stdout: o.apps !== undefined ? o.apps : window.__APPS };
      if (/---PROP---/.test(cmd)) return o.statusFail ? { code: 1, stdout: '' } : { code: 0, stdout: window.__STATUS };
      if (/diagnostics\.sh export/.test(cmd)) return o.report || { code: 0, stdout: '/sdcard/Download/KriZygisk-report-20261130-120000.tar.gz\n' };
      if (/diagnostics\.sh selftest/.test(cmd)) return o.selftest || { code: 0, stdout: 'verdict=ok\nreason=\n' };
      if (/diagnostics\.sh status/.test(cmd)) return o.statusText || { code: 0, stdout: 'KriZygisk v2.7\nResult: working\n' };
      if (/tick=/.test(cmd) && window.__PROCS) return { code: 0, stdout: (/---PROCS---/.test(cmd) ? '---PROCS---\n' : '') + window.__PROCS };
      return { code: 0, stdout: '' };
    };
    // bridge: 'promise' (default; WebUI X style), 'callback' (KernelSU / APatch: exec(cmd, opts, cb)
    // returns undefined and calls window[cb] after o.delay ms; exec(cmd) alone returns the output
    // as a string at once), 'string' (the output returned at once), 'oneArg' (exec takes the
    // command only and throws on more arguments).
    window.ksu = { exec(cmd, opts, cb) {
      window.__cmds.push(cmd);
      window.__calls = (window.__calls || []).concat([[cmd, arguments.length]]);
      const r = reply(cmd);
      if (o.bridge === 'callback') {
        if (arguments.length === 1) return r.stdout;
        if (!o.hang) setTimeout(() => { if (window[cb]) window[cb](r.code, r.stdout, ''); }, o.delay || 0);   // KernelSU: try { cb(...) } catch
        return undefined;
      }
      if (o.bridge === 'string') return r.stdout;
      if (o.bridge === 'oneArg') { if (arguments.length > 1) throw new Error('Method not found'); return r.stdout; }
      if (o.hang) return new Promise(() => {});
      if (o.statusDelay && /---PROP---/.test(cmd)) return new Promise((res) => st(() => res(r), o.statusDelay));
      if (o.diagDelay && /diagnostics\.sh (scope|allow|ev) /.test(cmd)) {   // slow writes: how many run at once
        window.__inflight = (window.__inflight || 0) + 1; window.__maxInflight = Math.max(window.__maxInflight || 0, window.__inflight);
        return new Promise((res) => st(() => { window.__inflight--; res(r); }, o.diagDelay));
      }
      return Promise.resolve(r);
    } };
  }, opt);
  await p.addInitScript((s) => { window.__STATUS = s.status; window.__APPS = s.apps; }, { status: statusOut(opt.status), apps: APPS });
  if (opt.block) await p.route(opt.block, (route) => (opt.delay ? setTimeout(() => route.continue().catch(() => {}), opt.delay) : route.abort()));
  // A language file still being read holds back the load event.
  await p.goto('file://' + path.join(WEB, 'index.html'), { waitUntil: opt.delay ? 'domcontentloaded' : 'load' });
  if (!opt.clock) await p.waitForTimeout(opt.wait || 300);
  return { p, ctx, errs };
}

(async () => {
  const browser = await chromium.launch();
  const src = fs.readFileSync(path.join(WEB, 'script.js'), 'utf8');
  const html = fs.readFileSync(path.join(WEB, 'index.html'), 'utf8');
  const css = fs.readFileSync(path.join(WEB, 'style.css'), 'utf8');

  // ---- static: parity, keys used, no polling, no foreign identity
  {
    const { p } = await open(browser);
    const r = WRAPPED ? null : await p.evaluate(() => ({ langs: Object.keys(I18N), ru: Object.keys(I18N.ru), en: Object.keys(I18N.en),
      ph: Object.keys(I18N.ru).filter((k) => (String(I18N.ru[k]).match(/\{[a-z]\}/g) || []).sort().join() !== (String(I18N.en[k]).match(/\{[a-z]\}/g) || []).sort().join()) }));
    const set = (a) => new Set(a);
    const diff = (a, b) => a.filter((k) => !set(b).has(k));
    if (r) ok(r.langs.join() === 'ru,en', 'exactly two languages, ru and en: ' + r.langs);
    if (r) ok(!diff(r.ru, r.en).length && !diff(r.en, r.ru).length, 'RU/EN key parity: ' + diff(r.ru, r.en) + ' / ' + diff(r.en, r.ru));
    if (r) ok(!r.ph.length, 'placeholders differ between languages: ' + r.ph);
    ok([...html.matchAll(/data-lang="?([a-zA-Z-]+)(?=["\s>])/g)].map((m) => m[1]).join() === ['ru', 'en'].concat(LOCALES).join(), 'language selector: ru, en and the languages in files');
    // No right-to-left language is offered, so nothing serves one: no rules, no bidi isolates, no
    // Arabic text, no CJK font. CJK text is the three names in the language menu and nothing else:
    // every other text of those languages is in its own file.
    ok(!/\brtl\b|\[dir|:dir\(|\bdir\s*=|\.dir\b|\bar:|["']ar["']|-inline-|text-align:\s*(start|end)|Noto Sans [ST]C/i.test(html + css + src), 'no RTL or ar left in the shipped files');
    const menuless = html.replace(/<div class="?lang-menu[\s\S]*?<\/div>/, '');
    ok(menuless.length < html.length && !/[\u0600-\u06ff\u2066-\u2069\u3000-\u303f\u4e00-\u9fff\uac00-\ud7af\uff00-\uffef]/.test(menuless + css + src), 'no Arabic, CJK or bidi isolate characters outside the language menu');
    ok(!/<script[^>]+locales\//.test(html), 'no language file is loaded by the page itself');
    if (r) {   // key coverage reads the source names; checked on the source run
      const used = new Set([...html.matchAll(/data-i18n(?:-placeholder|-aria)?="?([a-z_]+)(?=["\s>])/g)].map((m) => m[1]).concat([...src.matchAll(/\bt\("([a-z_]+)"/g)].map((m) => m[1])));
      const missing = [...used].filter((k) => !r.ru.includes(k));
      ok(!missing.length, 'keys used but not in ru: ' + missing);
      const dyn = { wm_: ['inotify', 'degraded', 'error', 'starting', 'stopped', 'missing'], ws_: ['active', 'ancestor', 'lost'], wr_: ['initial', 'applied', 'unchanged', 'error', 'none'],
        we_: ['io', 'permission', 'too_large', 'not_utf8', 'nul', 'malformed', 'bad_package', 'bad_value', 'packages_list', 'inotify_init', 'watch_add', 'poll', 'read'] };
      const dmiss = Object.keys(dyn).flatMap((pre) => dyn[pre].map((c) => pre + c)).filter((k) => !r.ru.includes(k));
      ok(!dmiss.length, 'dynamic status keys missing in ru: ' + dmiss);
    }
    ok(!/setInterval\s*\(/.test(src), 'setInterval in script.js');
    ok(!/NyaZygisk|nkbe\.top/i.test(html + css) && !/NyaZygisk|nkbe\.top/.test(src.replace(/nyazygisk\.lang/g, '')), 'foreign branding or URL in the WebUI');
    ok(/<html lang="?ru"?>/.test(html) && /<title>KriZygisk<\/title>/.test(html) && /content="?#000000"?/.test(html), 'lang/title/theme-color');
    await p.context().close();
  }

  // ---- language choice
  for (const [name, opt, want] of [
    ['default (en-US system)', { navLang: 'en-US' }, 'ru'], ['ru-RU system', { navLang: 'ru-RU' }, 'ru'], ['ru system', { navLang: 'ru' }, 'ru'],
    ['zh-CN system', { navLang: 'zh-CN' }, 'ru'], ['ar-SA system', { navLang: 'ar-SA' }, 'ru'],
    ['saved en', { storage: { 'krizygisk.lang': 'en' }, navLang: 'ru-RU' }, 'en'],
    ['legacy NyaZygisk choice', { storage: { 'nyazygisk.lang': 'en' } }, 'en'], ['saved wins over legacy', { storage: { 'krizygisk.lang': 'ru', 'nyazygisk.lang': 'en' } }, 'ru'],
    // A Chinese or Arabic choice saved by an earlier build no longer exists: skipped, never an error.
    ['saved ar (earlier build)', { storage: { 'krizygisk.lang': 'ar' }, navLang: 'ar-SA' }, 'ru'],
    ['saved zh (earlier build)', { storage: { 'krizygisk.lang': 'zh' } }, 'ru'],
    ['saved zh-Hans', { storage: { 'krizygisk.lang': 'zh-Hans' } }, 'zh-Hans'],
    ['legacy zh-Hant', { storage: { 'nyazygisk.lang': 'zh-Hant' } }, 'zh-Hant'],
    ['saved de', { storage: { 'krizygisk.lang': 'de' }, navLang: 'ru-RU' }, 'de'],
    ['saved pt-BR (not a code of the menu)', { storage: { 'krizygisk.lang': 'pt-BR' } }, 'ru'],
    ['saved ar, legacy en', { storage: { 'krizygisk.lang': 'ar', 'nyazygisk.lang': 'en' } }, 'en'],
    ['bogus saved value', { storage: { 'krizygisk.lang': '__proto__' }, navLang: 'en-GB' }, 'ru']]) {
    const { p, ctx, errs } = await open(browser, opt);
    const r = await p.evaluate(() => ({ lang: document.documentElement.lang, dir: getComputedStyle(document.documentElement).direction, cur: typeof currentLang === "undefined" ? document.documentElement.lang : currentLang, pressed: document.querySelector('#lang-select [aria-pressed="true"]').dataset.lang,
      code: document.getElementById('v-lang-code').textContent, hero: document.getElementById('hero-title').textContent }));
    ok(r.lang === want && r.cur === want && r.pressed === want && r.code === (SHORT[want] || want.toUpperCase()) && r.dir === 'ltr' && !errs.length, `language ${name}: ${JSON.stringify(r)} ${errs}`);
    ok(r.hero === (want === 'en' ? 'All systems working' : want === 'ru' ? 'Всё работает' : dictOf(want).status_ok), `language ${name}: hero text ${r.hero}`);
    await ctx.close();
  }
  {
    const { p, ctx } = await open(browser);
    await p.click('#btn-lang');
    ok(await p.evaluate(() => [...document.querySelectorAll('#lang-select button')].map((b) => b.dataset.lang + ':' + b.textContent).join()) === NAMES, 'the menu offers the fifteen languages by their own names');
    await p.click('#lang-select [data-lang="en"]');
    let r = await p.evaluate(() => ({ lang: document.documentElement.lang, saved: localStorage.getItem('krizygisk.lang'), hero: document.getElementById('hero-title').textContent, code: document.getElementById('v-lang-code').textContent }));
    ok(r.lang === 'en' && r.saved === 'en' && r.hero === 'All systems working' && r.code === 'EN', 'switch to EN ' + JSON.stringify(r));
    await p.click('#btn-lang'); await p.click('#lang-select [data-lang="ru"]');
    r = await p.evaluate(() => ({ lang: document.documentElement.lang, saved: localStorage.getItem('krizygisk.lang'), hero: document.getElementById('hero-title').textContent, code: document.getElementById('v-lang-code').textContent }));
    ok(r.lang === 'ru' && r.saved === 'ru' && r.hero === 'Всё работает' && r.code === 'RU', 'switch back to RU ' + JSON.stringify(r));
    await ctx.close();
  }

  // ---- languages in files: read only when chosen, and then every text of the page is the file's
  {
    const { p, ctx, errs } = await open(browser);
    const tags = () => p.evaluate(() => [...document.querySelectorAll('script[src^="locales/"]')].map((e) => e.getAttribute('src')).join());
    const state = () => p.evaluate(() => ({ lang: document.documentElement.lang, saved: localStorage.getItem('krizygisk.lang'), hero: document.getElementById('hero-title').textContent,
      code: document.getElementById('v-lang-code').textContent, pressed: document.querySelector('#lang-select [aria-pressed="true"]').dataset.lang }));
    ok(await tags() === '' && (WRAPPED || await p.evaluate(() => Object.keys(I18N).join()) === 'ru,en'), 'the built-in languages read no file: ' + await tags());
    const de = dictOf('de');
    await p.click('#btn-lang'); await p.click('#lang-select [data-lang="de"]'); await p.waitForTimeout(250);
    let r = await state();
    ok(await tags() === 'locales/de.js' && r.lang === 'de' && r.saved === 'de' && r.hero === de.status_ok && r.code === 'DE' && r.pressed === 'de' && !errs.length, 'choosing Deutsch reads one file and switches: ' + JSON.stringify(r) + ' ' + await tags() + errs);
    await p.click('#btn-lang'); await p.click('#lang-select [data-lang="ru"]');
    await p.click('#btn-lang'); await p.click('#lang-select [data-lang="de"]'); await p.waitForTimeout(100);
    r = await state();
    ok(await tags() === 'locales/de.js' && r.hero === de.status_ok && r.saved === 'de', 'a language already read is not read again: ' + await tags());
    await p.click('#btn-lang'); await p.click('#lang-select [data-lang="zh-Hant"]'); await p.waitForTimeout(250);
    r = await state();
    ok(r.lang === 'zh-Hant' && r.code === '繁' && r.hero === dictOf('zh-Hant').status_ok, 'a second language: ' + JSON.stringify(r));
    await ctx.close();
  }
  for (const code of LOCALES) {
    const dict = dictOf(code);
    const { p, ctx, errs } = await open(browser, { storage: { 'krizygisk.lang': code }, wait: 400 });
    for (const tab of ['overview', 'settings', 'device', 'apps']) {
      await p.click('.tabbar button[data-tab="' + tab + '"]');
      // A label that the page extends itself ("Zygote (64-bit)") starts with the file's text.
      const wrong = await p.evaluate((d) => [...document.querySelectorAll('.view:not([hidden]) [data-i18n], .header [data-i18n], .tabbar [data-i18n]')]
        .filter((e) => { const want = d[e.getAttribute('data-i18n')]; return want === undefined || (e.textContent !== want && !e.textContent.startsWith(want + ' ')); })
        .map((e) => e.getAttribute('data-i18n') + '=' + e.textContent).slice(0, 5), dict);
      ok(!wrong.length, `${code}/${tab}: texts that are not the file's: ${wrong}`);
    }
    const r = await p.evaluate(() => ({ lang: document.documentElement.lang, tags: document.querySelectorAll('script[src^="locales/"]').length,
      aria: document.getElementById('btn-reload').getAttribute('aria-label'), place: document.getElementById('app-search').placeholder, hero: document.getElementById('hero-title').textContent }));
    ok(r.lang === code && r.tags === 1 && r.aria === dict.reload && r.place === dict.search_apps && r.hero === dict.status_ok && !errs.length, `${code}: one file, the page in that language: ${JSON.stringify(r)} ${errs}`);
    await ctx.close();
  }
  {
    // A saved language whose file cannot be read: English, no error.
    const { p, ctx, errs } = await open(browser, { storage: { 'krizygisk.lang': 'fr' }, block: '**/locales/fr.js', wait: 500 });
    const r = await p.evaluate(() => ({ lang: document.documentElement.lang, hero: document.getElementById('hero-title').textContent, pressed: document.querySelector('#lang-select [aria-pressed="true"]').dataset.lang }));
    ok(r.lang === 'en' && r.hero === 'All systems working' && r.pressed === 'en' && !errs.length, 'a saved language that cannot be read falls back to English: ' + JSON.stringify(r) + errs);
    await ctx.close();
    // Files that answer late: English meanwhile, and the last tap wins, on the language in use too.
    const late = (code, ms) => ({ block: '**/locales/' + code + '.js', delay: ms });
    const look = (q) => q.evaluate(() => ({ lang: document.documentElement.lang, saved: localStorage.getItem('krizygisk.lang'), tab: document.querySelector('.tabbar button').textContent.trim() }));
    const tap = async (q, code) => { await q.click('#btn-lang'); await q.click('#lang-select [data-lang="' + code + '"]'); };
    const d = await open(browser, { storage: { 'krizygisk.lang': 'de' }, ...late('de', 900), wait: 400 });
    let s = await look(d.p);
    ok(s.lang === 'en' && s.tab === 'Overview', 'a saved language that answers late: English meanwhile ' + JSON.stringify(s));
    await d.p.waitForTimeout(900); s = await look(d.p);
    ok(s.lang === 'de' && s.tab === dictOf('de').tab_overview && !d.errs.length, '... and then that language ' + JSON.stringify(s) + d.errs);
    await d.ctx.close();
    const e = await open(browser, { storage: { 'krizygisk.lang': 'ru' }, ...late('de', 700) });
    await tap(e.p, 'de'); await tap(e.p, 'ru'); await e.p.waitForTimeout(1000); s = await look(e.p);
    ok(s.lang === 'ru' && s.saved === 'ru' && !e.errs.length, 'a tap on the language in use cancels the one still loading ' + JSON.stringify(s) + e.errs);
    await e.ctx.close();
    // Chosen in the menu and not readable: a message, and the language stays as it was.
    const c = await open(browser, { storage: { 'krizygisk.lang': 'en' }, block: '**/locales/it.js' });
    await c.p.click('#btn-lang'); await c.p.click('#lang-select [data-lang="it"]'); await c.p.waitForTimeout(300);
    const q = await c.p.evaluate(() => ({ lang: document.documentElement.lang, saved: localStorage.getItem('krizygisk.lang'), toast: document.getElementById('toast').textContent, cls: document.getElementById('toast').className }));
    ok(q.lang === 'en' && q.saved === 'en' && q.toast === 'Could not load this language' && /error/.test(q.cls) && !c.errs.length, 'a language that cannot be read: a message and no switch: ' + JSON.stringify(q));
    await c.ctx.close();
  }
  if (!WRAPPED) {
    const { p, ctx } = await open(browser, { storage: { 'krizygisk.lang': 'en' } });
    const r = await p.evaluate(() => { kzLocale('de', ['x']); kzLocale('xx', Object.keys(I18N.en)); kzLocale('__proto__', Object.keys(I18N.en)); return Object.keys(I18N).join(); });
    ok(r === 'ru,en', 'a file of another length or an unknown code is not taken: ' + r);
    await ctx.close();
  }

  // ---- motion: the status lamps breathe, the badge sends out a ring, a glint crosses the logo;
  // only opacity and transform move, and reduced motion stops all of it
  {
    const running = (p) => p.evaluate(() => document.getAnimations().filter((a) => a.playState === 'running')
      .map((a) => a.animationName + '@' + (a.effect.target.id || String(a.effect.target.className).split(' ').pop()) + (a.effect.pseudoElement || '')).sort().join());
    const { p, ctx } = await open(browser, { wait: 700, width: 412 });  // up to 380 px the logo is not shown
    let run = await running(p);
    ok((run.match(/lamp@[\w-]+::before/g) || []).length === 3 && /halo@hero-icon::after/.test(run) && /glint@logo::after/.test(run), 'three lamps, the hero ring and the logo glint run: ' + run);
    await ctx.close();
    const d = await open(browser, { wait: 700, status: { prop: PROP.replace('daemon_64_status=running', 'daemon_64_status=crashed') } });
    run = await running(d.p);
    ok(/lamp-alert@[\w-]+::before/.test(run), 'a part that is down blinks faster: ' + run);
    await d.ctx.close();
    const frames = [...css.matchAll(/@keyframes\s+([\w-]+)\s*\{((?:[^{}]*\{[^{}]*\})*)\s*\}/g)];
    const other = frames.filter((m) => /[\w-]+\s*:/.test(m[2].replace(/\b(opacity|transform)\s*:[^;}]*;?/g, ''))).map((m) => m[1]);
    ok(frames.length >= 8 && !other.length, 'every animation moves only opacity and transform (' + frames.length + ' keyframe sets): ' + other);
    const m = await open(browser, { motion: 'reduce', wait: 700 });
    const still = await m.p.evaluate(() => document.getAnimations().length);
    ok(still === 0, 'reduced motion: nothing animates (' + still + ')');
    await m.ctx.close();
  }

  // ---- no stray English in RU
  {
    const { p, ctx } = await open(browser, { wait: 500 });
    const allow = /^(bit|root|KriZygisk|Zygisk|Zygote|ZN|Root|KernelSU|SUSFS|ABI|SDK|Android|PLT|YukiPLT|ByteHook|LSPlt|Liquid|Glass|ASB|AutoSystemBoost|DenyList|system_server|dmesg|UID|inotify|resetprop|OnePlus|ColorOS|Telegram|config\.prop|spoof\.prop|packages\.list|UTF|NUL|RU|EN|ro\.[a-z_.]+|ksud|LSPosed|ZN Module|Developers|someone|Riru|module|surfaceflinger|ELF|init|Next|arm64|android15|gabcdef|kri|abc1234|release|com\.[a-z_.]+|org\.[a-z_.]+)$/;
    const bad = await p.evaluate((allowSrc) => {
      const allowRe = new RegExp(allowSrc);
      const out = [];
      const walk = (root) => {
        const w = document.createTreeWalker(root, NodeFilter.SHOW_TEXT);
        for (let n = w.nextNode(); n; n = w.nextNode()) {
          const el = n.parentElement; if (!el || el.closest('[hidden]') || el.closest('#lang-select') || el.closest('script,style') || el.closest('.mono,.module-name,.module-meta,.module-desc,.app-pkg,.app-label,.subtitle,.tile-value')) continue;
          (n.nodeValue.match(/[A-Za-z][A-Za-z0-9_.\-]{2,}/g) || []).map((wd) => wd.replace(/[.\-]+$/, '')).forEach((wd) => { if (!allowRe.test(wd)) out.push(wd); });
        }
        document.querySelectorAll('[aria-label],[placeholder]').forEach((e) => { const v = (e.getAttribute('aria-label') || '') + ' ' + (e.getAttribute('placeholder') || ''); (v.match(/[A-Za-z]{3,}/g) || []).forEach((wd) => { if (!allowRe.test(wd)) out.push('attr:' + wd); }); });
      };
      walk(document.body);
      document.querySelector('[data-tab="settings"]').click();
      walk(document.body);
      document.querySelector('[data-tab="device"]').click();
      walk(document.body);
      document.querySelector('[data-tab="apps"]').click();
      walk(document.body);
      return out;
    }, allow.source);
    ok(!bad.length, 'hardcoded non-Russian words in the RU UI: ' + [...new Set(bad)].join(', '));
    await ctx.close();
  }

  // ---- layout matrix (a module's meta line is one line by design: what does not fit is clipped
  // with an ellipsis, so only its own box is checked, not the clipped spans inside it)
  let cases = 0;
  const matrix = [];
  for (const scheme of ['dark', 'light']) for (const lang of ['ru', 'en']) for (const width of [320, 360, 390, 412, 560]) for (const fs of [1, 1.3]) {
    if (scheme === 'light' && (fs !== 1 || width === 390)) continue;
    matrix.push([scheme, lang, width, fs]);
  }
  for (const lang of LOCALES) for (const width of [320, 412]) matrix.push(['dark', lang, width, 1]);
  for (const [scheme, lang, width, fs] of matrix) {
    const { p, ctx, errs } = await open(browser, { scheme, width, height: 800, storage: { 'krizygisk.lang': lang }, wait: 400 });
    cases++;
    for (const tab of ['overview', 'settings', 'device', 'apps']) {
      const r = await p.evaluate(async ({ tab, fs }) => {
        if (fs !== 1) document.documentElement.style.fontSize = (15 * fs) + 'px', document.body.style.fontSize = (15 * fs) + 'px';
        document.querySelector('.tabbar button[data-tab="' + tab + '"]').click(); await new Promise((res) => requestAnimationFrame(() => requestAnimationFrame(res)));
        const o = { overflow: document.documentElement.scrollWidth > innerWidth + 1, small: [], spill: [] };
        // The fixed top-bar icon buttons are the deliberately compact, family-unified control
        // shared across KriZygisk / KRINTEGRITY / KriSUSFS (37px); WCAG 2.5.8 AA asks for 24px, so
        // they are held to a 36px floor. Every in-content / tab-bar control keeps the 44px (AAA) target.
        document.querySelectorAll('.view:not([hidden]) button, .tabbar button, .icon-button, .view:not([hidden]) .toggle-row').forEach((b) => { const r = b.getBoundingClientRect(); const min = b.classList.contains('icon-button') ? 36 : 43.5; if (r.width && r.height < min) o.small.push((b.id || b.dataset.lang || b.dataset.engine || b.dataset.filter || b.className) + ':' + r.height.toFixed(0)); });
        document.querySelectorAll('.view:not([hidden]) .card, .view:not([hidden]) .hero').forEach((c) => { const cr = c.getBoundingClientRect(); c.querySelectorAll('*').forEach((e) => { const r = e.getBoundingClientRect(); if (r.width && !e.parentNode.closest('.module-meta') && (r.right > cr.right + 1 || r.left < cr.left - 1)) o.spill.push(e.className || e.tagName); }); });
        return o;
      }, { tab, fs });
      ok(!r.overflow, `page overflow ${scheme} ${lang} ${width} fs${fs} ${tab}`);
      ok(!r.small.length, `touch target < 44px ${scheme} ${lang} ${width} fs${fs} ${tab}: ${r.small.slice(0, 5)}`);
      ok(!r.spill.length, `element outside its card ${scheme} ${lang} ${width} fs${fs} ${tab}: ${[...new Set(r.spill)].slice(0, 5)}`);
    }
    ok(!errs.length, 'page errors ' + errs);
    if (SHOTS && fs === 1 && (width === 360 || width === 412)) {
      await p.click('.tabbar button[data-tab="overview"]');
      await p.screenshot({ path: `${SHOTS}/krz-${scheme}-${lang}-${width}-overview.png`, fullPage: true });
      await p.click('.tabbar button[data-tab="apps"]');
      await p.screenshot({ path: `${SHOTS}/krz-${scheme}-${lang}-${width}-apps.png`, fullPage: true });
    }
    await ctx.close();
  }
  console.log(`layout cases: ${cases} (x4 tabs)`);
  if (WRAPPED) console.log('release script is wrapped: I18N/shortVersion internals are checked on the source run');

  // ---- AMOLED, reduced motion, focus, contrast
  {
    const { p, ctx } = await open(browser, { scheme: 'dark' });
    const r = await p.evaluate(() => ({ body: getComputedStyle(document.body).backgroundColor, html: getComputedStyle(document.documentElement).backgroundColor, tab: getComputedStyle(document.querySelector('.tabbar')).backgroundColor, card: getComputedStyle(document.querySelector('.card')).backgroundColor, toastBlur: getComputedStyle(document.getElementById('toast')).backdropFilter }));
    ok(r.body === 'rgb(0, 0, 0)' && r.html === 'rgb(0, 0, 0)' && r.tab === 'rgb(0, 0, 0)', 'AMOLED black page/tabbar ' + JSON.stringify(r));
    ok(r.card !== 'rgb(0, 0, 0)' && r.toastBlur === 'none', 'cards a step above black, no blur ' + JSON.stringify(r));
    await p.keyboard.press('Tab');
    const f = await p.evaluate(() => { const e = document.activeElement; return { tag: e.tagName, outline: getComputedStyle(e).outlineStyle }; });
    ok(f.outline !== 'none', 'keyboard focus ring ' + JSON.stringify(f));
    await ctx.close();
    const m = await open(browser, { motion: 'reduce' });
    const anim = await m.p.evaluate(() => getComputedStyle(document.querySelector('.view')).animationName + '|' + getComputedStyle(document.querySelector('.switch')).transitionDuration);
    ok(anim.startsWith('none|0s'), 'reduced motion ' + anim);
    await m.ctx.close();
    for (const scheme of ['dark', 'light']) {
      const c = await open(browser, { scheme });
      const res = await c.p.evaluate(() => {
        const v = (n) => getComputedStyle(document.documentElement).getPropertyValue(n).trim();
        // The release CSS writes #abc for #aabbcc (tightenCustomProps): expand it first.
        const rgb = (h) => { h = h.replace('#', ''); if (h.length === 3) h = h.replace(/./g, '$&$&'); return [0, 2, 4].map((i) => parseInt(h.substr(i, 2), 16) / 255).map((x) => (x <= 0.03928 ? x / 12.92 : Math.pow((x + 0.055) / 1.055, 2.4))); };
        const L = (h) => { const [r, g, b] = rgb(h); return 0.2126 * r + 0.7152 * g + 0.0722 * b; };
        const cr = (a, b) => { const x = L(v(a)), y = L(v(b)); return (Math.max(x, y) + 0.05) / (Math.min(x, y) + 0.05); };
        return [['--text', '--panel', 4.5], ['--text', '--bg', 4.5], ['--muted', '--panel', 4.5], ['--muted', '--bg', 4.5], ['--muted', '--sunk', 4.5], ['--good', '--panel', 4.5], ['--warn', '--panel', 4.5],
          ['--bad', '--panel', 4.5], ['--accent-text', '--accent-soft', 4.5], ['--good', '--good-bg', 4.5], ['--warn', '--warn-bg', 4.5], ['--bad', '--bad-bg', 4.5], ['--on-accent', '--accent', 4.5], ['--accent', '--bg', 3]]
          .map(([a, b, need]) => [a + '/' + b, +cr(a, b).toFixed(2), need]);
      });
      res.forEach(([pair, ratio, need]) => ok(ratio >= need, `contrast ${scheme} ${pair} ${ratio} < ${need}`));
      if (scheme === 'dark') console.log('contrast dark: ' + res.map((x) => x[0] + ' ' + x[1]).join(', '));
      await c.ctx.close();
    }
  }

  // ---- theme switch (dark / light / Liquid Glass), edge to edge
  {
    // No stored choice: follows the system scheme.
    for (const scheme of ['dark', 'light']) {
      const c = await open(browser, { scheme });
      const r = await c.p.evaluate(() => ({ theme: document.documentElement.dataset.theme, checked: [...document.querySelectorAll('#theme-toggle [aria-checked="true"]')].map((b) => b.dataset.themeChoice), meta: document.querySelector('meta[name="theme-color"]').content }));
      ok(r.theme === scheme && r.checked.length === 1 && r.checked[0] === scheme && r.meta === (scheme === 'light' ? '#F1F2F4' : '#000000'), 'theme follows system ' + scheme + ' ' + JSON.stringify(r));
      await c.ctx.close();
    }
    // Switching: attribute, stored choice, switch state; survives a reload.
    const { p, ctx, errs } = await open(browser, { scheme: 'dark' });
    await p.click('#theme-toggle [data-theme-choice="glass"]');
    let r = await p.evaluate(() => {
      const cs = (s) => getComputedStyle(document.querySelector(s));
      return { theme: document.documentElement.dataset.theme, stored: localStorage.getItem('krizygisk.theme'), checked: document.querySelector('#theme-toggle [aria-checked="true"]').dataset.themeChoice,
        cardBlur: cs('.card').backdropFilter, heroBlur: cs('.hero').backdropFilter, tabBlur: cs('.tabbar').backdropFilter, tileBlur: cs('.tile').backdropFilter, cardBg: cs('.card').backgroundColor, body: cs('body').backgroundImage };
    });
    ok(r.theme === 'glass' && r.stored === 'glass' && r.checked === 'glass', 'glass selected and stored ' + JSON.stringify(r));
    ok(/blur/.test(r.cardBlur) && /blur/.test(r.heroBlur) && /blur/.test(r.tabBlur) && r.tileBlur === 'none', 'glass blurs large surfaces only ' + JSON.stringify(r));
    // Owner 04.12: ASB's Liquid Glass material on ASB's black canvas (rgba(12, 18, 15, 0.52)).
    r.bodyBg = await p.evaluate(() => getComputedStyle(document.body).backgroundColor);
    ok(r.cardBg === 'rgba(12, 18, 15, 0.52)' && r.body === 'none' && r.bodyBg === 'rgb(0, 0, 0)', 'glass cards use ASB glass surfaces over a black canvas ' + JSON.stringify(r));
    // Chromium hands localStorage to its browser process a moment later; a reload right away may lose
    // it, and on a busy CI runner half a second was not always enough (the run on main of the v4.9
    // commit). A lost write is the browser's, not the page's: the choice is made again with a longer
    // wait, and the check still is that a stored choice comes back after a reload.
    let kept = false;
    for (const wait of [500, 1500, 4000]) {
      await p.waitForTimeout(wait);
      await p.reload(); await p.waitForTimeout(300);
      kept = await p.evaluate(() => document.documentElement.dataset.theme === 'glass');
      if (kept) break;
      await p.click('#theme-toggle [data-theme-choice="glass"]');
    }
    ok(kept, 'glass survives reload');
    await p.focus('#theme-toggle [data-theme-choice="glass"]');
    await p.keyboard.press('ArrowRight');
    r = await p.evaluate(() => ({ theme: document.documentElement.dataset.theme, focus: document.activeElement.dataset.themeChoice }));
    ok(r.theme === 'dark' && r.focus === 'dark', 'arrow keys move the theme radio ' + JSON.stringify(r));
    await p.click('#theme-toggle [data-theme-choice="light"]');
    r = await p.evaluate(() => ({ bg: getComputedStyle(document.body).backgroundColor, blur: getComputedStyle(document.querySelector('.card')).backdropFilter, meta: document.querySelector('meta[name="theme-color"]').content }));
    ok(r.bg === 'rgb(241, 242, 244)' && r.blur === 'none' && r.meta === '#F1F2F4', 'light theme opaque ' + JSON.stringify(r));
    ok(!errs.length, 'no page errors while switching themes ' + errs);
    // Liquid Glass keeps the dark text palette: same contrast tokens as dark.
    const tok = await p.evaluate(() => { document.documentElement.dataset.theme = 'glass'; const v = (n) => getComputedStyle(document.documentElement).getPropertyValue(n).trim(); return ['--text', '--muted', '--panel', '--accent-text', '--good', '--warn', '--bad'].map(v).join(' '); });
    ok(tok === '#ECEEF1 #A3AAB5 #0A0C0F #5FF0C2 #72D898 #F2B366 #FF9E94', 'glass text tokens = dark ' + tok);
    // Edge to edge: insets from the manager move the content clear of the system bars.
    const pad = await p.evaluate(() => {
      const s = document.createElement('style'); s.textContent = ':root{--window-inset-top:40px;--window-inset-bottom:24px}'; document.head.appendChild(s);
      return { main: getComputedStyle(document.querySelector('main')).paddingTop, tab: getComputedStyle(document.querySelector('.tabbar')).bottom, htmlBg: getComputedStyle(document.documentElement).backgroundImage };
    });
    ok(pad.main === '56px' && pad.tab === '34px', 'insets applied top/bottom ' + JSON.stringify(pad));
    ok(/mui\.kernelsu\.org\/internal\/insets\.css/.test(html) && html.indexOf('insets.css') < html.search(/<link rel="?stylesheet"? href="?style\.css"?>/), 'insets stylesheet requested before style.css');
    await ctx.close();
    for (const w of [320, 360, 412]) {
      const c = await open(browser, { width: w, storage: { 'krizygisk.theme': 'glass' } });
      const g = await c.p.evaluate(() => { const h = document.querySelector('.header').getBoundingClientRect(); const t = document.getElementById('theme-toggle').getBoundingClientRect(); const rl = document.getElementById('btn-reload').getBoundingClientRect(); return { sw: document.documentElement.scrollWidth, cw: document.documentElement.clientWidth, inside: t.right <= h.right + 0.5 && rl.right <= h.right + 0.5 && t.right <= rl.left }; });
      ok(g.sw <= g.cw && g.inside, `header fits at ${w}px with the switch ` + JSON.stringify(g));
      if (SHOTS && w === 360) await c.p.screenshot({ path: path.join(SHOTS, 'krizygisk-glass-360.png'), fullPage: false });
      await c.ctx.close();
    }
  }

  // ---- ASB module tile, no hiding disclaimer, ASB-style switches
  {
    ok(!/srp_not_hiding|не скрывает root|does not hide root/.test(html + src), 'hiding disclaimer removed from the WebUI');
    ok(/---ASB---/.test(src) && /AutoSystemBoost\/module\.prop|ASB_MODULE_DIR|\$a\/module\.prop/.test(src) && !/rm |touch |mv .*AutoSystemBoost/.test(src.split('---ASB---')[1].split('---CONFIG---')[0]), 'ASB probe is read-only');
    const cases = [
      ['absent', '', /^Не установлен$/, /^Модуль оптимизации$/, false],
      ['enabled + zygisk', 'installed=1\nversion=V66-test31\nversion_code=660\nzygisk=present\n', /^V66-test31$/, /^Включён · Zygisk: есть$/, true],
      ['parked', 'installed=1\nversion=V66\nzygisk=parked\n', /^V66$/, /^Включён · Zygisk: отложен$/, true],
      ['disabled', 'installed=1\nversion=V66\ndisabled=1\nzygisk=absent\n', /^V66$/, /^Выключен · Zygisk: нет$/, false],
      ['remove', 'installed=1\nversion=V66\nremove=1\n', /^V66$/, /^Будет удалён после перезагрузки$/, false],
      ['no version', 'installed=1\nzygisk=present\n', /^AutoSystemBoost$/, /^Включён/, true],
      ['hostile', 'installed=1\nversion=<img src=x onerror=alert(1)>$(reboot)\nzygisk=present\n', /^img srcx onerroralert\(1\)\(reboot\)$/, /есть/, true],
    ];
    for (const [name, asb, main, sub, on] of cases) {
      const c = await open(browser, { status: { asb } });
      const r = await c.p.evaluate(() => ({ v: document.getElementById('v-asb').textContent, s: document.getElementById('v-asb-sub').textContent, on: document.getElementById('t-asb').classList.contains('is-on'), img: document.querySelectorAll('#t-asb img').length }));
      ok(main.test(r.v) && sub.test(r.s) && r.on === on && r.img === 0, `ASB tile ${name} ` + JSON.stringify(r));
      await c.ctx.close();
    }
    for (const scheme of ['dark', 'light']) {
      const c = await open(browser, { scheme });
      await c.p.click('.tabbar button[data-tab="settings"]');
      const r = await c.p.evaluate(() => {
        const sw = document.querySelector('label[for="custom-linker"] .switch');
        const off = getComputedStyle(sw); const res = { w: off.width, h: off.height, radius: off.borderRadius, offBg: off.backgroundImage };
        document.getElementById('custom-linker').checked = true;
        const on = getComputedStyle(sw); res.onBg = on.backgroundImage; res.knob = getComputedStyle(sw, '::after').transform;
        return res;
      });
      ok(r.w === '46px' && r.h === '27px' && r.radius === '14px' && /linear-gradient/.test(r.onBg) && r.knob !== 'none', `ASB-style switch ${scheme} ` + JSON.stringify(r));
      const d = await c.p.evaluate(() => {
        const bar = getComputedStyle(document.querySelector('.tabbar'));
        const act = document.querySelector('.tabbar [aria-current="page"] .tab-ico'), idle = document.querySelector('.tabbar button:not([aria-current="page"]) .tab-ico');
        const b = document.querySelector('.tabbar').getBoundingClientRect();
        return { radius: bar.borderRadius, pos: bar.position, floating: innerHeight - b.bottom >= 9.5 && b.left >= 11.5, active: getComputedStyle(act).backgroundImage, idle: getComputedStyle(idle).backgroundImage, h: document.querySelector('.tabbar button').getBoundingClientRect().height };
      });
      ok(d.radius === '31px' && d.pos === 'fixed' && d.floating && /linear-gradient/.test(d.active) && d.idle === 'none' && d.h >= 60, `ASB-style dock ${scheme} ` + JSON.stringify(d));
      await c.ctx.close();
    }
  }

  // ---- "All working" hero in ASB's hue (AMOLED and Liquid Glass), darker cards
  for (const theme of ['dark', 'glass']) {
    const c = await open(browser, { scheme: 'dark', storage: { 'krizygisk.theme': theme } });
    const r = await c.p.evaluate(() => { const h = document.getElementById('hero'); const cs = getComputedStyle(h);
      return { tone: h.className, bg: cs.backgroundImage + ' ' + cs.backgroundColor, title: getComputedStyle(document.getElementById('hero-title')).color,
        value: getComputedStyle(document.getElementById('v-monitor')).color, card: getComputedStyle(document.querySelector('.card')).backgroundImage + ' ' + getComputedStyle(document.querySelector('.card')).backgroundColor }; });
    // The cover's emerald (#3EE6B0) and mint (#5FF0C2) since the owner aligned the WebUI with banner.png.
    ok(/tone-ok/.test(r.tone) && /rgba\(62, 230, 176/.test(r.bg) && !/rgb\(13, 31, 20\)/.test(r.bg) && r.title === 'rgb(62, 230, 176)' && r.value === 'rgb(95, 240, 194)', `ASB-hue hero ${theme} ` + JSON.stringify(r));
    if (theme === 'dark') ok(/rgb\(2, 3, 4\)/.test(r.card), 'darker AMOLED cards ' + r.card);
    // owner 03.12: the app list is no darker or lighter than the cards on the other pages
    const same = await c.p.evaluate(() => { const bg = (e) => { const s = getComputedStyle(e); return s.backgroundImage + ' ' + s.backgroundColor; };
      return [bg(document.querySelector('.list-card')), ...[...document.querySelectorAll('.card:not(.list-card)')].map(bg)]; });
    // owner 05.12: the list's own wash runs top to bottom, darker at the top and lighter below;
    // the base under it stays the shade of every other card
    const base = (b) => { const i = b.lastIndexOf('), '); return i < 0 ? b : b.slice(i + 3); };
    ok(same.every((b) => base(b) === base(same[0])), `every card one base shade ${theme}: ` + [...new Set(same)].join(' / '));
    if (theme === 'glass') {
      const m = /^linear-gradient\(rgba\(255, 255, 255, ([0-9.]+)\), rgba\(255, 255, 255, ([0-9.]+)\)\)/.exec(same[0]);
      ok(m && +m[1] < +m[2], 'app list darker at the top, lighter below ' + same[0]);
    }
    await c.ctx.close();
  }

  // ---- watcher rendering, hostile values
  {
    const { p, ctx } = await open(browser, { status: { watch: 'watcher_mode=<script>x</script>\nlast_result=error\nlast_error=malformed\nreload_total=9\n' }, wait: 500 });
    const r = await p.evaluate(() => ({ imgs: document.querySelectorAll('.card img').length,
      mode: document.getElementById('v-watch-mode').textContent, last: document.getElementById('v-watch-last').textContent }));
    ok(r.imgs === 0 && !/[<>]/.test(r.mode), 'hostile status values inert ' + JSON.stringify(r));
    ok(/Отклонено/.test(r.last) && /повреждённая строка/.test(r.last), 'watcher error shown with the kept list ' + r.last);
    await ctx.close();
  }
  // ---- v4.2: launch.status row (median, starts without modules); missing file shows '-'
  for (const [ls, want] of [['samples=32\nmedian_us=850\nskipped_samples=3\n', /^медиана 850 мкс · 3 из 32 без запроса к демону$/], ['', /^-$/], ['median_us=<b>\nsamples=x\n', /^-$/]]) {
    const { p, ctx } = await open(browser, { status: { ls }, wait: 500 });
    const v = await p.evaluate(() => document.getElementById('v-launch').textContent);
    ok(want.test(v), 'launch row ' + JSON.stringify(v));
    await ctx.close();
  }
  ok(/---LS---/.test(src) && /launch\.status/.test(src), 'status command reads launch.status');
  // ---- v2.8: the safe resetprop card is gone; the pass runs by itself at boot (no UI, no API)
  {
    ok(!/srp|safe-resetprop|safe_resetprop|SRP_/.test(html + src), 'no resetprop card, handler, endpoint, constant or string left in the WebUI');
    ok(!/\.key-list|\.confirm\b/.test(css), 'no CSS left for the removed card');
    const { p, ctx } = await open(browser, { wait: 400 });
    // no background work: no timer after the page settled
    const t0 = await p.evaluate(() => window.__timers); const n0 = await p.evaluate(() => window.__cmds.length);
    await p.waitForTimeout(3000);
    const t1 = await p.evaluate(() => window.__timers); const n1 = await p.evaluate(() => window.__cmds.length);
    ok(n1 === n0 && t1 - t0 <= 1, `idle page: commands ${n0}->${n1}, timers ${t0}->${t1}`);
    await ctx.close();
  }
  // ---- unmount owner tile (kernel_hiding.status)
  {
    const KH_KERNEL = 'schema=1\nmode=auto\nsusfs=detected\nsusfs_version=v1.5.9\nunmount_owner=kernel\n';
    const KH_OWN = 'schema=1\nmode=auto\nsusfs=absent\nsusfs_version=\nunmount_owner=krizygisk\n';
    const read = (p) => p.evaluate(() => ({ hidden: document.getElementById('t-hiding').hidden, v: document.getElementById('v-hiding').textContent,
      sub: document.getElementById('v-hiding-sub').textContent, tone: document.getElementById('v-hiding').dataset.tone || '' }));
    for (const [name, kh, lang, check] of [
      ['kernel ru', KH_KERNEL, 'ru', (r) => !r.hidden && r.v === 'Ядро' && r.sub === 'SUSFS v1.5.9' && r.tone === 'good'],
      ['kernel en', KH_KERNEL, 'en', (r) => !r.hidden && r.v === 'Kernel' && r.sub === 'SUSFS v1.5.9'],
      ['kernel forced, no susfs', KH_KERNEL.replace('susfs=detected', 'susfs=no_answer').replace('v1.5.9', ''), 'ru', (r) => !r.hidden && r.v === 'Ядро' && r.sub === 'KriZygisk не дублирует'],
      ['own', KH_OWN, 'ru', (r) => !r.hidden && r.v === 'KriZygisk' && r.sub === 'Размонтирует сам' && r.tone === ''],
      ['own en', KH_OWN, 'en', (r) => !r.hidden && r.v === 'KriZygisk' && r.sub === 'Unmounts by itself'],
      ['missing file', '', 'ru', (r) => r.hidden],
      ['unknown owner', 'unmount_owner=magisk\n', 'ru', (r) => r.hidden],
      ['hostile version', KH_KERNEL.replace('v1.5.9', '<img src=x onerror=alert(1)>'), 'ru', (r) => !r.hidden && r.v === 'Ядро' && r.sub === 'SUSFS' && !/[<>]/.test(r.sub)],
    ]) {
      const { p, ctx } = await open(browser, { status: { kh }, storage: { 'krizygisk.lang': lang }, wait: 400 });
      const r = await read(p);
      ok(check(r), `hiding tile ${name} ` + JSON.stringify(r));
      await ctx.close();
    }
    const { p, ctx } = await open(browser, { wait: 400 });
    const cmd = await p.evaluate(() => window.__cmds.find((c) => /---PROP---/.test(c)) || '');
    ok(/---KH---/.test(cmd) && /base64 < \/data\/system_de\/kzd\/kernel_hiding\.status/.test(cmd), 'status command reads kernel_hiding.status');
    await ctx.close();
  }
  // ---- module results, crash suspension, new settings, report
  {
    const MS = 'schema=1\nreporter=system_server\nmodule=lsposed|loaded\nmodule=znmod|no_entry\n';
    const CP = 'schema=1\nenabled=1\nboot_id=b\nsuspended=znmod\n';
    {
      const { p, ctx } = await open(browser, { status: { ms: MS }, storage: { 'krizygisk.lang': 'ru' }, wait: 400 });
      const r = await p.evaluate(() => ({ states: [...document.querySelectorAll('#module-list [data-state]')].map((b) => b.dataset.state + ':' + b.textContent),
        banner: document.getElementById('v-suspended').hidden }));
      ok(r.states.join(',') === 'loaded:Загружен,no_entry:Нет точки входа' && r.banner, 'module result badges ' + JSON.stringify(r));
      await ctx.close();
    }
    {
      const { p, ctx } = await open(browser, { status: { ms: MS, cp: CP }, storage: { 'krizygisk.lang': 'en' }, wait: 400 });
      const r = await p.evaluate(() => ({ states: [...document.querySelectorAll('#module-list [data-state]')].map((b) => b.dataset.state),
        banner: document.getElementById('v-suspended').textContent, hidden: document.getElementById('v-suspended').hidden }));
      ok(r.states.join(',') === 'loaded,suspended' && !r.hidden && /^ZN Module: crashed Zygote/.test(r.banner), 'suspension beats the load result and shows a banner ' + JSON.stringify(r));
      await ctx.close();
    }
    // v3.5: the reject causes get their own badge and one banner line saying what to do.
    const RJ = 'schema=1\nreporter=app\nmodule=lsposed|loaded\nmodule=znmod|rejected_incomplete\n';
    for (const [lang, badge, line] of [['en', 'Rejected: incomplete', /^ZN Module: did not register with the Zygisk API\. Probably made for another Zygisk or API version: update it or ask its author$/],
      ['ru', 'Отклонён: неполный', /^ZN Module: не зарегистрировался в Zygisk API\. .*обновите его или спросите автора$/]]) {
      const { p, ctx } = await open(browser, { status: { ms: RJ }, storage: { 'krizygisk.lang': lang }, wait: 400 });
      const r = await p.evaluate(() => ({ states: [...document.querySelectorAll('#module-list [data-state]')].map((b) => b.dataset.state + ':' + b.textContent),
        banner: document.getElementById('v-suspended').textContent, hidden: document.getElementById('v-suspended').hidden }));
      ok(r.states.join(',') === 'loaded:' + (lang === 'en' ? 'Loaded' : 'Загружен') + ',rejected_incomplete:' + badge && !r.hidden && line.test(r.banner), 'rejected_incomplete badge and banner (' + lang + ') ' + JSON.stringify(r));
      await ctx.close();
    }
    {
      const both = 'schema=1\nreporter=app\nmodule=lsposed|rejected_api\nmodule=znmod|rejected_unregistered\n';
      const { p, ctx } = await open(browser, { status: { ms: both, cp: CP }, storage: { 'krizygisk.lang': 'en' }, wait: 400 });
      const r = await p.evaluate(() => ({ states: [...document.querySelectorAll('#module-list [data-state]')].map((b) => b.dataset.state + ':' + b.textContent),
        lines: document.getElementById('v-suspended').textContent.split('\n') }));
      ok(r.states.join(',') === 'rejected_api:Rejected: API version,suspended:Off until reboot' && r.lines.length === 2 && /^ZN Module: crashed/.test(r.lines[0]) && /^LSPosed: did not register/.test(r.lines[1]),
        'suspension line first, rejected_api second ' + JSON.stringify(r));
      await ctx.close();
    }
    {
      const { p, ctx } = await open(browser, { status: { ms: 'schema=1\nreporter=app\nmodule=lsposed|rejected_unregistered\nmodule=znmod|rejected\n' }, storage: { 'krizygisk.lang': 'en' }, wait: 400 });
      const r = await p.evaluate(() => ({ states: [...document.querySelectorAll('#module-list [data-state]')].map((b) => b.dataset.state + ':' + b.textContent),
        banner: document.getElementById('v-suspended').textContent }));
      ok(r.states.join(',') === 'rejected_unregistered:Rejected: not registered,rejected:Rejected' && /^LSPosed, ZN Module: did not register/.test(r.banner),
        'not registered and a bare rejected share one line ' + JSON.stringify(r));
      await ctx.close();
    }
    {
      const evil = 'module=lsposed|<img src=x onerror=alert(1)>\nmodule=x"><b>|loaded\nmodule=znmod|pwned\nsuspended=../../etc\n';
      const { p, ctx } = await open(browser, { status: { ms: evil, cp: evil }, wait: 400 });
      const r = await p.evaluate(() => ({ n: document.querySelectorAll('#module-list [data-state]').length, imgs: document.querySelectorAll('#module-list img, #module-list b').length,
        hidden: document.getElementById('v-suspended').hidden }));
      ok(r.n === 0 && r.imgs === 0 && r.hidden, 'hostile module status is ignored ' + JSON.stringify(r));
      await ctx.close();
    }
    {
      const { p, ctx } = await open(browser, { status: { config: 'denylist_mode=1\ncrash_protection=0\ndmesg_log=1\n' }, storage: { 'krizygisk.lang': 'ru' }, wait: 400 });
      let r = await p.evaluate(() => ({ cp: document.getElementById('crash-protection').checked, dm: document.getElementById('dmesg-log').checked,
        pressed: [...document.querySelectorAll('#denylist-mode-select button')].map((b) => b.getAttribute('aria-pressed')).join(','),
        hint: document.getElementById('denylist-mode-hint').textContent }));
      ok(!r.cp && r.dm && r.pressed === 'false,true,false' && r.hint === 'Размонтировать и не загружать модули', 'settings read from config.prop ' + JSON.stringify(r));
      // The switches live on the Settings page, "Log to dmesg" on the Device page: open, then tap.
      await p.click('.tabbar button[data-tab="settings"]'); await p.waitForTimeout(100);
      await p.click('#denylist-mode-select button[data-mode="0"]'); await p.waitForTimeout(200);
      await p.click('label[for="crash-protection"]'); await p.waitForTimeout(200);
      await p.click('.tabbar button[data-tab="device"]'); await p.click('label[for="dmesg-log"]'); await p.waitForTimeout(200);
      const cmds = await p.evaluate(() => window.__cmds.filter((c) => /config\.prop\.tmp/.test(c)).map((c) => (c.match(/printf '([a-z_]+=[0-9])/) || [])[1]));
      ok(cmds.join(',') === 'denylist_mode=0,crash_protection=1,dmesg_log=0', 'settings written ' + cmds.join(','));
      r = await p.evaluate(() => document.getElementById('denylist-mode-hint').textContent);
      ok(r === 'KriZygisk не размонтирует их и загружает модули', 'hint follows the mode ' + r);
      await ctx.close();
    }
    {
      // kernel_hiding Auto/Off disclosure (Device page): reads config.prop, writes the value, the
      // summary and hint follow, and the toast says the change lands on the next boot.
      const { p, ctx } = await open(browser, { status: { config: 'kernel_hiding=off\n' }, storage: { 'krizygisk.lang': 'ru' }, wait: 400 });
      await p.click('.tabbar button[data-tab="device"]'); await p.waitForTimeout(100);
      let r = await p.evaluate(() => ({
        pressed: [...document.querySelectorAll('#kernel-hiding-select button')].map((b) => b.dataset.kh + ':' + b.getAttribute('aria-pressed')).join(','),
        cur: document.getElementById('v-kh-current').textContent, hint: document.getElementById('kernel-hiding-hint').textContent }));
      ok(r.pressed === 'auto:false,off:true' && r.cur === 'Выкл' && r.hint === 'Размонтирует всегда сам KriZygisk', 'kernel_hiding read from config.prop ' + JSON.stringify(r));
      await p.click('details.more:has(#kernel-hiding-select) > summary'); await p.waitForTimeout(100);
      await p.click('#kernel-hiding-select button[data-kh="auto"]'); await p.waitForTimeout(200);
      const w = await p.evaluate(() => window.__cmds.filter((c) => /config\.prop\.tmp/.test(c)).map((c) => (c.match(/printf '([a-z_]+=[a-z0-9]+)/) || [])[1]).filter(Boolean));
      const r2 = await p.evaluate(() => ({ cur: document.getElementById('v-kh-current').textContent, toast: document.getElementById('toast').textContent }));
      ok(w.join(',') === 'kernel_hiding=auto' && r2.cur === 'Авто' && /перезагруз/.test(r2.toast), 'kernel_hiding written + reboot toast ' + JSON.stringify({ w, r2 }));
      await ctx.close();
    }
    {
      // A hand-set kernel_hiding=on (and an unset key) show Auto: the daemon treats anything but
      // off/0 as kernel-where-it-can, so the two-way control collapses them to Auto.
      const { p, ctx } = await open(browser, { status: { config: 'kernel_hiding=on\n' }, storage: { 'krizygisk.lang': 'en' }, wait: 400 });
      await p.click('.tabbar button[data-tab="device"]'); await p.waitForTimeout(100);
      const r = await p.evaluate(() => document.querySelector('#kernel-hiding-select button[aria-pressed="true"]').dataset.kh);
      ok(r === 'auto', 'kernel_hiding=on shows Auto ' + r);
      await ctx.close();
    }
    {
      const { p, ctx } = await open(browser, { wait: 400 });
      const def = await p.evaluate(() => ({ cp: document.getElementById('crash-protection').checked, dm: document.getElementById('dmesg-log').checked,
        mode: document.querySelector('#denylist-mode-select button[aria-pressed="true"]').dataset.mode }));
      ok(def.cp && !def.dm && def.mode === '2', 'defaults: protection on, dmesg off, mode 2 ' + JSON.stringify(def));
      const before = await p.evaluate(() => window.__cmds.filter((c) => /diagnostics/.test(c)).length);
      ok(before === 0, 'no report is built without a tap');
      await p.click('.tabbar button[data-tab="device"]'); await p.click('#btn-report'); await p.waitForTimeout(300);
      const r = await p.evaluate(() => ({ cmds: window.__cmds.filter((c) => /diagnostics/.test(c)), out: document.getElementById('v-report').textContent }));
      ok(r.cmds.length === 1 && r.cmds[0] === 'sh /data/adb/modules/krizygisk/diagnostics.sh export' && r.out === '/sdcard/Download/KriZygisk-report-20261130-120000.tar.gz', 'report on tap ' + JSON.stringify(r));
      await ctx.close();
    }
    const riteTexts = (k) => [...fs.readFileSync(path.join(__dirname, '../../src/webroot/script.js'), 'utf8').matchAll(new RegExp(`\\b${k}:\\s*"([^"]+)"`, 'g'))].map((m) => m[1]);
    // The rite over the page while the report is built: one at a time, says how it ended, leaves by itself or on a tap.
    for (const [end, report, text] of [['good', undefined, 'report_saved'], ['bad', { code: 1, stdout: '' }, 'report_failed'], ['slow', { code: 124, stdout: '' }, 'report_slow']]) {
      const { p, ctx } = await open(browser, { report, wait: 400, clock: true });
      await p.clock.runFor(600);
      await p.click('.tabbar button[data-tab="device"]'); await p.click('#btn-report'); await p.clock.runFor(300);
      // The release script is wrapped: the texts come from the built-in table, not from the page's t().
      const said = riteTexts(text);
      const look = () => p.evaluate((k) => { const all = document.querySelectorAll('.rite'), e = all[0];
        return { n: all.length, cls: e ? e.className : '', said: !!e && k.includes(e.lastChild.textContent), cells: e ? e.querySelectorAll('.rite-cell').length : 0 }; }, said);
      const during = await look();
      await p.evaluate(() => document.getElementById('btn-report').click()); await p.clock.runFor(2200);
      const done = await look();
      await p.clock.runFor(2500);
      const after = await look();
      ok(during.n === 1 && during.cells === 7 && !/done/.test(during.cls) && new RegExp(`done ${end}`).test(done.cls) && done.said && !after.n,
        `report rite (${end}): shown once, tells the result, gone afterwards ` + JSON.stringify([during, done, after]));
      if (end === 'good') {
        await p.evaluate(() => document.getElementById('btn-report').click()); await p.clock.runFor(100);
        await p.click('#rite'); await p.clock.runFor(400);
        ok(!(await look()).n, 'report rite: a tap closes it');
      }
      await ctx.close();
    }
    for (const [name, report] of [['failed', { code: 1, stdout: '' }], ['odd path', { code: 0, stdout: '<b>x</b>; rm -rf /\n' }]]) {
      const { p, ctx } = await open(browser, { report, wait: 400 });
      await p.click('.tabbar button[data-tab="device"]'); await p.click('#btn-report'); await p.waitForTimeout(300);
      const r = await p.evaluate(() => ({ out: document.getElementById('v-report').textContent, toast: document.getElementById('toast').className }));
      ok(r.out === '' && /error/.test(r.toast), `report ${name}: no path shown, error toast ` + JSON.stringify(r));
      await ctx.close();
    }
    // KZB-04: diagnostics.sh writes (scope, allow, ev) run one at a time, in call order, even
    // when the first one fails; a second write never starts before the first returns.
    if (!WRAPPED) {
      const { p, ctx } = await open(browser, { diagDelay: 80, wait: 400 });
      const r = await p.evaluate(async () => {
        window.__cmds.length = 0;
        const codes = (await Promise.all([diagRun(['ev a 1']), diagRun(['scope scope.prop m add 1']), diagRun(['ev c 3'])])).map((x) => x.code);
        return { codes, max: window.__maxInflight, cmds: window.__cmds.filter((c) => /diagnostics/.test(c)).map((c) => c.replace(/^.*diagnostics\.sh /, '')) };
      });
      ok(r.max === 1 && r.codes.join() === '0,0,0' && r.cmds.join('|') === 'ev a 1|scope scope.prop m add 1|ev c 3', 'diagnostics writes run one at a time, in order ' + JSON.stringify(r));
      await ctx.close();
    }
    // 124: the bridge gave up waiting while the shell still writes the archive: a neutral toast.
    for (const [lang, want] of [['ru', 'Отчёт собирается — проверьте «Загрузки» через минуту'], ['en', 'The report is still being built — check Download in a minute']]) {
      const { p, ctx } = await open(browser, { report: { code: 124, stdout: '', stderr: 'timeout' }, wait: 400, storage: { 'krizygisk.lang': lang } });
      await p.click('.tabbar button[data-tab="device"]'); await p.click('#btn-report'); await p.waitForTimeout(300);
      const r = await p.evaluate(() => ({ out: document.getElementById('v-report').textContent, toast: document.getElementById('toast').className, text: document.getElementById('toast').textContent }));
      ok(r.out === '' && !/error|hidden/.test(r.toast) && r.text === want, `report 124 (${lang}): still being built, not an error ` + JSON.stringify(r));
      await ctx.close();
    }
  }
  // ---- root manager bridge: every command is sent once. Up to v3.2 a command without an answer
  // after 1.2 s was sent again as exec(cmd), and the string KernelSU returns for that was read as
  // empty output. KernelSU / APatch answer through the callback; fake clock.
  {
    const calls = (p, re) => p.evaluate((src) => window.__calls.filter((c) => new RegExp(src).test(c[0])).map((c) => c[1]), re.source);
    const left = (p) => p.evaluate(() => Object.keys(window).filter((k) => /^exec_callback_/.test(k)).length);
    const k = await open(browser, { bridge: 'callback', delay: 2000, clock: true, storage: { 'krizygisk.lang': 'en' } });
    await k.p.clock.runFor(2100); await k.p.clock.runFor(2100);   // status; the app list waits for a page that shows it
    ok(!(await calls(k.p, /pm list packages/)).length, 'Overview alone reads no app list');
    await k.p.click('.tabbar button[data-tab="apps"]'); await k.p.clock.runFor(2100); await k.p.clock.runFor(500);
    let r = await k.p.evaluate(() => ({ hero: document.getElementById('hero-title').textContent, n: document.getElementById('v-modules-count').textContent,
      apps: document.getElementById('app-list').textContent.includes('com.example.app'), busy: document.getElementById('btn-reload').disabled }));
    let st = await calls(k.p, /---PROP---/), pm = await calls(k.p, /pm list packages/);
    ok(st.join() === '3' && pm.join() === '3', `KernelSU callback after 2 s: each command sent once, with a callback: status ${st} apps ${pm}`);
    ok(r.hero === 'All systems working' && r.n === '2' && r.apps && !r.busy && !(await left(k.p)) && !k.errs.length, 'KernelSU callback after 2 s: the page shows the answer ' + JSON.stringify(r) + k.errs);
    await k.p.click('.tabbar button[data-tab="device"]'); await k.p.click('#btn-report'); await k.p.clock.runFor(2100);
    r = await k.p.evaluate(() => document.getElementById('v-report').textContent);
    ok(r === '/sdcard/Download/KriZygisk-report-20261130-120000.tar.gz' && (await calls(k.p, /diagnostics\.sh export/)).join() === '3', 'KernelSU callback: the report is built once and its path shown: ' + r);
    await k.ctx.close();
    // No answer at all: one call, then code 124 after 30 s; nothing is sent again, the callback is gone.
    const h = await open(browser, { bridge: 'callback', hang: true, clock: true, storage: { 'krizygisk.lang': 'en' } });
    await h.p.evaluate(() => { window.__res = null; window.NeoZygiskWebUi.exec('echo direct').then((x) => { window.__res = x; }); });
    await h.p.clock.runFor(29000);
    r = await h.p.evaluate(() => ({ res: window.__res, busy: document.getElementById('btn-reload').disabled }));
    ok(r.res === null && r.busy, 'timeout: still waiting at 29 s ' + JSON.stringify(r));
    await h.p.clock.runFor(1500);
    r = await h.p.evaluate(() => ({ res: window.__res, busy: document.getElementById('btn-reload').disabled, toast: document.getElementById('toast').className }));
    ok(r.res && r.res.code === 124 && r.res.stderr === 'timeout' && r.res.stdout === '', 'timeout: code 124 after 30 s ' + JSON.stringify(r.res));
    ok(!r.busy && /error/.test(r.toast), 'timeout: the page stops loading and says so ' + JSON.stringify(r));
    await h.p.clock.runFor(61000);
    st = await calls(h.p, /---PROP---/);
    ok(st.join() === '3' && (await calls(h.p, /echo direct/)).join() === '3' && !(await left(h.p)), `timeout: each command sent once, no callback left: ${st}`);
    await h.ctx.close();
    // Output returned at once as a string (exec(cmd, opts, cb) answering synchronously).
    const s = await open(browser, { bridge: 'string', storage: { 'krizygisk.lang': 'en' }, wait: 400 });
    r = await s.p.evaluate(async () => ({ hero: document.getElementById('hero-title').textContent, n: document.getElementById('v-modules-count').textContent,
      direct: await window.NeoZygiskWebUi.exec('sh /data/adb/modules/krizygisk/diagnostics.sh status') }));
    st = await calls(s.p, /---PROP---/);
    ok(r.hero === 'All systems working' && r.n === '2' && r.direct.code === 0 && /^KriZygisk v2\.7/.test(r.direct.stdout) && st.join() === '3' && !(await left(s.p)),
      'synchronous string: read as the output, sent once ' + JSON.stringify(r) + ' ' + st);
    await s.ctx.close();
    // A bridge whose exec() takes the command only: the three-argument call throws (nothing ran),
    // the command alone is sent once.
    const o = await open(browser, { bridge: 'oneArg', storage: { 'krizygisk.lang': 'en' }, wait: 400 });
    r = await o.p.evaluate(() => document.getElementById('hero-title').textContent);
    st = await calls(o.p, /---PROP---/);
    ok(r === 'All systems working' && st.join() === '3,1', `exec(cmd) only: refused once, then run once: ${st} ${r}`);
    await o.ctx.close();
  }
  // ---- Settings, Device, Apps layout (U1-U5)
  {
    const W = 'schema=1\nwatcher_mode=inotify\nwatcher_watch_state=active\nreload_total=9\nreload_success=5\nreload_unchanged=1\nreload_error=3\ncoalesced_events_total=7\noverflow_total=0\nrewatch_total=2\n';
    for (const lang of ['ru', 'en']) {
      const { p, ctx, errs } = await open(browser, { width: 412, height: 915, wait: 400, storage: { 'krizygisk.lang': lang },
        status: { config: 'plt_engine=lsplt\ndenylist_mode=1\nanonymous_memory=1\ncustom_linker=0\n', watch: W,
          root: 'root=KSUN\nversion_text=ksud 3.4.2-402-g4db69eac (uapi: 6)\n' } });
      await p.click('.tabbar button[data-tab="settings"]');
      const s1 = await p.evaluate(() => {
        const box = (e) => { const r = e.getBoundingClientRect(); return [Math.round(r.left), Math.round(r.width)]; };
        const row = (id) => { const e = document.getElementById(id), r = e.parentElement; const cs = getComputedStyle(r); const b = r.getBoundingClientRect();
          return box(e).join() === [Math.round(b.left + parseFloat(cs.paddingLeft)), Math.round(b.width - parseFloat(cs.paddingLeft) - parseFloat(cs.paddingRight))].join(); };
        return { seg: row('plt-engine-select') && row('denylist-mode-select'), hero: ['v-set-engine', 'v-set-deny', 'v-set-protect'].map((id) => document.getElementById(id).textContent).join('|'),
          hints: [...document.querySelectorAll('#view-settings .slim .hint')].map((h) => h.textContent && h.closest('label').title === h.textContent).join() };
      });
      const want = lang === 'ru' ? 'LSPlt|Без модулей|2 из 4 вкл.' : 'LSPlt|No modules|2 of 4 on';
      ok(s1.seg && s1.hero === want && s1.hints === 'true,true,true,true', `Settings (${lang}): full-width segments, hero rows, a hint under each switch ` + JSON.stringify(s1));
      await p.click('label[for="anonymous-memory"] .switch'); await p.waitForTimeout(150);
      const after = await p.evaluate(() => document.getElementById('v-set-protect').textContent);
      ok(after === (lang === 'ru' ? '1 из 4 вкл.' : '1 of 4 on'), `Settings (${lang}): the count follows a switch ` + after);
      await p.click('.tabbar button[data-tab="device"]');
      const d = await p.evaluate(() => {
        const cells = (id) => [...document.querySelectorAll(`#${id} > div`)].map((c) => c.querySelector('b').textContent + (c.querySelector('b').dataset.tone || '') + '/' + c.querySelector('span').textContent).join(' ');
        const lines = (e) => { const r = document.createRange(); r.selectNodeContents(e); return new Set([...r.getClientRects()].map((x) => Math.round(x.top))).size; };
        return { rel: cells('v-watch-reloads'), ev: cells('v-watch-events'), root: document.getElementById('v-root').textContent + ' ' + document.getElementById('v-root-sub').textContent,
          btn: ['btn-report', 'btn-copy', 'btn-selftest'].map((id) => { const e = document.getElementById(id); return `${e.textContent}=${lines(e)}=${e.getAttribute('aria-label') === e.title && e.title.length > e.textContent.length}`; }).join(' ') };
      });
      const wr = lang === 'ru' ? '9/всего 5/применено 1/без изм. 3bad/ошибок' : '9/total 5/applied 1/unchanged 3bad/errors';
      const we = lang === 'ru' ? '7/объединено 0/переполн. 2/перерег.' : '7/merged 0/overflows 2/re-watches';
      ok(d.rel === wr && d.ev === we, `Device (${lang}): watcher counters as cells, errors marked ` + JSON.stringify(d));
      ok(d.root === 'KSUN 3.4.2-402-g4db69eac · uapi 6', `Device (${lang}): root tile version with uapi ` + d.root);
      const wb = lang === 'ru' ? 'Отчёт=1=true Копировать=1=true Проверка 10\u00a0с=1=true' : 'Report=1=true Copy=1=true Check 10\u00a0s=1=true';
      ok(d.btn === wb, `Device (${lang}): short one-line buttons, the full text in title and aria-label ` + d.btn);
      await p.click('.tabbar button[data-tab="apps"]'); await p.waitForTimeout(200);
      const a = await p.evaluate(() => ({ av: [...document.querySelectorAll('#app-list .avatar')].map((x) => x.textContent).join(''),
        bis: document.querySelector('#btn-bisect .hint').textContent, w: Math.round(document.getElementById('btn-bisect').getBoundingClientRect().width), cw: Math.round(document.getElementById('btn-bisect').parentElement.clientWidth) }));
      ok(/^[A-Z]+$/.test(a.av) && a.av.includes('A') && a.av.includes('O') && a.bis === (lang === 'ru' ? 'Выключает модули по очереди и находит виновника' : 'Switches modules off in turns to find the one that crashes an app') && a.cw - a.w < 40,
        `Apps (${lang}): avatar from the last package segment, full-width bisect row with a hint ` + JSON.stringify(a));
      ok(!errs.length, 'no page errors: ' + errs);
      await ctx.close();
    }
  }
  // ---- the status command's shell blocks, run in sh with stand-in getprop / uname / ksud
  {
    const { execFileSync } = require('child_process');
    const c = await open(browser, { wait: 400 });
    const cmd = await c.p.evaluate(() => window.__cmds.find((x) => /---ROM---/.test(x)));
    await c.ctx.close();
    const block = (name) => { const m = new RegExp(`echo "---${name}---"\\n([\\s\\S]*?)\\necho "---`).exec(cmd); return m ? m[1].replace(/\s*\| base64$/, '') : ''; };
    const sh = (pre, body, env) => execFileSync('sh', ['-c', pre + '\n' + body + '\n:'], { env: Object.assign({ PATH: process.env.PATH }, env || {}), encoding: 'utf8' });
    const GP = '[ro.build.version.sdk]: [36]\n[ro.build.version.sdk_full]: [36.1]\n[ro.product.cpu.abi]: [arm64-v8a]\n[ro.product.cpu.abilist32]: []\n' +
      '[ro.build.version.oplusrom.display]: [ColorOS 16.0]\n[xro.product.cpu.abi]: [no]\n[ro.build.version.oneui]: [80000]\n';
    const rom = sh('getprop() { printf "$GP"; }; uname() { echo 6.6.66-android15-8-gabcdef; }', block('ROM'), { GP });
    ok(rom === 'ro.build.version.sdk=36\nro.product.cpu.abi=arm64-v8a\nro.build.version.oplusrom.display=ColorOS 16.0\nro.build.version.oneui=80000\nuname_r=6.6.66-android15-8-gabcdef\n',
      'ROM: one getprop, exact keys only, empty values dropped, kernel added ' + JSON.stringify(rom));
    // ksud starts only when an update waits for a restart.
    const T = fs.mkdtempSync('/tmp/kzap.'), ap = block('AP').split('/data/adb/modules/krizygisk').join(T);
    const ksud = `ksud() { echo x >> ${T}/ksud.calls; echo "  soft-reboot  Soft reboot"; }`;
    const idle = sh(ksud, ap), idleCalls = fs.existsSync(T + '/ksud.calls');
    fs.writeFileSync(T + '/.apply_pending', '');
    const pend = sh(ksud, ap);
    ok(idle === '' && !idleCalls && pend === 'pending=1\nsoft=1\n', 'AP: no ksud call without .apply_pending, soft reboot read with it ' + JSON.stringify([idle, idleCalls, pend]));
    // A Zygisk module that ships only riscv64.so is listed.
    fs.mkdirSync(T + '/mods/rv/zygisk', { recursive: true }); fs.writeFileSync(T + '/mods/rv/zygisk/riscv64.so', ''); fs.writeFileSync(T + '/mods/rv/module.prop', 'name=RV\n');
    fs.mkdirSync(T + '/mods/plain'); fs.writeFileSync(T + '/mods/plain/module.prop', 'name=Plain\n');
    const mods = sh('', block('MODULES').split('/data/adb/modules/*').join(T + '/mods/*'));
    ok(/@@NZMOD@@ rv\nname=RV/.test(mods) && /kzabi=riscv64\.so/.test(mods) && !/Plain/.test(mods), 'MODULES: a riscv64-only Zygisk module is listed ' + JSON.stringify(mods));
    fs.rmSync(T, { recursive: true, force: true });
  }
  // ---- Device tiles without the daemon: kernel, SDK and ABI from the ROM section
  {
    const noDev = PROP.replace(/device_(kernel|sdk|abi)=[^\n]*\n/g, '');
    const romX = 'ro.build.version.oplusrom.display=ColorOS 16.0\nro.build.version.sdk=35\nro.product.cpu.abi=arm64-v8a\nuname_r=6.1.99-android14-11-gfeed\n';
    const { p, ctx } = await open(browser, { status: { prop: noDev, rom: romX }, wait: 400, storage: { 'krizygisk.lang': 'en' } });
    await p.click('.tabbar button[data-tab="device"]');
    const r = await p.evaluate(() => ['v-kernel', 'v-sdk', 'v-abi'].map((id) => document.getElementById(id).textContent).join('|'));
    ok(r === '6.1.99|35|arm64-v8a', 'Device tiles fall back to the ROM values without the daemon ' + r);
    await ctx.close();
  }
  // ---- KRILIKD kernel on the Device page: hidden on another kernel, the exec gate's state and why it
  // is not used, a contract this module does not know, the kernel's shared samples
  for (const lang of ['ru', 'en']) {
    const FX = path.join(__dirname, '../../../loader/test/krilikd_caps_host/fixtures');
    const sample = (f) => fs.readFileSync(path.join(FX, f), 'utf8');
    const show = async (status) => {
      const { p, ctx, errs } = await open(browser, { status, storage: { 'krizygisk.lang': lang }, wait: 250 });
      await p.click('.tabbar button[data-tab="device"]');
      const r = await p.evaluate(() => ({ on: !document.getElementById('krk').hidden, l: document.getElementById('l-kh').textContent, v: document.getElementById('v-krk').textContent,
        rows: [...document.querySelectorAll('#krk .kv-row')].map((e) => e.children[1].textContent) }));
      ok(!errs.length, 'KRILIKD block: no page error ' + errs);
      await ctx.close();
      return r;
    };
    const cur = sample('caps/current.txt'), T = (ru, en) => (lang === 'ru' ? ru : en);
    let r = await show({});
    ok(!r.on && r.l === T('Скрытие ядром', 'Kernel hiding'), `KRILIKD block hidden on another kernel (${lang}) ` + JSON.stringify(r));
    r = await show({ krk: cur + 'node=1\n', mm: 'exec_gate\n' });
    ok(r.on && r.l === T('Ядро KRILIKD', 'KRILIKD kernel') && r.v === 'k-0123456789ab' && r.rows[1] === T('в работе', 'in use') && /BORE · .*FAIR/.test(r.rows[2]), `KRILIKD block (${lang}) ` + JSON.stringify(r));
    for (const [st, want] of [
      [{ krk: cur, mm: 'ptrace_init\n', prop: PROP + 'monitor_gate_fallback=no_node\n' }, T('собран, но нет узла', 'built in, but no device node')],
      [{ krk: cur + 'node=1\n', mm: 'ptrace_init\n', prop: PROP + 'monitor_gate_fallback=protocol\n' }, T('другая версия протокола', 'another protocol version')],
      [{ krk: cur + 'node=1\n', mm: 'ptrace_init_after_gate_safemode\n' }, T('выключен ядром: Zygote часто падал', 'switched off by the kernel: Zygote kept crashing')],
      [{ krk: cur + 'node=1\n', mm: 'ptrace_init\n', config: 'exec_gate=off\n' }, T('выключен в config.prop', 'off in config.prop')],
      [{ krk: sample('caps/older.txt'), mm: 'ptrace_init\n' }, T('не собран в ядро', 'not built into the kernel')]]) {
      r = await show(st); ok(r.rows[1] === want, `exec gate: ${want} ` + JSON.stringify(r));
    }
    r = await show({ krk: cur.replace('contract=1', 'contract=2') });
    ok(r.v === '2' && r.rows[0] === T('2, новее модуля: обновите KriZygisk', '2, newer than the module: update KriZygisk') && r.rows.length === 3, 'a later contract: update hint, no tokens ' + JSON.stringify(r));
    r = await show({ krk: 'node=1\n', mm: 'exec_gate\n' });
    ok(r.on && r.rows[0] === T('нет: ядро старше контракта', 'none: the kernel is older than it'), 'a KRILIKD kernel from before the file ' + JSON.stringify(r));
    r = await show({ krk: 'node=1\nlkm=loaded android16-6.12\n', mm: 'exec_gate\n' });
    ok(!r.on, 'the gate as a module on a stock kernel is not a KRILIKD kernel');
    if (lang === 'en') for (const e of JSON.parse(sample('index.json')).caps) {
      r = await show({ krk: sample(e.file) });
      ok(r.on && (r.rows[0] === '1') === e.valid && (!e.valid || (r.v === e.stack_id && e.tokens.every((x) => r.rows[2].split(' · ').includes(x)))), `caps sample ${e.file} ` + JSON.stringify(r));
    }
  }
  // ---- Global OnePlus (CPH) on the oplus base: OxygenOS with the build number, not ColorOS (Bugs 17.12)
  {
    const rom = 'ro.build.version.oplusrom.display=V16.0.10\nro.product.brand=OnePlus\nro.product.model=CPH2747\nro.build.display.id=CPH2747_16.0.10.601(EX01)\n';
    const { p, ctx } = await open(browser, { status: { rom }, wait: 400, storage: { 'krizygisk.lang': 'en' } });
    const r = await p.evaluate(() => document.getElementById('v-rom').textContent);
    ok(r === 'OxygenOS 16.0.10.601', 'OnePlus CPH: OxygenOS ' + r);
    await ctx.close();
    const rom17 = 'ro.build.version.oplusrom.display=V17.0.2\nro.product.brand=OnePlus\nro.product.model=CPH2745\nro.build.display.id=CPH2745_17.0.2.301(EX01)\n';
    const o17 = await open(browser, { status: { rom: rom17 }, wait: 400, storage: { 'krizygisk.lang': 'en' } });
    const r17 = await o17.p.evaluate(() => document.getElementById('v-rom').textContent);
    ok(r17 === 'ColorOS 17.0.2', 'OnePlus CPH on 17: ColorOS ' + r17);
    await o17.ctx.close();
  }
  // ---- 32-bit Zygote next to the 64-bit one: one line in place of "every component is injected"
  {
    const ABI32 = 'ro.product.cpu.abilist32=armeabi-v7a,armeabi\n';
    const sub = async (o) => { const c = await open(browser, o); const r = await c.p.evaluate(() => ({ sub: document.getElementById('hero-sub').textContent, cls: document.getElementById('hero').className,
      cmd: window.__cmds.some((x) => /---ROM---[\s\S]*cpu\\\.\(abi\|abilist32\)/.test(x)) })); await c.ctx.close(); return r; };
    let r = await sub({ status: { rom: ABI32 }, storage: { 'krizygisk.lang': 'ru' } });
    ok(r.sub === '32-bit приложения без модулей' && /tone-ok/.test(r.cls) && r.cmd, '32-bit Zygote: one line, still green (ru) ' + JSON.stringify(r));
    r = await sub({ status: { rom: ABI32, prop: PROP + 'zygote_32_status=unsupported\n' }, storage: { 'krizygisk.lang': 'en' } });
    ok(r.sub === '32-bit apps without modules' && /tone-ok/.test(r.cls), '32-bit Zygote reported by the monitor (en) ' + JSON.stringify(r));
    r = await sub({ storage: { 'krizygisk.lang': 'en' } });
    ok(r.sub === 'Every component is injected and running', 'no 32-bit Zygote: the usual line ' + JSON.stringify(r));
    r = await sub({ status: { rom: ABI32, prop: PROP.replace('zygote_64_status=injected', 'zygote_64_status=not_injected') }, storage: { 'krizygisk.lang': 'en' } });
    ok(!/32-bit/.test(r.sub) && !/tone-ok/.test(r.cls), 'a fault outranks the 32-bit line ' + JSON.stringify(r));
    r = await sub({ status: { rom: ABI32, prop: PROP.replace(/_64_/g, '_32_') }, storage: { 'krizygisk.lang': 'en' } });
    ok(r.sub === 'Every component is injected and running', 'KriZygisk running as 32-bit itself: no line ' + JSON.stringify(r));
  }
  // ---- "Copy information" (Device): the Action text (diagnostics.sh status) to the clipboard
  {
    const STATUS_TEXT = 'KriZygisk v3.2\nResult: working\n--------------------------------------------\n+ Monitor          running\n';
    const tap = async (o) => {
      const c = await open(browser, Object.assign({ storage: { 'krizygisk.lang': 'en' }, wait: 400 }, o));
      await c.p.click('.tabbar button[data-tab="device"]'); await c.p.click('#btn-copy'); await c.p.waitForTimeout(300);
      const r = await c.p.evaluate(() => ({ cmds: window.__cmds.filter((x) => /diagnostics/.test(x)), clip: window.__clip || [], toast: document.getElementById('toast').textContent,
        err: /error/.test(document.getElementById('toast').className), label: document.getElementById('btn-copy').textContent, busy: document.getElementById('btn-copy').disabled }));
      await c.ctx.close(); return r;
    };
    let r = await tap({ clip: 'ok', statusText: { code: 0, stdout: STATUS_TEXT } });
    ok(r.cmds.join() === 'sh /data/adb/modules/krizygisk/diagnostics.sh status' && r.clip.length === 1 && r.clip[0] === STATUS_TEXT.trim() && r.toast === 'Copied' && !r.err && !r.busy && r.label === 'Copy',
      'Copy information: one status call, its text in the clipboard ' + JSON.stringify(r));
    // The Action text never carries the exclusion list (diagnostics.sh status reads no config.prop;
    // tested in module/test/diagnostics): the copy adds nothing of its own.
    ok(!r.clip.join().includes('com.example.app'), 'Copy information: no excluded package in the copy');
    r = await tap({ clip: 'fail', statusText: { code: 0, stdout: STATUS_TEXT } });
    ok(r.err && r.toast === 'Could not copy' && !r.busy, 'clipboard refused: an error toast ' + JSON.stringify(r));
    r = await tap({ clip: 'none', statusText: { code: 0, stdout: STATUS_TEXT } });
    ok(r.err && r.toast === 'Could not copy', 'no clipboard API: an error toast ' + JSON.stringify(r));
    r = await tap({ clip: 'ok', statusText: { code: 1, stdout: '' } });
    ok(r.err && !r.clip.length, 'no status text: nothing copied, an error toast ' + JSON.stringify(r));
    r = await tap({ clip: 'ok', statusText: { code: 1, stdout: 'KriZygisk v3.2\nResult: error\n' }, storage: { 'krizygisk.lang': 'ru' } });
    ok(r.clip[0] === 'KriZygisk v3.2\nResult: error' && r.toast === 'Скопировано' && r.label === 'Копировать', 'status exit 1 (something broken) is still copied, ru ' + JSON.stringify(r));
  }
  // ---- loading, error, empty states
  {
    const a = await open(browser, { hang: true, wait: 300 });
    ok(await a.p.evaluate(() => document.getElementById('v-watch-mode').textContent.length > 0 && document.getElementById('btn-reload').disabled), 'loading state');
    await a.ctx.close();
    const b = await open(browser, { noBridge: true, wait: 300 });
    ok(await b.p.evaluate(() => /Не найден поддерживаемый мост/.test(document.getElementById('toast').textContent)), 'no bridge: error toast and neutral states');
    await b.ctx.close();
    const c = await open(browser, { apps: '---UIDS---\n', status: { modules: '', prop: PROP.replace(/modules_list=.*\n/, ''), watch: '' }, wait: 400 });
    await c.p.click('.tabbar button[data-tab="apps"]'); await c.p.waitForTimeout(100);
    const e = await c.p.evaluate(() => { return { apps: document.getElementById('app-list').textContent.trim(), mods: document.getElementById('module-list').textContent.trim(), watch: document.getElementById('v-watch-mode').textContent }; });
    ok(e.apps === 'Нет пользовательских приложений' && e.mods === 'Нет активных модулей Zygisk' && /Статуса пока нет/.test(e.watch), 'empty states ' + JSON.stringify(e));
    await c.ctx.close();
  }
  {
    // owner 12.12: KernelSU Next is "KSUN" so the header line fits; 15.12: the header keeps the
    // release only, the build suffix and the uapi note stay on the Device tile.
    const { p, ctx } = await open(browser, { status: { root: 'root=KSUN\nversion_text=ksud 3.4.2-402-g4db69eac (uapi: 6)\n' }, wait: 400 });
    // owner 29.12: the header line is the slogan, the root manager stays on its tile only.
    const r = await p.evaluate(() => [document.querySelector('.subtitle').textContent, document.getElementById('v-root').textContent]);
    ok(r[0] === 'Зодчий зиготы' && r[1] === 'KSUN', 'KernelSU Next header: ' + r);
    // The root block as a shell runs it: FinaSU wins over a KernelSU Next app left installed.
    const src = require('fs').readFileSync(require('path').join(__dirname, '../../src/webroot/script.js'), 'utf8');
    const line = src.match(/'(elif \[ -d \/data\/adb\/ksu \].*fi)',/)[1];
    const fs = require('fs'), os = require('os'), path = require('path');
    const t = fs.mkdtempSync(path.join(os.tmpdir(), 'kz_root.'));
    fs.mkdirSync(t + '/data/adb/ksu', { recursive: true });
    const root = (ksud) => { fs.writeFileSync(t + '/data/adb/ksud', ksud);
      return require('child_process').execFileSync('sh', ['-c', ('if false; then :; ' + line + '; fi; echo $r').replaceAll('/data/', t + '/data/')]).toString().trim(); };
    const got = [root('ksud'), root('x folkzygisk x')];
    fs.mkdirSync(t + '/data/user_de/0/com.rifsxd.ksunext', { recursive: true });
    got.push(root('ksud'), root('x folkzygisk x'));
    fs.rmSync(t + '/data/user_de/0/com.rifsxd.ksunext', { recursive: true });
    fs.mkdirSync(t + '/data/user_de/0/com.sukisu.nova', { recursive: true });
    got.push(root('ksud'));
    // The official manager beside a leftover Nova app keeps the plain name.
    fs.mkdirSync(t + '/data/user_de/0/me.weishu.kernelsu', { recursive: true });
    got.push(root('ksud'));
    fs.rmSync(t, { recursive: true });
    ok(got.join() === 'KernelSU,FinaSU,KSUN,FinaSU,SukiSU Nova,KernelSU', 'root manager names: ' + got);
    await ctx.close();
  }
  // ---- v2.7: short version, memory line; pages and details
  {
    const { p, ctx } = await open(browser, { storage: { 'krizygisk.lang': 'en' } });
    let r = await p.evaluate(() => ({ sub: document.querySelector('.subtitle').textContent, ver: document.getElementById('v-module').textContent, mem: document.getElementById('v-mem').textContent, memHidden: document.getElementById('v-mem').hidden }));
    ok(r.sub === 'Zygote Architect' && r.ver === 'v2.7', 'header slogan, short version on the Device tile: ' + r.sub + ' / ' + r.ver);
    ok(!r.memHidden && r.mem === 'KriZygisk memory: 3.5 MB · monitor 1.2 · daemon 1.7 · companions 0.6', 'memory line sums only KriZygisk processes: ' + r.mem);
    {
      // The same install one upgrade earlier: the processes still carry v4.6's names, so the
      // card has to add them up the same way until the reboot replaces them.
      const old = await open(browser, { storage: { 'krizygisk.lang': 'en' }, status: { mem: MEM_LEGACY } });
      const t = await old.p.evaluate(() => document.getElementById('v-mem').textContent);
      ok(t === 'KriZygisk memory: 3.5 MB · monitor 1.2 · daemon 1.7 · companions 0.6', 'v4.6 process names still add up: ' + t);
      await old.ctx.close();
    }
    if (!WRAPPED) {
      r = await p.evaluate(() => ({ s: shortVersion('v2.6-kri.1 (433-c58f29e-release)'), d: shortVersion('v2.7-debug'), e: shortVersion('') }));
      ok(r.s === 'v2.6-kri.1' && r.d === 'v2.7-debug' && r.e === '', 'older long versions are shortened: ' + JSON.stringify(r));
    }
    // Four pages, no folds: Overview (status, then the active modules), Settings, Device (device
    // and diagnostics), Apps. Nothing on the overview needs a tap to be seen.
    r = await p.evaluate(() => ({ ov: [...document.querySelectorAll('#view-overview > section')].map((x) => x.id || x.getAttribute('aria-labelledby')).join(),
      st: [...document.querySelectorAll('#view-settings > section, #view-device > section')].map((x) => x.parentNode.id.slice(5) + ':' + x.getAttribute('aria-labelledby')).join(),
      tabs: [...document.querySelectorAll('.tabbar button')].map((b) => b.dataset.tab).join(), folds: document.querySelectorAll('.fold-btn,.fold-panel,[aria-expanded="false"]:not(#btn-lang)').length,
      mods: document.getElementById('module-list').getBoundingClientRect().height > 0, n: document.getElementById('v-modules-count').textContent,
      names: [...document.querySelectorAll('#module-list .module-name')].map((e) => e.textContent).join(),
      heroes: [...document.querySelectorAll('.page-hero .hero-title')].map((e) => e.id).join(), brand: getComputedStyle(document.querySelector('.brand')).overflow }));
    ok(r.ov === 'hero,h-modules' && r.st === 'settings:h-settings,device:v-rom,device:null' && r.heroes === 'h-settings,v-rom' && r.brand === 'visible' && r.tabs === 'overview,settings,device,apps' && !r.folds && r.mods && r.n === '2' && r.names === 'LSPosed,ZN Module',
      'overview shows status and modules; settings and device open with a hero above their controls; the logo glow is not clipped: ' + JSON.stringify(r));
    // Owner 03.12 / 15.12: under the name one line of facts (flags, ZN target, the version's first
    // word, the ABIs of its zygisk/*.so files, other files ignored) and one of the module.prop
    // description; a module without a description has no such line. The sheet shows all of it.
    r = await p.evaluate(() => ({ d: [...document.querySelectorAll('#module-list .module')].map((m) => (m.querySelector('.module-desc') || {}).textContent || '-'),
      flags: [...document.querySelectorAll('#module-list .module')].map((m) => (m.querySelector('.module-flags') || {}).textContent || '-'),
      meta: [...document.querySelectorAll('#module-list .module-meta')].map((e) => e.textContent), cmd: window.__cmds.some((c) => c.includes('echo kzabi=$k')) }));
    ok(r.d.join('|') === 'A Riru/Zygisk module|-' && r.flags.join('|') === 'Companion|-' && r.meta.join('|') === 'v1.10 · arm64/32|ZN → surfaceflinger · 1' && r.cmd, 'module rows show facts and description: ' + JSON.stringify(r));
    await p.click('#module-list .module[data-mod="lsposed"]'); await p.waitForTimeout(100);
    r = await p.evaluate(() => [...document.querySelectorAll('#sheet .module-meta, #sheet .hint')].map((e) => e.textContent));
    ok(r.join('|') === 'ZygiskCompanionv1.10 · arm64 · arm32|A Riru/Zygisk module', 'the scope sheet shows the module in full: ' + JSON.stringify(r));
    await p.evaluate(() => document.getElementById('sheet').close());
    await p.click('.tabbar button[data-tab="device"]');
    r = await p.evaluate(() => ({ dev: !document.getElementById('view-device').hidden, st: document.getElementById('view-settings').hidden, cur: document.querySelector('.tabbar [aria-current="page"]').dataset.tab,
      dmesg: document.getElementById('dmesg-log').closest('label').getBoundingClientRect().height > 0, kernel: document.getElementById('v-kernel').getBoundingClientRect().height > 0,
      report: !!document.querySelector('#view-device #btn-report') }));
    ok(r.dev && r.st && r.cur === 'device' && r.dmesg && r.kernel && r.report, 'the Device tab shows device facts and diagnostics: ' + JSON.stringify(r));
    await p.click('.tabbar button[data-tab="settings"]');
    r = await p.evaluate(() => ({ ov: document.getElementById('view-overview').hidden, st: !document.getElementById('view-settings').hidden, apps: document.getElementById('view-apps').hidden,
      dev: document.getElementById('view-device').hidden, cur: document.querySelector('.tabbar [aria-current="page"]').dataset.tab, hints: document.querySelectorAll('[aria-labelledby="h-settings"] .hint').length }));
    ok(r.ov && r.st && r.apps && r.dev && r.cur === 'settings' && r.hints === 5, 'the Settings tab shows only the settings: ' + JSON.stringify(r));
    await p.click('label[for="custom-linker"] .switch'); await p.waitForTimeout(200);
    ok(await p.evaluate(() => window.__cmds.some((c) => /custom_linker=1/.test(c))), 'a settings switch writes at once');
    await p.click('.tabbar button[data-tab="overview"]');
    r = await p.evaluate(() => { const s = [...document.querySelectorAll('[aria-labelledby="h-settings"] .strong')].map((e) => e.id || e.getAttribute('data-i18n')); return s.slice(0, 2).join(); });
    ok(r === 'plt-engine-label,crash_protection', 'PLT hook engine comes first in the settings, then the switched-on rows: ' + r);
    // Rows read from config.prop: switched-on ones first in each group, page order otherwise; a tap
    // does not move a row (custom_linker was switched on above and stays where it was).
    r = await p.evaluate(() => [['[aria-labelledby="h-settings"]'], ['#view-apps .card.compact'], ['#exp-group']].map(([sel]) =>
      [...document.querySelector(sel).querySelectorAll(':scope > label.toggle-row')].map((l) => (l.querySelector('input').checked ? '1' : '0') + l.htmlFor).join(' ')));
    ok(r[0] === '1crash-protection 0anonymous-memory 1custom-linker 0detach-init', 'Settings rows: on first from config.prop, a tap moves nothing: ' + r[0]);
    ok(r.slice(1).every((g) => !/^.*\b0\S+ 1/.test(g)), 'Apps rows: switched-on first in each group: ' + JSON.stringify(r.slice(1)));
    // By name, so only on the source page: the release page is minified and renames the function
    // (the order it gives from config.prop is checked on both, above).
    r = await p.evaluate(() => {
      if (typeof sortToggleRows === 'undefined') return null;
      const ids = ['spoof-props', 'canary', 'custom-linker'], prev = ids.map((i) => document.getElementById(i).checked);
      ids.forEach((i) => { document.getElementById(i).checked = i !== 'custom-linker'; });
      sortToggleRows();
      const order = (sel) => [...document.querySelector(sel).querySelectorAll(':scope > label.toggle-row')].map((l) => l.htmlFor).join(' ');
      const out = [order('[aria-labelledby="h-settings"]'), order('#view-apps .card.compact'), order('#exp-group')];
      ids.forEach((i, k) => { document.getElementById(i).checked = prev[k]; });
      sortToggleRows();
      return out;
    });
    ok(r === null ? !!process.argv[2] : r[0] === 'crash-protection anonymous-memory custom-linker detach-init' && r[1] === 'exclude-unmount canary zygisk-only' &&
       r[2] === 'spoof-props zn-services init-agent', 'sorting keeps page order among the on rows and among the off rows: ' + JSON.stringify(r));
    await p.click('#btn-lang');
    r = await p.evaluate(() => { const b = document.getElementById('btn-lang').getBoundingClientRect(), t = document.getElementById('theme-toggle').getBoundingClientRect(), m = document.getElementById('lang-select');
      return { right: b.left >= t.right - 0.5, open: !m.hidden && document.getElementById('btn-lang').getAttribute('aria-expanded') === 'true', inView: m.getBoundingClientRect().left >= 0, code: document.getElementById('v-lang-code').textContent }; });
    ok(r.right && r.open && r.inView && r.code === 'EN', 'language button right of the theme switch opens its menu: ' + JSON.stringify(r));
    await p.mouse.click(5, 700);
    ok(await p.evaluate(() => document.getElementById('lang-select').hidden), 'a tap elsewhere closes the language menu');
    ok(await p.evaluate(() => !document.querySelector('[aria-labelledby="h-settings"] #lang-select')), 'no language row in the settings any more');
    r = await p.evaluate(() => ({ l: document.querySelector('[data-tab="apps"] .tab-label').textContent.trim(), b: document.getElementById('v-excluded-count').textContent }));
    ok(r.l === 'Apps' && r.b === '1', 'nav bar says Apps with a badge of excluded apps: ' + JSON.stringify(r));
    r = await p.evaluate(() => ({ watch: document.getElementById('v-watch-state').closest('summary') !== null, open: document.querySelectorAll('details.more[open]').length }));
    ok(r.watch && r.open === 0, 'the watcher summary stays closed: ' + JSON.stringify(r));
    await ctx.close();
    const g = await open(browser, { storage: { 'krizygisk.lang': 'en' }, status: { mm: 'exec_gate\n', prop: PROP.replace('monitor_status=running', 'monitor_status=tracing') } });
    ok(await g.p.evaluate(() => document.getElementById('v-monitor').textContent === 'Exec gate' && document.getElementById('v-monitor').classList.contains('value-good')), 'exec gate shown instead of tracing');
    await g.ctx.close();
    // KRILIKD caps list EXECGATE but the gate node is missing (contract C-B): the reason follows the mode.
    const nn = await open(browser, { storage: { 'krizygisk.lang': 'en' }, status: { mm: 'ptrace_init\n', prop: PROP.replace('monitor_status=running', 'monitor_status=tracing\nmonitor_gate_fallback=no_node') } });
    r = await nn.p.evaluate(() => document.getElementById('v-monitor').textContent);
    ok(r === 'Tracing · kernel has the gate, no node', 'no_node reason next to the monitor state: ' + r);
    await nn.ctx.close();
    const dt = await open(browser, { storage: { 'krizygisk.lang': 'en' }, status: { mm: 'ptrace_init_detached\n', prop: PROP.replace('monitor_status=running', 'monitor_status=detached') } });
    let dq = await dt.p.evaluate(() => ({ v: document.getElementById('v-monitor').textContent, good: document.getElementById('v-monitor').classList.contains('value-good'), hero: document.getElementById('hero').className }));
    ok(dq.v === 'Init released' && dq.good && /tone-ok/.test(dq.hero), 'init released after boot reads as working: ' + JSON.stringify(dq));
    await dt.p.click('.tabbar button[data-tab="settings"]'); await dt.p.click('label[for="detach-init"] .switch'); await dt.p.waitForTimeout(150);
    ok(await dt.p.evaluate(() => window.__cmds.some((c) => /detach_init_after_boot/.test(c) && /=1/.test(c))), 'the release-init switch writes detach_init_after_boot=1');
    await dt.ctx.close();
    const sm = await open(browser, { storage: { 'krizygisk.lang': 'en' }, status: { bg: 'schema=1\nstate=safe\nfailed_boots=2\nlimit=2\n' } });
    let q = await sm.p.evaluate(() => ({ shown: !document.getElementById('v-safe').hidden, cls: document.getElementById('hero').className, title: document.getElementById('hero-title').textContent, sub: document.getElementById('hero-sub').textContent }));
    ok(q.shown && /tone-warn/.test(q.cls) && q.title === 'Safe mode' && /2 boots in a row/.test(q.sub), 'safe mode hero: ' + JSON.stringify(q));
    await sm.p.click('#btn-safe-retry'); await sm.p.waitForTimeout(150);
    q = await sm.p.evaluate(() => ({ cmd: window.__cmds.some((c) => /diagnostics\.sh guard-clear$/.test(c)), hidden: document.getElementById('v-safe').hidden }));
    ok(q.cmd && q.hidden, 'Try again runs guard-clear: ' + JSON.stringify(q));
    await sm.ctx.close();
    const am = await open(browser, { status: { bg: 'schema=1\nstate=armed\nfailed_boots=1\n' } });
    ok(await am.p.evaluate(() => document.getElementById('v-safe').hidden), 'no safe-mode block when armed');
    await am.ctx.close();
    // Another Zygisk enabled: KriZygisk sat this boot out. A warning hero names it; no retry button
    // (there is nothing to retry until one of the two is removed).
    const rv = await open(browser, { storage: { 'krizygisk.lang': 'en' }, status: { bg: 'schema=1\nstate=rival\nfailed_boots=0\nlimit=2\nrival=rezygisk magisk\n' } });
    q = await rv.p.evaluate(() => ({ btn: document.getElementById('v-safe').hidden, cls: document.getElementById('hero').className, title: document.getElementById('hero-title').textContent, sub: document.getElementById('hero-sub').textContent }));
    ok(q.btn && /tone-warn/.test(q.cls) && q.title === 'Another Zygisk is on' && /did not start: rezygisk magisk\./.test(q.sub), 'rival hero: ' + JSON.stringify(q));
    await rv.ctx.close();
    const rr = await open(browser, { storage: { 'krizygisk.lang': 'ru' }, status: { bg: 'schema=1\nstate=rival\nrival=yukizygisk\n' } });
    q = await rr.p.evaluate(() => document.getElementById('hero-title').textContent + ' | ' + document.getElementById('hero-sub').textContent);
    ok(/Включён другой Zygisk/.test(q) && /yukizygisk/.test(q), 'rival hero in Russian: ' + q);
    await rr.ctx.close();
    const n = await open(browser, { status: { mem: '' } });
    ok(await n.p.evaluate(() => document.getElementById('v-mem').hidden), 'no memory line without readings');
    await n.ctx.close();
  }

  // ---- contract C-A: a module sleeping at its own request (dormant.<id>=1) is not shown as failed
  {
    const ms = 'schema=1\nreporter=app\nmodule=lsposed|dlopen_failed\ndormant.lsposed=1\n';
    const { p, ctx } = await open(browser, { status: { ms }, storage: { 'krizygisk.lang': 'en' }, wait: 400 });
    const r = await p.evaluate(() => [...document.querySelectorAll('#module-list .module[data-mod="lsposed"] .badge')].map((b) => b.textContent + '/' + b.className).join('|'));
    ok(r.includes('Sleeping at its own request/badge badge-zygisk') && !r.includes('Failed to load'), 'dormant module reads as sleeping: ' + r);
    await ctx.close();
  }

  // ---- review 15.12: the Apps tab reads the app list on its own, but its switches wait for
  // config.prop. A failed or slow status command must never let a toggle write exclude_apps from
  // an empty list (the saved exclusions would be lost).
  for (const [name, opt] of [['status fails', { statusFail: true }], ['status after the app list', { statusDelay: 1500 }]]) {
    const { p, ctx, errs } = await open(browser, Object.assign({ storage: { 'krizygisk.lang': 'en' } }, opt));
    await p.click('.tabbar button[data-tab="apps"]'); await p.waitForTimeout(200);
    let r = await p.evaluate(() => ({ rows: document.querySelectorAll('#app-list input[data-pkg]').length, list: document.getElementById('app-list').textContent.trim(), pm: window.__cmds.some((c) => /pm list packages/.test(c)) }));
    ok(r.pm && r.rows === 0 && r.list === 'Loading apps…', `${name}: no app switches before config.prop is read: ${JSON.stringify(r)}`);
    if (opt.statusDelay) {
      await p.waitForTimeout(1600);
      r = await p.evaluate(() => [...document.querySelectorAll('#app-list input:checked')].map((i) => i.dataset.pkg).join());
      ok(r === 'com.example.app', `${name}: the saved exclusions show once read: ${r}`);
      await p.click('label.app-row:has(input[data-pkg="org.very.long.package.name.that.keeps.going.and.going.forever.app"]) .switch'); await p.waitForTimeout(200);
    }
    r = await p.evaluate(() => window.__cmds.filter((c) => c.includes('exclude_apps=')).join('\n'));
    ok(opt.statusDelay ? /exclude_apps=com\.example\.app,org\.very/.test(r) : !r, `${name}: exclude_apps keeps the saved list: ${r}`);
    ok(!errs.length, `${name}: no page errors ${errs}`);
    await ctx.close();
  }
  // ---- review 15.12: every flag of a module stays visible on its row (they wrap onto their own
  // line, most severe first), at 360 and 412 px in both languages.
  for (const w of [360, 412]) for (const lang of ['ru', 'en']) {
    const all = MODULES.replace('author=LSPosed Developers\n', 'author=LSPosed Developers\nkzoff=1\n');
    const { p, ctx } = await open(browser, { width: w, status: { modules: all, sc: 'scope.prop:lsposed=+10123\nscope.auto:lsposed=+0\n' }, storage: { 'krizygisk.lang': lang }, wait: 400 });
    const r = await p.evaluate(() => { const m = document.querySelector('#module-list .module[data-mod="lsposed"]'), box = m.getBoundingClientRect();
      const b = [...m.querySelectorAll('.module-flags .badge')];
      return { n: b.length, first: b[0] && b[0].className, cut: b.filter((e) => e.getBoundingClientRect().right > box.right + 0.5 || e.scrollWidth > e.clientWidth + 1).map((e) => e.textContent) }; });
    ok(r.n === 4 && r.first === 'badge badge-bad' && !r.cut.length, `module flags whole, integrity first ${w} ${lang}: ${JSON.stringify(r)}`);
    await ctx.close();
  }

  // ---- field 03.12: "Restart app" shows only on an app whose exclusion changed since the page opened
  {
    const { p, ctx } = await open(browser, { wait: 400 });
    await p.click('.tabbar button[data-tab="apps"]'); await p.waitForTimeout(200);
    const shown = () => p.evaluate(() => [...document.querySelectorAll('[data-pending-for]')].filter((b) => b.getClientRects().length).map((b) => b.dataset.pendingFor));
    const before = await shown();
    await p.click('label.app-row:has(input[data-pkg="com.shared.one"]) .switch').catch(() => {});
    await p.click('label.app-row:has(input[data-pkg="org.very.long.package.name.that.keeps.going.and.going.forever.app"]) .switch'); await p.waitForTimeout(200);
    const after = await shown();
    ok(before.length === 0 && after.join() === 'org.very.long.package.name.that.keeps.going.and.going.forever.app', `restart badge only on changed apps: ${before} / ${after}`);
    await ctx.close();
  }

  // ---- live restart badges (upstream ee71991): with /proc start ticks the badge shows only while
  // a process older than the change runs, goes once the app restarted, and an undone change before
  // a restart clears it; an unmount change marks the running excluded apps; one poll timer at most.
  {
    const LONG = 'org.very.long.package.name.that.keeps.going.and.going.forever.app';
    const procs = (t, list) => `tick=${t}\nbtime=1700000000\n` + list.map(([a, st]) => `proc=${a}:${st}\n`).join('');
    const { p, ctx, errs } = await open(browser, { apps: APPS + '---PROCS---\n' + procs(1000, [[10124, 500], [10123, 400]]), storage: { 'krizygisk.lang': 'en' }, wait: 400 });
    await p.evaluate((x) => { window.__PROCS = x; }, procs(1200, [[10124, 500], [10123, 400]]));
    await p.click('.tabbar button[data-tab="apps"]'); await p.waitForTimeout(200);
    const shown = () => p.evaluate(() => [...document.querySelectorAll('[data-pending-for]')].filter((b) => b.getClientRects().length).map((b) => b.dataset.pendingFor).join());
    const sw = (pkg) => p.click(`label.app-row:has(input[data-pkg="${pkg}"]) .switch`);
    const b0 = await shown();
    await sw(LONG); await p.waitForTimeout(200);
    const b1 = await shown();
    await sw(LONG); await p.waitForTimeout(200);
    const b2 = await shown();
    await sw(LONG); await p.waitForTimeout(200);
    const stored = await p.evaluate(() => localStorage.getItem('krizygisk.pending_restart'));
    await p.evaluate((x) => { window.__PROCS = x; }, procs(1400, [[10124, 1300], [10123, 400]]));
    await p.waitForTimeout(2800);
    const b3 = await shown();
    await p.evaluate((x) => { window.__PROCS = x; }, procs(1500, [[10124, 1300], [10123, 400]]));
    await p.click('label[for="exclude-unmount"] .switch'); await p.waitForTimeout(250);
    const b4 = await shown();
    ok(b0 === '' && b1 === LONG && b2 === '' && /"btime":"1700000000"/.test(stored || '') && b3 === '' && b4 === 'com.example.app,' + LONG && !errs.length,
      `live restart badges: ${JSON.stringify([b0, b1, b2, stored, b3, b4])} ${errs}`);
    await ctx.close();
  }

  // ---- KriZygisk ideas 1-7: per-app scope, hot toggle, cost, culprit search, trial run,
  // integrity, self-test. The module rows read scope.prop/scope.auto and modules.status; every
  // write goes through diagnostics.sh (atomic, merged).
  {
    const D = 'sh /data/adb/modules/krizygisk/diagnostics.sh ';
    const off = MODULES.replace('author=someone\n', 'author=someone\n\nkzabi=\nkzoff=1\n');
    const sc = 'scope.prop:lsposed=+10123\nscope.auto:znmod=+0,-1000\nscope.auto:bad id=+1\nscope.prop:x=+1;rm\n';
    const ms = 'schema=1\nreporter=system_server\nmodule=lsposed|loaded\nmodule=znmod|skipped\ncost.lsposed=1234\ncost.znmod=x\nmem.lsposed=56\nmem.znmod=-1\n';
    const { p, ctx, errs } = await open(browser, { status: { modules: off, sc, ms }, storage: { 'krizygisk.lang': 'en' }, wait: 400 });
    const cmds = () => p.evaluate(() => window.__cmds.filter((c) => c.includes('diagnostics.sh')).map((c) => c.replace(/sh \/data\/adb\/modules\/krizygisk\/diagnostics\.sh /g, '')));
    let r = await p.evaluate(() => [...document.querySelectorAll('#module-list .module')].map((m) => [...m.querySelectorAll('.badge, .module-meta')].map((b) => b.textContent).join('|')));
    ok(r[0] === 'Loaded|Per app|Companion|v1.10 · arm64/32 · +1.2 ms · ~56 KB', 'scope badge, cost and memory estimate on the first module: ' + r[0]);
    ok(r[1] === 'Skipped by app scope|Module file changed without an update|Trial run|Off (applies at next app launch)|ZN → surfaceflinger · 1', 'integrity, trial, disabled (most severe first) and skipped on the second: ' + r[1]);
    r = await p.evaluate(() => window.__cmds.find((c) => /---PROP---/.test(c)));
    ok(!r.includes('[ -f "$d/disable" ] && continue') && r.includes('[ -f "$d/disable" ] && echo kzoff=1') && r.includes('grep -H . scope.prop scope.auto'), 'disabled modules are listed, scope files read');
    // Scope sheet: current mode and apps from scope.prop; switch to "all except", add an app, save.
    await p.click('#module-list .module[data-mod="lsposed"]');
    r = await p.evaluate(() => ({ open: document.getElementById('sheet').open, mode: document.querySelector('#sc-mode [aria-pressed="true"]').textContent,
      on: [...document.querySelectorAll('#sheet input:checked')].map((i) => i.value).join(), apps: document.querySelectorAll('#sheet input').length }));
    ok(r.open && r.mode === 'Only selected' && r.on === '10123' && r.apps === 5, 'scope sheet opens with the saved choice: ' + JSON.stringify(r));
    await p.click('#sc-mode button[data-m="-"]');
    await p.click('#sheet label:has(input[value="10200"]) .switch');
    await p.click('#sheet [data-act="save"]'); await p.waitForTimeout(150);
    ok((await cmds()).includes('scope scope.prop lsposed set -10123,-10200') && !(await p.evaluate(() => document.getElementById('sheet').open)), 'all except selected saved as -ids');
    // On to "all except": the two rows ticked by "only selected" must not be saved as exclusions.
    await p.click('#module-list .module[data-mod="znmod"]'); await p.click('#sc-mode button[data-m="+"]'); await p.click('#sc-mode button[data-m="-"]');
    ok(await p.evaluate(() => !document.querySelector('#sheet input:checked')), 'all except starts with the system rows off');
    await p.click('#sheet [data-act="close"]');
    // From "all" to "only selected" the module stays in system_server and the shell unless taken out.
    await p.click('#module-list .module[data-mod="znmod"]'); await p.click('#sc-mode button[data-m="+"]');
    await p.click('#sheet label:has(input[value="10123"]) .switch'); await p.click('#sheet [data-act="save"]'); await p.waitForTimeout(150);
    ok((await cmds()).includes('scope scope.prop znmod set +1000,+2000,+10123'), 'only selected keeps the system by default: ' + (await cmds()).filter((c) => c.includes('znmod')));
    await p.click('#module-list .module[data-mod="lsposed"]'); await p.click('#sc-mode button[data-m="-"]'); await p.click('#sc-mode button[data-m="+"]');
    ok(await p.evaluate(() => !document.querySelector('#sheet input[value="1000"]').checked), 'a saved choice without the system is shown as it is');
    await p.click('#sheet [data-act="close"]');
    await p.click('#module-list .module[data-mod="lsposed"]'); await p.click('#sc-mode button[data-m=""]');
    ok(await p.evaluate(() => document.querySelector('#sheet .sheet-list').hidden), 'all apps hides the list');
    await p.click('#sheet [data-act="save"]'); await p.waitForTimeout(150);
    ok((await cmds()).includes('scope scope.prop lsposed set '), 'all apps clears the line');
    await p.keyboard.press('Tab');
    await p.focus('#module-list .module[data-mod="znmod"]'); await p.keyboard.press('Enter');
    r = await p.evaluate(() => ({ hint: document.querySelector('#sheet .hint').textContent, allow: !!document.querySelector('#sheet [data-act="allow"]') }));
    ok(r.hint === 'Module file changed without an update' && r.allow, 'a blocked module opens by keyboard with Allow: ' + JSON.stringify(r));
    await p.click('#sheet [data-act="allow"]'); await p.waitForTimeout(150);
    ok((await cmds()).includes('allow znmod'), 'Allow runs diagnostics.sh allow');
    ok(!(await cmds()).some((c) => /bad id|rm/.test(c)), 'malformed scope lines are ignored');
    // Self-test on the Device tab.
    await p.click('.tabbar button[data-tab="device"]'); await p.click('#btn-selftest'); await p.waitForTimeout(150);
    ok((await cmds()).includes('selftest en') && await p.evaluate(() => document.getElementById('v-report').textContent) === 'All good', 'self-test shows the verdict');
    // Trial run switch on the Apps page writes canary=1.
    await p.click('.tabbar button[data-tab="apps"]'); await p.click('label[for="canary"] .switch'); await p.waitForTimeout(150);
    ok(await p.evaluate(() => window.__cmds.some((c) => c.includes("printf 'canary=1\\n'"))), 'trial run switch writes canary=1');
    ok(!errs.length, 'no page errors: ' + errs);
    await ctx.close();
  }
  // system_server's own verdict next to an app's "loaded"; a module that is both Zygisk and ZN.
  {
    const ms = 'schema=1\nreporter=app\nmodule=lsposed|loaded\nmodule=znmod|loaded\nserver.lsposed=dlopen_failed\nserver.znmod=loaded\nserver.x=<b>\n';
    const { p, ctx, errs } = await open(browser, { status: { ms }, storage: { 'krizygisk.lang': 'en' }, wait: 400 });
    const r = await p.evaluate(() => [...document.querySelectorAll('#module-list .module')].map((m) => [...m.querySelectorAll('[data-server]')].map((b) => b.textContent).join('|')));
    ok(r[0].startsWith('system_server: ') && r[1] === '', 'system_server failure beside Loaded: ' + JSON.stringify(r));
    if (!WRAPPED) {
      const both = await p.evaluate(() => mergeModules([{ id: 'a', name: 'A' }], [{ id: 'a', type: 'zygisk', target: '', companion: false }, { id: 'a', type: 'next', target: 'name=artd', companion: true }]));
      ok(both.length === 1 && both[0].both && both[0].type === 'next' && both[0].companion, 'both kinds are one entry: ' + JSON.stringify(both));
      ok(await p.evaluate((m) => moduleInfo(m, snapshot.moduleStatus, snapshot.scope).type, both[0]) === 'Zygisk + ZN → name=artd', 'both kinds are named');
    }
    ok(!errs.length, 'no page errors: ' + errs);
    await ctx.close();
  }
  // Crash culprit search: halves of the active modules get -appId in scope.auto; the answers narrow
  // it to one; every entry it wrote is removed at the end, and the culprit can be excluded.
  for (const [answers, want, last] of [[['fine'], 'Culprit: LSPosed', 'exclude'], [['crash', 'fine'], 'Culprit: ZN Module', 'close'], [['crash', 'crash'], 'The app crashes without modules too: not a module.', 'close'], [[], '', 'cancel']]) {
    const { p, ctx, errs } = await open(browser, { storage: { 'krizygisk.lang': 'en' }, wait: 400 });
    await p.click('.tabbar button[data-tab="apps"]'); await p.click('#btn-bisect');
    await p.click('#sheet [data-app="10123"]');
    for (const a of answers) await p.click(`#sheet [data-act="${a}"]`);
    const head = await p.evaluate(() => document.querySelector('#sheet h3').textContent);
    if (want) ok(head === want, 'culprit search result: ' + head);
    await p.click(`#sheet [data-act="${last === 'cancel' ? 'close' : last}"]`); await p.waitForTimeout(150);
    const c = await p.evaluate(() => window.__cmds.filter((x) => x.includes('scope scope.')).join('\n'));
    const adds = (c.match(/scope\.auto \S+ add -10123/g) || []).length, dels = (c.match(/scope\.auto \S+ del -10123/g) || []).length;
    ok(adds === dels && adds > 0 && !(await p.evaluate(() => document.getElementById('sheet').open)), `culprit search ${answers} leaves no scope.auto entry: +${adds} -${dels}`);
    if (last === 'exclude') ok(c.includes('scope scope.prop lsposed add -10123'), 'exclude moves the entry to scope.prop');
    ok(await p.evaluate(() => window.__cmds.some((x) => /ev bisect 10123/.test(x))) && !errs.length, 'culprit search steps are logged ' + errs);
    await ctx.close();
  }
  // A search left open when the page closed: its entries go at the next start, -1000 stays.
  {
    const { p, ctx } = await open(browser, { status: { sc: 'scope.auto:lsposed=-10123,-1000\n' }, wait: 400 });
    const c = await p.evaluate(() => window.__cmds.filter((x) => x.includes('scope scope.auto')).join('\n'));
    ok(c.includes('scope scope.auto lsposed del -10123') && !c.includes('del -1000') && c.includes('ev bisect_cleanup'), 'stale culprit search entries removed: ' + c);
    await ctx.close();
  }

  // ---- one screen, no scrolling: four modules with long names, versions and descriptions, a long
  // root version, ASB installed and SUSFS hiding, at 412x830 and 393x850 (a 6.7" phone less the
  // status bar). Overview, Settings, Device and Apps show everything without a scroll, and the
  // module card shows all four modules whole.
  {
    const mods = [1, 2, 3, 4].map((i) => `@@NZMOD@@ m${i}\nname=Module number ${i} with a long name\nversion=v${i}.0 (3119-9d1b1ceb-some-long-build-tag)\nauthor=Author ${i} & co @ forum-developers\ndescription=A long description that would wrap to two or three lines on a phone screen, ${i}\n\nkzabi=arm64-v8a.so armeabi-v7a.so x86_64.so x86.so\n`).join('');
    const status = { prop: PROP.replace(/modules_list=.*\n/, 'modules_list=[' + [1, 2, 3, 4].map((i) => `{"name":"m${i}","type":"zygisk"}`).join() + ']\n'), modules: mods,
      asb: 'installed=1\nversion=V66-test39\nzygisk=present\n', root: 'root=KernelSU\nversion_text=ksud 3.4.2-402-g4db69eac (uapi: 6)\n', kh: 'schema=1\nsusfs=present\nsusfs_version=v2.4.0\nunmount_owner=kernel\n' };
    for (const [w, h] of [[412, 830], [393, 850]]) for (const lang of ['ru', 'en']) {
      const { p, ctx, errs } = await open(browser, { width: w, height: h, status, storage: { 'krizygisk.lang': lang }, wait: 400 });
      const over = {};
      for (const tab of ['overview', 'settings', 'device', 'apps']) {
        await p.click(`.tabbar button[data-tab="${tab}"]`); await p.waitForTimeout(120);
        over[tab] = await p.evaluate(() => { const c = document.querySelector('.view:not([hidden]) .mods'); return Math.max(0, document.documentElement.scrollHeight - innerHeight) + (c ? c.scrollHeight - c.clientHeight : 0); });
      }
      // Overview, Settings and Apps still fit exactly. The Device tab carries one collapsed
      // disclosure (details.more: the kernel-hiding Auto/Off control) more than fits at the two
      // shortest supported heights, so there alone it may scroll by up to that one row (44px
      // min-height + 12px padding); taller phones, the owner's included, show it whole.
      const KH_DISCLOSURE_ROW = 56;
      ok(over.overview <= 1 && over.settings <= 1 && over.apps <= 1 && over.device <= KH_DISCLOSURE_ROW && !errs.length, `one screen, no scrolling ${w}x${h} ${lang}: ${JSON.stringify(over)} ${errs}`);
      await ctx.close();
    }
  }

  // ---- owner 03.12: the top cards of Overview, Settings and Device are one size (the Settings
  // card's height on the owner's screen), in both languages and on taller phones too.
  for (const [w, h] of [[412, 830], [393, 850], [412, 915]]) for (const lang of ['ru', 'en']) {
    const { p, ctx, errs } = await open(browser, { width: w, height: h, storage: { 'krizygisk.lang': lang }, wait: 400 });
    const hs = [];
    for (const tab of ['overview', 'settings', 'device']) {
      await p.click(`.tabbar button[data-tab="${tab}"]`); await p.waitForTimeout(120);
      hs.push(await p.evaluate((t) => document.querySelector(`#view-${t} .hero`).getBoundingClientRect().height, tab));
    }
    ok(Math.max(...hs) - Math.min(...hs) <= 1.5 && !errs.length, `top cards one size ${w}x${h} ${lang}: ${hs.map(Math.round)} ${errs}`);
    await ctx.close();
  }

  // ---- pages fill the screen at any height and density: the overview tiles and the app list end
  // just above the tab bar (no empty band below them), and a short screen still scrolls instead of
  // squeezing. Phones from 640 to 1100 CSS px tall, density 1 to 3.5.
  for (const [w, h, dpr] of [[360, 640, 3], [360, 780, 2], [412, 915, 2.625], [412, 1100, 3.5], [480, 1000, 1]]) {
    const { p, ctx, errs } = await open(browser, { width: w, height: h, scale: dpr, wait: 400 });
    // Scrolled to the end (a no-op when the page fits): the last tile or the list ends 0-40 px above the bar.
    const fill = () => p.evaluate(() => { scrollTo(0, 1e6); const nav = document.querySelector('.tabbar').getBoundingClientRect().top;
      const v = document.querySelector('.view:not([hidden])'), last = document.querySelector(v.id === 'view-apps' ? '.list-card' : '.mods');
      const r = { gap: Math.round(nav - last.getBoundingClientRect().bottom), page: document.documentElement.scrollHeight, h: innerHeight }; scrollTo(0, 0); return r; });
    let r = await fill();
    ok(r.gap >= 0 && r.gap <= 40 && !errs.length, `overview fills ${w}x${h}@${dpr}: ${JSON.stringify(r)}`);
    ok(r.page <= r.h + 1 || h < 700, `overview needs no scrolling on ${w}x${h}: ${JSON.stringify(r)}`);
    await p.click('.tabbar button[data-tab="apps"]'); await p.waitForTimeout(150);
    r = await fill();
    ok(r.gap >= 0 && r.gap <= 40, `app list reaches the tab bar ${w}x${h}@${dpr}: ${JSON.stringify(r)}`);
    await ctx.close();
  }

  await browser.close();
  console.log(`webui: ${pass} passed, ${fail} failed`);
  process.exit(fail ? 1 : 0);
})().catch((e) => { console.error(e); process.exit(1); });
