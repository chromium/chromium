// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Tests how `OmniboxLatencyTracker` follows the browser windows: which one is
// the startup window, and when its StartupToReady journey is dropped.

#include "chrome/browser/ui/views/omnibox/omnibox_latency_tracker.h"

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/test/browser_test.h"
#include "url/gurl.h"

namespace {

// Enables the Full WebUI omnibox.
class OmniboxLatencyTrackerFullWebUITestBase : public InProcessBrowserTest {
 public:
  OmniboxLatencyTrackerFullWebUITestBase() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{omnibox::internal::kWebUIOmniboxFullPopup},
        /*disabled_features=*/{omnibox::internal::kWebUIOmniboxPopup,
                               // Windows with the WebUI location bar, which
                               // replaces `LocationBarView`, have no tracker.
                               features::kWebUILocationBar,
                               features::kWebUIToolbar,
                               // Unused here. Creating its status icon after
                               // startup can hang the browser on macOS.
                               omnibox::kOmniboxEverywhere});
    // `interactive_ui_tests` wait for each window's activation before the test,
    // but the Full WebUI omnibox popup can take the activation from the window
    // once the window focuses its omnibox. Bring the window to the front
    // without waiting for its activation instead.
    set_global_browser_set_up_function(&BringWindowToFront);
  }

  ~OmniboxLatencyTrackerFullWebUITestBase() override {
    set_global_browser_set_up_function(
        &ui_test_utils::BringBrowserWindowToFront);
  }

 protected:
  static bool BringWindowToFront(const BrowserWindowInterface* browser) {
    BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser);
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
    // Unlike `Activate()`, this also takes the foreground from other
    // processes' windows, e.g. a system flyout, and on Mac reliably activates
    // the test process. It only waits for the window itself to become the
    // foreground or key window.
    return ui_test_utils::ShowAndFocusNativeWindow(
        browser_view->GetNativeWindow());
#else
    browser_view->Activate();
    return true;
#endif
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Opens windows after the test harness's startup window.
class OmniboxLatencyTrackerFullWebUITest
    : public OmniboxLatencyTrackerFullWebUITestBase {};

// `BrowserWindowFeatures` creates a tracker for a normal browser window, which
// has a `LocationBarView`, and none for a popup window.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerFullWebUITest,
                       NormalWindowHasTrackerAndPopupWindowHasNone) {
  // Arrange: the test harness created a normal window.

  // Act.
  BrowserWindowInterface* popup_browser =
      CreateBrowserWindow(BrowserWindowCreateParams(
          BrowserWindowInterface::TYPE_POPUP, *browser()->GetProfile(),
          /*from_user_gesture=*/true));
  ASSERT_TRUE(popup_browser);
  chrome::AddTabAt(popup_browser, GURL("about:blank"), /*index=*/-1,
                   /*foreground=*/true);

  // Assert.
  EXPECT_TRUE(OmniboxLatencyTracker::From(browser()));
  EXPECT_FALSE(OmniboxLatencyTracker::From(popup_browser));
}

}  // namespace
