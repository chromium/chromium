// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/task_ui/actor_task_ui_model_impl.h"

#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/enum_set.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_user_request.h"
#include "chrome/browser/actor/task_ui/actor_task_client_ui_config.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_metrics.h"
#include "chrome/browser/actor/task_ui/actor_task_ui_model.h"
#include "chrome/browser/tab_list/constants.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_source_info.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/base_window.h"

namespace actor {

namespace {

using Control = ActorTaskUiModel::Control;
using Controls = ActorTaskUiModel::Controls;
using Lifecycle = ActorTaskUiModel::Lifecycle;
using State = ActorTask::State;

// Whether the model tracks `task`. Only browser actuation tasks are tracked;
// other clients have their own task UI.
bool SupportsTaskType(const ActorTask& task) {
  return task.source_info().type == TaskSourceInfo::Client::kBrowserActuator;
}

// Returns the `ActorTaskClientUiConfig` client ID for `task`, or an empty
// string when Chrome doesn't know who started it. A task started from a Gemini
// conversation belongs to the Gemini client.
std::string_view GetClientId(const ActorTask& task) {
  const std::optional<TaskSourceInfo::Conversation>& conversation =
      task.source_info().conversation;
  if (!conversation.has_value()) {
    return {};
  }
  // Exhaustive so that a new provider needs an explicit client ID.
  switch (conversation->provider) {
    case TaskSourceInfo::Conversation::Provider::kGemini:
      return kGeminiClientId;
  }
  NOTREACHED();
}

Lifecycle GetLifecycle(const ActorTask& task) {
  if (task.IsTakenOver()) {
    return Lifecycle::kUserInControl;
  }
  switch (task.GetState()) {
    case State::kCreated:
      return Lifecycle::kStarting;
    case State::kActing:
    case State::kReflecting:
      return Lifecycle::kRunning;
    case State::kPausedByUser:
      return Lifecycle::kPaused;
    case State::kPausedByActor:
    case State::kWaitingOnUser:
      return Lifecycle::kNeedsUser;
    case State::kFinished:
      return Lifecycle::kSucceeded;
    case State::kFailed:
      return Lifecycle::kFailed;
    case State::kCancelled:
      return Lifecycle::kCancelled;
  }
  NOTREACHED();
}

// Returns what a task that needs the user asks of them. The interrupt reason
// names what the actor waits for, and maps to the `UserRequest::Kind` that asks
// the user for it:
// - Approving an action: `kConfirmation`.
// - User input or a clarification, answered in the surface: `kReply`.
// - Acting on the page, as in a takeover request: `kActOnPage`.
// - Any other reason, including `kUnknownReason`, which `Interrupt()` defaults
//   to: `kOther`. No reason stands for a sign-in yet, so `kSignIn` isn't
//   produced.
UserRequest::Kind GetUserRequestKind(const ActorTask& task) {
  // A task the actor paused has handed its page to the user.
  if (task.GetState() == State::kPausedByActor) {
    return UserRequest::Kind::kActOnPage;
  }
  const std::optional<ActorTask::InterruptReason> reason =
      task.GetInterruptReason();
  if (!reason) {
    return UserRequest::Kind::kOther;
  }
  using enum ActorTask::InterruptReason;
  switch (*reason) {
    case kWaitingUserConfirmation:
    case kWaitingUserNavigationConfirmation:
      return UserRequest::Kind::kConfirmation;
    case kWaitingUserInput:
    case kWaitingUserClarification:
      return UserRequest::Kind::kReply;
    case kWaitingUserTakeOver:
      return UserRequest::Kind::kActOnPage;
    case kUnknownReason:
    case kTaskComplete:
    case kWaitingIrrelevantUserInput:
    case kWaitingUnsafeCounterAbuseVerdict:
    case kWaitingForExperimentalTriggeringConsent:
      return UserRequest::Kind::kOther;
  }
  NOTREACHED();
}

// Returns true if `actor_surface_handle` refers to a live tab or a live
// task-owned headless surface that can be promoted for `task_id`.
bool HasLiveTakeOverSurface(const ActorKeyedService& service,
                            TaskId task_id,
                            ActorSurfaceHandle actor_surface_handle) {
  ActorSurface* surface = actor_surface_handle.Get();
  if (!surface) {
    return false;
  }
  if (surface->IsTab()) {
    return actor_surface_handle.GetTabHandle().Get() != nullptr;
  }
  return service.HasTaskOwnedHeadlessSurface(task_id, actor_surface_handle);
}

Controls GetAllowedControls(const ActorKeyedService& service,
                            Lifecycle lifecycle,
                            const ActorTask& task,
                            ActorSurfaceHandle actor_surface_handle) {
  Controls controls;
  switch (lifecycle) {
    case Lifecycle::kStarting:
      return {Control::kStop};
    case Lifecycle::kRunning:
      controls = {Control::kStop, Control::kPause, Control::kTakeOver};
      break;
    case Lifecycle::kPaused:
      controls = {Control::kStop, Control::kTakeOver, Control::kResume};
      break;
    case Lifecycle::kUserInControl:
      return {Control::kStop, Control::kResume};
    case Lifecycle::kNeedsUser:
      // While the task waits on an answer that its caller collects, such as a
      // confirmation, resuming or taking over would skip the answer. Offer them
      // only once the user has the page.
      if (!task.IsUnderUserControl()) {
        return {Control::kStop};
      }
      controls = {Control::kStop, Control::kTakeOver, Control::kResume};
      break;
    case Lifecycle::kSucceeded:
    case Lifecycle::kFailed:
    case Lifecycle::kCancelled:
      return {};
  }
  // `TakeOver()` brings the task's page to the front, promoting a task-owned
  // headless surface into a browser tab first if needed.
  if (!task.HasActorSurface(actor_surface_handle) ||
      !HasLiveTakeOverSurface(service, task.id(), actor_surface_handle)) {
    controls.Remove(Control::kTakeOver);
  }
  return controls;
}

// Returns the most recently active normal browser window for `profile` that
// can accept a promoted headless tab, or nullptr if none exists.
BrowserWindowInterface* FindTargetWindowForPromotion(Profile* profile) {
  if (!profile) {
    return nullptr;
  }
  ProfileBrowserCollection* collection =
      ProfileBrowserCollection::GetForProfile(profile);
  if (!collection) {
    return nullptr;
  }
  BrowserWindowInterface* target = nullptr;
  collection->ForEach(
      [&](BrowserWindowInterface* browser) {
        if (browser->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
            browser->IsDeleteScheduled()) {
          return true;
        }
        TabListInterface* tab_list = TabListInterface::From(browser);
        if (!tab_list || tab_list->IsClosingAllTabs()) {
          return true;
        }
        target = browser;
        return false;
      },
      BrowserCollection::Order::kActivation);
  return target;
}

// Selects the tab behind `actor_surface_handle`, if it still exists, and brings
// its window to the front.
void ActivateTab(ActorSurfaceHandle actor_surface_handle) {
  tabs::TabInterface* tab = actor_surface_handle.GetTabHandle().Get();
  if (!tab) {
    return;
  }
  BrowserWindowInterface* window = tab->GetBrowserWindowInterface();
  if (!window) {
    return;
  }
  if (TabListInterface* tab_list = TabListInterface::From(window)) {
    // `ActivateTab()` requires the tab to be in the list, which it may not be,
    // for example while it moves to another window.
    if (tab_list->GetIndexOfTab(tab->GetHandle()) == tab_list::kNoTabIndex) {
      return;
    }
    tab_list->ActivateTab(tab->GetHandle());
    // Re-resolve `tab` and `window` after activation, which runs observers
    // synchronously and may close the tab or window.
    tab = actor_surface_handle.GetTabHandle().Get();
    if (!tab) {
      return;
    }
    window = tab->GetBrowserWindowInterface();
    if (!window) {
      return;
    }
  }
  if (::ui::BaseWindow* base_window = window->GetWindow()) {
    base_window->Activate();
  }
}

std::optional<ActorTaskUiOutcome> ToTerminalOutcome(Lifecycle lifecycle) {
  switch (lifecycle) {
    case Lifecycle::kSucceeded:
      return ActorTaskUiOutcome::kSucceeded;
    case Lifecycle::kFailed:
      return ActorTaskUiOutcome::kFailed;
    case Lifecycle::kCancelled:
      return ActorTaskUiOutcome::kCancelled;
    case Lifecycle::kStarting:
    case Lifecycle::kRunning:
    case Lifecycle::kPaused:
    case Lifecycle::kNeedsUser:
    case Lifecycle::kUserInControl:
      return std::nullopt;
  }
  NOTREACHED();
}

}  // namespace

ActorTaskUiModelImpl::ActorTaskUiModelImpl(ActorKeyedService& service)
    : service_(service) {
  task_state_changed_subscription_ = service_->AddTaskStateChangedCallback(
      base::BindRepeating(&ActorTaskUiModelImpl::OnTaskStateChanged,
                          weak_ptr_factory_.GetWeakPtr()));
  task_step_progress_changed_subscription_ =
      service_->AddTaskStepProgressChangedCallback(
          base::BindRepeating(&ActorTaskUiModelImpl::OnTaskStepProgressChanged,
                              weak_ptr_factory_.GetWeakPtr()));
  task_actor_surfaces_changed_subscription_ =
      service_->AddTaskSurfacesChangedCallback(
          base::BindRepeating(&ActorTaskUiModelImpl::OnTaskActorSurfacesChanged,
                              weak_ptr_factory_.GetWeakPtr()));
  surface_registry_observation_.Observe(&service_->GetSurfaceRegistry());
}

ActorTaskUiModelImpl::~ActorTaskUiModelImpl() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void ActorTaskUiModelImpl::AddObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.AddObserver(observer);
}

void ActorTaskUiModelImpl::RemoveObserver(Observer* observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.RemoveObserver(observer);
}

std::vector<ActorTaskUiModel::TaskView> ActorTaskUiModelImpl::GetTasks() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::vector<TaskView> tasks;
  tasks.reserve(tasks_.size());
  // Most recently started first. IDs increase as tasks are added, so that is
  // the reverse of the `tasks_` order.
  for (const auto& [_, task_view] : std::views::reverse(tasks_)) {
    tasks.push_back(task_view);
  }
  return tasks;
}

std::optional<ActorTaskUiModel::TaskView> ActorTaskUiModelImpl::GetTask(
    TaskUiId id) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(id);
  if (it == tasks_.end()) {
    return std::nullopt;
  }
  return it->second;
}

void ActorTaskUiModelImpl::Stop(TaskUiId id) {
  PostControl(id, Control::kStop);
}

void ActorTaskUiModelImpl::Pause(TaskUiId id) {
  PostControl(id, Control::kPause);
}

void ActorTaskUiModelImpl::TakeOver(TaskUiId id) {
  PostControl(id, Control::kTakeOver);
}

void ActorTaskUiModelImpl::Resume(TaskUiId id) {
  PostControl(id, Control::kResume);
}

void ActorTaskUiModelImpl::FocusTab(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!tasks_.contains(id)) {
    return;
  }
  // Posted so that a surface can call `FocusTab()` from an observer method
  // without tab/window activation re-entering model notifications.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&ActorTaskUiModelImpl::RunFocusTab,
                                weak_ptr_factory_.GetWeakPtr(), id));
}

void ActorTaskUiModelImpl::AnswerUserRequest(TaskUiId id,
                                             UserResponse response) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(id);
  if (it == tasks_.end() || it->second.lifecycle != Lifecycle::kNeedsUser ||
      !it->second.user_request.has_value() ||
      !IsValidUserResponse(*it->second.user_request, response)) {
    return;
  }
  // Posted so a surface can answer from an observer callback without
  // re-entering model notifications.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&ActorTaskUiModelImpl::RunAnswerUserRequest,
                     weak_ptr_factory_.GetWeakPtr(), id, std::move(response)));
}

void ActorTaskUiModelImpl::OnTaskStateChanged(ActorTask& task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!SupportsTaskType(task)) {
    return;
  }
  auto [task_view, changed] = CreateOrUpdateTaskView(task);
  if (changed) {
    NotifyTaskUpdated(*task_view);
  }
}

void ActorTaskUiModelImpl::OnTaskStepProgressChanged(
    ActorTask& task,
    const std::string& step_progress) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  TaskView* task_view = FindTaskView(task.id());
  if (!task_view || task.IsCompleted() || step_progress.empty()) {
    return;
  }
  TaskMetricsState& metrics_state = task_metrics_state_.at(task_view->id);
  if (!metrics_state.recorded_first_status) {
    metrics_state.recorded_first_status = true;
    RecordActorTaskUiTimeToFirstStatus(base::TimeTicks::Now() -
                                       metrics_state.created_time);
  }
  task_view->worklog.emplace_back(base::Time::Now(), step_progress);
  NotifyTaskUpdated(*task_view);
}

void ActorTaskUiModelImpl::OnTaskActorSurfacesChanged(ActorTask& task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // The service reports the actor surfaces of a new task before its first
  // state. The task is listed once that state arrives, with its surface.
  if (!FindTaskView(task.id()) || task.IsCompleted()) {
    return;
  }
  TaskView* task_view = CreateOrUpdateTaskView(task).first;
  // Notify even if the view looks unchanged: a headless actor surface that
  // moves into a tab keeps its handle, but `GetTabHandle()` changes.
  NotifyTaskUpdated(*task_view);
}

void ActorTaskUiModelImpl::OnActorSurfaceDestroyed(
    ActorSurfaceHandle actor_surface_handle) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!actor_surface_handle.is_null());
  for (const auto& [_, task_view] : tasks_) {
    if (task_view.actor_surface_handle == actor_surface_handle) {
      NotifyTaskUpdated(task_view);
    }
  }
}

ActorTaskUiModel::TaskView* ActorTaskUiModelImpl::FindTaskView(TaskId task_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = task_id_to_task_ui_id_.find(task_id);
  if (it == task_id_to_task_ui_id_.end()) {
    return nullptr;
  }
  return &tasks_.at(it->second);
}

std::pair<ActorTaskUiModel::TaskView*, bool>
ActorTaskUiModelImpl::CreateOrUpdateTaskView(const ActorTask& task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  TaskView* task_view = FindTaskView(task.id());
  const bool is_new_task = !task_view;
  if (is_new_task) {
    const TaskUiId id = task_ui_id_generator_.GenerateNextId();
    task_id_to_task_ui_id_.emplace(task.id(), id);
    auto [it, inserted] = tasks_.try_emplace(id);
    CHECK(inserted);
    task_view = &it->second;
    task_view->id = id;
    task_view->actor_task_id = task.id();
    task_view->title = task.title();
    // The task's conversation is set when the task is created, so its client
    // doesn't change.
    task_view->caller_id = std::string(GetClientId(task));
    task_view->start_time = base::Time::Now();
    task_metrics_state_.emplace(
        id, TaskMetricsState{.created_time = base::TimeTicks::Now()});
    RecordActorTaskUiTaskStarted(
        ActorTaskClientUiConfig::ForClient(task_view->caller_id).metric_id);
  }
  const std::optional<UserRequest::Kind> previous_request_kind =
      (!is_new_task && task_view->user_request)
          ? std::make_optional(task_view->user_request->kind)
          : std::nullopt;
  const UserRequestId previous_request_id =
      (!is_new_task && task_view->user_request) ? task_view->user_request->id
                                                : UserRequestId();
  const ActorTaskClientUiConfig& client_config =
      ActorTaskClientUiConfig::ForClient(task_view->caller_id);
  const Lifecycle lifecycle = GetLifecycle(task);
  std::optional<UserRequest> user_request;
  if (lifecycle == Lifecycle::kNeedsUser) {
    if (!client_config.uses_chrome_user_request_ui) {
      user_request = UserRequest{.kind = GetUserRequestKind(task)};
    } else if (const UserRequest* pending = task.GetPendingUserRequest()) {
      user_request = *pending;
    } else if (!task.IsUserRequestResolved()) {
      user_request = UserRequest{.kind = GetUserRequestKind(task)};
    }
  }
  const ActorSurfaceHandle actor_surface_handle =
      task.GetLastActuatedActorSurface();
  // Offer only the controls that both the task's state and its client allow.
  const Controls allowed_controls = base::Intersection(
      GetAllowedControls(*service_, lifecycle, task, actor_surface_handle),
      client_config.allowed_controls);
  const bool changed =
      is_new_task ||
      std::tie(task_view->lifecycle, task_view->user_request,
               task_view->actor_surface_handle, task_view->allowed_controls) !=
          std::tie(lifecycle, user_request, actor_surface_handle,
                   allowed_controls);
  task_view->lifecycle = lifecycle;
  task_view->user_request = std::move(user_request);
  task_view->actor_surface_handle = actor_surface_handle;
  task_view->allowed_controls = allowed_controls;

  // Passive prompts (null `UserRequestId`) are answered externally and counted
  // when leaving `kNeedsUser` for an active/completed state. Inline prompts
  // (non-null `UserRequestId`) are counted directly in `RunAnswerUserRequest()`
  // so dismissals and programmatic clears are excluded and answers are not
  // double-counted when `Uninterrupt()` follows.
  if (previous_request_kind && previous_request_id.is_null() &&
      !task_view->user_request &&
      (lifecycle == Lifecycle::kRunning ||
       lifecycle == Lifecycle::kUserInControl ||
       lifecycle == Lifecycle::kSucceeded)) {
    RecordActorTaskUiUserRequestAnswered(*previous_request_kind);
  }
  if (task_view->user_request &&
      (!previous_request_kind ||
       task_view->user_request->kind != *previous_request_kind ||
       (!previous_request_id.is_null() &&
        task_view->user_request->id != previous_request_id))) {
    RecordActorTaskUiUserRequestShown(task_view->user_request->kind);
  }
  TaskMetricsState& metrics_state = task_metrics_state_.at(task_view->id);
  if (lifecycle == Lifecycle::kUserInControl) {
    metrics_state.had_take_over = true;
  }
  if (!metrics_state.recorded_outcome) {
    if (std::optional<ActorTaskUiOutcome> outcome =
            ToTerminalOutcome(lifecycle)) {
      metrics_state.recorded_outcome = true;
      RecordActorTaskUiTaskOutcome(*outcome);
      RecordActorTaskUiTaskHadTakeOver(metrics_state.had_take_over);
      RecordActorTaskUiTaskWasStopped(metrics_state.was_stopped);
    }
  }
  return {task_view, changed};
}

void ActorTaskUiModelImpl::NotifyTaskUpdated(TaskView snapshot) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observers_.Notify(&Observer::OnTaskUpdated, snapshot);
}

void ActorTaskUiModelImpl::PostControl(TaskUiId id, Control control) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(id);
  if (it == tasks_.end() || !it->second.allowed_controls.Has(control)) {
    return;
  }
  // Posted so that a surface can call a control from an observer method, and
  // so that the task never changes state inside one of its own callbacks.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&ActorTaskUiModelImpl::RunControl,
                                weak_ptr_factory_.GetWeakPtr(), id, control));
}

void ActorTaskUiModelImpl::RunControl(TaskUiId id, Control control) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(id);
  if (it == tasks_.end()) {
    return;
  }
  const TaskId actor_task_id = it->second.actor_task_id.value();
  ActorTask* task = service_->GetTask(actor_task_id);
  if (!task) {
    return;
  }
  // The task may have changed since the control was posted, and some changes,
  // such as its tab closing, come without a task callback. Refresh the view
  // from the task, then check again.
  auto [task_view, changed] = CreateOrUpdateTaskView(*task);
  if (!task_view->allowed_controls.Has(control)) {
    if (changed) {
      NotifyTaskUpdated(*task_view);
    }
    return;
  }
  if (control == Control::kTakeOver &&
      service_->HasTaskOwnedHeadlessSurface(actor_task_id,
                                            task_view->actor_surface_handle) &&
      !FindTargetWindowForPromotion(service_->GetProfile())) {
    if (changed) {
      NotifyTaskUpdated(*task_view);
    }
    return;
  }
  RecordActorTaskUiControl(control);
  switch (control) {
    case Control::kStop:
      task_metrics_state_.at(id).was_stopped = true;
      service_->StopTask(actor_task_id,
                         ActorTask::StoppedReason::kStoppedByUser);
      return;
    case Control::kPause:
      task->Pause(/*from_actor=*/false);
      return;
    case Control::kTakeOver:
      // Copy `actor_surface_handle` before `RunTakeOver()` activates the tab,
      // which may update `task_view`.
      RunTakeOver(actor_task_id, *task, task_view->actor_surface_handle);
      return;
    case Control::kResume:
      if (task->GetState() == State::kWaitingOnUser) {
        task->Uninterrupt(std::nullopt);
      } else {
        task->Resume();
      }
      return;
  }
  NOTREACHED();
}

void ActorTaskUiModelImpl::RunTakeOver(
    TaskId actor_task_id,
    const ActorTask& task,
    ActorSurfaceHandle actor_surface_handle) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // `kTakeOver` is allowed only for a live surface the task still owns, and
  // the view was just refreshed from the task.
  CHECK(task.HasActorSurface(actor_surface_handle));
  CHECK(HasLiveTakeOverSurface(*service_, actor_task_id, actor_surface_handle));
  base::WeakPtr<ActorTaskUiModelImpl> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  // Promote a task-owned headless surface into a normal browser tab before
  // taking over.
  if (service_->HasTaskOwnedHeadlessSurface(actor_task_id,
                                            actor_surface_handle)) {
    BrowserWindowInterface* window =
        FindTargetWindowForPromotion(service_->GetProfile());
    if (!window) {
      return;
    }
    tabs::TabInterface* promoted_tab =
        service_->PromoteHeadlessActorSurfaceForTask(actor_task_id, *window);
    if (!weak_this || !promoted_tab) {
      return;
    }
  }
  // Activate the task's tab before `TakeOver()` so tab-scoped takeover UI
  // opens on the task's tab rather than the previously active tab.
  ActivateTab(actor_surface_handle);
  // Tab/window activation runs observers synchronously, which may shut down
  // `ActorKeyedService` (destroying `this`), stop/destroy/interrupt the
  // task, or close/detach its tab.
  if (!weak_this) {
    return;
  }
  ActorTask* refreshed_task = service_->GetTask(actor_task_id);
  if (!refreshed_task) {
    return;
  }
  auto [refreshed_view, refreshed_changed] =
      CreateOrUpdateTaskView(*refreshed_task);
  // Also guard against activation switching the task's surface to another
  // tab.
  if (!refreshed_view->allowed_controls.Has(Control::kTakeOver) ||
      !refreshed_task->HasActorSurface(actor_surface_handle) ||
      !actor_surface_handle.GetTabHandle().Get()) {
    if (refreshed_changed) {
      NotifyTaskUpdated(*refreshed_view);
    }
    return;
  }
  refreshed_task->TakeOver(actor_surface_handle.GetTabHandle());
}

void ActorTaskUiModelImpl::RunFocusTab(TaskUiId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(id);
  if (it == tasks_.end()) {
    return;
  }
  const std::optional<TaskId> actor_task_id = it->second.actor_task_id;
  ActorSurfaceHandle actor_surface_handle = it->second.actor_surface_handle;
  if (actor_task_id.has_value()) {
    if (ActorTask* task = service_->GetTask(*actor_task_id)) {
      auto [task_view, changed] = CreateOrUpdateTaskView(*task);
      actor_surface_handle = task_view->actor_surface_handle;
      if (changed) {
        base::WeakPtr<ActorTaskUiModelImpl> weak_this =
            weak_ptr_factory_.GetWeakPtr();
        NotifyTaskUpdated(*task_view);
        if (!weak_this) {
          return;
        }
      }
    }
  }
  if (actor_task_id.has_value() && service_->HasTaskOwnedHeadlessSurface(
                                       *actor_task_id, actor_surface_handle)) {
    BrowserWindowInterface* window =
        FindTargetWindowForPromotion(service_->GetProfile());
    if (!window) {
      return;
    }
    base::WeakPtr<ActorTaskUiModelImpl> weak_this =
        weak_ptr_factory_.GetWeakPtr();
    tabs::TabInterface* promoted_tab =
        service_->PromoteHeadlessActorSurfaceForTask(*actor_task_id, *window);
    if (!weak_this || !promoted_tab) {
      return;
    }
  }
  ActivateTab(actor_surface_handle);
}

void ActorTaskUiModelImpl::RunAnswerUserRequest(TaskUiId id,
                                                UserResponse response) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = tasks_.find(id);
  if (it == tasks_.end()) {
    return;
  }
  const TaskId actor_task_id = it->second.actor_task_id.value();
  ActorTask* task = service_->GetTask(actor_task_id);
  if (!task) {
    return;
  }
  // Refresh the view before forwarding in case the task changed since
  // `AnswerUserRequest()` was posted. Check only whether this surface exposes
  // an inline prompt (which enforces `uses_chrome_user_request_ui`) and let
  // `ActorTask::AnswerUserRequest()` remain the single validation authority.
  auto [task_view, changed] = CreateOrUpdateTaskView(*task);
  if (!task_view->user_request.has_value() ||
      task_view->user_request->id.is_null()) {
    if (changed) {
      NotifyTaskUpdated(*task_view);
    }
    return;
  }
  const UserRequest::Kind request_kind = task_view->user_request->kind;
  const bool is_dismiss = response.action == UserResponse::Action::kDismiss;
  if (!task->AnswerUserRequest(std::move(response))) {
    if (changed) {
      NotifyTaskUpdated(*task_view);
    }
    return;
  }
  if (!is_dismiss) {
    RecordActorTaskUiUserRequestAnswered(request_kind);
  }
}

}  // namespace actor
