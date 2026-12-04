// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/read_anything/read_anything_omnibox_controller.h"

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/tick_clock.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_entry_point_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_enums.h"
#include "content/public/browser/page.h"
#include "content/public/browser/web_contents.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "ui/accessibility/accessibility_features.h"

namespace {

constinit base::TimeDelta g_debounce_delay =
    ReadAnythingOmniboxController::kDebounceDelay;

constinit const base::TickClock* g_tick_clock = nullptr;

base::TimeTicks NowTicks() {
  return g_tick_clock ? g_tick_clock->NowTicks() : base::TimeTicks::Now();
}

}  // namespace

ReadAnythingOmniboxController::ReadAnythingOmniboxController(
    tabs::TabInterface* tab)
    : tabs::ContentsObservingTabFeature(*tab),
      PageActionObserver(kActionSidePanelShowReadAnything),
      tab_(tab) {
  // This class should only be instantiated if the omnibox entrypoint is
  // enabled and the tab has the required window and page action features.
  CHECK(features::IsReadAnythingOmniboxChipEnabled());
  CHECK(tab_->GetBrowserWindowInterface());
  auto* page_action_controller = page_actions::PageActionController::From(tab_);
  CHECK(page_action_controller);

  read_anything::ReadAnythingEntryPointController::
      RegisterForSuggestReadingMode(
          tab_->GetBrowserWindowInterface()->GetProfile());

  RegisterAsPageActionObserver(*page_action_controller);
  tab_subscriptions_.push_back(tab_->RegisterWillDetach(
      base::BindRepeating(&ReadAnythingOmniboxController::TabWillDetach,
                          weak_factory_.GetWeakPtr())));
  tab_subscriptions_.push_back(tab_->RegisterDidActivate(
      base::BindRepeating(&ReadAnythingOmniboxController::OnTabForegrounded,
                          weak_factory_.GetWeakPtr())));
  tab_subscriptions_.push_back(tab_->RegisterWillDeactivate(
      base::BindRepeating(&ReadAnythingOmniboxController::OnTabBackgrounded,
                          weak_factory_.GetWeakPtr())));

  auto* read_anything_controller = ReadAnythingController::From(tab_);
  CHECK(read_anything_controller);
  read_anything_controller->AddObserver(this);
}

ReadAnythingOmniboxController::~ReadAnythingOmniboxController() = default;

void ReadAnythingOmniboxController::TabWillDetach(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  // Moving the tab to another window doesn't mean the entry point was ignored.
  if (reason != tabs::TabInterface::DetachReason::kDelete) {
    return;
  }

  // Check `was_last_checked_page_distillable_` and `was_shown_` instead of
  // `GetCurrentPageActionState().showing`, which is already false here because
  // the tab deactivates before detaching.
  //
  // Requiring `was_shown_` skips distillable pages where the action was
  // hidden (e.g., pinned to the toolbar or suppressed while typing).
  UpdateIgnored(was_last_checked_page_distillable_ && was_shown_ &&
                !was_triggered_);
}

void ReadAnythingOmniboxController::OnTabForegrounded(tabs::TabInterface* tab) {
  if (pending_show_on_foreground_) {
    pending_show_on_foreground_ = false;
    UpdateVisibility(true);
    return;
  }
  if (page_check_state_ == PageCheckState::kNotChecked) {
    DebounceCheckSuggestion();
  }
}

void ReadAnythingOmniboxController::OnTabBackgrounded(tabs::TabInterface* tab) {
  StopTimers();
}

void ReadAnythingOmniboxController::Activate(
    bool active,
    ReadAnythingOpenTrigger open_trigger,
    std::optional<base::TimeDelta> completed_session_duration) {
  if (active) {
    last_close_reason_.reset();
    pending_show_on_foreground_ = false;
    if (iph_response_timer_.IsRunning()) {
      iph_response_timer_.Stop();
      RecordOpenedAfterPromo();
    }

    if (features::IsReadAnythingOmniboxChipEnabled() &&
        open_trigger !=
            ReadAnythingOpenTrigger::kReadAnythingTogglePresentationButton &&
        GetCurrentPageActionState().showing) {
      // Ignore the toggle presentation button for this metric, since that can
      // only be used after RM is already open.
      base::UmaHistogramEnumeration(
          "Accessibility.ReadAnything.EntryPointAfterOmnibox", open_trigger);
    }
    // Hide the omnibox entrypoint now that RM is already showing.
    read_anything::ReadAnythingEntryPointController::UpdatePageActionVisibility(
        /*should_show_page_action=*/false, tab_);

    if (open_trigger == ReadAnythingOpenTrigger::kOmniboxChip) {
      was_triggered_ = true;
    }
    return;
  }

  // Reading Mode was hidden. If the user closed it, re-show the omnibox
  // entry point without the IPH.
  //
  // Restart the dwell time since the user just used Reading Mode.
  if (last_close_reason_ == ReadAnythingCloseReason::kClosedByUser &&
      !IsIrrelevant()) {
    ResetDwellTime();
    read_anything::ReadAnythingEntryPointController::UpdatePageActionVisibility(
        /*should_show_page_action=*/true, tab_);
  }
  last_close_reason_.reset();
}

void ReadAnythingOmniboxController::OnDestroyed() {
  LogUkm();
  StopTimers();
  auto* read_anything_controller = ReadAnythingController::From(tab_);
  CHECK(read_anything_controller);
  read_anything_controller->RemoveObserver(this);
}

void ReadAnythingOmniboxController::OnWillClose(
    ReadAnythingCloseReason reason) {
  last_close_reason_ = reason;
}

void ReadAnythingOmniboxController::OnDiscardContents(
    tabs::TabInterface* tab,
    content::WebContents* old_contents,
    content::WebContents* new_contents) {
  tabs::ContentsObservingTabFeature::OnDiscardContents(tab, old_contents,
                                                       new_contents);
  LogUkm();
  read_anything::ReadAnythingEntryPointController::UpdatePageActionVisibility(
      /*should_show_page_action=*/false, tab_);
  StopTimers();
  check_weak_factory_.InvalidateWeakPtrs();
  was_last_checked_page_distillable_ = false;
  page_check_state_ = PageCheckState::kNotChecked;
  pending_show_on_foreground_ = false;
  ResetDwellTime();
  last_close_reason_.reset();
}

void ReadAnythingOmniboxController::PrimaryPageChanged(content::Page& page) {
  // LogUkm() resets was_triggered_, so cache it for UpdateIgnored().
  const bool was_triggered = was_triggered_;
  LogUkm();
  // Reset the distillable indicator when the page changes.
  check_weak_factory_.InvalidateWeakPtrs();
  was_last_checked_page_distillable_ = false;
  page_check_state_ = PageCheckState::kNotChecked;
  pending_show_on_foreground_ = false;
  last_close_reason_.reset();

  // Hide the previous page's entry point before UpdateIgnored() can collapse
  // the chip, so page action metrics don't count it as shown on the new page.
  const bool was_showing = GetCurrentPageActionState().showing;
  read_anything::ReadAnythingEntryPointController::UpdatePageActionVisibility(
      /*should_show_page_action=*/false, tab_);
  // The entry point re-shows after RM is closed, but it wasn't ignored if it
  // was used on this page.
  UpdateIgnored(was_showing && !was_triggered);
  ResetDwellTime();
  if (IsIrrelevant()) {
    return;
  }

  StopTimers();
  DebounceCheckSuggestion();
}

void ReadAnythingOmniboxController::DidStopLoading() {
  if (check_suggestion_debouncer_.IsRunning()) {
    check_suggestion_debouncer_.Reset();
  }
}

void ReadAnythingOmniboxController::DebounceCheckSuggestion() {
  if (IsIrrelevant()) {
    return;
  }

  check_suggestion_debouncer_.Start(
      FROM_HERE, g_debounce_delay,
      base::BindOnce(
          &ReadAnythingOmniboxController::CheckIfShouldSuggestReadingMode,
          weak_factory_.GetWeakPtr()));
}

void ReadAnythingOmniboxController::CheckIfShouldSuggestReadingMode() {
  if (IsIrrelevant() || page_check_state_ != PageCheckState::kNotChecked) {
    return;
  }

  page_check_state_ = PageCheckState::kInFlight;
  read_anything::ReadAnythingEntryPointController::
      CheckIfShouldSuggestReadingMode(
          tab_->GetBrowserWindowInterface(),
          base::BindOnce(
              &ReadAnythingOmniboxController::OnShouldSuggestReadingModeResult,
              check_weak_factory_.GetWeakPtr()));
}

void ReadAnythingOmniboxController::OnShouldSuggestReadingModeResult(
    bool should_show) {
  // Cache the result of CheckIfShouldSuggestReadingMode since the omnibox
  // entry point is hidden when the tab is closed, but a closed tab should
  // count as "ignored".
  was_last_checked_page_distillable_ = should_show;
  page_check_state_ = PageCheckState::kChecked;
  if (tab_ && tab_->GetContents() &&
      tab_->GetContents()->GetPrimaryMainFrame()) {
    ukm_source_id_ =
        tab_->GetContents()->GetPrimaryMainFrame()->GetPageUkmSourceId();
  }
  if (IsIrrelevant()) {
    if (should_show && !tab_->IsActivated()) {
      pending_show_on_foreground_ = true;
    }
    return;
  }

  UpdateVisibility(should_show);
}

void ReadAnythingOmniboxController::UpdateVisibility(bool should_show) {
  // Don't show the entrypoint if the tab is no longer active.
  if (IsIrrelevant()) {
    return;
  }

  read_anything::ReadAnythingEntryPointController::UpdatePageActionVisibility(
      should_show, tab_,
      base::BindOnce(&ReadAnythingOmniboxController::OnShowPromoResult,
                     weak_factory_.GetWeakPtr()));
}

void ReadAnythingOmniboxController::OnPageActionIconShown(
    const page_actions::PageActionState& page_action) {
  was_shown_ = true;
  entry_point_shown_time_ = NowTicks();
}

void ReadAnythingOmniboxController::OnPageActionIconHidden(
    const page_actions::PageActionState& page_action) {
  PauseDwellTimer();
}

void ReadAnythingOmniboxController::UpdateIgnored(bool is_showing) {
  if (!is_showing) {
    return;
  }

  // Indicate that the omnibox entrypoint was ignored if it's still showing when
  // the page changes or tab closes, and it was showing for a non-trivial amount
  // of time. Without this time check, the omnibox would be snoozed if the user
  // is quickly clicking through links without reading them, so they aren't
  // truly ignoring the Reading mode entrypoint.
  base::TimeDelta time_shown = shown_duration_;
  if (!entry_point_shown_time_.is_null()) {
    time_shown += NowTicks() - entry_point_shown_time_;
  }
  if (time_shown.InMilliseconds() > kTimeOnPreviousPageBeforeIgnored) {
    read_anything::ReadAnythingEntryPointController::OnPageActionIgnored(
        tab_->GetBrowserWindowInterface());
  }
}

void ReadAnythingOmniboxController::OnShowPromoResult(
    user_education::FeaturePromoResult result) {
  if (result == user_education::FeaturePromoResult::Success()) {
    iph_response_timer_.Start(
        FROM_HERE, kIphResponseTimeout,
        base::BindOnce(&ReadAnythingOmniboxController::RecordOpenedAfterPromo,
                       base::Unretained(this)));
  }
}

void ReadAnythingOmniboxController::RecordOpenedAfterPromo() {
  base::UmaHistogramBoolean(
      "Accessibility.ReadAnything.OpenedAfterOmniboxIPH",
      read_anything::ReadAnythingEntryPointController::IsUIShowing(
          tab_->GetBrowserWindowInterface()));
}

void ReadAnythingOmniboxController::StopTimers() {
  if (iph_response_timer_.IsRunning()) {
    iph_response_timer_.Stop();
    // If the IPH response timer is running and is stopped early, record whether
    // the user opened RM after seeing the IPH.
    RecordOpenedAfterPromo();
  }
  if (check_suggestion_debouncer_.IsRunning()) {
    check_suggestion_debouncer_.Stop();
  }
}

void ReadAnythingOmniboxController::PauseDwellTimer() {
  if (!entry_point_shown_time_.is_null()) {
    shown_duration_ += NowTicks() - entry_point_shown_time_;
    entry_point_shown_time_ = base::TimeTicks();
  }
}

void ReadAnythingOmniboxController::ResetDwellTime() {
  shown_duration_ = base::TimeDelta();
  entry_point_shown_time_ = base::TimeTicks();
}

bool ReadAnythingOmniboxController::IsIrrelevant() {
  return !tab_->IsActivated() ||
         read_anything::ReadAnythingEntryPointController::IsUIShowing(
             tab_->GetBrowserWindowInterface());
}

void ReadAnythingOmniboxController::LogUkm() {
  if (ukm_source_id_ != ukm::kInvalidSourceId &&
      page_check_state_ == PageCheckState::kChecked) {
    ukm::builders::Accessibility_ReadAnything_OmniboxEntryPoint(ukm_source_id_)
        .SetShown(was_shown_)
        .SetTriggered(was_triggered_)
        .Record(ukm::UkmRecorder::Get());
  }
  ukm_source_id_ = ukm::kInvalidSourceId;
  was_triggered_ = false;
  was_shown_ = false;
}

base::AutoReset<base::TimeDelta>
ReadAnythingOmniboxController::SetDebounceDelayForTesting(
    base::TimeDelta delay) {
  CHECK_IS_TEST();
  CHECK(!delay.is_negative());
  return base::AutoReset<base::TimeDelta>(&g_debounce_delay, delay);
}

base::AutoReset<const base::TickClock*>
ReadAnythingOmniboxController::SetTickClockForTesting(
    const base::TickClock* tick_clock) {
  CHECK_IS_TEST();
  CHECK(tick_clock);
  return base::AutoReset<const base::TickClock*>(&g_tick_clock, tick_clock);
}

base::OneShotTimer&
ReadAnythingOmniboxController::GetDebounceTimerForTesting() {
  CHECK_IS_TEST();
  return check_suggestion_debouncer_;
}

base::OneShotTimer&
ReadAnythingOmniboxController::GetIphResponseTimerForTesting() {
  CHECK_IS_TEST();
  return iph_response_timer_;
}
