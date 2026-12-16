#!/bin/sh
set -eu
cd "$(git rev-parse --show-toplevel)"

mode=${1:-full}
if [ "$#" -gt 1 ]; then
  echo "usage: tools/check.sh [--boot-quick|--boot-trace-check]" >&2
  exit 2
fi
task_dir=$(mktemp -d "${TMPDIR:-/tmp}/threedeuce-boot-check.XXXXXX")
trap 'rm -rf "$task_dir"' EXIT HUP INT TERM
cc=${CC:-clang}
analyzer=${CLANG:-clang}
strict_flags="-std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Wstrict-prototypes -Werror"

compile_witness() {
  # Intentional word splitting supplies the compiler flag list.
  # shellcheck disable=SC2086
  "$cc" $strict_flags -O2 src/machine.c tests/boot_witness.c \
    -o "$task_dir/boot_witness"
}

compile_trace() {
  # Intentional word splitting supplies the compiler flag list.
  # shellcheck disable=SC2086
  "$cc" $strict_flags -O2 src/machine.c tools/trace-firmware.c \
    -o "$task_dir/trace-firmware"
}

trace_smoke() {
  compile_witness
  compile_trace
  "$task_dir/boot_witness" --write-fixture "$task_dir/authored.bin"
  "$task_dir/boot_witness" --write-short "$task_dir/short.bin"

  positive_output=$("$task_dir/trace-firmware" "$task_dir/authored.bin")
  printf '%s\n' "$positive_output" | grep -Fqx 'admission ok'
  printf '%s\n' "$positive_output" | grep -Fqx \
    'first-fetch tick=0 address=00000000 bus=ok'
  printf '%s\n' "$positive_output" | grep -Fqx \
    'permanent-rom-fetch tick=1 address=03000010'
  printf '%s\n' "$positive_output" | grep -Fqx \
    'low-remap tick=2 instruction=03000014 address=00000000'
  printf '%s\n' "$positive_output" | grep -Fqx \
    'first-stop reason=unsupported stage=decode tick=8 address=00000104'
  case "$positive_output" in
    *"$task_dir"*) echo "trace disclosed a host path" >&2; exit 1 ;;
  esac

  if negative_output=$("$task_dir/trace-firmware" "$task_dir/short.bin"); then
    echo "short trace input unexpectedly admitted" >&2
    exit 1
  fi
  [ "$negative_output" = 'admission invalid' ]
  if absent_output=$("$task_dir/trace-firmware"); then
    [ "$absent_output" = 'admission absent' ]
  else
    echo "absent trace input returned failure" >&2
    exit 1
  fi
  if open_output=$("$task_dir/trace-firmware" "$task_dir/missing.bin"); then
    echo "missing trace path unexpectedly opened" >&2
    exit 1
  fi
  [ "$open_output" = 'host-open-failed' ]
  echo "boot trace smoke: pass"
}

case "$mode" in
  --boot-quick)
    compile_witness
    "$task_dir/boot_witness"
    ;;
  --boot-trace-check)
    trace_smoke
    ;;
  full)
    start_time=$(date +%s)
    tools/check-public-tree.sh --index
    tools/check-public-tree.sh --history HEAD
    compile_witness
    compile_trace
    "$task_dir/boot_witness"

    # The sanitizer build repeats the same finite, guest-budgeted source-only
    # cases with fail-fast AddressSanitizer and UndefinedBehaviorSanitizer.
    # Intentional word splitting supplies the compiler flag list.
    # shellcheck disable=SC2086
    "$cc" $strict_flags -O1 -g -fno-omit-frame-pointer \
      -fsanitize=address,undefined src/machine.c tests/boot_witness.c \
      -o "$task_dir/boot_witness-sanitized"
    ASAN_OPTIONS=halt_on_error=1 \
      UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
      "$task_dir/boot_witness-sanitized"

    # Static analysis runs on the core and both host-side consumers. Analyzer
    # reports are confined to the task-owned temporary directory.
    for source in src/machine.c tests/boot_witness.c tools/trace-firmware.c; do
      report="$task_dir/$(basename "$source").plist"
      # Intentional word splitting supplies the compiler flag list.
      # shellcheck disable=SC2086
      "$analyzer" --analyze $strict_flags -Xanalyzer -analyzer-output=text \
        -o "$report" "$source"
    done
    trace_smoke
    end_time=$(date +%s)
    echo "canonical gate: pass"
    echo "gate-time-seconds=$((end_time - start_time))"
    ;;
  *)
    echo "usage: tools/check.sh [--boot-quick|--boot-trace-check]" >&2
    exit 2
    ;;
esac
