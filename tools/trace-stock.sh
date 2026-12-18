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

# shellcheck source=tools/stock-slot.sh
. tools/stock-slot.sh
# The alarm needs perl. Check for it before the allowance read and before any
# slot work, so a missing tool cannot spend a run. The shared helper does not
# check it, because a caller that runs without the alarm does not need it.
command -v perl > /dev/null 2>&1 ||
    refuse 'perl is required to bound a stock run.'
stock_check src tools

mkdir -p .local
build=$(mktemp -d .local/trace-build.XXXXXX)
trap 'rm -rf "$build"' EXIT
trap 'exit 1' HUP INT TERM
"${CC:-clang}" -std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion \
    -Wshadow -Wstrict-prototypes -Werror -O2 src/machine.c \
    tools/trace-firmware.c -o "$build/trace-firmware"

stock_reserve < "$image"
run=$stock_slot
mv "$build/trace-firmware" "$run/trace-firmware"

# /usr/bin/time is not installed everywhere; without it there is no timing.
set -- perl -e 'alarm 15; exec @ARGV' "$run/trace-firmware" "$image"
[ ! -x /usr/bin/time ] || set -- /usr/bin/time -p "$@"
status=0
"$@" > "$run/trace.out" 2> "$run/trace.timing" || status=$?
printf 'status=%s\n' "$status" >> "$run/record"
printf '%s\n' "trace exit status $status; output in $run"
exit "$status"
