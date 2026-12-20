#!/bin/sh
# Read-only milestone-close check. Run before completing a milestone:
# clean tree on main, main CI green, the latest release matching VERSION,
# and no open pull requests. It never mutates anything.
set -eu
cd "$(git rev-parse --show-toplevel)"

fail=0
note() { printf '%s\n' "$*"; }

if [ -n "$(git status --porcelain)" ]; then
  note "dirty tree:"
  git status --short
  fail=1
fi

branch=$(git branch --show-current 2>/dev/null || true)
if [ "$branch" != "main" ]; then
  note "not on main (on ${branch:-detached HEAD})"
  fail=1
fi

version=$(tr -d '[:space:]' < VERSION)
tag="v$version"

if command -v gh >/dev/null 2>&1; then
  latest=$(gh release view --json tagName --jq .tagName 2>/dev/null || true)
  if [ "$latest" != "$tag" ]; then
    note "latest release is ${latest:-none}, expected $tag"
    fail=1
  fi
  open=$(gh pr list --state open --json number --jq 'length' 2>/dev/null || echo "?")
  if [ "$open" != "0" ]; then
    note "open pull requests: $open"
    fail=1
  fi
  conclusion=$(gh run list --branch main --workflow "Public history" \
    --limit 1 --json conclusion --jq '.[0].conclusion' 2>/dev/null || true)
  if [ "$conclusion" != "success" ]; then
    note "main Public history conclusion: ${conclusion:-unknown}"
    fail=1
  fi
else
  note "gh not available; skipped the release and CI checks"
fi

if [ "$fail" -eq 0 ]; then
  echo "milestone close: pass ($tag)"
else
  echo "milestone close: fail" >&2
  exit 1
fi
