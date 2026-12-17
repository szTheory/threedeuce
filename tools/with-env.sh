#!/bin/sh
# Run a command with THREEDEUCE_* settings from the ignored .env file.
# The file is read as data, never executed. The last assignment of a name
# wins, and a variable already set in the shell wins over the file.
set -eu

[ "$#" -gt 0 ] || { printf '%s\n' "Usage: $0 command [argument...]" >&2; exit 2; }
file=$(dirname "$0")/../.env

if [ -f "$file" ]; then
    cr=$(printf '\r')
    from_file=' '
    while IFS= read -r line || [ -n "$line" ]; do
        line=${line%"$cr"}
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
        case "$from_file" in *" $name "*) present= ;; esac
        if [ -z "$present" ]; then
            export "$name=$value"
            from_file="$from_file$name "
        fi
    done < "$file"
fi
exec "$@"
