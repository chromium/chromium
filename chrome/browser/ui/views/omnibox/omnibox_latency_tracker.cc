// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_latency_tracker.h"

#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/notreached.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/startup_metric_utils/browser/startup_metric_utils.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"

namespace {

using State = OmniboxLatencyTracker::State;
using Ui = OmniboxLatencyTracker::Ui;

bool g_startup_window_claimed = false;
// `kMaxShowToActivationDelay`, unless a test overrides it.
base::TimeDelta g_max_show_to_activation_delay =
    OmniboxLatencyTracker::kMaxShowToActivationDelay;

// Returns true the first time it's called in this process. Called for the
// first show of every browser window, so that only the first window shown is
// the startup window.
bool ClaimStartupWindow() {
  return !std::exchange(g_startup_window_claimed, true);
}

// Whether other UI, e.g. the profile picker or a message box, interrupted the
// startup. The other startup metrics aren't recorded then either.
bool WasStartupInterrupted() {
  return !startup_metric_utils::GetBrowser().ShouldLogStartupHistogram();
}

// Whether `contents` is an NTP, whose omnibox Chrome focuses when it's shown so
// that the user can type.
bool IsNtp(content::WebContents* contents) {
  content::WebContentsDelegate* delegate = contents->GetDelegate();
  return delegate && delegate->ShouldFocusLocationBarByDefault(contents);
}

// The `StartupToReady` histogram name for journeys that end in `ui`.
const char* GetHistogramName(Ui ui) {
  switch (ui) {
    case Ui::kViews:
      return "Omnibox.Latency.StartupToReady.Views";
    case Ui::kFullWebUI:
      return "Omnibox.Latency.StartupToReady.FullWebUI";
  }
  NOTREACHED();
}

// The state names in traces.
const char* GetStateName(State state) {
  switch (state) {
    case State::kNotShown:
      return "NotShown";
    case State::kNotMeasured:
      return "NotMeasured";
    case State::kAwaitingAutoFocus:
      return "AwaitingAutoFocus";
    case State::kAwaitingFullWebUIHandoff:
      return "AwaitingFullWebUIHandoff";
    case State::kEnded:
      return "Ended";
    case State::kDropped:
      return "Dropped";
  }
  NOTREACHED();
}

// Whether `from` -> `to` is one of the transitions in the header.
bool IsTransition(State from, State to) {
  switch (from) {
    case State::kNotShown:
      return to == State::kNotMeasured || to == State::kAwaitingAutoFocus;
    case State::kAwaitingAutoFocus:
      return to == State::kAwaitingFullWebUIHandoff || to == State::kEnded ||
             to == State::kDropped;
    case State::kAwaitingFullWebUIHandoff:
      return to == State::kEnded || to == State::kDropped;
    case State::kNotMeasured:
    case State::kEnded:
    case State::kDropped:
      return false;
  }
  NOTREACHED();
}

}  // namespace

DEFINE_USER_DATA(OmniboxLatencyTracker);

OmniboxLatencyTracker::OmniboxLatencyTracker(BrowserWindowInterface& browser)
    : scoped_data_holder_(browser.GetUnownedUserDataHost(), *this),
      browser_(browser) {}

OmniboxLatencyTracker::~OmniboxLatencyTracker() = default;

// static
OmniboxLatencyTracker* OmniboxLatencyTracker::From(
    BrowserWindowInterface* browser) {
  return browser ? Get(browser->GetUnownedUserDataHost()) : nullptr;
}

// static
void OmniboxLatencyTracker::OnWindowWillShow(BrowserWindowInterface* browser,
                                             bool show_inactive) {
  if (OmniboxLatencyTracker* tracker = From(browser)) {
    tracker->OnWindowWillShow(show_inactive);
  } else {
    // A window without a tracker, e.g. a popup window, can be the startup
    // window too. No window measures StartupToReady then.
    ClaimStartupWindow();
  }
}

// static
void OmniboxLatencyTracker::OnWindowShown(BrowserWindowInterface* browser) {
  if (OmniboxLatencyTracker* tracker = From(browser)) {
    tracker->OnWindowShown();
  }
}

// static
void OmniboxLatencyTracker::OnFocusRestoreEnded(
    BrowserWindowInterface* browser) {
  if (OmniboxLatencyTracker* tracker = From(browser)) {
    tracker->OnFocusRestoreEnded();
  }
}

// static
void OmniboxLatencyTracker::OnFocusHeldForFullWebUI(
    BrowserWindowInterface* browser,
    content::WebContents* contents) {
  if (OmniboxLatencyTracker* tracker = From(browser)) {
    tracker->OnFocusHeldForFullWebUI(contents);
  }
}

// static
void OmniboxLatencyTracker::OnHeldFocusLost(BrowserWindowInterface* browser) {
  if (OmniboxLatencyTracker* tracker = From(browser)) {
    tracker->OnHeldFocusLost();
  }
}

// static
void OmniboxLatencyTracker::OnFullWebUIOmniboxReady(
    BrowserWindowInterface* browser) {
  if (OmniboxLatencyTracker* tracker = From(browser)) {
    tracker->OnFullWebUIOmniboxReady();
  }
}

// static
std::optional<OmniboxLatencyTracker::EndingJourney>
OmniboxLatencyTracker::OnOmniboxFocused(BrowserWindowInterface* browser,
                                        Ui ui,
                                        content::WebContents* contents) {
  OmniboxLatencyTracker* tracker = From(browser);
  return tracker ? tracker->OnOmniboxFocused(ui, contents) : std::nullopt;
}

void OmniboxLatencyTracker::SetApplicationStartForTesting(
    base::TimeTicks application_start) {
  application_start_for_testing_ = application_start;
}

void OmniboxLatencyTracker::RestartJourneyForTesting(
    base::TimeTicks start_time) {
  state_ = State::kAwaitingAutoFocus;
  start_time_ = start_time;
  shown_time_ = base::TimeTicks();
  last_drop_reason_for_testing_ = nullptr;
}

// static
void OmniboxLatencyTracker::ResetStartupWindowForTesting() {
  g_startup_window_claimed = false;
}

// static
base::AutoReset<base::TimeDelta>
OmniboxLatencyTracker::SetMaxShowToActivationDelayForTesting(
    base::TimeDelta delay) {
  return base::AutoReset<base::TimeDelta>(&g_max_show_to_activation_delay,
                                          delay);
}

void OmniboxLatencyTracker::OnWindowWillShow(bool show_inactive) {
  // Only the window's first show counts.
  if (state_ != State::kNotShown) {
    return;
  }
  // The first browser window shown in this process is the startup window. A
  // window shown inactive claims it too, but its omnibox isn't focused at
  // startup, so no window measures StartupToReady then.
  if (!ClaimStartupWindow() || show_inactive) {
    TransitionTo(State::kNotMeasured);
    return;
  }
  // Like the other startup metrics, skip startups without a start time, or
  // that other UI, e.g. the profile picker, interrupted.
  const base::TimeTicks application_start = GetApplicationStart();
  if (application_start.is_null() || WasStartupInterrupted()) {
    TransitionTo(State::kNotMeasured);
    return;
  }
  start_time_ = application_start;
  TransitionTo(State::kAwaitingAutoFocus);
}

void OmniboxLatencyTracker::OnWindowShown() {
  if (state_ != State::kAwaitingAutoFocus) {
    return;
  }
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
  // `Show()` normally activates the window synchronously, and the focus restore
  // of that activation moves the journey on before `Show()` returns. So the
  // window wasn't activated, e.g. because it was shown minimized, and the
  // sample would measure how long the user took to bring it forward.
  TransitionTo(State::kDropped, "not_activated_by_show");
#else
  // The window is activated after `Show()`. Note when `Show()` first returned,
  // so that a first activation that comes too late drops the journey, even if
  // the window is hidden and shown again before then.
  if (shown_time_.is_null()) {
    shown_time_ = base::TimeTicks::Now();
  }
#endif
}

void OmniboxLatencyTracker::OnFocusRestoreEnded() {
  // The window's first focus restore didn't focus the omnibox for an NTP, so
  // any later focus would be the user's, possibly minutes later. Ignored before
  // the show, since a tab switch in an inactive window can set up a focus
  // restore before the window is shown.
  if (state_ == State::kAwaitingAutoFocus) {
    TransitionTo(State::kDropped, "not_auto_focused");
  }
}

void OmniboxLatencyTracker::OnFocusHeldForFullWebUI(
    content::WebContents* contents) {
  // Once the Views omnibox holds the focus, the journey ends at the handoff.
  if (CheckFocus(contents) && state_ == State::kAwaitingAutoFocus) {
    TransitionTo(State::kAwaitingFullWebUIHandoff);
  }
}

void OmniboxLatencyTracker::OnHeldFocusLost() {
  // The startup's focus is gone before the Full WebUI omnibox could show it,
  // so a later focus would be the user's. The Views omnibox drops its journey
  // the same way when it's blurred before its frame.
  if (state_ == State::kAwaitingFullWebUIHandoff) {
    TransitionTo(State::kDropped, "held_focus_lost");
  }
}

void OmniboxLatencyTracker::OnFullWebUIOmniboxReady() {
  // This comes after any handoff, so a handoff that showed the Full WebUI
  // omnibox focused already ended the journey. Nothing from the startup can
  // end it anymore, and waiting longer would end it on the user's next focus.
  // Before the window's first activation, the journey keeps waiting: the focus
  // restore will focus the ready Full WebUI omnibox directly.
  if (state_ == State::kAwaitingFullWebUIHandoff) {
    TransitionTo(State::kDropped, "no_focus_handoff");
  }
}

std::optional<OmniboxLatencyTracker::EndingJourney>
OmniboxLatencyTracker::OnOmniboxFocused(Ui ui, content::WebContents* contents) {
  // While the Views omnibox holds the focus for the Full WebUI omnibox, only
  // the handoff ends the journey.
  if (state_ == State::kAwaitingFullWebUIHandoff && ui != Ui::kFullWebUI) {
    return std::nullopt;
  }
  if (!CheckFocus(contents)) {
    return std::nullopt;
  }
  // The other startup metrics check this when they record too, since other UI,
  // e.g. a message box, can interrupt the startup after the window is shown.
  if (WasStartupInterrupted()) {
    TransitionTo(State::kDropped, "startup_interrupted");
    return std::nullopt;
  }
  TransitionTo(State::kEnded);
  return EndingJourney{.histogram_name = GetHistogramName(ui),
                       .start_time = start_time_};
}

bool OmniboxLatencyTracker::CheckFocus(content::WebContents* contents) {
  if (state_ != State::kAwaitingAutoFocus &&
      state_ != State::kAwaitingFullWebUIHandoff) {
    return false;
  }
  // The omnibox UI can still show the previous tab's state during a tab
  // switch, e.g. if the focus is restored before the UI sees the new tab.
  if (!IsActiveTab(contents)) {
    return false;
  }
  // StartupToReady only covers startups to the NTP.
  if (!IsNtp(contents)) {
    TransitionTo(State::kDropped, "not_ntp");
    return false;
  }
  // Only the first focus can come late: once the Views omnibox holds it, the
  // handoff comes when the Full WebUI omnibox is ready.
  if (state_ == State::kAwaitingAutoFocus && IsActivatedLate()) {
    TransitionTo(State::kDropped, "activated_late");
    return false;
  }
  return true;
}

bool OmniboxLatencyTracker::IsActiveTab(const content::WebContents* contents) {
  const tabs::TabInterface* const tab = browser_->GetActiveTabInterface();
  return contents && tab && tab->GetContents() == contents;
}

bool OmniboxLatencyTracker::IsActivatedLate() const {
  // `shown_time_` is null if `Show()` activated the window, e.g. on Windows.
  return !shown_time_.is_null() &&
         base::TimeTicks::Now() - shown_time_ > g_max_show_to_activation_delay;
}

base::TimeTicks OmniboxLatencyTracker::GetApplicationStart() const {
  if (application_start_for_testing_) {
    return *application_start_for_testing_;
  }
  // The start of the other startup metrics. It's null if there's none, e.g. on
  // ChromeOS for a window that the user opened.
  return startup_metric_utils::GetBrowser()
      .GetApplicationStartTicksForStartup();
}

void OmniboxLatencyTracker::TransitionTo(State state, const char* reason) {
  DCHECK(IsTransition(state_, state))
      << GetStateName(state_) << " -> " << GetStateName(state);
  DCHECK_EQ(state == State::kDropped, reason != nullptr);
  TRACE_EVENT_INSTANT("omnibox", "OmniboxLatencyTracker::Transition", "from",
                      GetStateName(state_), "to", GetStateName(state), "reason",
                      reason ? reason : "");
  state_ = state;
  if (state == State::kDropped) {
    last_drop_reason_for_testing_ = reason;
  }
}
