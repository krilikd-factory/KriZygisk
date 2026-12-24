// The WebUI's languages that live in files of their own.
//
//   node module/test/webui/locales.js            check module/i18n/*.json and write webroot/locales/*.js
//   node module/test/webui/locales.js --check    check them and fail if a written file is stale
//
// Russian and English are in script.js. Every other language is edited as module/i18n/<code>.json
// (one text per English key). What ships is webroot/locales/<code>.js: one call,
// kzLocale("<code>", [texts in the order of the English keys]); the keys are not repeated in
// every file, and script.js takes a file only if its length is the number of English keys.
//
// Checked for every language: valid JSON, a flat object of non-empty strings, exactly the English
// keys, the same {placeholders} as English, no markup, the same line count, and no text much
// longer than the built-in ones (labels, chips and buttons have a fixed place on the page).
const fs = require('fs');
const path = require('path');

const ROOT = path.resolve(__dirname, '../..');
const WEB = path.join(ROOT, 'src/webroot');
const SRC = path.join(ROOT, 'i18n');
const OUT = path.join(WEB, 'locales');
const CHECK = process.argv.includes('--check');

const script = fs.readFileSync(path.join(WEB, 'script.js'), 'utf8');
const from = script.indexOf('const I18N = {');
const to = script.indexOf('\n};', from);
if (from < 0 || to < 0) throw new Error('script.js: const I18N = {...}; not found');
// The object literal of this repository's own script, texts only.
const I18N = Function('"use strict"; return (' + script.slice(from + 'const I18N = '.length, to + 2) + ');')();
const list = /const LOCALE_FILES = (\[[^\]]*\]);/.exec(script);
if (!list) throw new Error('script.js: const LOCALE_FILES = [...]; not found');
const CODES = JSON.parse(list[1]);

const problems = [];
const bad = (m) => problems.push(m);
const keys = Object.keys(I18N.en);
const holes = (s) => (s.match(/\{[a-z]+\}/g) || []).sort().join(' ');

if (Object.keys(I18N).join() !== 'ru,en') bad('script.js: I18N holds ' + Object.keys(I18N).join() + ', expected ru,en');
for (const k of keys) if (!(k in I18N.ru)) bad('ru: no text for ' + k);
for (const k of Object.keys(I18N.ru)) if (!(k in I18N.en)) bad('en: no text for ' + k);
for (const k of keys) if (k in I18N.ru && holes(I18N.ru[k]) !== holes(I18N.en[k])) bad('ru/en: placeholders differ in ' + k);

// The menu offers exactly the built-in pair and the files, in this order.
const menu = [...fs.readFileSync(path.join(WEB, 'index.html'), 'utf8').matchAll(/<button type="button" data-lang="([^"]+)" lang="([^"]+)"/g)];
if (menu.map((m) => m[1]).join() !== ['ru', 'en', ...CODES].join()) bad('index.html: the language menu is ' + menu.map((m) => m[1]).join() + ', expected ru,en,' + CODES.join());
for (const m of menu) if (m[1] !== m[2]) bad('index.html: button ' + m[1] + ' has lang="' + m[2] + '"');

// Room on the page: a translation may not be much longer than the longer of the two built-in
// texts. Short texts are labels, chips and buttons with a fixed place; long ones are hints.
const roomFor = (k) => Math.max(I18N.en[k].length, I18N.ru[k].length);
const limitFor = (k) => (roomFor(k) <= 16 ? Math.max(roomFor(k) * 1.6, roomFor(k) + 6) : roomFor(k) * 1.5 + 10);

const written = {};
for (const code of CODES) {
  const file = path.join(SRC, code + '.json');
  if (!fs.existsSync(file)) { bad(code + ': module/i18n/' + code + '.json is missing'); continue; }
  let dict;
  try { dict = JSON.parse(fs.readFileSync(file, 'utf8')); } catch (e) { bad(code + ': not valid JSON: ' + e.message); continue; }
  if (!dict || typeof dict !== 'object' || Array.isArray(dict)) { bad(code + ': not an object'); continue; }
  const before = problems.length;
  for (const k of keys) {
    const v = dict[k];
    if (v === undefined) { bad(code + ': no text for ' + k); continue; }
    if (typeof v !== 'string' || !v.trim()) { bad(code + ': empty or not a string: ' + k); continue; }
    if (v !== v.trim()) bad(code + ': spaces around the text of ' + k);
    if (holes(v) !== holes(I18N.en[k])) bad(code + ': placeholders of ' + k + ' are "' + holes(v) + '", English has "' + holes(I18N.en[k]) + '"');
    if (/[<>]/.test(v) && !/[<>]/.test(I18N.en[k])) bad(code + ': markup in ' + k);
    if (v.split('\n').length !== I18N.en[k].split('\n').length) bad(code + ': line count of ' + k + ' differs from English');
    const wide = /^(ja|ko|zh)/.test(code) ? 2 : 1; // a CJK glyph is about two Latin ones wide
    if (v.length * wide > limitFor(k)) bad(code + ': ' + k + ' is too long for its place (' + v.length * wide + ' against a limit of ' + Math.floor(limitFor(k)) + ')');
  }
  for (const k of Object.keys(dict)) if (!(k in I18N.en)) bad(code + ': unknown key ' + k);
  if (problems.length === before) written[code] = 'kzLocale(' + JSON.stringify(code) + ',' + JSON.stringify(keys.map((k) => dict[k])) + ');\n';
}
if (fs.existsSync(SRC)) {
  for (const f of fs.readdirSync(SRC)) {
    if (!f.endsWith('.json') || !CODES.includes(f.slice(0, -5))) bad('module/i18n/' + f + ': not a language of LOCALE_FILES');
  }
}

if (!problems.length) {
  if (!CHECK) fs.mkdirSync(OUT, { recursive: true });
  for (const code of CODES) {
    const file = path.join(OUT, code + '.js');
    const now = fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : null;
    if (now === written[code]) continue;
    if (CHECK) bad('webroot/locales/' + code + '.js is ' + (now === null ? 'missing' : 'stale') + ': run node module/test/webui/locales.js');
    else fs.writeFileSync(file, written[code]);
  }
  if (fs.existsSync(OUT)) {
    for (const f of fs.readdirSync(OUT)) {
      if (!f.endsWith('.js') || !CODES.includes(f.slice(0, -3))) bad('webroot/locales/' + f + ': not a language of LOCALE_FILES');
    }
  }
}

if (problems.length) {
  for (const p of problems) console.log('FAIL ' + p);
  console.log(problems.length + ' problem(s)');
  process.exit(1);
}
const bytes = CODES.reduce((n, c) => n + Buffer.byteLength(written[c]), 0);
console.log('locales: ' + CODES.length + ' files, ' + keys.length + ' texts each, ' + bytes + ' bytes' + (CHECK ? ' (checked)' : ' (written)'));
