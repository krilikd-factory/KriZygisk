#!/usr/bin/env python3
"""K20: the installer's languages (module/src/i18n/<lang>.sh, from tools/installer_i18n).

For every language file and every English text customize.sh passes to krz_t, krz_sec, krz_ok,
krz_note, krz_warn, krz_more and krz_stop, the text is expanded the way the installer would
(each variable set to a marker), handed to the file's krz_tr in a real shell (busybox ash when
present, else sh) and must come back translated with every marker in it. Also checks that the
files are what tools/installer_i18n/gen.py makes from texts.py, that each parses in sh, mksh and
busybox ash where available, and that customize.sh's own language selection reads one.

    python3 module/test/installer_i18n/check.py
"""
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, '..', '..', '..'))
CUSTOMIZE = os.path.join(ROOT, 'module', 'src', 'customize.sh')
I18N = os.path.join(ROOT, 'module', 'src', 'i18n')
VAR = re.compile(r'\$\{([A-Za-z_][A-Za-z0-9_]*)[^}]*\}|\$([A-Za-z_][A-Za-z0-9_]*)')
# Texts that read the same in every language (names and numbers only).
SAME = {'Root', 'APatch $APATCH_VER_CODE', 'Magisk $MAGISK_VER_CODE', 'Android SDK $API · $ARCH'}
# ...and texts that read the same in some languages ("kernel" is the word they use).
SAME_IN = {'KernelSU · kernel $KSU_KERNEL_VER_CODE · ksud $KSU_VER_CODE': {'es', 'id', 'it', 'pt'}}
fails = 0


def fail(msg):
    global fails
    fails += 1
    print('FAIL ' + msg)


def words(s, i):
    """Shell words from s[i:] to the end of the command (quotes removed, $... kept)."""
    out, cur = [], None
    while i < len(s):
        c = s[i]
        if c == '\\' and s[i + 1:i + 2] == '\n':
            i += 2
            continue
        if c in ' \t':
            if cur is not None:
                out.append(cur)
                cur = None
            i += 1
            continue
        if c in ';\n)|&':
            break
        cur = cur or ''
        if c == "'":
            j = s.index("'", i + 1)
            cur += s[i + 1:j]
            i = j + 1
        elif c == '"':
            j, depth = i + 1, 0
            while depth or s[j] != '"':
                if s[j] == '\\':
                    j += 1
                elif s[j:j + 2] == '$(':
                    depth += 1
                    j += 1
                elif s[j] == ')' and depth:
                    depth -= 1
                j += 1
            cur += s[i + 1:j]
            i = j + 1
        else:
            cur += c
            i += 1
    if cur is not None:
        out.append(cur)
    return out


def english_texts():
    s = open(CUSTOMIZE).read()
    texts = []
    for m in re.finditer(r'\bkrz_(t|sec|ok|note|warn|more|stop|rival_stop)\s+(?!\(\))', s):
        line = s[s.rfind('\n', 0, m.start()) + 1:m.start()]
        if line.lstrip().startswith('#'):
            continue
        w = words(s, m.end())
        if m.group(1) == 'sec':
            w = w[1:]
        i = 0
        while i + 1 < len(w):
            if w[i] == '$@':  # krz_rival_stop passes its own pairs through
                i += 1
                continue
            texts.append(w[i])
            i += 2
    return [t for t in dict.fromkeys(texts) if not re.fullmatch(r'\$[0-9@]', t)]


def shell():
    bb = shutil.which('busybox')
    return [bb, 'ash'] if bb else ['sh']


def main():
    gen = subprocess.run([sys.executable, os.path.join(ROOT, 'tools', 'installer_i18n', 'gen.py'), '--check'],
                         capture_output=True, text=True)
    if gen.returncode:
        fail(gen.stderr.strip() or gen.stdout.strip())
    texts = english_texts()
    if len(texts) < 50:
        fail('only %d installer texts found in customize.sh: the parser no longer sees them' % len(texts))
    langs = sorted(f[:-3] for f in os.listdir(I18N) if f.endswith('.sh'))
    want = sorted('ar de es fr hy id it pt tr uk zh'.split())
    if langs != want:
        fail('languages %s, expected %s' % (langs, want))
    for lang in langs:
        path = os.path.join(I18N, lang + '.sh')
        for sh in (['sh'], ['mksh'], shell()):
            if shutil.which(sh[0]) and subprocess.run(sh + ['-n', path]).returncode:
                fail('%s: %s -n fails' % (lang, ' '.join(sh)))
        # One shell run per language: set every variable to a marker, expand each English
        # text, ask krz_tr and print the answer between separators.
        names = sorted({a or b for t in texts for a, b in VAR.findall(t)})
        script = ['. "%s"' % path] + ['%s="<%s>"' % (n, n) for n in names]
        for t in texts:
            body = re.sub(r'([\\"`])', r'\\\1', t)
            script.append('t="%s"; if krz_tr "$t"; then echo; else echo "<MISS>"; fi; echo "@@"' % body)
        r = subprocess.run(shell() + ['-c', '\n'.join(script)], capture_output=True, text=True)
        answers = r.stdout.split('@@\n')
        if r.returncode or len(answers) != len(texts) + 1:
            fail('%s: the shell run failed: %s' % (lang, r.stderr.strip()[:300]))
            continue
        for t, a in zip(texts, answers):
            a = a.rstrip('\n')
            if '<MISS>' in a:
                if t in SAME:  # English is the right answer: krz_t falls back to it
                    continue
                fail('%s: no translation for %r' % (lang, t))
                continue
            for n in {x or y for x, y in VAR.findall(t)}:
                if '<%s>' % n not in a:
                    fail('%s: %r lost $%s: %r' % (lang, t, n, a))
            if t not in SAME and lang not in SAME_IN.get(t, ()) and re.sub(r'<[A-Za-z_0-9]+>', '', a) == VAR.sub('', t):
                fail('%s: %r is not translated' % (lang, t))
    # customize.sh picks the file from the system language and checks its hash first.
    c = open(CUSTOMIZE).read()
    for needle in ('krz_lang=${krz_loc%%[-_]*}', '"i18n/$krz_lang.sh"', '. "$TMPDIR/i18n/$krz_lang.sh"',
                   'de|es|fr|it|pt|tr|uk|zh|ar|hy|id)'):
        if needle not in c:
            fail('customize.sh no longer has %r' % needle)
    print('installer i18n: %d texts x %d languages, %d failed' % (len(texts), len(langs), fails))
    return 1 if fails else 0


sys.exit(main())
