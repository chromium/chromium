# Copyright 2025 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

ci_constants = struct(
    # Per-test location filters for webdriver_bidi_e2e_tests. The test depends
    # on //chrome, so gn analyze selects it for almost any browser change. With
    # these filters, try builders only run it when WebDriver BiDi, ChromeDriver
    # or the common CDP backend is touched. CI builders always run it.
    BIDI_TEST_LOCATION_FILTERS = [
        "third_party/chromium-bidi/.+",
        "chrome/test/chromedriver/.+",
        "content/browser/devtools/.+",
        "chrome/browser/devtools/.+",
        "third_party/blink/public/devtools_protocol/.+",
        "third_party/blink/renderer/core/inspector/.+",
    ],
    # Per-test location filters for webdriver_bidi_unittests. The unit tests
    # only cover the code in //third_party/chromium-bidi, so try builders only
    # run them when that directory is touched. CI builders always run them.
    BIDI_UNITTEST_LOCATION_FILTERS = [
        "third_party/chromium-bidi/.+",
    ],
    DEFAULT_EXECUTABLE = "recipe:chromium",
    DEFAULT_EXECUTION_TIMEOUT = 3 * time.hour,
    DEFAULT_FYI_PRIORITY = 35,
    DEFAULT_POOL = "luci.chromium.ci",
    DEFAULT_SHADOW_POOL = "luci.chromium.try",
    DEFAULT_SERVICE_ACCOUNT = "chromium-ci-builder@chops-service-accounts.iam.gserviceaccount.com",
    DEFAULT_SHADOW_SERVICE_ACCOUNT = "chromium-try-builder@chops-service-accounts.iam.gserviceaccount.com",
    DEFAULT_TREE_CLOSING_NOTIFIERS = ["chromium-tree-closer", "chromium-tree-closer-email"],
)
