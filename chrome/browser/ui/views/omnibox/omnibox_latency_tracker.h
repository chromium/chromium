// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_LATENCY_TRACKER_H_
#define CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_LATENCY_TRACKER_H_

#include <optional>

#include "base/memory/raw_ref.h"
#include "base/time/time.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserWindowInterface;

namespace content {
class WebContents;
}  // namespace content

// Measures Omnibox.Latency.ActivationToReady.{Views,FullWebUI} for one
// normal browser window, found with `From()`. `BrowserWindowFeatures` creates
// one for each normal browser window with a `LocationBarView`. Popup and app
// windows have none.
//
// Only the first browser window shown in the process is measured: from its
// omnibox's first focus for an NTP, which normally comes from the focus
// restore on the window's first activation, until the omnibox shows that
// focus, before that focus restore is over or, with the Full WebUI omnibox, at
// the handoff once that's ready. So time before the activation, e.g. while the
// window waits behind another app, isn't measured. The UI then records the
// journey with the next presented frame that shows the omnibox focused (with
// `RecordJourney()` for Views, or in the popup page for Full WebUI), and drops
// it if the omnibox is blurred or the window isn't shown before that frame.
//
// The journey is a state machine. Each change goes through one transition,
// which is traced with its drop reason, if any:
//
//   kNotShown
//     -> kAwaitingAutoFocus         the first browser window is shown active
//     -> kNotMeasured               a later window, shown inactive, no
//                                   application start, or the startup was
//                                   interrupted
//   kAwaitingAutoFocus
//     -> kEnded                     the omnibox shows focus for the NTP
//     -> kAwaitingFullWebUIHandoff  the Views omnibox holds the focus for the
//                                   Full WebUI omnibox
//     -> kDropped                   not_auto_focused, popup_already_open,
//                                   not_ntp, startup_interrupted
//   kAwaitingFullWebUIHandoff
//     -> kEnded                     the handoff shows the Full WebUI omnibox
//                                   focused for the NTP
//     -> kDropped                   held_focus_lost, no_focus_handoff (both
//                                   record an outcome), not_ntp,
//                                   startup_interrupted
//
// `kNotMeasured`, `kEnded` and `kDropped` are terminal.
class OmniboxLatencyTracker {
 public:
  DECLARE_USER_DATA(OmniboxLatencyTracker);

  // The UI presenting the omnibox.
  enum class Ui {
    kViews,
    kFullWebUI,
  };

  // The state of the window's ActivationToReady journey. See the list above.
  enum class State {
    // The window isn't shown yet.
    kNotShown,
    // Terminal: the window isn't the startup window, or it can't be measured.
    kNotMeasured,
    // Waiting for the omnibox to show focus for an NTP before the window's
    // first focus restore is over.
    kAwaitingAutoFocus,
    // The Views omnibox holds that focus until the Full WebUI omnibox is ready
    // and the handoff shows it focused.
    kAwaitingFullWebUIHandoff,
    // Terminal: the journey was handed to the UI, which records it with the
    // next presented frame unless the UI drops it.
    kEnded,
    // Terminal: the journey was dropped without a sample.
    kDropped,
  };

  // A journey that ends on the next presented frame that shows the omnibox:
  // the histogram that records its latency, and when it started.
  struct EndingJourney {
    // Points to a string literal, since it's read after `OnOmniboxFocused()`
    // returns.
    const char* histogram_name = nullptr;
    base::TimeTicks start_time;
  };

  // How a journey ended once it started: recorded, or why it was dropped.
  // Recorded in `<histogram_name>.Outcome`, as in
  // Omnibox.Latency.ActivationToReady.Views.Outcome. The UI records most
  // values, and the tracker records `kHeldFocusLost` and `kNoFocusHandoff` for
  // Full WebUI journeys that it drops while the Views omnibox holds the focus.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  // LINT.IfChange(OmniboxLatencyJourneyOutcome)
  enum class JourneyOutcome {
    kRecorded = 0,
    // The frame was presented before the journey started.
    kEndedBeforeStart = 1,
    // The omnibox was blurred before the frame, or the browser sent a state
    // with the Full WebUI omnibox blurred.
    kFocusWithdrawn = 2,
    // Only recorded by the Full WebUI omnibox's popup page.
    kFrameNotPresented = 3,
    kAnotherTab = 4,
    kReplacedByNewerJourney = 5,
    kUserInputStarted = 6,
    kKeywordModeEntered = 7,
    kPopupCleared = 8,
    // Views only: the window's compositor was hidden before the frame.
    kCompositorHidden = 9,
    // The omnibox had no compositor to wait on.
    kNoCompositor = 10,
    // The window wasn't shown, or was closed, when the frame was presented.
    kWindowNotShown = 11,
    // Only recorded by the Full WebUI omnibox's popup page: recorded with the
    // ready frame, the first frame that showed the input ready, since the
    // journey's own state drew no new frame.
    kRecordedWithReadyFrame = 12,
    // Full WebUI only, recorded by the tracker while the Views omnibox holds
    // the focus for the Full WebUI omnibox.
    kHeldFocusLost = 13,
    kNoFocusHandoff = 14,
    // Only recorded by the Full WebUI omnibox's popup page:
    // `chrome.requestPresentationTime()` resolved null right away, since the
    // task requested no frame.
    kNoFrameRequested = 15,
    kMaxValue = kNoFrameRequested,
  };
  // LINT.ThenChange(//chrome/browser/resources/omnibox_popup/full/latency_journey_recorder.ts:LatencyJourneyOutcome,
  // //tools/metrics/histograms/metadata/omnibox/enums.xml:OmniboxLatencyJourneyOutcome)

  explicit OmniboxLatencyTracker(BrowserWindowInterface& browser);
  OmniboxLatencyTracker(const OmniboxLatencyTracker&) = delete;
  OmniboxLatencyTracker& operator=(const OmniboxLatencyTracker&) = delete;
  ~OmniboxLatencyTracker();

  // Returns the tracker of `browser`, or null if it has none, e.g. for popup
  // and app windows.
  static OmniboxLatencyTracker* From(BrowserWindowInterface* browser);

  // The inputs. Each one takes the window and does nothing if the window has
  // no tracker, except that `OnWindowWillShow()` still claims the startup
  // window.

  // `BrowserView::Show()` or `ShowInactive()`, before showing the window,
  // since on Windows and ChromeOS `Show()` usually activates the window and
  // restores its focus synchronously.
  static void OnWindowWillShow(BrowserWindowInterface* browser,
                               bool show_inactive);
  // `BrowserView::Show()`, right after showing the window. If `Show()` didn't
  // activate the window, as on macOS and Linux, notes when it was first shown,
  // for Omnibox.Latency.ShowToActivation.
  static void OnWindowShown(BrowserWindowInterface* browser);
  // `BrowserView::OnWidgetActivationChanged()`, when the window is activated,
  // before restoring its focus. The first one after `OnWindowShown()` noted
  // the show records ShowToActivation.
  static void OnWindowActivated(BrowserWindowInterface* browser);
  // `BrowserView`, after a focus restore on activation.
  static void OnFocusRestoreEnded(BrowserWindowInterface* browser);
  // `OmniboxViewViews::OnFocus()`, in Full WebUI mode before the Full WebUI
  // omnibox is ready: the Views omnibox holds the focus for `contents` until
  // then.
  static void OnFocusHeldForFullWebUI(BrowserWindowInterface* browser,
                                      content::WebContents* contents);
  // `OmniboxViewViews::OnBlur()`: the Views omnibox lost the focus that it held
  // for the Full WebUI omnibox, other than by handing it off.
  static void OnHeldFocusLost(BrowserWindowInterface* browser);
  // `LocationBarView::OnFullWebUiOmniboxReady()`, after any handoff.
  static void OnFullWebUIOmniboxReady(BrowserWindowInterface* browser);
  // `OmniboxPopupViewFullWebUI::OnFocus()`, before it opens the popup: the Full
  // WebUI omnibox takes the focus for `contents`. Starts the journey if this is
  // the first focus for an NTP, so that it covers opening the popup, as the
  // journey of a focus that the Views omnibox holds does. The focused state
  // that `OnFocus()` then sends ends it with `OnOmniboxFocused()`.
  static void OnFullWebUIOmniboxFocusing(BrowserWindowInterface* browser,
                                         content::WebContents* contents);
  // `OmniboxPopupViewFullWebUI::OnFocus()`, when the popup was already open
  // and synced before this focus, so `OnFocus()` sends `SetFocus()` instead of
  // a focused state that can end the journey. Drops an awaiting journey for an
  // NTP as `popup_already_open`.
  static void OnFullWebUIOmniboxAlreadyOpen(BrowserWindowInterface* browser,
                                            content::WebContents* contents);
  // The omnibox shows focus with its caret for `contents`. Returns the journey
  // that this ends, if any, for `ui` to record with the presentation time of
  // the next frame that shows it.
  static std::optional<EndingJourney> OnOmniboxFocused(
      BrowserWindowInterface* browser,
      Ui ui,
      content::WebContents* contents);

  // Records `journey`, which ended at `end`, the way
  // `MetricsReporter::OnUmaReportLongTimeSpan()` records the Full WebUI
  // omnibox's journeys: with the same buckets, and with a trace slice named
  // after the histogram. Like it, drops spans with a null start or that end
  // before they start, but records the `kEndedBeforeStart` outcome for the
  // latter. Records the `kRecorded` outcome otherwise.
  // TODO(b/578627841): Share one implementation with `MetricsReporter`.
  static void RecordJourney(const EndingJourney& journey, base::TimeTicks end);

  // Records how `journey` ended, in `<histogram_name>.Outcome`.
  static void RecordJourneyOutcome(const EndingJourney& journey,
                                   JourneyOutcome outcome);

  State GetStateForTesting() const { return state_; }
  // Returns why the journey was dropped, e.g. "not_auto_focused", or null if it
  // wasn't.
  const char* GetLastDropReasonForTesting() const {
    return last_drop_reason_for_testing_;
  }
  // Returns when the journey started, or null if it hasn't.
  base::TimeTicks GetStartTimeForTesting() const { return start_time_; }
  // Overrides whether the process has an application start, which unit tests
  // don't have.
  void SetHasApplicationStartForTesting(bool has_application_start);
  // Puts the tracker back in `kAwaitingAutoFocus`, with a journey that started
  // at `start_time`, so that a test can measure again in a shown window. A null
  // `start_time` lets the next focus start it. Unlike the inputs, it sets the
  // state directly, so it can also restart a journey that already ended or was
  // dropped.
  void RestartJourneyForTesting(base::TimeTicks start_time);
  static void ResetStartupWindowForTesting();

 private:
  void OnWindowWillShow(bool show_inactive);
  void OnWindowShown();
  void OnWindowActivated();
  void OnFocusRestoreEnded();
  void OnFocusHeldForFullWebUI(content::WebContents* contents);
  void OnHeldFocusLost();
  void OnFullWebUIOmniboxReady();
  void OnFullWebUIOmniboxFocusing(content::WebContents* contents);
  void OnFullWebUIOmniboxAlreadyOpen(content::WebContents* contents);
  std::optional<EndingJourney> OnOmniboxFocused(Ui ui,
                                                content::WebContents* contents);

  // Accepts a focus of the omnibox for `contents` while the journey waits for
  // one, starting the journey (`start_time_`) if this is the first focus for
  // an NTP. Returns whether the focus can hold or end the journey. Drops the
  // journey if the focus shows that it can't be measured.
  bool AcceptFocus(content::WebContents* contents);
  // Whether `contents` is the window's active tab.
  bool IsActiveTab(const content::WebContents* contents);
  bool HasApplicationStart() const;

  // Drops the journey that the Views omnibox holds for the Full WebUI omnibox
  // with `reason`. It started at that focus, so `outcome` is recorded in
  // Omnibox.Latency.ActivationToReady.FullWebUI.Outcome.
  void DropHeldJourney(const char* reason, JourneyOutcome outcome);

  // Moves to `state`, which must be one of the transitions above, and
  // traces it. `reason` says why the journey is dropped, and must be set if and
  // only if `state` is `kDropped`.
  void TransitionTo(State state, const char* reason = nullptr);

  ui::ScopedUnownedUserData<OmniboxLatencyTracker> scoped_data_holder_;
  const raw_ref<BrowserWindowInterface> browser_;

  State state_ = State::kNotShown;
  // When the journey started: the omnibox's first focus for an NTP. Null
  // before then.
  base::TimeTicks start_time_;
  // When `Show()` first returned without activating the window, until the
  // next activation records ShowToActivation. Null otherwise, e.g. if
  // `Show()` activated it.
  base::TimeTicks shown_time_;
  std::optional<bool> has_application_start_for_testing_;
  const char* last_drop_reason_for_testing_ = nullptr;
};

#endif  // CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_LATENCY_TRACKER_H_
