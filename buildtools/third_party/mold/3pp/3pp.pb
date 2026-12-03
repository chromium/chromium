# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

create {
  source {
    git {
      # TODO(agrieve): Move back to rui314 if PRs are accepted:
      #    https://github.com/rui314/mold/pull/1590
      #    https://github.com/rui314/mold/pull/1790
      repo: "https://github.com/agrieve/mold.git"
      fixed_commit: "3882f1ca9006079b4e131e75ae890dd340b9ca8c"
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
