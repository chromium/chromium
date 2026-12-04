// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_READ_ANYTHING_READ_ANYTHING_OMNIBOX_CONTROLLER_H_
#define CHROME_BROWSER_UI_READ_ANYTHING_READ_ANYTHING_OMNIBOX_CONTROLLER_H_

#include <optional>

#include "base/auto_reset.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/ui/page_action/page_action_observer.h"
#include "chrome/browser/ui/read_anything/read_anything_enums.h"
#include "chrome/browser/ui/read_anything/read_anything_lifecycle_observer.h"
#include "chrome/browser/ui/tabs/contents_observing_tab_feature.h"
#include "components/tabs/public/tab_interface.h"
#include "components/user_education/common/feature_promo/feature_promo_result.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

using read_anything::mojom::ReadAnythingOpenTrigger;

namespace base {
class TickClock;
}  // namespace base

// A per-tab class that handles the logic for showing or hiding the omnibox
// entry point for Reading mode.
class ReadAnythingOmniboxController : public tabs::ContentsObservingTabFeature,
                                      public page_actions::PageActionObserver,
                                      public ReadAnythingLifecycleObserver {
 public:
  // Delay before logging whether the user opened RM after seeing the IPH for
  // the omnibox entrypoint. If they don't open RM within this time, log that
  // they didn't open it, as it's unlikely the IPH convinced them to open RM.
  static constexpr base::TimeDelta kIphResponseTimeout = base::Seconds(20);

  // Delay before checking again if to suggest reading mode. Running the check
  // can be CPU-intensive, so don't overload it.
  static constexpr base::TimeDelta kDebounceDelay = base::Seconds(1);

  explicit ReadAnythingOmniboxController(tabs::TabInterface* tab);

  ReadAnythingOmniboxController(const ReadAnythingOmniboxController&) = delete;
  ReadAnythingOmniboxController& operator=(
      const ReadAnythingOmniboxController&) = delete;
  ~ReadAnythingOmniboxController() override;

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override;
  void DidStopLoading() override;

  // ReadAnythingLifecycleObserver:
  void Activate(
      bool active,
      ReadAnythingOpenTrigger open_trigger,
      std::optional<base::TimeDelta> completed_session_duration) override;
  void OnDestroyed() override;
  void OnWillClose(ReadAnythingCloseReason reason) override;

  void SetDwellTimeForTesting(base::TimeTicks test_time) {
    shown_duration_ = base::TimeDelta();
    entry_point_shown_time_ = test_time;
  }

  // Overrides the debounce delay before checking whether to suggest Reading
  // Mode for testing and restores the previous delay when the returned
  // `AutoReset` is destroyed.
  [[nodiscard]] static base::AutoReset<base::TimeDelta>
  SetDebounceDelayForTesting(base::TimeDelta delay);

  // Overrides the tick clock used to measure dwell time for testing and
  // restores the previous clock when the returned `AutoReset` is destroyed.
  [[nodiscard]] static base::AutoReset<const base::TickClock*>
  SetTickClockForTesting(const base::TickClock* tick_clock);

  // Returns the timer used to debounce suggestion checks for testing.
  base::OneShotTimer& GetDebounceTimerForTesting();

  // Returns the timer used to record whether Reading Mode was opened after the
  // omnibox IPH was shown for testing.
  base::OneShotTimer& GetIphResponseTimerForTesting();

  // tabs::ContentsObservingTabFeature:
  void OnDiscardContents(tabs::TabInterface* tab,
                         content::WebContents* old_contents,
                         content::WebContents* new_contents) override;

  // page_actions::PageActionObserver:
  void OnPageActionIconShown(
      const page_actions::PageActionState& page_action) override;
  void OnPageActionIconHidden(
      const page_actions::PageActionState& page_action) override;

 protected:
  // Runs a heuristic to check if the current tab's contents are a good
  // candidate for distillation in Reading mode. The result is returned in the
  // OnReadabilityResult call below, and is used to determine whether or not to
  // show the omnibox entrypoint for RM.
  virtual void CheckIfShouldSuggestReadingMode();

 private:
  enum class PageCheckState {
    kNotChecked,
    kInFlight,
    kChecked,
  };

  // The amount of time the omnibox entry point must be showing on the previous
  // page before it seems the user is ignoring it.
  static const int kTimeOnPreviousPageBeforeIgnored = 3000;

  void TabWillDetach(tabs::TabInterface* tab,
                     tabs::TabInterface::DetachReason reason);
  void OnTabBackgrounded(tabs::TabInterface* tab);
  void OnTabForegrounded(tabs::TabInterface* tab);

  // Runs CheckIfShouldSuggestReadingMode after a delay to debounce multiple
  // calls to it during page or tab load.
  void DebounceCheckSuggestion();

  // Called with the results of CheckIfShouldSuggestReadingMode.
  void OnShouldSuggestReadingModeResult(bool should_show);

  // Show or hide the omnibox entry point.
  void UpdateVisibility(bool should_show);

  // Checks if the omnibox entry point was ignored and informs the entry point
  // controller if it was.
  void UpdateIgnored(bool is_showing);

  // Called when the IPH for the omnibox entry is either shown or not shown.
  void OnShowPromoResult(user_education::FeaturePromoResult result);

  // Log whether the user opened RM after seeing the omnibox IPH.
  void RecordOpenedAfterPromo();

  // Stops any running timers.
  void StopTimers();

  // Accumulates the current visible interval into `shown_duration_` and stops
  // the dwell timer.
  void PauseDwellTimer();

  // Clears both `shown_duration_` and `entry_point_shown_time_`.
  void ResetDwellTime();

  // If the omnibox chip is irrelevant now. e.g. because the tab is no longer
  // active or RM is already open.
  bool IsIrrelevant();

  // Logs the UKM metrics for the omnibox entry point.
  void LogUkm();

  // When the entry point was last shown on the current page. Null if it is
  // currently hidden or hasn't been shown.
  base::TimeTicks entry_point_shown_time_;

  // Cumulative time the entry point has been visible on the current page
  // before the current `entry_point_shown_time_` interval.
  base::TimeDelta shown_duration_;

  // The cached result of CheckIfShouldSuggestReadingMode.
  bool was_last_checked_page_distillable_ = false;

  // Progress of the suggestion check for the current page.
  PageCheckState page_check_state_ = PageCheckState::kNotChecked;

  // Whether a positive check finished while this tab was backgrounded and
  // should show the entry point when the tab becomes active again.
  bool pending_show_on_foreground_ = false;

  // Whether Omnibox was triggered to open reading mode on the current page.
  bool was_triggered_ = false;

  // Whether the entry point was actually shown to the user.
  bool was_shown_ = false;

  // The current ukm source.
  ukm::SourceId ukm_source_id_ = ukm::kInvalidSourceId;

  // The reason Reading Mode was last closed. Activate(false) consumes it to
  // decide whether to show the omnibox entry point again once the session
  // ends, which can be after the side panel's close animation. Cleared when
  // Reading Mode is shown again or the page changes, so it can't apply to a
  // later session or another page.
  std::optional<ReadAnythingCloseReason> last_close_reason_;

  // A timer for logging whether the user opened RM after seeing the IPH.
  base::OneShotTimer iph_response_timer_;
  base::OneShotTimer check_suggestion_debouncer_;

  raw_ptr<tabs::TabInterface> tab_ = nullptr;
  std::vector<base::CallbackListSubscription> tab_subscriptions_;

  // Invalidated on navigation or contents discard so stale in-flight checks
  // cannot update the new page.
  base::WeakPtrFactory<ReadAnythingOmniboxController> check_weak_factory_{this};
  base::WeakPtrFactory<ReadAnythingOmniboxController> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_READ_ANYTHING_READ_ANYTHING_OMNIBOX_CONTROLLER_H_
