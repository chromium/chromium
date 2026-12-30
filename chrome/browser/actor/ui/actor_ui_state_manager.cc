// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/ui/actor_ui_state_manager.h"

#include <algorithm>
#include <utility>

#include "base/logging.h"
#include "base/task/single_thread_task_runner.h"
#include "base/trace_event/trace_event.h"
#include "base/types/pass_key.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/execution_engine.h"
#include "chrome/browser/actor/ui/actor_ui_tab_controller_interface.h"
#include "chrome/browser/actor/ui/states/handoff_button_state.h"
#include "chrome/browser/actor/ui/ui_event_debugstring.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/common/actor/action_result.h"
#include "chrome/common/actor_webui.mojom.h"
#include "chrome/common/chrome_features.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/actor/actor_tab_strip_tracker_desktop.h"
#endif

#if !BUILDFLAG(SKIP_ANDROID_UNMIGRATED_ACTOR_FILES)
#include "chrome/browser/actor/ui/actor_ui_state_manager_prefs.h"
#include "chrome/browser/actor/ui/actor_ui_tab_controller_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"  // nogncheck
#endif

// TODO(crbug.com/519294360): Implement ActorAndroidUITracker. Since
// TabStripModelObserver is desktop-only, the mobile equivalent on Android will
// implement TabModelObserver and TabModelListObserver to monitor tab events in
// real-time.

namespace actor::ui {
namespace {
#if !BUILDFLAG(SKIP_ANDROID_UNMIGRATED_ACTOR_FILES)
// The maximum number of times the closing toast should be shown for a profile.
constexpr int kToastShownMax = 2;
#endif

using tabs::TabInterface;
using enum HandoffButtonState::ControlOwnership;

// TODO(crbug.com/424495020): Hardcoded states; Move this out to it's own file
// to be shared with tab controller.
constexpr UiTabState kDefaultActorState = {
    .actor_overlay = {.is_active = true, .border_glow_visible = true},
    .handoff_button = {.is_active = true, .controller = kActor},
    .tab_indicator = TabIndicatorStatus::kDynamic,
    .border_glow_visible = true,
};

constexpr UiTabState kTransientActorState = {
    .actor_overlay = {.is_active = false, .border_glow_visible = false},
    .handoff_button = {.is_active = false, .controller = kActor},
    .tab_indicator = TabIndicatorStatus::kDynamic,
    .border_glow_visible = false,
};

constexpr UiTabState kWaitingOnUserUiTabState = {
    .actor_overlay = {.is_active = true, .border_glow_visible = true},
    .handoff_button = {.is_active = true, .controller = kActor},
    .tab_indicator = TabIndicatorStatus::kStatic,
    .border_glow_visible = true,
};

constexpr UiTabState kPausedUiTabState = {
    .actor_overlay = {.is_active = false, .border_glow_visible = false},
    .handoff_button = {.is_active = false, .controller = kClient},
    .tab_indicator = TabIndicatorStatus::kNone,
    .border_glow_visible = false,
};

constexpr UiTabState kCompletedUiTabState = {
    .actor_overlay = {.is_active = false, .border_glow_visible = false},
    .handoff_button = {.is_active = false, .controller = kClient},
    .tab_indicator = TabIndicatorStatus::kNone,
    .border_glow_visible = false,
};

constexpr UiTabState kPendingActuationUiTabState = {
    .actor_overlay = {.is_active = false, .border_glow_visible = false},
    .handoff_button = {.is_active = false, .controller = kClient},
    .tab_indicator = TabIndicatorStatus::kDynamic,
    .border_glow_visible = false,
};

struct TabUiUpdate {
  raw_ptr<TabInterface> tab;
  UiTabState ui_tab_state;
};

// TODO(crbug.com/424495020): Bool may be converted to a map of ui
// components:bool depending on what controller returns.
void OnUiChangeComplete(UiCompleteCallback complete_callback, bool result) {
  std::move(complete_callback)
      .Run(result ? MakeOkResult()
                  : MakeResult(mojom::ActionResultCode::kActorUiError));
}

void LogUiChangeError(bool result) {
  if (!result) {
    LOG(DFATAL)
        << "Unexpected error when trying to update actor ui components.";
  }
}

bool ShouldTaskShowInActivityUi(const ActorTask& task) {
  return task.ui_options().show_in_task_activity_ui;
}

#if !BUILDFLAG(SKIP_ANDROID_UNMIGRATED_ACTOR_FILES)
bool MaybeShowToastViaController(BrowserWindowInterface* bwi) {
  if (auto* controller = ToastController::From(bwi)) {
    return controller->MaybeShowToast(
        ToastParams(ToastId::kGeminiWorkingOnTask));
  }
  return false;
}
#endif

}  // namespace

StoppedTaskInfo::StoppedTaskInfo() = default;
StoppedTaskInfo::StoppedTaskInfo(const StoppedTaskInfo&) = default;
StoppedTaskInfo& StoppedTaskInfo::operator=(const StoppedTaskInfo&) = default;
StoppedTaskInfo::StoppedTaskInfo(StoppedTaskInfo&&) = default;
StoppedTaskInfo& StoppedTaskInfo::operator=(StoppedTaskInfo&&) = default;
StoppedTaskInfo::~StoppedTaskInfo() = default;

// static
ActorUiStateManager* ActorUiStateManager::Get(
    content::BrowserContext* context) {
  auto* actor_service = ActorKeyedService::Get(context);
  if (!actor_service) {
    return nullptr;
  }
  return actor_service->GetActorUiStateManager(
      base::PassKey<ActorUiStateManager>());
}

ActorUiStateManager::ActorUiStateManager(ActorKeyedService& actor_service)
    : actor_service_(actor_service) {}
ActorUiStateManager::~ActorUiStateManager() = default;

ActorTask::TaskDuration ActorUiStateManager::GetDuration(TaskId task_id) {
  if (ActorTask* task = actor_service_->GetTask(task_id)) {
    return task->get_task_duration();
  }
  if (auto stopped_task = stopped_task_info_.find(task_id);
      stopped_task != stopped_task_info_.end()) {
    return stopped_task->second.duration;
  }
  return ActorTask::TaskDuration::kDefault;
}

glic::mojom::FeatureMode ActorUiStateManager::GetFeatureMode(TaskId task_id) {
  if (ActorTask* task = actor_service_->GetTask(task_id)) {
    return task->feature_mode();
  }
  if (auto stopped_task = stopped_task_info_.find(task_id);
      stopped_task != stopped_task_info_.end()) {
    return stopped_task->second.feature_mode;
  }
  return glic::mojom::FeatureMode::kUnspecified;
}

std::optional<TaskSourceInfo> ActorUiStateManager::GetActorTaskSourceInfo(
    TaskId id) {
  if (ActorTask* task = actor_service_->GetTask(id)) {
    return task->source_info();
  }
  if (auto stopped_task = stopped_task_info_.find(id);
      stopped_task != stopped_task_info_.end()) {
    return stopped_task->second.source_info;
  }
  return std::nullopt;
}

ActorTask::TaskDuration ActorUiStateManager::GetDuration(
    const tabs::TabInterface* tab) {
  if (tab) {
    if (ActorTask* task = actor_service_->GetTaskFromActorSurface(
            ActorSurfaceHandle::From(tab->GetHandle()))) {
      return task->get_task_duration();
    }
  }
  return ActorTask::TaskDuration::kDefault;
}

UiTabState ActorUiStateManager::GetActorControlledUiTabState(TaskId task_id) {
  switch (GetDuration(task_id)) {
    case ActorTask::TaskDuration::kDefault:
      return kDefaultActorState;
    case ActorTask::TaskDuration::kTransient: {
      auto it = transient_task_timers_.find(task_id);
      if (it != transient_task_timers_.end() && !it->second->IsRunning()) {
        return kDefaultActorState;
      }
      return kTransientActorState;
    }
  }
  NOTREACHED();
}

UiTabState ActorUiStateManager::GetActorControlledUiTabState(
    const tabs::TabInterface* tab) {
  if (ActorTask* task = tab ? actor_service_->GetTaskFromActorSurface(
                                  ActorSurfaceHandle::From(tab->GetHandle()))
                            : nullptr) {
    return GetActorControlledUiTabState(task->id());
  }
  return kDefaultActorState;
}

void ActorUiStateManager::OnTransientTaskDelayExpired(TaskId task_id) {
  std::optional<ActorTask::State> state = GetActorTaskState(task_id);
  if (state && (*state == ActorTask::State::kActing ||
                *state == ActorTask::State::kReflecting)) {
    OnActorTaskStateChange(task_id, *state);
  }
}

void ActorUiStateManager::StopTimer(TaskId task_id) {
  auto it = transient_task_timers_.find(task_id);
  if (it != transient_task_timers_.end()) {
    it->second->Stop();
  } else {
    // If the timer doesn't exist yet (e.g. we transitioned to a waiting/paused
    // state before any acting started), we insert a stopped (not running)
    // timer.  This will trigger the default (non-transient) UI.
    auto timer = std::make_unique<base::OneShotTimer>();
    transient_task_timers_[task_id] = std::move(timer);
  }
}

// TODO(crbug.com/424495020): If the tab doesn't exist we will silently
// fail/not send a callback in the interim until these tasks are able to
// accept a callback.
void ActorUiStateManager::OnActorTaskStateChange(
    TaskId task_id,
    ActorTask::State new_task_state) {
  TRACE_EVENT("actor", "UiStateManager::OnActorTaskStateChange", "new_state",
              new_task_state);
  // TODO(crbug.com/424495020): Look into converting this switch into a
  // map/catalog.
  // Notify tab-scoped UI components.
  UiTabState ui_tab_state;
  switch (new_task_state) {
    case ActorTask::State::kCreated:
      LOG(FATAL)
          << "Task state should never be set to kCreated from another state.";
    case ActorTask::State::kActing:
    case ActorTask::State::kReflecting:
      if (GetDuration(task_id) == ActorTask::TaskDuration::kTransient) {
        if (!transient_task_timers_.contains(task_id)) {
          auto timer = std::make_unique<base::OneShotTimer>();
          timer->Start(
              FROM_HERE, actor::kGlicActorTransientTasksDelay.Get(),
              base::BindOnce(&ActorUiStateManager::OnTransientTaskDelayExpired,
                             weak_factory_.GetWeakPtr(), task_id));
          transient_task_timers_[task_id] = std::move(timer);
        }
      }
      ui_tab_state = GetActorControlledUiTabState(task_id);
      break;
    case ActorTask::State::kWaitingOnUser:
      StopTimer(task_id);
      ui_tab_state = kWaitingOnUserUiTabState;
      break;
    case ActorTask::State::kPausedByUser:
    case ActorTask::State::kPausedByActor:
      StopTimer(task_id);
      ui_tab_state = kPausedUiTabState;
      break;
    case ActorTask::State::kFailed:
    case ActorTask::State::kCancelled:
    case ActorTask::State::kFinished:
      LOG(FATAL) << "Stopped states should be processed via StopTask event.";
  }

  for (const auto& tab : GetTabs(task_id)) {
    if (auto* tab_controller = ActorUiTabControllerInterface::From(tab)) {
      tab_controller->OnUiTabStateChange(ui_tab_state,
                                         base::BindOnce(&LogUiChangeError));
    }
  }

  notify_actor_task_state_change_debounce_timer_.Start(
      FROM_HERE, kProfileScopedUiUpdateDebounceDelay,
      base::BindOnce(&ActorUiStateManager::NotifyActorTaskStateChange,
                     weak_factory_.GetWeakPtr(), task_id));
}

std::vector<tabs::TabInterface*> ActorUiStateManager::GetTabs(TaskId id) {
  if (ActorTask* task = actor_service_->GetTask(id)) {
    std::vector<tabs::TabInterface*> tabs;
    for (ActorSurfaceHandle actor_surface_handle : task->GetActorSurfaces()) {
      if (tabs::TabInterface* tab = actor_surface_handle.GetTabHandle().Get()) {
        tabs.push_back(tab);
      }
    }
    return tabs;
  }
  return {};
}

// TODO(crbug.com/424495020): In the future when a UiEvent can modify multiple
// scoped ui components, we can look into using BarrierClosure.
void ActorUiStateManager::OnUiEvent(AsyncUiEvent event,
                                    UiCompleteCallback callback) {
  TRACE_EVENT("actor", "UiStateManager::OnUiEvent_Async", "event",
              DebugString(event));
  if (base::FeatureList::IsEnabled(features::kGlicActorUi)) {
    const TabUiUpdate update = std::visit(
        absl::Overload{[this](const StartingToActOnTab& e) -> TabUiUpdate {
                         pending_actuation_tabs_.erase(e.tab_handle);
                         return TabUiUpdate{
                             e.tab_handle.Get(),
                             GetActorControlledUiTabState(e.task_id)};
                       },
                       [this](const MouseClick& e) -> TabUiUpdate {
                         UiTabState ui_tab_state =
                             GetActorControlledUiTabState(e.tab_handle.Get());
                         ui_tab_state.actor_overlay.mouse_down = true;
                         return TabUiUpdate{e.tab_handle.Get(), ui_tab_state};
                       },
                       [this](const MouseMove& e) -> TabUiUpdate {
                         UiTabState ui_tab_state =
                             GetActorControlledUiTabState(e.tab_handle.Get());
                         ui_tab_state.actor_overlay.mouse_target = e.target;
                         return TabUiUpdate{e.tab_handle.Get(), ui_tab_state};
                       }},
        event);
    if (auto* tab_controller =
            ActorUiTabControllerInterface::From(update.tab)) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(
              &ActorUiTabControllerInterface::OnUiTabStateChange,
              tab_controller->GetWeakPtr(), update.ui_tab_state,
              base::BindOnce(&OnUiChangeComplete, std::move(callback))));
    } else {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(
              std::move(callback),
              MakeResult(::actor::mojom::ActionResultCode::kTabWentAway)));
    }
  } else {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), MakeOkResult()));
  }
}

void ActorUiStateManager::OnUiEvent(SyncUiEvent event) {
  TRACE_EVENT("actor", "UiStateManager::OnUiEvent_Sync", "event",
              DebugString(event));

  if (!base::FeatureList::IsEnabled(features::kGlicActorUi)) {
    return;
  }
  std::visit(
      absl::Overload{
          [this](const StartTask& e) {
            notify_actor_task_state_change_debounce_timer_.Start(
                FROM_HERE, kProfileScopedUiUpdateDebounceDelay,
                base::BindOnce(&ActorUiStateManager::NotifyActorTaskStateChange,
                               weak_factory_.GetWeakPtr(), e.task_id));
          },
          [this](const TaskStateChanged& e) {
            this->OnActorTaskStateChange(e.task_id, e.state);
          },
          [this](const StopTask& e) {
            transient_task_timers_.erase(e.task_id);
            // Cancelled tasks are intentionally not stored.
            if (e.final_state == ActorTask::State::kCancelled) {
              NotifyActorTaskStopped(e.task_id);
              return;
            }
            StoppedTaskInfo info;
            info.final_state = e.final_state;
            info.title = e.title;
            info.last_acted_on_tab_handle = e.last_acted_on_tab_handle;
            info.duration = e.duration;
            info.feature_mode = e.feature_mode;
            info.source_info = e.source_info;
            stopped_task_info_.emplace(e.task_id, std::move(info));
            NotifyActorTaskStopped(e.task_id);

            // After expiry, remove the task and notify observers.
            base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
                FROM_HERE,
                base::BindOnce(&ActorUiStateManager::ActorTaskRemoved,
                               weak_factory_.GetWeakPtr(), e.task_id),
                base::Seconds(
                    features::kGlicActorUiCompletedTaskExpiryDelaySeconds
                        .Get()));
          },
          [](const StoppedActingOnTab& e) {
            auto* tab = e.tab_handle.Get();
            if (auto* tab_controller =
                    ActorUiTabControllerInterface::From(tab)) {
              tab_controller->OnUiTabStateChange(
                  kCompletedUiTabState, base::BindOnce(&LogUiChangeError));
            }
          },
          [](const TaskStepProgressUpdated&) {
            // Handled by UpdateCursorChip() on desktop.
          },
          [](const TaskActRequested&) {
            // Handled by UpdateCursorChip() on desktop.
          }},
      event);
#if !BUILDFLAG(IS_ANDROID)
  UpdateCursorChip(event);
#endif
}

#if !BUILDFLAG(SKIP_ANDROID_UNMIGRATED_ACTOR_FILES)
void ActorUiStateManager::MaybeShowToast(BrowserWindowInterface* bwi) {
  if (!base::FeatureList::IsEnabled(features::kGlicActorUi) ||
      !features::kGlicActorUiToast.Get()) {
    return;
  }

  if (!bwi || bwi->capabilities()->IsAttemptingToCloseBrowser()) {
    return;
  }

  PrefService* pref_service = actor_service_->GetProfile()->GetPrefs();
  int toast_shown_count = pref_service->GetInteger(kToastShown);

  DCHECK(toast_shown_count <= kToastShownMax)
      << "Toast shown count (" << toast_shown_count
      << ") is greater than the max allowed (" << kToastShownMax << ").";

  if (toast_shown_count >= kToastShownMax) {
    return;
  }

  auto ids = actor_service_->FindTaskIdsInActive([](const ActorTask& task) {
    return task.GetState() == ActorTask::State::kActing ||
           task.GetState() == ActorTask::State::kReflecting;
  });

  if (!ids.empty() && MaybeShowToastViaController(bwi)) {
    pref_service->SetInteger(kToastShown, toast_shown_count + 1);
  }
}
#endif

void ActorUiStateManager::NotifyActorTaskStateChange(TaskId task_id) {
  actor_task_state_change_callback_list_.Notify(task_id);
}

void ActorUiStateManager::NotifyActorTaskStopped(TaskId task_id) {
  actor_task_stopped_callback_list_.Notify(task_id);
}

base::CallbackListSubscription
ActorUiStateManager::RegisterActorTaskStateChange(
    ActorTaskStateChangeCallback callback) {
  return actor_task_state_change_callback_list_.Add(std::move(callback));
}

base::CallbackListSubscription ActorUiStateManager::RegisterActorTaskStopped(
    ActorTaskStoppedCallback callback) {
  return actor_task_stopped_callback_list_.Add(std::move(callback));
}

void ActorUiStateManager::ActorTaskRemoved(TaskId task_id) {
  stopped_task_info_.erase(task_id);
  actor_task_removed_callback_list_.Notify(task_id);
}

base::CallbackListSubscription ActorUiStateManager::RegisterActorTaskRemoved(
    ActorTaskRemovedCallback callback) {
  return actor_task_removed_callback_list_.Add(std::move(callback));
}

std::optional<std::string> ActorUiStateManager::GetActorTaskTitle(TaskId id) {
  if (ActorTask* task = actor_service_->GetTask(id)) {
    return task->title();
  }
  if (auto it = stopped_task_info_.find(id); it != stopped_task_info_.end()) {
    return it->second.title;
  }
  return std::nullopt;
}

std::optional<raw_ptr<tabs::TabInterface>>
ActorUiStateManager::GetLastActedOnTab(TaskId id) {
  if (ActorTask* task = actor_service_->GetTask(id)) {
    // TODO(crbug.com/441064175): Will need to be updated for multi-tab
    // actuation.
    for (ActorSurfaceHandle actor_surface_handle :
         task->GetLastActedActorSurfaces()) {
      if (tabs::TabHandle tab = actor_surface_handle.GetTabHandle();
          tab != tabs::TabHandle::Null()) {
        return tab.Get();
      }
    }
    return nullptr;
  }
  if (auto it = stopped_task_info_.find(id); it != stopped_task_info_.end()) {
    return it->second.last_acted_on_tab_handle.Get();
  }
  return std::nullopt;
}

std::optional<actor::ActorTask::State> ActorUiStateManager::GetActorTaskState(
    TaskId id) {
  if (ActorTask* task = actor_service_->GetTask(id)) {
    return task->GetState();
  }
  if (auto it = stopped_task_info_.find(id); it != stopped_task_info_.end()) {
    return it->second.final_state;
  }
  return std::nullopt;
}

std::optional<actor::ActorTask::InterruptReason>
ActorUiStateManager::GetActorTaskInterruptReason(TaskId id) {
  ActorTask* task = actor_service_->GetTask(id);
  return task ? task->GetInterruptReason() : std::nullopt;
}

std::vector<TaskId> ActorUiStateManager::GetActiveTaskIds() const {
  std::vector<TaskId> task_ids =
      actor_service_->FindTaskIdsInActive(&ShouldTaskShowInActivityUi);
  std::ranges::sort(task_ids);
  return task_ids;
}

size_t ActorUiStateManager::GetInactiveTaskCount() {
  return stopped_task_info_.size();
}

#if !BUILDFLAG(IS_ANDROID)
void ActorUiStateManager::LazyInitTabTracker() {
  if (!tab_strip_tracker_) {
    tab_strip_tracker_ = std::make_unique<actor::ActorTabStripTrackerDesktop>(
        actor_service_.get());
  }
}
#endif

base::WeakPtr<ActorNavigationThrottle::Delegate>
ActorUiStateManager::GetNavigationDelegate() {
  return weak_factory_.GetWeakPtr();
}

bool ActorUiStateManager::MaybeDeferNavigation(
    tabs::TabInterface* tab,
    const GURL& url,
    NavigationConfirmedCallback callback) {
  if (!tab || !actor_service_->IsActiveOnTab(*tab)) {
    return false;
  }
  if (auto* tab_controller = ActorUiTabControllerInterface::From(tab)) {
    return tab_controller->MaybeDeferNavigation(tab, url, std::move(callback));
  }
  return false;
}

void ActorUiStateManager::CancelNavigationConfirmation(
    tabs::TabInterface* tab) {
  if (!tab) {
    return;
  }
  if (auto* tab_controller = ActorUiTabControllerInterface::From(tab)) {
    tab_controller->CancelNavigationConfirmation(tab);
  }
}

void ActorUiStateManager::SetTabPendingActuation(tabs::TabHandle tab_handle) {
  tabs::TabInterface* tab = tab_handle.Get();
  if (!tab) {
    return;
  }
  if (pending_actuation_tabs_.contains(tab_handle)) {
    return;
  }
  pending_actuation_tabs_.emplace(
      tab_handle,
      tab->RegisterWillDetach(base::BindRepeating(
          &ActorUiStateManager::OnPendingTabDetached, base::Unretained(this))));

  if (auto* tab_controller = ActorUiTabControllerInterface::From(tab)) {
    tab_controller->OnUiTabStateChange(kPendingActuationUiTabState,
                                       base::DoNothing());
  }
}

bool ActorUiStateManager::ClearTabPendingActuation(tabs::TabHandle tab_handle) {
  if (pending_actuation_tabs_.erase(tab_handle) == 0) {
    return false;
  }

  if (tabs::TabInterface* tab = tab_handle.Get()) {
    if (auto* tab_controller = ActorUiTabControllerInterface::From(tab)) {
      tab_controller->OnUiTabStateChange(kCompletedUiTabState,
                                         base::DoNothing());
    }
  }
  return true;
}

void ActorUiStateManager::OnPendingTabDetached(
    tabs::TabInterface* tab,
    tabs::TabInterface::DetachReason reason) {
  if (reason == tabs::TabInterface::DetachReason::kDelete && tab) {
    ClearTabPendingActuation(tab->GetHandle());
  }
}

#if !BUILDFLAG(IS_ANDROID)
void ActorUiStateManager::UpdateCursorChip(const SyncUiEvent& event) {
  if (!base::FeatureList::IsEnabled(features::kGlicActorUiMagicCursorChip)) {
    return;
  }
  std::visit(
      absl::Overload{
          [](const StartTask&) {},
          [this](const TaskActRequested& e) {
            using enum ActorTask::State;
            // The client sends the step text right before the PerformActions
            // call that uses it. The first act request after new text marks
            // the text as used. A second request without new text drops the
            // text, so a failed act cannot show its text on the next act.
            // While an act is in progress (kActing or kWaitingOnUser), the
            // text belongs to that act, so a request in these states leaves
            // the text alone. The act then shows the text again when it
            // returns from kWaitingOnUser to kActing, even if ActorTask::Act()
            // rejected a request while the act waited.
            const std::optional<ActorTask::State> state =
                GetActorTaskState(e.task_id);
            if (state == kActing || state == kWaitingOnUser) {
              return;
            }
            auto it = step_progress_.find(e.task_id);
            if (it == step_progress_.end()) {
              return;
            }
            if (std::exchange(it->second.consumed, true)) {
              step_progress_.erase(it);
            }
          },
          [this](const TaskStateChanged& e) {
            using enum ActorTask::State;
            // Keep the text while waiting on the user so it shows again on
            // kActing. Drop it on other states. The client sends the text
            // for an act right before its PerformActions call.
            // An interrupt with user control reaches the UI as
            // kPausedByActor, so it drops the text like a pause.
            if (e.state != kActing && e.state != kWaitingOnUser) {
              step_progress_.erase(e.task_id);
            }
            // Keep the chip visible while reflecting; later state changes or
            // task stop update or clear it.
            if (e.state == kReflecting) {
              return;
            }
            auto it = step_progress_.find(e.task_id);
            const bool show = e.state == kActing && it != step_progress_.end();
            SetCursorChipForTask(e.task_id, show ? it->second.text : "");
          },
          [this](const StopTask& e) {
            // ActorTask::Stop() removes every tab first, and
            // StoppedActingOnTab clears each chip.
            step_progress_.erase(e.task_id);
          },
          [](const StoppedActingOnTab& e) {
            tabs::TabInterface* tab = e.tab_handle.Get();
            if (!tab) {
              return;
            }
            if (auto* tab_controller =
                    ActorUiTabControllerInterface::From(tab)) {
              tab_controller->SetCursorChipText("");
            }
          },
          [this](const TaskStepProgressUpdated& e) {
            step_progress_[e.task_id] = {.text = e.step_progress,
                                         .consumed = false};
            if (GetActorTaskState(e.task_id) == ActorTask::State::kActing) {
              SetCursorChipForTask(e.task_id, e.step_progress);
            }
          }},
      event);
}

void ActorUiStateManager::SetCursorChipForTask(TaskId task_id,
                                               const std::string& text) {
  ActorTask* task = actor_service_->GetTask(task_id);
  if (!task) {
    return;
  }
  const tabs::TabHandle target =
      task->GetLastActuatedActorSurface().GetTabHandle();
  for (tabs::TabInterface* tab : GetTabs(task_id)) {
    if (auto* tab_controller = ActorUiTabControllerInterface::From(tab)) {
      tab_controller->SetCursorChipText(tab->GetHandle() == target ? text : "");
    }
  }
}
#endif

}  // namespace actor::ui
