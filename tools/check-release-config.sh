#!/bin/sh
# Cheap release preflight: version, notes, and the release workflow's shape.
# The tag-triggered workflow runs this before it creates the GitHub Release.
set -eu
cd "$(git rev-parse --show-toplevel)"

version=$(tr -d '[:space:]' < VERSION)
case "$version" in
  [0-9]*.[0-9]*.[0-9]*) ;;
  *) echo "VERSION is not semver: $version" >&2; exit 1 ;;
esac
case "$version" in
  *[!0-9.]* | *..* | .* | *.) echo "VERSION is not semver: $version" >&2; exit 1 ;;
esac

tag=${1:-}
if [ -n "$tag" ]; then
  [ "$tag" = "v$version" ] || {
    echo "tag $tag does not match VERSION $version" >&2; exit 1; }
  [ -f "docs/releases/$tag.md" ] || {
    echo "missing docs/releases/$tag.md" >&2; exit 1; }
fi

workflow=.github/workflows/release.yml
[ -f "$workflow" ] || { echo "missing $workflow" >&2; exit 1; }
grep -q 'uses: ./.github/workflows/platforms.yml' "$workflow" || {
  echo "release workflow does not call Platforms" >&2; exit 1; }
grep -Eq 'needs:.*platforms' "$workflow" || {
  echo "release workflow does not need Platforms" >&2; exit 1; }
grep -Eq '^[[:space:]]*- run: tools/check\.sh[[:space:]]*$' "$workflow" || {
  echo "release workflow does not run the Linux gate" >&2; exit 1; }
grep -q 'gh release create' "$workflow" || {
  echo "release workflow does not create a release" >&2; exit 1; }

# The Deck package is owner-only. It is recorded in the notes, never attached.
if grep -q 'threedeuce-libretro\|receipt\.json' "$workflow"; then
  echo "release workflow references the owner-only package" >&2; exit 1
fi

echo "release config: pass ($version)"
