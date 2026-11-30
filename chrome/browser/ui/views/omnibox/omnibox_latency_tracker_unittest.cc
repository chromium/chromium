// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_latency_tracker.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/test/task_environment.h"
#include "base/test/tracing/test_trace_processor.h"
#include "base/test/tracing/trace_test_utils.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/startup_metric_utils/browser/startup_metric_utils.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using EndingJourney = OmniboxLatencyTracker::EndingJourney;
using State = OmniboxLatencyTracker::State;
using Ui = OmniboxLatencyTracker::Ui;

constexpr char kStartupViewsHistogram[] =
    "Omnibox.Latency.StartupToReady.Views";
constexpr char kStartupFullWebUIHistogram[] =
    "Omnibox.Latency.StartupToReady.FullWebUI";

// Whether `Show()` normally activates the window synchronously, so that
// `OnWindowShown()` drops a journey whose window it didn't activate.
constexpr bool kShowActivatesWindow =
    BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS);

// Answers whether its tabs are NTPs, which auto-focus the omnibox.
class FakeWebContentsDelegate : public content::WebContentsDelegate {
 public:
  explicit FakeWebContentsDelegate(bool is_ntp) : is_ntp_(is_ntp) {}

  // content::WebContentsDelegate:
  bool ShouldFocusLocationBarByDefault(content::WebContents* source) override {
    return is_ntp_;
  }

 private:
  const bool is_ntp_;
};

class OmniboxLatencyTrackerTest : public ChromeRenderViewHostTestHarness {
 protected:
  OmniboxLatencyTrackerTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    // Earlier tests in this process may have shown a window or interrupted the
    // startup.
    OmniboxLatencyTracker::ResetStartupWindowForTesting();
    startup_metric_utils::GetBrowser().ResetSessionForTesting();
    tracker_ = std::make_unique<OmniboxLatencyTracker>(window_);
    tracker_->SetApplicationStartForTesting(application_start_);
    ntp_ = CreateTab(ntp_delegate_);
    page_ = CreateTab(page_delegate_);
    ON_CALL(window_, GetActiveTabInterface())
        .WillByDefault(testing::Return(&active_tab_));
    SetActiveTab(ntp_.get());
  }

  void TearDown() override {
    tracker_.reset();
    ntp_.reset();
    page_.reset();
    OmniboxLatencyTracker::ResetStartupWindowForTesting();
    startup_metric_utils::GetBrowser().ResetSessionForTesting();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  std::unique_ptr<content::WebContents> CreateTab(
      content::WebContentsDelegate& delegate) {
    std::unique_ptr<content::WebContents> tab = CreateTestWebContents();
    tab->SetDelegate(&delegate);
    return tab;
  }

  // Makes `contents` the window's active tab.
  void SetActiveTab(content::WebContents* contents) {
    ON_CALL(active_tab_, GetContents())
        .WillByDefault(testing::Return(contents));
  }

  // Shows the window as the startup window, which starts StartupToReady.
  void ShowStartupWindow() {
    OmniboxLatencyTracker::OnWindowWillShow(&window_, /*show_inactive=*/false);
    ASSERT_EQ(state(), State::kAwaitingAutoFocus);
  }

  // Makes `contents` the active tab, and shows the omnibox focused for it.
  // Returns the journey that this ends.
  std::optional<EndingJourney> FocusOmnibox(content::WebContents* contents,
                                            Ui ui = Ui::kFullWebUI) {
    SetActiveTab(contents);
    return OmniboxLatencyTracker::OnOmniboxFocused(&window_, ui, contents);
  }

  // Restores the focus on the window's first activation, which focuses the
  // omnibox for `contents`. Returns the journey that this ends.
  std::optional<EndingJourney> RestoreFocusToOmnibox(
      content::WebContents* contents,
      Ui ui = Ui::kFullWebUI) {
    std::optional<EndingJourney> journey = FocusOmnibox(contents, ui);
    OmniboxLatencyTracker::OnFocusRestoreEnded(&window_);
    return journey;
  }

  // Lets the mock time pass.
  void Wait(base::TimeDelta time) { task_environment()->FastForwardBy(time); }

  OmniboxLatencyTracker& tracker() { return *tracker_; }
  State state() { return tracker().GetStateForTesting(); }
  const char* drop_reason() { return tracker().GetLastDropReasonForTesting(); }

  const base::TimeTicks application_start_ =
      base::TimeTicks::Now() - base::Seconds(2);
  testing::NiceMock<MockBrowserWindowInterface> window_;
  tabs::MockTabInterface active_tab_;
  FakeWebContentsDelegate ntp_delegate_{/*is_ntp=*/true};
  FakeWebContentsDelegate page_delegate_{/*is_ntp=*/false};
  std::unique_ptr<OmniboxLatencyTracker> tracker_;
  std::unique_ptr<content::WebContents> ntp_;
  std::unique_ptr<content::WebContents> page_;
};

TEST_F(OmniboxLatencyTrackerTest, FocusRestoreEndsStartupToReadyOnceForAnNtp) {
  // Arrange
  ShowStartupWindow();

  // Act: the window's first activation focuses the omnibox for its NTP.
  const std::optional<EndingJourney> journey = FocusOmnibox(ntp_.get());
  const std::optional<EndingJourney> again = FocusOmnibox(ntp_.get());
  OmniboxLatencyTracker::OnFocusRestoreEnded(&window_);

  // Assert
  ASSERT_TRUE(journey);
  EXPECT_STREQ(journey->histogram_name, kStartupFullWebUIHistogram);
  EXPECT_EQ(journey->start_time, application_start_);
  EXPECT_FALSE(again);
  EXPECT_EQ(state(), State::kEnded);
}

TEST_F(OmniboxLatencyTrackerTest, JourneyHistogramMatchesUi) {
  // Arrange
  ShowStartupWindow();

  // Act
  const std::optional<EndingJourney> journey =
      RestoreFocusToOmnibox(ntp_.get(), Ui::kViews);

  // Assert
  ASSERT_TRUE(journey);
  EXPECT_STREQ(journey->histogram_name, kStartupViewsHistogram);
}

TEST_F(OmniboxLatencyTrackerTest, InputsOnlyReachTheirWindowsTracker) {
  // Arrange: the startup window is shown, and there's a window without a
  // tracker, e.g. a popup window.
  OmniboxLatencyTracker::OnWindowWillShow(&window_, /*show_inactive=*/false);
  testing::NiceMock<MockBrowserWindowInterface> popup_window;

  // Act: the popup window's inputs, and then the startup window's focus. The
  // popup window's focus restore would drop the journey if it reached the
  // startup window's tracker.
  OmniboxLatencyTracker::OnWindowShown(&popup_window);
  OmniboxLatencyTracker::OnFocusRestoreEnded(&popup_window);
  OmniboxLatencyTracker::OnFocusHeldForFullWebUI(&popup_window, page_.get());
  OmniboxLatencyTracker::OnHeldFocusLost(&popup_window);
  OmniboxLatencyTracker::OnFullWebUIOmniboxReady(&popup_window);
  const std::optional<EndingJourney> popup_journey =
      OmniboxLatencyTracker::OnOmniboxFocused(&popup_window, Ui::kFullWebUI,
                                              page_.get());
  const std::optional<EndingJourney> journey =
      OmniboxLatencyTracker::OnOmniboxFocused(&window_, Ui::kFullWebUI,
                                              ntp_.get());

  // Assert
  EXPECT_EQ(OmniboxLatencyTracker::From(&window_), tracker_.get());
  EXPECT_FALSE(OmniboxLatencyTracker::From(&popup_window));
  EXPECT_FALSE(OmniboxLatencyTracker::From(nullptr));
  EXPECT_FALSE(popup_journey);
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->start_time, application_start_);
}

TEST_F(OmniboxLatencyTrackerTest, OnlyFirstShowStartsStartupToReady) {
  // Arrange: the window's journey was dropped after its first show.
  ShowStartupWindow();
  OmniboxLatencyTracker::OnFocusRestoreEnded(&window_);
  ASSERT_EQ(state(), State::kDropped);

  // Act: the window is shown again, e.g. after it was hidden.
  OmniboxLatencyTracker::OnWindowWillShow(&window_, /*show_inactive=*/false);

  // Assert
  EXPECT_EQ(state(), State::kDropped);
}

TEST_F(OmniboxLatencyTrackerTest, OnlyFirstWindowShownStartsStartupToReady) {
  // Arrange: a later window.
  testing::NiceMock<MockBrowserWindowInterface> later_window;
  OmniboxLatencyTracker later_tracker(later_window);
  later_tracker.SetApplicationStartForTesting(application_start_);

  // Act
  OmniboxLatencyTracker::OnWindowWillShow(&window_, /*show_inactive=*/false);
  OmniboxLatencyTracker::OnWindowWillShow(&later_window,
                                          /*show_inactive=*/false);

  // Assert
  EXPECT_EQ(state(), State::kAwaitingAutoFocus);
  EXPECT_EQ(later_tracker.GetStateForTesting(), State::kNotMeasured);
}

TEST_F(OmniboxLatencyTrackerTest, WindowWithoutTrackerCanBeStartupWindow) {
  // Arrange: a window without a tracker, e.g. a popup window, is shown first.
  testing::NiceMock<MockBrowserWindowInterface> popup_window;
  OmniboxLatencyTracker::OnWindowWillShow(&popup_window,
                                          /*show_inactive=*/false);

  // Act
  OmniboxLatencyTracker::OnWindowWillShow(&window_, /*show_inactive=*/false);

  // Assert
  EXPECT_EQ(state(), State::kNotMeasured);
}

TEST_F(OmniboxLatencyTrackerTest,
       InactiveShowClaimsStartupWindowWithoutJourney) {
  // Arrange: a later window.
  testing::NiceMock<MockBrowserWindowInterface> later_window;
  OmniboxLatencyTracker later_tracker(later_window);
  later_tracker.SetApplicationStartForTesting(application_start_);

  // Act: the first window is shown inactive, which doesn't auto-focus its
  // omnibox, and then the later window is shown.
  OmniboxLatencyTracker::OnWindowWillShow(&window_, /*show_inactive=*/true);
  OmniboxLatencyTracker::OnWindowWillShow(&later_window,
                                          /*show_inactive=*/false);

  // Assert: neither window measures StartupToReady.
  EXPECT_EQ(state(), State::kNotMeasured);
  EXPECT_EQ(later_tracker.GetStateForTesting(), State::kNotMeasured);
}

TEST_F(OmniboxLatencyTrackerTest,
       WindowWithoutTrackerShownInactiveCanBeStartupWindow) {
  // Arrange: a window without a tracker, e.g. a popup window, is shown
  // inactive first.
  testing::NiceMock<MockBrowserWindowInterface> popup_window;
  OmniboxLatencyTracker::OnWindowWillShow(&popup_window,
                                          /*show_inactive=*/true);

  // Act
  OmniboxLatencyTracker::OnWindowWillShow(&window_, /*show_inactive=*/false);

  // Assert
  EXPECT_EQ(state(), State::kNotMeasured);
}

TEST_F(OmniboxLatencyTrackerTest, InterruptedStartupDoesNotStartJourney) {
  // Arrange: other UI, e.g. the profile picker, interrupted the startup.
  startup_metric_utils::GetBrowser().SetNonBrowserUIDisplayed();

  // Act
  OmniboxLatencyTracker::OnWindowWillShow(&window_, /*show_inactive=*/false);

  // Assert
  EXPECT_EQ(state(), State::kNotMeasured);
}

TEST_F(OmniboxLatencyTrackerTest, NullApplicationStartDoesNotStartJourney) {
  // Arrange: there's no application start, e.g. on ChromeOS for a window that
  // the user opened.
  tracker().SetApplicationStartForTesting(base::TimeTicks());

  // Act
  OmniboxLatencyTracker::OnWindowWillShow(&window_, /*show_inactive=*/false);

  // Assert
  EXPECT_EQ(state(), State::kNotMeasured);
}

TEST_F(OmniboxLatencyTrackerTest, StartupInterruptedAfterShowDropsJourney) {
  // Arrange: other UI, e.g. a message box, interrupts the startup after the
  // window shows.
  ShowStartupWindow();
  startup_metric_utils::GetBrowser().SetNonBrowserUIDisplayed();

  // Act
  const std::optional<EndingJourney> journey =
      RestoreFocusToOmnibox(ntp_.get());

  // Assert
  EXPECT_FALSE(journey);
  EXPECT_EQ(state(), State::kDropped);
  EXPECT_STREQ(drop_reason(), "startup_interrupted");
}

TEST_F(OmniboxLatencyTrackerTest, FocusForNonNtpDropsJourney) {
  // Arrange
  ShowStartupWindow();

  // Act: the omnibox is focused while the active page isn't an NTP.
  const std::optional<EndingJourney> for_page = FocusOmnibox(page_.get());

  // Assert: the journey is dropped right away, before the focus restore ends.
  EXPECT_FALSE(for_page);
  EXPECT_EQ(state(), State::kDropped);
  EXPECT_STREQ(drop_reason(), "not_ntp");
}

TEST_F(OmniboxLatencyTrackerTest, FocusBeforeFocusRestoreEndsJourney) {
  // Arrange
  ShowStartupWindow();

  // Act: the omnibox is focused for the NTP before the window's first focus
  // restore, e.g. by the macOS full screen fallback right after `Show()`.
  const std::optional<EndingJourney> journey = FocusOmnibox(ntp_.get());

  // Assert: what focused the omnibox doesn't matter.
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->start_time, application_start_);
  EXPECT_EQ(state(), State::kEnded);
}

TEST_F(OmniboxLatencyTrackerTest, FocusRestoreWithoutOmniboxFocusDropsJourney) {
  // Arrange
  ShowStartupWindow();

  // Act: the focus restore focuses something else, e.g. the page, and the user
  // focuses the omnibox later.
  OmniboxLatencyTracker::OnFocusRestoreEnded(&window_);
  const std::optional<EndingJourney> later = FocusOmnibox(ntp_.get());

  // Assert: the later focus can't end the journey.
  EXPECT_FALSE(later);
  EXPECT_EQ(state(), State::kDropped);
  EXPECT_STREQ(drop_reason(), "not_auto_focused");
}

TEST_F(OmniboxLatencyTrackerTest, FocusRestoreBeforeShowIsIgnored) {
  // Arrange: a tab switch in the unshown window ran a focus restore.
  OmniboxLatencyTracker::OnFocusRestoreEnded(&window_);

  // Act
  OmniboxLatencyTracker::OnWindowWillShow(&window_, /*show_inactive=*/false);

  // Assert
  EXPECT_EQ(state(), State::kAwaitingAutoFocus);
}

TEST_F(OmniboxLatencyTrackerTest, FocusForInactiveTabIsIgnored) {
  // Arrange: a tab switch made a page the active tab, but the omnibox still
  // shows the previous tab, an NTP.
  ShowStartupWindow();
  SetActiveTab(page_.get());

  // Act: the omnibox shows focus for the inactive NTP, holds it and loses it.
  const std::optional<EndingJourney> journey =
      OmniboxLatencyTracker::OnOmniboxFocused(&window_, Ui::kFullWebUI,
                                              ntp_.get());
  OmniboxLatencyTracker::OnFocusHeldForFullWebUI(&window_, ntp_.get());
  OmniboxLatencyTracker::OnHeldFocusLost(&window_);

  // Assert: the inactive tab's focus neither ends, holds nor drops the journey.
  EXPECT_FALSE(journey);
  EXPECT_EQ(state(), State::kAwaitingAutoFocus);
}

TEST_F(OmniboxLatencyTrackerTest, HandoffToFullWebUIEndsStartupToReady) {
  // Arrange: the focus restore focuses the Views omnibox, which holds the focus
  // until the Full WebUI omnibox is ready.
  ShowStartupWindow();
  OmniboxLatencyTracker::OnFocusHeldForFullWebUI(&window_, ntp_.get());
  OmniboxLatencyTracker::OnFocusRestoreEnded(&window_);
  ASSERT_EQ(state(), State::kAwaitingFullWebUIHandoff);

  // Act: a Views focus, which can't end the journey while the Views omnibox
  // holds the focus. Then the Full WebUI omnibox is ready, and the handoff
  // shows it focused.
  const std::optional<EndingJourney> views_journey =
      FocusOmnibox(ntp_.get(), Ui::kViews);
  const std::optional<EndingJourney> journey = FocusOmnibox(ntp_.get());
  OmniboxLatencyTracker::OnFullWebUIOmniboxReady(&window_);

  // Assert
  EXPECT_FALSE(views_journey);
  ASSERT_TRUE(journey);
  EXPECT_STREQ(journey->histogram_name, kStartupFullWebUIHistogram);
  EXPECT_EQ(journey->start_time, application_start_);
  EXPECT_EQ(state(), State::kEnded);
}

TEST_F(OmniboxLatencyTrackerTest, HandoffWithoutOmniboxFocusDropsJourney) {
  // Arrange: the Views omnibox holds the focus for the Full WebUI omnibox.
  ShowStartupWindow();
  OmniboxLatencyTracker::OnFocusHeldForFullWebUI(&window_, ntp_.get());

  // Act: the Full WebUI omnibox is ready, but the handoff doesn't show it
  // focused.
  OmniboxLatencyTracker::OnFullWebUIOmniboxReady(&window_);

  // Assert
  EXPECT_EQ(state(), State::kDropped);
  EXPECT_STREQ(drop_reason(), "no_focus_handoff");
}

TEST_F(OmniboxLatencyTrackerTest, HeldFocusLostDropsJourney) {
  // Arrange: the Views omnibox holds the restored focus for the handoff.
  ShowStartupWindow();
  OmniboxLatencyTracker::OnFocusHeldForFullWebUI(&window_, ntp_.get());
  OmniboxLatencyTracker::OnFocusRestoreEnded(&window_);

  // Act: the user moves the focus away before the Full WebUI omnibox is ready,
  // which then has no focus to hand off.
  OmniboxLatencyTracker::OnHeldFocusLost(&window_);
  OmniboxLatencyTracker::OnFullWebUIOmniboxReady(&window_);

  // Assert: the journey was dropped when the focus was lost.
  EXPECT_EQ(state(), State::kDropped);
  EXPECT_STREQ(drop_reason(), "held_focus_lost");
}

TEST_F(OmniboxLatencyTrackerTest, ReadyBeforeActivationKeepsJourney) {
  // Arrange
  ShowStartupWindow();

  // Act: the Full WebUI omnibox is ready before the window's first activation,
  // which then focuses it.
  OmniboxLatencyTracker::OnFullWebUIOmniboxReady(&window_);
  const std::optional<EndingJourney> journey =
      RestoreFocusToOmnibox(ntp_.get());

  // Assert
  EXPECT_TRUE(journey);
}

TEST_F(OmniboxLatencyTrackerTest, RestartJourneyForTestingMeasuresAgain) {
  // Arrange: the focus restore didn't focus the omnibox, which dropped the
  // journey.
  ShowStartupWindow();
  OmniboxLatencyTracker::OnFocusRestoreEnded(&window_);
  ASSERT_EQ(state(), State::kDropped);
  const base::TimeTicks restart_time = base::TimeTicks::Now();

  // Act: a test restarts the journey, and the omnibox is focused for the NTP.
  tracker().RestartJourneyForTesting(restart_time);
  const std::optional<EndingJourney> journey = FocusOmnibox(ntp_.get());

  // Assert: the focus ends the restarted journey at its new start, and the old
  // drop reason is gone.
  ASSERT_TRUE(journey);
  EXPECT_EQ(journey->start_time, restart_time);
  EXPECT_EQ(state(), State::kEnded);
  EXPECT_FALSE(drop_reason());
}

TEST_F(OmniboxLatencyTrackerTest, WindowNotActivatedByShowDropsJourney) {
  // Arrange
  ShowStartupWindow();

  // Act: `Show()` returns without activating the window, e.g. because it was
  // shown minimized, so its focus restore hasn't run.
  OmniboxLatencyTracker::OnWindowShown(&window_);

  // Assert: on Windows and ChromeOS, where `Show()` normally activates the
  // window, the journey is dropped. On macOS and Linux, it keeps waiting for
  // the activation.
  if (kShowActivatesWindow) {
    EXPECT_EQ(state(), State::kDropped);
    EXPECT_STREQ(drop_reason(), "not_activated_by_show");
  } else {
    EXPECT_EQ(state(), State::kAwaitingAutoFocus);
  }
}

TEST_F(OmniboxLatencyTrackerTest, FocusHeldDuringShowKeepsJourney) {
  // Arrange: `Show()` activates the window, and its focus restore focuses
  // the Views omnibox, which holds the focus for the Full WebUI omnibox.
  ShowStartupWindow();
  OmniboxLatencyTracker::OnFocusHeldForFullWebUI(&window_, ntp_.get());
  OmniboxLatencyTracker::OnFocusRestoreEnded(&window_);

  // Act: `Show()` returns.
  OmniboxLatencyTracker::OnWindowShown(&window_);

  // Assert: the journey still waits for the handoff, on every platform.
  EXPECT_EQ(state(), State::kAwaitingFullWebUIHandoff);
}

TEST_F(OmniboxLatencyTrackerTest, FocusTooLongAfterShowDropsJourney) {
  // Arrange: `Show()` returns without activating the window, which the user
  // only brings forward later.
  ShowStartupWindow();
  OmniboxLatencyTracker::OnWindowShown(&window_);
  Wait(OmniboxLatencyTracker::kMaxShowToActivationDelay +
       base::Milliseconds(1));

  // Act: the window's first activation focuses the omnibox for its NTP.
  const std::optional<EndingJourney> journey =
      FocusOmnibox(ntp_.get(), Ui::kViews);

  // Assert: on macOS and Linux, the sample would include the wait. On Windows
  // and ChromeOS, the show already dropped the journey.
  EXPECT_FALSE(journey);
  EXPECT_EQ(state(), State::kDropped);
  EXPECT_STREQ(drop_reason(), kShowActivatesWindow ? "not_activated_by_show"
                                                   : "activated_late");
}

TEST_F(OmniboxLatencyTrackerTest, FocusHeldTooLongAfterShowDropsJourney) {
  // Arrange: `Show()` returns without activating the window, which the user
  // only brings forward later.
  ShowStartupWindow();
  OmniboxLatencyTracker::OnWindowShown(&window_);
  Wait(OmniboxLatencyTracker::kMaxShowToActivationDelay +
       base::Milliseconds(1));

  // Act: the window's first activation focuses the Views omnibox, which holds
  // the focus for the Full WebUI omnibox.
  OmniboxLatencyTracker::OnFocusHeldForFullWebUI(&window_, ntp_.get());

  // Assert
  EXPECT_EQ(state(), State::kDropped);
  EXPECT_STREQ(drop_reason(), kShowActivatesWindow ? "not_activated_by_show"
                                                   : "activated_late");
}

TEST_F(OmniboxLatencyTrackerTest, ReshowKeepsFirstShowTime) {
  // Arrange: `Show()` returns without activating the window, which is hidden
  // and shown again before its first activation.
  ShowStartupWindow();
  OmniboxLatencyTracker::OnWindowShown(&window_);
  Wait(OmniboxLatencyTracker::kMaxShowToActivationDelay / 2);
  OmniboxLatencyTracker::OnWindowWillShow(&window_, /*show_inactive=*/false);
  OmniboxLatencyTracker::OnWindowShown(&window_);
  Wait(OmniboxLatencyTracker::kMaxShowToActivationDelay / 2 +
       base::Milliseconds(1));

  // Act: the window's first activation focuses the omnibox for its NTP.
  const std::optional<EndingJourney> journey =
      FocusOmnibox(ntp_.get(), Ui::kViews);

  // Assert: the delay counts from the first show, so on macOS and Linux the
  // activation came too late. On Windows and ChromeOS, the first show already
  // dropped the journey.
  EXPECT_FALSE(journey);
  EXPECT_EQ(state(), State::kDropped);
  EXPECT_STREQ(drop_reason(), kShowActivatesWindow ? "not_activated_by_show"
                                                   : "activated_late");
}

TEST_F(OmniboxLatencyTrackerTest, FocusWithinShowToActivationDelayEndsJourney) {
  // Arrange: `Show()` returns without activating the window.
  ShowStartupWindow();
  OmniboxLatencyTracker::OnWindowShown(&window_);
  Wait(OmniboxLatencyTracker::kMaxShowToActivationDelay);

  // Act: the window's first activation comes just in time.
  const std::optional<EndingJourney> journey =
      FocusOmnibox(ntp_.get(), Ui::kViews);

  // Assert: on macOS and Linux, the journey ends. On Windows and ChromeOS, the
  // show already dropped it.
  EXPECT_EQ(journey.has_value(), !kShowActivatesWindow);
  EXPECT_EQ(state(), kShowActivatesWindow ? State::kDropped : State::kEnded);
}

TEST_F(OmniboxLatencyTrackerTest, NullShowTimeIsNeverLate) {
  // Arrange: the window starts showing, and the show takes long.
  ShowStartupWindow();
  Wait(OmniboxLatencyTracker::kMaxShowToActivationDelay + base::Seconds(1));

  // Act: the window's activation inside `Show()` focuses the omnibox for its
  // NTP before `Show()` returns.
  const std::optional<EndingJourney> journey =
      FocusOmnibox(ntp_.get(), Ui::kViews);
  OmniboxLatencyTracker::OnWindowShown(&window_);

  // Assert
  EXPECT_TRUE(journey);
  EXPECT_EQ(state(), State::kEnded);
}

TEST_F(OmniboxLatencyTrackerTest, HandoffLongAfterShowEndsJourney) {
  // Arrange: the window's first activation comes in time, and its focus
  // restore focuses the Views omnibox for the Full WebUI omnibox.
  ShowStartupWindow();
  OmniboxLatencyTracker::OnWindowShown(&window_);
  OmniboxLatencyTracker::OnFocusHeldForFullWebUI(&window_, ntp_.get());
  Wait(OmniboxLatencyTracker::kMaxShowToActivationDelay + base::Seconds(10));

  // Act: the Full WebUI omnibox is ready much later, and the handoff shows it
  // focused.
  const std::optional<EndingJourney> journey =
      OmniboxLatencyTracker::OnOmniboxFocused(&window_, Ui::kFullWebUI,
                                              ntp_.get());

  // Assert: only the first focus can come late. On Windows and ChromeOS, the
  // show already dropped the journey.
  EXPECT_EQ(journey.has_value(), !kShowActivatesWindow);
  EXPECT_EQ(state(), kShowActivatesWindow ? State::kDropped : State::kEnded);
}

TEST_F(OmniboxLatencyTrackerTest, RestartJourneyForTestingForgetsShowTime) {
  // Arrange: `Show()` returned without activating the window long ago.
  ShowStartupWindow();
  OmniboxLatencyTracker::OnWindowShown(&window_);
  Wait(OmniboxLatencyTracker::kMaxShowToActivationDelay +
       base::Milliseconds(1));

  // Act: a test restarts the journey, and the omnibox is focused for the NTP.
  tracker().RestartJourneyForTesting(base::TimeTicks::Now());
  const std::optional<EndingJourney> journey =
      FocusOmnibox(ntp_.get(), Ui::kViews);

  // Assert: the old show doesn't make the restarted journey's focus late.
  EXPECT_TRUE(journey);
  EXPECT_EQ(state(), State::kEnded);
}

#if defined(TEST_TRACE_PROCESSOR_ENABLED)
TEST(OmniboxLatencyTrackerTraceTest, TransitionsTraceStatesAndDropReason) {
  // Arrange: an unshown startup window.
  content::BrowserTaskEnvironment task_environment;
  base::test::TracingEnvironment tracing_environment;
  base::test::TestTraceProcessor trace_processor;
  OmniboxLatencyTracker::ResetStartupWindowForTesting();
  startup_metric_utils::GetBrowser().ResetSessionForTesting();
  testing::NiceMock<MockBrowserWindowInterface> window;
  OmniboxLatencyTracker tracker(window);
  tracker.SetApplicationStartForTesting(base::TimeTicks::Now());
  trace_processor.StartTrace("omnibox");

  // Act: the window is shown, and its first focus restore doesn't focus the
  // omnibox.
  OmniboxLatencyTracker::OnWindowWillShow(&window, /*show_inactive=*/false);
  OmniboxLatencyTracker::OnFocusRestoreEnded(&window);

  // Assert
  const absl::Status status = trace_processor.StopAndParseTrace();
  ASSERT_TRUE(status.ok()) << status.message();
  const auto result = trace_processor.RunQuery(R"(
    SELECT EXTRACT_ARG(arg_set_id, 'debug.from') AS from_state,
           EXTRACT_ARG(arg_set_id, 'debug.to') AS to_state,
           EXTRACT_ARG(arg_set_id, 'debug.reason') AS reason
    FROM slice
    WHERE slice.name = 'OmniboxLatencyTracker::Transition'
    ORDER BY slice.ts, slice.id
  )");
  ASSERT_TRUE(result.has_value()) << result.error();
  EXPECT_THAT(result.value(),
              testing::ElementsAre(
                  std::vector<std::string>{"from_state", "to_state", "reason"},
                  std::vector<std::string>{"NotShown", "AwaitingAutoFocus", ""},
                  std::vector<std::string>{"AwaitingAutoFocus", "Dropped",
                                           "not_auto_focused"}));
  OmniboxLatencyTracker::ResetStartupWindowForTesting();
}
#endif  // defined(TEST_TRACE_PROCESSOR_ENABLED)

}  // namespace
