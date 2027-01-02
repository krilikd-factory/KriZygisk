#!/usr/bin/env bash
# KriZygisk's own commits are the owner's: no bot or assistant as author or committer, no co-author
# trailers and no assistant session links. main holds only the owner's commits: the original history
# of NyaZygisk, with its authors, is on the branch history-2026-12-15 and must not be merged here.
#   check_authorship.sh [branch]   on main: the whole history and GitHub's own contributor list;
#                                  on another branch: its new commits that main does not have.
# Session links are not contributors: only commits made since this check exists are held to that.
set -euo pipefail
owner=krilikd
owner_mail='240499721+krilikd@users.noreply.github.com'
since=2026-12-24T11:00:00Z
owner_names='krilikd|Dima Krylov'  # the second is the owner's earlier git name
branch="${1:-$(git rev-parse --abbrev-ref HEAD)}"
case "$branch" in
    main) range=(HEAD) ;;
    # A bot's branch keeps its author; the change goes to main as the owner's own commit.
    dependabot/*) echo "::notice::Do not merge with the button: apply this change as $owner"; exit 0 ;;
    *) range=("--since=$since" origin/main..HEAD) ;;
esac
bad=0
fail() { echo "::error::$1"; bad=1; }

foreign=$(git log "${range[@]}" --format='%h|%an <%ae>|%cn <%ce>|%s' |
    grep -iE '\|[^|]*(claude|anthropic|copilot|codex|cursor|\[bot\])[^|]*>\|' || true)
[ -z "$foreign" ] || fail "commits by someone else:%0A${foreign//$'\n'/%0A}"

if [ "$branch" = main ]; then
    others=$(git log HEAD --format='%an' | grep -vxE "$owner_names" | sort | uniq -c || true)
    [ -z "$others" ] || fail "main has commits of other authors:%0A${others//$'\n'/%0A}"
fi

trailers=$({
    git log "${range[@]}" --format='%h %(trailers:key=Co-authored-by,separator=%x2C)'
    git log "${range[@]}" --since="$since" --format='%h %(trailers:key=Claude-Session,separator=%x2C)'
} | grep -E '^[0-9a-f]+ .+' | sort -u || true)
[ -z "$trailers" ] || fail "commits with a co-author or session trailer:%0A${trailers//$'\n'/%0A}"

if [ "$branch" = main ] && [ -n "${GITHUB_REPOSITORY:-}" ]; then
    list=$(gh api "repos/$GITHUB_REPOSITORY/contributors?anon=1&per_page=100" --jq '.[]|.login // .name' | sort -u)
    grep -qx "$owner" <<< "$list" || fail "GitHub does not list $owner as a contributor"
    bots=$(grep -iE 'claude|anthropic|copilot|codex|cursor|\[bot\]' <<< "$list" || true)
    [ -z "$bots" ] || fail "GitHub lists these contributors: ${bots//$'\n'/, }"
fi
if [ "$bad" = 0 ]; then
    echo "OK: $(git rev-list --count "${range[@]}") own commits, only $owner"
else
    echo "Repair before it reaches main: git -c user.name=$owner -c user.email=$owner_mail commit --amend --reset-author"
    echo "and take the trailer lines out of the message."
fi
exit "$bad"
