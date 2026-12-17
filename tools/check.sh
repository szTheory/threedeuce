#!/bin/sh
set -eu
cd "$(git rev-parse --show-toplevel)"

mode=${1:-full}
if [ "$#" -gt 2 ]; then
  echo "usage: tools/check.sh [--platform|--rtf|--boot-quick|--boot-trace-check|--play-quick|--sector-quick|--write-play-fixture OUTPUT|--write-sector-fixture OUTPUT]" >&2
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

# clang --analyze exits 0 when it reports findings, even with -Werror, so the
# diagnostics decide.
analyze_source() {
  source=$1
  report="$task_dir/$(basename "$source").plist"
  diagnostics="$task_dir/$(basename "$source").diagnostics"
  status=0
  # Intentional word splitting supplies the fixed compiler flag list.
  # shellcheck disable=SC2086
  "$analyzer" --analyze $strict_flags -Xanalyzer -analyzer-output=text \
    -o "$report" "$source" 2>"$diagnostics" || status=$?
  if [ "$status" -ne 0 ] ||
    grep -Eq '(^|[[:space:]])(warning|error):' "$diagnostics"; then
    cat "$diagnostics" >&2
    echo "static analysis reported diagnostics for $source" >&2
    exit 1
  fi
}

# Every checker gets a planted failure, so a checker that stops looking fails.
checker_controls() {
  printf '%s\n' 'int planted(void);' \
    'int planted(void) { int *p = 0; return *p; }' > "$task_dir/planted.c"
  if (analyze_source "$task_dir/planted.c") > "$task_dir/planted.log" 2>&1 ||
    ! grep -q 'null pointer' "$task_dir/planted.log"; then
    echo "static analysis passed a planted finding" >&2
    exit 1
  fi
  env_repo="$task_dir/planted-env"
  mkdir -p "$env_repo/tools"
  cp tools/with-env.sh "$env_repo/tools/"
  # The planted command substitution must stay literal text.
  printf '%s\n' 'THREEDEUCE_CONTROL=$(exit 9)' 'THREEDEUCE_KEPT=file' \
    'THREEDEUCE_KEPT=file-again' 'THREEDEUCE_LAST=' 'THREEDEUCE_LAST=last' \
    'OTHER_CONTROL=leaked' > "$env_repo/.env"
  printf 'THREEDEUCE_CRLF="crlf"\r\n' >> "$env_repo/.env"
  # Single quotes, a name that is not an identifier and no final newline.
  printf '%s\n%s' 'THREEDEUCE_BAD NAME=x' "THREEDEUCE_END='a b'" \
    >> "$env_repo/.env"
  # shellcheck disable=SC2016
  if ! env -u THREEDEUCE_CONTROL -u THREEDEUCE_LAST -u THREEDEUCE_CRLF \
    -u THREEDEUCE_END -u OTHER_CONTROL THREEDEUCE_KEPT=shell \
    "$env_repo/tools/with-env.sh" sh -c \
    '[ "$THREEDEUCE_CONTROL" = "\$(exit 9)" ] && [ "$THREEDEUCE_KEPT" = shell ] &&
     [ "$THREEDEUCE_LAST" = last ] && [ "$THREEDEUCE_CRLF" = crlf ] &&
     [ "$THREEDEUCE_END" = "a b" ] && [ -z "${OTHER_CONTROL+set}" ]'; then
    echo ".env loader control failed" >&2
    exit 1
  fi
  checker=$(pwd)/tools/check-public-tree.sh
  for planted in private-path env-file home-path trace-line trace-quoted; do
    repo="$task_dir/planted-$planted"
    git init -q "$repo"
    case "$planted" in
      private-path)
        expected='reserved private path'
        mkdir "$repo/.planning" && echo x > "$repo/.planning/x"
        ;;
      env-file)
        expected='reserved private path'
        echo x > "$repo/.env"
        ;;
      home-path)
        expected='home directory path'
        printf '/%s/someone/project\n' Users > "$repo/notes"
        ;;
      trace-line)
        expected='private firmware trace line'
        printf '%s value=%s\n' private-value 00000000 > "$repo/notes"
        ;;
      trace-quoted)
        expected='private firmware trace line'
        printf '  > %s value=%s\n' private-value 00000000 > "$repo/notes"
        ;;
    esac
    commit_planted "$repo"
    for form in --index '--history HEAD'; do
      expect_refusal "$repo" "$form" "$expected" "$planted"
    done
  done

  # A removed line is gone from the index and still public in history.
  repo="$task_dir/planted-trace-history"
  git init -q "$repo"
  printf '%s value=%s\n' private-value 00000000 > "$repo/notes"
  commit_planted "$repo"
  echo removed > "$repo/notes"
  commit_planted "$repo"
  if ! (cd "$repo" && "$checker" --index); then
    echo "public tree check rejected a removed trace line in the index" >&2
    exit 1
  fi
  expect_refusal "$repo" '--history HEAD' 'private firmware trace line' \
    trace-history

  # Positive control: prose about the records and an authored record pass.
  repo="$task_dir/prose"
  git init -q "$repo"
  {
    echo 'A private-value line gives the refused word.'
    echo 'private-value gives the refused word or byte.'
    # The backquotes are literal prose.
    # shellcheck disable=SC2016
    echo 'Lines that start with `private-` stay in the private output.'
    printf 'authored %s value=%s\n' private-value 00000000
  } > "$repo/notes"
  commit_planted "$repo"
  if ! (cd "$repo" && "$checker" --index && "$checker" --history HEAD); then
    echo "public tree check rejected prose about trace records" >&2
    exit 1
  fi
}

commit_planted() {
  git -C "$1" add -f -A
  git -C "$1" -c user.name=control -c user.email=control@invalid \
    -c core.hooksPath=/dev/null commit -qm planted
}

# expect_refusal REPOSITORY FORM MESSAGE NAME
expect_refusal() {
  # Intentional word splitting separates the option from its revision.
  # shellcheck disable=SC2086
  if (cd "$1" && "$checker" $2) 2> "$task_dir/planted.log" ||
    ! grep -q "$3" "$task_dir/planted.log"; then
    echo "public tree check missed a planted $4 ($2)" >&2
    exit 1
  fi
}

# check_transcript EXPECTED ACTUAL. Transcripts are public, so their private
# records carry an authored prefix that tracer output never has.
check_transcript() {
  sed 's/^private-/authored private-/' "$2" | cmp "$1" -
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
  "$task_dir/boot_witness" --write-fault-read "$task_dir/fault-read.bin"
  "$task_dir/boot_witness" --write-fault-byte "$task_dir/fault-byte.bin"
  "$task_dir/boot_witness" --write-fault-block "$task_dir/fault-block.bin"
  for variant in entry other bypass vram rom twice calls skip skip-first \
    skip-second stale return modes c-skip c-loop c-away c-bounds create \
    create-skip create-loop operator operator-svc operator-skip \
    operator-early operator-twice swi; do
    "$task_dir/boot_witness" "--write-kernel-$variant" \
      "$task_dir/kernel-$variant.bin"
  done

  # This fixture runs on through zeroed DRAM, one word per tick from 0x100 at
  # tick 7, so it also passes the image start and the header exit.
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
    'kernel-image tick=16327 address=00010000 mode=13' \
    'kernel-entry tick=16331 address=00010010 mode=13' \
    'kernel-c-entry tick=17937 address=00011928 mode=13' \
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
    'first-stop reason=budget stage=budget tick=10000000 address=03000018' \
    'guest-work attempted=10000000' > "$task_dir/loop.expected"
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
  check_transcript tests/transcripts/config-stop.txt "$task_dir/config-stop.out"
  check_transcript tests/transcripts/config-stop.txt \
    "$task_dir/config-stop-repeat.out"

  # One changed hex digit must fail the comparison.
  sed 's/value=00000052$/value=00000053/' tests/transcripts/config-stop.txt \
    > "$task_dir/altered.txt"
  if check_transcript "$task_dir/altered.txt" "$task_dir/config-stop.out" \
    > /dev/null; then
    echo "transcript control: an altered transcript passed" >&2
    exit 1
  fi
  echo "transcript control: pass"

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
    'data-fault address=03300008 access=write width=word' \
    'private-value value=0000005a' \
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
    'data-fault address=03300008 access=write width=word' \
    'private-value value=0000005a' \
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

  # Kernel milestones. The poll's load runs as tick 14 + 5n, so its first line
  # of 10 or more is tick 7934 and the jump to the header is tick 7953.
  "$task_dir/trace-firmware" "$task_dir/kernel-entry.bin" > "$task_dir/kernel-entry.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7954 address=00010000 mode=13' \
    'kernel-entry tick=7958 address=00010100 mode=13' \
    'first-stop reason=unsupported stage=decode tick=7958 address=00010100' \
    'guest-work attempted=7959' > "$task_dir/kernel-entry.expected"
  cmp "$task_dir/kernel-entry.expected" "$task_dir/kernel-entry.out"
  "$task_dir/trace-firmware" "$task_dir/kernel-entry.bin" > "$task_dir/kernel-entry-repeat.out"
  cmp "$task_dir/kernel-entry.out" "$task_dir/kernel-entry-repeat.out"

  # The entry is the address observed, not a fixed one.
  "$task_dir/trace-firmware" "$task_dir/kernel-other.bin" > "$task_dir/kernel-other.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7954 address=00010000 mode=13' \
    'kernel-entry tick=7958 address=00010120 mode=13' \
    'first-stop reason=unsupported stage=decode tick=7958 address=00010120' \
    'guest-work attempted=7959' > "$task_dir/kernel-other.expected"
  cmp "$task_dir/kernel-other.expected" "$task_dir/kernel-other.out"

  # Entering at the header exit skips the image start: no kernel line.
  "$task_dir/trace-firmware" "$task_dir/kernel-bypass.bin" > "$task_dir/kernel-bypass.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'first-stop reason=unsupported stage=decode tick=7955 address=00010100' \
    'guest-work attempted=7956' > "$task_dir/kernel-bypass.expected"
  cmp "$task_dir/kernel-bypass.expected" "$task_dir/kernel-bypass.out"

  # A fetch outside DRAM is neither the image nor the entry.
  "$task_dir/trace-firmware" "$task_dir/kernel-vram.bin" > "$task_dir/kernel-vram.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7954 address=00010000 mode=13' \
    'first-stop reason=unsupported stage=decode tick=7958 address=00200000' \
    'guest-work attempted=7959' > "$task_dir/kernel-vram.expected"
  cmp "$task_dir/kernel-vram.expected" "$task_dir/kernel-vram.out"
  "$task_dir/trace-firmware" "$task_dir/kernel-rom.bin" > "$task_dir/kernel-rom.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'first-stop reason=unsupported stage=decode tick=7958 address=00010100' \
    'guest-work attempted=7959' > "$task_dir/kernel-rom.expected"
  cmp "$task_dir/kernel-rom.expected" "$task_dir/kernel-rom.out"

  # Only the very next fetch can be the entry: a detour through VRAM that
  # comes back to DRAM reports none.
  "$task_dir/trace-firmware" "$task_dir/kernel-return.bin" > "$task_dir/kernel-return.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7961 address=00010000 mode=13' \
    'first-stop reason=unsupported stage=decode tick=7966 address=00010100' \
    'guest-work attempted=7967' > "$task_dir/kernel-return.expected"
  cmp "$task_dir/kernel-return.expected" "$task_dir/kernel-return.out"

  # A header entered again and again reports once. Five instructions per pass
  # from tick 7954 leave the next fetch at 0x00010004 when the cap is reached.
  "$task_dir/trace-firmware" "$task_dir/kernel-twice.bin" > "$task_dir/kernel-twice.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7954 address=00010000 mode=13' \
    'kernel-entry tick=7958 address=00010100 mode=13' \
    'first-stop reason=budget stage=budget tick=10000000 address=00010004' \
    'guest-work attempted=10000000' > "$task_dir/kernel-twice.expected"
  cmp "$task_dir/kernel-twice.expected" "$task_dir/kernel-twice.out"

  # The header may call out between its words: progress survives the fetches
  # in between. Each control below leaves out part of the header.
  "$task_dir/trace-firmware" "$task_dir/kernel-calls.bin" > "$task_dir/kernel-calls.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7967 address=00010000 mode=13' \
    'kernel-entry tick=7974 address=00010100 mode=13' \
    'first-stop reason=unsupported stage=decode tick=7974 address=00010100' \
    'guest-work attempted=7975' > "$task_dir/kernel-calls.expected"
  cmp "$task_dir/kernel-calls.expected" "$task_dir/kernel-calls.out"
  "$task_dir/trace-firmware" "$task_dir/kernel-skip.bin" > "$task_dir/kernel-skip.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7961 address=00010000 mode=13' \
    'first-stop reason=unsupported stage=decode tick=7964 address=00010100' \
    'guest-work attempted=7965' > "$task_dir/kernel-skip.expected"
  cmp "$task_dir/kernel-skip.expected" "$task_dir/kernel-skip.out"
  "$task_dir/trace-firmware" "$task_dir/kernel-skip-first.bin" > "$task_dir/kernel-skip-first.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7958 address=00010000 mode=13' \
    'first-stop reason=unsupported stage=decode tick=7961 address=00010100' \
    'guest-work attempted=7962' > "$task_dir/kernel-skip-first.expected"
  cmp "$task_dir/kernel-skip-first.expected" "$task_dir/kernel-skip-first.out"
  "$task_dir/trace-firmware" "$task_dir/kernel-skip-second.bin" > "$task_dir/kernel-skip-second.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7958 address=00010000 mode=13' \
    'first-stop reason=unsupported stage=decode tick=7961 address=00010100' \
    'guest-work attempted=7962' > "$task_dir/kernel-skip-second.expected"
  cmp "$task_dir/kernel-skip-second.expected" "$task_dir/kernel-skip-second.out"
  # Progress restarts at the image start, so an earlier pass does not count.
  "$task_dir/trace-firmware" "$task_dir/kernel-stale.bin" > "$task_dir/kernel-stale.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7970 address=00010000 mode=13' \
    'first-stop reason=unsupported stage=decode tick=7978 address=00010100' \
    'guest-work attempted=7979' > "$task_dir/kernel-stale.expected"
  cmp "$task_dir/kernel-stale.expected" "$task_dir/kernel-stale.out"

  # A mode switch and an unaligned PC write on the way to the kernel C entry.
  "$task_dir/trace-firmware" "$task_dir/kernel-modes.bin" > "$task_dir/kernel-modes.out"
  "$task_dir/trace-firmware" "$task_dir/kernel-modes.bin" > "$task_dir/kernel-modes-repeat.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7985 address=00010000 mode=13' \
    'kernel-entry tick=7989 address=00010100 mode=13' \
    'kernel-c-entry tick=7997 address=00011928 mode=13' \
    'first-stop reason=unsupported stage=decode tick=7997 address=00011928' \
    'guest-work attempted=7998' > "$task_dir/kernel-modes.expected"
  cmp "$task_dir/kernel-modes.expected" "$task_dir/kernel-modes.out"
  cmp "$task_dir/kernel-modes.expected" "$task_dir/kernel-modes-repeat.out"

  # The C entry address counts only after a kernel entry, and only once.
  "$task_dir/trace-firmware" "$task_dir/kernel-c-skip.bin" > "$task_dir/kernel-c-skip.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7967 address=00010000 mode=13' \
    'first-stop reason=unsupported stage=decode tick=7971 address=00011928' \
    'guest-work attempted=7972' > "$task_dir/kernel-c-skip.expected"
  cmp "$task_dir/kernel-c-skip.expected" "$task_dir/kernel-c-skip.out"
  "$task_dir/trace-firmware" "$task_dir/kernel-c-loop.bin" > "$task_dir/kernel-c-loop.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7964 address=00010000 mode=13' \
    'kernel-entry tick=7968 address=00010100 mode=13' \
    'kernel-c-entry tick=7969 address=00011928 mode=13' \
    'private-branch tick=7970 from=00011928 to=00011928' \
    'first-stop reason=budget stage=budget tick=10000000 address=00011928' \
    'guest-work attempted=10000000' > "$task_dir/kernel-c-loop.expected"
  cmp "$task_dir/kernel-c-loop.expected" "$task_dir/kernel-c-loop.out"

  # One instruction leaves DRAM, VRAM returns elsewhere, and it then branches
  # within DRAM. The excursion makes no edge and hides no later one.
  "$task_dir/trace-firmware" "$task_dir/kernel-c-away.bin" > "$task_dir/kernel-c-away.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7979 address=00010000 mode=13' \
    'kernel-entry tick=7983 address=00010100 mode=13' \
    'kernel-c-entry tick=7984 address=00011928 mode=13' \
    'private-branch tick=7989 from=00011904 to=0001192c' \
    'private-branch tick=7990 from=0001192c to=00011800' \
    'first-stop reason=unsupported stage=decode tick=7990 address=00011800' \
    'guest-work attempted=7991' > "$task_dir/kernel-c-away.expected"
  cmp "$task_dir/kernel-c-away.expected" "$task_dir/kernel-c-away.out"

  # Jumps out of the branch range and back make no edge. Its last and first
  # words outside are used, so each of the four bounds shows.
  "$task_dir/trace-firmware" "$task_dir/kernel-c-bounds.bin" > "$task_dir/kernel-c-bounds.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7982 address=00010000 mode=13' \
    'kernel-entry tick=7986 address=00010100 mode=13' \
    'kernel-c-entry tick=7987 address=00011928 mode=13' \
    'private-branch tick=7992 from=00011800 to=0001fffc' \
    'private-branch tick=7993 from=0001fffc to=00010200' \
    'first-stop reason=unsupported stage=decode tick=7993 address=00010200' \
    'guest-work attempted=7994' > "$task_dir/kernel-c-bounds.expected"
  cmp "$task_dir/kernel-c-bounds.expected" "$task_dir/kernel-c-bounds.out"

  # Multiply and a kernel device word on the way to operator task creation.
  "$task_dir/trace-firmware" "$task_dir/kernel-create.bin" > "$task_dir/kernel-create.out"
  "$task_dir/trace-firmware" "$task_dir/kernel-create.bin" > "$task_dir/kernel-create-repeat.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7991 address=00010000 mode=13' \
    'kernel-entry tick=7995 address=00010100 mode=13' \
    'kernel-c-entry tick=7996 address=00011928 mode=13' \
    'operator-create tick=8005 address=00011858 mode=13' \
    'private-branch tick=8005 from=00011948 to=00011858' \
    'private-instruction value=ee000000' \
    'first-stop reason=unsupported stage=decode tick=8005 address=00011858' \
    'guest-work attempted=8006' > "$task_dir/kernel-create.expected"
  cmp "$task_dir/kernel-create.expected" "$task_dir/kernel-create.out"
  cmp "$task_dir/kernel-create.expected" "$task_dir/kernel-create-repeat.out"

  # Operator creation, then the user bank load and the return into user mode.
  # The supervisor visit of the operator entry prints nothing; the user visit
  # and the code do.
  "$task_dir/trace-firmware" "$task_dir/kernel-operator.bin" > "$task_dir/kernel-operator.out"
  "$task_dir/trace-firmware" "$task_dir/kernel-operator.bin" > "$task_dir/kernel-operator-repeat.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=8006 address=00010000 mode=13' \
    'kernel-entry tick=8010 address=00010100 mode=13' \
    'kernel-c-entry tick=8011 address=00011928 mode=13' \
    'operator-create tick=8012 address=00011858 mode=13' \
    'private-branch tick=8012 from=00011928 to=00011858' \
    'private-branch tick=8014 from=0001185c to=0001192c' \
    'operator-entry tick=8024 address=00020000 mode=10' \
    'operator-code tick=8025 address=00020100 mode=10' \
    'private-instruction value=ee000000' \
    'first-stop reason=unsupported stage=decode tick=8025 address=00020100' \
    'guest-work attempted=8026' > "$task_dir/kernel-operator.expected"
  cmp "$task_dir/kernel-operator.expected" "$task_dir/kernel-operator.out"
  cmp "$task_dir/kernel-operator.expected" "$task_dir/kernel-operator-repeat.out"

  # The same addresses outside user mode, and user mode entered past the
  # operator entry: neither guest prints an operator line.
  "$task_dir/trace-firmware" "$task_dir/kernel-operator-svc.bin" > "$task_dir/kernel-operator-svc.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7970 address=00010000 mode=13' \
    'kernel-entry tick=7974 address=00010100 mode=13' \
    'kernel-c-entry tick=7975 address=00011928 mode=13' \
    'first-stop reason=unsupported stage=decode tick=7977 address=00020100' \
    'guest-work attempted=7978' > "$task_dir/kernel-operator-svc.expected"
  cmp "$task_dir/kernel-operator-svc.expected" "$task_dir/kernel-operator-svc.out"
  "$task_dir/trace-firmware" "$task_dir/kernel-operator-skip.bin" > "$task_dir/kernel-operator-skip.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7979 address=00010000 mode=13' \
    'kernel-entry tick=7983 address=00010100 mode=13' \
    'kernel-c-entry tick=7984 address=00011928 mode=13' \
    'private-instruction value=ee000000' \
    'first-stop reason=unsupported stage=decode tick=7989 address=00020100' \
    'guest-work attempted=7990' > "$task_dir/kernel-operator-skip.expected"
  cmp "$task_dir/kernel-operator-skip.expected" "$task_dir/kernel-operator-skip.out"

  # The operator entry counts only after a C entry. This guest reaches it in
  # user mode, as the private line shows, without one.
  "$task_dir/trace-firmware" "$task_dir/kernel-operator-early.bin" > "$task_dir/kernel-operator-early.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7970 address=00010000 mode=13' \
    'kernel-entry tick=7974 address=00010100 mode=13' \
    'private-instruction value=ee000000' \
    'first-stop reason=unsupported stage=decode tick=7978 address=00020000' \
    'guest-work attempted=7979' > "$task_dir/kernel-operator-early.expected"
  cmp "$task_dir/kernel-operator-early.expected" "$task_dir/kernel-operator-early.out"

  # Each operator line reports once. This guest fetches both addresses twice in
  # user mode, as the stop past the second pass shows.
  "$task_dir/trace-firmware" "$task_dir/kernel-operator-twice.bin" > "$task_dir/kernel-operator-twice.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7991 address=00010000 mode=13' \
    'kernel-entry tick=7995 address=00010100 mode=13' \
    'kernel-c-entry tick=7996 address=00011928 mode=13' \
    'operator-entry tick=8001 address=00020000 mode=10' \
    'operator-code tick=8002 address=00020100 mode=10' \
    'private-instruction value=ee000000' \
    'first-stop reason=unsupported stage=decode tick=8009 address=0002010c' \
    'guest-work attempted=8010' > "$task_dir/kernel-operator-twice.expected"
  cmp "$task_dir/kernel-operator-twice.expected" "$task_dir/kernel-operator-twice.out"

  # Operator code, a software interrupt and its return. The guest first makes
  # the visits that must print nothing: 0x08 from kernel code before any user
  # code, 0x00020100 in supervisor mode before the user fetch of it, 0x08 in
  # user mode, 0x00020a30 in user mode before the interrupt, and 0x00020a30 in
  # supervisor mode after it. Each line prints once, the vector in supervisor
  # mode and then the return in user mode, although the guest interrupts and
  # returns there a second time, as the stop past that pass shows.
  "$task_dir/trace-firmware" "$task_dir/kernel-swi.bin" > "$task_dir/kernel-swi.out"
  "$task_dir/trace-firmware" "$task_dir/kernel-swi.bin" > "$task_dir/kernel-swi-repeat.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=8063 address=00010000 mode=13' \
    'kernel-entry tick=8067 address=00010100 mode=13' \
    'kernel-c-entry tick=8068 address=00011928 mode=13' \
    'operator-entry tick=8077 address=00020000 mode=10' \
    'operator-code tick=8085 address=00020100 mode=10' \
    'swi-vector tick=8096 address=00000008 mode=13' \
    'swi-return tick=8103 address=00020a30 mode=10' \
    'private-instruction value=ee000000' \
    'first-stop reason=unsupported stage=decode tick=8119 address=00020a4c' \
    'guest-work attempted=8120' > "$task_dir/kernel-swi.expected"
  cmp "$task_dir/kernel-swi.expected" "$task_dir/kernel-swi.out"
  cmp "$task_dir/kernel-swi.expected" "$task_dir/kernel-swi-repeat.out"

  # One refused access each: the width is observed, and only a write keeps
  # its value, on a private line.
  "$task_dir/trace-firmware" "$task_dir/fault-read.bin" > "$task_dir/fault-read.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000040' \
    'data-fault address=03800000 access=read width=word' \
    'first-stop reason=data-unmapped stage=data-read tick=3 address=03000048' \
    'guest-work attempted=4' > "$task_dir/fault-read.expected"
  cmp "$task_dir/fault-read.expected" "$task_dir/fault-read.out"
  "$task_dir/trace-firmware" "$task_dir/fault-byte.bin" > "$task_dir/fault-byte.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000040' \
    'data-fault address=03800000 access=write width=byte' \
    'private-value value=0000005a' \
    'first-stop reason=data-unmapped stage=data-write tick=3 address=03000048' \
    'guest-work attempted=4' > "$task_dir/fault-byte.expected"
  cmp "$task_dir/fault-byte.expected" "$task_dir/fault-byte.out"
  "$task_dir/trace-firmware" "$task_dir/fault-block.bin" > "$task_dir/fault-block.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000040' \
    'data-fault address=03800000 access=write width=block' \
    'private-value value=000000a5' \
    'first-stop reason=data-unmapped stage=data-write tick=3 address=03000048' \
    'guest-work attempted=4' > "$task_dir/fault-block.expected"
  cmp "$task_dir/fault-block.expected" "$task_dir/fault-block.out"

  # The creation address counts only after a C entry, and only once.
  "$task_dir/trace-firmware" "$task_dir/kernel-create-skip.bin" > "$task_dir/kernel-create-skip.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7964 address=00010000 mode=13' \
    'kernel-entry tick=7968 address=00010100 mode=13' \
    'first-stop reason=unsupported stage=decode tick=7969 address=00011858' \
    'guest-work attempted=7970' > "$task_dir/kernel-create-skip.expected"
  cmp "$task_dir/kernel-create-skip.expected" "$task_dir/kernel-create-skip.out"
  "$task_dir/trace-firmware" "$task_dir/kernel-create-loop.bin" > "$task_dir/kernel-create-loop.out"
  printf '%s\n' \
    'admission ok' \
    'first-fetch tick=0 address=00000000 bus=ok' \
    'permanent-rom-fetch tick=1 address=03000010' \
    'low-remap tick=2 instruction=03000014 address=00000000' \
    'post-remap-fetch tick=3 address=03000018' \
    'kernel-image tick=7967 address=00010000 mode=13' \
    'kernel-entry tick=7971 address=00010100 mode=13' \
    'kernel-c-entry tick=7972 address=00011928 mode=13' \
    'operator-create tick=7973 address=00011858 mode=13' \
    'private-branch tick=7973 from=00011928 to=00011858' \
    'private-branch tick=7974 from=00011858 to=00011858' \
    'first-stop reason=budget stage=budget tick=10000000 address=00011858' \
    'guest-work attempted=10000000' > "$task_dir/kernel-create-loop.expected"
  cmp "$task_dir/kernel-create-loop.expected" "$task_dir/kernel-create-loop.out"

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

# The stock runner takes its image from .env alone, here an authored one in a
# throwaway copy of the files it needs, and never from this checkout's .env.
trace_stock_control() {
  stock_repo="$task_dir/stock-repo"
  mkdir -p "$stock_repo/tools" "$stock_repo/src" "$stock_repo/images"
  cp tools/trace-stock.sh tools/with-env.sh tools/trace-firmware.c \
    "$stock_repo/tools/"
  cp src/machine.c src/machine.h "$stock_repo/src/"
  cp "$task_dir/authored.bin" "$stock_repo/images/authored image.bin"
  stock_run() {
    (cd "$task_dir" && env -u THREEDEUCE_FZ1_IMAGE CC="$cc" \
      "$stock_repo/tools/trace-stock.sh") > "$task_dir/stock.log" 2>&1
  }

  # A relative path, resolved against the copy, not the working directory.
  printf '%s\n' 'THREEDEUCE_FZ1_IMAGE="images/authored image.bin"' \
    > "$stock_repo/.env"
  if ! stock_run ||
    ! cmp "$task_dir/positive.expected" "$stock_repo"/.local/trace.*/trace.out ||
    grep -q 'authored image' "$task_dir/stock.log" ||
    [ -n "$(find "$stock_repo/.local" -perm -040 -o -perm -004)" ]; then
    echo "stock runner control failed" >&2
    exit 1
  fi
  stock_refuses() {
    printf 'THREEDEUCE_FZ1_IMAGE=%s\n' "$1" > "$stock_repo/.env"
    if stock_run || ! grep -q "^THREEDEUCE_FZ1_IMAGE $2" "$task_dir/stock.log" ||
      grep -q 'image\.bin' "$task_dir/stock.log"; then
      echo "stock runner accepted or named a bad image setting" >&2
      exit 1
    fi
  }
  stock_refuses '' 'is not set'
  stock_refuses 'images/missing image.bin' 'does not name'
  # The superuser reads a file whatever its permissions.
  if [ "$(id -u)" -ne 0 ]; then
    chmod 000 "$stock_repo/images/authored image.bin"
    stock_refuses 'images/authored image.bin' 'does not name'
  fi
  echo "stock runner control: pass"
}

case "$mode" in
  --platform)
    # The portable subset for hosts that pull requests do not cover.
    case "$(uname -s)" in
      MINGW*|MSYS*) strict_flags="$strict_flags -D_CRT_SECURE_NO_WARNINGS" ;;
    esac
    compile_witness
    compile_trace
    compile_play
    compile_sector
    "$cc" $strict_flags -fsyntax-only src/libretro_preview.c
    "$task_dir/boot_witness"
    "$task_dir/play_witness"
    "$task_dir/sector_witness"
    trace_smoke
    echo "platform gate: pass"
    ;;
  --rtf)
    compile_play
    "$task_dir/play_witness" --write-fixture "$task_dir/play.bin"
    # shellcheck disable=SC2086
    "$cc" $strict_flags -O2 src/machine.c tools/measure-rtf.c \
      -o "$task_dir/measure-rtf"
    "$task_dir/measure-rtf" "$task_dir/play.bin"
    ;;
  --boot-quick)
    compile_witness
    "$task_dir/boot_witness"
    ;;
  --boot-trace-check)
    trace_smoke
    trace_stock_control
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
    tools/check-ci-policy.sh
    checker_controls
    compile_witness
    compile_trace
    compile_play
    compile_sector
    compile_libretro_sources
    "$cc" $strict_flags -fsyntax-only tools/measure-rtf.c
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
      tests/sector_witness.c tools/trace-firmware.c src/libretro_preview.c \
      tests/libretro_preview_abi.c tools/measure-rtf.c; do
      analyze_source "$source"
    done
    trace_smoke
    trace_stock_control
    # The branch table is indexed by guest addresses, so its two controls also
    # run under both sanitizers, against the transcripts just checked.
    # shellcheck disable=SC2086
    "$cc" $strict_flags -O1 -g -fno-omit-frame-pointer \
      -fsanitize=address,undefined src/machine.c tools/trace-firmware.c \
      -o "$task_dir/trace-firmware-sanitized"
    for variant in c-away c-bounds; do
      ASAN_OPTIONS=halt_on_error=1 \
        UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
        "$task_dir/trace-firmware-sanitized" "$task_dir/kernel-$variant.bin" \
        > "$task_dir/kernel-$variant-sanitized.out"
      cmp "$task_dir/kernel-$variant.expected" \
        "$task_dir/kernel-$variant-sanitized.out"
    done
    if [ "$(uname -s)" = Linux ] && [ "$(uname -m)" = x86_64 ]; then
      tools/check-libretro-preview.sh --abi-only
    fi
    end_time=$(date +%s)
    echo "canonical gate: pass"
    echo "gate-time-seconds=$((end_time - start_time))"
    ;;
  *)
    echo "usage: tools/check.sh [--platform|--rtf|--boot-quick|--boot-trace-check|--play-quick|--sector-quick|--write-play-fixture OUTPUT|--write-sector-fixture OUTPUT]" >&2
    exit 2
    ;;
esac
