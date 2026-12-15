#!/usr/bin/env python3
"""Weekly platform watch (K9): Zygote's native declarations upstream against our table.

Fetches core/java/com/android/internal/os/Zygote.java (read-only, public, no token needed)
from every open AOSP release branch of platform/frameworks/base (android16 and later, plus
main), from GrapheneOS and from LineageOS, turns the three native declarations
(nativeForkAndSpecialize, nativeSpecializeAppProcess, nativeForkSystemServer) into JNI
signatures and looks each one up in loader/test/jni_sigs_host/platforms.txt. A signature the
table does not have means apps on that platform would start without modules: the result is one
open issue labelled `platform-watch` (opened, updated or closed with the workflow's own
GITHUB_TOKEN). A source that cannot be read is listed, never counted as a match.

    platform_watch.py               print the report
    platform_watch.py --issue       also sync the issue (needs GITHUB_TOKEN, GITHUB_REPOSITORY)
    platform_watch.py --self-test   parser and report checks, no network
"""
import base64
import json
import os
import re
import sys
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
TABLE = os.path.join(HERE, '..', '..', 'loader', 'test', 'jni_sigs_host', 'platforms.txt')
ZYGOTE = 'core/java/com/android/internal/os/Zygote.java'
AOSP = 'https://android.googlesource.com/platform/frameworks/base'
API = 'https://api.github.com'
LABEL = 'platform-watch'
TITLE = 'Platform watch: Zygote signatures missing from the table'
METHODS = ('nativeForkAndSpecialize', 'nativeSpecializeAppProcess', 'nativeForkSystemServer')
# AOSP branches worth reading: release branches from Android 16 on and main.
AOSP_BRANCH = re.compile(r'^(android(1[6-9]|[2-9][0-9])(-qpr[0-9]+)?-release|main)$')
# Other platforms (GitHub mirrors, raw file): name -> (repo, branch regex).
GITHUB = {
    'grapheneos': ('GrapheneOS/platform_frameworks_base', re.compile(r'^(1[6-9]|[2-9][0-9])(-qpr[0-9]+)?$|^main$')),
    'lineageos': ('LineageOS/android_frameworks_base', re.compile(r'^lineage-(2[3-9]|[3-9][0-9])\.[0-9]+$')),
}
JNI = {'int': 'I', 'long': 'J', 'boolean': 'Z', 'byte': 'B', 'char': 'C', 'short': 'S', 'float': 'F',
       'double': 'D', 'void': 'V', 'String': 'Ljava/lang/String;', 'java.lang.String': 'Ljava/lang/String;'}


def get(url, accept=None):
    req = urllib.request.Request(url)
    req.add_header('User-Agent', 'krizygisk-platform-watch')
    if accept:
        req.add_header('Accept', accept)
    tok = os.environ.get('GITHUB_TOKEN')
    if tok and url.startswith(API):
        req.add_header('Authorization', 'Bearer ' + tok)
    with urllib.request.urlopen(req, timeout=60) as r:
        return r.read()


def jni_type(t):
    t = t.strip()
    dims = t.count('[]')
    base = t.replace('[]', '').strip()
    if base not in JNI:
        raise ValueError('unknown Java type ' + t)
    return '[' * dims + JNI[base]


def declarations(java):
    """{method: (signature, parameter names)} of the three natives in a Zygote.java text."""
    # Comments out first: parameter lists in Zygote.java carry /* */ and // notes.
    java = re.sub(r'/\*.*?\*/', ' ', java, flags=re.S)
    java = re.sub(r'//[^\n]*', ' ', java)
    out = {}
    for m in re.finditer(r'\bnative\s+(\w+(?:\s*\[\s*\])*)\s+(%s)\s*\(([^)]*)\)' % '|'.join(METHODS), java):
        ret, name, params = m.group(1), m.group(2), m.group(3)
        types, names = [], []
        for p in filter(None, (x.strip() for x in params.split(','))):
            p = re.sub(r'@\w+(\([^)]*\))?\s*', '', p).replace('final ', '').strip()
            p = re.sub(r'\s*\[\s*\]', '[]', p)
            t, n = p.rsplit(None, 1)
            types.append(jni_type(t))
            names.append(n)
        out[name] = ('(' + ''.join(types) + ')' + jni_type(ret), ','.join(names))
    return out


def known_signatures(path=TABLE):
    sigs = set()
    for line in open(path):
        if line.startswith('#') or not line.strip():
            continue
        f = line.rstrip('\n').split('|')
        sigs.add((f[2], f[3]))
    return sigs


def aosp_sources():
    raw = get(AOSP + '/+refs/heads?format=JSON').decode()
    refs = json.loads(raw[raw.index('{'):])  # gitiles prefixes its JSON with )]}'
    for ref in sorted(refs):
        b = ref.split('/')[-1]
        if AOSP_BRANCH.match(b):
            yield 'aosp/' + b, lambda b=b: base64.b64decode(get('%s/+/refs/heads/%s/%s?format=TEXT' % (AOSP, b, ZYGOTE))).decode()


def github_sources():
    for name, (repo, rx) in GITHUB.items():
        branches = []
        for page in range(1, 6):
            got = json.loads(get('%s/repos/%s/branches?per_page=100&page=%d' % (API, repo, page)))
            branches += [b['name'] for b in got]
            if len(got) < 100:
                break
        for b in sorted(b for b in branches if rx.match(b)):
            yield '%s/%s' % (name, b), lambda repo=repo, b=b: get(
                'https://raw.githubusercontent.com/%s/%s/%s' % (repo, b, ZYGOTE)).decode()


def collect():
    results = []
    for gen in (aosp_sources, github_sources):
        try:
            sources = list(gen())
        except Exception as e:  # noqa: BLE001 - a dead list is reported, the rest goes on
            results.append({'source': gen.__name__, 'error': str(e), 'decls': {}})
            continue
        for name, fetch in sources:
            try:
                results.append({'source': name, 'error': '', 'decls': declarations(fetch())})
            except Exception as e:  # noqa: BLE001
                results.append({'source': name, 'error': str(e), 'decls': {}})
    return results


def report(results, known):
    missing, rows = [], []
    for r in results:
        if r['error']:
            rows.append('| `%s` | not read: `%s` |' % (r['source'], r['error'][:120]))
            continue
        if set(r['decls']) != set(METHODS):
            rows.append('| `%s` | only %s found |' % (r['source'], ', '.join(sorted(r['decls'])) or 'none'))
            missing.append((r['source'], 'declarations', ', '.join(sorted(set(METHODS) - set(r['decls'])))))
        new = [(m, s) for m, (s, _) in sorted(r['decls'].items()) if (m, s) not in known]
        for m, s in new:
            missing.append((r['source'], m, s + ' (' + r['decls'][m][1] + ')'))
        rows.append('| `%s` | %s |' % (r['source'], 'all three known' if not new else '**%d new**' % len(new)))
    body = ['Zygote.java of every open AOSP release branch, GrapheneOS and LineageOS against '
            '`loader/test/jni_sigs_host/platforms.txt` (read-only fetch).', '',
            '| Source | Result |', '|---|---|'] + rows
    if missing:
        body += ['', '### Missing from the table', '',
                 'Each line needs a row in `platforms.txt` and, if no table of `jni_sigs.hpp` matches it, a new '
                 'hook variant; until then apps on that platform start without modules.', '']
        body += ['- `%s` `%s`: `%s`' % m for m in missing]
    return missing, '\n'.join(body) + '\n'


def gh(method, path, body=None):
    req = urllib.request.Request(API + path, method=method,
                                 data=json.dumps(body).encode() if body is not None else None)
    req.add_header('Accept', 'application/vnd.github+json')
    req.add_header('User-Agent', 'krizygisk-platform-watch')
    req.add_header('Authorization', 'Bearer ' + os.environ['GITHUB_TOKEN'])
    with urllib.request.urlopen(req, timeout=60) as r:
        return json.loads(r.read() or b'null')


def sync_issue(missing, body):
    repo = os.environ['GITHUB_REPOSITORY']
    fp = '<!-- platform-watch %d:%s -->' % (len(missing), ','.join(sorted(s for _, _, s in missing))[:200])
    issues = [i for i in gh('GET', '/repos/%s/issues?labels=%s&state=open&per_page=10' % (repo, LABEL)) or []
              if 'pull_request' not in i]
    issue = issues[0] if issues else None
    if issue is None:
        if missing:
            made = gh('POST', '/repos/%s/issues' % repo, {'title': TITLE, 'body': body + fp, 'labels': [LABEL]})
            print('opened issue #%s' % made['number'])
        return
    if not missing:
        gh('POST', '/repos/%s/issues/%d/comments' % (repo, issue['number']), {'body': 'Every signature is in the table now; closing.'})
        gh('PATCH', '/repos/%s/issues/%d' % (repo, issue['number']), {'state': 'closed', 'state_reason': 'completed'})
        print('closed issue #%d' % issue['number'])
    elif fp not in (issue.get('body') or ''):
        gh('PATCH', '/repos/%s/issues/%d' % (repo, issue['number']), {'body': body + fp})
        gh('POST', '/repos/%s/issues/%d/comments' % (repo, issue['number']), {'body': 'The list changed this week.'})
        print('updated issue #%d' % issue['number'])


def self_test():
    java = '''
    private static native int nativeForkAndSpecialize(int uid, int gid, int[] gids, int runtimeFlags,
            int[][] rlimits, int mountExternal, String seInfo, String niceName, int[] fdsToClose,
            int[] fdsToIgnore, boolean startChildZygote, String instructionSet, String appDataDir,
            boolean isTopApp, String[] pkgDataInfoList, /* note, with, commas */ String[] allowlistedDataInfoList,
            boolean bindMountAppDataDirs, boolean bindMountAppStorageDirs, boolean bindMountSyspropOverrides);
    private static native void nativeSpecializeAppProcess(int uid, int gid, int[] gids,
            int runtimeFlags, int[][] rlimits, int mountExternal, String seInfo, String niceName,
            boolean startChildZygote, String instructionSet, String appDataDir, boolean isTopApp,
            String[] pkgDataInfoList, String[] allowlistedDataInfoList, // trailing note
            boolean bindMountAppDataDirs, boolean bindMountAppStorageDirs, boolean bindMountSyspropOverrides);
    private static native int nativeForkSystemServer(int uid, int gid, int[] gids, int runtimeFlags,
            int[][] rlimits, long permittedCapabilities, long effectiveCapabilities);
    '''
    d = declarations(java)
    known = known_signatures()
    for m in METHODS:
        assert (m, d[m][0]) in known, (m, d[m][0])
    assert d['nativeForkSystemServer'] == ('(II[II[[IJJ)I', 'uid,gid,gids,runtimeFlags,rlimits,permittedCapabilities,effectiveCapabilities')
    # Every row of the table survives a round trip through the parser's type mapping.
    for line in open(TABLE):
        if line.startswith('#') or not line.strip():
            continue
        assert re.fullmatch(r'\((\[*([IJZBCSFD]|Ljava/lang/String;))*\)[IV]', line.split('|')[3]), line
    newer = java.replace('int runtimeFlags,\n            int[][] rlimits, int mountExternal', 'int runtimeFlags,\n            int[][] rlimits, long extra, int mountExternal', 1)
    missing, body = report([{'source': 'aosp/main', 'error': '', 'decls': d},
                            {'source': 'aosp/android99-release', 'error': '', 'decls': declarations(newer)},
                            {'source': 'lineageos/lineage-23.0', 'error': 'HTTP Error 404: Not Found', 'decls': {}},
                            {'source': 'grapheneos/17', 'error': '', 'decls': {'nativeForkSystemServer': d['nativeForkSystemServer']}}], known)
    assert [(s, m) for s, m, _ in missing] == [('aosp/android99-release', 'nativeForkAndSpecialize'),
                                                ('grapheneos/17', 'declarations')], missing
    assert '| `aosp/main` | all three known |' in body and '| `aosp/android99-release` | **1 new** |' in body, body
    assert '| `lineageos/lineage-23.0` | not read: `HTTP Error 404: Not Found` |' in body, body
    assert 'long extra' not in body and 'rlimits,extra,mountExternal' in body, body
    assert AOSP_BRANCH.match('android17-qpr3-release') and AOSP_BRANCH.match('main')
    assert not AOSP_BRANCH.match('android15-qpr2-release') and not AOSP_BRANCH.match('android17-tests-dev')
    print('platform_watch self-test: ok')


def main():
    if '--self-test' in sys.argv:
        self_test()
        return
    missing, body = report(collect(), known_signatures())
    print(body)
    summ = os.environ.get('GITHUB_STEP_SUMMARY')
    if summ:
        with open(summ, 'a') as f:
            f.write('# Platform watch\n\n' + body)
    if '--issue' in sys.argv:
        sync_issue(missing, body)


if __name__ == '__main__':
    main()
