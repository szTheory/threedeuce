#!/bin/sh
# The firmware boundary: two detections that need no firmware bytes.
#   A. any tracked file or package member of exactly the FZ-1 ROM size (1 MiB)
#   B. any literal configured firmware path (THREEDEUCE_FZ1_IMAGE) in the
#      tracked tree or in a package member.
# The value is data: it is searched as a fixed string and never printed. Any
# search that cannot run is a refusal, never a pass.
set -eu

script_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
gate=$script_dir/${0##*/}

usage() {
  printf '%s\n' "Usage: $0 --tree [--env-file FILE] | --package DIR [--env-file FILE] | --controls" >&2
  exit 2
}

cannot_run_tree() {
  printf '%s\n' 'The tracked-tree search could not run.' >&2
  exit 1
}

package_cannot_run() {
  printf '%s\n' 'The package search could not run.' >&2
  exit 1
}

# Read the last THREEDEUCE_FZ1_IMAGE assignment from a file, as data. Mirrors
# tools/with-env.sh minus export and exec: a trailing CR is stripped, only the
# fixed name is taken, the name is restricted to A-Z, 0-9 and underscore, the
# last assignment wins, and one surrounding quote pair is removed. Nothing is
# sourced or evaluated.
read_setting() {
  setting=
  cr=$(printf '\r')
  [ -f "$1" ] || { printf '%s' ''; return 0; }
  while IFS= read -r line || [ -n "$line" ]; do
    line=${line%"$cr"}
    case "$line" in
      THREEDEUCE_FZ1_IMAGE=*) ;;
      *) continue ;;
    esac
    name=${line%%=*}
    value=${line#*=}
    case "$name" in *[!A-Z0-9_]*) continue ;; esac
    case "$value" in
      \"*\") value=${value#\"}; value=${value%\"} ;;
      \'*\') value=${value#\'}; value=${value%\'} ;;
    esac
    setting=$value
  done < "$1"
  printf '%s' "$setting"
}

tree_scan() {
  tree_env=$1
  index=$(mktemp "${TMPDIR:-/tmp}/threedeuce-firmware-boundary-index.XXXXXX")
  objects=$(mktemp "${TMPDIR:-/tmp}/threedeuce-firmware-boundary-objects.XXXXXX")
  sizes=$(mktemp "${TMPDIR:-/tmp}/threedeuce-firmware-boundary-sizes.XXXXXX")
  pattern=$(mktemp "${TMPDIR:-/tmp}/threedeuce-firmware-boundary-pattern.XXXXXX")
  trap 'rm -f "$index" "$objects" "$sizes" "$pattern"' EXIT HUP INT TERM
  chmod 600 "$pattern"
  root=$(git rev-parse --show-toplevel 2>/dev/null) || cannot_run_tree
  cd "$root"

  # Detection A: measure the blob in the index, which is the tracked
  # contract, not the working-tree copy. A committed 1 MiB blob still counts
  # when the on-disk file is truncated, deleted or unreadable, and a partial
  # or sparse checkout cannot hide it. Index records are
  # "MODE SHA STAGE<TAB>PATH" and arrive NUL-delimited; NUL is preserved end
  # to end (xargs -0), so a path containing a newline stays one record. Only
  # the fixed-position object name is emitted to the temp file.
  git ls-files -s -z > "$index" || cannot_run_tree
  # shellcheck disable=SC2016 # the inner script's $2 is expanded by sh -c
  xargs -0 sh -c '
    set -f
    for record do
      # shellcheck disable=SC2086
      set -- $record
      printf "%s\n" "$2"
    done
  ' sh < "$index" > "$objects" || cannot_run_tree
  # Resolve every object name to its stored size. A missing object is printed
  # as "<name> missing", which fails the numeric check below and refuses.
  git cat-file --batch-check='%(objectname) %(objectsize)' \
    < "$objects" > "$sizes" || cannot_run_tree
  while IFS=' ' read -r object_name object_size; do
    [ -n "$object_name" ] || continue
    case "$object_size" in
      '' | *[!0-9]*) cannot_run_tree ;;
    esac
    if [ "$object_size" -eq 1048576 ]; then
      printf '%s\n' 'A tracked file is exactly the FZ-1 firmware size (1 MiB).' >&2
      exit 1
    fi
  done < "$sizes"

  # Detection B: the configured value is non-empty, or nothing is configured.
  # A named config file that cannot be read is a refusal: only a present,
  # readable, empty file means "no value".
  configured=
  if [ -n "$tree_env" ]; then
    [ -r "$tree_env" ] || cannot_run_tree
    configured=$(read_setting "$tree_env")
  elif [ -f "$root/.env" ]; then
    [ -r "$root/.env" ] || cannot_run_tree
    configured=$(read_setting "$root/.env")
  fi
  if [ -n "$configured" ]; then
    # The value stays off argv: it is written to a 0600 file and read with
    # -f, so it never appears on a child's command line. -F keeps the path a
    # literal; --text reads binary files. Exit 1 is the only clean status.
    printf '%s\n' "$configured" > "$pattern"
    status=0
    git grep --cached --text -F -q -f "$pattern" || status=$?
    case "$status" in
      0)
        printf '%s\n' 'A tracked file contains the configured firmware path.' >&2
        exit 1
        ;;
      1) ;;
      *) cannot_run_tree ;;
    esac
  fi

  printf '%s\n' 'firmware boundary: tracked tree: pass'
}

package_scan() {
  package_dir=$1
  package_env=$2
  [ -d "$package_dir" ] ||
    { printf '%s\n' "Usage: $0 --package DIR [--env-file FILE]" >&2; exit 2; }

  members=$(mktemp "${TMPDIR:-/tmp}/threedeuce-firmware-boundary-members.XXXXXX")
  report=$(mktemp "${TMPDIR:-/tmp}/threedeuce-firmware-boundary-report.XXXXXX")
  pattern=$(mktemp "${TMPDIR:-/tmp}/threedeuce-firmware-boundary-pattern.XXXXXX")
  trap 'rm -f "$members" "$report" "$pattern"' EXIT HUP INT TERM
  chmod 600 "$pattern"

  # Detection B runs only when a config file is supplied and names a value.
  # A named file that cannot be read is a refusal, not "nothing configured".
  package_value=
  if [ -n "$package_env" ]; then
    [ -r "$package_env" ] || package_cannot_run
    package_value=$(read_setting "$package_env")
  fi
  if [ -n "$package_value" ]; then
    # Off argv: the value goes to a 0600 file read with -f, never to grep -e.
    printf '%s\n' "$package_value" > "$pattern"
  fi

  # Every regular member, recursively and including dotfiles. -print0 keeps a
  # name containing a space or newline as one record for xargs -0.
  find "$package_dir" -type f -print0 > "$members" || package_cannot_run

  # One pass over the members. The helper prints only fixed tokens, never a
  # member path or the configured value.
  # shellcheck disable=SC2016 # the inner script's $1 is expanded by sh -c
  xargs -0 sh -c '
    pattern=$1
    shift
    for member do
      if ! member_size=$(wc -c < "$member"); then
        printf "%s\n" unmeasured
        continue
      fi
      member_size=$(printf "%s" "$member_size" | tr -d " ")
      case "$member_size" in
        "" | *[!0-9]*) printf "%s\n" unmeasured; continue ;;
      esac
      if [ "$member_size" -eq 1048576 ]; then
        printf "%s\n" oversized
        continue
      fi
      if [ -s "$pattern" ]; then
        status=0
        grep -F -q -f "$pattern" "$member" || status=$?
        case "$status" in
          0) printf "%s\n" value ;;
          1) ;;
          *) printf "%s\n" unmeasured ;;
        esac
      fi
    done
  ' sh "$pattern" < "$members" > "$report" || package_cannot_run

  while IFS= read -r verdict; do
    case "$verdict" in
      oversized)
        printf '%s\n' 'A package member is exactly the FZ-1 firmware size (1 MiB).' >&2
        exit 1
        ;;
      value)
        printf '%s\n' 'A package member contains the configured firmware path.' >&2
        exit 1
        ;;
      unmeasured) package_cannot_run ;;
    esac
  done < "$report"

  printf '%s\n' 'firmware boundary: package: pass'
}

control_fail() {
  printf '%s\n' "firmware boundary control failed: $*" >&2
  exit 1
}

controls() {
  controls=$(mktemp -d "${TMPDIR:-/tmp}/threedeuce-firmware-boundary.XXXXXX")
  trap 'rm -rf "$controls"' EXIT HUP INT TERM
  config=$controls/config
  printf '%s\n' 'THREEDEUCE_FZ1_IMAGE=synthetic/firmware-image.bin' > "$config"
  synthetic=synthetic/firmware-image.bin

  commit_planted() {
    git -C "$1" -c user.name=control -c user.email=control@invalid \
      -c core.hooksPath=/dev/null commit -qm planted
  }

  # (a) A clean throwaway repository passes in both directions.
  clean_repo=$controls/clean
  git init -q "$clean_repo"
  printf '%s\n' 'authored notes' > "$clean_repo/notes.txt"
  git -C "$clean_repo" add -A
  commit_planted "$clean_repo"
  if ! (cd "$clean_repo" &&
      "$gate" --tree --env-file "$config") > "$controls/clean.out" 2>&1; then
    control_fail "the clean repository was refused"
  fi
  grep -Fqx 'firmware boundary: tracked tree: pass' "$controls/clean.out" ||
    control_fail "the clean repository lost the pass line"

  # (b) A tracked file of exactly 1 MiB is refused with the fixed sentence.
  head -c 1048576 /dev/zero > "$clean_repo/planted.bin"
  git -C "$clean_repo" add -A
  commit_planted "$clean_repo"
  if (cd "$clean_repo" &&
      "$gate" --tree --env-file "$config") > "$controls/size.out" 2>&1; then
    control_fail "the planted firmware-sized file was accepted"
  fi
  grep -Fqx 'A tracked file is exactly the FZ-1 firmware size (1 MiB).' \
    "$controls/size.out" ||
    control_fail "the planted firmware-sized file was refused with the wrong sentence"

  # (c) A tracked copy of the configured value is refused without echoing it.
  value_repo=$controls/value
  git init -q "$value_repo"
  printf 'notes %s\n' "$synthetic" > "$value_repo/notes.txt"
  git -C "$value_repo" add -A
  commit_planted "$value_repo"
  if (cd "$value_repo" &&
      "$gate" --tree --env-file "$config") > "$controls/value.out" 2>&1; then
    control_fail "the planted configured value was accepted"
  fi
  grep -Fqx 'A tracked file contains the configured firmware path.' \
    "$controls/value.out" ||
    control_fail "the planted configured value was refused with the wrong sentence"
  if grep -Fq "$synthetic" "$controls/value.out"; then
    control_fail "the refusal disclosed the configured value"
  fi

  # (d) The package scan passes a clean directory and refuses a 1 MiB member.
  clean_package=$controls/package
  mkdir -p "$clean_package"
  printf '%s\n' 'one' > "$clean_package/one.txt"
  printf '%s\n' 'two' > "$clean_package/two.txt"
  if ! "$gate" --package "$clean_package" --env-file "$config" \
      > "$controls/package-clean.out" 2>&1; then
    control_fail "the clean package was refused"
  fi
  grep -Fqx 'firmware boundary: package: pass' "$controls/package-clean.out" ||
    control_fail "the clean package lost the pass line"
  head -c 1048576 /dev/zero > "$clean_package/big.bin"
  if "$gate" --package "$clean_package" --env-file "$config" \
      > "$controls/package-size.out" 2>&1; then
    control_fail "the planted package firmware-sized member was accepted"
  fi
  grep -Fqx 'A package member is exactly the FZ-1 firmware size (1 MiB).' \
    "$controls/package-size.out" ||
    control_fail "the planted package member was refused with the wrong sentence"

  # (e) A scan that cannot resolve a repository is a refusal, not a pass.
  # TMPDIR can itself sit inside a checkout, where the scan would find that
  # repository and could fail for the wrong reason. Build the scan directory
  # outside any repository and assert that before trusting the result; if none
  # is available, skip with a named reason rather than misreading it.
  outside_repo=$(mktemp -d "${TMPDIR:-/tmp}/threedeuce-firmware-boundary-outside.XXXXXX")
  if (cd "$outside_repo" &&
      git rev-parse --show-toplevel > /dev/null 2>&1); then
    rm -rf "$outside_repo"
    outside_repo=$(mktemp -d /tmp/threedeuce-firmware-boundary-outside.XXXXXX)
  fi
  if (cd "$outside_repo" &&
      git rev-parse --show-toplevel > /dev/null 2>&1); then
    rm -rf "$outside_repo"
    printf '%s\n' \
      'firmware boundary control: outside-repository scan skipped; no repository-free temporary directory' >&2
  else
    if (cd "$outside_repo" &&
        "$gate" --tree --env-file "$config") > "$controls/norepo.out" 2>&1; then
      control_fail "the tree scan passed outside a repository"
    fi
    grep -Fqx 'The tracked-tree search could not run.' "$controls/norepo.out" ||
      control_fail "the tree scan outside a repository was refused with the wrong sentence"
    rm -rf "$outside_repo"
  fi

  # (f) A 1 MiB blob in the index but absent from disk is still refused:
  # Detection A measures the tracked object, not the working-tree copy.
  rm -f "$clean_repo/planted.bin"
  if (cd "$clean_repo" &&
      "$gate" --tree --env-file "$config") > "$controls/absent.out" 2>&1; then
    control_fail "a tracked firmware-sized blob removed from disk was accepted"
  fi
  grep -Fqx 'A tracked file is exactly the FZ-1 firmware size (1 MiB).' \
    "$controls/absent.out" ||
    control_fail "the tracked-but-absent blob was refused with the wrong sentence"

  # (g) Hidden and nested package members are scanned too.
  hidden_package=$controls/package-hidden
  mkdir -p "$hidden_package/sub"
  head -c 1048576 /dev/zero > "$hidden_package/.hidden.bin"
  if "$gate" --package "$hidden_package" --env-file "$config" \
      > "$controls/package-hidden.out" 2>&1; then
    control_fail "a hidden firmware-sized package member was accepted"
  fi
  grep -Fqx 'A package member is exactly the FZ-1 firmware size (1 MiB).' \
    "$controls/package-hidden.out" ||
    control_fail "the hidden package member was refused with the wrong sentence"
  rm -f "$hidden_package/.hidden.bin"
  head -c 1048576 /dev/zero > "$hidden_package/sub/nested.bin"
  if "$gate" --package "$hidden_package" --env-file "$config" \
      > "$controls/package-nested.out" 2>&1; then
    control_fail "a nested firmware-sized package member was accepted"
  fi
  grep -Fqx 'A package member is exactly the FZ-1 firmware size (1 MiB).' \
    "$controls/package-nested.out" ||
    control_fail "the nested package member was refused with the wrong sentence"

  printf '%s\n' 'firmware boundary: controls: pass'
}

case "${1:-}" in
  --tree)
    case "$#" in
      1) tree_scan "" ;;
      3) [ "$2" = --env-file ] || usage; tree_scan "$3" ;;
      *) usage ;;
    esac
    ;;
  --package)
    case "$#" in
      2) package_scan "$2" "" ;;
      4) [ "$3" = --env-file ] || usage; package_scan "$2" "$4" ;;
      *) usage ;;
    esac
    ;;
  --controls)
    [ "$#" -eq 1 ] || usage
    controls
    ;;
  *) usage ;;
esac
