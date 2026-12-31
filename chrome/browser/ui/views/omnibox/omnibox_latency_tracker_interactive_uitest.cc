// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Tests how `OmniboxLatencyTracker` follows browser windows and records the
// omnibox's ActivationToReady latency metrics: the Views omnibox's, which the
// browser records, and the Full WebUI omnibox's, which the popup page records
// when it presents the frame showing its focused input state.

#include "chrome/browser/ui/views/omnibox/omnibox_latency_tracker.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/functional/function_ref.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/metrics/histogram_samples.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_view.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_base.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/metrics/content/subprocess_metrics_provider.h"
#include "components/viz/common/frame_timing_details.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/base/test/ui_controls.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/test/test_utils.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace {

using State = OmniboxLatencyTracker::State;

constexpr char kFullWebUIActivationToReady[] =
    "Omnibox.Latency.ActivationToReady.FullWebUI";
constexpr char kViewsActivationToReady[] =
    "Omnibox.Latency.ActivationToReady.Views";
constexpr char kFullWebUIActivationToReadyOutcome[] =
    "Omnibox.Latency.ActivationToReady.FullWebUI.Outcome";

LocationBarView* GetLocationBarView(BrowserWindowInterface* browser) {
  return BrowserView::GetBrowserViewForBrowser(browser)->GetLocationBarView();
}

// Clicks an empty area near the bottom-left corner of the active tab container
// to dismiss the omnibox popup and focus the page without hitting centered NTP
// UI (such as the NTP customization promo, which opens the Customize Chrome
// side panel and steals focus) or the bottom-right Customize Chrome button.
void ClickPageBackground(BrowserWindowInterface* browser) {
  views::View* tab_container =
      BrowserView::GetBrowserViewForBrowser(browser)->GetViewByID(
          VIEW_ID_TAB_CONTAINER);
  ASSERT_TRUE(tab_container);
  const gfx::Rect bounds = tab_container->GetLocalBounds();
  const gfx::Point center = bounds.CenterPoint();
  const gfx::Point target(std::min(bounds.x() + 20, center.x()),
                          std::max(bounds.bottom() - 20, center.y()));
  base::RunLoop loop;
  ui_test_utils::MoveMouseToCenterWithOffsetAndClick(
      tab_container, target - center, ui_controls::LEFT,
      ui_controls::DOWN | ui_controls::UP, loop.QuitClosure());
  loop.Run();
}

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

// Returns `browser`'s Full WebUI omnibox popup page, if it has one.
content::WebContents* GetPopupPage(BrowserWindowInterface* browser) {
  OmniboxPopupPresenterBase* presenter =
      GetLocationBarView(browser)->GetOmniboxPopupPresenterForTesting();
  OmniboxPopupWebUIBaseContent* webui_content =
      presenter ? presenter->GetWebUIContent() : nullptr;
  // Not `GetWebContents()`, which doesn't return the page once the closed
  // popup has detached it.
  return webui_content ? webui_content->GetWrappedWebContents() : nullptr;
}

// Describes the Full WebUI omnibox popup page's side of a latency journey, for
// failures: whether its document is visible and has focus, which element has
// the focus, and whether its `LatencyJourneyRecorder` sees the document focused
// and still has a pending journey, a ready frame and a focused tab.
std::string DescribePopupPage(BrowserWindowInterface* browser) {
  content::WebContents* page = GetPopupPage(browser);
  if (!page) {
    return "none";
  }
  const content::EvalJsResult result = content::EvalJs(page, R"(
        (() => {
          const findRecorder = root => {
            for (const element of root.querySelectorAll('*')) {
              const recorder = element.latencyJourneyRecorder_ ??
                  (element.shadowRoot && findRecorder(element.shadowRoot));
              if (recorder) {
                return recorder;
              }
            }
            return null;
          };
          const recorder = findRecorder(document);
          return JSON.stringify({
            visibilityState: document.visibilityState,
            hasFocus: document.hasFocus(),
            documentFocused: recorder ? recorder.documentFocused_ : null,
            activeElement: document.activeElement?.localName ?? null,
            pendingJourney: recorder ? recorder.pendingJourney_ !== null : null,
            observingFrame: recorder?.pendingJourney_
                ? recorder.readyFrame_ !== null &&
                    recorder.pendingJourney_.readyFrame ===
                        recorder.readyFrame_
                : null,
            readyFrame: recorder ? recorder.readyFrame_ !== null : null,
            focusedTabId: recorder?.focusedTabId_ ?? null,
          });
        })())");
  return result.is_ok() ? result.ExtractString() : result.ExtractError();
}

// Merges the child processes' histograms into this process's, since the
// popup page records its journeys' outcomes in its renderer.
void MergeChildHistograms() {
  content::FetchHistogramsFromChildProcesses();
  metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
}

// Waits until the journey of process-wide `histogram` recorded how it ended,
// in `<histogram>.Outcome`, and if it was recorded, until `histogram` has the
// sample, which the browser records. The page drops the journey e.g. if the
// compositor doesn't present its frame, which happens now and then on the bots
// for the first frames after the popup opens. Sets `*recorded`, if not null,
// to whether the journey was recorded. Logs `browser`'s latency state and its
// popup page's if neither happens.
void WaitForJourneyToEnd(const base::HistogramTester& histograms,
                         const std::string& histogram,
                         BrowserWindowInterface* browser,
                         bool* recorded = nullptr) {
  using Outcome = OmniboxLatencyTracker::JourneyOutcome;
  const std::string outcome_histogram = base::StrCat({histogram, ".Outcome"});
  // Page outcomes come from the popup page's renderer, so poll.
  const base::TimeTicks deadline =
      base::TimeTicks::Now() + TestTimeouts::action_max_timeout();
  while (true) {
    MergeChildHistograms();
    const bool ended =
        histograms.GetHistogramSamplesSinceCreation(outcome_histogram)
            ->TotalCount() > 0;
    const bool page_recorded =
        histograms.GetBucketCount(outcome_histogram,
                                  static_cast<int>(Outcome::kRecorded)) +
            histograms.GetBucketCount(
                outcome_histogram,
                static_cast<int>(Outcome::kRecordedWithReadyFrame)) >
        0;
    const bool has_sample =
        histograms.GetHistogramSamplesSinceCreation(histogram)->TotalCount() >
        0;
    if (ended && (!page_recorded || has_sample)) {
      if (recorded) {
        *recorded = page_recorded;
      }
      return;
    }
    ASSERT_LT(base::TimeTicks::Now(), deadline)
        << histogram << ": " << DescribeLatencyState(browser)
        << ", popup page: " << DescribePopupPage(browser);
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), base::Milliseconds(50));
    run_loop.Run();
  }
}

// Waits until process-wide `histogram` has a sample, logging `browser`'s
// latency state on failure.
void WaitForSample(const base::HistogramTester& histograms,
                   const std::string& histogram,
                   BrowserWindowInterface* browser) {
  ASSERT_TRUE(base::test::RunUntil([&] {
    return histograms.GetHistogramSamplesSinceCreation(histogram)
               ->TotalCount() > 0;
  })) << histogram
      << ": " << DescribeLatencyState(browser);
}

// Waits until a page gets direct user input, e.g. a click's mouse press.
class PageInputWaiter : public content::WebContentsObserver {
 public:
  explicit PageInputWaiter(content::WebContents* page)
      : content::WebContentsObserver(page) {}

  void Wait() {
    ASSERT_TRUE(base::test::RunUntil([&] { return got_input_; }));
  }

 private:
  // content::WebContentsObserver:
  void DidGetUserInteraction(const blink::WebInputEvent& event) override {
    got_input_ = true;
  }

  bool got_input_ = false;
};

// Notes whether `tracker`'s journey had started when a page was first shown.
// `tracker` must be non-null and outlive this observer.
class JourneyStartAtShowObserver : public content::WebContentsObserver {
 public:
  JourneyStartAtShowObserver(content::WebContents* page,
                             const OmniboxLatencyTracker* tracker)
      : content::WebContentsObserver(page), tracker_(CHECK_DEREF(tracker)) {}

  std::optional<bool> started_at_show() const { return started_at_show_; }

 private:
  // content::WebContentsObserver:
  void OnVisibilityChanged(content::Visibility visibility) override {
    if (visibility == content::Visibility::VISIBLE && !started_at_show_) {
      started_at_show_ = !tracker_->GetStartTimeForTesting().is_null();
    }
  }

  const raw_ref<const OmniboxLatencyTracker> tracker_;
  std::optional<bool> started_at_show_;
};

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

// The test harness's first window is the startup window, and opens an NTP.
// It's the only window, so that no other window can take the activation from
// it before its omnibox is ready.
class OmniboxLatencyTrackerFullWebUIStartupTest
    : public OmniboxLatencyTrackerFullWebUITestBase {
 public:
  OmniboxLatencyTrackerFullWebUIStartupTest() {
    // Open the startup page, an NTP, instead of about:blank.
    set_open_about_blank_on_browser_launch(false);
  }

 protected:
  // Created before the browser starts, so that it sees the startup's samples.
  base::HistogramTester histograms_;
};

// The startup window focuses the omnibox for its NTP and records
// ActivationToReady once, without recording again when another NTP focuses it.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerFullWebUIStartupTest,
                       StartupWindowRecordsActivationToReadyOnce) {
  // Arrange: the test harness opened the startup window with an NTP, and
  // activated it, which auto-focuses its omnibox. The popup page can drop
  // the journey if the compositor doesn't present its frame (see
  // `WaitForJourneyToEnd()`), and a startup can't be retried, so accept only
  // that drop here. A frame that's never presented fails the handoff tests
  // (`HandOffUntilRecorded()`) instead.
  bool recorded = false;
  ASSERT_NO_FATAL_FAILURE(WaitForJourneyToEnd(
      histograms_, kFullWebUIActivationToReady, browser(), &recorded));
  const int startup_samples = recorded ? 1 : 0;
  histograms_.ExpectTotalCount(kFullWebUIActivationToReady, startup_samples);
  if (!recorded) {
    using Outcome = OmniboxLatencyTracker::JourneyOutcome;
    EXPECT_EQ(histograms_.GetBucketCount(
                  kFullWebUIActivationToReadyOutcome,
                  static_cast<int>(Outcome::kFrameNotPresented)) +
                  histograms_.GetBucketCount(
                      kFullWebUIActivationToReadyOutcome,
                      static_cast<int>(Outcome::kNoFrameRequested)),
              1)
        << DescribeLatencyState(browser())
        << ", popup page: " << DescribePopupPage(browser());
  }

  // Act: close the popup and open a second NTP, which focuses and presents the
  // Full WebUI omnibox again.
  WaitForPopupHandlerReady(browser());
  PageInputWaiter click_reached_page(
      browser()->GetTabStripModel()->GetActiveWebContents());
  ClickPageBackground(browser());
  // Wait for the click's mouse press to reach the page before opening the
  // second NTP, so it can't focus the page and close the second NTP's popup.
  click_reached_page.Wait();
  LocationBarView* location_bar = GetLocationBarView(browser());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !location_bar->GetOmniboxPopupView()->IsOpen(); }));
  chrome::AddTabAt(browser(), GURL(), /*index=*/-1, /*foreground=*/true);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return location_bar->GetOmniboxPopupView()->IsOpen(); }));
  OmniboxPopupWebUIBaseContent* webui_content =
      location_bar->GetOmniboxPopupPresenterForTesting()->GetWebUIContent();
  ASSERT_TRUE(webui_content);
  content::WebContents* popup_web_contents = webui_content->GetWebContents();
  ASSERT_TRUE(popup_web_contents);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return popup_web_contents->GetVisibility() == content::Visibility::VISIBLE;
  }));
  // Damage the popup document and await `chrome.requestPresentationTime()`, the
  // same presentation hook `LatencyJourneyRecorder` awaits before reporting to
  // `MetricsReporter` (on macOS, the `WebContents` uses its own compositor
  // rather than `webui_content->GetWidget()->GetCompositor()`). The first
  // frames after the popup opens aren't always presented on the bots, so try
  // a few times, with a different damage each time. Bound the script at 10
  // seconds so a hang reports the page state and which wait it was on, rather
  // than timing out the test.
  ASSERT_EQ("bigint", content::EvalJs(popup_web_contents, R"(
      (() => {
        let stage = 'init';
        let timer;
        const work = (async () => {
          if (document.visibilityState !== 'visible') {
            stage = 'visibilitychange';
            await new Promise(resolve => document.addEventListener(
                'visibilitychange', resolve, {once: true}));
          }
          for (let attempt = 0; attempt < 5; ++attempt) {
            stage = 'requestAnimationFrame ' + attempt;
            await new Promise(r => requestAnimationFrame(r));
            await new Promise(r => requestAnimationFrame(r));
            await new Promise(r => setTimeout(r, 0));
            const box = document.createElement('div');
            box.style.cssText =
                'position:fixed;top:0;left:0;width:4px;height:4px;' +
                'z-index:2147483647;background:' +
                (attempt % 2 ? 'blue' : 'red');
            document.body.appendChild(box);
            stage = 'requestPresentationTime ' + attempt;
            const presented = await chrome.requestPresentationTime();
            box.remove();
            if (typeof presented === 'bigint') {
              return 'bigint';
            }
          }
          return 'not presented';
        })();
        const timeout = new Promise(resolve => {
          timer = setTimeout(() => resolve(JSON.stringify({
            visibilityState: document.visibilityState,
            hasFocus: document.hasFocus(),
            stage,
          })), 10000);
        });
        return Promise.race([work, timeout]).finally(() => clearTimeout(timer));
      })())"));
  ASSERT_TRUE(content::ExecJs(popup_web_contents,
                              "new Promise(r => setTimeout(r, 0))"));
  base::RunLoop().RunUntilIdle();

  // Assert: no other journey ended, and no sample beyond the startup's, if it
  // recorded one.
  MergeChildHistograms();
  histograms_.ExpectTotalCount(kFullWebUIActivationToReadyOutcome, 1);
  histograms_.ExpectTotalCount(kFullWebUIActivationToReady, startup_samples);
  histograms_.ExpectTotalCount(kViewsActivationToReady, 0);
  EXPECT_EQ(OmniboxLatencyTracker::From(browser())->GetStateForTesting(),
            State::kEnded);
}

// When the Full WebUI omnibox is already ready, focusing it starts the journey
// before opening the popup, so the journey covers opening the popup, as the
// held-focus path does.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerFullWebUIStartupTest,
                       ReadyFocusStartsJourneyBeforePopupShows) {
  // Arrange: the startup's journey ended, and a click into the page closed
  // the popup, which hides its page. Then a journey waits for its first focus.
  ASSERT_NO_FATAL_FAILURE(
      WaitForJourneyToEnd(histograms_, kFullWebUIActivationToReady, browser()));
  WaitForPopupHandlerReady(browser());
  LocationBarView* location_bar = GetLocationBarView(browser());
  PageInputWaiter click_reached_page(
      browser()->GetTabStripModel()->GetActiveWebContents());
  ClickPageBackground(browser());
  click_reached_page.Wait();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !location_bar->GetOmniboxPopupView()->IsOpen(); }));
  content::WebContents* page = GetPopupPage(browser());
  ASSERT_TRUE(page);
  ASSERT_NE(page->GetVisibility(), content::Visibility::VISIBLE);
  OmniboxLatencyTracker* tracker = OmniboxLatencyTracker::From(browser());
  ASSERT_TRUE(tracker);
  tracker->RestartJourneyForTesting(base::TimeTicks());
  JourneyStartAtShowObserver observer(page, tracker);

  // Act: the focus restore focuses the ready Full WebUI omnibox.
  location_bar->FocusLocation(/*is_user_initiated=*/false,
                              /*clear_focus_if_failed=*/false);

  // Assert: the journey had started when the popup showed its page.
  EXPECT_EQ(observer.started_at_show(), true);
  EXPECT_EQ(tracker->GetStateForTesting(), State::kEnded);
}

// When `OnTabChanged()` already opened and synced the Full WebUI popup for
// the startup NTP before the window's first focus restore, a non-`OnFocus()`
// state sync doesn't start or end the journey, and `OnFocus()` sends
// `SetFocus()` rather than `SetInputState()`, so the tracker drops the
// journey as `popup_already_open` without starting it.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerFullWebUIStartupTest,
                       PopupAlreadyOpenBeforeFocusRestoreDropsJourney) {
  // Arrange: settle startup, then let `OnTabChanged()` open and sync the
  // ready Full WebUI popup for the active NTP before restarting the journey.
  ASSERT_NO_FATAL_FAILURE(
      WaitForJourneyToEnd(histograms_, kFullWebUIActivationToReady, browser()));
  WaitForPopupHandlerReady(browser());
  LocationBarView* location_bar = GetLocationBarView(browser());
  content::WebContents* active_ntp =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(active_ntp);
  location_bar->Update(active_ntp);
  ASSERT_TRUE(location_bar->GetOmniboxPopupView()->IsOpen());
  OmniboxLatencyTracker* tracker = OmniboxLatencyTracker::From(browser());
  ASSERT_TRUE(tracker);
  tracker->RestartJourneyForTesting(base::TimeTicks());

  // Act: a non-`OnFocus()` state sync runs while the popup is already open and
  // focused, then the window's first focus restore focuses the already-open
  // Full WebUI omnibox and ends.
  location_bar->GetOmniboxPopupView()
      ->SyncNativeStateToWebUIPreservingMatches();
  EXPECT_EQ(tracker->GetStateForTesting(), State::kAwaitingAutoFocus);
  EXPECT_TRUE(tracker->GetStartTimeForTesting().is_null());
  location_bar->FocusLocation(/*is_user_initiated=*/false,
                              /*clear_focus_if_failed=*/false);
  OmniboxLatencyTracker::OnFocusRestoreEnded(browser());

  // Assert: dropped as `popup_already_open`, not `not_auto_focused`, and the
  // journey never started.
  EXPECT_EQ(tracker->GetStateForTesting(), State::kDropped);
  EXPECT_STREQ(tracker->GetLastDropReasonForTesting(), "popup_already_open");
  EXPECT_TRUE(tracker->GetStartTimeForTesting().is_null());
}

// Makes the startup window's Full WebUI omnibox not ready again, as before its
// page first became ready, to arrange the focus handoff to it.
class OmniboxLatencyTrackerFullWebUIHandoffTest
    : public OmniboxLatencyTrackerFullWebUIStartupTest {
 protected:
  // Once the startup's journey has ended, releases and destroys the omnibox
  // popup's page. Then restarts the journey, and focuses the Views omnibox for
  // the active tab as the window's focus restore does, so that the Views
  // omnibox holds the focus until the page is ready again. The journey then
  // waits for the handoff.
  void HoldFocusForHandoff() {
    // The startup's journey is over once its outcome is recorded, which
    // `WaitForJourneyToEnd()` merges into this process, so that a
    // `base::HistogramTester` created later only sees later outcomes.
    ASSERT_NO_FATAL_FAILURE(WaitForJourneyToEnd(
        histograms_, kFullWebUIActivationToReady, browser()));
    // Click the page, which closes the omnibox popup that the auto-focus
    // opened, since the popup's page can only be released while it's hidden.
    WaitForPopupHandlerReady(browser());
    PageInputWaiter click_reached_page(
        browser()->GetTabStripModel()->GetActiveWebContents());
    ClickPageBackground(browser());
    // The click's mouse press reaches the page once the browser has found its
    // target, and the page then takes the focus. Wait for that, so that it
    // can't blur the Views omnibox after it holds the focus below.
    click_reached_page.Wait();
    LocationBarView* location_bar = GetLocationBarView(browser());
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return !location_bar->GetOmniboxPopupView()->IsOpen(); }));
    OmniboxPopupPresenterBase* presenter =
        location_bar->GetOmniboxPopupPresenterForTesting();
    ASSERT_TRUE(presenter);
    presenter->Hide();
    ASSERT_TRUE(BringWindowToFront(browser()));
    ASSERT_TRUE(base::test::RunUntil([&] { return browser()->IsActive(); }));

    ASSERT_TRUE(presenter->ReleaseWebUIContents());
    ASSERT_FALSE(location_bar->IsFullWebUiOmniboxReady());

    OmniboxLatencyTracker* tracker = OmniboxLatencyTracker::From(browser());
    ASSERT_TRUE(tracker);
    tracker->RestartJourneyForTesting(base::TimeTicks::Now());
    location_bar->FocusLocation(/*is_user_initiated=*/false,
                                /*clear_focus_if_failed=*/false);
    OmniboxLatencyTracker::OnFocusRestoreEnded(browser());
    ASSERT_TRUE(location_bar->omnibox_view()->HasFocus());
    ASSERT_EQ(tracker->GetStateForTesting(), State::kAwaitingFullWebUIHandoff);
  }

  // Makes the Full WebUI omnibox ready again with a new page, after
  // `HoldFocusForHandoff()` destroyed the previous one.
  void LoadNewPopupPage() {
    ASSERT_TRUE(GetLocationBarView(browser())
                    ->GetOmniboxPopupPresenterForTesting()
                    ->GetOrCreateWebUIContent(
                        OmniboxPopupPresenterBase::CreationReason::kShow));
  }

  // Runs `hand_off` until the popup page records the journey that it hands to
  // the Full WebUI omnibox, at most twice, and checks the sample. `hand_off`
  // holds the focus for the handoff, then emplaces `histograms`, and then makes
  // the Full WebUI omnibox ready. If the popup page drops the journey, e.g.
  // because the compositor doesn't present the popup's frame (see
  // `WaitForJourneyToEnd()`), this hands off once more.
  void HandOffUntilRecorded(
      base::FunctionRef<void(std::optional<base::HistogramTester>&)> hand_off) {
    for (int attempt = 1; attempt <= 2; ++attempt) {
      SCOPED_TRACE(base::StrCat({"attempt ", base::NumberToString(attempt)}));
      if (attempt > 1) {
        // Revert what the last attempt typed, which keeps the popup
        // open when `HoldFocusForHandoff()` clicks the page, so that this
        // attempt starts as the first one did.
        GetLocationBarView(browser())->omnibox_view()->RevertAll();
      }
      std::optional<base::HistogramTester> histograms;
      hand_off(histograms);
      if (HasFatalFailure()) {
        return;
      }
      ASSERT_TRUE(histograms);
      bool recorded = false;
      ASSERT_NO_FATAL_FAILURE(WaitForJourneyToEnd(
          *histograms, kFullWebUIActivationToReady, browser(), &recorded));
      if (recorded) {
        histograms->ExpectTotalCount(kFullWebUIActivationToReady, 1);
        return;
      }
    }
    ADD_FAILURE() << "The popup page dropped the journey twice";
  }
};

// The Views omnibox holds the focus that the window's focus restore gave it
// until the Full WebUI omnibox is ready, which then ends the journey.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerFullWebUIHandoffTest,
                       HandoffToReadyFullWebUIEndsActivationToReady) {
  OmniboxLatencyTracker* tracker = OmniboxLatencyTracker::From(browser());
  HandOffUntilRecorded([&](std::optional<base::HistogramTester>& histograms) {
    // Arrange.
    ASSERT_NO_FATAL_FAILURE(HoldFocusForHandoff());
    histograms.emplace();

    // Act: load a new popup page so that it connects, hands focus off and opens
    // the popup.
    ASSERT_NO_FATAL_FAILURE(LoadNewPopupPage());
  });

  // Assert: `HandOffUntilRecorded()` checked the sample, and the Views omnibox
  // recorded none.
  histograms_.ExpectTotalCount(kViewsActivationToReady, 0);
  EXPECT_EQ(tracker->GetStateForTesting(), State::kEnded);
}

// The Views omnibox losing the focus that it holds for the Full WebUI omnibox,
// e.g. because the user clicks into the page, drops the journey right away,
// as a blur drops a Views journey before its frame.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerFullWebUIHandoffTest,
                       HeldFocusLostDropsJourney) {
  // Arrange.
  ASSERT_NO_FATAL_FAILURE(HoldFocusForHandoff());
  base::HistogramTester histograms;
  LocationBarView* location_bar = GetLocationBarView(browser());
  OmniboxLatencyTracker* tracker = OmniboxLatencyTracker::From(browser());

  // Act: the user clicks into the page.
  ClickPageBackground(browser());

  // Assert.
  ASSERT_FALSE(location_bar->omnibox_view()->HasFocus());
  EXPECT_EQ(tracker->GetStateForTesting(), State::kDropped);
  EXPECT_STREQ(tracker->GetLastDropReasonForTesting(), "held_focus_lost");
  histograms.ExpectUniqueSample(
      kFullWebUIActivationToReadyOutcome,
      OmniboxLatencyTracker::JourneyOutcome::kHeldFocusLost, 1);
}

// Typing into the Views omnibox while it holds the focus for the Full WebUI
// omnibox doesn't change when the Full WebUI omnibox is ready, so the handoff
// still ends the journey and records it.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerFullWebUIHandoffTest,
                       UserInputBeforeHandoffRecordsJourney) {
  OmniboxLatencyTracker* tracker = OmniboxLatencyTracker::From(browser());
  HandOffUntilRecorded([&](std::optional<base::HistogramTester>& histograms) {
    // Arrange.
    ASSERT_NO_FATAL_FAILURE(HoldFocusForHandoff());
    LocationBarView* location_bar = GetLocationBarView(browser());
    histograms.emplace();

    // Act: the user types into the Views omnibox, and then the Full WebUI
    // omnibox becomes ready. Insert the character as the input method does for
    // a typed key, rather than sending the window a key press, which doesn't
    // always reach the omnibox right after the startup's popup closes.
    location_bar->omnibox_view()->InsertChar(ui::KeyEvent::FromCharacter(
        u'a', ui::VKEY_A, ui::DomCode::US_A, ui::EF_NONE));
    ASSERT_TRUE(location_bar->GetOmniboxController()
                    ->edit_model()
                    ->user_input_in_progress());
    ASSERT_EQ(tracker->GetStateForTesting(), State::kAwaitingFullWebUIHandoff);
    ASSERT_NO_FATAL_FAILURE(LoadNewPopupPage());
  });

  // Assert: `HandOffUntilRecorded()` checked the sample.
  EXPECT_EQ(tracker->GetStateForTesting(), State::kEnded);
}

// Uses the Views omnibox (`webui_dropdown` selects the default WebUI dropdown
// vs. classic Views). The test harness's first window is the startup window,
// and opens an NTP.
class OmniboxLatencyTrackerViewsStartupTestBase : public InProcessBrowserTest {
 public:
  explicit OmniboxLatencyTrackerViewsStartupTestBase(bool webui_dropdown) {
    std::vector<base::test::FeatureRef> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features = {
        omnibox::internal::kWebUIOmniboxFullPopup,
        // Windows with the WebUI location bar, which replaces
        // `LocationBarView`, have no tracker.
        features::kWebUILocationBar,
        features::kWebUIToolbar,
        // Unused here. Creating its status icon after startup can hang the
        // browser on macOS.
        omnibox::kOmniboxEverywhere,
    };
    if (webui_dropdown) {
      enabled_features.push_back(omnibox::internal::kWebUIOmniboxPopup);
    } else {
      disabled_features.push_back(omnibox::internal::kWebUIOmniboxPopup);
    }
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
    // Open the startup page, an NTP, instead of about:blank.
    set_open_about_blank_on_browser_launch(false);
  }

 protected:
  // Clears the focus and opens another NTP in the startup window, which
  // focuses the Views omnibox again, then waits for the next presented frame,
  // which would record a second sample if that focus ended a journey.
  void FocusOmniboxForSecondNtp() {
    BrowserView* browser_view =
        BrowserView::GetBrowserViewForBrowser(browser());
    browser_view->GetFocusManager()->ClearFocus();
    chrome::AddTabAt(browser(), GURL(), /*index=*/-1, /*foreground=*/true);
    ASSERT_TRUE(GetLocationBarView(browser())->omnibox_view()->HasFocus());
    browser_view->SchedulePaint();
    ASSERT_TRUE(ui::WaitForNextFrameToBePresented(
        browser_view->GetWidget()->GetCompositor()));
  }

  // Created before the browser starts, so that it sees the startup's samples.
  base::HistogramTester histograms_;

 private:
  base::test::ScopedFeatureList feature_list_;
};

class OmniboxLatencyTrackerViewsStartupTest
    : public OmniboxLatencyTrackerViewsStartupTestBase {
 public:
  OmniboxLatencyTrackerViewsStartupTest()
      : OmniboxLatencyTrackerViewsStartupTestBase(/*webui_dropdown=*/true) {}
};

class OmniboxLatencyTrackerClassicViewsStartupTest
    : public OmniboxLatencyTrackerViewsStartupTestBase {
 public:
  OmniboxLatencyTrackerClassicViewsStartupTest()
      : OmniboxLatencyTrackerViewsStartupTestBase(/*webui_dropdown=*/false) {}
};

// The startup window focuses the Views omnibox for its NTP and records
// ActivationToReady once, without recording again when another NTP focuses it.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerViewsStartupTest,
                       StartupWindowRecordsActivationToReadyOnce) {
  // Arrange: the test harness opened the startup window with an NTP, and
  // activated it, which auto-focuses its omnibox.
  WaitForSample(histograms_, kViewsActivationToReady, browser());
  histograms_.ExpectTotalCount(kViewsActivationToReady, 1);

  // Act: clear focus and open a second NTP, which focuses and presents the
  // Views omnibox again.
  ASSERT_NO_FATAL_FAILURE(FocusOmniboxForSecondNtp());

  // Assert: still only the single startup sample.
  histograms_.ExpectTotalCount(kViewsActivationToReady, 1);
  histograms_.ExpectTotalCount(kFullWebUIActivationToReady, 0);
  EXPECT_EQ(OmniboxLatencyTracker::From(browser())->GetStateForTesting(),
            State::kEnded);
}

// Classic Views (`kWebUIOmniboxPopup` disabled) also records
// `Omnibox.Latency.ActivationToReady.Views` once on startup, without recording
// again when another NTP focuses the omnibox.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerClassicViewsStartupTest,
                       StartupWindowRecordsActivationToReadyOnce) {
  // Arrange: the test harness opened the startup window with an NTP, and
  // activated it, which auto-focuses its omnibox.
  WaitForSample(histograms_, kViewsActivationToReady, browser());
  histograms_.ExpectTotalCount(kViewsActivationToReady, 1);

  // Act: clear focus and open a second NTP, which focuses and presents the
  // Views omnibox again.
  ASSERT_NO_FATAL_FAILURE(FocusOmniboxForSecondNtp());

  // Assert: still only the single startup sample.
  histograms_.ExpectTotalCount(kViewsActivationToReady, 1);
  histograms_.ExpectTotalCount(kFullWebUIActivationToReady, 0);
  EXPECT_EQ(OmniboxLatencyTracker::From(browser())->GetStateForTesting(),
            State::kEnded);
}

// The journey is dropped if the omnibox is blurred before the frame that shows
// its focus is presented, as when the window is deactivated, minimized or
// hidden. The test clears the focus directly.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerViewsStartupTest,
                       BlurBeforeFramePresentedDropsJourney) {
  // Arrange: the startup's journey has ended, nothing is focused, and a new
  // journey with a start strictly before any in-flight frame is waiting.
  WaitForSample(histograms_, kViewsActivationToReady, browser());
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  OmniboxViewViews* omnibox_view =
      GetLocationBarView(browser())->omnibox_view();
  browser_view->GetFocusManager()->ClearFocus();
  OmniboxLatencyTracker* tracker = OmniboxLatencyTracker::From(browser());
  ASSERT_TRUE(tracker);
  tracker->RestartJourneyForTesting(base::TimeTicks::Now() - base::Seconds(1));
  base::HistogramTester histograms;

  // Act: the omnibox is focused for the NTP, which ends the journey and hands
  // it to `OmniboxViewViews`, and the omnibox is blurred before the next frame.
  omnibox_view->RequestFocus();
  ASSERT_TRUE(omnibox_view->HasFocus());
  ASSERT_EQ(tracker->GetStateForTesting(), State::kEnded);
  ASSERT_TRUE(omnibox_view->HasPendingLatencyJourneyForTesting());
  browser_view->GetFocusManager()->ClearFocus();
  EXPECT_FALSE(omnibox_view->HasPendingLatencyJourneyForTesting());

  // Assert: the next presented frame records nothing.
  base::test::TestFuture<const viz::FrameTimingDetails&> presented;
  browser_view->GetWidget()
      ->GetCompositor()
      ->RequestSuccessfulPresentationTimeForNextFrame(presented.GetCallback());
  browser_view->SchedulePaint();
  ASSERT_TRUE(presented.Wait());
  histograms.ExpectTotalCount(kViewsActivationToReady, 0);
}

// Opens windows after the test harness's startup window.
class OmniboxLatencyTrackerFullWebUITest
    : public OmniboxLatencyTrackerFullWebUITestBase {
 protected:
  // Clicks the test harness's page, which closes the omnibox popup that can
  // take the activation from its window, and activates the window, so that no
  // activation of it is still pending when the test shows another window.
  void SettleHarnessWindow() {
    WaitForPopupHandlerReady(browser());
    ClickPageBackground(browser());
    ASSERT_TRUE(base::test::RunUntil([&] {
      return !GetLocationBarView(browser())->GetOmniboxPopupView()->IsOpen();
    }));
    ASSERT_TRUE(BringWindowToFront(browser()));
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return browser()->GetWindow()->IsActive(); }));
  }

  // Creates a normal browser window that isn't shown yet, whose active tab
  // opens `url`. If it's the startup window, its journey starts at its
  // omnibox's first focus for an NTP, normally on its first activation.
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
      tracker->SetHasApplicationStartForTesting(true);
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

// ActivationToReady is only measured for the first browser window shown in
// the process.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerFullWebUITest,
                       LaterWindowIsNotMeasured) {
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

// Showing the first browser window makes it the startup window. Activating it
// with a non-NTP tab drops its journey once its focus restore ends without
// auto-focusing the omnibox.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerFullWebUITest,
                       StartupWindowActivatedWithNonNtpDropsJourney) {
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

  // Assert: once the activation's focus restore finishes, the startup
  // window's journey is dropped, since the focus restore didn't focus the
  // omnibox.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return startup_browser->GetWindow()->IsActive() &&
           tracker->GetStateForTesting() != State::kAwaitingAutoFocus;
  }));
  EXPECT_EQ(tracker->GetStateForTesting(), State::kDropped);
  EXPECT_STREQ(tracker->GetLastDropReasonForTesting(), "not_auto_focused");
}

// A window shown inactive can be the first window shown in the process too,
// but its omnibox isn't auto-focused, so no window measures ActivationToReady.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerFullWebUITest,
                       InactiveFirstWindowClaimsStartupWindow) {
  // Arrange: two windows that aren't shown yet, as if the test harness's window
  // weren't shown either. Give `later_browser` an NTP so that if
  // `ShowInactive()` failed to claim the startup window, `later_browser` would
  // be measured.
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
// claims the startup window without measuring it. Otherwise its journey would
// start at its first activation, which ChromeOS does briefly before minimizing
// it, and other platforms only once the user restores it.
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

// When a startup window is activated after `Show()`, its journey starts at its
// first activation, however long after its show that comes, and
// ShowToActivation records how long that took.
IN_PROC_BROWSER_TEST_F(OmniboxLatencyTrackerFullWebUITest,
                       StartupWindowActivatedAfterShowStartsJourney) {
  // Arrange: an unshown startup window with an NTP. It's created inactive, so
  // that `Show()` doesn't activate it on any platform. Its Full WebUI
  // omnibox's page is released, so that the Views omnibox takes the focus that
  // the activation restores, as before that page is ready. Then show it.
  ASSERT_NO_FATAL_FAILURE(SettleHarnessWindow());
  OmniboxLatencyTracker::ResetStartupWindowForTesting();
  base::HistogramTester histograms;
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

  // Assert: the activation's focus restore starts the journey, which the Views
  // omnibox holds for the Full WebUI omnibox, and records ShowToActivation.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return tracker->GetStateForTesting() != State::kAwaitingAutoFocus;
  })) << DescribeLatencyState(startup_browser);
  EXPECT_EQ(tracker->GetStateForTesting(), State::kAwaitingFullWebUIHandoff);
  EXPECT_FALSE(tracker->GetLastDropReasonForTesting());
  histograms.ExpectTotalCount("Omnibox.Latency.ShowToActivation", 1);
}

// A popup window (`TYPE_POPUP`) has no tracker, yet claims the startup window
// when it's the first window shown, so that no window is measured.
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
