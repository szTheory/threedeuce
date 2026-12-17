#!/bin/sh
# Build the tracer and run it once on the image named by THREEDEUCE_FZ1_IMAGE,
# set in the ignored .env file or the shell. Output stays under .local/.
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
mkdir -p .local
run=$(mktemp -d .local/trace.XXXXXX)
"${CC:-clang}" -std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion \
    -Wshadow -Wstrict-prototypes -Werror -O2 src/machine.c \
    tools/trace-firmware.c -o "$run/trace-firmware"

# /usr/bin/time is not installed everywhere; without it there is no timing.
set -- perl -e 'alarm 15; exec @ARGV' "$run/trace-firmware" "$image"
[ ! -x /usr/bin/time ] || set -- /usr/bin/time -p "$@"
status=0
"$@" > "$run/trace.out" 2> "$run/trace.timing" || status=$?
printf '%s\n' "trace exit status $status; output in $run"
exit "$status"
