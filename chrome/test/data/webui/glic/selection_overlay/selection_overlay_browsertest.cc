// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_test.h"

class GlicSelectionOverlayWebUIBrowserTest : public WebUIMochaBrowserTest {
 protected:
  GlicSelectionOverlayWebUIBrowserTest() {
    set_test_loader_scheme(content::kChromeUIUntrustedScheme);
    set_test_loader_host(chrome::kChromeUIGlicUntrustedHost);
  }

 private:
  glic::GlicTestEnvironment glic_test_env_;
};

IN_PROC_BROWSER_TEST_F(GlicSelectionOverlayWebUIBrowserTest,
                       GlicSelectionOverlay) {
  RunTest("glic/selection_overlay/glic_selection_overlay_test.js",
          "runMochaSuite('GlicSelectionOverlay')");
}

IN_PROC_BROWSER_TEST_F(GlicSelectionOverlayWebUIBrowserTest,
                       GlicSelectionOverlayClick) {
  RunTest("glic/selection_overlay/glic_selection_overlay_test.js",
          "runMochaSuite('GlicSelectionOverlayClick')");
}

IN_PROC_BROWSER_TEST_F(GlicSelectionOverlayWebUIBrowserTest,
                       GlicSelectionOverlayLayoutPromptBox) {
  RunTest("glic/selection_overlay/glic_selection_overlay_test.js",
          "runMochaSuite('GlicSelectionOverlayLayout PromptBox')");
}

IN_PROC_BROWSER_TEST_F(GlicSelectionOverlayWebUIBrowserTest,
                       GlicSelectionOverlayLayoutPromptBoxFallback) {
  RunTest("glic/selection_overlay/glic_selection_overlay_test.js",
          "runMochaSuite('GlicSelectionOverlayLayout PromptBoxFallback')");
}

IN_PROC_BROWSER_TEST_F(GlicSelectionOverlayWebUIBrowserTest,
                       GlicSelectionOverlayLayoutChips) {
  RunTest("glic/selection_overlay/glic_selection_overlay_test.js",
          "runMochaSuite('GlicSelectionOverlayLayout Chips')");
}

IN_PROC_BROWSER_TEST_F(GlicSelectionOverlayWebUIBrowserTest,
                       GlicSelectionOverlayLayoutCard) {
  RunTest("glic/selection_overlay/glic_selection_overlay_test.js",
          "runMochaSuite('GlicSelectionOverlayLayout Card')");
}

IN_PROC_BROWSER_TEST_F(GlicSelectionOverlayWebUIBrowserTest,
                       GlicSelectionOverlayLayoutCardMotion) {
  RunTest("glic/selection_overlay/glic_selection_overlay_test.js",
          "runMochaSuite('GlicSelectionOverlayLayout CardMotion')");
}

IN_PROC_BROWSER_TEST_F(GlicSelectionOverlayWebUIBrowserTest,
                       InlineFulfillmentHost) {
  RunTest("glic/selection_overlay/inline_fulfillment_host_test.js",
          "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(GlicSelectionOverlayWebUIBrowserTest,
                       ExplainFulfillment) {
  RunTest("glic/selection_overlay/explain_fulfillment_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(GlicSelectionOverlayWebUIBrowserTest, Markdown) {
  RunTest("glic/selection_overlay/markdown_test.js", "mocha.run()");
}
