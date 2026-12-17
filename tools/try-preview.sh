#!/bin/sh
# Build the preview core and the authored diagnostic into ignored .local/try and
# start RetroArch with them. Extra arguments go to RetroArch. No firmware.
set -eu
cd "$(dirname "$0")/.."

# A set THREEDEUCE_RETROARCH is the only program tried.
if [ -n "${THREEDEUCE_RETROARCH:-}" ]; then
  set_of_programs=override
elif [ "$(uname -s)" = Darwin ]; then
  set_of_programs=applications
else
  set_of_programs=none
fi
program=
case "$set_of_programs" in
  override) program=$THREEDEUCE_RETROARCH ;;
  applications)
    for base in '' "${HOME:-}"; do
      program=$base/Applications/RetroArch.app/Contents/MacOS/RetroArch
      if [ -f "$program" ] && [ -x "$program" ]; then
        break
      fi
    done
    ;;
esac
if [ ! -f "$program" ] || [ ! -x "$program" ]; then
  echo "RetroArch was not found. Install RetroArch for macOS in an Applications folder, or set THREEDEUCE_RETROARCH to its program." >&2
  exit 1
fi
# A bare name means the file here, never a search of PATH.
case "$program" in
  */*) ;;
  *) program=./$program ;;
esac

extension=so
if [ "$(uname -s)" = Darwin ]; then
  extension=dylib
fi
root=$(pwd -P)
core=$root/.local/try/threedeuce_libretro.$extension
content=$root/.local/try/threedeuce-diagnostic.td3diag
mkdir -p .local/try
"${CC:-clang}" -std=c11 -O2 -fPIC -fvisibility=hidden -shared \
  src/machine.c src/libretro_preview.c -o "$core"
tools/check.sh --write-play-fixture "$content"

echo "Starting the authored preview. Hold RetroPad A (keyboard X by default) to turn the mark red with a short sound."
exec "$program" "$@" -L "$core" "$content"
