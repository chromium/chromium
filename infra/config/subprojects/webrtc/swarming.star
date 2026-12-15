# Copyright 2021 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

load("@chromium-luci//swarming.star", "swarming")

swarming.pool_realm(
    name = "pools/webrtc",
    extends = "pools/ci",
)
