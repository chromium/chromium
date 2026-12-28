// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>

#include "base/command_line.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "components/omnibox/common/omnibox_features.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/scoped_page_focus_override.h"
#include "ui/gfx/switches.h"

class OmniboxEverywhereWebUITest : public WebUIMochaBrowserTest {
 protected:
  OmniboxEverywhereWebUITest() {
    set_test_loader_host(chrome::kChromeUIOmniboxEverywhereHost);
    scoped_feature_list_.InitAndEnableFeature(omnibox::kOmniboxEverywhere);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    WebUIMochaBrowserTest::SetUpCommandLine(command_line);
    // WebUI Mocha tests assert expand/collapse CSS animation names and states,
    // which are otherwise suppressed when the host OS enables reduced motion.
    command_line->AppendSwitch(switches::kForcePrefersNoReducedMotion);
  }

  // Emulates page focus and ignores native OS input events so window activation
  // changes and stray SendInput keystrokes from parallel browser tests do not
  // dispatch spurious blur or input events mid-test.
  // Note: `IgnoreInputEvents()` drops all input routed through
  // `RenderWidgetHostImpl` (including `content::Simulate*`,
  // `ui_test_utils::Send*`, and DevTools `Input.*`), so tests in this fixture
  // must dispatch synthetic DOM events in JS.
  void OnWebContentsAvailable(content::WebContents* web_contents) override {
    focus_override_ =
        std::make_unique<content::ScopedPageFocusOverride>(web_contents);
    ignore_input_events_ =
        web_contents->IgnoreInputEvents(/*audit_callback=*/std::nullopt);
  }

  void TearDownOnMainThread() override {
    ignore_input_events_.reset();
    focus_override_.reset();
    WebUIMochaBrowserTest::TearDownOnMainThread();
  }

 private:
  std::unique_ptr<content::ScopedPageFocusOverride> focus_override_;
  std::optional<content::WebContents::ScopedIgnoreInputEvents>
      ignore_input_events_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereWebUITest, Omnibox) {
  RunTest("omnibox_everywhere/omnibox_test.js",
          "runMochaSuite('OmniboxEverywhereOmniboxTest');");
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereWebUITest, Composebox) {
  RunTest("omnibox_everywhere/omnibox_test.js",
          "runMochaSuite('OmniboxEverywhereComposeboxTest');");
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereWebUITest, App) {
  RunTest("omnibox_everywhere/omnibox_test.js",
          "runMochaSuite('OmniboxEverywhereAppTest');");
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereWebUITest, ProfileIcon) {
  RunTest("omnibox_everywhere/omnibox_test.js",
          "runMochaSuite('OmniboxEverywhereProfileIconTest');");
}

// TODO(https://crbug.com/588034140): Re-enable on Mac once fixed.
#if BUILDFLAG(IS_MAC)
#define MAYBE_ContextMenu DISABLED_ContextMenu
#else
#define MAYBE_ContextMenu ContextMenu
#endif
IN_PROC_BROWSER_TEST_F(OmniboxEverywhereWebUITest, MAYBE_ContextMenu) {
  RunTest("omnibox_everywhere/omnibox_test.js",
          "runMochaSuite('OmniboxEverywhereContextMenuTest');");
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereWebUITest, FreModal) {
  RunTest("omnibox_everywhere/fre_modal_test.js", "mocha.run();");
}

IN_PROC_BROWSER_TEST_F(OmniboxEverywhereWebUITest, FreChin) {
  RunTest("omnibox_everywhere/fre_chin_test.js", "mocha.run();");
}
