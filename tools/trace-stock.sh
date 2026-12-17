#!/bin/sh
# Build the tracer and run it once on the image named by THREEDEUCE_FZ1_IMAGE,
# set in the ignored .env file or the shell. tools/stock-allowance grants the
# runs, and each one is recorded in .local/stock-runs/phase-P/N.
# docs/boot-witness.md states what must be settled before a stock run.
set -eu

[ "$#" -eq 0 ] || [ "$*" = --loaded ] || { printf '%s\n' "Usage: $0" >&2; exit 2; }
root=$(CDPATH='' cd -- "$(dirname "$0")/.." && pwd -P)
[ "$#" -eq 1 ] || exec "$root/tools/with-env.sh" "$root/tools/trace-stock.sh" --loaded

image=${THREEDEUCE_FZ1_IMAGE:-}
if [ -z "$image" ]; then
    printf '%s\n' 'THREEDEUCE_FZ1_IMAGE is not set; set it in .env (see .env.example).' >&2
    exit 2
fi
case "$image" in
    /*) ;;
    *) image=$root/$image ;;
esac
# The messages never name the path.
if [ ! -f "$image" ] || [ ! -r "$image" ]; then
    printf '%s\n' 'THREEDEUCE_FZ1_IMAGE does not name a readable file.' >&2
    exit 2
fi

cd "$root"
umask 077

refuse() {
    printf '%s\n' "Stock run refused: $1" >&2
    exit 2
}

# The allowance is read as data, never executed.
allowance=tools/stock-allowance
malformed="$allowance is missing or malformed."
[ -f "$allowance" ] && [ -r "$allowance" ] || refuse "$malformed"
phase=
runs=
while IFS= read -r line || [ -n "$line" ]; do
    case "$line" in
        phase=*)
            [ -z "$phase" ] || refuse "$malformed"
            phase=${line#phase=}
            case "$phase" in ''|*[!0-9.]*) refuse "$malformed" ;; esac
            ;;
        runs=*)
            [ -z "$runs" ] || refuse "$malformed"
            runs=${line#runs=}
            case "$runs" in ''|*[!0-9]*) refuse "$malformed" ;; esac
            ;;
        *) refuse "$malformed" ;;
    esac
done < "$allowance"
[ -n "$phase" ] && [ -n "$runs" ] || refuse "$malformed"

# The recorded revision must hold what is built and run. git's output names
# files, so it is not shown.
dirty='src/ or tools/ has uncommitted or untracked files.'
changes=$(git status --porcelain --untracked-files=all -- src tools 2> /dev/null) ||
    refuse "$dirty"
[ -z "$changes" ] || refuse "$dirty"
revision=$(git rev-parse HEAD) || refuse 'the revision cannot be read.'

slots=.local/stock-runs/phase-$phase
used_up="all $runs runs for phase $phase are used."
n=1
while [ "$n" -le "$runs" ] && [ -e "$slots/$n" ]; do
    n=$((n + 1))
done
[ "$n" -le "$runs" ] || refuse "$used_up"

mkdir -p .local
build=$(mktemp -d .local/trace-build.XXXXXX)
trap 'rm -rf "$build"' EXIT
trap 'exit 1' HUP INT TERM
"${CC:-clang}" -std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion \
    -Wshadow -Wstrict-prototypes -Werror -O2 src/machine.c \
    tools/trace-firmware.c -o "$build/trace-firmware"

# Read from standard input, so no path is printed.
if command -v sha256sum > /dev/null 2>&1; then
    digest=$(sha256sum < "$image") || digest=
else
    digest=$(shasum -a 256 < "$image") || digest=
fi
digest=${digest%% *}
case "$digest" in *[!0-9a-f]*) digest= ;; esac
[ "${#digest}" -eq 64 ] || refuse 'the image digest cannot be computed.'

# mkdir reserves a slot. From here the run counts, however it ends.
mkdir -p "$slots"
run=
n=1
while [ "$n" -le "$runs" ]; do
    if mkdir "$slots/$n" 2> /dev/null; then
        run=$slots/$n
        break
    fi
    n=$((n + 1))
done
[ -n "$run" ] || refuse "$used_up"
printf 'revision=%s\nimage-sha256=%s\n' "$revision" "$digest" > "$run/record"
mv "$build/trace-firmware" "$run/trace-firmware"

# /usr/bin/time is not installed everywhere; without it there is no timing.
set -- perl -e 'alarm 15; exec @ARGV' "$run/trace-firmware" "$image"
[ ! -x /usr/bin/time ] || set -- /usr/bin/time -p "$@"
status=0
"$@" > "$run/trace.out" 2> "$run/trace.timing" || status=$?
printf 'status=%s\n' "$status" >> "$run/record"
printf '%s\n' "trace exit status $status; output in $run"
exit "$status"
