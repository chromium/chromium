// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <utility>

#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "components/history_clusters/core/features.h"
#include "components/search/ntp_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_devtools_protocol_client.h"

class GlicWebUIBrowserTest : public WebUIMochaBrowserTest {
 protected:
  GlicWebUIBrowserTest() { set_test_loader_host(chrome::kChromeUIGlicHost); }

  void SetUp() override { WebUIMochaBrowserTest::SetUp(); }

 private:
  glic::GlicTestEnvironment glic_test_env_;
};

IN_PROC_BROWSER_TEST_F(GlicWebUIBrowserTest, UnitTestObservable) {
  RunTest("glic/unit_tests/observable_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(GlicWebUIBrowserTest, UnitTestGlicApiClient) {
  RunTest("glic/unit_tests/glic_api_client_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(GlicWebUIBrowserTest, UnitTestMojoLogging) {
  RunTest("glic/unit_tests/mojo_logging_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(GlicWebUIBrowserTest, UnitTestMojoRemote) {
  RunTest("glic/unit_tests/mojo_remote_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(GlicWebUIBrowserTest, UnitTestActorClient) {
  RunTest("glic/unit_tests/actor_client_test.js", "mocha.run()");
}

class GlicOverlayWebUIBrowserTest : public WebUIMochaBrowserTest {
 protected:
  GlicOverlayWebUIBrowserTest() {
    set_test_loader_host(std::string(chrome::kChromeUIGlicHost) + "/overlay");
  }

  void SetUp() override { WebUIMochaBrowserTest::SetUp(); }

 private:
  glic::GlicTestEnvironment glic_test_env_;
};

IN_PROC_BROWSER_TEST_F(GlicOverlayWebUIBrowserTest, UnitTestOverlay) {
  RunTestWithoutTestLoader("glic/unit_tests/overlay_test.js", "mocha.run()");
}

// Emulates the safe area that an edge-to-edge Android bottom sheet reports, so
// the overlay layout can be checked on desktop. The dynamic insets are smaller
// than the max insets to pin which of the two the layout follows.
class GlicOverlaySafeAreaWebUIBrowserTest
    : public GlicOverlayWebUIBrowserTest,
      public content::TestDevToolsProtocolClient {
 protected:
  void OnWebContentsAvailable(content::WebContents* web_contents) override {
    // Code coverage bots detach all DevTools clients before teardown.
    set_agent_host_can_close();
    AttachToWebContents(web_contents);
    base::DictValue insets;
    insets.Set("top", 10);
    insets.Set("topMax", 18);
    insets.Set("bottom", 12);
    insets.Set("bottomMax", 24);
    base::DictValue params;
    params.Set("insets", std::move(insets));
    ASSERT_TRUE(SendCommandSync("Emulation.setSafeAreaInsetsOverride",
                                std::move(params)))
        << "Failed to emulate the safe-area insets";
  }

  void TearDownOnMainThread() override {
    DetachProtocolClient();
    GlicOverlayWebUIBrowserTest::TearDownOnMainThread();
  }
};

IN_PROC_BROWSER_TEST_F(GlicOverlaySafeAreaWebUIBrowserTest,
                       UnitTestOverlaySafeArea) {
  RunTestWithoutTestLoader("glic/unit_tests/overlay_safe_area_test.js",
                           "mocha.run()");
}
