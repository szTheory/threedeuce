#!/bin/sh
# Run a command with THREEDEUCE_* settings from the ignored .env file.
# The file is read as data, never executed. A variable already set wins.
set -eu

[ "$#" -gt 0 ] || { printf '%s\n' "Usage: $0 command [argument...]" >&2; exit 2; }
file=$(dirname "$0")/../.env

if [ -f "$file" ]; then
    while IFS= read -r line || [ -n "$line" ]; do
        case "$line" in
            THREEDEUCE_*=*) ;;
            *) continue ;;
        esac
        name=${line%%=*}
        value=${line#*=}
        case "$name" in *[!A-Z0-9_]*) continue ;; esac
        case "$value" in
            \"*\") value=${value#\"}; value=${value%\"} ;;
            \'*\') value=${value#\'}; value=${value%\'} ;;
        esac
        eval "present=\${$name+yes}"
        [ -n "$present" ] || export "$name=$value"
    done < "$file"
fi
exec "$@"
