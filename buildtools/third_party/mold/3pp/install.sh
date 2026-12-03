#!/bin/bash
# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

set -euxo pipefail

PREFIX="$1"
DEPS_PREFIX="$2"

export CARGO_HOME="${PWD}/.cargo_home"

cargo build --release --locked --package mold

strip --strip-unneeded target/release/mold
cp target/release/mold "$PREFIX/"

