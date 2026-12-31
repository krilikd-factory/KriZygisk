#!/usr/bin/env python3
"""Hook engines and build libraries: compare the pinned submodules with their upstream.

Used by .github/workflows/hook-deps.yml (manual run), and runnable by hand from the repo root:

  hook_deps.py check  --release vX.Y        writes hook-deps.json + a Markdown table on stdout
  hook_deps.py apply                        moves the submodules with news to upstream head
  hook_deps.py bump   --release vX.Y [--version vX.Y.Z]
                                            sets verName, writes the release notes and changelog

"New" means: upstream head differs from the commit pinned in the latest GitHub release. If the
release pin is not an ancestor of upstream head (history rewritten upstream), the library is
reported as "diverged" and left alone: that needs a person.
"""
import argparse
import configparser
import json
import os
import re
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
STATE = os.environ.get("HOOK_DEPS_STATE") or os.path.join(ROOT, "hook-deps.json")

# Display names; any other submodule is shown by its directory name.
NAMES = {
    "yukiplt": "YukiPLT",
    "bhook": "ByteHook",
    "lsplt": "LSPlt",
    "dobby": "Dobby",
    "rv64hook": "riscv64-inline-hook",
}


def git(*args, cwd=ROOT, check=True):
    r = subprocess.run(["git", *args], cwd=cwd, capture_output=True, text=True)
    if check and r.returncode != 0:
        raise SystemExit(f"git {' '.join(args)} failed in {cwd}:\n{r.stderr.strip()}")
    return r.stdout.strip()


def submodules():
    cp = configparser.ConfigParser()
    cp.read(os.path.join(ROOT, ".gitmodules"))
    out = []
    for sec in cp.sections():
        s = cp[sec]
        path = s["path"]
        key = os.path.basename(path)
        out.append({
            "key": key,
            "name": NAMES.get(key, key),
            "path": path,
            "url": s["url"],
            "branch": s.get("branch", ""),
        })
    return out


def pin(rev, path):
    line = git("ls-tree", rev, path, check=False)
    m = re.match(r"160000 commit ([0-9a-f]{40})\t", line)
    return m.group(1) if m else ""


def upstream_head(url, branch):
    ref = f"refs/heads/{branch}" if branch else "HEAD"
    for _ in range(3):
        r = subprocess.run(["git", "ls-remote", url, ref], capture_output=True, text=True, timeout=120)
        if r.returncode == 0 and r.stdout.strip():
            return r.stdout.split()[0]
    raise SystemExit(f"cannot read {ref} of {url}")


def web(url):
    u = url[:-4] if url.endswith(".git") else url
    return u.rstrip("/")


def cmd_check(a):
    rows = []
    for m in submodules():
        rel = pin(a.release, m["path"])
        cur = pin("HEAD", m["path"])
        head = upstream_head(m["url"], m["branch"])
        status = "current" if head == rel else "new"
        rows.append({**m, "release_pin": rel, "master_pin": cur, "upstream": head, "status": status})
    json.dump({"release": a.release, "libs": rows}, open(STATE, "w"), indent=2)
    print(f"| Library | In {a.release} | On main | Upstream | Status |")
    print("|---|---|---|---|---|")
    for r in rows:
        mark = "✅ current" if r["status"] == "current" else "🆕 new"
        print(f"| {r['name']} | `{r['release_pin'][:7]}` | `{r['master_pin'][:7]}` | "
              f"[`{r['upstream'][:7]}`]({web(r['url'])}/commit/{r['upstream']}) | {mark} |")
    news = [r["key"] for r in rows if r["status"] == "new"]
    print(f"\nnew={' '.join(news)}", file=sys.stderr)
    out = os.environ.get("GITHUB_OUTPUT")
    if out:
        with open(out, "a") as f:
            f.write(f"new={' '.join(news)}\n")


def cmd_apply(_a):
    st = json.load(open(STATE))
    for r in st["libs"]:
        if r["status"] != "new":
            continue
        p = os.path.join(ROOT, r["path"])
        if r["master_pin"] != r["upstream"]:
            git("fetch", "--quiet", "origin", r["upstream"], cwd=p)
            if git("rev-parse", "--is-shallow-repository", cwd=p) == "true":
                git("fetch", "--quiet", "--unshallow", "origin", cwd=p)
        base = r["release_pin"]
        if base and subprocess.run(["git", "merge-base", "--is-ancestor", base, r["upstream"]], cwd=p).returncode != 0:
            r["status"] = "diverged"
            print(f"::warning::{r['name']}: upstream history does not contain the released pin "
                  f"{base[:7]}; left at {r['master_pin'][:7]}")
            continue
        log = git("log", "--no-merges", "--format=%h%x09%s", f"{base}..{r['upstream']}", cwd=p) if base else ""
        r["commits"] = [l.split("\t", 1) for l in log.splitlines() if "\t" in l]
        if r["master_pin"] != r["upstream"]:
            git("checkout", "--quiet", r["upstream"], cwd=p)
            git("submodule", "update", "--init", "--recursive", "--quiet", cwd=p)
            git("add", r["path"])
            print(f"{r['name']}: {r['master_pin'][:7]} -> {r['upstream'][:7]} ({len(r['commits'])} upstream commits since {base[:7]})")
        else:
            print(f"{r['name']}: already {r['upstream'][:7]} on main, not released yet")
    json.dump(st, open(STATE, "w"), indent=2)
    left = [r for r in st["libs"] if r["status"] == "new"]
    out = os.environ.get("GITHUB_OUTPUT")
    if out:
        with open(out, "a") as f:
            f.write(f"release={'true' if left else 'false'}\n")


def released(tag):
    """Whether a GitHub release with this tag exists (gh with GH_TOKEN; without gh: no)."""
    try:
        repo = os.environ.get("GITHUB_REPOSITORY", "krilikd-factory/KriZygisk")
        r = subprocess.run(["gh", "api", f"repos/{repo}/releases/tags/{tag}", "--jq", ".tag_name"],
                           cwd=ROOT, capture_output=True, text=True, timeout=60)
    except FileNotFoundError:
        return False
    return r.returncode == 0


def next_version(cur, release_exists, _released_tag):
    if not release_exists:
        return cur
    m = re.fullmatch(r"([vV])(\d+)(?:\.(\d+))?(?:\.(\d+))?", cur)
    if not m:
        raise SystemExit(f"verName {cur} is not vX, vX.Y or vX.Y.Z: give the version input")
    if m[3] is None:  # V5 -> V5.1
        return f"{m[1]}{m[2]}.1"
    return f"{m[1]}{m[2]}.{m[3]}.{int(m[4] or 0) + 1}"


def plural_ru(n):
    if n % 10 == 1 and n % 100 != 11:
        return "коммит"
    if 2 <= n % 10 <= 4 and not 12 <= n % 100 <= 14:
        return "коммита"
    return "коммитов"


def cmd_bump(a):
    st = json.load(open(STATE))
    libs = [r for r in st["libs"] if r["status"] == "new"]
    if not libs:
        raise SystemExit("nothing new to release")
    gradle = os.path.join(ROOT, "build.gradle.kts")
    src = open(gradle).read()
    cur = re.search(r'val verName by extra\("([vV][^"]*)"\)', src)[1]
    tag = a.version or next_version(cur, released(cur), a.release)
    if not re.fullmatch(r"[vV][0-9A-Za-z.\-]+", tag):
        raise SystemExit(f"bad version {tag}")
    if released(tag):
        raise SystemExit(f"release {tag} already exists: give another version")
    open(gradle, "w").write(src.replace(f'val verName by extra("{cur}")', f'val verName by extra("{tag}")', 1))

    en, ru, rows = [], [], []
    for r in libs:
        n = len(r.get("commits", []))
        old, new = r["release_pin"][:7], r["upstream"][:7]
        cmp = f"{web(r['url'])}/compare/{r['release_pin']}...{r['upstream']}"
        en.append(f"- 🔧 {r['name']} {old} → {new} ({n} commit{'s' if n != 1 else ''} upstream).")
        ru.append(f"- 🔧 {r['name']} {old} → {new} ({n} {plural_ru(n)} в исходном проекте).")
        rows.append(f"<tr><td>{r['name']}</td><td><code>{old}</code></td>"
                    f"<td><a href=\"{cmp}\"><code>{new}</code></a></td><td>{n}</td></tr>")

    cl_path = os.path.join(ROOT, "docs", "CHANGELOG.md")
    cl = open(cl_path).read()
    m = re.search(r"^## Next\n\n(.*?)(?=\n---\n|\n## |\Z)", cl, re.S | re.M)
    pending = [l for l in (m[1].strip().splitlines() if m else []) if l.startswith("- ")]
    section = "\n".join(pending + en) + "\n"
    if m:
        cl = cl[:m.start()] + f"## {tag}\n\n{section}" + cl[m.end():]
    else:
        cl = cl.replace("# KriZygisk\n\n", f"# KriZygisk\n\n## {tag}\n\n{section}\n---\n\n", 1)
    open(cl_path, "w").write(cl)

    notes_path = os.path.join(ROOT, "docs", "release-notes", f"{tag}.md")
    deps_en = "\n".join(en)
    deps_ru = "\n".join(ru)
    table = ("<table align=\"center\">\n<tr><th>Library</th><th>Was</th><th>Now</th><th>Commits</th></tr>\n"
             + "\n".join(rows) + "\n</table>")
    if os.path.exists(notes_path):
        body = open(notes_path).read().rstrip("\n")
        body += f"\n\n### 🔧 Hook engines and libraries\n\n{table}\n\n{deps_en}\n\n### 🔧 Движки хуков и библиотеки\n\n{deps_ru}\n"
    else:
        pend = "\n".join(pending)
        body = f"""<p align="center">
  <img src="https://raw.githubusercontent.com/krilikd-factory/KriZygisk/main/module/src/webroot/icon.svg" alt="KriZygisk" width="88">
</p>

<h2 align="center">🧬 KriZygisk {tag}</h2>
<p align="center"><b>Fresh hook engines and libraries from upstream.</b><br>
A ptrace-based Zygisk for every root manager: KernelSU and its forks, APatch, Magisk.</p>
<p align="center"><a href="#-english">🇬🇧 English</a> · <a href="#-русский">🇷🇺 Русский</a></p>

{table}

## 🇬🇧 English

Built automatically after upstream updates of the libraries below; the host hook tests and the full
build passed before the release was made.

{deps_en}
{(chr(10) + '### Also in this release' + chr(10) + chr(10) + pend + chr(10)) if pend else ''}
## 🇷🇺 Русский

Собрано автоматически после обновления библиотек в исходных проектах; перед выпуском прошли
тесты хуков и полная сборка.

{deps_ru}
{(chr(10) + '### Также в этом выпуске' + chr(10) + chr(10) + pend + chr(10)) if pend else ''}"""
    open(notes_path, "w").write(body)
    print(tag)
    out = os.environ.get("GITHUB_OUTPUT")
    if out:
        with open(out, "a") as f:
            f.write(f"tag={tag}\n")


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("check")
    c.add_argument("--release", required=True)
    sub.add_parser("apply")
    b = sub.add_parser("bump")
    b.add_argument("--release", required=True)
    b.add_argument("--version", default="")
    a = ap.parse_args()
    {"check": cmd_check, "apply": cmd_apply, "bump": cmd_bump}[a.cmd](a)


if __name__ == "__main__":
    main()
