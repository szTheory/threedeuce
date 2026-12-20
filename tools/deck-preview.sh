#!/bin/sh
# Threedeuce authored preview: Deck helper. Authored diagnostic only.
# It never reads, names or asks for firmware, never sets the stock opt-in, and
# prints install kinds and yes/no answers, never user paths.
#   sh threedeuce-deck.sh detect    read-only: what is installed
#   sh threedeuce-deck.sh install   verify the package, place core + content + launcher
#   sh threedeuce-deck.sh launch [CONTENT] [RetroArch args...]
set -eu
unset THREEDEUCE_PREVIEW_STOCK 2> /dev/null || :

core_name=threedeuce_libretro.so
info_name=threedeuce_libretro.info
fixture_name=threedeuce-diagnostic.td3diag
entry_name=es_systems.threedeuce.xml
fixture_size=524288
flatpak_id=org.libretro.RetroArch
flatpak_cores=$HOME/.var/app/$flatpak_id/config/retroarch/cores
native_cores=$HOME/.config/retroarch/cores
data_dir=$HOME/.local/share/threedeuce
bin_dir=$HOME/.local/bin
self_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
self_path=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)/$(basename -- "$0")

yn() { if "$@" > /dev/null 2>&1; then echo yes; else echo no; fi; }
have_flatpak_app() { command -v flatpak > /dev/null 2>&1 && flatpak info "$1" > /dev/null 2>&1; }
first_glob() { for f in "$@"; do [ -e "$f" ] && return 0; done; return 1; }
appimage_ra() { first_glob "$HOME"/Applications/RetroArch*.AppImage "$HOME"/AppImages/RetroArch*.AppImage "$HOME"/.local/bin/RetroArch*.AppImage "$HOME"/bin/RetroArch*.AppImage; }
find_appimage_ra() { for f in "$HOME"/Applications/RetroArch*.AppImage "$HOME"/AppImages/RetroArch*.AppImage "$HOME"/.local/bin/RetroArch*.AppImage "$HOME"/bin/RetroArch*.AppImage; do [ -x "$f" ] && { echo "$f"; return 0; }; done; return 1; }
emudeck_roms() { [ -d "$HOME/Emulation/roms" ]; }
sd_emudeck() { first_glob /run/media/*/Emulation/roms; }
# A predicate, so the home paths stay data: never spliced into a shell command.
core_installed() { [ -f "$flatpak_cores/$core_name" ] || [ -f "$native_cores/$core_name" ]; }

detect() {
  echo "threedeuce-deck detect: read-only; install kinds and yes/no only, no paths"
  os=unknown
  if [ -r /etc/os-release ]; then
    # shellcheck disable=SC1091
    os=$(. /etc/os-release && echo "${ID:-unknown} ${VERSION_ID:-} ${VARIANT_ID:-}")
  fi
  echo "os: $os"
  echo "arch: $(uname -m)"
  echo "glibc: $( (getconf GNU_LIBC_VERSION 2> /dev/null || ldd --version 2> /dev/null | sed -n 1p) | tr -d '\n' )"
  echo "flatpak-present: $(yn command -v flatpak)"
  echo "retroarch-flatpak: $(yn have_flatpak_app $flatpak_id)"
  echo "retroarch-flatpak-core-dir: $(yn test -d "$flatpak_cores")"
  echo "retroarch-native-on-path: $(yn command -v retroarch)"
  echo "retroarch-native-core-dir: $(yn test -d "$native_cores")"
  echo "retroarch-appimage: $(yn appimage_ra)"
  echo "esde-appimage: $(yn first_glob "$HOME"/Applications/ES-DE*.AppImage "$HOME"/ES-DE*.AppImage "$HOME"/Applications/ES-DE*.appimage)"
  echo "esde-flatpak: $(yn have_flatpak_app org.es_de.frontend)"
  echo "esde-data-dir: $(yn test -d "$HOME/ES-DE")"
  echo "esde-custom-systems-file: $(yn test -f "$HOME/ES-DE/custom_systems/es_systems.xml")"
  echo "emudeck-layout-internal: $(yn emudeck_roms)"
  echo "emudeck-layout-sd: $(yn sd_emudeck)"
  echo "threedeuce-core-installed: $(yn core_installed)"
}

install_all() {
  cd "$self_dir"
  for f in "$core_name" "$info_name" "$fixture_name" "$entry_name" SHA256SUMS; do
    [ -f "$f" ] || { echo "package file missing: $f" >&2; exit 2; }
  done
  # The package manifest lists six payload files; all must match. Accept either
  # a GNU sha256sum or a BSD/macOS shasum, so the helper also runs where only
  # one digest tool is installed.
  if command -v sha256sum > /dev/null 2>&1; then
    sha256sum -c SHA256SUMS > /dev/null 2>&1 || { echo "package manifest does not match; nothing installed" >&2; exit 2; }
  elif command -v shasum > /dev/null 2>&1; then
    shasum -a 256 -c SHA256SUMS > /dev/null 2>&1 || { echo "package manifest does not match; nothing installed" >&2; exit 2; }
  else echo "no SHA-256 tool found; nothing installed" >&2; exit 2; fi
  size=$(wc -c < "$fixture_name" | tr -d ' ')
  [ "$size" = "$fixture_size" ] || { echo "content is not the authored image; nothing installed" >&2; exit 2; }
  if [ -n "${THREEDEUCE_CORE_DIR:-}" ]; then cores=$THREEDEUCE_CORE_DIR; kind=override
  elif have_flatpak_app $flatpak_id; then cores=$flatpak_cores; kind=flatpak
  else cores=$native_cores; kind=native; fi
  mkdir -p "$cores" "$data_dir" "$bin_dir"
  # Record the chosen core directory so launch honours the same choice after
  # install has returned. It is data only: never printed.
  printf '%s\n' "$cores" > "$data_dir/core-dir"
  cp "$core_name" "$cores/$core_name"
  cp "$info_name" "$data_dir/$info_name"
  cp "$entry_name" "$data_dir/$entry_name"
  cp "$fixture_name" "$data_dir/$fixture_name"
  cp "$self_path" "$bin_dir/threedeuce-launch"
  chmod 755 "$bin_dir/threedeuce-launch"
  if emudeck_roms; then roms=$HOME/Emulation/roms; else roms=$HOME/ROMs; fi
  mkdir -p "$roms/threedeuce"
  cp "$fixture_name" "$roms/threedeuce/$fixture_name"
  echo "installed: core ($kind core directory), content copy, ES-DE rom copy, launcher"
  echo "info file: kept with the helper data; RetroArch -L launch does not need it"
  echo "ES-DE entry: kept with the helper data; merge its system block by hand (the helper never writes ~/ES-DE)"
  echo "next: sh ~/.local/bin/threedeuce-launch launch   (or the ES-DE entry)"
}

launch() {
  content=${1:-$data_dir/$fixture_name}
  [ "$#" -gt 0 ] && shift
  [ -f "$content" ] || { echo "content refused: not found" >&2; exit 2; }
  case "$content" in *.td3diag|*.TD3DIAG) ;; *) echo "content refused: not a .td3diag file" >&2; exit 2 ;; esac
  size=$(wc -c < "$content" | tr -d ' ')
  [ "$size" = "$fixture_size" ] || { echo "content refused: not the authored image size" >&2; exit 2; }
  core=${THREEDEUCE_CORE:-}
  kind=
  if [ -n "$core" ]; then kind=override
  elif [ -n "${THREEDEUCE_CORE_DIR:-}" ]; then
    core=$THREEDEUCE_CORE_DIR/$core_name; kind=override
  elif [ -r "$data_dir/core-dir" ]; then
    # The directory install chose. A stale record falls through to the
    # defaults instead of refusing a working install.
    core_dir=$(cat "$data_dir/core-dir")
    if [ -f "$core_dir/$core_name" ]; then core=$core_dir/$core_name; kind=override; fi
  fi
  if [ -z "$core" ]; then
    if [ -f "$flatpak_cores/$core_name" ]; then core=$flatpak_cores/$core_name; kind=flatpak
    elif [ -f "$native_cores/$core_name" ]; then core=$native_cores/$core_name; kind=native
    fi
  fi
  [ -n "$core" ] && [ -f "$core" ] || { echo "core refused: not installed (run install)" >&2; exit 2; }
  if [ "$kind" = flatpak ] && have_flatpak_app $flatpak_id; then
    echo "launching authored preview via Flatpak RetroArch; press RetroPad A (physical Xbox B on the Deck setup the owner reported; keyboard X in a desktop preview) when the marker turns amber for a hit, and hold A while it is blue, after at least one hit or miss, to restart"
    exec flatpak run $flatpak_id "$@" -L "$core" "$content"
  fi
  ra=${THREEDEUCE_RETROARCH:-}
  if [ -z "$ra" ]; then
    if command -v retroarch > /dev/null 2>&1; then ra=$(command -v retroarch)
    elif have_flatpak_app $flatpak_id; then
      echo "launching authored preview via Flatpak RetroArch"
      exec flatpak run $flatpak_id "$@" -L "$core" "$content"
    else ra=$(find_appimage_ra) || ra=; fi
  fi
  [ -n "$ra" ] && [ -x "$ra" ] || { echo "RetroArch not found" >&2; exit 2; }
  echo "launching authored preview; press RetroPad A (physical Xbox B on the Deck setup the owner reported; keyboard X in a desktop preview) when the marker turns amber for a hit, and hold A while it is blue, after at least one hit or miss, to restart"
  exec "$ra" "$@" -L "$core" "$content"
}

case "${1:-}" in
  detect) detect ;;
  install) install_all ;;
  launch) shift; launch "$@" ;;
  *) echo "usage: sh threedeuce-deck.sh detect | install | launch [CONTENT] [RetroArch args]" >&2; exit 2 ;;
esac
