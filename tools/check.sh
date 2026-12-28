#!/bin/sh
set -eu
cd "$(git rev-parse --show-toplevel)"

mode=${1:-full}
if [ "$#" -gt 2 ]; then
  echo "usage: tools/check.sh [--platform|--rtf|--boot-quick|--boot-trace-check|--play-quick|--game-quick|--second-quick|--sector-quick|--exception-quick|--try-check|--deck-check|--write-play-fixture OUTPUT|--write-game-fixture OUTPUT|--write-second-fixture OUTPUT|--write-stock-fixture OUTPUT|--write-sector-fixture OUTPUT]" >&2
  exit 2
fi
case "$mode" in
  --write-play-fixture|--write-game-fixture|--write-second-fixture|--write-stock-fixture|--write-sector-fixture)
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

compile_game() {
  # Intentional word splitting supplies the compiler flag list.
  # shellcheck disable=SC2086
  "$cc" $strict_flags -O2 src/machine.c tests/game_witness.c \
    -o "$task_dir/game_witness"
}

compile_second() {
  # Intentional word splitting supplies the compiler flag list.
  # shellcheck disable=SC2086
  "$cc" $strict_flags -O2 src/machine.c tests/second_witness.c \
    -o "$task_dir/second_witness"
}

compile_sector() {
  # Intentional word splitting supplies the compiler flag list.
  # shellcheck disable=SC2086
  "$cc" $strict_flags -O2 src/machine.c tests/sector_witness.c \
    -o "$task_dir/sector_witness"
}

compile_exception() {
  # Intentional word splitting supplies the compiler flag list.
  # shellcheck disable=SC2086
  "$cc" $strict_flags -O2 src/machine.c tests/exception_witness.c \
    -o "$task_dir/exception_witness"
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

  # The marks that a pasted line commonly carries: diff, grep, list and quote.
  number=0
  for prefix in '+' '-' '12:' '12-' 'trace.out:' 'trace.out:12:' '- ' '* ' \
    '1. ' '1) ' '    12  ' '> - '; do
    number=$((number + 1))
    repo="$task_dir/planted-prefix-$number"
    git init -q "$repo"
    printf '%s%s value=%s\n' "$prefix" private-value 00000000 > "$repo/notes"
    commit_planted "$repo"
    for form in --index '--history HEAD'; do
      expect_refusal "$repo" "$form" 'private firmware trace line' \
        "trace line after '$prefix'"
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

  # Messages are in no diff, so only the history form can see them.
  for planted in commit-trace commit-home tag-trace tag-home; do
    repo="$task_dir/planted-$planted"
    git init -q "$repo"
    echo clean > "$repo/notes"
    case "$planted" in
      *-trace) line=$(printf '%s value=%s' private-value 00000000) ;;
      *-home) line=$(printf '/%s/someone/project' Users) ;;
    esac
    case "$planted" in
      commit-*) commit_planted "$repo" "$(printf 'planted\n\n%s' "$line")" ;;
      tag-*)
        commit_planted "$repo"
        git -C "$repo" -c user.name=control -c user.email=control@invalid \
          -c tag.gpgsign=false tag -a -m "$line" planted
        ;;
    esac
    expect_refusal "$repo" '--history HEAD' 'public Git message' "$planted"
  done

  # Positive control: prose about the records and an authored record pass.
  repo="$task_dir/prose"
  git init -q "$repo"
  {
    echo 'A private-value line gives the refused word.'
    echo 'private-value gives the refused word or byte.'
    # The backquotes are literal prose.
    # shellcheck disable=SC2016
    echo 'Lines that start with `private-` stay in the private output.'
    for prefix in '' '+' '-' '12:' 'trace.out:12:' '- ' '1. ' '> '; do
      printf '%sauthored %s value=%s\n' "$prefix" private-value 00000000
    done
    echo '- private-value: the refused word'
    echo '1. private-value lines give value=00000000'
  } > "$repo/notes"
  commit_planted "$repo"
  if ! (cd "$repo" && "$checker" --index && "$checker" --history HEAD); then
    echo "public tree check rejected prose about trace records" >&2
    exit 1
  fi
}

# The preview limits follow one checked multiplier; no Docker is needed.
preview_limit_control() {
  preview=tools/check-libretro-preview.sh
  if [ "$(env -u THREEDEUCE_TIMEOUT_SCALE "$preview" --limits)" != 'abi=20 startup=45' ] ||
    [ "$(THREEDEUCE_TIMEOUT_SCALE=3 "$preview" --limits)" != 'abi=60 startup=135' ]; then
    echo "preview limit control: wrong limits" >&2
    exit 1
  fi
  for value in 0 11 x; do
    if refusal=$(THREEDEUCE_TIMEOUT_SCALE=$value "$preview" --limits 2>&1) ||
      [ "$refusal" != 'THREEDEUCE_TIMEOUT_SCALE must be 1 to 10' ]; then
      echo "preview limit control: $value was not refused" >&2
      exit 1
    fi
  done
  # The host-only controls for the pinned glibc ceiling, the libc-only NEEDED
  # contract, the own-duration headroom shape and the receipt comparisons. They
  # are pure shell, so they run here rather than only in container qualification.
  "$preview" --controls ||
    { echo "preview controls: failed" >&2; exit 1; }
  echo "preview limit control: pass"
}

# The exported game fixture and every place that pins its digest must agree, so
# generator drift is caught on the host before the gate or the container. An
# optional expected digest compares only, so the negative control can plant a
# wrong value without touching the three pinned sites.
game_fixture_pin() {
  game_expected=2ec3ec563690fbacf934e10efb44a501571011262077d35111fefd68c4a679d2
  compare_only=0
  if [ "$#" -gt 0 ]; then
    game_expected=$1
    compare_only=1
  fi
  "$task_dir/game_witness" --write-fixture "$task_dir/game-pin.td3diag"
  if command -v sha256sum > /dev/null 2>&1; then
    game_actual=$(sha256sum "$task_dir/game-pin.td3diag" | awk '{print $1}')
  elif command -v shasum > /dev/null 2>&1; then
    game_actual=$(shasum -a 256 "$task_dir/game-pin.td3diag" | awk '{print $1}')
  else
    echo "game fixture pin: skipped (neither sha256sum nor shasum is available)"
    return 0
  fi
  [ "$game_actual" = "$game_expected" ] ||
    { echo "game fixture digest drifted from the pinned value" >&2; exit 1; }
  if [ "$compare_only" -eq 0 ]; then
    for site in docs/device-witnesses.md; do
      grep -Fq "$game_expected" "$site" ||
        { echo "game fixture digest missing from $site" >&2; exit 1; }
    done
  fi
  echo "game fixture pin: pass"
}

# A planted wrong digest must still be refused with the named drift sentence, so
# a weakened comparison cannot leave the canonical gate green. Needs the witness
# built first. A host with no SHA-256 tool skips both the pin and this control.
game_fixture_pin_control() {
  pin_log=$task_dir/game-pin-control.log
  if (game_fixture_pin 0000000000000000000000000000000000000000000000000000000000000000) \
    > "$pin_log" 2>&1; then
    if grep -Fq 'game fixture pin: skipped' "$pin_log"; then
      echo "game fixture pin control: skipped (neither sha256sum nor shasum is available)"
      return 0
    fi
    echo "game fixture pin control: a wrong digest was accepted" >&2
    exit 1
  fi
  grep -Fq 'game fixture digest drifted from the pinned value' "$pin_log" ||
    { echo "game fixture pin control: a wrong digest did not name the drift" >&2; exit 1; }
  echo "game fixture pin control: pass"
}

# The exported second fixture is pinned in this record until plan 28-02 admits
# it as preview content. The optional expected digest compares only, so the
# negative control can plant a wrong value without touching the record.
second_fixture_pin() {
  second_expected=5f8d06a184d49aaa9a2023dc2cc6177a62a57f087b0fe40300bdb8f271a21681
  second_compare_only=0
  if [ "$#" -gt 0 ]; then
    second_expected=$1
    second_compare_only=1
  fi
  "$task_dir/second_witness" --write-fixture "$task_dir/second-pin.td3diag"
  if command -v sha256sum > /dev/null 2>&1; then
    second_actual=$(sha256sum "$task_dir/second-pin.td3diag" | awk '{print $1}')
  elif command -v shasum > /dev/null 2>&1; then
    second_actual=$(shasum -a 256 "$task_dir/second-pin.td3diag" | awk '{print $1}')
  else
    echo "second fixture pin: skipped (neither sha256sum nor shasum is available)"
    return 0
  fi
  [ "$second_actual" = "$second_expected" ] ||
    { echo "second fixture digest drifted from the pinned value" >&2; exit 1; }
  if [ "$second_compare_only" -eq 0 ]; then
    for site in tools/check-libretro-preview.sh docs/device-witnesses.md \
      docs/libretro-preview.md; do
      grep -Fq "$second_expected" "$site" ||
        { echo "second fixture digest missing from $site" >&2; exit 1; }
    done
  fi
  echo "second fixture pin: pass"
}

# A planted wrong digest must still be refused with the named drift sentence, so
# a weakened comparison cannot leave the canonical gate green. Needs the witness
# built first. A host with no SHA-256 tool skips both the pin and this control.
second_fixture_pin_control() {
  pin_log=$task_dir/second-pin-control.log
  if (second_fixture_pin 0000000000000000000000000000000000000000000000000000000000000000) \
    > "$pin_log" 2>&1; then
    if grep -Fq 'second fixture pin: skipped' "$pin_log"; then
      echo "second fixture pin control: skipped (neither sha256sum nor shasum is available)"
      return 0
    fi
    echo "second fixture pin control: a wrong digest was accepted" >&2
    exit 1
  fi
  grep -Fq 'second fixture digest drifted from the pinned value' "$pin_log" ||
    { echo "second fixture pin control: a wrong digest did not name the drift" >&2; exit 1; }
  echo "second fixture pin control: pass"
}

# commit_planted REPOSITORY [MESSAGE]
commit_planted() {
  git -C "$1" add -f -A
  git -C "$1" -c user.name=control -c user.email=control@invalid \
    -c core.hooksPath=/dev/null commit -qm "${2:-planted}"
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
  ! grep -q '^authored ' "$2" || return 1
  sed 's/^private-/authored private-/' "$2" | cmp "$1" -
}

# The authored sector guest is the one guest that makes the machine raise an
# interrupt source. The tracer compiled with TRACE_AUTHORED_MEDIA, which only
# this gate does, holds an authored provider, so it prints the interrupt line.
# The plain build, which is how tools/trace-stock.sh builds it, has no media,
# so the same guest prints none.
write_sector_guest() {
  [ -f "$task_dir/sector.bin" ] && return 0
  compile_sector
  "$task_dir/sector_witness" --write-fixture "$task_dir/sector.bin"
}

trace_media_control() {
  write_sector_guest
  # Intentional word splitting supplies the compiler flag list.
  # shellcheck disable=SC2086
  "$cc" $strict_flags -O2 -DTRACE_AUTHORED_MEDIA src/machine.c \
    tools/trace-firmware.c -o "$task_dir/trace-firmware-media"
  for run in 1 2; do
    "$task_dir/trace-firmware-media" "$task_dir/sector.bin" \
      > "$task_dir/media-$run.out"
    "$task_dir/trace-firmware" "$task_dir/sector.bin" \
      > "$task_dir/nomedia-$run.out"
    check_transcript tests/transcripts/xbus-irq.txt "$task_dir/media-$run.out"
    check_transcript tests/transcripts/xbus-irq-none.txt \
      "$task_dir/nomedia-$run.out"
    # The pair must keep its contrast even if both transcripts are rewritten.
    if ! grep -q '^interrupt-raised' "$task_dir/media-$run.out" ||
      grep -q '^interrupt-raised' "$task_dir/nomedia-$run.out"; then
      echo "interrupt-raised contrast lost between media and no-media" >&2
      exit 1
    fi
    if grep -qF "$task_dir" "$task_dir/media-$run.out" \
      "$task_dir/nomedia-$run.out"; then
      echo "trace disclosed a host path" >&2
      exit 1
    fi
  done
  echo "trace media control: pass"
}

trace_smoke() {
  compile_witness
  compile_trace
  compile_exception

  # One hand-written transcript per name in tests/transcripts, each compared
  # with two runs of the guest that boot_witness writes for that name.
  #
  # fixture: runs on through zeroed DRAM, one word per tick from 0x100 at tick
  #   7, so it also passes the image start and the header exit.
  # sizing-wrong: a wrong size still reaches DRAM; only the configuration line
  #   tells it apart.
  # vram-entry: address zero is VRAM here, so a fetch from it is not a DRAM
  #   entry.
  # Kernel milestones: the poll's load runs as tick 14 + 5n, so its first line
  #   of 10 or more is tick 7934 and the jump to the header is tick 7953.
  # kernel-other: the entry is the address observed, not a fixed one.
  # kernel-bypass: entering at the header exit skips the image start, so there
  #   is no kernel line.
  # kernel-vram, kernel-rom: a fetch outside DRAM is neither the image nor the
  #   entry.
  # kernel-return: only the very next fetch can be the entry. A detour through
  #   VRAM that comes back to DRAM reports none.
  # kernel-twice: a header entered again and again reports once. Five
  #   instructions per pass from tick 7954 leave the next fetch at 0x00010004
  #   when the cap is reached.
  # kernel-calls: the header may call out between its words, and progress
  #   survives the fetches in between.
  # kernel-skip, -skip-first, -skip-second: each leaves out part of the header.
  # kernel-stale: progress restarts at the image start, so an earlier pass does
  #   not count.
  # kernel-modes: a mode switch and an unaligned PC write on the way to the
  #   kernel C entry.
  # kernel-c-skip, -c-loop: the C entry address counts only after a kernel
  #   entry, and only once.
  # kernel-c-away: one instruction leaves DRAM, VRAM returns elsewhere, and it
  #   then branches within DRAM. The excursion makes no edge and hides no later
  #   one.
  # kernel-c-bounds: jumps out of the branch range and back make no edge. Its
  #   last and first words outside are used, so each of the four bounds shows.
  # kernel-create: multiply and a kernel device word on the way to operator
  #   task creation.
  # kernel-operator: operator creation, then the user bank load and the return
  #   into user mode. The supervisor visit of the operator entry prints
  #   nothing; the user visit and the code do.
  # kernel-operator-svc, -operator-skip: the same addresses outside user mode,
  #   and user mode entered past the operator entry. Neither prints an operator
  #   line.
  # kernel-swi: operator code, a software interrupt and its return. The guest
  #   first makes the visits that must print nothing: 0x08 from kernel code
  #   before any user code, 0x00020100 in supervisor mode before the user fetch
  #   of it, 0x08 in user mode, 0x00020a30 in user mode before the interrupt,
  #   and 0x00020a30 in supervisor mode after it. Each line prints once, the
  #   vector in supervisor mode and then the return in user mode, although the
  #   guest interrupts and returns there a second time, as the stop past that
  #   pass shows.
  # fault-read, -byte, -block: one refused access each. The width is observed,
  #   and only a write keeps its value, on a private line.
  # inert-write: a word store the machine accepts and drops, then a word store
  #   to the next word, which stays refused and is not counted.
  # xbus-select, -poll, -command: the first access in each of the three
  #   expansion windows prints one line with its kind, although each guest
  #   makes a second access in another window. The answers come from the
  #   authored model, so the line records that the window was touched.
  # xbus-poll-write: a refused byte store to the poll word counts, and its line
  #   carries the width the machine reports, ahead of the data fault.
  # xbus-poll-write-inert: a word store to the poll word stores its low-nibble
  #   enables, so the line carries no width and no count line is printed.
  # xbus-control-read: a word read of the control register below the select
  #   window prints one control line with its value, and no access line.
  # xbus-control-byte: a refused byte read of the control register still prints
  #   one control line, without a value, ahead of the data fault.
  # xbus-command-word: the word-width identify sequence. A select store, a
  #   control read, seven command word stores and a poll read print the access,
  #   control, command and status lines in that order; the command line carries
  #   no value or width and the status line carries the modeled poll byte, not
  #   the sector result.
  # xbus-below, -above: the word before the select window and the first word
  #   after the command window print no access line.
  # xbus-irq, xbus-irq-none: see trace_media_control, which runs them.
  # xbus-identify: the word-width 0x83 identify. The select, command and status
  #   lines print in order, then the identify line on the seventh command byte,
  #   the status-valid line on the poll read and the status-read line on the
  #   first command read. The identify raises bit 2; nothing delivers it.
  # data-abort: a poll read of selected absent unit one enters the data abort at
  #   0x10; the handler selects a present unit and returns with SUBS pc, lr, #8,
  #   so the retried poll succeeds. The select write is the first expansion
  #   access, so the refused read is visible through data-abort-entry rather
  #   than expansion-access; no terminal data-fault line appears.
  # data-abort-status: a command write precedes the aborting poll, so the first
  #   poll read after a command prints expansion-status with bus=abort and no
  #   value. The handler selects a present unit and returns, and the retried
  #   poll succeeds.
  # xbus-identify-refused: six accepted command bytes then a refused unaligned
  #   word store in the command window. The machine appends nothing for the
  #   refused store, so no identify line prints.
  # data-abort-jump: a branch to the abort vector with no abort. No delivery
  #   line prints, so a vector fetch is not reported as an exception.
  # kernel-create-skip, -create-loop: the creation address counts only after a
  #   C entry, and only once.
  # kernel-operator-early: the operator entry counts only after a C entry. This
  #   guest reaches it in user mode, as the private line shows, without one.
  # kernel-operator-twice: each operator line reports once. This guest fetches
  #   both addresses twice in user mode, as the stop past the second pass shows.
  # kernel-ram-device: a user-mode read of 0x0340c000 and two returns from a
  #   software interrupt to 0x000210f0. The return line prints once.
  # kernel-ram-device-none: the return line must not print. 0x000210f0 is
  #   returned to before swi-return (too early), fetched in supervisor mode
  #   after a supervisor fetch (no user mode), and branched to in user mode (no
  #   return). The one return after swi-return goes elsewhere.
  # kernel-ram-device-msr, -swi: the checkpoint is fetched in user mode straight
  #   after supervisor mode, with no software interrupt at the word before it.
  #   One falls through an MSR to user mode, the other is returned to from a
  #   software interrupt elsewhere. The return line must not print.
  for name in fixture full-rom remap-fault loop config-remap config-stop \
    dram-entry dram-stay sizing-entry sizing-wrong vram-entry \
    kernel-entry kernel-other kernel-bypass kernel-vram kernel-rom \
    kernel-return kernel-twice kernel-calls kernel-skip kernel-skip-first \
    kernel-skip-second kernel-stale kernel-modes kernel-c-skip kernel-c-loop \
    kernel-c-away kernel-c-bounds kernel-create kernel-operator \
    kernel-operator-svc kernel-operator-skip kernel-swi fault-read fault-byte \
    fault-block kernel-create-skip kernel-create-loop kernel-operator-early \
    kernel-operator-twice kernel-ram-device \
    kernel-ram-device-none kernel-ram-device-msr kernel-ram-device-swi \
    inert-write xbus-select xbus-poll xbus-command xbus-poll-write \
    xbus-poll-write-inert \
    xbus-control-read xbus-control-byte xbus-command-word xbus-below xbus-above; do
    "$task_dir/boot_witness" "--write-$name" "$task_dir/$name.bin"
    "$task_dir/trace-firmware" "$task_dir/$name.bin" > "$task_dir/$name.out"
    "$task_dir/trace-firmware" "$task_dir/$name.bin" \
      > "$task_dir/$name-repeat.out"
    check_transcript "tests/transcripts/$name.txt" "$task_dir/$name.out"
    check_transcript "tests/transcripts/$name.txt" "$task_dir/$name-repeat.out"
    if grep -qF "$task_dir" "$task_dir/$name.out" "$task_dir/$name-repeat.out"
    then
      echo "trace disclosed a host path" >&2
      exit 1
    fi
  done
  # The exception witness exports: each fixture runs twice and both runs must
  # match the pinned transcript, as above.
  for name in xbus-identify xbus-identify-refused data-abort data-abort-status \
    data-abort-jump fiq fiq-jump; do
    "$task_dir/exception_witness" "--write-$name" "$task_dir/$name.bin"
    "$task_dir/trace-firmware" "$task_dir/$name.bin" > "$task_dir/$name.out"
    "$task_dir/trace-firmware" "$task_dir/$name.bin" \
      > "$task_dir/$name-repeat.out"
    check_transcript "tests/transcripts/$name.txt" "$task_dir/$name.out"
    check_transcript "tests/transcripts/$name.txt" "$task_dir/$name-repeat.out"
    if grep -qF "$task_dir" "$task_dir/$name.out" "$task_dir/$name-repeat.out"
    then
      echo "trace disclosed a host path" >&2
      exit 1
    fi
  done
  # Held here too, so editing the transcript cannot drop them.
  grep -q '^dram-entry ' "$task_dir/sizing-wrong.out"
  grep -qx 'memory-config msysbits=00000049' "$task_dir/sizing-wrong.out"

  # One changed hex digit must fail the comparison.
  sed 's/value=00000052$/value=00000053/' tests/transcripts/config-stop.txt \
    > "$task_dir/altered.txt"
  if check_transcript "$task_dir/altered.txt" "$task_dir/config-stop.out" \
    > /dev/null; then
    echo "transcript control: an altered transcript passed" >&2
    exit 1
  fi
  # Output that carries the authored prefix itself matches nothing.
  sed 's/^private-/authored private-/' "$task_dir/config-stop.out" \
    > "$task_dir/prefixed.out"
  if check_transcript tests/transcripts/config-stop.txt \
    "$task_dir/prefixed.out" > /dev/null; then
    echo "transcript control: output with an authored prefix passed" >&2
    exit 1
  fi
  echo "transcript control: pass"

  printf '\000' >> "$task_dir/full-rom.bin"
  if oversized_output=$("$task_dir/trace-firmware" "$task_dir/full-rom.bin"); then
    echo "oversized trace input unexpectedly admitted" >&2
    exit 1
  fi
  [ "$oversized_output" = 'admission invalid' ]

  "$task_dir/boot_witness" --write-short "$task_dir/short.bin"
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
  trace_media_control
  echo "boot trace smoke: pass"
}

# The stock runner takes its image from .env alone, here an authored one in a
# throwaway copy of the files it needs, and never from this checkout's .env.
trace_stock_control() {
  stock_repo="$task_dir/stock-repo"
  mkdir -p "$stock_repo/tools" "$stock_repo/src" "$stock_repo/images"
  cp tools/trace-stock.sh tools/stock-slot.sh tools/with-env.sh \
    tools/trace-firmware.c "$stock_repo/tools/"
  cp src/machine.c src/machine.h "$stock_repo/src/"
  cp "$task_dir/fixture.bin" "$stock_repo/images/authored image.bin"
  git init -q "$stock_repo"
  stock_allow 'phase=12' 'runs=2'
  # stock_run [COMPILER]
  stock_run() {
    (cd "$task_dir" && env -u THREEDEUCE_FZ1_IMAGE CC="${1:-$cc}" \
      "$stock_repo/tools/trace-stock.sh") > "$task_dir/stock.log" 2>&1
  }
  stock_slots() {
    find "$stock_repo/.local/stock-runs" -mindepth 2 -maxdepth 2 |
      wc -l | tr -d ' '
  }
  stock_fail() {
    echo "stock runner control failed: $1" >&2
    cat "$task_dir/stock.log" >&2
    exit 1
  }
  # The log names neither the image nor the directory that holds the copy.
  stock_quiet() {
    ! grep -qF -e 'authored image' -e 'image.bin' -e "${task_dir##*/}" \
      "$task_dir/stock.log"
  }
  # stock_stops MESSAGE NAME: a refusal that uses no slot.
  stock_stops() {
    before=$(stock_slots)
    if stock_run || ! grep -q "$1" "$task_dir/stock.log" || ! stock_quiet ||
      [ "$(stock_slots)" != "$before" ]; then
      stock_fail "$2"
    fi
  }

  # A relative path, resolved against the copy, not the working directory.
  image_setting='THREEDEUCE_FZ1_IMAGE="images/authored image.bin"'
  printf '%s\n' "$image_setting" > "$stock_repo/.env"
  # The other tool than the runner prefers, where both are installed.
  if command -v shasum > /dev/null 2>&1; then
    digest=$(shasum -a 256 < "$task_dir/fixture.bin")
  else
    digest=$(sha256sum < "$task_dir/fixture.bin")
  fi
  slot="$stock_repo/.local/stock-runs/phase-12/1"
  if ! stock_run || ! stock_quiet ||
    ! check_transcript tests/transcripts/fixture.txt "$slot/trace.out" ||
    ! printf 'revision=%s\nimage-sha256=%s\nstatus=0\n' \
      "$(stock_git rev-parse HEAD)" "${digest%% *}" | cmp - "$slot/record" ||
    [ ! -x "$slot/trace-firmware" ] || [ ! -f "$slot/trace.timing" ]; then
    stock_fail 'first run'
  fi
  # The runner's own binary holds no sector provider: on the authored sector
  # guest it prints the no-media transcript, never the gate-only build's.
  write_sector_guest
  "$slot/trace-firmware" "$task_dir/sector.bin" > "$task_dir/stock-sector.out"
  if ! check_transcript tests/transcripts/xbus-irq-none.txt \
    "$task_dir/stock-sector.out" ||
    check_transcript tests/transcripts/xbus-irq.txt \
      "$task_dir/stock-sector.out" > /dev/null; then
    stock_fail 'the stock binary holds a sector provider'
  fi

  # stock_refuses VALUE MESSAGE
  stock_refuses() {
    printf 'THREEDEUCE_FZ1_IMAGE=%s\n' "$1" > "$stock_repo/.env"
    stock_stops "^THREEDEUCE_FZ1_IMAGE $2" 'bad image setting'
  }
  stock_refuses '' 'is not set'
  stock_refuses 'images/missing image.bin' 'does not name'
  # The superuser reads a file whatever its permissions.
  if [ "$(id -u)" -ne 0 ]; then
    chmod 000 "$stock_repo/images/authored image.bin"
    stock_refuses 'images/authored image.bin' 'does not name'
    chmod 600 "$stock_repo/images/authored image.bin"
  fi
  printf '%s\n' "$image_setting" > "$stock_repo/.env"

  # DEBT-01: a missing perl refuses before the allowance or any slot. Curate a
  # PATH with only the tools the runner needs, leaving perl out, and prove the
  # run stops at the fixed refusal with the slot count unchanged. A tool missing
  # from the curated directory fails here rather than passing for another reason.
  stock_tools=$task_dir/stock-tools
  mkdir -p "$stock_tools"
  for stock_tool in dirname git mktemp mkdir mv; do
    stock_tool_path=$(command -v "$stock_tool") ||
      stock_fail "the $stock_tool tool is missing from the host"
    ln -s "$stock_tool_path" "$stock_tools/$stock_tool"
  done
  if command -v sha256sum > /dev/null 2>&1; then
    ln -s "$(command -v sha256sum)" "$stock_tools/sha256sum"
  else
    ln -s "$(command -v shasum)" "$stock_tools/shasum"
  fi
  stock_cc=$(command -v "${CC:-clang}") ||
    stock_fail 'the compiler is missing from the host'
  before=$(stock_slots)
  if (cd "$task_dir" && env -u THREEDEUCE_FZ1_IMAGE \
      PATH="$stock_tools" CC="$stock_cc" \
      "$stock_repo/tools/trace-stock.sh") > "$task_dir/stock.log" 2>&1 ||
    ! grep -q '^Stock run refused: perl is required to bound a stock run\.$' \
      "$task_dir/stock.log" ||
    ! stock_quiet || [ "$(stock_slots)" != "$before" ]; then
    stock_fail 'missing perl'
  fi
  if grep -qF "$stock_tools" "$task_dir/stock.log"; then
    stock_fail 'missing-perl log names a path'
  fi

  stock_run || stock_fail 'second run'
  stock_stops '^Stock run refused: all 2 runs for phase 12 are used\.$' \
    'run past the allowance'
  if [ -e "$stock_repo/.local/stock-runs/phase-12/3" ]; then
    stock_fail 'third slot'
  fi

  # A committed new phase starts a new count, and a compile failure uses none.
  stock_allow 'phase=13' 'runs=2'
  if stock_run false ||
    [ -e "$stock_repo/.local/stock-runs/phase-13/1" ]; then
    stock_fail 'compile failure'
  fi
  if ! stock_run || [ ! -f "$stock_repo/.local/stock-runs/phase-13/1/record" ]
  then
    stock_fail 'new phase'
  fi

  # A committed tree with free slots for each case below.
  echo outside > "$stock_repo/notes"
  stock_git add notes
  stock_allow 'phase=14' 'runs=2'
  stock_dirty() {
    stock_stops '^Stock run refused: src/ or tools/ has uncommitted' "$1"
    if grep -q -e 'trace-firmware\.c' -e 'x\.h' -e 'allowance' \
      "$task_dir/stock.log"; then
      stock_fail "$1 named a file"
    fi
  }
  echo '/* uncommitted */' >> "$stock_repo/tools/trace-firmware.c"
  stock_dirty 'changed source'
  stock_git checkout -q -- tools/trace-firmware.c
  echo '/* untracked */' > "$stock_repo/src/x.h"
  stock_dirty 'untracked source'
  rm "$stock_repo/src/x.h"
  printf '%s\n' 'phase=14' 'runs=9' > "$stock_repo/tools/stock-allowance"
  stock_dirty 'uncommitted allowance'
  stock_git checkout -q -- tools/stock-allowance
  echo changed >> "$stock_repo/notes"
  stock_run || stock_fail 'change outside src and tools'

  # The planted command substitution must stay literal text.
  # shellcheck disable=SC2016
  stock_allow 'phase=15' 'runs=$(echo 9)'
  stock_stops '^Stock run refused: tools/stock-allowance is missing' \
    'malformed allowance'

  if [ -n "$(find "$stock_repo/.local" -name 'trace-build.*')" ] ||
    [ -n "$(find "$stock_repo/.local" -perm -040 -o -perm -004)" ]; then
    stock_fail 'leftover build or shared permissions'
  fi
  echo "stock runner control: pass"
}

stock_git() {
  git -C "$stock_repo" -c user.name=control -c user.email=control@invalid \
    -c commit.gpgsign=false -c core.hooksPath=/dev/null "$@"
}

# stock_allow LINE...: commit the copy's sources and this allowance.
stock_allow() {
  printf '%s\n' "$@" > "$stock_repo/tools/stock-allowance"
  stock_git add src tools
  stock_git commit -qm control
}

# tools/try-preview.sh in a throwaway copy of the files it needs. No window can
# open, even from a regressed script: the copy passes the program it selects to
# a recording stub instead of running it, and its Applications folders are moved
# under the task directory.
try_preview_control() {
  try_repo="$task_dir/try-repo"
  try_os=$(uname -s)
  try_stub="$task_dir/try-stub"
  try_args="$task_dir/try-stub.args"
  try_root="$task_dir/try-system"
  try_home="$task_dir/try-home"
  try_bin="$task_dir/try-bin"
  try_app=Applications/RetroArch.app/Contents/MacOS/RetroArch
  try_log="$task_dir/try.log"
  mkdir -p "$try_repo/tools" "$try_repo/src" "$try_repo/fixtures" \
    "$try_repo/tests" "$try_repo/third_party/libretro"
  for file in tools/check.sh src/machine.c src/machine.h \
    src/libretro_preview.c fixtures/play_image.h fixtures/second_image.h \
    fixtures/stock_image.h tests/play_witness.c tests/second_witness.c \
    third_party/libretro/libretro.h; do
    cp "$file" "$try_repo/$file"
  done
  git init -q "$try_repo"
  # Every rewrite is checked before anything runs: the two launch lines go to
  # the stub, and the only other exec loads .env.
  # shellcheck disable=SC2016
  sed -e 's|^\([[:space:]]*\)exec "$program" |\1exec "$THREEDEUCE_TEST_STUB" "$program" |' \
    -e 's|^\([[:space:]]*\)"$program" \(.*&\)$|\1"$THREEDEUCE_TEST_STUB" "$program" \2|' \
    -e 's|/Applications/|$THREEDEUCE_TEST_ROOT/Applications/|g' \
    tools/try-preview.sh > "$try_repo/tools/try-preview.sh"
  try_copy="$try_repo/tools/try-preview.sh"
  # shellcheck disable=SC2016
  if [ "$(grep -cE '^[[:space:]]*(exec )?"\$THREEDEUCE_TEST_STUB" "\$program" ' \
    "$try_copy")" != 2 ] ||
    grep -qE '^[[:space:]]*(exec )?"\$\{?program' "$try_copy" ||
    ! grep -qxF '  exec "$THREEDEUCE_TEST_STUB" "$program" "$@" -L "$core" "$content"' \
      "$try_copy" ||
    ! grep -qE '^[[:space:]]*"\$THREEDEUCE_TEST_STUB" "\$program" .* &$' \
      "$try_copy" ||
    [ "$(grep -cE '(^|[;&|])[[:space:]]*exec ' "$try_copy")" != 2 ] ||
    [ "$(grep -cE '^[[:space:]]*exec .*with-env\.sh' "$try_copy")" != 1 ]; then
    echo "try preview control: a launch line changed, so nothing was run" >&2
    exit 1
  fi
  chmod +x "$try_repo/tools/try-preview.sh"
  # The stub must expand its own variables.
  # shellcheck disable=SC2016
  printf '%s\n' '#!/bin/sh' 'printf '\''%s\n'\'' "$@" > "$0.args"' \
    'pwd -P > "$0.cwd"' > "$try_stub"
  chmod +x "$try_stub"
  # Harmless stand-ins for anything a regression might find on PATH, and for an
  # installed RetroArch.
  mkdir -p "$try_bin" "$try_root/${try_app%/*}" "$try_home"
  printf '%s\n' '#!/bin/sh' 'exit 97' > "$try_bin/retroarch"
  chmod +x "$try_bin/retroarch"
  # One file where the filesystem ignores case.
  [ -e "$try_bin/RetroArch" ] || cp "$try_bin/retroarch" "$try_bin/RetroArch"
  cp "$try_bin/retroarch" "$try_bin/open"
  cp "$try_bin/retroarch" "$try_root/$try_app"
  # The script asks uname which host it is on; the search cases answer for it.
  # shellcheck disable=SC2016
  printf '%s\n' '#!/bin/sh' 'echo "$THREEDEUCE_TEST_OS"' > "$try_bin/uname"
  chmod +x "$try_bin/uname"
  export THREEDEUCE_TEST_OS="$try_os"
  # The directory the launch cases run from, outside the copy.
  try_cwd="$task_dir/try caller"
  mkdir -p "$try_cwd"
  cp "$try_bin/retroarch" "$try_cwd/chosen-program"
  cp "$try_bin/retroarch" "$try_bin/chosen-program"
  # try_run PROGRAM COMPILER [ARGUMENT...], from that directory.
  try_run() {
    try_program=$1
    try_compiler=$2
    shift 2
    rm -f "$try_args"
    (cd "$try_cwd" && PATH="$try_bin:$PATH" HOME="$try_home" \
      THREEDEUCE_TEST_STUB="$try_stub" THREEDEUCE_TEST_ROOT="$try_root" \
      THREEDEUCE_RETROARCH="$try_program" CC="$try_compiler" \
      "$try_repo/tools/try-preview.sh" "$@") > "$try_log" 2>&1
  }
  try_fail() {
    echo "try preview control failed: $1" >&2
    cat "$try_log" >&2
    exit 1
  }

  if THREEDEUCE_TEST_OS=Darwin try_run "$task_dir/no-such-program" "$cc" ||
    ! grep -q '^RetroArch was not found\.' "$try_log" ||
    grep -qF "${task_dir##*/}" "$try_log" || [ -e "$try_repo/.local" ]; then
    try_fail 'missing program'
  fi

  # A bare override names the file in the caller's directory, not one on PATH.
  try_run chosen-program "$cc" --max-frames 1 || try_fail 'launch'
  extension=so
  if [ "$(uname -s)" = Darwin ]; then
    extension=dylib
  fi
  core="$try_repo/.local/try/threedeuce_libretro.$extension"
  content="$try_repo/.local/try/threedeuce-diagnostic.td3diag"
  {
    read -r selected && read -r first && read -r second && read -r third &&
      read -r core_argument && read -r content_argument && ! read -r _
  } < "$try_args" || try_fail 'argument count'
  case "$selected" in
    /*/"try caller/chosen-program") ;;
    *) try_fail 'relative override' ;;
  esac
  if [ "$first $second $third" != '--max-frames 1 -L' ]; then
    try_fail 'arguments'
  fi
  if [ "$(cat "$try_stub.cwd")" != "$(cd "$try_cwd" && pwd -P)" ]; then
    try_fail 'working directory'
  fi
  case "$core_argument" in
    /*/.local/try/"${core##*/}") ;;
    *) try_fail 'core argument' ;;
  esac
  case "$content_argument" in
    /*/.local/try/"${content##*/}") ;;
    *) try_fail 'content argument' ;;
  esac
  "$task_dir/second_witness" --write-fixture "$task_dir/try-expected.bin"
  cmp "$task_dir/try-expected.bin" "$content" || try_fail 'exported diagnostic'
  # Intentional word splitting supplies the compiler flag list.
  # shellcheck disable=SC2086
  "$cc" $strict_flags -O2 tests/libretro_preview_abi.c -ldl \
    -o "$task_dir/try-abi"
  "$task_dir/try-abi" "$core_argument" "$content_argument" > "$try_log" 2>&1 ||
    try_fail 'built core and content'

  # Each build step fails alone, with the last good outputs still in place.
  # try_compiler NAME ARGUMENT: the compiler, refusing one argument.
  try_compiler() {
    # shellcheck disable=SC2016
    printf '%s\n' '#!/bin/sh' 'for argument do' \
      "  [ \"\$argument\" != '$2' ] || { echo \"refused by \$0\" >&2; exit 1; }" \
      'done' \
      'exec "$THREEDEUCE_TEST_CC" "$@"' > "$task_dir/$1"
    chmod +x "$task_dir/$1"
  }
  try_compiler try-no-core -shared
  try_compiler try-no-fixture tests/second_witness.c
  # Run by a relative path with a decoy in CDPATH, then through relative and
  # absolute symlinks.
  mkdir -p "$task_dir/try-decoy/tools" "$task_dir/try links"
  if ! (cd "$try_repo" && CDPATH="$task_dir/try-decoy" PATH="$try_bin:$PATH" \
    THREEDEUCE_TEST_STUB="$try_stub" THREEDEUCE_TEST_ROOT="$try_root" \
    THREEDEUCE_RETROARCH="$try_stub" CC="$cc" \
    tools/try-preview.sh) > "$try_log" 2>&1 ||
    [ "$(wc -l < "$try_log")" -ne 1 ]; then
    try_fail 'CDPATH'
  fi
  ln -s ../try-repo/tools/try-preview.sh "$task_dir/try links/relative"
  ln -s "$task_dir/try links/relative" "$task_dir/try links/absolute"
  rm -f "$try_args"
  if ! (cd "$task_dir" && PATH="$try_bin:$PATH" \
    THREEDEUCE_TEST_STUB="$try_stub" THREEDEUCE_TEST_ROOT="$try_root" \
    THREEDEUCE_RETROARCH="$try_stub" CC="$cc" \
    "try links/absolute") > "$try_log" 2>&1 || [ ! -f "$try_args" ]; then
    try_fail 'symlink'
  fi

  # try_refused OS PROGRAM MESSAGE NAME
  try_refused() {
    if THREEDEUCE_TEST_OS=$1 try_run "$2" "$cc" || [ -e "$try_args" ] ||
      [ "$(cat "$try_log")" != "RetroArch was not found. $3" ]; then
      try_fail "$4"
    fi
  }
  mac_refusal='Install RetroArch for macOS in an Applications folder, or set THREEDEUCE_RETROARCH to its program.'
  other_refusal='Set THREEDEUCE_RETROARCH to its program.'
  # An override that cannot run is refused, with an installed one to fall to.
  printf '%s\n' '#!/bin/sh' > "$try_cwd/not-executable"
  try_refused Darwin not-executable "$mac_refusal" 'non-executable override'
  try_refused Darwin "$try_bin" "$mac_refusal" 'directory override'
  # Only macOS searches the Applications folders.
  try_refused Linux '' "$other_refusal" 'search off macOS'

  # try_found PROGRAM NAME: what the search selects with no override.
  try_found() {
    if ! THREEDEUCE_TEST_OS=Darwin try_run '' "$cc" ||
      [ "$(head -n 1 "$try_args")" != "$1" ]; then
      try_fail "$2"
    fi
  }
  mkdir -p "$try_home$try_root/${try_app%/*}"
  cp "$try_bin/retroarch" "$try_home$try_root/$try_app"
  try_found "$try_root/$try_app" 'system Applications folder first'
  chmod -x "$try_root/$try_app"
  try_found "$try_home$try_root/$try_app" 'home Applications folder'
  rm "$try_home$try_root/$try_app"
  try_refused Darwin '' "$mac_refusal" 'nothing installed'

  # try_broken COMPILER MESSAGE: one line, with no path to this host.
  try_broken() {
    if THREEDEUCE_TEST_CC="$cc" try_run "$try_stub" "$1" ||
      [ -e "$try_args" ] || [ ! -s "$try_repo/.local/try/build.log" ] ||
      [ "$(cat "$try_log")" != "$2 See .local/try/build.log in the checkout." ]
    then
      try_fail "broken build with ${1##*/}"
    fi
  }
  try_broken "$task_dir/try-no-core" 'The preview core did not build.'
  try_broken "$task_dir/try-no-fixture" \
    'The authored diagnostic was not written.'
  try_broken no-such-compiler 'The preview core did not build.'
  echo "try preview control: pass"
  stock_preview_control
}

# tools/try-preview.sh --stock in the same copy, with its stub launch lines, a
# made-up .env and an authored 1 MiB guest.
stock_preview_control() {
  stock_repo=$try_repo
  cp tools/with-env.sh tools/stock-slot.sh "$stock_repo/tools/"
  mkdir -p "$task_dir/stock images"
  stock_image="$task_dir/stock images/authored stock.bin"
  "$task_dir/play_witness" --write-stock-fixture "$stock_image"
  stock_log="$task_dir/stock-preview.log"
  stock_stub="$task_dir/stock-stub"
  stock_slot="$stock_repo/.local/stock-runs/phase-14"
  stock_copy="$stock_repo/.local/try/stock.td3diag"
  # The stub records what it was given and prints it, paths included.
  # shellcheck disable=SC2016
  printf '%s\n' '#!/bin/sh' \
    'printf '\''%s\n'\'' "$@" | tee "$0.args"' \
    'printf '\''%s\n'\'' "$@" >&2' \
    'echo "${THREEDEUCE_PREVIEW_STOCK-unset}" > "$0.stock"' \
    'echo "${THREEDEUCE_CONTROL_PROBE-unset}" > "$0.probe"' \
    'for last do :; done' \
    'ls -l "$last" | cut -c1-10 > "$0.mode"' \
    'cp "$last" "$0.content"' \
    'echo $$ > "$0.pid"' \
    '[ ! -e "$0.wait" ] || exec sleep 60' \
    '[ ! -e "$0.fail" ] || exit 7' > "$stock_stub"
  chmod +x "$stock_stub"
  stock_setting() {
    printf 'THREEDEUCE_FZ1_IMAGE="%s"\nTHREEDEUCE_CONTROL_PROBE=file\n' \
      "$1" > "$stock_repo/.env"
  }
  # stock_exec ARGUMENT...: the script, without the shell's own settings.
  # Run it in a subshell, which it replaces.
  stock_exec() {
    for name in $(env | sed -n 's/^\(THREEDEUCE_[A-Z0-9_]*\)=.*/\1/p'); do
      unset "$name"
    done
    cd "$try_cwd"
    if [ -n "${stock_exported:-}" ]; then
      export THREEDEUCE_PREVIEW_STOCK="$stock_exported"
    fi
    exec env PATH="$try_bin:$PATH" HOME="$try_home" CC="$cc" \
      THREEDEUCE_TEST_OS="$try_os" THREEDEUCE_TEST_STUB="$stock_stub" \
      THREEDEUCE_TEST_ROOT="$try_root" THREEDEUCE_RETROARCH="$stock_stub" \
      "$try_repo/tools/try-preview.sh" "$@"
  }
  stock_preview() {
    rm -f "${stock_stub:?}.args"
    stock_status=0
    (stock_exec "$@") > "$stock_log" 2>&1 || stock_status=$?
  }
  stock_preview_fail() {
    echo "stock preview control failed: $1" >&2
    cat "$stock_log" >&2
    exit 1
  }
  stock_count() {
    if [ -d "$stock_slot" ]; then
      find "$stock_slot" -mindepth 1 -maxdepth 1 | wc -l | tr -d ' '
    else
      echo 0
    fi
  }
  # No path in the output, and no image copy left.
  stock_clean() {
    ! grep -qF -e "${task_dir##*/}" -e 'authored stock' "$stock_log" &&
      [ ! -e "$stock_copy" ] && [ ! -e "$stock_repo/.local/try/stock.lock" ]
  }
  # stock_refused MESSAGE NAME: no slot and no launch.
  stock_refused() {
    stock_before=$(stock_count)
    stock_preview --stock
    if [ "$stock_status" -eq 0 ] || [ -e "$stock_stub.args" ] ||
      [ "$(stock_count)" != "$stock_before" ] || ! stock_clean ||
      [ "$(cat "$stock_log")" != "$1" ]; then
      stock_preview_fail "$2"
    fi
  }
  # stock_ran SLOTS NAME: the program ran and the count of slots is SLOTS.
  stock_ran() {
    if [ "$stock_status" -ne 0 ] || [ ! -e "$stock_stub.args" ] ||
      [ "$(stock_count)" != "$1" ] || ! stock_clean; then
      stock_preview_fail "$2"
    fi
  }

  stock_allow 'phase=14' 'runs=3'
  stock_git add fixtures third_party
  stock_git commit -qm sources

  unset_message='THREEDEUCE_FZ1_IMAGE is not set; set it in .env (see .env.example).'
  unreadable='THREEDEUCE_FZ1_IMAGE does not name a readable file.'
  wrong_size='THREEDEUCE_FZ1_IMAGE does not name a 1 MiB file.'
  stock_setting ''
  stock_refused "$unset_message" 'unset image'
  stock_setting "$task_dir/stock images/missing.bin"
  stock_refused "$unreadable" 'missing image'
  # The superuser reads a file whatever its permissions.
  if [ "$(id -u)" -ne 0 ]; then
    stock_setting "$stock_image"
    chmod 000 "$stock_image"
    stock_refused "$unreadable" 'unreadable image'
    # Without the permission test the open itself fails, as privacy protection
    # does after the test passed.
    # shellcheck disable=SC2016
    sed 's| && \[ -r "\$image" \]||' "$try_copy" > "$try_copy.open"
    if cmp -s "$try_copy" "$try_copy.open"; then
      stock_preview_fail 'readability test not found'
    fi
    cp "$try_copy" "$try_copy.kept"
    cp "$try_copy.open" "$try_copy"
    stock_refused "$unreadable" 'image that cannot be opened'
    mv "$try_copy.kept" "$try_copy"
    rm "$try_copy.open"
    chmod 600 "$stock_image"
  fi
  head -c 1048575 "$stock_image" > "$task_dir/stock images/short.bin"
  { cat "$stock_image" && printf x; } > "$task_dir/stock images/long.bin"
  for size in short long; do
    stock_setting "$task_dir/stock images/$size.bin"
    stock_refused "$wrong_size" "$size image"
  done

  stock_setting "$stock_image"
  # A source mode that a plain copy would keep.
  chmod 644 "$stock_image"
  if command -v shasum > /dev/null 2>&1; then
    digest=$(shasum -a 256 < "$stock_image")
  else
    digest=$(sha256sum < "$stock_image")
  fi
  # stock_record SLOT STATUS
  stock_record() {
    printf 'revision=%s\nimage-sha256=%s\nstatus=%s\n' \
      "$(stock_git rev-parse HEAD)" "${digest%% *}" "$2" |
      cmp - "$stock_slot/$1/record"
  }
  stock_preview --stock --max-frames 1
  stock_ran 1 'first stock run'
  {
    read -r _ && read -r verbose && read -r append && read -r config &&
      read -r first && read -r second && read -r load && read -r core &&
      read -r content && ! read -r _
  } < "$stock_stub.args" || stock_preview_fail 'stock argument count'
  if [ "$verbose $append $first $second $load" != \
    '--verbose --appendconfig --max-frames 1 -L' ]; then
    stock_preview_fail 'stock arguments'
  fi
  case "$config,$core,$content" in
    /*/.local/try/stock.cfg,/*/.local/try/threedeuce_libretro.*,/*/.local/try/stock.td3diag) ;;
    *) stock_preview_fail 'stock argument paths' ;;
  esac
  for setting in config_save_on_exit history_list_enable pause_nonactive \
    content_runtime_log content_runtime_log_aggregate log_to_file \
    savestate_auto_save; do
    grep -qxF "$setting = \"false\"" "$config" ||
      stock_preview_fail "setting $setting"
  done
  if ! stock_record 1 0 || [ "$(cat "$stock_stub.stock")" != 1 ] ||
    [ "$(cat "$stock_stub.mode")" != '-rw-------' ] ||
    ! cmp "$stock_image" "$stock_stub.content" ||
    ! grep -qxF -- --verbose "$stock_slot/1/stock.log"; then
    stock_preview_fail 'stock record, opt-in, content or log'
  fi

  for argument in --appendconfig=x --log-file; do
    stock_preview --stock "$argument" x
    if [ "$stock_status" -ne 2 ] || [ -e "$stock_stub.args" ] ||
      [ "$(stock_count)" != 1 ] || ! stock_clean || [ "$(cat "$stock_log")" != \
      '--appendconfig and --log-file are not taken with --stock.' ]; then
      stock_preview_fail "refused argument $argument"
    fi
  done

  # A person at the keyboard takes no slot.
  stock_preview --stock --owner
  stock_ran 1 'owner run'

  : > "$stock_stub.fail"
  stock_preview --stock
  rm -f "${stock_stub:?}.fail"
  if [ "$stock_status" -ne 7 ] || ! stock_record 2 7 || ! stock_clean; then
    stock_preview_fail 'failing program'
  fi

  # TERM while the program runs.
  : > "$stock_stub.wait"
  rm -f "${stock_stub:?}.pid"
  (stock_exec --stock) > "$stock_log" 2>&1 &
  stock_child=$!
  waited=0
  while [ ! -s "$stock_stub.pid" ] && [ "$waited" -lt 90 ]; do
    sleep 1
    waited=$((waited + 1))
  done
  [ -s "$stock_stub.pid" ] && [ -e "$stock_copy" ] ||
    stock_preview_fail 'waiting program'
  # A second stock run is refused and leaves the first one's files alone.
  second_status=0
  (stock_exec --stock --owner) > "$task_dir/second.log" 2>&1 ||
    second_status=$?
  if [ "$second_status" -ne 2 ] || [ ! -e "$stock_copy" ] ||
    [ "$(cat "$task_dir/second.log")" != \
      'Another stock run is active. If none is, remove .local/try/stock.lock.' ]
  then
    cat "$task_dir/second.log" >&2
    stock_preview_fail 'second stock run'
  fi
  kill -TERM "$stock_child"
  stock_status=0
  wait "$stock_child" || stock_status=$?
  rm -f "${stock_stub:?}.wait"
  if [ "$stock_status" -ne 143 ] || ! stock_record 3 143 || ! stock_clean ||
    kill -0 "$(cat "$stock_stub.pid")" 2> /dev/null; then
    stock_preview_fail 'TERM'
  fi

  stock_refused 'Stock run refused: all 3 runs for phase 14 are used.' \
    'run past the allowance'
  stock_preview --stock --owner
  stock_ran 3 'owner run with all slots used'

  stock_allow 'phase=14' 'runs=4'
  dirty='Stock run refused: src/, tools/, fixtures/ or third_party/ has uncommitted or untracked files.'
  for directory in src tools fixtures third_party; do
    : > "$stock_repo/$directory/untracked"
    stock_refused "$dirty" "untracked file in $directory"
    rm -f "${stock_repo:?}/${directory:?}/untracked"
  done

  # Without --stock neither the exported opt-in nor .env reaches the program.
  stock_exported=1
  stock_preview
  stock_exported=
  if [ "$stock_status" -ne 0 ] || [ "$(cat "$stock_stub.stock")" != unset ] ||
    [ "$(cat "$stock_stub.probe")" != unset ] || [ "$(stock_count)" != 3 ]; then
    stock_preview_fail 'plain run'
  fi

  if [ -n "$(find "$stock_slot" "$stock_repo/.local/try/stock.log" \
    -perm -040 -o -perm -004)" ]; then
    stock_preview_fail 'shared permissions'
  fi
  echo "stock preview control: pass"
}

# The shipped Deck helper, run through sh against a task-local package built from
# the working tree: install, detect, a stubbed launch and the five refusals.
deck_helper_control() {
  # Use whichever SHA-256 tool this host has; the shipped helper accepts both.
  if command -v shasum > /dev/null 2>&1; then
    deck_sha256() { shasum -a 256 "$@"; }
  elif command -v sha256sum > /dev/null 2>&1; then
    deck_sha256() { sha256sum "$@"; }
  else
    echo "deck helper control: skipped (neither shasum nor sha256sum is available)" >&2
    return 0
  fi
  deck_dir=$task_dir/deck
  deck_pkg=$deck_dir/package
  deck_home=$deck_dir/home
  deck_stub=$deck_dir/retroarch-stub
  deck_log=$deck_dir/deck.log
  core_name=threedeuce_libretro.so
  info_name=threedeuce_libretro.info
  fixture_name=threedeuce-diagnostic.td3diag
  mkdir -p "$deck_pkg" "$deck_home"
  cp packaging/threedeuce_libretro.info "$deck_pkg/$info_name"
  # A placeholder core: this control never loads it in a frontend.
  printf 'placeholder core; no frontend loads it here\n' > "$deck_pkg/$core_name"
  "$task_dir/second_witness" --write-fixture "$deck_pkg/$fixture_name"
  cp docs/libretro-preview.md "$deck_pkg/INSTALL.md"
  cp tools/deck-preview.sh "$deck_pkg/threedeuce-deck.sh"
  cp packaging/es_systems.threedeuce.xml "$deck_pkg/es_systems.threedeuce.xml"
  chmod 755 "$deck_pkg/threedeuce-deck.sh"
  (cd "$deck_pkg" && deck_sha256 "$core_name" "$info_name" "$fixture_name" \
    threedeuce-deck.sh es_systems.threedeuce.xml INSTALL.md > SHA256SUMS)

  deck_fail() {
    echo "deck helper control failed: $1" >&2
    cat "$deck_log" >&2 || true
    exit 1
  }
  # deck_refused MESSAGE NAME COMMAND...: exit is non-zero and the output is
  # exactly the fixed message.
  deck_refused() {
    deck_expected=$1
    deck_case=$2
    shift 2
    if "$@" > "$deck_log" 2>&1; then
      deck_fail "$deck_case was accepted"
    fi
    [ "$(cat "$deck_log")" = "$deck_expected" ] ||
      deck_fail "$deck_case refused with the wrong message"
  }

  # Force the native task-local core directory so a host with Flatpak RetroArch
  # cannot steer install into a Flatpak path the assertions do not check.
  if ! env -u THREEDEUCE_CORE -u THREEDEUCE_RETROARCH \
      THREEDEUCE_CORE_DIR="$deck_home/.config/retroarch/cores" \
      HOME="$deck_home" sh "$deck_pkg/threedeuce-deck.sh" install \
      > "$deck_log" 2>&1; then
    deck_fail 'install'
  fi
  deck_core=$deck_home/.config/retroarch/cores/$core_name
  deck_data=$deck_home/.local/share/threedeuce
  deck_launcher=$deck_home/.local/bin/threedeuce-launch
  deck_rom=$deck_home/ROMs/threedeuce/$fixture_name
  [ -f "$deck_core" ] || deck_fail 'core placement'
  [ -f "$deck_data/$info_name" ] || deck_fail 'info placement'
  [ -f "$deck_data/$fixture_name" ] || deck_fail 'content placement'
  [ -f "$deck_data/es_systems.threedeuce.xml" ] || deck_fail 'entry placement'
  [ -f "$deck_launcher" ] && [ -x "$deck_launcher" ] ||
    deck_fail 'launcher placement'
  [ -f "$deck_rom" ] || deck_fail 'rom placement'
  for placed in "$deck_core" "$deck_data/$info_name" "$deck_data/$fixture_name" \
    "$deck_data/es_systems.threedeuce.xml" "$deck_launcher" "$deck_rom"; do
    case "$placed" in
      "$deck_home"/*) ;;
      *) deck_fail 'install placed a file outside the task-local home' ;;
    esac
  done

  # CR-01: the runbook's own relative form must work -- invoked from the parent
  # directory as `sh package/threedeuce-deck.sh install`. The helper cd's into
  # its own directory, so an unpinned "$0" would break the launcher copy.
  deck_relative_home=$deck_dir/relative-home
  mkdir -p "$deck_relative_home"
  if ! (
    cd "$deck_dir" &&
      env -u THREEDEUCE_CORE -u THREEDEUCE_RETROARCH \
        THREEDEUCE_CORE_DIR="$deck_relative_home/.config/retroarch/cores" \
        HOME="$deck_relative_home" \
        sh package/threedeuce-deck.sh install > "$deck_log" 2>&1
  ); then
    deck_fail 'relative-path install'
  fi
  [ -f "$deck_relative_home/.local/bin/threedeuce-launch" ] &&
    [ -x "$deck_relative_home/.local/bin/threedeuce-launch" ] ||
    deck_fail 'relative-path install launcher'

  if ! env -u THREEDEUCE_CORE -u THREEDEUCE_CORE_DIR -u THREEDEUCE_RETROARCH \
      HOME="$deck_home" sh "$deck_pkg/threedeuce-deck.sh" detect \
      > "$deck_log" 2>&1; then
    deck_fail 'detect'
  fi
  for key in os arch glibc flatpak-present retroarch-flatpak \
    retroarch-native-on-path retroarch-appimage esde-flatpak \
    threedeuce-core-installed; do
    grep -q "^$key:" "$deck_log" || deck_fail "detect key $key"
  done
  if grep -qF "$deck_home" "$deck_log" ||
    grep -qE '/(Users|home)/[A-Za-z0-9._-]+/' "$deck_log"; then
    deck_fail 'detect output carries a home path'
  fi

  # DEBT-03: a home directory whose name contains a single quote is data, not
  # command text. Install into it, detect the core there and keep every path out
  # of the output.
  deck_quote_home="$deck_dir/home'quote"
  mkdir -p "$deck_quote_home"
  if ! env -u THREEDEUCE_CORE -u THREEDEUCE_RETROARCH \
      THREEDEUCE_CORE_DIR="$deck_quote_home/.config/retroarch/cores" \
      HOME="$deck_quote_home" sh "$deck_pkg/threedeuce-deck.sh" install \
      > "$deck_log" 2>&1; then
    deck_fail 'quote-home install'
  fi
  if ! env -u THREEDEUCE_CORE -u THREEDEUCE_CORE_DIR -u THREEDEUCE_RETROARCH \
      HOME="$deck_quote_home" sh "$deck_pkg/threedeuce-deck.sh" detect \
      > "$deck_log" 2>&1; then
    deck_fail 'quote-home detect'
  fi
  grep -q '^threedeuce-core-installed: yes$' "$deck_log" ||
    deck_fail 'quote-home detect did not find the core'
  if grep -qF "$deck_quote_home" "$deck_log" ||
    grep -qE '/(Users|home)/[A-Za-z0-9._-]+/' "$deck_log"; then
    deck_fail 'quote-home detect output carries a home path'
  fi

  printf '%s\n' '#!/bin/sh' \
    'printf '\''%s\n'\'' "$@" > "$0.args"' \
    'printf '\''%s\n'\'' "${THREEDEUCE_PREVIEW_STOCK-unset}" > "$0.stock"' \
    > "$deck_stub"
  chmod +x "$deck_stub"
  rm -f "$deck_stub.args" "$deck_stub.stock"
  # The stock opt-in is exported here; the helper must unset it before the
  # frontend starts, so the stub records it as unset.
  if ! env -u THREEDEUCE_CORE -u THREEDEUCE_CORE_DIR HOME="$deck_home" \
      THREEDEUCE_RETROARCH="$deck_stub" THREEDEUCE_PREVIEW_STOCK=1 \
      sh "$deck_pkg/threedeuce-deck.sh" launch > "$deck_log" 2>&1; then
    deck_fail 'launch with the stub'
  fi
  [ -f "$deck_stub.args" ] || deck_fail 'stub was not reached'
  { read -r deck_load && read -r deck_core_arg && read -r deck_content_arg &&
    ! read -r _; } < "$deck_stub.args" || deck_fail 'stub argument count'
  [ "$deck_load" = '-L' ] || deck_fail 'stub load flag'
  [ "$deck_core_arg" = "$deck_core" ] || deck_fail 'stub core path'
  [ "$deck_content_arg" = "$deck_data/$fixture_name" ] ||
    deck_fail 'stub content path'
  [ "$(cat "$deck_stub.stock")" = unset ] ||
    deck_fail 'stock opt-in reached the frontend'
  if grep -qF "$deck_home" "$deck_log" ||
    grep -qE '/(Users|home)/[A-Za-z0-9._-]+/' "$deck_log"; then
    deck_fail 'launch output carries a home path'
  fi

  # B-1: install with a non-default core directory, then launch the installed
  # launcher with the override unset. It must honour the directory install
  # persisted; a launch that falls back to the default directories cannot find
  # the core and never reaches the frontend.
  deck_custom_home=$deck_dir/custom-home
  deck_custom_cores=$deck_custom_home/custom-cores
  mkdir -p "$deck_custom_home"
  if ! env -u THREEDEUCE_CORE -u THREEDEUCE_RETROARCH \
      THREEDEUCE_CORE_DIR="$deck_custom_cores" HOME="$deck_custom_home" \
      sh "$deck_pkg/threedeuce-deck.sh" install > "$deck_log" 2>&1; then
    deck_fail 'custom core directory install'
  fi
  deck_custom_core=$deck_custom_cores/$core_name
  [ -f "$deck_custom_core" ] || deck_fail 'custom core directory placement'
  deck_marker_stub=$deck_dir/retroarch-marker-stub
  printf '%s\n' '#!/bin/sh' \
    'printf '\''%s\n'\'' "THREEDEUCE_STARTUP frame=blue tick=208542"' \
    'printf '\''%s\n'\'' "$@" > "$0.args"' \
    > "$deck_marker_stub"
  chmod +x "$deck_marker_stub"
  rm -f "$deck_marker_stub.args"
  if ! env -u THREEDEUCE_CORE -u THREEDEUCE_CORE_DIR \
      HOME="$deck_custom_home" THREEDEUCE_RETROARCH="$deck_marker_stub" \
      sh "$deck_custom_home/.local/bin/threedeuce-launch" launch \
      > "$deck_log" 2>&1; then
    deck_fail 'launch after a custom core directory install'
  fi
  grep -Fq 'THREEDEUCE_STARTUP frame=blue tick=208542' "$deck_log" ||
    deck_fail 'custom core directory launch did not reach the authored marker'
  { read -r deck_load && read -r deck_core_arg &&
    read -r deck_content_arg && ! read -r _; } < "$deck_marker_stub.args" ||
    deck_fail 'custom core directory launch argument count'
  [ "$deck_load" = '-L' ] || deck_fail 'custom core directory load flag'
  [ "$deck_core_arg" = "$deck_custom_core" ] ||
    deck_fail 'custom core directory launch ignored the persisted core directory'

  deck_empty_home=$deck_dir/empty-home
  mkdir -p "$deck_empty_home"
  rm -f "$deck_stub.args"
  deck_refused 'core refused: not installed (run install)' 'missing core' \
    env -u THREEDEUCE_CORE -u THREEDEUCE_CORE_DIR HOME="$deck_empty_home" \
    THREEDEUCE_RETROARCH="$deck_stub" \
    sh "$deck_pkg/threedeuce-deck.sh" launch "$deck_pkg/$fixture_name"
  [ ! -e "$deck_stub.args" ] ||
    deck_fail 'missing-core refusal still ran the frontend'

  head -c 1048576 /dev/zero > "$deck_dir/deck-large.td3diag"
  deck_refused 'content refused: not the authored image size' \
    'oversized content' \
    env -u THREEDEUCE_CORE -u THREEDEUCE_CORE_DIR HOME="$deck_home" \
    THREEDEUCE_RETROARCH="$deck_stub" \
    sh "$deck_pkg/threedeuce-deck.sh" launch "$deck_dir/deck-large.td3diag"

  cp "$deck_pkg/$fixture_name" "$deck_dir/deck-content.bin"
  deck_refused 'content refused: not a .td3diag file' 'wrong extension' \
    env -u THREEDEUCE_CORE -u THREEDEUCE_CORE_DIR HOME="$deck_home" \
    THREEDEUCE_RETROARCH="$deck_stub" \
    sh "$deck_pkg/threedeuce-deck.sh" launch "$deck_dir/deck-content.bin"

  # WR-02: the ES-DE entry advertises the uppercase suffix, so the helper must
  # accept it too.
  cp "$deck_pkg/$fixture_name" "$deck_dir/deck-content.TD3DIAG"
  rm -f "$deck_stub.args"
  if ! env -u THREEDEUCE_CORE -u THREEDEUCE_CORE_DIR HOME="$deck_home" \
      THREEDEUCE_RETROARCH="$deck_stub" \
      sh "$deck_pkg/threedeuce-deck.sh" launch "$deck_dir/deck-content.TD3DIAG" \
      > "$deck_log" 2>&1; then
    deck_fail 'uppercase extension launch'
  fi
  [ -f "$deck_stub.args" ] ||
    deck_fail 'uppercase extension launch did not reach the frontend'

  deck_bad_pkg=$deck_dir/tampered-package
  cp -R "$deck_pkg" "$deck_bad_pkg"
  printf 'x' >> "$deck_bad_pkg/$core_name"
  deck_bad_home=$deck_dir/tampered-home
  mkdir -p "$deck_bad_home"
  deck_refused 'package manifest does not match; nothing installed' \
    'tampered package' \
    env -u THREEDEUCE_CORE -u THREEDEUCE_CORE_DIR HOME="$deck_bad_home" \
    sh "$deck_bad_pkg/threedeuce-deck.sh" install
  [ ! -d "$deck_bad_home/.local" ] && [ ! -d "$deck_bad_home/.config" ] ||
    deck_fail 'tampered package wrote into the home'

  deck_missing_pkg=$deck_dir/missing-entry-package
  cp -R "$deck_pkg" "$deck_missing_pkg"
  rm "$deck_missing_pkg/es_systems.threedeuce.xml"
  deck_missing_home=$deck_dir/missing-entry-home
  mkdir -p "$deck_missing_home"
  deck_refused 'package file missing: es_systems.threedeuce.xml' \
    'missing entry' \
    env -u THREEDEUCE_CORE -u THREEDEUCE_CORE_DIR HOME="$deck_missing_home" \
    sh "$deck_missing_pkg/threedeuce-deck.sh" install
  [ ! -d "$deck_missing_home/.local" ] && [ ! -d "$deck_missing_home/.config" ] ||
    deck_fail 'missing-entry package wrote into the home'

  echo "deck helper control: pass"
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
    compile_game
    compile_second
    compile_sector
    compile_exception
    "$cc" $strict_flags -fsyntax-only src/libretro_preview.c
    "$task_dir/boot_witness"
    "$task_dir/play_witness"
    "$task_dir/game_witness"
    "$task_dir/second_witness"
    "$task_dir/sector_witness"
    "$task_dir/exception_witness"
    trace_smoke
    if [ "$(uname -s)" = Darwin ]; then
      try_preview_control
    fi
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
  --game-quick)
    compile_game
    "$task_dir/game_witness" --quick
    game_fixture_pin
    game_fixture_pin_control
    ;;
  --second-quick)
    compile_second
    "$task_dir/second_witness" --quick
    second_fixture_pin
    second_fixture_pin_control
    ;;
  --sector-quick)
    compile_sector
    "$task_dir/sector_witness"
    ;;
  --exception-quick)
    compile_exception
    "$task_dir/exception_witness"
    ;;
  --try-check)
    compile_play
    compile_second
    try_preview_control
    ;;
  --deck-check)
    compile_play
    compile_second
    deck_helper_control
    ;;
  --write-play-fixture)
    if [ "$#" -ne 2 ]; then
      echo "usage: tools/check.sh --write-play-fixture OUTPUT" >&2
      exit 2
    fi
    compile_play
    "$task_dir/play_witness" --write-fixture "$2"
    ;;
  --write-game-fixture)
    if [ "$#" -ne 2 ]; then
      echo "usage: tools/check.sh --write-game-fixture OUTPUT" >&2
      exit 2
    fi
    compile_game
    "$task_dir/game_witness" --write-fixture "$2"
    ;;
  --write-second-fixture)
    if [ "$#" -ne 2 ]; then
      echo "usage: tools/check.sh --write-second-fixture OUTPUT" >&2
      exit 2
    fi
    compile_second
    "$task_dir/second_witness" --write-fixture "$2"
    ;;
  --write-stock-fixture)
    if [ "$#" -ne 2 ]; then
      echo "usage: tools/check.sh --write-stock-fixture OUTPUT" >&2
      exit 2
    fi
    compile_play
    "$task_dir/play_witness" --write-stock-fixture "$2"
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
    tools/check-firmware-boundary.sh --tree
    tools/check-firmware-boundary.sh --controls
    preview_limit_control
    checker_controls
    compile_witness
    compile_trace
    compile_play
    compile_game
    compile_second
    compile_sector
    compile_exception
    compile_libretro_sources
    "$cc" $strict_flags -fsyntax-only tools/measure-rtf.c
    "$task_dir/boot_witness"
    "$task_dir/play_witness"
    "$task_dir/game_witness"
    game_fixture_pin
    game_fixture_pin_control
    "$task_dir/second_witness"
    second_fixture_pin
    second_fixture_pin_control
    "$task_dir/sector_witness"
    "$task_dir/exception_witness"

    # Analysis and the trace transcripts run before the slower sanitizer pass,
    # so their failures show early.
    # Static analysis runs on the core and all host-side consumers. Analyzer
    # reports are confined to the task-owned temporary directory.
    for source in src/machine.c tests/boot_witness.c tests/play_witness.c \
      tests/game_witness.c tests/second_witness.c tests/sector_witness.c \
      tests/exception_witness.c \
      tools/trace-firmware.c \
      src/libretro_preview.c tests/libretro_preview_abi.c tools/measure-rtf.c; do
      analyze_source "$source"
    done
    trace_smoke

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
      -fsanitize=address,undefined src/machine.c tests/game_witness.c \
      -o "$task_dir/game_witness-sanitized"
    ASAN_OPTIONS=halt_on_error=1 \
      UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
      "$task_dir/game_witness-sanitized"
    # shellcheck disable=SC2086
    "$cc" $strict_flags -O1 -g -fno-omit-frame-pointer \
      -fsanitize=address,undefined src/machine.c tests/second_witness.c \
      -o "$task_dir/second_witness-sanitized"
    ASAN_OPTIONS=halt_on_error=1 \
      UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
      "$task_dir/second_witness-sanitized"
    # shellcheck disable=SC2086
    "$cc" $strict_flags -O1 -g -fno-omit-frame-pointer \
      -fsanitize=address,undefined src/machine.c tests/sector_witness.c \
      -o "$task_dir/sector_witness-sanitized"
    ASAN_OPTIONS=halt_on_error=1 \
      UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
      "$task_dir/sector_witness-sanitized"
    # The exception witness repeats the entry, return, presence and abort
    # controls under both sanitizers.
    # shellcheck disable=SC2086
    "$cc" $strict_flags -O1 -g -fno-omit-frame-pointer \
      -fsanitize=address,undefined src/machine.c tests/exception_witness.c \
      -o "$task_dir/exception_witness-sanitized"
    ASAN_OPTIONS=halt_on_error=1 \
      UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
      "$task_dir/exception_witness-sanitized"
    # The preview core and its ABI test, for the held frame, silence and
    # admission paths that only the adapter has.
    # shellcheck disable=SC2086
    "$cc" $strict_flags -O1 -g -fno-omit-frame-pointer \
      -fsanitize=address,undefined -fPIC -shared src/machine.c \
      src/libretro_preview.c -o "$task_dir/preview-sanitized.so"
    # shellcheck disable=SC2086
    "$cc" $strict_flags -O1 -g -fno-omit-frame-pointer \
      -fsanitize=address,undefined tests/libretro_preview_abi.c -ldl \
      -o "$task_dir/preview-abi-sanitized"
    "$task_dir/second_witness" --write-fixture "$task_dir/preview.td3diag"
    ASAN_OPTIONS=halt_on_error=1 \
      UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
      "$task_dir/preview-abi-sanitized" "$task_dir/preview-sanitized.so" \
      "$task_dir/preview.td3diag"

    trace_stock_control
    try_preview_control
    deck_helper_control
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
      check_transcript "tests/transcripts/kernel-$variant.txt" \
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
    echo "usage: tools/check.sh [--platform|--rtf|--boot-quick|--boot-trace-check|--play-quick|--game-quick|--second-quick|--sector-quick|--exception-quick|--try-check|--deck-check|--write-play-fixture OUTPUT|--write-game-fixture OUTPUT|--write-second-fixture OUTPUT|--write-stock-fixture OUTPUT|--write-sector-fixture OUTPUT]" >&2
    exit 2
    ;;
esac
