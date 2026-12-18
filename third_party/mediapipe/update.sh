#!/bin/bash
# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

set -e

if [ ! -d "./third_party/mediapipe" ]; then
  echo "Please set the current working directory to chromium root first."
  exit 1
fi

MP_VERSION=$(grep -oP 'Revision: \K[0-9a-f]+' third_party/mediapipe/README.chromium)

function join_by {
  local d=${1-}
  local f=${2-}
  if shift 2; then
    printf "%s" "$f" "${@/#/$d}"
  fi
}

EXCLUDE_PATTERNS=(
  # Directories
  .git/
  docs/
  ios/
  java/
  models/
  objc/
  python/
  vision/
  web/

  # Suffixes
  py$

  # Wildcards
  example
  test
)
EXCLUDE_PATTERN=$(join_by '|' "${EXCLUDE_PATTERNS[@]}")

OBJC_INCLUDE_PATTERNS=(
  objc/CFHolder.h
  objc/util.cc
  objc/util.h
)
OBJC_INCLUDE_PATTERN=$(join_by '|' "${OBJC_INCLUDE_PATTERNS[@]}")

WEB_INCLUDE_PATTERNS=(
  web/jspi_check.h
)
WEB_INCLUDE_PATTERN=$(join_by '|' "${WEB_INCLUDE_PATTERNS[@]}")

function download_mediapipe() {
  if [[ -d "/tmp/mediapipe" ]]; then
    rm -rf /tmp/mediapipe
  fi

  echo "Downloading mediapipe@${MP_VERSION}..."
  mkdir -p /tmp/mediapipe
  curl -s -L "https://github.com/google/mediapipe/archive/${MP_VERSION}.tar.gz" | tar xz --strip=1 -C /tmp/mediapipe
}

function list_files() {
  (
    cd /tmp/mediapipe
    find . -type f | grep -Ev "${EXCLUDE_PATTERN}" | sort
    find . -type f | grep -E "${OBJC_INCLUDE_PATTERN}" | sort
    find . -type f | grep -E "${WEB_INCLUDE_PATTERN}" | sort
  )
}

function replace_files() {
  FILES=$(list_files)
  rm -rf third_party/mediapipe/src
  mkdir -p third_party/mediapipe/src
  echo "Replacing existing files..."
  (
    cd third_party/mediapipe/src/
    for file in ${FILES[@]}; do
      mkdir -p "$(dirname ${file})"
      cp "/tmp/mediapipe/${file}" "${file}"
    done
  )
}

function apply_mediapipe_patches() {
  echo "Applying patches..."
  for patch_file in $(ls third_party/mediapipe/patches/) ; do
    git apply --directory=third_party/mediapipe "third_party/mediapipe/patches/${patch_file}" || echo "Failed to apply third_party/mediapipe/patches/${patch_file}"
  done
}

function cleanup() {
  echo "Cleaning up..."
  rm -rf /tmp/mediapipe
}

function all() {
  download_mediapipe
  replace_files
  apply_mediapipe_patches
  cleanup
}

if [ $# -eq 0 ]; then
  all
else
  $1
fi

echo "Done"
