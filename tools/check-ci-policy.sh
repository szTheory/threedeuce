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
    # Every job that runs steps names its own limit, of at most five minutes.
    # Any runs-on counts, so a layout whose limit is not matched is refused.
    jobs=$(printf '%s\n' "$body" | grep -o 'runs-on:' | wc -l | tr -d ' ')
    limits=$(printf '%s\n' "$body" | grep -c '^    timeout-minutes: [1-5]$' || true)
    [ "$jobs" = "$limits" ] || echo "$file: job without a short time limit"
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
# Each planted file breaks exactly one rule, and the finding must name it.
plant() {
  mkdir "$controls/$1"
  [ -z "$2" ] || printf '%b' "$2" >"$controls/$1/a.yml"
  if ! violations "$controls/$1" | grep -q "$3"; then
    echo "CI policy control passed a planted failure: $1" >&2
    exit 1
  fi
}
release='jobs:\n  a:\n    steps:\n      - run: gh release create v1\n'
gate='      - run: tools/check.sh\n'
call='  p:\n    uses: ./.github/workflows/platforms.yml\n  b:\n    needs: platforms\n'
plant mac 'on: pull_request\njobs: {a: {runs-on: macos-15}}\n' 'pull-request workflow'
plant windows 'on: pull_request\njobs: {a: {runs-on: windows-2025}}\n' 'pull-request workflow'
plant call 'on: pull_request\njobs: {a: {uses: ./.github/workflows/platforms.yml}}\n' 'pull-request workflow'
plant no-platforms "on: push\n$release$gate" 'platform gate'
plant no-linux "on: push\n$release$call" 'Linux gate'
plant empty '' 'no workflows found'
job='on: push\njobs:\n  a:\n    runs-on: ubuntu-latest\n'
plant no-limit "$job" 'short time limit'
plant long-limit "$job    timeout-minutes: 360\n" 'short time limit'
plant flow-job 'on: push\njobs: {a: {runs-on: ubuntu-latest}}\n' 'short time limit'
plant narrow-indent 'on: push\njobs:\n a:\n  runs-on: ubuntu-latest\n' 'short time limit'

found=$(violations .github/workflows)
if [ -n "$found" ]; then
  printf '%s\n' "$found" >&2
  exit 1
fi
echo "CI policy: pass"
