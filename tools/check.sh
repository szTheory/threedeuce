#!/bin/sh
set -eu
cd "$(git rev-parse --show-toplevel)"

mode=${1:-full}
if [ "$#" -gt 2 ]; then
  echo "usage: tools/check.sh [--boot-quick|--boot-trace-check|--play-quick|--sector-quick|--write-play-fixture OUTPUT|--write-sector-fixture OUTPUT]" >&2
  exit 2
fi
case "$mode" in
  --write-play-fixture|--write-sector-fixture)
    if [ "$#" -ne 2 ]; then
      echo "fixture export requires one output path" >&2
      exit 2
    fi
    ;;
  *)
    if [ "$#" -gt 1 ]; then
      echo "this check mode does not accept an output path" >&2
      exit 2
    fi
    ;;
esac
task_dir=$(mktemp -d "${TMPDIR:-/tmp}/threedeuce-device-check.XXXXXX")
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

compile_play() {
  # Intentional word splitting supplies the compiler flag list.
  # shellcheck disable=SC2086
  "$cc" $strict_flags -O2 src/machine.c tests/play_witness.c \
    -o "$task_dir/play_witness"
}

compile_sector() {
  # Intentional word splitting supplies the compiler flag list.
  # shellcheck disable=SC2086
  "$cc" $strict_flags -O2 src/machine.c tests/sector_witness.c \
    -o "$task_dir/sector_witness"
}

compile_libretro_sources() {
  "$cc" $strict_flags -fsyntax-only src/libretro_preview.c
  "$cc" $strict_flags -fsyntax-only tests/libretro_preview_abi.c
}

analyze_libretro_source() {
  source=$1
  report="$task_dir/$(basename "$source").libretro.plist"
  diagnostics="$task_dir/$(basename "$source").libretro.diagnostics"
  # Intentional word splitting supplies the fixed compiler flag list.
  # shellcheck disable=SC2086
  "$analyzer" --analyze $strict_flags -Xanalyzer -analyzer-output=text \
    -o "$report" "$source" 2>"$diagnostics"
  if grep -Eq '(^|[[:space:]])(warning|error):' "$diagnostics"; then
    cat "$diagnostics" >&2
    echo "static analysis reported diagnostics for $source" >&2
    exit 1
  fi
}

trace_smoke() {
  compile_witness
  compile_trace
  "$task_dir/boot_witness" --write-fixture "$task_dir/authored.bin"
  "$task_dir/boot_witness" --write-short "$task_dir/short.bin"
  "$task_dir/boot_witness" --write-remap-fault "$task_dir/remap-fault.bin"
  "$task_dir/boot_witness" --write-loop "$task_dir/loop.bin"
  "$task_dir/boot_witness" --write-full-rom "$task_dir/full-rom.bin"
  "$task_dir/boot_witness" --write-config-remap "$task_dir/config-remap.bin"
  "$task_dir/boot_witness" --write-config-stop "$task_dir/config-stop.bin"
  "$task_dir/boot_witness" --write-dram-entry "$task_dir/dram-entry.bin"
  "$task_dir/boot_witness" --write-dram-stay "$task_dir/dram-stay.bin"
  "$task_dir/boot_witness" --write-sizing-entry "$task_dir/sizing-entry.bin"
  "$task_dir/boot_witness" --write-sizing-wrong "$task_dir/sizing-wrong.bin"
  "$task_dir/boot_witness" --write-vram-entry "$task_dir/vram-entry.bin"

  positive_output=$("$task_dir/trace-firmware" "$task_dir/authored.bin")
  repeat_output=$("$task_dir/trace-firmware" "$task_dir/authored.bin")
  printf '%s\n' "$positive_output" > "$task_dir/positive.out"
  printf '%s\n' "$repeat_output" > "$task_dir/repeat.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'first-stop reason=fetch-unmapped stage=fetch tick=786375 address=00300000' \
    'guest-work attempted=786376' > "$task_dir/positive.expected"
  cmp "$task_dir/positive.expected" "$task_dir/positive.out"
  cmp "$task_dir/positive.expected" "$task_dir/repeat.out"
  case "$positive_output" in
    *"$task_dir"*) echo "trace disclosed a host path" >&2; exit 1 ;;
  esac

  "$task_dir/trace-firmware" "$task_dir/full-rom.bin" > "$task_dir/full-rom.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=3 address=030ffff4' \
    'low-remap tick=4 instruction=030ffff8 address=00000000' \
    'post-remap-fetch tick=5 address=030ffffc' \
    'first-stop reason=fetch-unmapped stage=fetch tick=6 address=03100000' \
    'guest-work attempted=7' > "$task_dir/full-rom.expected"
  cmp "$task_dir/full-rom.expected" "$task_dir/full-rom.out"
  printf '\000' >> "$task_dir/full-rom.bin"
  if oversized_output=$("$task_dir/trace-firmware" "$task_dir/full-rom.bin"); then
    echo "oversized trace input unexpectedly admitted" >&2
    exit 1
  fi
  [ "$oversized_output" = 'admission invalid' ]

  remap_fault_output=$("$task_dir/trace-firmware" "$task_dir/remap-fault.bin")
  printf '%s\n' "$remap_fault_output" > "$task_dir/remap-fault.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=0307fff8' \
    'low-remap tick=2 instruction=0307fffc address=00000000' \
    'first-stop reason=fetch-unmapped stage=fetch tick=3 address=03080000' \
    'guest-work attempted=4' > "$task_dir/remap-fault.expected"
  cmp "$task_dir/remap-fault.expected" "$task_dir/remap-fault.out"

  loop_output=$("$task_dir/trace-firmware" "$task_dir/loop.bin")
  printf '%s\n' "$loop_output" > "$task_dir/loop.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'first-stop reason=budget stage=budget tick=1000000 address=03000018' \
    'guest-work attempted=1000000' > "$task_dir/loop.expected"
  cmp "$task_dir/loop.expected" "$task_dir/loop.out"

  "$task_dir/trace-firmware" "$task_dir/config-remap.bin" > "$task_dir/config-remap.out"
  "$task_dir/trace-firmware" "$task_dir/config-remap.bin" > "$task_dir/config-remap-repeat.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=13 instruction=03000040 address=00000000' \
    'post-remap-fetch tick=14 address=03000044' \
    'first-stop reason=unsupported stage=decode tick=15 address=03000048' \
    'guest-work attempted=16' > "$task_dir/config-remap.expected"
  cmp "$task_dir/config-remap.expected" "$task_dir/config-remap.out"
  cmp "$task_dir/config-remap.expected" "$task_dir/config-remap-repeat.out"

  "$task_dir/trace-firmware" "$task_dir/config-stop.bin" > "$task_dir/config-stop.out"
  "$task_dir/trace-firmware" "$task_dir/config-stop.bin" > "$task_dir/config-stop-repeat.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'data-fault address=03300008' \
    'first-stop reason=data-unmapped stage=data-write tick=9 address=03000030' \
    'guest-work attempted=10' > "$task_dir/config-stop.expected"
  cmp "$task_dir/config-stop.expected" "$task_dir/config-stop.out"
  cmp "$task_dir/config-stop.expected" "$task_dir/config-stop-repeat.out"

  "$task_dir/trace-firmware" "$task_dir/dram-entry.bin" > "$task_dir/dram-entry.out"
  "$task_dir/trace-firmware" "$task_dir/dram-entry.bin" > "$task_dir/dram-entry-repeat.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'dram-entry tick=8 address=00000000' \
    'memory-config msysbits=00000029' \
    'data-fault address=03300008' \
    'first-stop reason=data-unmapped stage=data-write tick=10 address=00000008' \
    'guest-work attempted=11' > "$task_dir/dram-entry.expected"
  cmp "$task_dir/dram-entry.expected" "$task_dir/dram-entry.out"
  cmp "$task_dir/dram-entry.expected" "$task_dir/dram-entry-repeat.out"

  "$task_dir/trace-firmware" "$task_dir/dram-stay.bin" > "$task_dir/dram-stay.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'first-stop reason=unsupported stage=decode tick=8 address=03000030' \
    'guest-work attempted=9' > "$task_dir/dram-stay.expected"
  cmp "$task_dir/dram-stay.expected" "$task_dir/dram-stay.out"

  "$task_dir/trace-firmware" "$task_dir/sizing-entry.bin" > "$task_dir/sizing-entry.out"
  "$task_dir/trace-firmware" "$task_dir/sizing-entry.bin" > "$task_dir/sizing-entry-repeat.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=5 instruction=03000020 address=00000000' \
    'post-remap-fetch tick=6 address=03000024' \
    'dram-entry tick=308 address=00000000' \
    'memory-config msysbits=00000029' \
    'data-fault address=03300008' \
    'first-stop reason=data-unmapped stage=data-write tick=310 address=00000008' \
    'guest-work attempted=311' > "$task_dir/sizing-entry.expected"
  cmp "$task_dir/sizing-entry.expected" "$task_dir/sizing-entry.out"
  cmp "$task_dir/sizing-entry.expected" "$task_dir/sizing-entry-repeat.out"

  # A wrong size still reaches DRAM; only the configuration line tells it apart.
  "$task_dir/trace-firmware" "$task_dir/sizing-wrong.bin" > "$task_dir/sizing-wrong.out"
  grep -q '^dram-entry ' "$task_dir/sizing-wrong.out"
  grep -qx 'memory-config msysbits=00000049' "$task_dir/sizing-wrong.out"

  # Address zero is VRAM here, so a fetch from it is not a DRAM entry.
  "$task_dir/trace-firmware" "$task_dir/vram-entry.bin" > "$task_dir/vram-entry.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=5 instruction=03000020 address=00000000' \
    'post-remap-fetch tick=6 address=03000024' \
    'first-stop reason=unsupported stage=decode tick=9 address=00000000' \
    'guest-work attempted=10' > "$task_dir/vram-entry.expected"
  cmp "$task_dir/vram-entry.expected" "$task_dir/vram-entry.out"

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
  --play-quick)
    compile_play
    "$task_dir/play_witness"
    ;;
  --sector-quick)
    compile_sector
    "$task_dir/sector_witness"
    ;;
  --write-play-fixture)
    if [ "$#" -ne 2 ]; then
      echo "usage: tools/check.sh --write-play-fixture OUTPUT" >&2
      exit 2
    fi
    compile_play
    "$task_dir/play_witness" --write-fixture "$2"
    ;;
  --write-sector-fixture)
    if [ "$#" -ne 2 ]; then
      echo "usage: tools/check.sh --write-sector-fixture OUTPUT" >&2
      exit 2
    fi
    compile_sector
    "$task_dir/sector_witness" --write-fixture "$2"
    ;;
  full)
    start_time=$(date +%s)
    tools/check-public-tree.sh --index
    tools/check-public-tree.sh --history HEAD
    compile_witness
    compile_trace
    compile_play
    compile_sector
    compile_libretro_sources
    "$task_dir/boot_witness"
    "$task_dir/play_witness"
    "$task_dir/sector_witness"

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

    # Device witnesses repeat the same independent guest fixtures under both
    # sanitizers, including rejected transfers and malformed device programs.
    # Intentional word splitting supplies the compiler flag list.
    # shellcheck disable=SC2086
    "$cc" $strict_flags -O1 -g -fno-omit-frame-pointer \
      -fsanitize=address,undefined src/machine.c tests/play_witness.c \
      -o "$task_dir/play_witness-sanitized"
    ASAN_OPTIONS=halt_on_error=1 \
      UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
      "$task_dir/play_witness-sanitized"
    # shellcheck disable=SC2086
    "$cc" $strict_flags -O1 -g -fno-omit-frame-pointer \
      -fsanitize=address,undefined src/machine.c tests/sector_witness.c \
      -o "$task_dir/sector_witness-sanitized"
    ASAN_OPTIONS=halt_on_error=1 \
      UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
      "$task_dir/sector_witness-sanitized"

    # Static analysis runs on the core and all host-side consumers. Analyzer
    # reports are confined to the task-owned temporary directory.
    for source in src/machine.c tests/boot_witness.c tests/play_witness.c \
      tests/sector_witness.c tools/trace-firmware.c; do
      report="$task_dir/$(basename "$source").plist"
      # Intentional word splitting supplies the compiler flag list.
      # shellcheck disable=SC2086
      "$analyzer" --analyze $strict_flags -Xanalyzer -analyzer-output=text \
        -o "$report" "$source"
    done
    analyze_libretro_source src/libretro_preview.c
    analyze_libretro_source tests/libretro_preview_abi.c
    trace_smoke
    if [ "$(uname -s)" = Linux ] && [ "$(uname -m)" = x86_64 ]; then
      tools/check-libretro-preview.sh --abi-only
    fi
    end_time=$(date +%s)
    echo "canonical gate: pass"
    echo "gate-time-seconds=$((end_time - start_time))"
    ;;
  *)
    echo "usage: tools/check.sh [--boot-quick|--boot-trace-check|--play-quick|--sector-quick|--write-play-fixture OUTPUT|--write-sector-fixture OUTPUT]" >&2
    exit 2
    ;;
esac
