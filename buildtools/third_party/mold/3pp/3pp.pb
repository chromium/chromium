# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

create {
  source {
    git {
      repo: "https://github.com/rui314/mold.git"
      tag_pattern: "v%s"
      # Exclude pre-release tags (e.g. -rc, -pre), which otherwise sort above
      # the latest stable release.
      tag_filter_re: "^v[0-9]+\\.[0-9]+\\.[0-9]+$"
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
