# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

create {
  source {
    git {
      # TODO(agrieve): Move back to rui314 if PR is accepted:
      #    https://github.com/rui314/mold/pull/1590
      repo: "https://github.com/agrieve/mold.git"
      fixed_commit: "cca0067dfc8b85588163d103ae2ef9d8f0154425"
    }
  }

  build {
    install: "install.sh"
    external_tool: "infra/3pp/tools/rust/${platform}@3@1.100.1"
  }
}

upload {
  pkg_prefix: "chromium/buildtools/third_party/mold"
  universal: true
}
