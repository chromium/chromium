// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_LATENCY_TRACKER_H_
#define CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_LATENCY_TRACKER_H_

#include <optional>

#include "base/auto_reset.h"
#include "base/memory/raw_ref.h"
#include "base/time/time.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserWindowInterface;

namespace content {
class WebContents;
}  // namespace content

// Measures Omnibox.Latency.StartupToReady.{Views,FullWebUI} for one normal
// browser window, found with `From()`. `BrowserWindowFeatures` creates one for
// each normal browser window with a `LocationBarView`. Popup and app windows
// have none.
//
// Only the first browser window shown in the process is measured: from the
// application start until its omnibox shows focus for an NTP, before that
// window's first focus restore is over or, with the Full WebUI omnibox, at the
// handoff once that's ready. The UI then records the journey with the next
// presented frame that shows the omnibox focused (the browser for Views, or
// the popup page for Full WebUI), and drops it if the omnibox is blurred or
// the window isn't shown before that frame.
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
//     -> kDropped                   not_activated_by_show, activated_late,
//                                   not_auto_focused, not_ntp,
//                                   startup_interrupted
//   kAwaitingFullWebUIHandoff
//     -> kEnded                     the handoff shows the Full WebUI omnibox
//                                   focused for the NTP
//     -> kDropped                   held_focus_lost, no_focus_handoff,
//                                   not_ntp, startup_interrupted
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

  // The state of the window's StartupToReady journey. See the list above.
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

  // On macOS and Linux, the window is activated after `Show()`, and Chrome
  // shows its first window before macOS can activate the app. So a first
  // activation more than this long after `Show()` is almost always the user
  // bringing the window forward, and the sample would measure that wait.
  static constexpr base::TimeDelta kMaxShowToActivationDelay = base::Seconds(3);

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
  // `BrowserView::Show()`, right after showing the window. On Windows and
  // ChromeOS, where `Show()` normally activates the window synchronously, drops
  // a journey whose window it didn't activate. On macOS and Linux, where the
  // window is activated later, notes when it was first shown.
  static void OnWindowShown(BrowserWindowInterface* browser);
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
  // The omnibox shows focus with its caret for `contents`. Returns the journey
  // that this ends, if any, for `ui` to record with the presentation time of
  // the next frame that shows it.
  static std::optional<EndingJourney> OnOmniboxFocused(
      BrowserWindowInterface* browser,
      Ui ui,
      content::WebContents* contents);

  State GetStateForTesting() const { return state_; }
  // Returns why the journey was dropped, e.g. "not_auto_focused", or null if it
  // wasn't.
  const char* GetLastDropReasonForTesting() const {
    return last_drop_reason_for_testing_;
  }
  // Overrides the application start, which unit tests don't have.
  void SetApplicationStartForTesting(base::TimeTicks application_start);
  // Puts the tracker back in `kAwaitingAutoFocus`, with a journey that started
  // at `start_time`, so that a test can measure again in a shown window. Unlike
  // the inputs, it sets the state directly, so it can also restart a journey
  // that already ended or was dropped.
  void RestartJourneyForTesting(base::TimeTicks start_time);
  static void ResetStartupWindowForTesting();
  // Overrides `kMaxShowToActivationDelay` until the returned object is
  // destroyed.
  [[nodiscard]] static base::AutoReset<base::TimeDelta>
  SetMaxShowToActivationDelayForTesting(base::TimeDelta delay);

 private:
  void OnWindowWillShow(bool show_inactive);
  void OnWindowShown();
  void OnFocusRestoreEnded();
  void OnFocusHeldForFullWebUI(content::WebContents* contents);
  void OnHeldFocusLost();
  void OnFullWebUIOmniboxReady();
  std::optional<EndingJourney> OnOmniboxFocused(Ui ui,
                                                content::WebContents* contents);

  // Checks a focus of the omnibox for `contents` while the journey waits for
  // one. Returns whether the focus can hold or end the journey. Drops the
  // journey if the focus shows that it can't be measured.
  bool CheckFocus(content::WebContents* contents);
  // Whether `contents` is the window's active tab.
  bool IsActiveTab(const content::WebContents* contents);
  // Whether the window's first activation came too long after its first show.
  bool IsActivatedLate() const;
  base::TimeTicks GetApplicationStart() const;

  // Moves to `state`, which must be one of the transitions above, and
  // traces it. `reason` says why the journey is dropped, and must be set if and
  // only if `state` is `kDropped`.
  void TransitionTo(State state, const char* reason = nullptr);

  ui::ScopedUnownedUserData<OmniboxLatencyTracker> scoped_data_holder_;
  const raw_ref<BrowserWindowInterface> browser_;

  State state_ = State::kNotShown;
  // The application start, which the journey starts at.
  base::TimeTicks start_time_;
  // When `Show()` first returned without activating the window. Null
  // otherwise, e.g. if `Show()` activated it.
  base::TimeTicks shown_time_;
  std::optional<base::TimeTicks> application_start_for_testing_;
  const char* last_drop_reason_for_testing_ = nullptr;
};

#endif  // CHROME_BROWSER_UI_VIEWS_OMNIBOX_OMNIBOX_LATENCY_TRACKER_H_
