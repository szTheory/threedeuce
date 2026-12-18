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
  list=$(mktemp "${TMPDIR:-/tmp}/threedeuce-firmware-boundary-list.XXXXXX")
  lines=$(mktemp "${TMPDIR:-/tmp}/threedeuce-firmware-boundary-lines.XXXXXX")
  trap 'rm -f "$list" "$lines"' EXIT HUP INT TERM
  root=$(git rev-parse --show-toplevel 2>/dev/null) || cannot_run_tree
  cd "$root"

  # Detection A: the index is the tracked contract; an ignored file is
  # invisible here by construction.
  git ls-files -z > "$list" || cannot_run_tree
  tr '\0' '\n' < "$list" > "$lines"
  while IFS= read -r tracked; do
    [ -f "$tracked" ] || continue
    tracked_size=$(wc -c < "$tracked" | tr -d ' ')
    if [ "$tracked_size" -eq 1048576 ]; then
      printf '%s\n' 'A tracked file is exactly the FZ-1 firmware size (1 MiB).' >&2
      exit 1
    fi
  done < "$lines"

  # Detection B: the configured value is non-empty, or nothing is configured.
  if [ -n "$tree_env" ]; then
    configured=$(read_setting "$tree_env")
  elif [ -f "$root/.env" ]; then
    configured=$(read_setting "$root/.env")
  else
    configured=
  fi
  if [ -n "$configured" ]; then
    # -F keeps the path a literal; -e keeps a leading dash a value; --text
    # reads binary files. Exit 1 is the only clean status.
    status=0
    git grep --cached --text -F -q -e "$configured" || status=$?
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

  # Detection A: the extracted member size, portable across hosts.
  for member_path in "$package_dir"/*; do
    [ -f "$member_path" ] || continue
    member_size=$(wc -c < "$member_path" | tr -d ' ')
    if [ "$member_size" -eq 1048576 ]; then
      printf '%s\n' 'A package member is exactly the FZ-1 firmware size (1 MiB).' >&2
      exit 1
    fi
  done

  # Detection B runs only when a config file is supplied and names a value;
  # the container has no .env and never receives the owner's value.
  if [ -n "$package_env" ]; then
    package_value=$(read_setting "$package_env")
    if [ -n "$package_value" ]; then
      for member_path in "$package_dir"/*; do
        [ -f "$member_path" ] || continue
        status=0
        grep -F -q -e "$package_value" "$member_path" || status=$?
        case "$status" in
          0)
            printf '%s\n' 'A package member contains the configured firmware path.' >&2
            exit 1
            ;;
          1) ;;
          *)
            printf '%s\n' 'The package search could not run.' >&2
            exit 1
            ;;
        esac
      done
    fi
  fi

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
  if (cd "$controls" &&
      "$gate" --tree --env-file "$config") > "$controls/norepo.out" 2>&1; then
    control_fail "the tree scan passed outside a repository"
  fi
  grep -Fqx 'The tracked-tree search could not run.' "$controls/norepo.out" ||
    control_fail "the tree scan outside a repository was refused with the wrong sentence"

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
