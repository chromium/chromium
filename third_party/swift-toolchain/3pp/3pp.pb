# Copyright 2022 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

# IMPORTANT: When changing the download URL, also be sure to update the install
# directory in the `build` section. Otherwise the packaging bot will fail.

# IMPORTANT: When updating the version, you need to also update he version
# in //build/toolchain/apple/toolchain.gni so that all .swift modules are
# correctly considered dirty and built with the new version of the compiler.

create {
  platform_re: "mac-.*"
  source {
    url {
      download_url: "https://download.swift.org/swift-6.4.0-release/xcode/swift-6.4.0-RELEASE/swift-6.4.0-RELEASE-osx.pkg"
      version: "6.4.0-release"
    }
  }
  build {
    install: "install-mac.sh"
    install: "swift-6.4.0-RELEASE-osx"
  }
}

create {
  platform_re: "linux-amd64"
  source {
    url {
      download_url: "https://download.swift.org/swift-6.4.0-release/debian12/swift-6.4.0-RELEASE/swift-6.4.0-RELEASE-debian12.tar.gz"
      version: "6.4.0-release"
    }
    patch_version: "debian12"
  }
  build {
    install: "install-linux.sh"
    install: "swift-6.4.0-RELEASE-debian12"
  }
}

upload {
  pkg_prefix: "chromium/tools"
  pkg_name_override: "swift-toolchain"
}
