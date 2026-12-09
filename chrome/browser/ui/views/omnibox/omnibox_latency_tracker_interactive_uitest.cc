// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Tests how `OmniboxLatencyTracker` follows the browser windows: which one is
// the startup window, and when its StartupToReady journey is dropped.

#include "chrome/browser/ui/views/omnibox/omnibox_latency_tracker.h"

#include <string>
#include <utility>

#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_view.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_base.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/test/browser_test.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "url/gurl.h"

namespace {

using State = OmniboxLatencyTracker::State;

LocationBarView* GetLocationBarView(BrowserWindowInterface* browser) {
  return BrowserView::GetBrowserViewForBrowser(browser)->GetLocationBarView();
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Describes the state that the latency metrics depend on, for failures.
std::string DescribeLatencyState(BrowserWindowInterface* browser) {
  const OmniboxLatencyTracker* tracker = OmniboxLatencyTracker::From(browser);
  const char* drop_reason =
      tracker ? tracker->GetLastDropReasonForTesting() : nullptr;
  const bool popup_open =
      GetLocationBarView(browser)->GetOmniboxPopupView()->IsOpen();
  return base::StrCat({"tracker state: ",
                       tracker ? base::NumberToString(static_cast<int>(
                                     tracker->GetStateForTesting()))
                               : "none",
                       ", drop reason: ", drop_reason ? drop_reason : "none",
                       ", window active: ", browser->IsActive() ? "yes" : "no",
                       ", popup open: ", popup_open ? "yes" : "no"});
}
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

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
  static void WaitForPopupHandlerReady(BrowserWindowInterface* browser) {
    ASSERT_TRUE(base::test::RunUntil([browser] {
      return GetLocationBarView(browser)
          ->GetOmniboxPopupView()
          ->IsPopupHandlerReady();
    }));
  }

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
    : public OmniboxLatencyTrackerFullWebUITestBase {
 protected:
  // Clicks the test harness's page, which closes the omnibox popup that can
  // take the activation from its window, and activates the window, so that no
  // activation of it is still pending when the test shows another window.
  void SettleHarnessWindow() {
    WaitForPopupHandlerReady(browser());
    ui_test_utils::ClickOnView(browser(), VIEW_ID_TAB_CONTAINER);
    ASSERT_TRUE(base::test::RunUntil([&] {
      return !GetLocationBarView(browser())->GetOmniboxPopupView()->IsOpen();
    }));
    ASSERT_TRUE(BringWindowToFront(browser()));
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return browser()->GetWindow()->IsActive(); }));
  }

  // Creates a normal browser window that isn't shown yet, whose active tab
  // opens `url`. If it's the startup window, its journey starts now.
  BrowserWindowInterface* CreateUnshownWindow(
      const GURL& url,
      ui::mojom::WindowShowState initial_show_state =
          ui::mojom::WindowShowState::kDefault) {
    BrowserWindowCreateParams params(browser()->GetProfile(),
                                     /*from_user_gesture=*/true);
    params.initial_show_state = initial_show_state;
    BrowserWindowInterface* window =
        CreateBrowserWindowForTesting(std::move(params));
    if (!window) {
      return nullptr;
    }
    chrome::AddTabAt(window, url, /*index=*/-1, /*foreground=*/true);
    if (OmniboxLatencyTracker* tracker = OmniboxLatencyTracker::From(window)) {
      tracker->SetApplicationStartForTesting(base::TimeTicks::Now());
    }
    return window;
  }
};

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

// StartupToReady is only measured for the first browser window shown in the
// process.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerFullWebUITest,
                       LaterWindowDoesNotStartStartupToReady) {
  // Arrange: the test harness showed the first window.

  // Act.
  BrowserWindowInterface* later_browser = chrome::OpenEmptyWindow(
      browser()->GetProfile(), /*should_trigger_session_restore=*/false);
  ASSERT_TRUE(later_browser);

  // Assert.
  OmniboxLatencyTracker* tracker = OmniboxLatencyTracker::From(later_browser);
  ASSERT_TRUE(tracker);
  EXPECT_EQ(tracker->GetStateForTesting(), State::kNotMeasured);
}

// Showing the first browser window starts StartupToReady; activating a non-NTP
// window drops it once the window's focus restore ends without auto-focusing
// the omnibox.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerFullWebUITest,
                       FirstWindowStartsJourneyAndNonNtpActivationDropsIt) {
  // Arrange: an unshown startup window with a non-NTP tab. Unlike the initial
  // about:blank of a new tab, it doesn't auto-focus the omnibox.
  ASSERT_NO_FATAL_FAILURE(SettleHarnessWindow());
  OmniboxLatencyTracker::ResetStartupWindowForTesting();
  BrowserWindowInterface* startup_browser =
      CreateUnshownWindow(GURL("chrome://version"));
  ASSERT_TRUE(startup_browser);
  OmniboxLatencyTracker* tracker = OmniboxLatencyTracker::From(startup_browser);
  ASSERT_TRUE(tracker);
  ASSERT_EQ(tracker->GetStateForTesting(), State::kNotShown);

  // Act: show and activate the window. On macOS and Linux, `Show()` leaves the
  // journey waiting until the activation runs `RestoreFocus()`.
  startup_browser->GetWindow()->Show();
  ASSERT_TRUE(BringWindowToFront(startup_browser));

  // Assert: once the activation's focus restore finishes, the journey that
  // `Show()` started is dropped, since the focus restore didn't focus the
  // omnibox.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return startup_browser->GetWindow()->IsActive() &&
           tracker->GetStateForTesting() != State::kAwaitingAutoFocus;
  }));
  EXPECT_EQ(tracker->GetStateForTesting(), State::kDropped);
  EXPECT_STREQ(tracker->GetLastDropReasonForTesting(), "not_auto_focused");
}

// A window shown inactive can be the first window shown in the process too,
// but its omnibox isn't auto-focused, so no window measures StartupToReady.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerFullWebUITest,
                       InactiveFirstWindowClaimsStartupWindow) {
  // Arrange: two windows that aren't shown yet, as if the test harness's window
  // weren't shown either. Give `later_browser` an NTP so that if
  // `ShowInactive()` failed to claim the startup window, `later_browser` would
  // start a journey.
  OmniboxLatencyTracker::ResetStartupWindowForTesting();
  BrowserWindowInterface* inactive_browser =
      CreateUnshownWindow(GURL("about:blank"));
  BrowserWindowInterface* later_browser = CreateUnshownWindow(GURL());
  ASSERT_TRUE(inactive_browser);
  ASSERT_TRUE(later_browser);

  // Act: the first window is shown inactive, and then the NTP window is shown.
  inactive_browser->GetWindow()->ShowInactive();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return inactive_browser->GetWindow()->IsVisible(); }));
  later_browser->GetWindow()->Show();

  // Assert.
  EXPECT_EQ(OmniboxLatencyTracker::From(inactive_browser)->GetStateForTesting(),
            State::kNotMeasured);
  OmniboxLatencyTracker* tracker = OmniboxLatencyTracker::From(later_browser);
  ASSERT_TRUE(tracker);
  EXPECT_EQ(tracker->GetStateForTesting(), State::kNotMeasured);
}

// A startup window created minimized, e.g. by session restore, isn't brought
// forward by the startup, so on every platform it counts as shown inactive: it
// claims the startup window without measuring StartupToReady. Otherwise Windows
// would drop it as soon as `Show()` returns, ChromeOS would activate it before
// minimizing it, and macOS and Linux would wait for the user to restore it.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerFullWebUITest,
                       StartupWindowCreatedMinimizedIsNotMeasured) {
  // Arrange: an unshown startup window with an NTP that's minimized.
  ASSERT_NO_FATAL_FAILURE(SettleHarnessWindow());
  OmniboxLatencyTracker::ResetStartupWindowForTesting();
  BrowserWindowInterface* startup_browser =
      CreateUnshownWindow(GURL(), ui::mojom::WindowShowState::kMinimized);
  ASSERT_TRUE(startup_browser);
  OmniboxLatencyTracker* tracker = OmniboxLatencyTracker::From(startup_browser);
  ASSERT_TRUE(tracker);

  // Act.
  startup_browser->GetWindow()->Show();

  // Assert.
  EXPECT_EQ(tracker->GetStateForTesting(), State::kNotMeasured);
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// On macOS and Linux, where a window is activated after `Show()`, a startup
// window whose first activation comes more than
// `OmniboxLatencyTracker::kMaxShowToActivationDelay` after its show drops its
// journey, since the sample would include how long the user took to bring the
// window forward.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerFullWebUITest,
                       StartupWindowActivatedLateDropsJourney) {
  // Arrange: an unshown startup window with an NTP, where any delay between its
  // show and its first activation is late. It's created inactive, so that its
  // show doesn't activate it: this harness keeps the test app active, and on
  // macOS a `Show()` that activates makes the window key right away. Its Full
  // WebUI omnibox's page is released, so that the Views omnibox takes the focus
  // that the activation restores, as before that page is ready. Then show it.
  ASSERT_NO_FATAL_FAILURE(SettleHarnessWindow());
  OmniboxLatencyTracker::ResetStartupWindowForTesting();
  const auto no_activation_delay =
      OmniboxLatencyTracker::SetMaxShowToActivationDelayForTesting(
          -base::Microseconds(1));
  BrowserWindowInterface* startup_browser =
      CreateUnshownWindow(GURL(), ui::mojom::WindowShowState::kInactive);
  ASSERT_TRUE(startup_browser);
  LocationBarView* location_bar = GetLocationBarView(startup_browser);
  ASSERT_TRUE(location_bar->GetOmniboxPopupPresenterForTesting()
                  ->ReleaseWebUIContents());
  ASSERT_FALSE(location_bar->IsFullWebUiOmniboxReady());
  OmniboxLatencyTracker* tracker = OmniboxLatencyTracker::From(startup_browser);
  ASSERT_TRUE(tracker);
  startup_browser->GetWindow()->Show();
  ASSERT_EQ(tracker->GetStateForTesting(), State::kAwaitingAutoFocus);

  // Act: activate the window after its show.
  ASSERT_TRUE(BringWindowToFront(startup_browser));

  // Assert.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return tracker->GetStateForTesting() != State::kAwaitingAutoFocus;
  })) << DescribeLatencyState(startup_browser);
  EXPECT_EQ(tracker->GetStateForTesting(), State::kDropped);
  EXPECT_STREQ(tracker->GetLastDropReasonForTesting(), "activated_late");
}
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

// A popup window (`TYPE_POPUP`) has no tracker, yet claims the startup window
// when it's the first window shown, so that no window measures StartupToReady.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerFullWebUITest,
                       PopupWindowShownFirstClaimsStartupWindow) {
  // Arrange: create a `TYPE_POPUP` window and a normal window.
  OmniboxLatencyTracker::ResetStartupWindowForTesting();
  BrowserWindowInterface* popup_browser =
      CreateBrowserWindow(BrowserWindowCreateParams(
          BrowserWindowInterface::TYPE_POPUP, *browser()->GetProfile(),
          /*from_user_gesture=*/true));
  BrowserWindowInterface* normal_browser = CreateUnshownWindow(GURL());
  ASSERT_TRUE(popup_browser);
  ASSERT_TRUE(normal_browser);
  ASSERT_FALSE(OmniboxLatencyTracker::From(popup_browser));
  chrome::AddTabAt(popup_browser, GURL("about:blank"), /*index=*/-1,
                   /*foreground=*/true);

  // Act: show the popup window first.
  popup_browser->GetWindow()->ShowInactive();
  normal_browser->GetWindow()->Show();

  // Assert: the normal window isn't the startup window.
  OmniboxLatencyTracker* tracker = OmniboxLatencyTracker::From(normal_browser);
  ASSERT_TRUE(tracker);
  EXPECT_EQ(tracker->GetStateForTesting(), State::kNotMeasured);
}

}  // namespace
