#!/bin/sh
# Build the preview core and the authored diagnostic into ignored .local/try and
# start RetroArch with them. Extra arguments go to RetroArch. No firmware.
set -eu
caller=$(pwd)
# Follow links to this file, so a symlink to it still finds the sources.
self=$0
while [ -L "$self" ]; do
  link=$(readlink "$self")
  case "$link" in
    /*) self=$link ;;
    *) self=$(dirname -- "$self")/$link ;;
  esac
done
# An exported CDPATH would print the directory, or pick another one.
CDPATH='' cd -- "$(dirname -- "$self")/.."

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
  override)
    # Relative to where the command was run; a bare name is the file there,
    # never a search of PATH.
    case "$THREEDEUCE_RETROARCH" in
      /*) program=$THREEDEUCE_RETROARCH ;;
      *) program=$caller/$THREEDEUCE_RETROARCH ;;
    esac
    ;;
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
  if [ "$(uname -s)" = Darwin ]; then
    remedy='Install RetroArch for macOS in an Applications folder, or set'
  else
    remedy='Set'
  fi
  echo "RetroArch was not found. $remedy THREEDEUCE_RETROARCH to its program." >&2
  exit 1
fi

extension=so
if [ "$(uname -s)" = Darwin ]; then
  extension=dylib
fi
root=$(pwd -P)
core=$root/.local/try/threedeuce_libretro.$extension
content=$root/.local/try/threedeuce-diagnostic.td3diag
mkdir -p .local/try
# Compiler messages carry full paths, so they go to the log.
log=.local/try/build.log
build_failed() {
  echo "$1 See .local/try/build.log in the checkout." >&2
  exit 1
}
"${CC:-clang}" -std=c11 -O2 -fPIC -fvisibility=hidden -shared \
  src/machine.c src/libretro_preview.c -o "$core" > "$log" 2>&1 ||
  build_failed 'The preview core did not build.'
tools/check.sh --write-play-fixture "$content" >> "$log" 2>&1 ||
  build_failed 'The authored diagnostic was not written.'

echo "Starting the authored preview. Hold RetroPad A (keyboard X by default) to turn the mark red with a short sound."
# Relative paths among the extra arguments mean what they meant to the caller.
cd "$caller"
exec "$program" "$@" -L "$core" "$content"
