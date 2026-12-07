# Copyright 2026 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

create {
  source {
    git {
      # TODO(agrieve): Move back to rui314 if PRs are accepted:
      #    https://github.com/rui314/mold/pull/1590
      #    https://github.com/rui314/mold/pull/1790
      #    https://github.com/rui314/mold/pull/1794
      repo: "https://github.com/agrieve/mold.git"
      fixed_commit: "93fe89610c72952d0d10298a588e42a44e25bd5f"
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
