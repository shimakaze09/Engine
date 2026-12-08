#!/usr/bin/env bash
# Builds the editor and the player each alone after deleting the content
# they load at startup, as an IDE's run or debug button builds only its
# launch target (#1215), then runs each for a few frames on the sample
# project. Fails unless the content came back: the engine content root
# with its cooked shaders beside the executable, a clean exit, and a run
# that logs none of the failures the missing content produced.
#
# Usage: check-launch-target-content.sh <build dir> <targets> [launcher...]
# <targets> is a comma-separated list of engine_player and
# engine_editor_app. The launcher, if any, wraps each run (xvfb-run and its
# environment on Linux); the run's own cvars come from the caller's
# environment. Each run is unattended (--max-frames), so a failure prints
# and exits rather than waiting on an error box; a timeout still bounds it.

set -euo pipefail

if [ "$#" -lt 2 ]; then
  echo "usage: check-launch-target-content.sh <build dir> <targets> [launcher...]" >&2
  exit 2
fi
build_dir=$1
IFS=',' read -r -a targets <<<"$2"
shift 2

# What each run printed when its content was missing, at the commit #1215
# was observed on.
readonly missing_content='is not a directory|cooked shader binaries unavailable|failed to load default shader program|could not start'
readonly frames=30
readonly run_timeout_seconds=600

executable() {
  if [ -f "${build_dir}/$1.exe" ]; then
    echo "${build_dir}/$1.exe"
  else
    echo "${build_dir}/$1"
  fi
}

check_target() {
  local target=$1
  shift
  local log="${build_dir}/${target}-launch.log"
  rm -rf "${build_dir}/engine_assets" "${build_dir}/samples"
  cmake --build "${build_dir}" --target "${target}"
  if [ ! -d "${build_dir}/engine_assets/shaders/bgfx/cooked" ]; then
    echo "::error::building ${target} alone left no cooked engine shaders"
    return 1
  fi
  local status=0
  timeout "${run_timeout_seconds}" "$@" "$(executable "${target}")" \
    --max-frames "${frames}" \
    "${build_dir}/samples/island" >"${log}" 2>&1 || status=$?
  cat "${log}"
  if [ "${status}" -ne 0 ]; then
    echo "::error::${target} built alone exited ${status}"
    return 1
  fi
  if grep -E -q "${missing_content}" "${log}"; then
    echo "::error::${target} built alone ran without its content"
    return 1
  fi
  echo "${target} built alone carries its content and ran ${frames} frames"
}

for target in "${targets[@]}"; do
  echo "::group::${target} built alone"
  check_target "${target}" "$@"
  echo "::endgroup::"
done
