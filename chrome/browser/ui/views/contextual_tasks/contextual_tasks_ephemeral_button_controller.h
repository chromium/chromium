// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CONTROLLER_H_
#define CHROME_BROWSER_UI_VIEWS_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CONTROLLER_H_

#include <map>
#include <optional>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/tick_clock.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/uuid.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_observer.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/sessions/core/session_id.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class BrowserWindowInterface;
class SidePanelEntry;

namespace actions {
class ActionItem;
}  // namespace actions

namespace content {
class Page;
class WebContents;
}  // namespace content

namespace tabs {
class TabInterface;
}  // namespace tabs

// Controller used to trigger the contextual task toolbar button to show
// while the active tab is associated to a task and hidden otherwise.
class ContextualTasksEphemeralButtonController
    : public contextual_tasks::ContextualTasksService::Observer,
      public SidePanelEntryObserver,
      public content::WebContentsObserver,
      public PinnedToolbarActionsModel::Observer,
      public ToolbarActionsModel::Observer {
 public:
  DECLARE_USER_DATA(ContextualTasksEphemeralButtonController);
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kRemoveForTaskMenuItem);
  explicit ContextualTasksEphemeralButtonController(
      BrowserWindowInterface* browser_window_interface);
  ~ContextualTasksEphemeralButtonController() override;

  static ContextualTasksEphemeralButtonController* From(
      BrowserWindowInterface* browser_window_interface);

  // contextual_tasks::ContextualTasksService::Observer override:
  void OnTaskAdded(
      const contextual_tasks::ContextualTask& task,
      contextual_tasks::ContextualTasksService::TriggerSource source) override;
  void OnTaskUpdated(
      const contextual_tasks::ContextualTask& task,
      contextual_tasks::ContextualTasksService::TriggerSource source) override;
  void OnTaskRemoved(
      const base::Uuid& task_id,
      contextual_tasks::ContextualTasksService::TriggerSource source) override;
  void OnWillBeDestroyed() override;
  void OnTaskAssociatedToTab(const base::Uuid& task_id,
                             SessionID tab_id) override;
  void OnTaskDisassociatedFromTab(const base::Uuid& task_id,
                                  SessionID tab_id) override;

  // AimEligibilityService observation:
  void OnAimEligibilityResponseChanged();

  // EntryPointEligibilityManager observation. Under Pinning V2, losing
  // entry point eligibility (e.g. the default search engine changes) hides the
  // ephemeral button for every task instead of leaving a thread-state button
  // behind until navigation, auto-dismiss, or tab close.
  void OnEntryPointEligibilityChanged(bool is_eligible);

  // SidePanelEntryObserver override:
  void OnEntryShown(SidePanelEntry* entry) override;
  void OnEntryWillHide(SidePanelEntry* entry,
                       SidePanelEntryHideReason reason) override;
  void OnEntryHideCancelled(SidePanelEntry* entry) override;
  void OnEntryHidden(SidePanelEntry* entry,
                     SidePanelEntryHideReason reason) override;

  // PinnedToolbarActionsModel::Observer override:
  void OnActionsChanged() override;

  // ToolbarActionsModel::Observer overrides. Only observed when
  // `kContextualTasksPinningV2LensToolbarButton` is enabled: pinning or
  // unpinning an extension re-evaluates the active state of the open side
  // panel's toolbar button, which must keep giving way to Lens.
  void OnToolbarActionAdded(const ToolbarActionsModel::ActionId& id) override {}
  void OnToolbarActionRemoved(
      const ToolbarActionsModel::ActionId& id) override {}
  void OnToolbarActionUpdated(
      const ToolbarActionsModel::ActionId& id) override {}
  void OnToolbarModelInitialized() override {}
  void OnToolbarPinnedActionsChanged() override;

  enum class RemovalReason {
    kContextMenu,
    kAutoDismissed,
    kTaskDisassociated,
  };

  bool ShouldShowEphemeralButton();
  bool ShouldShowPinnedButtonActiveIndicator();
  bool IsActiveTabAssociatedToTask();
  bool IsPanelOpen() const {
    return is_contextual_tasks_panel_open_ &&
           !is_hiding_contextual_tasks_panel_;
  }
  void RemoveEphemeralButtonForCurrentTask();
  void RecordToolbarButtonOpenClick(bool is_permanent_button);
  void RecordEphemeralButtonClicked();
  std::optional<RemovalReason> removal_reason() const {
    return removal_reason_;
  }
  bool HasAutoDismissTimerForTesting(SessionID tab_id) const;
  void SetTaskRunnerForTesting(
      scoped_refptr<base::SequencedTaskRunner> task_runner);
  void SetTickClockForTesting(const base::TickClock* tick_clock);

 private:
  struct ClickCounts {
    bool collapsed_shown = false;
    int open_clicks = 0;
    int rapid_open_clicks = 0;
    int sustained_open_clicks = 0;
  };

  struct OpenSidePanelSessionCounts {
    ClickCounts ephemeral;
    ClickCounts permanent;
    std::optional<base::TimeTicks> last_open_click_time;
    bool last_open_was_permanent = false;
  };

  // content::WebContentsObserver:
  void PrimaryPageChanged(content::Page& page) override;

  contextual_tasks::ContextualTasksService* GetContextualTasksService();
  std::optional<SessionID> GetCurrentTabSessionId();
  std::optional<base::Uuid> GetActiveTaskId();
  bool HasPanelResultsOrUnsubmittedInput() const;
  base::TimeTicks NowTicks() const;
  void SettlePendingOpenClick(OpenSidePanelSessionCounts& counts,
                              bool closed_by_user);
  void OnActiveTabChange(BrowserWindowInterface* browser_window_interface);
  void MaybeNotifyVisibilityShouldChange();
  // Asks the Lens toolbar button to refresh, which in turn re-applies the Lens
  // override to this button via `OnLensToolbarButtonUpdated()`. No-ops unless
  // `kContextualTasksPinningV2LensToolbarButton` is enabled.
  void ScheduleLensToolbarButtonUpdate();
  // Returns true if the unpinned toolbar button should stay out of the toolbar
  // because the Lens overlay is showing or the side panel is on the Lens
  // results page, either right now or as of the last Lens toolbar button
  // update. Always false if the button is pinned, or unless
  // `kContextualTasksPinningV2LensToolbarButton` is enabled.
  bool IsSuppressedByLens() const;
  // Returns true if the toolbar button should not be shown as active because
  // of Lens: either it is suppressed (see `IsSuppressedByLens()`), or the side
  // panel is on the Lens results page. Always false unless
  // `kContextualTasksPinningV2LensToolbarButton` is enabled.
  bool IsInactiveForLens() const;
  // Clears the toolbar button's active state while `IsInactiveForLens()` and
  // the side panel is open, overriding `SidePanelToolbarPinningController`.
  void UpdateActiveStateForLens();
  // Run every time the Lens toolbar button has been updated.
  // `lens_state_changed` is true if the Lens overlay or the Lens results
  // started or stopped showing since the previous update. Keeps this toolbar
  // button in line with `IsSuppressedByLens()` and `IsInactiveForLens()`.
  void OnLensToolbarButtonUpdated(bool lens_state_changed);
  void RecordTaskOpenClickCounts(const OpenSidePanelSessionCounts& counts);
  // Shows the ephemeral button toast if the button is still visible in its
  // collapsed state. Posted from MaybeNotifyVisibilityShouldChange() under the
  // pin button refactor so the popped-out action has been laid out first.
  void MaybeShowEphemeralButtonPromo();
  // Dismisses the ephemeral button toast when the Lens overlay is about to
  // open on the active tab, so the toast does not stay on top of the overlay.
  void OnLensOverlayWillOpen();
  void FlushOpenClickCounts(bool flush_all);
  void UpdatePinnedButtonActiveIndicator();
  void UpdatePinButtonTooltip();
  void UpdateEphemeralStateInToolbar(bool show);
  void RecordShownDuration(std::string_view end_reason);
  void UpdateActiveTabObservation();
  void OnTabDiscarded(tabs::TabInterface* tab,
                      content::WebContents* old_contents,
                      content::WebContents* new_contents);
  base::TimeDelta GetAutoDismissDuration() const;
  void StartAutoDismissTimerForTab(SessionID tab_id);
  void OnAutoDismissTimerFired(SessionID tab_id);
  void ClearTabEligibility(SessionID tab_id);
  bool IsTaskEligibleForEphemeralButton(const base::Uuid& task_id);
  bool IsActiveTabEligible();
  void HideTaskSidePanel();
  void MaybeCleanUpUnusedSidePanelWebContents();
  void DismissEphemeralButtonForTab(SessionID tab_id);
  void DisassociateNavigatedTab();
  void CancelAutoDismissTimersForActiveTask();

  bool is_contextual_tasks_panel_open_ = false;
  bool is_hiding_contextual_tasks_panel_ = false;
  bool was_ephemeral_button_visible_ = false;
  bool was_ephemeral_panel_open_ = false;
  std::optional<base::TimeTicks> ephemeral_button_shown_time_ticks_;
  std::optional<RemovalReason> removal_reason_;
  raw_ptr<AimEligibilityService> aim_eligibility_service_;

  // Tabs associated to a task whose side panel was shown or dismissed. All
  // of the task's tabs are recorded rather than the task itself, because a
  // zero-state task with no thread is destroyed as soon as it loses its last
  // tab, which would otherwise take the button down with it.
  std::vector<SessionID> ephemeral_button_eligible_tabs_;
  std::map<SessionID, base::OneShotTimer>
      ephemeral_button_auto_dismiss_timers_;
  // Tracks the number of times the ephemeral and permanent toolbar buttons
  // were clicked to reopen the side panel for each task whose side panel was
  // closed with results.
  std::map<base::Uuid, OpenSidePanelSessionCounts>
      open_side_panel_session_counts_;
  scoped_refptr<base::SequencedTaskRunner> task_runner_for_testing_;
  raw_ptr<const base::TickClock> tick_clock_for_testing_ = nullptr;
  base::ScopedObservation<SidePanelEntry, SidePanelEntryObserver>
      contextual_task_entry_observation_{this};
  raw_ptr<BrowserWindowInterface> browser_window_interface_ = nullptr;
  raw_ptr<actions::ActionItem> close_side_panel_action_item_ = nullptr;

  base::CallbackListSubscription tab_change_subscription_;
  base::CallbackListSubscription tab_discard_subscription_;
  base::CallbackListSubscription lens_overlay_will_open_subscription_;
  // Subscription to updates of the Lens toolbar button. Only set when
  // `kContextualTasksPinningV2LensToolbarButton` is enabled.
  base::CallbackListSubscription lens_toolbar_button_updated_subscription_;
  base::CallbackListSubscription aim_eligibility_service_subscription_;
  base::CallbackListSubscription entry_point_eligibility_subscription_;
  ui::ScopedUnownedUserData<ContextualTasksEphemeralButtonController>
      scoped_unowned_user_data_;
  base::ScopedObservation<contextual_tasks::ContextualTasksService,
                          contextual_tasks::ContextualTasksService::Observer>
      contextual_task_observation_{this};
  base::ScopedObservation<PinnedToolbarActionsModel,
                          PinnedToolbarActionsModel::Observer>
      pinned_toolbar_observation_{this};
  // Only observing when `kContextualTasksPinningV2LensToolbarButton` is
  // enabled.
  base::ScopedObservation<ToolbarActionsModel, ToolbarActionsModel::Observer>
      extensions_toolbar_observation_{this};
  base::WeakPtrFactory<ContextualTasksEphemeralButtonController>
      weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_CONTEXTUAL_TASKS_CONTEXTUAL_TASKS_EPHEMERAL_BUTTON_CONTROLLER_H_
