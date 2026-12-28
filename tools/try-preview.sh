#!/bin/sh
# Build the preview core and start RetroArch with it. Extra arguments go to
# RetroArch.
#
# Without --stock the content is the authored diagnostic and no .env is read.
# With --stock it is the firmware image named by THREEDEUCE_FZ1_IMAGE in the
# ignored .env file or the shell, and the launch takes one of the runs granted
# by tools/stock-allowance. --stock --owner is for a person only and takes no
# run; agents and scripts never pass it.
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

usage() {
  echo "Usage: tools/try-preview.sh [--stock [--owner]] [RetroArch argument...]"
  echo "--owner is for a person only, never an agent or script; it takes no recorded run."
}

stock=
owner=
case "${1:-}" in
  --stock)
    # Run once more under the .env loader.
    shift
    exec "$(dirname -- "$self")/with-env.sh" \
      "$(dirname -- "$self")/$(basename -- "$self")" --stock-loaded "$@"
    ;;
  --stock-loaded)
    stock=yes
    shift
    case "${1:-}" in
      --owner)
        owner=yes
        shift
        ;;
      --help)
        usage
        exit 0
        ;;
    esac
    ;;
  --owner)
    usage >&2
    exit 2
    ;;
  *) unset THREEDEUCE_PREVIEW_STOCK ;;
esac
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

if [ -n "$stock" ]; then
  # The messages never name the path.
  image_refused() {
    echo "THREEDEUCE_FZ1_IMAGE $1" >&2
    exit 2
  }
  image=${THREEDEUCE_FZ1_IMAGE:-}
  [ -n "$image" ] ||
    image_refused 'is not set; set it in .env (see .env.example).'
  case "$image" in
    /*) ;;
    *) image=$root/$image ;;
  esac
  [ -f "$image" ] && [ -r "$image" ] ||
    image_refused 'does not name a readable file.'
  # The open can still fail, and the shell's own message would name the path.
  ( : < "$image" ) 2> /dev/null ||
    image_refused 'does not name a readable file.'
  size=$(wc -c < "$image" | tr -d ' ')
  [ "$size" = 1048576 ] || image_refused 'does not name a 1 MiB file.'
  # Either would let settings, history or a log with paths leave .local. The
  # patterns take abbreviations too.
  for argument do
    case "$argument" in
      --ap*|--log*)
        echo '--appendconfig and --log-file are not taken with --stock.' >&2
        exit 2
        ;;
    esac
  done
  # Everything written from here is private.
  umask 077
  if [ -z "$owner" ]; then
    # shellcheck source=tools/stock-slot.sh
    . tools/stock-slot.sh
    stock_check src tools fixtures third_party
  fi
fi

mkdir -p .local/try
if [ -n "$stock" ]; then
  # The copy, config and log have fixed names and the core is rebuilt in place,
  # so one stock run goes at a time.
  copy=$root/.local/try/stock.td3diag
  config=$root/.local/try/stock.cfg
  run_log=$root/.local/try/stock.log
  lock=$root/.local/try/stock.lock
  run=
  child=
  if ! mkdir "$lock" 2> /dev/null; then
    echo 'Another stock run is active. If none is, remove .local/try/stock.lock.' >&2
    exit 2
  fi

  # However the script ends, the image copy goes and the slot gets its status.
  # shellcheck disable=SC2329
  finish() {
    status=$?
    rm -f "$copy" 2> /dev/null || :
    if [ -n "$run" ]; then
      printf 'status=%s\n' "$status" >> "$run/record"
      cp "$run_log" "$run/stock.log" 2> /dev/null || :
    fi
    rmdir "$lock" 2> /dev/null || :
  }
  # A background child ignores INT in a script, so it is sent TERM.
  # shellcheck disable=SC2329
  stop() {
    if [ -n "$child" ]; then
      kill "$child" 2> /dev/null || :
      wait "$child" 2> /dev/null || :
    fi
    exit "$1"
  }
  trap finish EXIT
  trap 'stop 129' HUP
  trap 'stop 130' INT
  trap 'stop 131' QUIT
  trap 'stop 143' TERM
fi
# Compiler messages carry full paths, so they go to the log.
log=.local/try/build.log
build_failed() {
  echo "$1 See .local/try/build.log in the checkout." >&2
  exit 1
}
"${CC:-clang}" -std=c11 -O2 -fPIC -fvisibility=hidden -shared \
  src/machine.c src/libretro_preview.c -o "$core" > "$log" 2>&1 ||
  build_failed 'The preview core did not build.'

if [ -z "$stock" ]; then
  tools/check.sh --write-second-fixture "$content" >> "$log" 2>&1 ||
    build_failed 'The authored diagnostic was not written.'

  echo "Starting the authored preview. The screen opens with a blue charge marker, an amber target window, score 0 at the top left and lives 3 at the top right. Hold A to fill the meter; release inside the amber window to score with a rising cue; release outside to lose a life with a falling cue; three misses end the run; hold A after the run ends to restart."
  # Relative paths among the extra arguments mean what they meant to the caller.
  cd "$caller"
  exec "$program" "$@" -L "$core" "$content"
fi

# A log left by an earlier run must not pass for this one.
rm -f "$copy" "$run_log" 2> /dev/null || :
if ! cp "$image" "$copy" 2> /dev/null || ! chmod 600 "$copy" 2> /dev/null; then
  echo 'The image could not be copied into .local/try.' >&2
  exit 1
fi
if [ -z "$owner" ]; then
  # The digest is of the bytes that run.
  stock_reserve < "$copy"
  run=$root/$stock_slot
fi
# No settings or history are saved, and an unfocused window keeps running.
printf '%s = "false"\n' config_save_on_exit history_list_enable \
  pause_nonactive content_runtime_log content_runtime_log_aggregate \
  log_to_file savestate_auto_save > "$config"

echo "Starting the stock preview. Close RetroArch to end it."
export THREEDEUCE_PREVIEW_STOCK=1
cd "$caller"
"$program" --verbose --appendconfig "$config" "$@" -L "$core" "$copy" > "$run_log" 2>&1 &
child=$!
result=0
wait "$child" || result=$?
child=
echo "RetroArch ended with status $result; its output is in .local/try/stock.log."
exit "$result"
