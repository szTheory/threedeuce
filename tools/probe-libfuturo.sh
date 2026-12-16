#!/usr/bin/env bash
set -Eeuo pipefail

readonly SDK_REVISION="267122b8bd8dad82707c10444bbf25eaa33f65a5"
readonly SDK_HEADER_BLOB="4f98144f43bf944c69897d741bb7e2f410276782"
readonly NESTURBATOR_REVISION="2338608ab184f040620a30d17756f5e06a42d4e3"
readonly NESTURBATOR_ORIGIN="https://github.com/szTheory/nesturbator.git"
readonly SDK_VERSION="0.2.0"
readonly DEFAULT_FETCH_SECONDS=60
readonly BUILD_SECONDS=240
readonly CONFIGURE_SECONDS=180
readonly INSTALL_SECONDS=60
readonly CONSUMER_SECONDS=90

usage() {
  cat <<'USAGE'
Usage: tools/probe-libfuturo.sh --checkout PATH [--source-only]
       tools/probe-libfuturo.sh --checkout PATH [--nesturbator-checkout PATH]

The default runs source and relocated installed-package consumers. The
source-only option runs only the isolated source-build consumer. If the
upstream Nesturbator fetch is unavailable or slow, the adjacent
../nesturbator checkout supplies the exact pinned Git object for an
origin-preserving disconnected retry. Pass --nesturbator-checkout to select a
different local object source.
USAGE
}

checkout_arg=""
nesturbator_arg=""
source_only=0
while (($# > 0)); do
  case "$1" in
    --checkout)
      (($# >= 2)) || { usage >&2; exit 2; }
      checkout_arg="$2"
      shift 2
      ;;
    --nesturbator-checkout)
      (($# >= 2)) || { usage >&2; exit 2; }
      nesturbator_arg="$2"
      shift 2
      ;;
    --source-only)
      source_only=1
      shift
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      usage >&2
      exit 2
      ;;
  esac
done

[[ -n "$checkout_arg" ]] || { usage >&2; exit 2; }
for tool in git cmake cc shasum cmp awk sed grep find; do
  command -v "$tool" >/dev/null 2>&1 || {
    printf 'FAIL stage=prerequisite check=missing-tool tool=%s\n' "$tool" >&2
    exit 2
  }
done
cmake_version="$(cmake --version | awk 'NR == 1 { print $3 }')"
if ! awk -F. -v version="$cmake_version" \
  'BEGIN { split(version, v, "."); exit !(v[1] > 3 || (v[1] == 3 && v[2] >= 25)) }'; then
  printf 'FAIL stage=prerequisite check=cmake-version required=3.25 actual=%s\n' \
    "$cmake_version" >&2
  exit 2
fi

project_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)"
probe_source="$project_root/tools/libfuturo-probe"
checkout_root="$(cd "$checkout_arg" && pwd -P)"
checkout_root="$(git -C "$checkout_root" rev-parse --show-toplevel)"
if [[ -z "$nesturbator_arg" ]]; then
  nesturbator_checkout="$checkout_root/../nesturbator"
else
  nesturbator_checkout="$nesturbator_arg"
fi

git -C "$checkout_root" cat-file -e "$SDK_REVISION^{commit}" || {
  printf 'FAIL stage=identity check=sdk-object-missing revision=%s\n' \
    "$SDK_REVISION" >&2
  exit 2
}
actual_header_blob="$(git -C "$checkout_root" rev-parse \
  "$SDK_REVISION:include/libfuturo/libfuturo.h")"
if [[ "$actual_header_blob" != "$SDK_HEADER_BLOB" ]]; then
  printf 'FAIL stage=identity check=sdk-header-blob expected=%s actual=%s\n' \
    "$SDK_HEADER_BLOB" "$actual_header_blob" >&2
  exit 2
fi

task_root="$(mktemp -d "${TMPDIR:-/tmp}/threedeuce-libfuturo-probe.XXXXXX")"
source_mode="origin-fetch"
cleanup() {
  local exit_status=$?
  trap - EXIT
  if [[ -n "${task_root:-}" && -d "$task_root" ]]; then
    if ! rm -rf -- "$task_root"; then
      printf 'FAIL stage=cleanup check=task-temp-remove\n' >&2
      exit_status=1
    fi
  fi
  if [[ -n "${task_root:-}" && -e "$task_root" ]]; then
    printf 'FAIL stage=cleanup check=task-temp-remains\n' >&2
    exit_status=1
  else
    printf 'CLEANUP task_temp=removed\n'
  fi
  exit "$exit_status"
}
trap cleanup EXIT

sanitize_log() {
  local log_path="$1"
  local -a substitutions=(
    -e "s|$task_root|<task-temp>|g"
    -e "s|$project_root|<project>|g"
    -e "s|$checkout_root|<sdk-checkout>|g"
  )
  if [[ -n "$nesturbator_checkout" ]]; then
    substitutions+=(-e "s|$nesturbator_checkout|<nesturbator-checkout>|g")
  fi
  sed "${substitutions[@]}" "$log_path" | tail -n 35
}

run_bounded() {
  local seconds="$1"
  local log_path="$2"
  shift 2
  if command -v gtimeout >/dev/null 2>&1; then
    gtimeout --signal=TERM --kill-after=5s "${seconds}s" "$@" \
      >"$log_path" 2>&1
  elif command -v timeout >/dev/null 2>&1; then
    timeout --signal=TERM --kill-after=5s "${seconds}s" "$@" \
      >"$log_path" 2>&1
  else
    perl -e '
      use POSIX qw(:sys_wait_h);
      my $limit = shift @ARGV;
      my $pid = fork();
      defined $pid or die "fork failed: $!\n";
      if ($pid == 0) {
        setpgrp(0, 0);
        exec @ARGV or die "exec failed: $!\n";
      }
      my $deadline = time() + $limit;
      while (1) {
        my $waited = waitpid($pid, WNOHANG);
        if ($waited == $pid) {
          my $result = $?;
          exit(($result & 127) ? 128 + ($result & 127) : ($result >> 8));
        }
        if (time() >= $deadline) {
          kill "TERM", -$pid;
          sleep 2;
          kill "KILL", -$pid;
          waitpid($pid, 0);
          exit 124;
        }
        select(undef, undef, undef, 0.2);
      }
    ' "$seconds" "$@" >"$log_path" 2>&1
  fi
}

stage_failure() {
  local stage="$1"
  local status="$2"
  local log_path="$3"
  printf 'FAIL stage=%s status=%s\n' "$stage" "$status" >&2
  if [[ -f "$log_path" ]]; then
    sanitize_log "$log_path" >&2
  fi
  exit "$status"
}

run_bounded 60 "$task_root/sdk-clone.log" \
  git clone --quiet --no-hardlinks --no-checkout "$checkout_root" \
    "$task_root/sdk" || stage_failure sdk-clone "$?" \
      "$task_root/sdk-clone.log"
git -C "$task_root/sdk" checkout --quiet --detach "$SDK_REVISION" || {
  printf 'FAIL stage=sdk-checkout check=exact-detached-revision\n' >&2
  exit 1
}
[[ "$(git -C "$task_root/sdk" rev-parse HEAD)" == "$SDK_REVISION" ]] || {
  printf 'FAIL stage=sdk-checkout check=revision-mismatch\n' >&2
  exit 1
}
[[ -z "$(git -C "$task_root/sdk" status --porcelain=v1 --untracked-files=all)" ]] || {
  printf 'FAIL stage=sdk-checkout check=temporary-source-not-clean\n' >&2
  exit 1
}
printf 'PASS stage=sdk-checkout revision=%s header_blob=%s\n' \
  "$SDK_REVISION" "$SDK_HEADER_BLOB"

configure_source() {
  local build_dir="$1"
  local disconnected="$2"
  local -a flags=(
    -S "$probe_source" -B "$build_dir"
    -DPROBE_ROUTE=source
    "-DLIBFUTURO_SOURCE_DIR=$task_root/sdk"
    "-DFETCHCONTENT_BASE_DIR=$build_dir/_deps"
    -DBUILD_TESTING=OFF
    -DLIBFUTURO_BUILD_WEB=OFF
    -DLIBFUTURO_ENABLE_MUHTARI=OFF
    -DLIBFUTURO_ENABLE_GABBABOY=OFF
    -DLIBFUTURO_ENABLE_COGMASTER=OFF
    -DLIBFUTURO_NESTURBATOR_EXPERIMENTAL_PACKAGE=OFF
    -DCMAKE_BUILD_TYPE=Release
  )
  if ((disconnected != 0)); then
    flags+=(-DFETCHCONTENT_FULLY_DISCONNECTED=ON)
  else
    flags+=(-DFETCHCONTENT_FULLY_DISCONNECTED=OFF)
  fi
  run_bounded "$CONFIGURE_SECONDS" "$build_dir.configure.log" \
    cmake "${flags[@]}"
}

build_source_route() {
  local initial_build_dir="$1"
  local build_dir="$initial_build_dir"
  local dependency_mode="$2"
  local configure_status=0
  if [[ "$dependency_mode" == "origin-fetch" ]]; then
    if configure_source "$build_dir" 0; then
      source_mode="origin-fetch"
    else
      configure_status=$?
      if ((configure_status == 124)) ||
         grep -Eiq \
           'Failed to clone|Could not connect|Could not resolve|unable to access|Connection timed out|RPC failed|early EOF|failed to fetch|could not read Username|Failed to download|clone of .*failed' \
           "$build_dir.configure.log"; then
        printf 'RECOVERY stage=source-configure action=local-pinned-clone\n'
        build_dir="${initial_build_dir}-local"
        prepare_local_dependency "$build_dir"
        configure_source "$build_dir" 1 ||
          stage_failure source-configure-local "$?" \
            "$build_dir.configure.log"
        source_mode="disconnected-local-clone"
      else
        stage_failure source-configure-origin "$configure_status" \
          "$build_dir.configure.log"
      fi
    fi
  else
    prepare_local_dependency "$build_dir"
    configure_source "$build_dir" 1 ||
      stage_failure source-configure-local "$?" "$build_dir.configure.log"
    source_mode="disconnected-local-clone"
  fi

  source_build="$build_dir"

  run_bounded "$BUILD_SECONDS" "$build_dir.build.log" \
    cmake --build "$build_dir" --parallel ||
    stage_failure source-build "$?" "$build_dir.build.log"
  printf 'PASS stage=source-build dependency=%s\n' "$source_mode"
}

prepare_local_dependency() {
  local build_dir="$1"
  local dependency_dir="$build_dir/_deps/nesturbator-src"
  if [[ -z "$nesturbator_checkout" || ! -d "$nesturbator_checkout" ]]; then
    printf 'FAIL stage=source-fallback check=local-pinned-checkout-unavailable\n' >&2
    exit 2
  fi
  nesturbator_checkout="$(git -C "$nesturbator_checkout" rev-parse --show-toplevel)" || {
    printf 'FAIL stage=source-fallback check=local-git-checkout\n' >&2
    exit 2
  }
  git -C "$nesturbator_checkout" cat-file -e \
    "$NESTURBATOR_REVISION^{commit}" || {
    printf 'FAIL stage=source-fallback check=local-pinned-object-missing\n' >&2
    exit 2
  }
  mkdir -p "$build_dir/_deps"
  if [[ -e "$dependency_dir" ]]; then
    printf 'FAIL stage=source-fallback check=dependency-path-not-fresh\n' >&2
    exit 2
  fi
  git clone --quiet --no-hardlinks --no-checkout "$nesturbator_checkout" \
    "$dependency_dir" || {
    printf 'FAIL stage=source-fallback check=local-clone\n' >&2
    exit 2
  }
  git -C "$dependency_dir" remote set-url origin "$NESTURBATOR_ORIGIN"
  git -C "$dependency_dir" checkout --quiet --detach "$NESTURBATOR_REVISION"
  local actual_revision actual_origin actual_status
  actual_revision="$(git -C "$dependency_dir" rev-parse HEAD)"
  actual_origin="$(git -C "$dependency_dir" remote get-url origin)"
  actual_status="$(git -C "$dependency_dir" status --porcelain=v1 \
    --untracked-files=all --ignore-submodules=none)"
  if [[ "$actual_revision" != "$NESTURBATOR_REVISION" ||
        "$actual_origin" != "$NESTURBATOR_ORIGIN" ||
        -n "$actual_status" ]]; then
    printf 'FAIL stage=source-fallback check=pinned-clean-origin\n' >&2
    exit 2
  fi
  printf 'PASS stage=source-fallback dependency=exact-clean-revision\n'
}

verify_wrong_expectation_controls() {
  local exe="$1"
  local route="$2"
  local mode expected_failure
  for mode in --wrong-expected-byte --wrong-expected-sample; do
    expected_failure="FAIL stage=advance-one check="
    if [[ "$mode" == "--wrong-expected-byte" ]]; then
      expected_failure+="video-byte-0 actual=expected-value-mismatch"
    else
      expected_failure+="audio-sample-0 actual=expected-value-mismatch"
    fi
    if run_bounded 15 "$task_root/negative.log" "$exe" "$mode"; then
      printf 'FAIL stage=negative-control route=%s control=%s\n' "$route" \
        "$mode" >&2
      exit 1
    else
      local status=$?
      if ((status != 1)) || ! grep -Fq "$expected_failure" \
        "$task_root/negative.log"; then
        stage_failure "negative-control-$route" "$status" \
          "$task_root/negative.log"
      fi
    fi
  done
  printf 'PASS stage=wrong-expectation-controls route=%s byte=reject sample=reject\n' \
    "$route"
}

source_build="$task_root/source-build"
build_source_route "$source_build" origin-fetch
source_executable="$source_build/libfuturo_probe"
if [[ ! -x "$source_executable" ]]; then
  printf 'FAIL stage=source-build check=consumer-executable-missing\n' >&2
  exit 1
fi
if run_bounded "$CONSUMER_SECONDS" "$task_root/source-run.log" \
  "$source_executable"; then
  :
else
  source_run_status=$?
  stage_failure source-run "$source_run_status" "$task_root/source-run.log"
fi
cp "$task_root/source-run.log" "$task_root/source.report"
printf 'PASS stage=source-run result=positive-and-negative-oracles\n'
verify_wrong_expectation_controls "$source_executable" source

if ((source_only == 0)); then
  prefix_before="$task_root/package-before-move"
  prefix_after="$task_root/package-moved"
  run_bounded "$INSTALL_SECONDS" "$task_root/install.log" \
    cmake --install "$source_build" --prefix "$prefix_before" ||
    stage_failure package-install "$?" "$task_root/install.log"
  [[ -f "$prefix_before/include/libfuturo/libfuturo.h" ]] || {
    printf 'FAIL stage=package-install check=header-missing\n' >&2
    exit 1
  }
  cmp -s "$checkout_root/include/libfuturo/libfuturo.h" \
    "$prefix_before/include/libfuturo/libfuturo.h" || {
    printf 'FAIL stage=package-install check=header-not-source-identical\n' >&2
    exit 1
  }
  [[ -f "$prefix_before/share/licenses/libfuturo/LICENSE" &&
     -f "$prefix_before/LICENSE" ]] || {
    printf 'FAIL stage=package-install check=original-license-notices-missing\n' >&2
    exit 1
  }
  mv "$prefix_before" "$prefix_after"
  [[ ! -e "$prefix_before" && -d "$prefix_after" ]] || {
    printf 'FAIL stage=package-relocation check=move-or-old-prefix-absence\n' >&2
    exit 1
  }
  prefix_after_real="$(cd "$prefix_after" && pwd -P)"
  printf 'PASS stage=package-relocation old_prefix_absent=1\n'

  installed_build="$task_root/installed-build"
  installed_configure_log="$task_root/installed-configure.log"
  installed_configure_status=0
  run_bounded "$CONFIGURE_SECONDS" "$installed_configure_log" \
    cmake -S "$probe_source" -B "$installed_build" \
      -DPROBE_ROUTE=installed "-DLIBFUTURO_PREFIX=$prefix_after" \
      "-DLIBFUTURO_OLD_PREFIX=$prefix_before" \
      "-DLIBFUTURO_SOURCE_DIR=$task_root/sdk" \
      "-DLIBFUTURO_SOURCE_BUILD_DIR=$source_build" \
      -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_FIND_PACKAGE_PREFER_CONFIG=ON \
      -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF \
      -DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF \
      -DCMAKE_FIND_USE_CMAKE_ENVIRONMENT_PATH=OFF \
      -DCMAKE_FIND_USE_CMAKE_SYSTEM_PATH=OFF \
      -DCMAKE_EXPORT_COMPILE_COMMANDS=ON || installed_configure_status=$?
  if ((installed_configure_status != 0)); then
    stage_failure installed-configure "$installed_configure_status" \
      "$installed_configure_log"
  fi
  printf 'PASS stage=installed-configure package=relocated-exact-version\n'
  installed_link_file="$installed_build/CMakeFiles/libfuturo_probe.dir/link.txt"
  installed_compile_file="$installed_build/compile_commands.json"
  run_bounded "$BUILD_SECONDS" "$task_root/installed-build.log" \
    cmake --build "$installed_build" --parallel --verbose ||
    stage_failure installed-build "$?" "$task_root/installed-build.log"
  run_bounded "$CONSUMER_SECONDS" "$task_root/installed-inputs.log" \
    cmake --build "$installed_build" --target verify_consumer_artifact_inputs \
      --parallel ||
    stage_failure installed-input-check "$?" "$task_root/installed-inputs.log"
  [[ -f "$installed_link_file" && -f "$installed_compile_file" ]] || {
    printf 'FAIL stage=installed-build check=link-or-compile-evidence-missing\n' >&2
    exit 1
  }
  printf 'PASS stage=installed-link headers=relocated-prefix archives=relocated-prefix stale_paths=absent\n'

  installed_executable="$installed_build/libfuturo_probe"
  if run_bounded "$CONSUMER_SECONDS" "$task_root/installed-run.log" \
    "$installed_executable"; then
    :
  else
    installed_run_status=$?
    stage_failure installed-run "$installed_run_status" \
      "$task_root/installed-run.log"
  fi
  cp "$task_root/installed-run.log" "$task_root/installed.report"
  cmp -s "$task_root/source.report" "$task_root/installed.report" || {
    printf 'FAIL stage=runtime-compare check=source-vs-installed-report\n' >&2
    diff -u "$task_root/source.report" "$task_root/installed.report" \
      | sed -e "s|$task_root|<task-temp>|g" | tail -n 35 >&2 || true
    exit 1
  }
  printf 'PASS stage=installed-run and stage=runtime-compare result=identical\n'

  header_sha="$(shasum -a 256 "$prefix_after_real/include/libfuturo/libfuturo.h" \
    | awk '{print $1}')"
  config_sha="$(shasum -a 256 \
    "$prefix_after_real/lib/cmake/libfuturo/libfuturoConfig.cmake" \
    | awk '{print $1}')"
  futuro_archive_sha="$(shasum -a 256 "$prefix_after_real/lib/liblibfuturo.a" \
    | awk '{print $1}')"
  nesturbator_archive_sha="$(shasum -a 256 \
    "$prefix_after_real/lib/libnesturbator.a" | awk '{print $1}')"
  printf 'IDENTITY sdk_version=%s sdk_revision=%s header_blob=%s header_sha256=%s config_sha256=%s libfuturo_archive_sha256=%s nesturbator_archive_sha256=%s\n' \
    "$SDK_VERSION" "$SDK_REVISION" "$SDK_HEADER_BLOB" "$header_sha" \
    "$config_sha" "$futuro_archive_sha" "$nesturbator_archive_sha"
  printf 'ENV os=%s arch=%s compiler=%s cmake=%s\n' \
    "$(uname -s)" "$(uname -m)" "$(cc --version | awk 'NR == 1 {print $0}')" \
    "$cmake_version"
fi

cat "$task_root/source.report"
if ((source_only == 0)); then
  cat "$task_root/installed.report"
fi
printf 'RESULT source=pass installed=%s dependency=%s\n' \
  "$([[ $source_only == 1 ]] && printf unrun || printf pass)" "$source_mode"
