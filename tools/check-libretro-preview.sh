#!/bin/sh
set -eu

image_ref=tacoshell-retroarch-check:f446c14a995f
expected_image_id=sha256:626901615055841145ce50542f9351f3afe47f8029f603db058415cff10b1082
archive_name=threedeuce-libretro-linux-x86_64.tar.gz
receipt_name=receipt.json
core_name=threedeuce_libretro.so
info_name=threedeuce_libretro.info
fixture_name=threedeuce-diagnostic.td3diag
# W-5: the receipt's checks block must name exactly these keys, and each has a
# pass line the worker emits during qualification.
worker_expected_receipt_checks="installed_abi guest_startup_pixels fixture_refusal_and_neutral_controls withheld_A_negative_control corrupted_archive_refusal deck_helper_launch deck_helper_detect_path_free deck_helper_refusals stock_scrub package_firmware_boundary package_configured_path package_stock_opt_in_absent stock_admission_lines stock_refusal_lines glibc_ceiling_bound container_headroom_measured"
script_path=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)/check-libretro-preview.sh
script_dir=${script_path%/*}
# The gate sits beside this worker in both routes, so its path follows the
# worker's own resolved directory, never a repository path.
firmware_gate=$script_dir/check-firmware-boundary.sh

fail() {
  printf '%s\n' "$*" >&2
  exit 1
}

# One multiplier for both wall-time limits, for slow or translated hosts.
scale=${THREEDEUCE_TIMEOUT_SCALE:-1}
case "$scale" in
  [1-9]|10) ;;
  *) fail "THREEDEUCE_TIMEOUT_SCALE must be 1 to 10" ;;
esac
abi_limit=$((20 * scale))
startup_limit=$((45 * scale))

worker_build() {
  source_root=$1
  work_root=$2
  build_dir=$work_root/build
  stage_dir=$work_root/package
  mkdir -p "$build_dir" "$stage_dir"
  actual_header_sha=$(sha256sum "$source_root/third_party/libretro/libretro.h" | awk '{print $1}')
  [ "$actual_header_sha" = bd3398d29c3763d18617087020ff56b5450a48a63123403a4b674f8e79947acb ] ||
    fail "Pinned libretro.h digest mismatch"

  strict_flags='-std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Wstrict-prototypes -Werror'
  # Intentional word splitting supplies the fixed compiler flag list.
  # shellcheck disable=SC2086
  gcc $strict_flags -O2 -fPIC -fvisibility=hidden -shared \
    "$source_root/src/machine.c" "$source_root/src/libretro_preview.c" \
    -o "$build_dir/$core_name"
  # Intentional word splitting supplies the fixed compiler flag list.
  # shellcheck disable=SC2086
  gcc $strict_flags -O2 "$source_root/src/machine.c" \
    "$source_root/tests/second_witness.c" -o "$build_dir/second_witness"
  "$build_dir/second_witness" --write-fixture "$build_dir/$fixture_name"
  actual_fixture_sha=$(sha256sum "$build_dir/$fixture_name" | awk '{print $1}')
  [ "$actual_fixture_sha" = 5f8d06a184d49aaa9a2023dc2cc6177a62a57f087b0fe40300bdb8f271a21681 ] ||
    fail "Authored fixture digest mismatch"

  cp "$build_dir/$core_name" "$stage_dir/$core_name"
  cp "$source_root/packaging/$info_name" "$stage_dir/$info_name"
  cp "$build_dir/$fixture_name" "$stage_dir/$fixture_name"
  cp "$source_root/tools/deck-preview.sh" "$stage_dir/threedeuce-deck.sh"
  chmod 755 "$stage_dir/threedeuce-deck.sh"
  cp "$source_root/packaging/es_systems.threedeuce.xml" \
    "$stage_dir/es_systems.threedeuce.xml"
  cp "$source_root/docs/libretro-preview.md" "$stage_dir/INSTALL.md"
  (cd "$stage_dir" && sha256sum "$core_name" "$info_name" "$fixture_name" \
    threedeuce-deck.sh es_systems.threedeuce.xml INSTALL.md > SHA256SUMS)
  tar -czf "$work_root/$archive_name" -C "$stage_dir" \
    "$core_name" "$info_name" "$fixture_name" threedeuce-deck.sh \
    es_systems.threedeuce.xml INSTALL.md SHA256SUMS
}

worker_validate_archive() {
  archive_path=$1
  extract_dir=$2
  expected_archive_sha=${3:-}
  archive_sha_before=$(sha256sum "$archive_path" | awk '{print $1}')
  if [ -n "$expected_archive_sha" ] &&
      [ "$archive_sha_before" != "$expected_archive_sha" ]; then
    printf '%s\n' "package digest mismatch before extraction" >&2
    return 1
  fi
  if ! python3 - "$archive_path" <<'PY'
import sys
import tarfile

expected = {
    "threedeuce_libretro.so",
    "threedeuce_libretro.info",
    "threedeuce-diagnostic.td3diag",
    "threedeuce-deck.sh",
    "es_systems.threedeuce.xml",
    "INSTALL.md",
    "SHA256SUMS",
}
try:
    with tarfile.open(sys.argv[1], "r:gz") as archive:
        members = archive.getmembers()
        names = [member.name for member in members]
        if len(names) != len(expected) or set(names) != expected:
            raise ValueError("archive member list differs from the seven-file allowlist")
        if not all(member.isfile() for member in members):
            raise ValueError("archive contains a non-regular member")
        if any(member.size > 1048576 for member in members):
            raise ValueError("archive member exceeds the size bound")
except (OSError, tarfile.TarError, ValueError) as error:
    print("invalid package archive: " + str(error), file=sys.stderr)
    sys.exit(1)
PY
  then
    return 1
  fi
  mkdir -p "$extract_dir"
  tar --no-same-owner --no-same-permissions -xzf "$archive_path" -C "$extract_dir"
  (cd "$extract_dir" && \
    sha256sum "$core_name" "$info_name" "$fixture_name" threedeuce-deck.sh \
      es_systems.threedeuce.xml INSTALL.md | \
    cmp -s SHA256SUMS -) || fail "Package manifest does not exactly match the six payload files"
  [ -f "$extract_dir/$core_name" ] && [ -f "$extract_dir/$info_name" ] &&
    [ -f "$extract_dir/$fixture_name" ] && [ -f "$extract_dir/INSTALL.md" ] &&
    [ -f "$extract_dir/threedeuce-deck.sh" ] &&
    [ -f "$extract_dir/es_systems.threedeuce.xml" ] ||
    fail "Package member is missing after extraction"
  # The size bound reads the extracted content, not the compressed archive.
  for member_path in "$extract_dir"/*; do
    [ -f "$member_path" ] || continue
    member_size=$(wc -c < "$member_path" | tr -d ' ')
    [ "$member_size" -le 1048576 ] || fail "archive member exceeds the size bound"
  done
  # The digest is this function's stdout return value, so gate lines go to
  # stderr; a worker run that redirects stdout still shows them.
  printf '%s\n' "member size bound: pass" >&2
  # The git-free package scan: the size rule always, and the value rule only
  # with a supplied config. The container has no ignored .env and never
  # receives the owner's value.
  if ! "$firmware_gate" --package "$extract_dir" >&2; then
    fail "package firmware boundary: refused"
  fi
  printf '%s\n' "package firmware boundary: pass" >&2
  if ! python3 - "$extract_dir/es_systems.threedeuce.xml" <<'PY'
import sys
import xml.etree.ElementTree as ElementTree

try:
    root = ElementTree.parse(sys.argv[1]).getroot()
except (OSError, ElementTree.ParseError):
    sys.exit(1)
if root.tag != "systemList":
    sys.exit(1)
systems = root.findall("system")
if len(systems) != 1:
    sys.exit(1)
system = systems[0]


def text(name):
    element = system.find(name)
    if element is None or element.text is None:
        return ""
    return element.text


if text("name") != "threedeuce":
    sys.exit(1)
if "%ROMPATH%" not in text("path"):
    sys.exit(1)
if ".td3diag" not in text("extension"):
    sys.exit(1)
commands = system.findall("command")
if len(commands) != 1:
    sys.exit(1)
command_line = "".join(commands[0].itertext())
if command_line != "~/.local/bin/threedeuce-launch launch %ROM%":
    sys.exit(1)
PY
  then
    fail "ES-DE entry is not the authored system entry"
  fi
  printf '%s\n' "ES-DE entry: pass" >&2
  stock_mentions=0
  stock_unset=0
  while IFS= read -r shipped_line; do
    case "$shipped_line" in
      *THREEDEUCE_PREVIEW_STOCK*)
        stock_mentions=$((stock_mentions + 1))
        case "$shipped_line" in
          unset\ THREEDEUCE_PREVIEW_STOCK*) stock_unset=$((stock_unset + 1)) ;;
        esac
        ;;
    esac
  done < "$extract_dir/threedeuce-deck.sh"
  [ "$stock_mentions" = 1 ] && [ "$stock_unset" = 1 ] ||
    fail "shipped launch script carries a stock path"
  if grep -Eq -- '--stock' "$extract_dir/threedeuce-deck.sh"; then
    fail "shipped launch script carries a stock path"
  fi
  if grep -Eq '(^|[^A-Za-z0-9_])\.env([^A-Za-z0-9_]|$)' \
      "$extract_dir/threedeuce-deck.sh"; then
    fail "shipped launch script carries a stock path"
  fi
  printf '%s\n' "shipped script has no stock path: pass" >&2
  # The package-wide rule: no extracted member may carry an assignment of the
  # stock opt-in. The helper's unset line has no equals sign and stays legal,
  # so this is the package-wide form of the one-mention rule above.
  stock_assignment=0
  for member_path in "$extract_dir"/*; do
    [ -f "$member_path" ] || continue
    if grep -Fq 'THREEDEUCE_PREVIEW_STOCK=' "$member_path"; then
      stock_assignment=1
      break
    fi
  done
  [ "$stock_assignment" -eq 0 ] || fail "package carries the stock opt-in"
  printf '%s\n' "package stock opt-in absent: pass" >&2
  [ "$(basename "$extract_dir/$core_name" .so)" = \
    "$(basename "$extract_dir/$info_name" .info)" ] ||
    fail "Core and info basenames differ"
  grep -Fqx 'supported_extensions = "td3diag"' "$extract_dir/$info_name" ||
    fail "Core info does not declare the diagnostic extension"
  grep -Fq '69a4f0ea1e8aaf442ae4858f2e7f2b31a1776576' \
    "$extract_dir/INSTALL.md" || fail "Header source provenance is missing"
  grep -Fq 'bd3398d29c3763d18617087020ff56b5450a48a63123403a4b674f8e79947acb' \
    "$extract_dir/INSTALL.md" || fail "Header digest provenance is missing"
  grep -Fq '5f8d06a184d49aaa9a2023dc2cc6177a62a57f087b0fe40300bdb8f271a21681' \
    "$extract_dir/INSTALL.md" || fail "Fixture provenance is missing"
  grep -Fq '<core-dir>' "$extract_dir/INSTALL.md" &&
    grep -Fq '<roms-dir>' "$extract_dir/INSTALL.md" &&
    grep -qi 'flatpak' "$extract_dir/INSTALL.md" &&
    grep -qi 'native' "$extract_dir/INSTALL.md" &&
    grep -qi 'appimage' "$extract_dir/INSTALL.md" &&
    grep -Fq 'RetroPad A' "$extract_dir/INSTALL.md" &&
    grep -Fq 'Xbox B' "$extract_dir/INSTALL.md" ||
    fail "package note lacks the placement placeholders or an install kind"
  printf '%s\n' "package note: pass" >&2
  readelf -h "$extract_dir/$core_name" | grep -Eq 'Class:[[:space:]]+ELF64' ||
    fail "Core is not ELF64"
  readelf -h "$extract_dir/$core_name" | grep -Eq 'Machine:[[:space:]]+Advanced Micro Devices X86-64' ||
    fail "Core is not Linux x86-64"
  if nm -D --defined-only "$extract_dir/$core_name" | grep -Eq '[[:space:]]machine_'; then
    fail "Machine implementation symbols are visible in the ABI"
  fi
  actual_archive_sha_after=$(sha256sum "$archive_path" | awk '{print $1}')
  [ "$actual_archive_sha_after" = "$archive_sha_before" ] ||
    fail "Package digest changed while validating"
  printf '%s\n' "$archive_sha_before"
}

worker_build_abi_test() {
  source_root=$1
  work_root=$2
  mkdir -p "$work_root/build"
  strict_flags='-std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Wstrict-prototypes -Werror'
  # Intentional word splitting supplies the fixed compiler flag list.
  # shellcheck disable=SC2086
  gcc $strict_flags -O2 "$source_root/tests/libretro_preview_abi.c" -ldl \
    -o "$work_root/build/libretro_preview_abi"
}

worker_run_abi() {
  source_root=$1
  work_root=$2
  extract_dir=$3
  worker_build_abi_test "$source_root" "$work_root"
  timeout --signal=TERM --kill-after=3s "${abi_limit}s" \
    "$work_root/build/libretro_preview_abi" \
    "$extract_dir/$core_name" "$extract_dir/$fixture_name"
  # The ABI binary exits non-zero if any sub-check fails, so these three pass
  # lines are reached only after the whole set holds. They give the receipt's
  # three ABI-derived checks a line the receipt self-check can find.
  printf '%s\n' "installed ABI: pass"
  printf '%s\n' "fixture refusal and neutral controls: pass"
  printf '%s\n' "withheld-input negative control: pass"
}

# The replay path (--worker-verify-package) never calls worker_build, so the
# authored stock witness it needs must be compiled here from the same source
# archive. Shaped like worker_build_abi_test.
worker_build_stock_witness() {
  source_root=$1
  work_root=$2
  mkdir -p "$work_root/build"
  strict_flags='-std=c11 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Wstrict-prototypes -Werror'
  # Intentional word splitting supplies the fixed compiler flag list.
  # shellcheck disable=SC2086
  gcc $strict_flags -O2 "$source_root/src/machine.c" \
    "$source_root/tests/play_witness.c" -o "$work_root/build/play_witness"
}

# True when its one argument carries no disclosed home value and no absolute
# home-directory path. The helper's own output is held to this; RetroArch's log
# legitimately names the installed core and is never passed here.
deck_text_is_path_free() {
  case "$1" in
    *"$deck_home"*) return 1 ;;
  esac
  if printf '%s\n' "$1" | grep -Eq '/(Users|home)/[A-Za-z0-9._-]+/'; then
    return 1
  fi
  return 0
}

# Assert one refusal: exit 2, the exact fixed message, a path-free message and
# no frontend log, so the refusal happened before any launch.
deck_assert_refusal() { # NAME MESSAGE OUTPUT_LOG STATUS FRONTEND_LOG
  deck_refusal_name=$1
  deck_refusal_message=$2
  deck_refusal_output=$3
  deck_refusal_status=$4
  deck_refusal_frontend=$5
  [ "$deck_refusal_status" -eq 2 ] ||
    fail "Deck helper refusal exited $deck_refusal_status, not 2: $deck_refusal_name"
  grep -Fqx "$deck_refusal_message" "$deck_refusal_output" ||
    fail "Deck helper refusal message changed: $deck_refusal_name"
  deck_text_is_path_free "$(cat "$deck_refusal_output")" ||
    fail "helper output disclosed a home path"
  [ ! -e "$deck_refusal_frontend" ] ||
    fail "a frontend ran after a refusal: $deck_refusal_name"
  printf 'deck helper refusal: %s refused\n' "$deck_refusal_name"
}

# DECK-03: detect, four refusals, a recovery launch and the stock scrub through
# the helper installed in the task-local home above.
worker_run_deck_controls() {
  extract_dir=$1
  work_root=$2
  task_home=$3
  runtime_dir=$work_root/runtime
  config_path=$runtime_dir/retroarch.cfg
  launcher=$task_home/.local/bin/threedeuce-launch
  content=$task_home/.local/share/threedeuce/$fixture_name
  entry=$task_home/.local/share/threedeuce/es_systems.threedeuce.xml
  installed_core=$task_home/.config/retroarch/cores/$core_name
  rom_copy=$task_home/ROMs/threedeuce/$fixture_name

  [ -f "$installed_core" ] ||
    installed_core=$task_home/.var/app/org.libretro.RetroArch/config/retroarch/cores/$core_name
  [ -f "$rom_copy" ] ||
    rom_copy=$task_home/Emulation/roms/threedeuce/$fixture_name
  [ -f "$installed_core" ] ||
    fail "Deck helper did not install the core into the task-local home"
  [ -f "$content" ] || fail "Deck helper did not install the authored content"
  [ -f "$entry" ] || fail "Deck helper did not keep the ES-DE entry with its data"
  [ -x "$launcher" ] || fail "Deck helper did not install an executable launcher"
  [ -f "$rom_copy" ] ||
    fail "Deck helper did not copy the authored content under the ROM directory"

  deck_home=$task_home
  if deck_text_is_path_free "$deck_home/diagnostics"; then
    fail "path-free control accepted a planted home path"
  fi
  deck_text_is_path_free "detect: install kinds and yes/no only, no paths" ||
    fail "path-free control refused a fixed line"
  printf '%s\n' "path-free control: pass"

  # The install and first launch output are held to the same rule as detect.
  deck_text_is_path_free "$(cat "$runtime_dir/helper-install.log")" ||
    fail "helper output disclosed a home path"
  deck_text_is_path_free "$(cat "$runtime_dir/helper-launch.log")" ||
    fail "helper output disclosed a home path"

  detect_output=$runtime_dir/helper-detect.log
  if env HOME="$task_home" sh "$extract_dir/threedeuce-deck.sh" detect \
      > "$detect_output" 2>&1; then
    :
  else
    tail -n 100 "$detect_output" >&2 || true
    fail "Deck helper detect failed"
  fi
  for detect_key in retroarch-flatpak retroarch-native-on-path \
      retroarch-native-core-dir esde-data-dir threedeuce-core-installed; do
    grep -q "^$detect_key: " "$detect_output" ||
      fail "Deck helper detect lost the $detect_key line"
  done
  grep -qx 'retroarch-native-on-path: yes' "$detect_output" ||
    fail "Deck helper detect did not find RetroArch on PATH"
  deck_text_is_path_free "$(cat "$detect_output")" ||
    fail "helper output disclosed a home path"
  printf '%s\n' "deck helper detect: pass"

  # 1. Launch with the core moved aside.
  mv "$installed_core" "$runtime_dir/refused-core.kept"
  deck_status=0
  deck_output=$runtime_dir/refusal-missing-core.log
  deck_frontend=$runtime_dir/refusal-missing-core-retroarch.log
  rm -f "$deck_frontend"
  env HOME="$task_home" sh "$launcher" launch "$content" --config "$config_path" \
    --log-file "$deck_frontend" --max-frames 2 > "$deck_output" 2>&1 ||
    deck_status=$?
  deck_assert_refusal missing-core 'core refused: not installed (run install)' \
    "$deck_output" "$deck_status" "$deck_frontend"
  mv "$runtime_dir/refused-core.kept" "$installed_core"

  # 2. A 1 MiB file under the authored name.
  head -c 1048576 /dev/zero > "$runtime_dir/wrong.td3diag"
  deck_status=0
  deck_output=$runtime_dir/refusal-wrong-size.log
  deck_frontend=$runtime_dir/refusal-wrong-size-retroarch.log
  rm -f "$deck_frontend"
  env HOME="$task_home" sh "$launcher" launch "$runtime_dir/wrong.td3diag" \
    --config "$config_path" --log-file "$deck_frontend" --max-frames 2 \
    > "$deck_output" 2>&1 || deck_status=$?
  deck_assert_refusal wrong-size 'content refused: not the authored image size' \
    "$deck_output" "$deck_status" "$deck_frontend"

  # 3. An authored-size file with another extension.
  head -c 524288 /dev/zero > "$runtime_dir/wrong.bin"
  deck_status=0
  deck_output=$runtime_dir/refusal-wrong-extension.log
  deck_frontend=$runtime_dir/refusal-wrong-extension-retroarch.log
  rm -f "$deck_frontend"
  env HOME="$task_home" sh "$launcher" launch "$runtime_dir/wrong.bin" \
    --config "$config_path" --log-file "$deck_frontend" --max-frames 2 \
    > "$deck_output" 2>&1 || deck_status=$?
  deck_assert_refusal wrong-extension 'content refused: not a .td3diag file' \
    "$deck_output" "$deck_status" "$deck_frontend"

  # 4. A copied package with one byte appended to the core, into a fresh home.
  refused_package=$runtime_dir/refused-package
  refused_home=$runtime_dir/refused-home
  rm -rf "$refused_package" "$refused_home"
  cp -R "$extract_dir" "$refused_package"
  mkdir -p "$refused_home"
  printf 'x' >> "$refused_package/$core_name"
  deck_status=0
  deck_output=$runtime_dir/refusal-tampered-package.log
  deck_frontend=$runtime_dir/refusal-tampered-package-frontend.log
  rm -f "$deck_frontend"
  env HOME="$refused_home" sh "$refused_package/threedeuce-deck.sh" install \
    > "$deck_output" 2>&1 || deck_status=$?
  deck_assert_refusal tampered-package \
    'package manifest does not match; nothing installed' \
    "$deck_output" "$deck_status" "$deck_frontend"
  [ ! -e "$refused_home/.config/retroarch/cores/$core_name" ] ||
    fail "Refused package install wrote a core file"
  [ ! -e "$refused_home/.local/share/threedeuce/$fixture_name" ] ||
    fail "Refused package install wrote a content file"
  [ ! -e "$refused_home/.local/bin/threedeuce-launch" ] ||
    fail "Refused package install wrote a launcher"
  printf '%s\n' "deck helper refusals: pass"

  # The authored launch still passes with the core restored.
  recovery_output=$runtime_dir/helper-recovery.log
  recovery_frontend=$runtime_dir/helper-recovery-retroarch.log
  rm -f "$recovery_frontend"
  if env HOME="$task_home" \
      XDG_CONFIG_HOME="$runtime_dir/xdg/config" \
      XDG_DATA_HOME="$runtime_dir/xdg/data" \
      XDG_CACHE_HOME="$runtime_dir/xdg/cache" \
      XDG_STATE_HOME="$runtime_dir/xdg/state" \
      XDG_RUNTIME_DIR="$runtime_dir/xdg/runtime" \
      LIBGL_ALWAYS_SOFTWARE=1 \
      timeout --signal=TERM --kill-after=3s "${startup_limit}s" \
      xvfb-run -a -s '-screen 0 1024x768x24 -nolisten tcp' \
      sh "$launcher" launch "$content" --verbose --config "$config_path" \
      --log-file "$recovery_frontend" --max-frames 12 \
      > "$recovery_output" 2>&1; then
    :
  else
    tail -n 100 "$recovery_output" >&2 || true
    fail "Deck helper recovery launch failed"
  fi
  grep -Fq 'THREEDEUCE_STARTUP frame=blue tick=208542' "$recovery_frontend" ||
    fail "Deck helper recovery launch did not expose the authored marker"
  deck_text_is_path_free "$(cat "$recovery_output")" ||
    fail "helper output disclosed a home path"
  printf '%s\n' "deck helper recovery: pass"

  # The stock opt-in is exported only into this one subprocess; the helper
  # unsets it, and the authored run still reaches the marker.
  scrub_output=$runtime_dir/stock-scrub.log
  scrub_frontend=$runtime_dir/stock-scrub-retroarch.log
  rm -f "$scrub_frontend"
  if env HOME="$task_home" THREEDEUCE_PREVIEW_STOCK=1 \
      XDG_CONFIG_HOME="$runtime_dir/xdg/config" \
      XDG_DATA_HOME="$runtime_dir/xdg/data" \
      XDG_CACHE_HOME="$runtime_dir/xdg/cache" \
      XDG_STATE_HOME="$runtime_dir/xdg/state" \
      XDG_RUNTIME_DIR="$runtime_dir/xdg/runtime" \
      LIBGL_ALWAYS_SOFTWARE=1 \
      timeout --signal=TERM --kill-after=3s "${startup_limit}s" \
      xvfb-run -a -s '-screen 0 1024x768x24 -nolisten tcp' \
      sh "$launcher" launch "$content" --verbose --config "$config_path" \
      --log-file "$scrub_frontend" --max-frames 2 \
      > "$scrub_output" 2>&1; then
    :
  else
    tail -n 100 "$scrub_output" >&2 || true
    fail "Stock scrub run failed"
  fi
  if grep -Fq 'THREEDEUCE_STARTUP frame=blue tick=208542' "$scrub_frontend"; then
    :
  else
    printf '%s\n' "Stock scrub marker missing; helper output follows:" >&2
    tail -n 100 "$scrub_output" >&2 || true
    fail "Stock scrub run did not expose the authored marker"
  fi
  deck_text_is_path_free "$(cat "$scrub_output")" ||
    fail "helper output disclosed a home path"
  printf '%s\n' "stock scrub: pass"
}

glibc_bound=2.17
# The documented ceiling for the shipped core. Both the measured and the
# receipt value are compared to it, so a re-measured value cannot drift.
glibc_expected_ceiling=GLIBC_2.14
glibc_bound_major=
glibc_bound_minor=
set_glibc_bound() {
  glibc_bound=$1
  glibc_bound_major=${glibc_bound%%.*}
  glibc_bound_minor=${glibc_bound#*.}
}
set_glibc_bound "$glibc_bound"

# The highest glibc symbol version the core needs, from the union of its
# version requirements and its dynamic symbols.
worker_glibc_ceiling() {
  ceiling_core=$1
  ceiling_version=$(
    {
      readelf --version-info "$ceiling_core" 2>/dev/null || true
      readelf --dyn-syms --wide "$ceiling_core" 2>/dev/null || true
    } | grep -oE 'GLIBC_[0-9]+(\.[0-9]+)+' | sort -uV | tail -n 1
  )
  [ -n "$ceiling_version" ] || fail "core symbol versions are unreadable"
  printf '%s\n' "$ceiling_version"
}

worker_glibc_within_bound() {
  bound_version=$1
  [ -n "$bound_version" ] || fail "core symbol versions are unreadable"
  bound_numbers=${bound_version#GLIBC_}
  case "$bound_numbers" in
    [0-9]*.[0-9]*) ;;
    *) fail "core needs a symbol version above the container bound" ;;
  esac
  printf '%s\n' "$bound_numbers" | awk -F. \
    -v bound_major="$glibc_bound_major" -v bound_minor="$glibc_bound_minor" '
    { if ($1 + 0 > bound_major + 0 ||
          ($1 + 0 == bound_major + 0 && $2 + 0 > bound_minor + 0)) exit 1 }
  ' || fail "core needs a symbol version above the container bound"
}

worker_glibc_control() {
  worker_glibc_within_bound GLIBC_2.14 > /dev/null 2>&1 ||
    fail "glibc control refused the measured ceiling form"
  if (worker_glibc_within_bound GLIBC_2.34) > /dev/null 2>&1; then
    fail "glibc control accepted GLIBC_2.34"
  fi
  if (worker_glibc_within_bound "") > /dev/null 2>&1; then
    fail "glibc control accepted an empty version"
  fi
  # The enforced bound follows the single glibc_bound value: lower it and the
  # same measured form is refused.
  saved_glibc_bound=$glibc_bound
  set_glibc_bound 2.13
  if (worker_glibc_within_bound GLIBC_2.14) > /dev/null 2>&1; then
    fail "glibc control did not follow the configured bound"
  fi
  set_glibc_bound "$saved_glibc_bound"
  printf '%s\n' "glibc control: pass"
}

# Accept exactly one NEEDED entry, libc.so.6, from readelf -d on standard
# input. Any other library, or an empty set, fails.
worker_needed_contract() {
  needed_list=$(awk '
    /NEEDED/ {
      entry = $0
      sub(/.*\[/, "", entry)
      sub(/\].*/, "", entry)
      print entry
    }
  ')
  needed_count=$(printf '%s\n' "$needed_list" | grep -c . || true)
  [ "$needed_count" -eq 1 ] || fail "core needs an unexpected library set"
  [ "$needed_list" = libc.so.6 ] || fail "core needs an unexpected library set"
}

# Both directions of the NEEDED contract, on synthetic readelf -d lines.
worker_needed_control() {
  printf '%s\n' \
    ' 0x0000000000000001 (NEEDED)             Shared library: [libc.so.6]' |
    worker_needed_contract ||
    fail "needed libraries control refused libc.so.6 only"
  if printf '%s\n' \
    ' 0x0000000000000001 (NEEDED)             Shared library: [libc.so.6]' \
    ' 0x0000000000000002 (NEEDED)             Shared library: [libm.so.6]' |
    worker_needed_contract > /dev/null 2>&1; then
    fail "needed libraries control accepted an extra library"
  fi
  if printf '' | worker_needed_contract > /dev/null 2>&1; then
    fail "needed libraries control accepted an empty set"
  fi
  printf '%s\n' "needed libraries control: pass"
}

# Frames per second between two cumulative frame counts and two monotonic
# timestamps. Refuses equal or reversed timestamps and a non-positive delta.
worker_headroom_fps() {
  fps_first_frames=$1
  fps_second_frames=$2
  fps_first_time=$3
  fps_second_time=$4
  printf '%s %s %s %s\n' "$fps_first_frames" "$fps_second_frames" \
    "$fps_first_time" "$fps_second_time" |
    awk '
      {
        frame_delta = $2 - $1
        time_delta = $4 - $3
        if (frame_delta <= 0 || time_delta <= 0) exit 1
        printf "%.2f\n", frame_delta / time_delta
      }
    ' || fail "container headroom is not measurable"
}

worker_headroom_control() {
  if (worker_headroom_fps 1200 2400 10 20) > /dev/null 2>&1; then
    :
  else
    fail "headroom control refused a plausible pair"
  fi
  if (worker_headroom_fps 1200 2400 10 10) > /dev/null 2>&1; then
    fail "headroom control accepted equal timestamps"
  fi
  if (worker_headroom_fps 1200 2400 20 10) > /dev/null 2>&1; then
    fail "headroom control accepted reversed timestamps"
  fi
  if (worker_headroom_fps 1200 1200 10 20) > /dev/null 2>&1; then
    fail "headroom control accepted a zero frame delta"
  fi
  # The own-duration call passes a zero first frame count and one run's own
  # start and finish.
  if (worker_headroom_fps 0 2400 10 20) > /dev/null 2>&1; then
    :
  else
    fail "headroom control refused the own-duration call shape"
  fi
  printf '%s\n' "headroom control: pass"
}

worker_headroom_figure_is_positive() {
  figure=$1
  printf '%s\n' "$figure" | grep -Eq '^[0-9]+(\.[0-9]+)?$' || return 1
  printf '%s\n' "$figure" | awk '{ exit !($1 + 0 > 0) }'
}

receipt_ceiling_matches() {
  recorded=$1
  measured=$2
  [ -n "$recorded" ] || return 1
  [ "$recorded" = "$measured" ]
}

worker_receipt_comparison_control() {
  receipt_ceiling_matches GLIBC_2.14 GLIBC_2.14 ||
    fail "receipt comparison control refused equal versions"
  if receipt_ceiling_matches GLIBC_2.14 GLIBC_2.17; then
    fail "receipt comparison control accepted a differing version"
  fi
  if receipt_ceiling_matches "" GLIBC_2.14; then
    fail "receipt comparison control accepted a missing value"
  fi
  if worker_headroom_figure_is_positive "not-a-number"; then
    fail "receipt comparison control accepted a non-numeric figure"
  fi
  if worker_headroom_figure_is_positive "0"; then
    fail "receipt comparison control accepted a zero figure"
  fi
  printf '%s\n' "receipt comparison control: pass"
}

# One bounded paced run, timed with python3's monotonic clock. Each run carries
# its own limit derived from its frame count, independent of the startup limit.
deck_run_paced() { # FRAMES OUTPUT_LOG FRONTEND_LOG HOME RUNTIME_DIR CONFIG
  paced_frames=$1
  paced_output=$2
  paced_frontend=$3
  paced_home=$4
  paced_runtime=$5
  paced_config=$6
  paced_limit=$(( (60 + paced_frames / 30) * scale ))
  rm -f "$paced_frontend"
  paced_started=$(python3 -c 'import time; print("%.6f" % time.monotonic())')
  if env HOME="$paced_home" \
      XDG_CONFIG_HOME="$paced_runtime/xdg/config" \
      XDG_DATA_HOME="$paced_runtime/xdg/data" \
      XDG_CACHE_HOME="$paced_runtime/xdg/cache" \
      XDG_STATE_HOME="$paced_runtime/xdg/state" \
      XDG_RUNTIME_DIR="$paced_runtime/xdg/runtime" \
      LIBGL_ALWAYS_SOFTWARE=1 \
      timeout --signal=TERM --kill-after=3s "${paced_limit}s" \
      xvfb-run -a -s '-screen 0 1024x768x24 -nolisten tcp' \
      sh "$paced_home/.local/bin/threedeuce-launch" launch \
      "$paced_home/.local/share/threedeuce/$fixture_name" \
      --verbose --config "$paced_config" --log-file "$paced_frontend" \
      --max-frames "$paced_frames" > "$paced_output" 2>&1; then
    :
  else
    tail -n 100 "$paced_output" >&2 || true
    fail "Paced container run of $paced_frames frames did not finish"
  fi
  paced_finished=$(python3 -c 'import time; print("%.6f" % time.monotonic())')
  grep -Fq 'THREEDEUCE_STARTUP frame=blue tick=208542' "$paced_frontend" ||
    fail "Paced container run of $paced_frames frames lost the authored marker"
  deck_home=$paced_home
  deck_text_is_path_free "$(cat "$paced_output")" ||
    fail "helper output disclosed a home path"
}

# A quick, warm run at 1200 frames, then a measured 2400-frame run. The figure
# is the measured run's own frame count over its own monotonic interval, so no
# inter-run gap is folded in.
worker_measure_headroom() {
  measure_home=$1
  measure_runtime=$2
  measure_config=$3
  deck_run_paced 1200 "$measure_runtime/headroom-1200.log" \
    "$measure_runtime/headroom-1200-retroarch.log" "$measure_home" \
    "$measure_runtime" "$measure_config"
  deck_run_paced 2400 "$measure_runtime/headroom-2400.log" \
    "$measure_runtime/headroom-2400-retroarch.log" "$measure_home" \
    "$measure_runtime" "$measure_config"
  headroom_fps=$(worker_headroom_fps 0 "$paced_frames" "$paced_started" "$paced_finished")
  measured_headroom_fps=$headroom_fps
  printf '%s\n' "container headroom measured: pass"
  printf 'container headroom fps: %s\n' "$headroom_fps"
  printf '%s\n' "container headroom label: container headroom, not Deck pacing"
}

worker_run_deck_measurements() {
  measure_extract_dir=$1
  measure_work_root=$2
  measure_runtime=$measure_work_root/runtime
  measured_glibc_ceiling=$(worker_glibc_ceiling "$measure_extract_dir/$core_name")
  worker_glibc_within_bound "$measured_glibc_ceiling"
  [ "$measured_glibc_ceiling" = "$glibc_expected_ceiling" ] ||
    fail "core ceiling differs from the documented $glibc_expected_ceiling"
  readelf -d "$measure_extract_dir/$core_name" | worker_needed_contract
  worker_glibc_control
  worker_needed_control
  printf 'glibc ceiling: %s\n' "$measured_glibc_ceiling"
  printf '%s\n' "glibc bound: pass"
  printf '%s\n' "needed libraries: pass"
  worker_headroom_control
  worker_receipt_comparison_control
  worker_measure_headroom "$measure_runtime/home" "$measure_runtime" \
    "$measure_runtime/retroarch.cfg"
}

worker_run_startup() {
  source_root=$1
  work_root=$2
  extract_dir=$3
  runtime_dir=$work_root/runtime
  mkdir -p "$runtime_dir/xdg/config" "$runtime_dir/xdg/data" \
    "$runtime_dir/xdg/cache" "$runtime_dir/xdg/state" \
    "$runtime_dir/system" "$runtime_dir/save" "$runtime_dir/state" \
    "$runtime_dir/log" "$runtime_dir/xdg/runtime"
  chmod 700 "$runtime_dir/xdg/runtime"
  config_path=$runtime_dir/retroarch.cfg
  log_path=$runtime_dir/retroarch.log
  cat > "$config_path" <<EOF
libretro_directory = "$extract_dir"
libretro_info_path = "$extract_dir"
system_directory = "$runtime_dir/system"
savefile_directory = "$runtime_dir/save"
savestate_directory = "$runtime_dir/state"
playlist_directory = "$runtime_dir/state"
content_history_path = "$runtime_dir/state/content_history.lpl"
log_dir = "$runtime_dir/log"
log_to_file = false
log_verbosity = true
libretro_log_level = 0
frontend_log_level = 0
core_updater_auto_backup = false
core_updater_show_experimental = false
video_driver = "gl"
video_threaded = false
video_vsync = false
video_fullscreen = false
video_scale = 3
video_windowed_fullscreen = false
audio_enable = true
audio_driver = "null"
network_cmd_enable = false
network_remote_enable = false
netplay_enable = false
config_save_on_exit = false
EOF
  if env XDG_CONFIG_HOME="$runtime_dir/xdg/config" \
      XDG_DATA_HOME="$runtime_dir/xdg/data" \
      XDG_CACHE_HOME="$runtime_dir/xdg/cache" \
      XDG_STATE_HOME="$runtime_dir/xdg/state" \
      XDG_RUNTIME_DIR="$runtime_dir/xdg/runtime" \
      LIBGL_ALWAYS_SOFTWARE=1 \
      timeout --signal=TERM --kill-after=3s "${startup_limit}s" \
      xvfb-run -a -s '-screen 0 1024x768x24 -nolisten tcp' \
      retroarch --verbose --config "$config_path" \
      --libretro "$extract_dir/$core_name" --max-frames 12 \
      "$extract_dir/$fixture_name" > "$log_path" 2>&1; then
    :
  else
    printf '%s\n' "RetroArch bounded startup failed; log follows:" >&2
    tail -n 100 "$log_path" >&2 || true
    fail "RetroArch did not reach the bounded frame limit"
  fi
  if grep -Fq 'THREEDEUCE_STARTUP frame=blue tick=208542' "$log_path"; then
    printf '%s\n' "RetroArch guest startup marker: pass"
  else
    tail -n 100 "$log_path" >&2 || true
    fail "RetroArch did not expose the pixel-verified guest startup marker"
  fi

  # The installed path: extract, install into a task-local home, then launch the
  # installed content through the installed launcher. The helper's own output and
  # RetroArch's log are kept apart, so only the helper's output is held path-free.
  task_home=$runtime_dir/home
  mkdir -p "$task_home"
  helper_install_log=$runtime_dir/helper-install.log
  if env HOME="$task_home" sh "$extract_dir/threedeuce-deck.sh" install \
      > "$helper_install_log" 2>&1; then
    printf '%s\n' "deck helper install: pass"
  else
    tail -n 100 "$helper_install_log" >&2 || true
    fail "Deck helper refused the intact package"
  fi
  launcher=$task_home/.local/bin/threedeuce-launch
  installed_content=$task_home/.local/share/threedeuce/$fixture_name
  [ -f "$launcher" ] && [ -x "$launcher" ] ||
    fail "Deck helper did not install an executable launcher"
  [ -f "$installed_content" ] ||
    fail "Deck helper did not install the authored content"
  helper_log=$runtime_dir/helper-launch.log
  frontend_log=$runtime_dir/helper-retroarch.log
  rm -f "$frontend_log"
  if env HOME="$task_home" \
      XDG_CONFIG_HOME="$runtime_dir/xdg/config" \
      XDG_DATA_HOME="$runtime_dir/xdg/data" \
      XDG_CACHE_HOME="$runtime_dir/xdg/cache" \
      XDG_STATE_HOME="$runtime_dir/xdg/state" \
      XDG_RUNTIME_DIR="$runtime_dir/xdg/runtime" \
      LIBGL_ALWAYS_SOFTWARE=1 \
      timeout --signal=TERM --kill-after=3s "${startup_limit}s" \
      xvfb-run -a -s '-screen 0 1024x768x24 -nolisten tcp' \
      sh "$launcher" launch "$installed_content" --verbose \
      --config "$config_path" --log-file "$frontend_log" --max-frames 12 \
      > "$helper_log" 2>&1; then
    :
  else
    tail -n 100 "$helper_log" >&2 || true
    fail "Installed launcher did not reach the bounded frame limit"
  fi
  if grep -Fq 'THREEDEUCE_STARTUP frame=blue tick=208542' "$frontend_log"; then
    printf '%s\n' "deck helper launch: pass"
  else
    fail "Installed launcher did not expose the pixel-verified guest startup marker"
  fi
  if grep -Fq "$task_home" "$helper_log" "$helper_install_log"; then
    fail "Deck helper output disclosed the task-local home path"
  fi
  printf '%s\n' "deck helper output carries no home path"

  worker_run_deck_controls "$extract_dir" "$work_root" "$task_home"
  worker_run_stock_control "$source_root" "$extract_dir" "$work_root" \
    "$runtime_dir"
}

# Container proof of the stock admission contract, using authored stand-ins
# only. The opt-in reaches the extracted core through one env invocation; the
# package never carries it. Only the adapter's THREEDEUCE_ lines are held
# path-free; RetroArch's own log names the core and content by design.
worker_run_stock_control() {
  stock_source_root=$1
  stock_extract_dir=$2
  stock_work_root=$3
  stock_runtime_dir=$4
  stock_witness=$stock_work_root/build/play_witness
  stock_config=$stock_runtime_dir/retroarch.cfg
  stock_fixture=$stock_runtime_dir/stock.td3diag
  if [ ! -x "$stock_witness" ]; then
    worker_build_stock_witness "$stock_source_root" "$stock_work_root"
  fi
  "$stock_witness" --write-stock-fixture "$stock_fixture" ||
    fail "The authored stock witness could not write its stand-in"

  # (a) Opted in: the authored 1 MiB image is admitted and the first guest
  # stop is reachable within the frame limit.
  stock_log=$stock_runtime_dir/stock-admission.log
  if env THREEDEUCE_PREVIEW_STOCK=1 \
      XDG_CONFIG_HOME="$stock_runtime_dir/xdg/config" \
      XDG_DATA_HOME="$stock_runtime_dir/xdg/data" \
      XDG_CACHE_HOME="$stock_runtime_dir/xdg/cache" \
      XDG_STATE_HOME="$stock_runtime_dir/xdg/state" \
      XDG_RUNTIME_DIR="$stock_runtime_dir/xdg/runtime" \
      LIBGL_ALWAYS_SOFTWARE=1 \
      timeout --signal=TERM --kill-after=3s "${startup_limit}s" \
      xvfb-run -a -s '-screen 0 1024x768x24 -nolisten tcp' \
      retroarch --verbose --config "$stock_config" \
      --libretro "$stock_extract_dir/$core_name" --max-frames 12 \
      "$stock_fixture" > "$stock_log" 2>&1; then
    :
  else
    tail -n 100 "$stock_log" >&2 || true
    fail "Stock admission control run did not finish"
  fi
  [ "$(grep -Fc 'THREEDEUCE_STOCK admitted size=1048576' "$stock_log")" -eq 1 ] ||
    fail "Stock admission control did not log exactly one start line"
  [ "$(grep -Fc 'THREEDEUCE_STOP reason=data-unmapped ' "$stock_log")" -eq 1 ] ||
    fail "Stock admission control did not log the first-stop line"
  stock_adapter_lines=$stock_runtime_dir/stock-adapter-lines
  grep -F 'THREEDEUCE_' "$stock_log" > "$stock_adapter_lines" || true
  if grep -Fq "$stock_runtime_dir" "$stock_adapter_lines" ||
      grep -Fq "$stock_extract_dir" "$stock_adapter_lines" ||
      grep -Eq '/(Users|home)/[A-Za-z0-9._-]+/' "$stock_adapter_lines"; then
    fail "An adapter stock diagnostic disclosed a path"
  fi
  printf '%s\n' "stock admission control: pass"

  # (b) Opt-in off: the same stand-in is refused on length, with no start line.
  # Either process exit status is accepted; the log is the record.
  stock_refusal_log=$stock_runtime_dir/stock-refusal.log
  env -u THREEDEUCE_PREVIEW_STOCK \
    XDG_CONFIG_HOME="$stock_runtime_dir/xdg/config" \
    XDG_DATA_HOME="$stock_runtime_dir/xdg/data" \
    XDG_CACHE_HOME="$stock_runtime_dir/xdg/cache" \
    XDG_STATE_HOME="$stock_runtime_dir/xdg/state" \
    XDG_RUNTIME_DIR="$stock_runtime_dir/xdg/runtime" \
    LIBGL_ALWAYS_SOFTWARE=1 \
    timeout --signal=TERM --kill-after=3s "${startup_limit}s" \
    xvfb-run -a -s '-screen 0 1024x768x24 -nolisten tcp' \
    retroarch --verbose --config "$stock_config" \
    --libretro "$stock_extract_dir/$core_name" --max-frames 2 \
    "$stock_fixture" > "$stock_refusal_log" 2>&1 || true
  [ "$(grep -Fc 'THREEDEUCE_ADMISSION invalid-length' "$stock_refusal_log")" -eq 1 ] ||
    fail "Stock refusal control did not refuse the stand-in on length"
  if grep -Fq 'THREEDEUCE_STOCK admitted' "$stock_refusal_log"; then
    fail "Stock refusal control admitted the stand-in without the opt-in"
  fi
  printf '%s\n' "stock refusal control: pass"

  # (c) Wrong size: 524289 bytes is neither the authored nor the firmware size.
  stock_wrong_fixture=$stock_runtime_dir/stock-wrong-size.td3diag
  head -c 524289 /dev/zero > "$stock_wrong_fixture"
  stock_size_log=$stock_runtime_dir/stock-size-refusal.log
  env -u THREEDEUCE_PREVIEW_STOCK \
    XDG_CONFIG_HOME="$stock_runtime_dir/xdg/config" \
    XDG_DATA_HOME="$stock_runtime_dir/xdg/data" \
    XDG_CACHE_HOME="$stock_runtime_dir/xdg/cache" \
    XDG_STATE_HOME="$stock_runtime_dir/xdg/state" \
    XDG_RUNTIME_DIR="$stock_runtime_dir/xdg/runtime" \
    LIBGL_ALWAYS_SOFTWARE=1 \
    timeout --signal=TERM --kill-after=3s "${startup_limit}s" \
    xvfb-run -a -s '-screen 0 1024x768x24 -nolisten tcp' \
    retroarch --verbose --config "$stock_config" \
    --libretro "$stock_extract_dir/$core_name" --max-frames 2 \
    "$stock_wrong_fixture" > "$stock_size_log" 2>&1 || true
  [ "$(grep -Fc 'THREEDEUCE_ADMISSION invalid-length' "$stock_size_log")" -eq 1 ] ||
    fail "Stock size control did not refuse the wrong-size stand-in on length"
  if grep -Fq 'THREEDEUCE_STOCK admitted' "$stock_size_log"; then
    fail "Stock size control admitted the wrong-size stand-in"
  fi
  printf '%s\n' "stock size control: pass"
}

worker_installed_checks() {
  source_root=$1
  work_root=$2
  extract_dir=$3
  checks=$4
  case "$checks" in
    abi) worker_run_abi "$source_root" "$work_root" "$extract_dir" ;;
    startup) worker_run_startup "$source_root" "$work_root" "$extract_dir" ;;
    both)
      worker_run_abi "$source_root" "$work_root" "$extract_dir"
      worker_run_startup "$source_root" "$work_root" "$extract_dir"
      ;;
    *) fail "Internal error: unknown installed check set" ;;
  esac
}

worker_corruption_control() {
  work_root=$1
  expected_sha=$2
  source_archive=$3
  bad_copy=$work_root/corrupted-package.tar.gz
  cp "$source_archive" "$bad_copy"
  printf 'x' >> "$bad_copy"
  if worker_validate_archive "$bad_copy" "$work_root/corrupt-extract" "$expected_sha"; then
    fail "Corrupted package unexpectedly passed digest validation"
  fi
  [ ! -d "$work_root/corrupt-extract" ] ||
    fail "Corrupted package was extracted before digest refusal"
  rm -f "$bad_copy"
  printf '%s\n' "Corrupted package control: refused before extraction"
}

# Five planted archives, each breaking one rule, must be refused with the named
# message before any file is installed; the unmodified archive must still pass.
worker_package_controls() {
  source_archive=$1
  extracted_package=$2
  work_root=$3
  control_root=$work_root/package-controls
  rm -rf "$control_root"
  mkdir -p "$control_root"

  if ! (worker_validate_archive "$source_archive" "$control_root/intact" \
      > /dev/null 2>&1); then
    fail "Package control: the intact archive was refused"
  fi

  # plant DIR: a fresh copy of the extracted package to break one rule in.
  plant() {
    rm -rf "$1"
    mkdir -p "$1"
    cp -R "$extracted_package"/. "$1"/
  }

  control_archive() { # PLANT_DIR ARCHIVE_FILE
    (cd "$1" && tar -czf "$2" "$core_name" "$info_name" "$fixture_name" \
      threedeuce-deck.sh es_systems.threedeuce.xml INSTALL.md SHA256SUMS)
  }

  control_manifest() { # PLANT_DIR
    (cd "$1" && sha256sum "$core_name" "$info_name" "$fixture_name" \
      threedeuce-deck.sh es_systems.threedeuce.xml INSTALL.md > SHA256SUMS)
  }

  control_refused() { # ARCHIVE EXTRACT MESSAGE LINE
    control_archive_path=$1
    control_extract_dir=$2
    control_message=$3
    control_line=$4
    rm -rf "$control_extract_dir"
    if (worker_validate_archive "$control_archive_path" "$control_extract_dir") \
        > "$control_root/refusal.out" 2>&1; then
      fail "Package control accepted a planted archive: $control_line"
    fi
    grep -Fq "$control_message" "$control_root/refusal.out" ||
      fail "Package control refused with the wrong message: $control_line"
    printf '%s\n' "$control_line"
  }

  eighth_dir=$control_root/eighth
  plant "$eighth_dir"
  printf 'extra\n' > "$eighth_dir/extra-member"
  eighth_archive=$control_root/eighth-member.tar.gz
  (cd "$eighth_dir" && tar -czf "$eighth_archive" "$core_name" "$info_name" \
    "$fixture_name" threedeuce-deck.sh es_systems.threedeuce.xml INSTALL.md \
    SHA256SUMS extra-member)
  eighth_extract=$control_root/eighth-extract
  control_refused "$eighth_archive" "$eighth_extract" \
    "archive member list differs from the seven-file allowlist" \
    "package control: eighth-member refused"
  [ ! -d "$eighth_extract" ] ||
    fail "Package control extracted the eighth-member archive before refusal"

  oversized_dir=$control_root/oversized
  plant "$oversized_dir"
  head -c 1048577 /dev/zero > "$oversized_dir/$fixture_name"
  control_manifest "$oversized_dir"
  oversized_archive=$control_root/oversized-member.tar.gz
  control_archive "$oversized_dir" "$oversized_archive"
  control_refused "$oversized_archive" "$control_root/oversized-extract" \
    "archive member exceeds the size bound" \
    "package control: oversized-member refused"

  tampered_dir=$control_root/tampered
  plant "$tampered_dir"
  printf '#' >> "$tampered_dir/threedeuce-deck.sh"
  tampered_archive=$control_root/tampered-script.tar.gz
  control_archive "$tampered_dir" "$tampered_archive"
  control_refused "$tampered_archive" "$control_root/tampered-extract" \
    "Package manifest does not exactly match the six payload files" \
    "package control: tampered-script refused"

  wrong_entry_dir=$control_root/wrong-entry
  plant "$wrong_entry_dir"
  sed 's|<name>threedeuce</name>|<name>another-system</name>|' \
    "$wrong_entry_dir/es_systems.threedeuce.xml" \
    > "$wrong_entry_dir/es_systems.threedeuce.xml.changed"
  mv "$wrong_entry_dir/es_systems.threedeuce.xml.changed" \
    "$wrong_entry_dir/es_systems.threedeuce.xml"
  control_manifest "$wrong_entry_dir"
  wrong_entry_archive=$control_root/wrong-entry-name.tar.gz
  control_archive "$wrong_entry_dir" "$wrong_entry_archive"
  control_refused "$wrong_entry_archive" "$control_root/wrong-entry-extract" \
    "ES-DE entry is not the authored system entry" \
    "package control: wrong-entry-name refused"

  short_manifest_dir=$control_root/short-manifest
  plant "$short_manifest_dir"
  grep -v 'threedeuce-deck.sh' "$short_manifest_dir/SHA256SUMS" \
    > "$short_manifest_dir/SHA256SUMS.changed"
  mv "$short_manifest_dir/SHA256SUMS.changed" "$short_manifest_dir/SHA256SUMS"
  short_manifest_archive=$control_root/manifest-without-script.tar.gz
  control_archive "$short_manifest_dir" "$short_manifest_archive"
  control_refused "$short_manifest_archive" \
    "$control_root/short-manifest-extract" \
    "Package manifest does not exactly match the six payload files" \
    "package control: manifest-without-script refused"

  # The firmware boundary's two directions. A member of exactly 1 MiB differs
  # from the oversized control's 1048577 bytes, so each bound has its own proof.
  firmware_dir=$control_root/firmware-sized
  plant "$firmware_dir"
  head -c 1048576 /dev/zero > "$firmware_dir/$fixture_name"
  control_manifest "$firmware_dir"
  firmware_archive=$control_root/firmware-sized-member.tar.gz
  control_archive "$firmware_dir" "$firmware_archive"
  control_refused "$firmware_archive" "$control_root/firmware-sized-extract" \
    "package firmware boundary: refused" \
    "package control: firmware-sized-member refused"

  # A synthetic value, never the owner's: the gate refuses a member carrying it
  # and never echoes it, and the untouched package copy still passes.
  configured_config=$control_root/synthetic-config
  printf '%s\n' 'THREEDEUCE_FZ1_IMAGE=synthetic/firmware-image.bin' \
    > "$configured_config"
  synthetic_value=synthetic/firmware-image.bin
  configured_dir=$control_root/configured-path
  plant "$configured_dir"
  printf '%s\n' "$synthetic_value" >> "$configured_dir/$fixture_name"
  configured_output=$control_root/configured-path.out
  rm -f "$configured_output"
  if "$firmware_gate" --package "$configured_dir" \
      --env-file "$configured_config" > "$configured_output" 2>&1; then
    fail "Package control accepted a configured firmware path"
  fi
  grep -Fq 'A package member contains the configured firmware path.' \
    "$configured_output" ||
    fail "Package control refused the configured path with the wrong message"
  if grep -Fq "$synthetic_value" "$configured_output"; then
    fail "Package control output disclosed the configured value"
  fi
  clean_configured_dir=$control_root/configured-path-clean
  plant "$clean_configured_dir"
  if ! "$firmware_gate" --package "$clean_configured_dir" \
      --env-file "$configured_config" > /dev/null 2>&1; then
    fail "Package control refused the clean package with a configured value"
  fi
  printf '%s\n' "package control: configured-path refused"

  # The package-wide opt-in rule: an assignment in any member is refused, even
  # with a regenerated manifest. The helper's unset carries no assignment.
  stock_assignment_dir=$control_root/stock-assignment
  plant "$stock_assignment_dir"
  printf '%s\n' 'THREEDEUCE_PREVIEW_STOCK=1' >> "$stock_assignment_dir/INSTALL.md"
  control_manifest "$stock_assignment_dir"
  stock_assignment_archive=$control_root/stock-assignment.tar.gz
  control_archive "$stock_assignment_dir" "$stock_assignment_archive"
  control_refused "$stock_assignment_archive" \
    "$control_root/stock-assignment-extract" \
    "package carries the stock opt-in" \
    "package control: stock-assignment refused"

  printf '%s\n' "package control: intact archive accepted"
  rm -rf "$control_root"
}

# The pass line each expected receipt check emits during qualification. Keep in
# step with the emitter: a renamed or removed check loses its line and fails
# worker_assert_receipt_checks.
worker_receipt_pass_line() {
  case "$1" in
    installed_abi) label='installed ABI: pass' ;;
    guest_startup_pixels) label='RetroArch guest startup marker: pass' ;;
    fixture_refusal_and_neutral_controls)
      label='fixture refusal and neutral controls: pass' ;;
    withheld_A_negative_control) label='withheld-input negative control: pass' ;;
    corrupted_archive_refusal)
      label='Corrupted package control: refused before extraction' ;;
    deck_helper_launch) label='deck helper launch: pass' ;;
    deck_helper_detect_path_free) label='deck helper detect: pass' ;;
    deck_helper_refusals) label='deck helper refusals: pass' ;;
    stock_scrub) label='stock scrub: pass' ;;
    package_firmware_boundary) label='package firmware boundary: pass' ;;
    package_configured_path) label='package control: configured-path refused' ;;
    package_stock_opt_in_absent) label='package stock opt-in absent: pass' ;;
    stock_admission_lines) label='stock admission control: pass' ;;
    stock_refusal_lines) label='stock refusal control: pass' ;;
    glibc_ceiling_bound) label='glibc bound: pass' ;;
    container_headroom_measured) label='container headroom measured: pass' ;;
    *) label= ;;
  esac
  [ -n "$label" ] || fail "unknown receipt check: $1"
  printf '%s\n' "$label"
}

worker_assert_receipt_checks() {
  for receipt_check in $worker_expected_receipt_checks; do
    receipt_label=$(worker_receipt_pass_line "$receipt_check")
    # The emitter keeps its literal write; the mapping above holds the label in
    # single quotes, so this matches only the printf that emits the line.
    if ! grep -F "\"$receipt_label\"" "$script_path" | grep -Fq 'printf '; then
      fail "receipt check has no emitted pass line: $receipt_check"
    fi
  done
}

worker_write_receipt() {
  receipt_path=$1
  revision=$2
  digest_before=$3
  digest_after=$4
  host_arch=$5
  image_id=$6
  receipt_ceiling=$7
  receipt_headroom=$8
  receipt_bound=$9
  runtime_arch=$(uname -m)
  gcc_version=$(gcc --version | sed -n '1p')
  retroarch_version=$(retroarch --version 2>&1 | awk 'NR == 2 { version = $0 } NR == 3 { print version " / " $0 }')
  # W-5: refuse to write a receipt that claims a check this run did not emit.
  worker_assert_receipt_checks
  python3 - "$receipt_path" "$revision" "$digest_before" "$digest_after" \
    "$host_arch" "$runtime_arch" "$image_id" "$gcc_version" \
    "$retroarch_version" "$receipt_ceiling" "$receipt_headroom" \
    "$receipt_bound" "$worker_expected_receipt_checks" <<'PY'
import json
import os
import sys

(path, revision, before, after, host_arch, runtime_arch, image_id,
 gcc_version, retroarch_version, ceiling, headroom,
 bound, expected_checks) = sys.argv[1:]
container_route = bool(image_id)
receipt = {
    "format_version": 1,
    "source_revision": revision,
    "artifact": "threedeuce-libretro-linux-x86_64.tar.gz",
    "artifact_sha256": before,
    "artifact_sha256_after_checks": after,
    "host_architecture": host_arch,
    "runtime_architecture": runtime_arch,
    "translated_runtime": host_arch != runtime_arch,
    "container_image": ("tacoshell-retroarch-check:f446c14a995f"
                        if container_route else None),
    "container_image_id": (image_id if container_route
                           else "native-linux-no-container"),
    "compiler": gcc_version,
    "retroarch": retroarch_version,
    "glibc_symbol_ceiling": ceiling,
    "glibc_symbol_bound": bound,
    "container_headroom_fps": float(headroom),
    "container_headroom_note": (
        "frames per second in this container under software GL with "
        "video_vsync off; container headroom, not Deck pacing"
        if container_route else
        "frames per second on this native Linux host under software GL with "
        "video_vsync off; native host headroom, not Deck pacing"),
    "observed_play": "none; the run is a bounded startup under virtual X and no person observed it",
    "deck_observation": "not claimed by this receipt; the owner's Deck pass is recorded separately and is not agent evidence",
    "guest_milestone": "actual RetroArch startup; adapter verified the authored second experience's frame-1 blue charge marker at (66,120), amber window at (162,116), black background, score 0 and lives 3 at machine tick 208542 before its completed video refresh",
    "checks": {
        "installed_abi": "pass",
        "guest_startup_pixels": "pass",
        "fixture_refusal_and_neutral_controls": "pass",
        "withheld_A_negative_control": "pass",
        "corrupted_archive_refusal": "pass",
        "deck_helper_launch": "pass",
        "deck_helper_detect_path_free": "pass",
        "deck_helper_refusals": "pass",
        "stock_scrub": "pass",
        "package_firmware_boundary": "pass",
        "package_configured_path": "pass",
        "package_stock_opt_in_absent": "pass",
        "stock_admission_lines": "pass",
        "stock_refusal_lines": "pass",
        "glibc_ceiling_bound": "pass",
        "container_headroom_measured": "pass",
    },
    "commands": [
        "tools/check.sh",
        "tools/check-libretro-preview.sh --qualify " + revision + " OUTPUT_DIR",
        "tools/check-libretro-preview.sh --verify-package OUTPUT_DIR",
    ],
    "scope": ("isolated Linux x86-64 ABI and RetroArch startup under Xvfb "
              "in a no-network container; no network"
              if container_route else
              "Linux x86-64 ABI and RetroArch startup under Xvfb on the "
              "native host; no container isolation and no network isolation "
              "is claimed"),
    "unverified": [
        "Steam Deck", "ES-DE", "physical controls", "speakers and display",
        "return to launcher", "public distribution",
    ],
}
expected_keys = set(expected_checks.split())
if set(receipt["checks"]) != expected_keys:
    print("receipt checks differ from the expected sixteen", file=sys.stderr)
    sys.exit(1)
temporary = path + ".tmp"
with open(temporary, "w", encoding="utf-8") as output:
    json.dump(receipt, output, indent=2, sort_keys=True)
    output.write("\n")
os.replace(temporary, path)
PY
}

worker_dispatch() {
  worker_mode=$1
  shift
  case "$worker_mode" in
    --worker-startup|--worker-abi-only)
      [ "$#" -eq 2 ] || fail "Internal worker usage error"
      source_root=$1
      work_root=$2
      worker_build "$source_root" "$work_root"
      extract_dir=$work_root/relocated
      worker_validate_archive "$work_root/$archive_name" "$extract_dir" >/dev/null
      if [ "$worker_mode" = --worker-startup ]; then
        worker_package_controls "$work_root/$archive_name" "$extract_dir" \
          "$work_root"
        worker_installed_checks "$source_root" "$work_root" "$extract_dir" startup
        worker_run_deck_measurements "$extract_dir" "$work_root"
      else
        worker_installed_checks "$source_root" "$work_root" "$extract_dir" abi
      fi
      ;;
    --worker-qualify)
      [ "$#" -eq 4 ] || fail "Internal worker usage error"
      source_root=$1
      work_root=$2
      revision=$3
      host_arch=$4
      worker_build "$source_root" "$work_root"
      extract_dir=$work_root/relocated
      digest_before=$(worker_validate_archive "$work_root/$archive_name" "$extract_dir")
      worker_package_controls "$work_root/$archive_name" "$extract_dir" \
        "$work_root"
      worker_installed_checks "$source_root" "$work_root" "$extract_dir" both
      worker_run_deck_measurements "$extract_dir" "$work_root"
      digest_after=$(sha256sum "$work_root/$archive_name" | awk '{print $1}')
      [ "$digest_before" = "$digest_after" ] || fail "Artifact digest changed during qualification"
      worker_corruption_control "$work_root" "$digest_before" \
        "$work_root/$archive_name"
      mkdir -p "$work_root/final"
      worker_write_receipt "$work_root/final/$receipt_name" "$revision" \
        "$digest_before" "$digest_after" "$host_arch" \
        "${PREVIEW_IMAGE_ID:-}" \
        "$measured_glibc_ceiling" "$measured_headroom_fps" "$glibc_bound"
      cp "$work_root/$archive_name" "$work_root/final/$archive_name"
      ;;
    --worker-verify-package)
      [ "$#" -eq 5 ] || fail "Internal worker usage error"
      source_root=$1
      work_root=$2
      package_root=$3
      revision=$4
      host_arch=$5
      expected_sha=$(python3 - "$package_root/$receipt_name" "$revision" \
        "$archive_name" <<'PY'
import json
import re
import sys
try:
    with open(sys.argv[1], encoding="utf-8") as source:
        receipt = json.load(source)
except (OSError, json.JSONDecodeError) as error:
    print("receipt is unreadable: " + str(error), file=sys.stderr)
    sys.exit(1)
if not isinstance(receipt, dict):
    print("receipt must be a JSON object", file=sys.stderr)
    sys.exit(1)
if type(receipt.get("format_version")) is not int or receipt["format_version"] != 1:
    print("receipt format version is unsupported", file=sys.stderr)
    sys.exit(1)
if receipt.get("source_revision") != sys.argv[2]:
    print("receipt source revision differs from source archive", file=sys.stderr)
    sys.exit(1)
if receipt.get("artifact") != sys.argv[3]:
    print("receipt artifact name is invalid", file=sys.stderr)
    sys.exit(1)
digest = receipt.get("artifact_sha256")
if not isinstance(digest, str) or re.fullmatch(r"[0-9a-f]{64}", digest) is None:
    print("receipt package digest is malformed", file=sys.stderr)
    sys.exit(1)
if receipt.get("artifact_sha256_after_checks") != digest:
    print("receipt after-check digest does not match", file=sys.stderr)
    sys.exit(1)
print(digest)
PY
      ) || fail "Retained package receipt metadata is invalid"
      extract_dir=$work_root/relocated
      digest_before=$(worker_validate_archive "$package_root/$archive_name" \
        "$extract_dir" "$expected_sha")
      worker_installed_checks "$source_root" "$work_root" "$extract_dir" both
      digest_after=$(sha256sum "$package_root/$archive_name" | awk '{print $1}')
      [ "$digest_before" = "$digest_after" ] || fail "Retained artifact digest changed during replay"
      # Capture the retained core path before the corruption control: that
      # control validates a planted archive and the shared extract_dir global
      # follows worker_validate_archive's argument, leaving it pointing at a
      # directory the refusal never creates.
      retained_core=$extract_dir/$core_name
      worker_corruption_control "$work_root" "$expected_sha" \
        "$package_root/$archive_name"
      # Re-measure the ceiling from the retained core and compare it with the
      # receipt; the headroom figure is measured at qualification, not replayed.
      retained_ceiling=$(worker_glibc_ceiling "$retained_core")
      retained_receipt_values=$(python3 - "$package_root/$receipt_name" <<'PY'
import json
import sys
with open(sys.argv[1], encoding="utf-8") as source:
    receipt = json.load(source)
ceiling = receipt.get("glibc_symbol_ceiling")
bound = receipt.get("glibc_symbol_bound")
headroom = receipt.get("container_headroom_fps")
print(ceiling if isinstance(ceiling, str) else "")
if isinstance(headroom, (int, float)) and not isinstance(headroom, bool):
    print(headroom)
else:
    print("")
print(bound if isinstance(bound, str) else "")
PY
)
      receipt_ceiling=$(printf '%s\n' "$retained_receipt_values" | sed -n '1p')
      receipt_headroom=$(printf '%s\n' "$retained_receipt_values" | sed -n '2p')
      receipt_bound=$(printf '%s\n' "$retained_receipt_values" | sed -n '3p')
      worker_receipt_comparison_control
      receipt_ceiling_matches "$receipt_ceiling" "$retained_ceiling" ||
        fail "receipt ceiling differs from the retained core"
      [ "$retained_ceiling" = "$glibc_expected_ceiling" ] ||
        fail "retained core ceiling differs from the documented $glibc_expected_ceiling"
      [ "$receipt_ceiling" = "$glibc_expected_ceiling" ] ||
        fail "receipt ceiling differs from the documented $glibc_expected_ceiling"
      [ "$receipt_bound" = "$glibc_bound" ] ||
        fail "receipt bound differs from the documented $glibc_bound"
      readelf -d "$retained_core" | worker_needed_contract
      printf '%s\n' "needed libraries: pass"
      worker_headroom_figure_is_positive "$receipt_headroom" ||
        fail "receipt headroom figure is not a positive number"
      printf 'glibc ceiling: %s\n' "$retained_ceiling"
      printf '%s\n' "receipt ceiling: pass"
      printf '%s\n' "receipt headroom: pass"
      printf '%s\n' "Retained package replay: pass (source $revision; host $host_arch; runtime $(uname -m))"
      ;;
    *) fail "Unknown internal worker mode" ;;
  esac
}

if [ "${1:-}" = --worker-startup ] || [ "${1:-}" = --worker-abi-only ] ||
   [ "${1:-}" = --worker-qualify ] ||
   [ "${1:-}" = --worker-verify-package ]; then
  worker_dispatch "$@"
  exit 0
fi

host_main() {
  repo_root=$(git rev-parse --show-toplevel)
  host_arch=$(uname -m)
  mode=${1:-}
  shift || true
  case "$mode" in
    --limits)
      [ "$#" -eq 0 ] || fail "usage: tools/check-libretro-preview.sh --limits"
      printf 'abi=%s startup=%s\n' "$abi_limit" "$startup_limit"
      return 0
      ;;
    --controls)
      # Host-only: the pure-shell controls, no container build.
      [ "$#" -eq 0 ] || fail "usage: tools/check-libretro-preview.sh --controls"
      worker_glibc_control
      worker_needed_control
      worker_headroom_control
      worker_receipt_comparison_control
      return 0
      ;;
    --startup|--abi-only)
      [ "$#" -eq 0 ] || fail "usage: tools/check-libretro-preview.sh $mode"
      ;;
    --qualify)
      [ "$#" -eq 2 ] || fail "usage: tools/check-libretro-preview.sh --qualify REV OUTPUT_DIR"
      requested_revision=$1
      output_dir=$2
      resolved_revision=$(git rev-parse --verify "$requested_revision^{commit}") ||
        fail "Could not resolve requested source revision"
      case "$output_dir" in /*) ;; *) output_dir=$repo_root/$output_dir ;; esac
      [ ! -e "$output_dir" ] || fail "Qualification output path already exists; preserving existing files"
      ;;
    --verify-package)
      [ "$#" -eq 1 ] || fail "usage: tools/check-libretro-preview.sh --verify-package OUTPUT_DIR"
      package_dir=$1
      case "$package_dir" in /*) ;; *) package_dir=$repo_root/$package_dir ;; esac
      [ -d "$package_dir" ] && [ -f "$package_dir/$archive_name" ] &&
        [ -f "$package_dir/$receipt_name" ] || fail "Retained package or receipt is missing"
      package_dir=$(CDPATH='' cd -- "$package_dir" && pwd -P)
      package_entries=$(find "$package_dir" -mindepth 1 -maxdepth 1 -print | wc -l | tr -d ' ')
      [ "$package_entries" = 2 ] ||
        fail "Retained output must contain only the archive and receipt"
      resolved_revision=$(python3 - "$package_dir/$receipt_name" <<'PY'
import json
import sys
with open(sys.argv[1], encoding="utf-8") as source:
    print(json.load(source)["source_revision"])
PY
)
      resolved_revision=$(git rev-parse --verify "$resolved_revision^{commit}") ||
        fail "Receipt source revision is not available in this checkout"
      ;;
    *)
      fail "usage: tools/check-libretro-preview.sh --limits | --controls | --startup | --abi-only | --qualify REV OUTPUT_DIR | --verify-package OUTPUT_DIR"
      ;;
  esac

  task_tmp=$(mktemp -d "${TMPDIR:-/tmp}/threedeuce-preview-check.XXXXXX")
  source_dir=$task_tmp/source
  work_dir=$task_tmp/work
  mkdir -p "$source_dir" "$work_dir"
  container_name=threedeuce-preview-$PPID-$$
  cleanup() {
    if command -v docker >/dev/null 2>&1; then
      docker rm -f "$container_name" >/dev/null 2>&1 || true
    fi
    if [ -n "${staging_dir:-}" ]; then
      rm -rf "$staging_dir"
    fi
    rm -rf "$task_tmp"
  }
  trap cleanup EXIT HUP INT TERM

  if [ "$mode" = --qualify ] || [ "$mode" = --verify-package ]; then
    git archive "$resolved_revision" | tar -x -C "$source_dir"
  else
    git archive HEAD | tar -x -C "$source_dir"
    for relative_path in src/machine.c src/machine.h src/libretro_preview.c \
      fixtures/play_image.h fixtures/stock_image.h tests/play_witness.c \
      fixtures/second_image.h tests/second_witness.c \
      third_party/libretro/libretro.h \
      packaging/threedeuce_libretro.info docs/libretro-preview.md \
      tools/deck-preview.sh packaging/es_systems.threedeuce.xml \
      tools/check-libretro-preview.sh tests/libretro_preview_abi.c \
      tools/check-firmware-boundary.sh tools/check.sh; do
      [ -f "$repo_root/$relative_path" ] || fail "Required source input is missing: $relative_path"
      mkdir -p "$source_dir/$(dirname "$relative_path")"
      cp "$repo_root/$relative_path" "$source_dir/$relative_path"
    done
  fi

  if [ "$mode" = --startup ]; then
    worker_mode=--worker-startup
  elif [ "$mode" = --abi-only ]; then
    worker_mode=--worker-abi-only
  elif [ "$mode" = --qualify ]; then
    worker_mode=--worker-qualify
  else
    worker_mode=--worker-verify-package
  fi

  if [ "$(uname -s)" = Linux ] && [ "$host_arch" = x86_64 ]; then
    if [ "$worker_mode" = --worker-qualify ]; then
      PREVIEW_HOST_ARCH=$host_arch "$script_path" "$worker_mode" \
        "$source_dir" "$work_dir" "$resolved_revision" "$host_arch"
    elif [ "$worker_mode" = --worker-verify-package ]; then
      PREVIEW_HOST_ARCH=$host_arch "$script_path" "$worker_mode" \
        "$source_dir" "$work_dir" "$package_dir" "$resolved_revision" "$host_arch"
    else
      PREVIEW_HOST_ARCH=$host_arch "$script_path" "$worker_mode" "$source_dir" "$work_dir"
    fi
  else
    docker_available=$(docker image inspect "$image_ref" --format '{{.Id}}' 2>/dev/null || true)
    [ "$docker_available" = "$expected_image_id" ] ||
      fail "Required existing Docker image missing or changed; no image was pulled"
    if [ "$worker_mode" = --worker-qualify ]; then
      docker run --pull=never --platform linux/amd64 --network=none \
        --name "$container_name" --rm --read-only \
        --tmpfs /tmp:rw,nosuid,nodev,size=128m \
        --security-opt no-new-privileges --cap-drop ALL \
        -e "THREEDEUCE_TIMEOUT_SCALE=$scale" \
        -e "PREVIEW_HOST_ARCH=$host_arch" -e "PREVIEW_IMAGE_ID=$expected_image_id" \
        -v "$source_dir:/source:ro" -v "$work_dir:/work:rw" \
        --workdir /source "$image_ref" /bin/sh /source/tools/check-libretro-preview.sh \
        "$worker_mode" /source /work "$resolved_revision" "$host_arch"
    elif [ "$worker_mode" = --worker-verify-package ]; then
      docker run --pull=never --platform linux/amd64 --network=none \
        --name "$container_name" --rm --read-only \
        --tmpfs /tmp:rw,nosuid,nodev,size=128m \
        --security-opt no-new-privileges --cap-drop ALL \
        -e "THREEDEUCE_TIMEOUT_SCALE=$scale" \
        -e "PREVIEW_HOST_ARCH=$host_arch" -e "PREVIEW_IMAGE_ID=$expected_image_id" \
        -v "$source_dir:/source:ro" -v "$work_dir:/work:rw" \
        -v "$package_dir:/package:ro" --workdir /source "$image_ref" \
        /bin/sh /source/tools/check-libretro-preview.sh "$worker_mode" \
        /source /work /package "$resolved_revision" "$host_arch"
    else
      docker run --pull=never --platform linux/amd64 --network=none \
        --name "$container_name" --rm --read-only \
        --tmpfs /tmp:rw,nosuid,nodev,size=128m \
        --security-opt no-new-privileges --cap-drop ALL \
        -e "THREEDEUCE_TIMEOUT_SCALE=$scale" \
        -e "PREVIEW_HOST_ARCH=$host_arch" -v "$source_dir:/source:ro" \
        -v "$work_dir:/work:rw" --workdir /source "$image_ref" \
        /bin/sh /source/tools/check-libretro-preview.sh \
        "$worker_mode" /source /work
    fi
  fi

  if [ "$mode" = --qualify ]; then
    [ ! -e "$output_dir" ] || fail "Qualification output changed during check; preserving existing files"
    mkdir -p "$(dirname "$output_dir")"
    staging_dir=$(mktemp -d "$(dirname "$output_dir")/.threedeuce-preview-stage.XXXXXX")
    cp "$work_dir/final/$archive_name" "$staging_dir/$archive_name"
    cp "$work_dir/final/$receipt_name" "$staging_dir/$receipt_name"
    mv "$staging_dir" "$output_dir"
    printf '%s\n' "Qualified package retained at $output_dir"
  fi
}

host_main "$@"
