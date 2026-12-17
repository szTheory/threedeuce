#!/bin/sh
# Pull requests stay on Linux, and nothing publishes without the platform gate.
# The check reads workflow text, so it catches mistakes, not evasion.
set -eu
cd "$(git rev-parse --show-toplevel)"

violations() {
  count=0
  for file in "$1"/*.yml "$1"/*.yaml; do
    [ -f "$file" ] || continue
    count=$((count + 1))
    body=$(sed 's/^[[:space:]]*#.*//' "$file")
    if printf '%s\n' "$body" | grep -q 'pull_request' &&
      printf '%s\n' "$body" | grep -Eq '(macos|windows)-|workflows/platforms\.yml'; then
      echo "$file: macOS or Windows runner on a pull-request workflow"
    fi
    if printf '%s\n' "$body" |
      grep -Eq 'gh release (create|upload)|gh api .*releases|action-gh-release|release-please|upload-release-asset'; then
      if ! printf '%s\n' "$body" | grep -q 'uses: ./.github/workflows/platforms.yml' ||
        ! printf '%s\n' "$body" | grep -Eq 'needs:.*platforms'; then
        echo "$file: publishes without needing the platform gate"
      fi
      if ! printf '%s\n' "$body" | grep -Eq 'run: tools/check\.sh[[:space:]]*$'; then
        echo "$file: publishes without running the Linux gate"
      fi
    fi
  done
  [ "$count" -gt 0 ] || echo "$1: no workflows found"
}

controls=$(mktemp -d "${TMPDIR:-/tmp}/threedeuce-ci-policy.XXXXXX")
trap 'rm -rf "$controls"' EXIT HUP INT TERM
mkdir "$controls/pr" "$controls/call" "$controls/publish" "$controls/empty"
printf 'on: pull_request\njobs: {a: {uses: ./.github/workflows/platforms.yml}}\n' >"$controls/call/a.yml"
printf 'on: pull_request\njobs: {a: {runs-on: macos-15}}\n' >"$controls/pr/a.yml"
printf 'on: push\njobs: {a: {steps: [{run: gh release create v1}]}}\n' >"$controls/publish/a.yml"
for planted in pr call publish empty; do
  if [ -z "$(violations "$controls/$planted")" ]; then
    echo "CI policy control passed a planted failure: $planted" >&2
    exit 1
  fi
done

found=$(violations .github/workflows)
if [ -n "$found" ]; then
  printf '%s\n' "$found" >&2
  exit 1
fi
echo "CI policy: pass"
