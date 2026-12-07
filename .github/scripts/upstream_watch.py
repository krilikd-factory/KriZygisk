#!/usr/bin/env python3
"""Weekly upstream watch: new commits of the upstreams in .github/upstream-watch.json.

For each upstream, the commits on its default branch after the last reviewed one (GitHub compare
API, public data only); for a closed-source upstream ("track": "releases"), the releases published
after the last reviewed tag. Open upstreams also list the releases they published after the day of
the last review (a release is where their own notes name what changed). The result is one open issue labelled `upstream-watch`, its body
rewritten on every run; a comment is added only when the list changed, and the issue is closed
once every upstream is reviewed up to its head. Nothing in the repository is changed.

    upstream_watch.py               print the report (GITHUB_TOKEN optional, rate-limited without)
    upstream_watch.py --issue       also create/update/close the issue (needs GITHUB_REPOSITORY)
    upstream_watch.py --self-test   offline check of the report formatting
"""
import json
import os
import sys
import urllib.error
import urllib.request

API = 'https://api.github.com'
HERE = os.path.dirname(os.path.abspath(__file__))
CONFIG = os.path.join(HERE, '..', 'upstream-watch.json')
LABEL = 'upstream-watch'
TITLE = 'Upstream watch: new commits to review'
MAX_ROWS = 60


def gh(method, path, body=None):
    req = urllib.request.Request(API + path, method=method,
                                 data=json.dumps(body).encode() if body is not None else None)
    req.add_header('Accept', 'application/vnd.github+json')
    req.add_header('User-Agent', 'krizygisk-upstream-watch')
    tok = os.environ.get('GITHUB_TOKEN')
    if tok:
        req.add_header('Authorization', 'Bearer ' + tok)
    with urllib.request.urlopen(req, timeout=60) as r:
        return json.loads(r.read() or b'null')


def newer_releases(rels, reviewed):
    """Published releases newer than the reviewed tag, oldest first: [(tag, date, title)]."""
    out = []
    for r in rels or []:
        if r.get('draft') or r.get('prerelease'):
            continue
        if r.get('tag_name') == reviewed:
            break
        out.append((r.get('tag_name') or '?', (r.get('published_at') or '')[:10],
                    (r.get('name') or r.get('tag_name') or '').splitlines()[0][:100] if (r.get('name') or r.get('tag_name')) else ''))
    return list(reversed(out))


def releases_since(rels, day):
    """Published releases of an open upstream after the review day, oldest first: [(tag, date)]."""
    out = [((r.get('tag_name') or '?'), (r.get('published_at') or '')[:10]) for r in rels or []
           if not r.get('draft') and not r.get('prerelease') and (r.get('published_at') or '')[:10] > (day or '')]
    return list(reversed(out))


def collect(name, spec):
    """{name, repo, branch, reviewed, head, commits:[(sha, date, subject)], areas, error}"""
    out = {'name': name, 'repo': spec['repo'], 'reviewed': spec['reviewed'], 'why': spec.get('why', ''),
           'reviewed_on': spec.get('reviewed_on', ''), 'commits': [], 'areas': [], 'error': '',
           'track': spec.get('track', 'commits')}
    if out['track'] == 'releases':
        try:
            rels = gh('GET', '/repos/%s/releases?per_page=30' % spec['repo'])
            out['branch'] = 'releases'
            out['commits'] = newer_releases(rels, spec['reviewed'])
            out['head'] = out['commits'][-1][0] if out['commits'] else spec['reviewed']
        except (urllib.error.URLError, KeyError, ValueError) as e:
            out['error'] = str(e)[:200]
        return out
    try:
        info = gh('GET', '/repos/%s' % spec['repo'])
        out['branch'] = info['default_branch']
        cmp_ = gh('GET', '/repos/%s/compare/%s...%s' % (spec['repo'], spec['reviewed'], out['branch']))
        out['head'] = cmp_['commits'][-1]['sha'] if cmp_.get('commits') else spec['reviewed']
        out['status'] = cmp_.get('status', '')
        for c in cmp_.get('commits', []):
            msg = (c['commit']['message'] or '').splitlines()[0][:100]
            out['commits'].append((c['sha'], c['commit']['committer']['date'][:10], msg))
        areas = {}
        for f in cmp_.get('files', []) or []:
            top = f['filename'].split('/')[0]
            areas[top] = areas.get(top, 0) + 1
        out['areas'] = sorted(areas.items(), key=lambda kv: (-kv[1], kv[0]))[:8]
    except (urllib.error.URLError, KeyError, ValueError) as e:
        out['error'] = str(e)[:200]
        return out
    try:
        out['releases'] = releases_since(gh('GET', '/repos/%s/releases?per_page=10' % spec['repo']),
                                         out['reviewed_on'])
    except (urllib.error.URLError, KeyError, ValueError):
        out['releases'] = None  # the commits above are what counts; releases are a pointer
    return out


def report(results):
    lines = ['Commits after the last reviewed one, per upstream. Review them against KriZygisk, record '
             'what was taken and why in `UPSTREAM.md`, then move `reviewed` in '
             '`.github/upstream-watch.json`. This issue is rewritten every week and closes itself '
             'when nothing is left.', '']
    pending = 0
    for r in results:
        lines.append('## %s (`%s`)' % (r['name'], r['repo']))
        if r['why']:
            lines.append(r['why'])
        lines.append('')
        if r['error']:
            lines.append('Not read this week: `%s`' % r['error'].replace('`', "'"))
            lines.append('')
            continue
        n = len(r['commits'])
        pending += n
        if r.get('status') == 'diverged':
            lines.append('The reviewed commit is no longer on `%s` (history rewritten upstream).' % r.get('branch', '?'))
        if r.get('track') == 'releases':
            lines.append('Releases read up to `%s` (%s); **%d new**.' % (r['reviewed'], r['reviewed_on'] or '?', n))
            if n:
                lines.append('')
                lines.append('| Release | Date | Title |')
                lines.append('|---|---|---|')
                for tag, date, title in r['commits'][-MAX_ROWS:]:
                    lines.append('| [`%s`](https://github.com/%s/releases/tag/%s) | %s | %s |' % (
                        tag, r['repo'], tag, date, title.replace('|', '\\|')))
            lines.append('')
            continue
        lines.append('Reviewed up to `%s` (%s); **%d new** on `%s`.' % (r['reviewed'][:7], r['reviewed_on'] or '?', n, r.get('branch', '?')))
        if n:
            lines.append('')
            lines.append('| Commit | Date | Subject |')
            lines.append('|---|---|---|')
            rows = r['commits'][-MAX_ROWS:]
            if n > MAX_ROWS:
                lines.append('| … | | %d older not shown |' % (n - MAX_ROWS))
            for sha, date, subj in rows:
                lines.append('| [`%s`](https://github.com/%s/commit/%s) | %s | %s |' % (
                    sha[:7], r['repo'], sha, date, subj.replace('|', '\\|')))
            if r['areas']:
                lines.append('')
                lines.append('Files touched: ' + ', '.join('`%s` %d' % a for a in r['areas']))
        if r.get('releases'):
            lines.append('')
            lines.append('Releases since the review: ' + ', '.join(
                '[`%s`](https://github.com/%s/releases/tag/%s) %s' % (t, r['repo'], t, d) for t, d in r['releases']))
        lines.append('')
    return pending, '\n'.join(lines).rstrip() + '\n'


def fingerprint(results):
    return ','.join('%s:%s:%d' % (r['name'], (r.get('head') or '')[:12], len(r['commits'])) for r in results)


def sync_issue(results, body, pending):
    repo = os.environ['GITHUB_REPOSITORY']
    fp = fingerprint(results)
    body = body + '\n<!-- upstream-watch %s -->\n' % fp
    issues = gh('GET', '/repos/%s/issues?labels=%s&state=open&per_page=10' % (repo, LABEL)) or []
    issue = next((i for i in issues if 'pull_request' not in i), None)
    if issue is None:
        if pending:
            made = gh('POST', '/repos/%s/issues' % repo, {'title': TITLE, 'body': body, 'labels': [LABEL]})
            print('opened issue #%s' % made['number'])
        return
    old = issue.get('body') or ''
    gh('PATCH', '/repos/%s/issues/%d' % (repo, issue['number']), {'body': body})
    if not pending:
        gh('POST', '/repos/%s/issues/%d/comments' % (repo, issue['number']), {'body': 'Every upstream is reviewed up to its head; closing.'})
        gh('PATCH', '/repos/%s/issues/%d' % (repo, issue['number']), {'state': 'closed', 'state_reason': 'completed'})
        print('closed issue #%d' % issue['number'])
    elif ('upstream-watch %s ' % fp) not in old:
        gh('POST', '/repos/%s/issues/%d/comments' % (repo, issue['number']), {'body': 'New this week: ' + ', '.join(
            '%s %d' % (r['name'], len(r['commits'])) for r in results if r['commits'])})
        print('updated issue #%d' % issue['number'])
    else:
        print('issue #%d unchanged' % issue['number'])


def self_test():
    rs = [{'name': 'A', 'repo': 'o/a', 'reviewed': 'a' * 40, 'reviewed_on': '2026-11-29', 'why': 'w', 'branch': 'main',
           'head': 'c' * 40, 'status': 'ahead', 'error': '', 'areas': [('loader', 3)],
           'commits': [('b' * 40, '2026-12-01', 'fix | pipe'), ('c' * 40, '2026-12-02', 'feat')]},
          {'name': 'B', 'repo': 'o/b', 'reviewed': 'd' * 40, 'reviewed_on': '', 'why': '', 'branch': 'main',
           'head': 'd' * 40, 'status': 'identical', 'error': '', 'areas': [], 'commits': []},
          {'name': 'C', 'repo': 'o/c', 'reviewed': 'e' * 7, 'reviewed_on': '', 'why': '', 'commits': [],
           'areas': [], 'error': 'HTTP Error 404: Not Found'}]
    rels = [{'tag_name': 'v1.6.0', 'published_at': '2026-12-20T00:00:00Z', 'name': 'v1.6.0 | A18'},
            {'tag_name': 'v1.5.9-beta', 'prerelease': True, 'published_at': '2026-12-10T00:00:00Z'},
            {'tag_name': 'v1.5.4', 'published_at': '2026-12-01T00:00:00Z', 'name': ''},
            {'tag_name': 'v1.5.3', 'published_at': '2026-11-07T00:00:00Z', 'name': 'v1.5.3'}]
    nr = newer_releases(rels, 'v1.5.3')
    assert [t for t, _, _ in nr] == ['v1.5.4', 'v1.6.0'], nr
    assert newer_releases(rels[3:], 'v1.5.3') == []
    assert releases_since(rels, '2026-12-05') == [('v1.6.0', '2026-12-20')]
    assert releases_since(rels, '2026-12-20') == []
    rs[0]['releases'] = releases_since(rels, '2026-11-29')
    rs.append({'name': 'D', 'repo': 'o/d', 'reviewed': 'v1.5.3', 'reviewed_on': '2026-12-05', 'why': '', 'track': 'releases',
               'branch': 'releases', 'head': 'v1.6.0', 'error': '', 'areas': [], 'commits': nr})
    n, body = report(rs)
    assert n == 4, n
    assert 'Releases read up to `v1.5.3` (2026-12-05); **2 new**.' in body
    assert '[`v1.6.0`](https://github.com/o/d/releases/tag/v1.6.0) | 2026-12-20 | v1.6.0 \\| A18 |' in body, body
    assert '**2 new** on `main`' in body and '**0 new**' in body
    assert 'fix \\| pipe' in body and '[`bbbbbbb`](https://github.com/o/a/commit/' + 'b' * 40 + ')' in body
    assert 'Not read this week: `HTTP Error 404: Not Found`' in body
    assert 'Files touched: `loader` 3' in body
    assert 'Releases since the review: [`v1.5.4`](https://github.com/o/a/releases/tag/v1.5.4) 2026-12-01, [`v1.6.0`]' in body, body
    assert body.count('Releases since the review') == 1
    assert fingerprint(rs) == 'A:cccccccccccc:2,B:dddddddddddd:0,C::0,D:v1.6.0:2'
    cfg = json.load(open(CONFIG))
    for k, v in cfg.items():
        if k.startswith('_'):
            continue
        assert '/' in v['repo'] and v.get('track', 'commits') in ('commits', 'releases'), k
        assert len(v['reviewed']) >= (2 if v.get('track') == 'releases' else 7), k
    print('upstream_watch self-test: ok')


def main():
    if '--self-test' in sys.argv:
        self_test()
        return
    cfg = json.load(open(CONFIG))
    results = [collect(k, v) for k, v in cfg.items() if not k.startswith('_')]
    pending, body = report(results)
    print(body)
    summ = os.environ.get('GITHUB_STEP_SUMMARY')
    if summ:
        with open(summ, 'a') as f:
            f.write('# Upstream watch\n\n' + body)
    if '--issue' in sys.argv:
        sync_issue(results, body, pending)


if __name__ == '__main__':
    main()
