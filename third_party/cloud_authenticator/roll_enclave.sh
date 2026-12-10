#!/bin/bash
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
#
# Roll mirrored source files from a local checkout of cloudenclave/enclave into
# third_party/cloud_authenticator and update README.chromium.
#
# Usage:
#   ./roll_enclave.sh <enclave-repo-path> [revision]
#
# Default [revision] to HEAD in <enclave-repo-path> when omitted.
# Read directly from the enclave git object store via `git archive` without
# modifying the enclave working tree, and leave Chromium-only files (BUILD.gn,
# chromesync/) untouched.

set -euo pipefail

usage() {
  cat >&2 <<EOF
Usage: $0 <enclave-repo-path> [revision]

Roll mirrored source files from <enclave-repo-path> at [revision] (default:
HEAD) into third_party/cloud_authenticator and update README.chromium.
EOF
}

if [[ $# -lt 1 || $# -gt 2 ]]; then
  usage
  exit 1
fi

if [[ "$1" == "-h" || "$1" == "--help" ]]; then
  usage
  exit 0
fi

ENCLAVE_DIR="$1"
REV="${2:-HEAD}"
DEST_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
README="$DEST_DIR/README.chromium"

MIRRORED_DIRS=(
  cbor/src
  crypto/src
  handshake/src
  processor/src
  test/local_service/src
)

if ! git -C "$ENCLAVE_DIR" rev-parse --git-dir >/dev/null 2>&1; then
  echo "Error: '$ENCLAVE_DIR' is not a git repository." >&2
  exit 1
fi

if ! grep -q '^Revision: ' "$README"; then
  echo "Error: missing 'Revision:' line in '$README'." >&2
  exit 1
fi

FULL_REV="$(git -C "$ENCLAVE_DIR" rev-parse --verify "${REV}^{commit}")"
OLD_REV="$(sed -n 's/^Revision: //p' "$README" | head -n 1)"

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT

git -C "$ENCLAVE_DIR" archive "$FULL_REV" "${MIRRORED_DIRS[@]}" \
  | tar -x -C "$TMP_DIR"

for dir in "${MIRRORED_DIRS[@]}"; do
  # Use --inplace to avoid creating temporary dot-files in the destination tree.
  rsync -a --delete --inplace "$TMP_DIR/$dir/" "$DEST_DIR/$dir/"
done

sed "s/^Revision: .*/Revision: ${FULL_REV}/" "$README" \
  > "$TMP_DIR/README.chromium"
cp "$TMP_DIR/README.chromium" "$README"

echo "Rolled third_party/cloud_authenticator to ${FULL_REV}"
if [[ -n "$OLD_REV" && "$OLD_REV" != "$FULL_REV" ]] && \
   git -C "$ENCLAVE_DIR" merge-base --is-ancestor "$OLD_REV" "$FULL_REV" \
     2>/dev/null; then
  echo ""
  echo "Included commits (${OLD_REV:0:8}..${FULL_REV:0:8}):"
  git -C "$ENCLAVE_DIR" log --oneline --reverse "${OLD_REV}..${FULL_REV}"

  if ! git -C "$ENCLAVE_DIR" diff --quiet "$OLD_REV" "$FULL_REV" -- \
       chromesync/ cbor/BUILD crypto/BUILD handshake/BUILD processor/BUILD \
       test/local_service/BUILD 2>/dev/null; then
    echo ""
    echo "Note: chromesync/ or BUILD files changed in this range; check"
    echo "whether BUILD.gn or chromesync/sync_pb.rs needs updating."
  fi
fi
