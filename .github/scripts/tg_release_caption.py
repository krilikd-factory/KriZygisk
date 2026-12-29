#!/usr/bin/env python3
"""Render docs/TELEGRAM_RELEASE.txt into a Telegram HTML caption for the group release post.

The template is the owner's curated announcement for the Zygisk topic, the same shape the
v4.9.1 post used:
  @title  <bold title line>            (must contain the release tag's number)
  ## <emoji> Section                   (a bold section header)
  - bullet                             (a bullet under the current section)
  @footer <one closing line>

usage: tg_release_caption.py docs/TELEGRAM_RELEASE.txt [--tag v4.9.5] [--limit 1024]
Prints the HTML caption to stdout. Exits non-zero (nothing printed) when the template is empty,
is about another version than --tag, or renders longer than the caption limit — so a stale or
oversized template never ships a broken post.
"""
import argparse
import html
import re
import sys


def esc(text):
    # Telegram HTML parse_mode: only & < > are special in text nodes.
    return html.escape(text, quote=False)


def render(path, tag, limit):
    title, footer = "", ""
    sections = []  # list of [header, [bullets...]]
    with open(path, encoding="utf-8") as f:
        for raw in f:
            line = raw.rstrip("\n")
            s = line.strip()
            if not s or s.startswith("#") and not s.startswith("##"):
                continue  # blank or a leading "# comment" (but keep "## sections")
            if s.startswith("@title "):
                title = s[len("@title "):].strip()
            elif s.startswith("@footer "):
                footer = s[len("@footer "):].strip()
            elif s.startswith("## "):
                sections.append([s[3:].strip(), []])
            elif s.startswith("- "):
                if not sections:
                    sys.exit("tg_release_caption: a bullet appears before any '## section'")
                sections[-1][1].append(s[2:].strip())
            elif s.startswith("@"):
                sys.exit(f"tg_release_caption: unknown directive: {s.split()[0]}")
            else:
                sys.exit(f"tg_release_caption: line is neither a directive, section nor bullet: {s!r}")

    if not title:
        sys.exit("tg_release_caption: no @title line")
    if not sections:
        sys.exit("tg_release_caption: no '## section' lines")
    if tag:
        num = re.search(r"\d+(?:\.\d+)*", tag)
        if num and num.group() not in title:
            sys.exit(f"tg_release_caption: @title is about '{title}', not {tag} "
                     f"(update docs/TELEGRAM_RELEASE.txt for this release)")

    out = ["<b>" + esc(title) + "</b>", ""]
    for header, bullets in sections:
        out.append("<b>" + esc(header) + "</b>")
        out += ["• " + esc(b) for b in bullets]
        out.append("")
    if footer:
        out.append(esc(footer))
    caption = "\n".join(out).strip() + "\n"

    # Telegram counts visible characters (not bytes); &lt; etc. count as their one glyph.
    visible = re.sub(r"&(amp|lt|gt);", "x", caption)
    if len(visible) > limit:
        sys.exit(f"tg_release_caption: caption is {len(visible)} chars, over the {limit} limit; "
                 f"shorten docs/TELEGRAM_RELEASE.txt")
    return caption


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("template")
    ap.add_argument("--tag", default="")
    ap.add_argument("--limit", type=int, default=1024)
    a = ap.parse_args()
    sys.stdout.write(render(a.template, a.tag, a.limit))


if __name__ == "__main__":
    main()
