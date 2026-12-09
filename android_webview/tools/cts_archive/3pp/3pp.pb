# Copyright 2023 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

create {
  source {
    script {
      name: "fetch.py"
      # Strip upstream CTS archives during `fetch.py checkout` so 3pp_sources
      # only stores the filtered WebView ZIPs instead of the full raw archives,
      # which otherwise hit packager disk, timeout, and CIPD verification limits
      # (crbug.com/465198825). No build block is needed because checkout writes
      # the final ZIPs directly.
      use_fetch_checkout_workflow: true
      verification_timeout: "30m"
    }
  }
}

upload {
  pkg_prefix: "chromium/android_webview/tools"
  universal: true
}
