# Copyright 2020 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

load("@chromium-luci//builders.star", "builders")
load("@chromium-luci//consoles.star", "consoles")
load("//console-header.star", "get_header")
load("//project.star", "settings")

# TODO(b/575621006): Remove once auto-restat-content is enabled by default in Siso.
builders.defaults.set(
    siso_experiments = ["auto-restat-content"],
)

consoles.defaults.set(
    repo = "https://chromium.googlesource.com/chromium/src",
    refs = [settings.ref],
    header = get_header(),
)

exec("./ci.star")
exec("./try.star")
exec("./trusted-robots.star")

# TODO(gbeaty) Move the builders in these files into the per-builder group
# files, this can't be done during the freeze because it changes the grace
# period
exec("./gpu.try.star")
exec("./angle.try.star")
exec("./swangle.try.star")
