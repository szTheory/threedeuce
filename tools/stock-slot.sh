# shellcheck shell=sh
# Run accounting for the stock runners, sourced at the repository root.
# tools/stock-allowance grants the runs, and each one is recorded in
# .local/stock-runs/phase-P/N.

refuse() {
    printf '%s\n' "Stock run refused: $1" >&2
    exit 2
}

# stock_check DIRECTORY...: a readable allowance, no uncommitted change under
# the directories and a free slot. It takes no slot.
stock_check() {
    # The alarm needs perl. Check for it before the allowance read and before
    # any slot work, so a missing tool cannot spend a run.
    command -v perl > /dev/null 2>&1 ||
        refuse 'perl is required to bound a stock run.'
    # The allowance is read as data, never executed.
    stock_allowance=tools/stock-allowance
    stock_malformed="$stock_allowance is missing or malformed."
    [ -f "$stock_allowance" ] && [ -r "$stock_allowance" ] ||
        refuse "$stock_malformed"
    stock_phase=
    stock_runs=
    while IFS= read -r stock_line || [ -n "$stock_line" ]; do
        case "$stock_line" in
            phase=*)
                [ -z "$stock_phase" ] || refuse "$stock_malformed"
                stock_phase=${stock_line#phase=}
                case "$stock_phase" in
                    ''|*[!0-9.]*) refuse "$stock_malformed" ;;
                esac
                ;;
            runs=*)
                [ -z "$stock_runs" ] || refuse "$stock_malformed"
                stock_runs=${stock_line#runs=}
                case "$stock_runs" in
                    ''|*[!0-9]*) refuse "$stock_malformed" ;;
                esac
                ;;
            *) refuse "$stock_malformed" ;;
        esac
    done < "$stock_allowance"
    [ -n "$stock_phase" ] && [ -n "$stock_runs" ] ||
        refuse "$stock_malformed"

    # The recorded revision must hold what is built and run. git's output names
    # files, so it is not shown.
    stock_names=
    stock_left=$#
    for stock_directory in "$@"; do
        stock_left=$((stock_left - 1))
        case "$stock_left" in
            0) stock_names=$stock_names$stock_directory/ ;;
            1) stock_names="$stock_names$stock_directory/ or " ;;
            *) stock_names="$stock_names$stock_directory/, " ;;
        esac
    done
    stock_dirty="$stock_names has uncommitted or untracked files."
    stock_changes=$(git status --porcelain --untracked-files=all -- "$@" \
        2> /dev/null) || refuse "$stock_dirty"
    [ -z "$stock_changes" ] || refuse "$stock_dirty"
    stock_revision=$(git rev-parse HEAD) || refuse 'the revision cannot be read.'

    stock_slots=.local/stock-runs/phase-$stock_phase
    stock_used_up="all $stock_runs runs for phase $stock_phase are used."
    stock_number=1
    while [ "$stock_number" -le "$stock_runs" ] &&
        [ -e "$stock_slots/$stock_number" ]; do
        stock_number=$((stock_number + 1))
    done
    [ "$stock_number" -le "$stock_runs" ] || refuse "$stock_used_up"
}

# stock_reserve < IMAGE, after stock_check: take a slot, write its record and
# set stock_slot to its directory.
stock_reserve() {
    # Read from standard input, so no path is printed.
    if command -v sha256sum > /dev/null 2>&1; then
        stock_digest=$(sha256sum) || stock_digest=
    else
        stock_digest=$(shasum -a 256) || stock_digest=
    fi
    stock_digest=${stock_digest%% *}
    case "$stock_digest" in *[!0-9a-f]*) stock_digest= ;; esac
    [ "${#stock_digest}" -eq 64 ] ||
        refuse 'the image digest cannot be computed.'

    # mkdir reserves a slot. From here the run counts, however it ends.
    mkdir -p "$stock_slots"
    stock_slot=
    stock_number=1
    while [ "$stock_number" -le "$stock_runs" ]; do
        if mkdir "$stock_slots/$stock_number" 2> /dev/null; then
            stock_slot=$stock_slots/$stock_number
            break
        fi
        stock_number=$((stock_number + 1))
    done
    [ -n "$stock_slot" ] || refuse "$stock_used_up"
    printf 'revision=%s\nimage-sha256=%s\n' "$stock_revision" \
        "$stock_digest" > "$stock_slot/record"
}
