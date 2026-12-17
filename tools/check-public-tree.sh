#!/bin/sh
set -eu

root=$(git rev-parse --show-toplevel)
cd "$root"

case "${1:-}" in
    --index) [ "$#" -eq 1 ] ;;
    --history)
        [ "$#" -eq 2 ]
        revision=$(git rev-parse --verify --end-of-options "$2^{commit}")
        if [ "$(git rev-parse --is-shallow-repository)" != false ]; then
            printf '%s\n' 'The public history check requires a full checkout.' >&2
            exit 1
        fi
        ;;
    *) printf '%s\n' "Usage: $0 --index | --history <commit>" >&2; exit 2 ;;
esac

set -- "$@" ':(top,icase).planning' ':(top,icase).local' ':(top,icase).gsd' \
    ':(top,icase).env'
mode=$1
shift
if [ "$mode" = --index ]; then
    blocked=$(git ls-files -- "$@")
else
    shift
    blocked=$(git log --full-history -1 --format=%H "$revision" -- "$@")
fi

if [ -n "$blocked" ]; then
    printf '%s\n' 'Public Git contains a reserved private path (.planning, .local, .gsd or .env).' >&2
    exit 1
fi

# A home directory names its owner. The pattern does not match its own text.
home_pattern='/(Users|home)/[A-Za-z0-9._-]+/'
if [ "$mode" = --index ]; then
    # git grep exits 1 for no match; anything higher means it did not look.
    status=0
    leaked=$(git grep --cached -lE "$home_pattern") || status=$?
    [ "$status" -le 1 ] || exit "$status"
else
    # --text reads binary files; -m shows what a merge resolution added.
    leaked=$(git log --full-history --text -m -1 --format=%H \
      -G"$home_pattern" "$revision")
fi
if [ -n "$leaked" ]; then
    printf '%s\n' 'Public Git contains an absolute home directory path.' >&2
    exit 1
fi

# A private trace line carries image content. Prose that only names a record
# kind has no field, and authored transcripts carry their own prefix. A pasted
# line may sit behind blanks, diff, quote or list marks, line numbers or file
# names with a colon. Other prefixes are not matched.
trace_pattern='^([[:space:]>+*-]|[0-9]+([.):-]|[[:space:]])|[^[:space:]:]+:)*private-[a-z]+ [a-z]+=[0-9A-Fa-f]'
if [ "$mode" = --index ]; then
    status=0
    leaked=$(git grep --cached --text -lE "$trace_pattern") || status=$?
    [ "$status" -le 1 ] || exit "$status"
else
    leaked=$(git log --full-history --text -m -1 --format=%H \
      -G"$trace_pattern" "$revision")
fi
if [ -n "$leaked" ]; then
    printf '%s\n' 'Public Git contains a private firmware trace line.' >&2
    exit 1
fi

# Commit and tag messages are public too, and no diff shows them.
if [ "$mode" = --history ]; then
    tags=$(git for-each-ref --format='%(contents)' refs/tags)
    for pattern in "$home_pattern" "$trace_pattern"; do
        leaked=$(git log -E --grep="$pattern" -1 --format=%H "$revision")
        if [ -n "$leaked" ] || printf '%s\n' "$tags" | grep -qE "$pattern"; then
            printf '%s\n' 'A public Git message contains a home directory path or a private firmware trace line.' >&2
            exit 1
        fi
    done
fi
